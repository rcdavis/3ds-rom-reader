#include "3dsrom.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define seek64 _fseeki64
#define tell64 _ftelli64
#else
#include <sys/types.h>
#define seek64 fseeko
#define tell64 ftello
#endif

#define NONE UINT32_C(0xffffffff)

struct rom3ds {
    FILE *stream;
    uint64_t image_size, level3, level3_size, data;
    uint32_t dirs, dirs_size, files, files_size;
};

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t u64(const unsigned char *p)
{
    return (uint64_t)u32(p) | (uint64_t)u32(p + 4) << 32;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

static rom3ds_result read_at(rom3ds *rom, uint64_t offset, void *buffer, size_t length)
{
    if (!fits(offset, length, rom->image_size) || offset > INT64_MAX)
        return ROM3DS_INVALID_FORMAT;
    if (seek64(rom->stream, (int64_t)offset, SEEK_SET) != 0 ||
        fread(buffer, 1, length, rom->stream) != length)
        return ROM3DS_IO_ERROR;
    return ROM3DS_OK;
}

rom3ds_result rom3ds_open(const char *path, rom3ds **out)
{
    unsigned char h[0x200], ivfc[0x60], lv[0x28];
    uint64_t partition, partition_size, content_size, fs, fs_size, level_offset;
    uint32_t block;
    int64_t end;
    rom3ds *rom;
    rom3ds_result result;

    if (!path || !out) return ROM3DS_INVALID_ARGUMENT;
    *out = NULL;
    rom = calloc(1, sizeof(*rom));
    if (!rom) return ROM3DS_OUT_OF_MEMORY;
    rom->stream = fopen(path, "rb");
    if (!rom->stream) { free(rom); return ROM3DS_IO_ERROR; }
    if (seek64(rom->stream, 0, SEEK_END) != 0 ||
        (end = tell64(rom->stream)) < 0) {
        result = ROM3DS_IO_ERROR;
        goto fail;
    }
    rom->image_size = (uint64_t)end;
    result = read_at(rom, 0, h, sizeof(h));
    if (result != ROM3DS_OK) goto fail;
    if (memcmp(h + 0x100, "NCSD", 4) != 0) {
        result = ROM3DS_INVALID_FORMAT; goto fail;
    }
    partition = (uint64_t)u32(h + 0x120) * 0x200;
    partition_size = (uint64_t)u32(h + 0x124) * 0x200;
    if (!partition || !fits(partition, partition_size, rom->image_size) ||
        partition_size < sizeof(h)) {
        result = ROM3DS_INVALID_FORMAT; goto fail;
    }
    result = read_at(rom, partition, h, sizeof(h));
    if (result != ROM3DS_OK) goto fail;
    content_size = (uint64_t)u32(h + 0x104) * 0x200;
    if (memcmp(h + 0x100, "NCCH", 4) != 0 ||
        content_size < sizeof(h) || content_size > partition_size) {
        result = ROM3DS_INVALID_FORMAT; goto fail;
    }
    if (!(h[0x18f] & 4)) { result = ROM3DS_ENCRYPTED; goto fail; }
    fs = (uint64_t)u32(h + 0x1b0) * 0x200;
    fs_size = (uint64_t)u32(h + 0x1b4) * 0x200;
    if (!fs || !fs_size) { result = ROM3DS_NO_ROMFS; goto fail; }
    if (!fits(fs, fs_size, content_size) || fs_size < sizeof(ivfc)) {
        result = ROM3DS_INVALID_FORMAT; goto fail;
    }
    fs += partition;
    result = read_at(rom, fs, ivfc, sizeof(ivfc));
    if (result != ROM3DS_OK) goto fail;
    block = u32(ivfc + 0x4c);
    if (memcmp(ivfc, "IVFC", 4) || u32(ivfc + 4) != 0x10000 || block > 31) {
        result = ROM3DS_INVALID_FORMAT; goto fail;
    }
    level_offset = (UINT64_C(0x60) + u32(ivfc + 8) +
                    ((UINT64_C(1) << block) - 1)) & ~((UINT64_C(1) << block) - 1);
    rom->level3_size = u64(ivfc + 0x44);
    if (!fits(level_offset, rom->level3_size, fs_size) || rom->level3_size < sizeof(lv)) {
        result = ROM3DS_INVALID_FORMAT; goto fail;
    }
    rom->level3 = fs + level_offset;
    result = read_at(rom, rom->level3, lv, sizeof(lv));
    if (result != ROM3DS_OK) goto fail;
    rom->dirs = u32(lv + 0x0c);
    rom->dirs_size = u32(lv + 0x10);
    rom->files = u32(lv + 0x1c);
    rom->files_size = u32(lv + 0x20);
    rom->data = u32(lv + 0x24);
    if (u32(lv) != sizeof(lv) || rom->dirs_size < 24 ||
        !fits(rom->dirs, rom->dirs_size, rom->level3_size) ||
        !fits(rom->files, rom->files_size, rom->level3_size) ||
        !fits(rom->data, 0, rom->level3_size)) {
        result = ROM3DS_INVALID_FORMAT; goto fail;
    }
    *out = rom;
    return ROM3DS_OK;
fail:
    rom3ds_close(rom);
    return result;
}

void rom3ds_close(rom3ds *rom)
{
    if (rom) {
        if (rom->stream) fclose(rom->stream);
        free(rom);
    }
}

/* Read a metadata entry and convert its UTF-16LE name to UTF-8. */
static rom3ds_result entry_at(rom3ds *rom, int is_file, uint32_t offset,
                             unsigned char *header, char **name)
{
    uint32_t table = is_file ? rom->files : rom->dirs;
    uint32_t table_size = is_file ? rom->files_size : rom->dirs_size;
    uint32_t fixed = is_file ? 32 : 24;
    uint32_t n, i;
    size_t j = 0;
    unsigned char *raw;
    rom3ds_result result;
    *name = NULL;
    if ((offset & 3) || !fits(offset, fixed, table_size)) return ROM3DS_INVALID_FORMAT;
    result = read_at(rom, rom->level3 + table + offset, header, fixed);
    if (result != ROM3DS_OK) return result;
    n = u32(header + fixed - 4);
    if ((n & 1) || !fits((uint64_t)offset + fixed, n, table_size) ||
        (uint64_t)n * 2 + 1 > SIZE_MAX) return ROM3DS_INVALID_FORMAT;
    raw = malloc(n ? n : 1);
    *name = malloc((size_t)n * 2 + 1);
    if (!raw || !*name) { free(raw); free(*name); *name = NULL; return ROM3DS_OUT_OF_MEMORY; }
    result = read_at(rom, rom->level3 + table + offset + fixed, raw, n);
    if (result != ROM3DS_OK) { free(raw); free(*name); *name = NULL; return result; }
    for (i = 0; i < n; i += 2) {
        uint32_t c = raw[i] | (uint32_t)raw[i + 1] << 8;
        if (c >= 0xd800 && c <= 0xdbff) {
            uint32_t low;
            if (i + 3 >= n) { result = ROM3DS_INVALID_FORMAT; break; }
            low = raw[i + 2] | (uint32_t)raw[i + 3] << 8;
            if (low < 0xdc00 || low > 0xdfff) { result = ROM3DS_INVALID_FORMAT; break; }
            c = 0x10000 + ((c - 0xd800) << 10) + low - 0xdc00;
            i += 2;
        } else if ((c >= 0xdc00 && c <= 0xdfff) || c == 0 || c == '/') {
            result = ROM3DS_INVALID_FORMAT; break;
        }
        if (c < 0x80) (*name)[j++] = (char)c;
        else if (c < 0x800) {
            (*name)[j++] = (char)(0xc0 | (c >> 6));
            (*name)[j++] = (char)(0x80 | (c & 63));
        } else if (c < 0x10000) {
            (*name)[j++] = (char)(0xe0 | (c >> 12));
            (*name)[j++] = (char)(0x80 | ((c >> 6) & 63));
            (*name)[j++] = (char)(0x80 | (c & 63));
        } else {
            (*name)[j++] = (char)(0xf0 | (c >> 18));
            (*name)[j++] = (char)(0x80 | ((c >> 12) & 63));
            (*name)[j++] = (char)(0x80 | ((c >> 6) & 63));
            (*name)[j++] = (char)(0x80 | (c & 63));
        }
    }
    free(raw);
    if (result != ROM3DS_OK) { free(*name); *name = NULL; return result; }
    (*name)[j] = '\0';
    return ROM3DS_OK;
}

rom3ds_result rom3ds_list(rom3ds *rom, rom3ds_directory directory,
                         rom3ds_entry_callback callback, void *user)
{
    unsigned char h[32];
    char *name;
    uint32_t first[2], offset, count, limit;
    int kind;
    rom3ds_result result;
    if (!rom || !callback) return ROM3DS_INVALID_ARGUMENT;
    result = entry_at(rom, 0, directory, h, &name);
    if (result != ROM3DS_OK) return result;
    free(name);
    first[0] = u32(h + 8);
    first[1] = u32(h + 12);
    for (kind = 0; kind < 2; ++kind) {
        offset = first[kind];
        count = 0;
        limit = (kind ? rom->files_size / 32 : rom->dirs_size / 24);
        while (offset != NONE) {
            rom3ds_entry entry;
            uint32_t next;
            if (++count > limit) return ROM3DS_INVALID_FORMAT;
            result = entry_at(rom, kind, offset, h, &name);
            if (result != ROM3DS_OK) return result;
            if (u32(h) != directory || !name[0]) {
                free(name); return ROM3DS_INVALID_FORMAT;
            }
            next = u32(h + 4);
            entry.type = kind ? ROM3DS_FILE : ROM3DS_DIRECTORY;
            entry.name = name;
            entry.directory = kind ? 0 : offset;
            entry.size = kind ? u64(h + 16) : 0;
            entry.data_offset = kind ? u64(h + 8) : 0;
            if (kind && !fits(entry.data_offset, entry.size, rom->level3_size - rom->data)) {
                free(name); return ROM3DS_INVALID_FORMAT;
            }
            if (callback(&entry, user)) { free(name); return ROM3DS_OK; }
            free(name);
            offset = next;
        }
    }
    return ROM3DS_OK;
}

rom3ds_result rom3ds_read(rom3ds *rom, const rom3ds_entry *file,
                         uint64_t offset, void *buffer, size_t length)
{
    if (!rom || !file || file->type != ROM3DS_FILE || (!buffer && length) ||
        !fits(offset, length, file->size))
        return ROM3DS_INVALID_ARGUMENT;
    if (!fits(file->data_offset, file->size, rom->level3_size - rom->data))
        return ROM3DS_INVALID_ARGUMENT;
    if (!length) return ROM3DS_OK;
    return read_at(rom, rom->level3 + rom->data + file->data_offset + offset, buffer, length);
}

const char *rom3ds_error_string(rom3ds_result result)
{
    switch (result) {
    case ROM3DS_OK: return "success";
    case ROM3DS_IO_ERROR: return "I/O error";
    case ROM3DS_INVALID_FORMAT: return "invalid or truncated 3DS image";
    case ROM3DS_ENCRYPTED: return "encrypted NCCH is not supported";
    case ROM3DS_UNSUPPORTED: return "unsupported format or encoding";
    case ROM3DS_LIMIT_EXCEEDED: return "resource limit exceeded";
    case ROM3DS_DECODE_ERROR: return "decoder error";
    case ROM3DS_NO_ROMFS: return "no RomFS in application partition";
    case ROM3DS_OUT_OF_MEMORY: return "out of memory";
    case ROM3DS_INVALID_ARGUMENT: return "invalid argument";
    default: return "unknown error";
    }
}
