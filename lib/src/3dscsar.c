#include "3dscsar.h"

#include <string.h>

#define MAX_BLOCKS 16

enum {
    BLOCK_STRG = 0x2000,
    BLOCK_INFO = 0x2001,
    BLOCK_FILE = 0x2002,
    TABLE_STRINGS = 0x2400,
    DETAIL_STREAM = 0x2201,
    DETAIL_WAVE = 0x2202,
    DETAIL_SEQUENCE = 0x2203,
    TABLE_SOUNDS = 0x2100,
    TABLE_BANKS = 0x2101,
    TABLE_PLAYERS = 0x2102,
    TABLE_WAVE_ARCHIVES = 0x2103,
    TABLE_SETS = 0x2104,
    TABLE_GROUPS = 0x2105,
    TABLE_FILES = 0x2106,
    FILE_INTERNAL = 0x220c,
    FILE_EXTERNAL = 0x220d
};

#define INFO_TABLES 8
#define ABSENT 0xffffffffu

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

/* Finds a header block by type; `*offset` is ABSENT if it is not present. */
static int find_block(const unsigned char *p, uint32_t count, uint32_t type,
                      uint64_t size, const char *magic, uint64_t *offset,
                      uint64_t *length)
{
    uint32_t i;
    *offset = ABSENT;
    for (i = 0; i < count; i++) {
        const unsigned char *ref = p + 0x14 + (size_t)i * 12;
        if (u16(ref) != type) continue;
        if (u32(ref + 4) == ABSENT) return 1;
        *offset = u32(ref + 4);
        *length = u32(ref + 8);
        return *length >= 8 && fits(*offset, *length, size) &&
               memcmp(p + *offset, magic, 4) == 0;
    }
    return 1;
}

/*
 * Locates a table of references in INFO and checks that every reference lies
 * inside the block. Returns the offset of the table's count, or ABSENT.
 */
static int table(const csar_info *info, uint32_t type, uint32_t *count,
                 uint64_t *at)
{
    uint32_t i;
    *count = 0;
    *at = ABSENT;
    for (i = 0; i < INFO_TABLES; i++) {
        const unsigned char *ref = info->info + 8 + (size_t)i * 8;
        uint64_t start;
        if (u16(ref) != type) continue;
        start = 8 + (uint64_t)u32(ref + 4);
        if (!fits(start, 4, info->info_size)) return 0;
        *count = u32(info->info + start);
        if (!fits(start + 4, (uint64_t)*count * 8, info->info_size)) return 0;
        *at = start;
        return 1;
    }
    return 1;
}

/* Keeps a pointer to the STRG block's string table after checking its bounds. */
static int strings(const unsigned char *block, size_t size, csar_info *info)
{
    uint64_t at;
    if (size < 16 || u16(block + 8) != TABLE_STRINGS) return 0;
    at = 8 + (uint64_t)u32(block + 12);
    if (!fits(at, 4, size) ||
        !fits(at + 4, (uint64_t)u32(block + at) * 12, size))
        return 0;
    info->strings = block + at;
    info->strings_size = size - (size_t)at;
    return 1;
}

rom3ds_result csar_parse(const void *buffer, size_t size, csar_info *info)
{
    const unsigned char *p = buffer;
    uint64_t header, info_at, info_size, file_at, file_size, strg_at, strg_size;
    uint32_t blocks;
    static const uint32_t types[] = {
        TABLE_SOUNDS, TABLE_BANKS, TABLE_PLAYERS, TABLE_WAVE_ARCHIVES,
        TABLE_SETS, TABLE_GROUPS, TABLE_FILES
    };
    uint32_t *counts[sizeof(types) / sizeof(types[0])];
    size_t i;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (size < 0x14 || memcmp(p, "CSAR", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = u16(p + 6);
    if (u32(p + 0xc) > size || u32(p + 0xc) < header) return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);
    blocks = u32(p + 0x10);
    if (blocks == 0 || blocks > MAX_BLOCKS ||
        !fits(0x14, (uint64_t)blocks * 12, header) || header > size)
        return ROM3DS_INVALID_FORMAT;
    if (!find_block(p, blocks, BLOCK_INFO, size, "INFO", &info_at, &info_size) ||
        info_at == ABSENT ||
        !find_block(p, blocks, BLOCK_FILE, size, "FILE", &file_at, &file_size) ||
        !find_block(p, blocks, BLOCK_STRG, size, "STRG", &strg_at, &strg_size))
        return ROM3DS_INVALID_FORMAT;
    info->info = p + info_at;
    info->info_size = (size_t)info_size;
    if (file_at != ABSENT) {
        info->file = p + file_at;
        info->file_size = (size_t)file_size;
    }
    if (info_size < 8 + INFO_TABLES * 8) goto invalid;
    if (strg_at != ABSENT && !strings(p + strg_at, (size_t)strg_size, info))
        goto invalid;
    counts[0] = &info->sound_count;
    counts[1] = &info->bank_count;
    counts[2] = &info->player_count;
    counts[3] = &info->wave_archive_count;
    counts[4] = &info->set_count;
    counts[5] = &info->group_count;
    counts[6] = &info->file_count;
    for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        uint64_t at;
        if (!table(info, types[i], counts[i], &at)) goto invalid;
    }
    return ROM3DS_OK;

invalid:
    memset(info, 0, sizeof(*info));
    return ROM3DS_INVALID_FORMAT;
}

/*
 * Locates the entry that reference `index` of a table points to, requiring
 * `length` bytes of it to be inside INFO.
 */
