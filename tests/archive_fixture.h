#ifndef ARCHIVE_FIXTURE_H
#define ARCHIVE_FIXTURE_H

#include <stdint.h>
#include <string.h>

#define MODEL_FIXTURE_SIZE 0xdc

static void arc_put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

/* A CGFX container holding a single model named "Mdl". */
static void model_fixture(unsigned char *b)
{
    memset(b, 0, MODEL_FIXTURE_SIZE);
    memcpy(b, "CGFX", 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x14;
    arc_put32(b + 8, 0x05000000);
    arc_put32(b + 0xc, MODEL_FIXTURE_SIZE);
    arc_put32(b + 0x10, 1);
    memcpy(b + 0x14, "DATA", 4);
    arc_put32(b + 0x18, 0x88);
    arc_put32(b + 0x1c, 1);
    arc_put32(b + 0x20, 0x7c);
    memcpy(b + 0x9c, "DICT", 4);
    arc_put32(b + 0xa0, 0x34);
    arc_put32(b + 0xa4, 1);
    arc_put32(b + 0xc0, 0x18);
    arc_put32(b + 0xc4, 4);
    memcpy(b + 0xcc, "CMDL", 4);
    arc_put32(b + 0xd4, 4);
    memcpy(b + 0xd8, "Mdl", 4);
}

static size_t arc_name(unsigned char *p, const char *name)
{
    size_t i, length = strlen(name);
    for (i = 0; i < length; ++i) p[i * 2] = (unsigned char)name[i];
    return (length + 1) * 2;
}

/*
 * Builds a DARC holding directory `dir` with one file `file`. `out` must be
 * zeroed and large enough; returns the archive size.
 */
static size_t darc_wrap(unsigned char *out, const char *dir, const char *file,
                        const void *data, size_t size)
{
    unsigned char *entries = out + 0x1c, *names = entries + 3 * 12;
    size_t used = 2, dir_name, file_name, table_size, data_at;

    dir_name = used;
    used += arc_name(names + used, dir);
    file_name = used;
    used += arc_name(names + used, file);
    table_size = 3 * 12 + used;
    data_at = (0x1c + table_size + 3) & ~(size_t)3;

    memcpy(out, "darc", 4);
    out[4] = 0xff; out[5] = 0xfe; out[6] = 0x1c;
    arc_put32(out + 8, 0x01000000);
    arc_put32(out + 0xc, (uint32_t)(data_at + size));
    arc_put32(out + 0x10, 0x1c);
    arc_put32(out + 0x14, (uint32_t)table_size);
    arc_put32(out + 0x18, (uint32_t)data_at);
    arc_put32(entries, 0x01000000);
    arc_put32(entries + 8, 3);
    arc_put32(entries + 12, 0x01000000 | (uint32_t)dir_name);
    arc_put32(entries + 20, 3);
    arc_put32(entries + 24, (uint32_t)file_name);
    arc_put32(entries + 28, (uint32_t)data_at);
    arc_put32(entries + 32, (uint32_t)size);
    memcpy(out + data_at, data, size);
    return data_at + size;
}

/* An LZ11 stream that stores every byte as a literal; size must be below 2^24. */
static size_t lz11_literal(unsigned char *out, const unsigned char *data, size_t size)
{
    size_t i, pos = 4;
    out[0] = 0x11;
    out[1] = (unsigned char)size;
    out[2] = (unsigned char)(size >> 8);
    out[3] = (unsigned char)(size >> 16);
    for (i = 0; i < size; ++i) {
        if (i % 8 == 0) out[pos++] = 0;
        out[pos++] = data[i];
    }
    return pos;
}

#endif
