#include "3dscsar.h"

#include <string.h>

#define MAX_BLOCKS 16

enum {
    BLOCK_INFO = 0x2001,
    BLOCK_FILE = 0x2002,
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

rom3ds_result csar_parse(const void *buffer, size_t size, csar_info *info)
{
    const unsigned char *p = buffer;
    uint64_t header, info_at, info_size, file_at, file_size;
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
        !find_block(p, blocks, BLOCK_FILE, size, "FILE", &file_at, &file_size))
        return ROM3DS_INVALID_FORMAT;
    info->info = p + info_at;
    info->info_size = (size_t)info_size;
    if (file_at != ABSENT) {
        info->file = p + file_at;
        info->file_size = (size_t)file_size;
    }
    if (info_size < 8 + INFO_TABLES * 8) goto invalid;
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

rom3ds_result csar_list_files(const csar_info *info, csar_file_callback callback,
                              void *user)
{
    uint32_t count, i;
    uint64_t at;

    if (!info || !info->info || !callback) return ROM3DS_INVALID_ARGUMENT;
    if (!table(info, TABLE_FILES, &count, &at)) return ROM3DS_INVALID_FORMAT;
    for (i = 0; at != ABSENT && i < count; i++) {
        const unsigned char *ref = info->info + at + 4 + (size_t)i * 8;
        uint64_t entry = at + u32(ref + 4), target;
        csar_file file = {i, NULL, 0, NULL};

        if (!fits(entry, 8, info->info_size)) return ROM3DS_INVALID_FORMAT;
        target = entry + u32(info->info + entry + 4);
        if (u16(info->info + entry) == FILE_EXTERNAL) {
            const unsigned char *end;
            if (target >= info->info_size) return ROM3DS_INVALID_FORMAT;
            end = memchr(info->info + target, 0, info->info_size - (size_t)target);
            if (!end) return ROM3DS_INVALID_FORMAT;
            file.path = (const char *)info->info + target;
        } else if (u16(info->info + entry) == FILE_INTERNAL) {
            uint32_t offset;
            if (!fits(target, 12, info->info_size)) return ROM3DS_INVALID_FORMAT;
            offset = u32(info->info + target + 4);
            file.size = u32(info->info + target + 8);
            if (offset != ABSENT) {
                if (!info->file || !fits(8, offset, info->file_size) ||
                    !fits(8 + (uint64_t)offset, file.size, info->file_size))
                    return ROM3DS_INVALID_FORMAT;
                file.data = info->file + 8 + offset;
            }
        } else {
            return ROM3DS_INVALID_FORMAT;
        }
        if (callback(&file, user)) break;
    }
    return ROM3DS_OK;
}