static rom3ds_result table_entry(const csar_info *info, uint32_t type,
                                 uint32_t index, uint64_t length,
                                 uint64_t *entry)
{
    uint32_t count;
    uint64_t at;

    if (!info || !info->info) return ROM3DS_INVALID_ARGUMENT;
    if (!table(info, type, &count, &at)) return ROM3DS_INVALID_FORMAT;
    if (at == ABSENT || index >= count) return ROM3DS_INVALID_ARGUMENT;
    *entry = at + u32(info->info + at + 4 + (size_t)index * 8 + 4);
    return fits(*entry, length, info->info_size) ? ROM3DS_OK
                                                 : ROM3DS_INVALID_FORMAT;
}

rom3ds_result csar_file_at(const csar_info *info, uint32_t index,
                           csar_file *file)
{
    uint64_t entry, target;
    rom3ds_result result;

    if (!file) return ROM3DS_INVALID_ARGUMENT;
    memset(file, 0, sizeof(*file));
    result = table_entry(info, TABLE_FILES, index, 8, &entry);
    if (result != ROM3DS_OK) return result;
    file->index = index;
    target = entry + u32(info->info + entry + 4);
    if (u16(info->info + entry) == FILE_EXTERNAL) {
        if (target >= info->info_size ||
            !memchr(info->info + target, 0, info->info_size - (size_t)target))
            return ROM3DS_INVALID_FORMAT;
        file->path = (const char *)info->info + target;
    } else if (u16(info->info + entry) == FILE_INTERNAL) {
        uint32_t offset;
        if (!fits(target, 12, info->info_size)) return ROM3DS_INVALID_FORMAT;
        offset = u32(info->info + target + 4);
        file->size = u32(info->info + target + 8);
        if (offset != ABSENT) {
            if (!info->file || !fits(8, offset, info->file_size) ||
                !fits(8 + (uint64_t)offset, file->size, info->file_size))
                return ROM3DS_INVALID_FORMAT;
            file->data = info->file + 8 + offset;
        }
    } else {
        return ROM3DS_INVALID_FORMAT;
    }
    return ROM3DS_OK;
}

rom3ds_result csar_list_files(const csar_info *info, csar_file_callback callback,
                              void *user)
{
    uint32_t count, i;
    uint64_t at;

    if (!info || !info->info || !callback) return ROM3DS_INVALID_ARGUMENT;
    if (!table(info, TABLE_FILES, &count, &at)) return ROM3DS_INVALID_FORMAT;
    for (i = 0; at != ABSENT && i < count; i++) {
        csar_file file;
        rom3ds_result result = csar_file_at(info, i, &file);
        if (result != ROM3DS_OK) return result;
        if (callback(&file, user)) break;
    }
    return ROM3DS_OK;
}

/* Gets string `index` of the name table, or NULL for an archive without one. */
static rom3ds_result string_at(const csar_info *info, uint32_t index,
                               const char **name)
{
    const unsigned char *ref;
    uint32_t offset, length;

    *name = NULL;
    if (!info->strings || index == ABSENT) return ROM3DS_OK;
    if (index >= u32(info->strings)) return ROM3DS_INVALID_FORMAT;
    ref = info->strings + 4 + (size_t)index * 12;
    offset = u32(ref + 4);
    length = u32(ref + 8);
    if (length == 0 || !fits(offset, length, info->strings_size) ||
        info->strings[(size_t)offset + length - 1] != 0)
        return ROM3DS_INVALID_FORMAT;
    *name = (const char *)info->strings + offset;
    return ROM3DS_OK;
}

rom3ds_result csar_sound_at(const csar_info *info, uint32_t index,
                            csar_sound *sound)
{
    const unsigned char *p;
    uint64_t entry, detail;
    csar_sound result_sound = {0};
    rom3ds_result result;

    if (!sound) return ROM3DS_INVALID_ARGUMENT;
    memset(sound, 0, sizeof(*sound));
    result = table_entry(info, TABLE_SOUNDS, index, 0x18, &entry);
    if (result != ROM3DS_OK) return result;
    p = info->info + entry;
    result_sound.file_index = u32(p);
    result_sound.volume = p[8];
    switch (u16(p + 0xc)) {
    case DETAIL_STREAM:
        break;
    case DETAIL_WAVE:
        result_sound.type = CSAR_SOUND_WAVE;
        detail = entry + u32(p + 0x10);
        if (!fits(detail, 4, info->info_size)) return ROM3DS_INVALID_FORMAT;
        result_sound.wave_sound_index = u32(info->info + detail);
        break;
    case DETAIL_SEQUENCE:
        result_sound.type = CSAR_SOUND_SEQUENCE;
        break;
    default:
        return ROM3DS_INVALID_FORMAT;
    }
    /* Bit 0 of the flags marks a name index, the first optional value. */
    if (u32(p + 0x14) & 1) {
        if (!fits(entry, 0x1c, info->info_size)) return ROM3DS_INVALID_FORMAT;
        result = string_at(info, u32(p + 0x18), &result_sound.name);
        if (result != ROM3DS_OK) return result;
    }
    if (u32(p + 0x14) & 2) {
        uint64_t pan = entry + 0x18 + ((u32(p + 0x14) & 1) ? 4 : 0);
        if (!fits(pan, 4, info->info_size)) return ROM3DS_INVALID_FORMAT;
        result_sound.pan_mode = info->info[pan];
        result_sound.pan_curve = info->info[pan + 1];
    }
    *sound = result_sound;
    return ROM3DS_OK;
}

rom3ds_result csar_wave_archive_file(const csar_info *info, uint32_t index,
                                     uint32_t *file_index)
{
    uint64_t entry;
    rom3ds_result result;

    if (!file_index) return ROM3DS_INVALID_ARGUMENT;
    result = table_entry(info, TABLE_WAVE_ARCHIVES, index, 4, &entry);
    if (result == ROM3DS_OK) *file_index = u32(info->info + entry);
    return result;
}
