#include "3dsarc.h"

#include <stdlib.h>
#include <string.h>

#define MAX_PATH_BYTES 1024
#define MAX_DEPTH 64
#define ENTRY_SIZE 12

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/* Appends the UTF-16LE string at `p` to `path`; returns 0 on bad input. */
static int append_name(const unsigned char *p, const unsigned char *end,
                       char *path, size_t *length)
{
    size_t n = *length;
    for (;;) {
        uint32_t c;
        if (end - p < 2) return 0;
        c = p[0] | (uint32_t)p[1] << 8;
        p += 2;
        if (c == 0) break;
        if (c >= 0xd800 && c < 0xdc00) {
            uint32_t low;
            if (end - p < 2) return 0;
            low = p[0] | (uint32_t)p[1] << 8;
            if (low < 0xdc00 || low > 0xdfff) return 0;
            p += 2;
            c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
        } else if (c >= 0xdc00 && c < 0xe000) {
            return 0;
        }
        if (c == '/' || c < 0x20 || c == 0x7f) return 0;
        if (n + 4 >= MAX_PATH_BYTES) return 0;
        if (c < 0x80) {
            path[n++] = (char)c;
        } else if (c < 0x800) {
            path[n++] = (char)(0xc0 | c >> 6);
            path[n++] = (char)(0x80 | (c & 0x3f));
        } else if (c < 0x10000) {
            path[n++] = (char)(0xe0 | c >> 12);
            path[n++] = (char)(0x80 | (c >> 6 & 0x3f));
            path[n++] = (char)(0x80 | (c & 0x3f));
        } else {
            path[n++] = (char)(0xf0 | c >> 18);
            path[n++] = (char)(0x80 | (c >> 12 & 0x3f));
            path[n++] = (char)(0x80 | (c >> 6 & 0x3f));
            path[n++] = (char)(0x80 | (c & 0x3f));
        }
    }
    if (n == *length) return 0;
    path[n] = '\0';
    *length = n;
    return 1;
}

rom3ds_result darc_list(const void *buffer, size_t size,
                        darc_callback callback, void *user)
{
    const unsigned char *p = buffer;
    uint32_t table, table_size, count, i;
    uint64_t names;
    char path[MAX_PATH_BYTES];
    uint32_t ends[MAX_DEPTH];
    size_t lengths[MAX_DEPTH];
    unsigned depth = 0;

    if (!buffer || !callback) return ROM3DS_INVALID_ARGUMENT;
    if (size < 0x1c || memcmp(p, "darc", 4) != 0 || p[4] != 0xff || p[5] != 0xfe ||
        u32(p + 4) >> 16 != 0x1c)
        return ROM3DS_INVALID_FORMAT;
    if (u32(p + 0xc) > size) return ROM3DS_INVALID_FORMAT;
    table = u32(p + 0x10);
    table_size = u32(p + 0x14);
    if (!fits(table, table_size, size) || table_size < ENTRY_SIZE)
        return ROM3DS_INVALID_FORMAT;

    /* The root entry's size field holds the total entry count. */
    if (u32(p + table) >> 24 != 1) return ROM3DS_INVALID_FORMAT;
    count = u32(p + table + 8);
    if (count == 0 || count > table_size / ENTRY_SIZE) return ROM3DS_INVALID_FORMAT;
    names = (uint64_t)table + (uint64_t)count * ENTRY_SIZE;
    path[0] = '\0';
    ends[0] = count;
    lengths[0] = 0;

    for (i = 1; i < count; i++) {
        const unsigned char *e = p + table + (size_t)i * ENTRY_SIZE;
        uint32_t flags = u32(e), a = u32(e + 4), b = u32(e + 8);
        uint64_t name = names + (flags & 0xffffff);
        size_t length;
        darc_entry entry;

        while (depth > 0 && i >= ends[depth]) depth--;
        length = lengths[depth];
        if (length) path[length++] = '/';
        if ((flags >> 24) > 1 || name >= table + (uint64_t)table_size ||
            !append_name(p + name, p + table + table_size, path, &length))
            return ROM3DS_INVALID_FORMAT;

        entry.path = path;
        entry.is_directory = (flags >> 24) == 1;
        entry.offset = 0;
        entry.size = 0;
        if (entry.is_directory) {
            if (b <= i || b > ends[depth] || depth + 1 >= MAX_DEPTH)
                return ROM3DS_INVALID_FORMAT;
            depth++;
            ends[depth] = b;
            lengths[depth] = length;
        } else {
            if (!fits(a, b, size)) return ROM3DS_INVALID_FORMAT;
            entry.offset = a;
            entry.size = b;
        }
        if (callback(&entry, user)) break;
    }
    return ROM3DS_OK;
}

rom3ds_result lz11_decompress(const void *buffer, size_t size, size_t max_size,
                              void **out, size_t *out_size)
{
    const unsigned char *src = buffer, *end;
    unsigned char *dst;
    uint64_t total;
    size_t pos = 0;

    if (!buffer || !out || !out_size) return ROM3DS_INVALID_ARGUMENT;
    *out = NULL;
    *out_size = 0;
    if (size < 4 || src[0] != 0x11) return ROM3DS_INVALID_FORMAT;
    total = src[1] | (uint32_t)src[2] << 8 | (uint32_t)src[3] << 16;
    src += 4;
    if (total == 0) {
        if (size < 8) return ROM3DS_INVALID_FORMAT;
        total = u32(src);
        src += 4;
    }
    if (total > max_size) return ROM3DS_INVALID_FORMAT;
    end = (const unsigned char *)buffer + size;
    dst = malloc(total ? (size_t)total : 1);
    if (!dst) return ROM3DS_OUT_OF_MEMORY;

    while (pos < total) {
        unsigned flags, bit;
        if (src >= end) goto invalid;
        flags = *src++;
        for (bit = 0; bit < 8 && pos < total; bit++, flags <<= 1) {
            if (!(flags & 0x80)) {
                if (src >= end) goto invalid;
                dst[pos++] = *src++;
            } else {
                size_t length, distance, k;
                unsigned kind;
                if (src >= end) goto invalid;
                kind = *src >> 4;
                if (kind == 0) {
                    if (end - src < 3) goto invalid;
                    length = ((src[0] & 0xfu) << 4 | src[1] >> 4) + 0x11;
                    distance = ((src[1] & 0xfu) << 8 | src[2]) + 1;
                    src += 3;
                } else if (kind == 1) {
                    if (end - src < 4) goto invalid;
                    length = ((src[0] & 0xfu) << 12 | (size_t)src[1] << 4 |
                              src[2] >> 4) + 0x111;
                    distance = ((src[2] & 0xfu) << 8 | src[3]) + 1;
                    src += 4;
                } else {
                    if (end - src < 2) goto invalid;
                    length = kind + 1;
                    distance = ((src[0] & 0xfu) << 8 | src[1]) + 1;
                    src += 2;
                }
                if (distance > pos || length > total - pos) goto invalid;
                for (k = 0; k < length; k++, pos++) dst[pos] = dst[pos - distance];
            }
        }
    }
    *out = dst;
    *out_size = pos;
    return ROM3DS_OK;

invalid:
    free(dst);
    return ROM3DS_INVALID_FORMAT;
}
