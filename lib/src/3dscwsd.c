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

static rom3ds_result sound_entry(const cwsd_info *info, uint32_t sound,
                                  uint64_t *entry)
{
    uint64_t ref;
    if (!info || !info->info || sound >= info->sound_count)
        return ROM3DS_INVALID_ARGUMENT;
    ref = info->sounds + 4 + (uint64_t)sound * 8;
    if (!fits(ref, 8, info->info_size) || u16(info->info + ref) != 0x4900)
        return ROM3DS_INVALID_FORMAT;
    *entry = info->sounds + (uint64_t)u32(info->info + ref + 4);
    return fits(*entry, 0x18, info->info_size) ? ROM3DS_OK : ROM3DS_INVALID_FORMAT;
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
    rom3ds_result result = sound_entry(info, sound, &entry);

    if (result != ROM3DS_OK) return result;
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

rom3ds_result cwsd_sound_settings_at(const cwsd_info *info, uint32_t sound,
                                      cwsd_sound_settings *settings)
{
    cwsd_sound_settings parsed = {0, 64, 0, 1.0f, 127, NULL, 0,
                                   {127, 127, 127, 127, 127}};
    uint64_t entry, base, cursor;
    uint32_t flags, bit;
    rom3ds_result result;

    if (!settings) return ROM3DS_INVALID_ARGUMENT;
    result = sound_entry(info, sound, &entry);
    if (result != ROM3DS_OK) return result;
    if (u16(info->info + entry) != 0x4901) return ROM3DS_INVALID_FORMAT;
    base = entry + (uint64_t)u32(info->info + entry + 4);
    if (!fits(base, 4, info->info_size)) return ROM3DS_INVALID_FORMAT;
    flags = u32(info->info + base);
    parsed.flags = flags;
    cursor = base + 4;
    for (bit = 0; bit < 32; ++bit) {
        uint32_t value;
        uint64_t target;
        if (!(flags & (UINT32_C(1) << bit))) continue;
        if (!fits(cursor, 4, info->info_size)) return ROM3DS_INVALID_FORMAT;
        value = u32(info->info + cursor);
        cursor += 4;
        switch (bit) {
        case 0:
            parsed.pan = (uint8_t)value;
            parsed.surround_pan = (uint8_t)(value >> 8);
            break;
        case 1:
            memcpy(&parsed.pitch, &value, sizeof parsed.pitch);
            break;
        case 8:
            target = base + (uint64_t)value;
            if (!fits(target, 2, info->info_size)) return ROM3DS_INVALID_FORMAT;
            parsed.main_send = info->info[target];
            parsed.aux_send_count = info->info[target + 1];
            if (!fits(target + 2, parsed.aux_send_count, info->info_size))
                return ROM3DS_INVALID_FORMAT;
            parsed.aux_sends = info->info + target + 2;
            break;
        case 9:
            target = base + (uint64_t)value;
            if (!fits(target, 8, info->info_size)) return ROM3DS_INVALID_FORMAT;
            target += u32(info->info + target + 4);
            if (!fits(target, 5, info->info_size)) return ROM3DS_INVALID_FORMAT;
            parsed.envelope.attack = info->info[target];
            parsed.envelope.decay = info->info[target + 1];
            parsed.envelope.sustain = info->info[target + 2];
            parsed.envelope.hold = info->info[target + 3];
            parsed.envelope.release = info->info[target + 4];
            break;
        }
    }
    *settings = parsed;
    return ROM3DS_OK;
}
