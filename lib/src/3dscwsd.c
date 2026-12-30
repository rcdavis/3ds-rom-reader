#include "3dscwsd.h"

#include <string.h>

/* The high byte of an item ID is its type. */
#define ITEM_WAVE_ARCHIVE 5

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t u16(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/* Checks that a count followed by that many `width`-byte entries is in INFO. */
static int table_fits(const cwsd_info *info, uint64_t at, unsigned width)
{
    return fits(at, 4, info->info_size) &&
           fits(at + 4, (uint64_t)u32(info->info + at) * width, info->info_size);
}

rom3ds_result cwsd_parse(const void *buffer, size_t size, cwsd_info *info)
{
    const unsigned char *p = buffer;
    uint32_t header, offset, length;
    cwsd_info parsed = {0};

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (size < 0x20 || memcmp(p, "CWSD", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = u16(p + 6);
    if (u32(p + 0xc) > size || u32(p + 0xc) < header || header < 0x20)
        return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);
    offset = u32(p + 0x18);
    length = u32(p + 0x1c);
    if (header > size || u16(p + 0x10) == 0 || u16(p + 0x14) != 0x6800 ||
        length < 0x18 || !fits(offset, length, size) ||
        memcmp(p + offset, "INFO", 4) != 0)
        return ROM3DS_INVALID_FORMAT;
    parsed.info = p + offset;
    parsed.info_size = length;
    if (u16(parsed.info + 8) != 0x0100 || u16(parsed.info + 0x10) != 0x0101)
        return ROM3DS_INVALID_FORMAT;
    parsed.wave_ids = 8 + (uint64_t)u32(parsed.info + 0xc);
    parsed.sounds = 8 + (uint64_t)u32(parsed.info + 0x14);
    if (!table_fits(&parsed, parsed.wave_ids, 8) ||
        !table_fits(&parsed, parsed.sounds, 8))
        return ROM3DS_INVALID_FORMAT;
    parsed.sound_count = u32(parsed.info + parsed.sounds);
    *info = parsed;
    return ROM3DS_OK;
}

/* Locates the note table of a sound. */
static rom3ds_result note_table(const cwsd_info *info, uint32_t sound,
                                uint64_t *at)
{
    uint64_t entry;

    if (!info || !info->info || sound >= info->sound_count)
        return ROM3DS_INVALID_ARGUMENT;
    entry = info->sounds +
            u32(info->info + info->sounds + 4 + (size_t)sound * 8 + 4);
    /* References to the sound info, track table and note table. */
    if (!fits(entry, 0x18, info->info_size) ||
        u16(info->info + entry + 0x10) != 0x0101)
        return ROM3DS_INVALID_FORMAT;
    *at = entry + u32(info->info + entry + 0x14);
    return table_fits(info, *at, 8) ? ROM3DS_OK : ROM3DS_INVALID_FORMAT;
}

rom3ds_result cwsd_note_count(const cwsd_info *info, uint32_t sound,
                              uint32_t *count)
{
    uint64_t at;
    rom3ds_result result;

    if (!count) return ROM3DS_INVALID_ARGUMENT;
    result = note_table(info, sound, &at);
    if (result == ROM3DS_OK) *count = u32(info->info + at);
    return result;
}

rom3ds_result cwsd_note_wave(const cwsd_info *info, uint32_t sound,
                             uint32_t note, cwsd_wave_id *wave)
{
    uint64_t at, entry;
    uint32_t id, item;
    const unsigned char *ids;
    rom3ds_result result;

    if (!wave) return ROM3DS_INVALID_ARGUMENT;
    result = note_table(info, sound, &at);
    if (result != ROM3DS_OK) return result;
    if (note >= u32(info->info + at)) return ROM3DS_INVALID_ARGUMENT;
    entry = at + u32(info->info + at + 4 + (size_t)note * 8 + 4);
    if (!fits(entry, 4, info->info_size)) return ROM3DS_INVALID_FORMAT;
    id = u32(info->info + entry);
    ids = info->info + info->wave_ids;
    if (id >= u32(ids)) return ROM3DS_INVALID_FORMAT;
    item = u32(ids + 4 + (size_t)id * 8);
    if (item >> 24 != ITEM_WAVE_ARCHIVE) return ROM3DS_INVALID_FORMAT;
    wave->wave_archive_index = item & 0xffffff;
    wave->wave_index = u32(ids + 8 + (size_t)id * 8);
    return ROM3DS_OK;
}
