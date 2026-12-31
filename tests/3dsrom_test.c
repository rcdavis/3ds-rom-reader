#include "3dsrom.h"
#include "archive_fixture.h"
#include "bctex_fixture.h"
#include "cwav_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

static void put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void fixture(const char *path, int encrypted, int bad_file, int cycle)
{
    unsigned char image[0x3000] = {0};
    unsigned char *n = image + 0x200, *iv = image + 0x400, *l = image + 0x1400;
    unsigned char *dirs = l + 0x40, *files = l + 0x80;
    FILE *f;
    memcpy(image + 0x100, "NCSD", 4);
    put32(image + 0x120, 1);
    put32(image + 0x124, 23);
    memcpy(n + 0x100, "NCCH", 4);
    put32(n + 0x104, 23);
    n[0x18f] = encrypted ? 0 : 4;
    put32(n + 0x1b0, 1);
    put32(n + 0x1b4, 22);
    memcpy(iv, "IVFC", 4);
    put32(iv + 4, 0x10000);
    put32(iv + 8, 0x20);
    put32(iv + 0x44, 0x400);
    put32(iv + 0x4c, 12);
    put32(l, 0x28);
    put32(l + 0x0c, 0x40);
    put32(l + 0x10, 0x40);
    put32(l + 0x1c, 0x80);
    put32(l + 0x20, 0x40);
    put32(l + 0x24, 0xc0);
    put32(dirs + 4, UINT32_MAX);
    put32(dirs + 8, 24);
    put32(dirs + 12, UINT32_MAX);
    put32(dirs + 24, 0);
    put32(dirs + 28, cycle ? 24 : UINT32_MAX);
    put32(dirs + 32, UINT32_MAX);
    put32(dirs + 36, 0);
    put32(dirs + 44, 6);
    dirs[48] = 's'; dirs[50] = 'u'; dirs[52] = 'b';
    put32(files, 24);
    put32(files + 4, UINT32_MAX);
    put32(files + 8, bad_file ? 0x400 : 0);
    put32(files + 16, 5);
    put32(files + 28, 8);
    files[32] = 'x'; files[34] = 0xe9;
    files[36] = 0x3d; files[37] = 0xd8; files[38] = 0x00; files[39] = 0xde;
    memcpy(l + 0xc0, "hello", 5);
    f = fopen(path, "wb");
    CHECK(f != NULL);
    CHECK(fwrite(image, 1, sizeof(image), f) == sizeof(image));
    CHECK(fclose(f) == 0);
}

static void patch_byte(const char *path, long offset, unsigned char value)
{
    FILE *f = fopen(path, "r+b");
    CHECK(f != NULL);
    CHECK(fseek(f, offset, SEEK_SET) == 0);
    CHECK(fwrite(&value, 1, 1, f) == 1);
    CHECK(fclose(f) == 0);
}

static void texture_entry(unsigned char *p, uint32_t parent, uint32_t next,
                          const char *name)
{
    size_t i, length = strlen(name);
    put32(p, parent);
    put32(p + 4, next);
    put32(p + 28, (uint32_t)length * 2);
    for (i = 0; i < length; ++i) p[32 + i * 2] = (unsigned char)name[i];
}

static void texture_fixture(const char *path)
{
    unsigned char table[0x100] = {0};
    unsigned char value[4];
    FILE *f;
    fixture(path, 0, 0, 0);
    texture_entry(table, 0, 52, "ROOT.BCTEX");
    texture_entry(table + 52, 0, UINT32_MAX, "fake.bctex.bak");
    texture_entry(table + 112, 24, 168, "nested.bctex");
    texture_entry(table + 168, 24, UINT32_MAX, "readme.txt");
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    put32(value, sizeof(table));
    CHECK(fseek(f, 0x1400 + 0x20, SEEK_SET) == 0);
    CHECK(fwrite(value, 1, 4, f) == 4);
    put32(value, 0x180);
    CHECK(fwrite(value, 1, 4, f) == 4);
    put32(value, 0);
    CHECK(fseek(f, 0x1400 + 0x40 + 12, SEEK_SET) == 0);
    CHECK(fwrite(value, 1, 4, f) == 4);
    put32(value, 112);
    CHECK(fseek(f, 0x1400 + 0x40 + 36, SEEK_SET) == 0);
    CHECK(fwrite(value, 1, 4, f) == 4);
    CHECK(fseek(f, 0x1400 + 0x80, SEEK_SET) == 0);
    CHECK(fwrite(table, 1, sizeof(table), f) == sizeof(table));
    CHECK(fclose(f) == 0);
}

static void write_at(FILE *f, long offset, const void *data, size_t length)
{
    CHECK(fseek(f, offset, SEEK_SET) == 0);
    CHECK(fwrite(data, 1, length, f) == length);
}

/* The root directory holds one valid texture and one that is not a BCTEX. */
static void texture_info_fixture(const char *path)
{
    unsigned char table[0x80] = {0}, bctex[BCTEX_FIXTURE_SIZE], value[8] = {0};
    long level3 = 0x1400;
    FILE *f;
    fixture(path, 0, 0, 0);
    bctex_fixture(bctex);
    texture_entry(table, 0, 52, "good.bctex");
    put32(table + 16, BCTEX_FIXTURE_SIZE);
    texture_entry(table + 52, 0, UINT32_MAX, "bad.bctex");
    put32(table + 52 + 8, BCTEX_FIXTURE_SIZE);
    put32(table + 52 + 16, 5);
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    put32(value, sizeof(table));
    write_at(f, level3 + 0x20, value, 4);
    put32(value, 0x100);
    write_at(f, level3 + 0x24, value, 4);
    put32(value, 0);
    write_at(f, level3 + 0x40 + 12, value, 4);
    put32(value, UINT32_MAX);
    write_at(f, level3 + 0x40 + 36, value, 4);
    write_at(f, level3 + 0x80, table, sizeof(table));
    write_at(f, level3 + 0x100, bctex, sizeof(bctex));
    write_at(f, level3 + 0x100 + BCTEX_FIXTURE_SIZE, "hello", 5);
    CHECK(fclose(f) == 0);
}

static void video_fixture(const char *path)
{
    static const char *const names[] = {
        "GOOD.MOFLEX", "bad.moflex", "fake.moflex.bak", "nested.moflex"
    };
    unsigned char table[0x100] = {0}, video[64] = {0}, value[4];
    size_t offsets[4], at = 0, i;
    long level3 = 0x1400;
    FILE *f;

    fixture(path, 0, 0, 0);
    for (i = 0; i < 4; ++i) {
        size_t next = at + 32 + ((strlen(names[i]) * 2 + 3) & ~(size_t)3);
        offsets[i] = at;
        texture_entry(table + at, i == 3 ? 24 : 0,
                      i == 2 || i == 3 ? UINT32_MAX : (uint32_t)next, names[i]);
        put32(table + at + 8, i == 0 ? 0 : i == 1 ? 64 : i == 2 ? 69 : 74);
        put32(table + at + 16, i == 0 || i == 3 ? sizeof(video) : 5);
        at = next;
    }
    CHECK(at <= sizeof table);
    video[0] = 0x4c; video[1] = 0x32; video[13] = 63;
    video[14] = 1; video[15] = 12;
    video[19] = 30; video[21] = 1; video[22] = 1; video[23] = 0x90; video[25] = 0xf0;
    video[28] = 2; video[29] = 6; video[30] = 1; video[31] = 2;
    video[33] = 0xbb; video[34] = 0x7f; video[35] = 1;
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    put32(value, sizeof table);
    write_at(f, level3 + 0x20, value, 4);
    put32(value, 0x180);
    write_at(f, level3 + 0x24, value, 4);
    put32(value, 0);
    write_at(f, level3 + 0x40 + 12, value, 4);
    put32(value, (uint32_t)offsets[3]);
    write_at(f, level3 + 0x40 + 36, value, 4);
    write_at(f, level3 + 0x80, table, sizeof table);
    write_at(f, level3 + 0x180, video, sizeof video);
    write_at(f, level3 + 0x180 + 64, "hellohello", 10);
    memmove(video + 29, video + 28, 35);
    video[14] = 3; video[15] = 13; video[17] = 7; video[28] = 5;
    video[37] = 4; video[38] = 2; video[39] = 2; video[40] = 0;
    video[41] = 9; video[42] = 1; video[43] = 3;
    video[44] = 0; video[45] = 0;
    write_at(f, level3 + 0x180 + 74, video, sizeof video);
    CHECK(fclose(f) == 0);
}

static void moflex_test_bits(unsigned char *data, unsigned *position, uint32_t value,
                             unsigned count)
{
    unsigned i;
    for (i = 0; i < count; ++i) {
        unsigned bit = count - i - 1;
        if (bit < 32 && ((value >> bit) & 1))
            data[*position / 8] |= (unsigned char)(0x80 >> (*position % 8));
        ++*position;
    }
}

static size_t moflex_test_audio_fragment(unsigned char *out, const unsigned char *data,
                                          size_t size, int end)
{
    unsigned pos = 0;
    memset(out, 0, size + 8);
    moflex_test_bits(out, &pos, 1, 2);
    moflex_test_bits(out, &pos, 2, 2);
    moflex_test_bits(out, &pos, (unsigned)end, 1);
    if (end) {
        moflex_test_bits(out, &pos, 1, 1);
        moflex_test_bits(out, &pos, 0, 1);
        moflex_test_bits(out, &pos, 0, 1);
        moflex_test_bits(out, &pos, 1, 1);
        moflex_test_bits(out, &pos, 10000, 28);
    }
    moflex_test_bits(out, &pos, (uint32_t)size - 1, 13);
    pos = (pos + 7) / 8;
    memcpy(out + pos, data, size);
    return pos + size;
}

static void video_export_fixture(const char *path)
{
    /* Four synthetic 16x16 frames: left/right/left/right, 60 stored frames/s. */
    static const unsigned char video[] = {
        0x4c, 0x32, 0xaa, 0xab, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x0f, 0xff, 0x03, 0x0d, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x01, 0x00, 0x10,
        0x00, 0x10, 0x01, 0x01, 0x00, 0x04, 0x02, 0x01, 0x00, 0x00, 0x00, 0x15,
        0xf2, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x02, 0x00, 0x00, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x6a, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x6b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x82, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xbe, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4c,
        0x32, 0xaa, 0xab, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x0f,
        0xff, 0x03, 0x0d, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x01, 0x00, 0x10, 0x00,
        0x10, 0x01, 0x01, 0x00, 0x04, 0x02, 0x01, 0x00, 0x00, 0x00, 0x0d, 0xb2,
        0x00, 0x00, 0x00, 0x00, 0x0f, 0x01, 0xef, 0x83, 0x6b, 0x7e, 0xe0, 0x83,
        0x6b, 0x7e, 0xe0, 0x1f, 0x6c, 0xf3, 0x03, 0x00, 0x40, 0x00, 0x0d, 0xba,
        0x00, 0x00, 0x00, 0x00, 0x0f, 0xe0, 0x10, 0xc1, 0xb5, 0x3f, 0xf0, 0xc1,
        0x8d, 0x3f, 0xf0, 0x0f, 0x8e, 0xfc, 0x81, 0x00, 0x60, 0x00, 0x4c, 0x32,
        0x28, 0x9c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x82, 0x36, 0x0f, 0xff,
        0x03, 0x0d, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x01, 0x00, 0x10, 0x00, 0x10,
        0x01, 0x01, 0x00, 0x04, 0x02, 0x01, 0x00, 0x00, 0x00, 0x11, 0xb2, 0x00,
        0x00, 0x00, 0x00, 0x0f, 0x02, 0xef, 0x0f, 0xee, 0xfc, 0x81, 0xde, 0xf7,
        0xf8, 0xe0, 0xcf, 0x1f, 0xc0, 0x07, 0x70, 0xfe, 0x00, 0x11, 0xba, 0x00,
        0x00, 0x00, 0x00, 0x0f, 0xe0, 0x10, 0xc1, 0xb5, 0x3f, 0xf0, 0xc1, 0xd9,
        0x3f, 0xf0, 0x0f, 0xda, 0xfe, 0x81, 0x00, 0xc0, 0x00
    };
    unsigned char table[0x240] = {0}, right_video[sizeof video], mono_video[sizeof video], value[4];
    unsigned char audio_video[sizeof video + 300] = {0}, pcm[264] = {0};
    static const unsigned char audio_descriptor[] = {2, 6, 2, 1, 0, 0x5d, 0xbf, 1};
    size_t audio_size, fast_size, broken_offset;
    long level3 = 0x1400;
    FILE *f;
    fixture(path, 0, 0, 0);
    texture_entry(table, 0, 60, "stereo.moflex");
    put32(table + 16, sizeof video);
    texture_entry(table + 60, 0, 116, "right.moflex");
    put32(table + 60 + 8, sizeof video);
    put32(table + 60 + 16, sizeof video);
    texture_entry(table + 116, 0, 172, "mono.moflex");
    put32(table + 116 + 8, 2 * sizeof video);
    put32(table + 116 + 16, sizeof video);
    texture_entry(table + 172, 0, 228, "odd.moflex");
    put32(table + 172 + 16, 249);
    memcpy(right_video, video, sizeof video);
    right_video[28] = right_video[135] = right_video[218] = 1;
    right_video[18] = right_video[125] = right_video[208] = 0xea;
    right_video[19] = right_video[126] = right_video[209] = 0x24;
    right_video[20] = right_video[127] = right_video[210] = 0x03;
    right_video[21] = right_video[128] = right_video[211] = 0xe8;
    memcpy(mono_video, video, sizeof video);
    mono_video[14] = mono_video[121] = mono_video[204] = 1;
    mono_video[117] = 0x13;
    mono_video[118] = 0x89;
    memcpy(audio_video, mono_video, 29);
    memcpy(audio_video + 29, audio_descriptor, sizeof audio_descriptor);
    memcpy(audio_video + 37, mono_video + 29, 77);
    audio_size = 114;
    pcm[2] = 0xe8; pcm[3] = 0x03;
    pcm[6] = 0x18; pcm[7] = 0xfc;
    audio_size += moflex_test_audio_fragment(audio_video + audio_size, pcm, 100, 0);
    audio_size += moflex_test_audio_fragment(audio_video + audio_size, pcm + 100, 164, 1);
    memcpy(audio_video + audio_size, mono_video + 106, sizeof video - 106);
    audio_size += sizeof video - 106;
    CHECK(audio_size <= sizeof audio_video);
    texture_entry(table + 228, 0, 284, "audio.moflex");
    put32(table + 228 + 8, 3 * sizeof video);
    put32(table + 228 + 16, (uint32_t)audio_size);
    texture_entry(table + 284, 0, 348, "bad-audio.moflex");
    put32(table + 284 + 8, (uint32_t)(3 * sizeof video + audio_size));
    put32(table + 284 + 16, (uint32_t)audio_size);
    texture_entry(table + 348, 0, 400, "pcm.moflex");
    put32(table + 348 + 8, (uint32_t)(3 * sizeof video + 2 * audio_size));
    put32(table + 348 + 16, (uint32_t)audio_size);
    texture_entry(table + 400, 0, 456, "fast.moflex");
    put32(table + 400 + 8, (uint32_t)(3 * sizeof video + 3 * audio_size));
    texture_entry(table + 456, 0, UINT32_MAX, "broken.moflex");
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    put32(value, 0x1c00);
    write_at(f, 0x400 + 0x44, value, 4);
    put32(value, sizeof table);
    write_at(f, level3 + 0x20, value, 4);
    put32(value, 0x2c0);
    write_at(f, level3 + 0x24, value, 4);
    put32(value, 0);
    write_at(f, level3 + 0x40 + 12, value, 4);
    put32(value, UINT32_MAX);
    write_at(f, level3 + 0x40 + 36, value, 4);
    write_at(f, level3 + 0x80, table, sizeof table);
    write_at(f, level3 + 0x2c0, video, sizeof video);
    write_at(f, level3 + 0x2c0 + sizeof video, right_video, sizeof right_video);
    write_at(f, level3 + 0x2c0 + 2 * sizeof video, mono_video, sizeof mono_video);
    write_at(f, level3 + 0x2c0 + 3 * sizeof video, audio_video, audio_size);
    audio_video[32] = 99;
    write_at(f, level3 + 0x2c0 + 3 * sizeof video + audio_size, audio_video, audio_size);
    audio_video[32] = 2;
    write_at(f, level3 + 0x2c0 + 3 * sizeof video + 2 * audio_size, audio_video, audio_size);
    audio_video[32] = 0;
    memset(pcm, 0, sizeof pcm);
    fast_size = 114;
    fast_size += moflex_test_audio_fragment(audio_video + fast_size, pcm, 30, 0);
    fast_size += moflex_test_audio_fragment(audio_video + fast_size, pcm + 30, 50, 1);
    memcpy(audio_video + fast_size, mono_video + 106, sizeof video - 106);
    fast_size += sizeof video - 106;
    put32(value, (uint32_t)fast_size);
    write_at(f, level3 + 0x80 + 400 + 16, value, 4);
    write_at(f, level3 + 0x2c0 + 3 * sizeof video + 3 * audio_size, audio_video, fast_size);
    broken_offset = 3 * sizeof video + 3 * audio_size + fast_size;
    put32(value, (uint32_t)broken_offset);
    write_at(f, level3 + 0x80 + 456 + 8, value, 4);
    put32(value, (uint32_t)audio_size);
    write_at(f, level3 + 0x80 + 456 + 16, value, 4);
    audio_video[32] = 1;
    pcm[0] = 89;
    fast_size = 114;
    fast_size += moflex_test_audio_fragment(audio_video + fast_size, pcm, 100, 0);
    fast_size += moflex_test_audio_fragment(audio_video + fast_size, pcm + 100, 164, 1);
    memcpy(audio_video + fast_size, mono_video + 106, sizeof video - 106);
    fast_size += sizeof video - 106;
    CHECK(fast_size == audio_size);
    write_at(f, level3 + 0x2c0 + broken_offset, audio_video, audio_size);
    CHECK(fclose(f) == 0);
}

/* Root files: a model, the same model nested in a DARC and an LZ11 DARC, and a bad DARC. */
static void models_fixture(const char *path)
{
    static const char *const names[] = {"model.bcres", "pack.arc", "pack.zrc", "bad.arc"};
    unsigned char table[0x100] = {0}, data[0x800] = {0}, value[8] = {0};
    unsigned char model[MODEL_FIXTURE_SIZE], inner[0x400] = {0}, outer[0x600] = {0};
    size_t sizes[4], offsets[4], entry = 0, used = 0, i, inner_size, outer_size;
    long level3 = 0x1400;
    FILE *f;

    fixture(path, 0, 0, 0);
    model_fixture(model);
    inner_size = darc_wrap(inner, "x", "m.bcres", model, sizeof(model));
    outer_size = darc_wrap(outer, "d", "n.arc", inner, inner_size);
    sizes[0] = sizeof(model);
    sizes[1] = outer_size;
    sizes[3] = 5;
    memcpy(data, model, sizes[0]);
    offsets[0] = 0;
    memcpy(data + 0x200, outer, outer_size);
    offsets[1] = 0x200;
    offsets[2] = 0x200 + ((outer_size + 15) & ~(size_t)15);
    sizes[2] = lz11_literal(data + offsets[2], outer, outer_size);
    offsets[3] = offsets[2] + ((sizes[2] + 15) & ~(size_t)15);
    memcpy(data + offsets[3], "hello", 5);
    used = offsets[3] + 5;
    CHECK(used <= sizeof(data));

    for (i = 0; i < 4; ++i) {
        size_t next = entry + 32 + ((strlen(names[i]) * 2 + 3) & ~(size_t)3);
        texture_entry(table + entry, 0, i == 3 ? UINT32_MAX : (uint32_t)next, names[i]);
        put32(table + entry + 8, (uint32_t)offsets[i]);
        put32(table + entry + 16, (uint32_t)sizes[i]);
        entry = next;
    }
    CHECK(entry <= sizeof(table));
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    put32(value, sizeof(table));
    write_at(f, level3 + 0x20, value, 4);
    put32(value, 0x180);
    write_at(f, level3 + 0x24, value, 4);
    put32(value, 0);
    write_at(f, level3 + 0x40 + 12, value, 4);
    put32(value, UINT32_MAX);
    write_at(f, level3 + 0x40 + 36, value, 4);
    write_at(f, level3 + 0x80, table, sizeof(table));
    write_at(f, level3 + 0x180, data, used);
    put32(value, 0x1000);
    write_at(f, 0x400 + 0x44, value, 4);
    CHECK(fclose(f) == 0);
}

/* Root files: a named sound archive loose and an unnamed one inside a DARC. */
static void waves_fixture(const char *path, int loop)
{
    static const char *const names[] = {"game.bcsar", "pack.arc"};
    unsigned char table[0x100] = {0}, data[0x800] = {0}, value[4];
    unsigned char csar[CSAR_FIXTURE_SIZE];
    size_t sizes[2], entry = 0, i;
    long level3 = 0x1400;
    FILE *f;

    fixture(path, 0, 0, 0);
    csar_named_fixture(data);
    if (loop) data[0x188 + 0x68 + 0x49] = 1;
    sizes[0] = NAMED_CSAR_FIXTURE_SIZE;
    csar_wave_fixture(csar);
    sizes[1] = darc_wrap(data + 0x400, "s", "a.snd", csar, sizeof csar);
    for (i = 0; i < 2; ++i) {
        size_t next = entry + 32 + ((strlen(names[i]) * 2 + 3) & ~(size_t)3);
        texture_entry(table + entry, 0, i == 1 ? UINT32_MAX : (uint32_t)next, names[i]);
        put32(table + entry + 8, (uint32_t)(i * 0x400));
        put32(table + entry + 16, (uint32_t)sizes[i]);
        entry = next;
    }
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    put32(value, sizeof(table));
    write_at(f, level3 + 0x20, value, 4);
    put32(value, 0x180);
    write_at(f, level3 + 0x24, value, 4);
    put32(value, 0);
    write_at(f, level3 + 0x40 + 12, value, 4);
    put32(value, UINT32_MAX);
    write_at(f, level3 + 0x40 + 36, value, 4);
    write_at(f, level3 + 0x80, table, sizeof(table));
    write_at(f, level3 + 0x180, data, sizeof(data));
    put32(value, 0x1000);
    write_at(f, 0x400 + 0x44, value, 4);
    CHECK(fclose(f) == 0);
}

struct state { rom3ds_entry file; rom3ds_directory dir; int count; };
static int collect(const rom3ds_entry *entry, void *user)
{
    struct state *s = user;
    ++s->count;
    if (entry->type == ROM3DS_DIRECTORY) {
        CHECK(strcmp(entry->name, "sub") == 0);
        s->dir = entry->directory;
    } else {
        CHECK(strcmp(entry->name, "x\xc3\xa9\xf0\x9f\x98\x80") == 0);
        s->file = *entry;
        s->file.name = NULL;
    }
    return 0;
}

struct walk_state { rom3ds *rom; unsigned long files, dirs; unsigned depth; };
static int walk(const rom3ds_entry *entry, void *user)
{
    struct walk_state *s = user;
    if (entry->type == ROM3DS_DIRECTORY) {
        CHECK(s->depth < 100);
        ++s->dirs;
        ++s->depth;
        CHECK(rom3ds_list(s->rom, entry->directory, walk, s) == ROM3DS_OK);
        --s->depth;
    } else {
        unsigned char byte;
        ++s->files;
        if (entry->size) CHECK(rom3ds_read(s->rom, entry, 0, &byte, 1) == ROM3DS_OK);
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *path = "3dsrom-test-fixture.3ds";
    rom3ds *rom = NULL;
    struct state s = {0};
    char buffer[5];
    if (argc == 3 && strcmp(argv[1], "--make-cli-fixtures") == 0) {
        char path_buffer[4096];
        int n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-valid.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        fixture(path_buffer, 0, 0, 0);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-encrypted.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        fixture(path_buffer, 1, 0, 0);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-corrupt.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        fixture(path_buffer, 0, 1, 0);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-cycle.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        fixture(path_buffer, 0, 0, 1);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-textures.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        texture_fixture(path_buffer);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-texture-info.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        texture_info_fixture(path_buffer);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-videos.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        video_fixture(path_buffer);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-export-video.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        video_export_fixture(path_buffer);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-models.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        models_fixture(path_buffer);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-waves.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        waves_fixture(path_buffer, 0);
        n = snprintf(path_buffer, sizeof(path_buffer), "%s/cli-loop-effect.3ds", argv[2]);
        CHECK(n > 0 && (size_t)n < sizeof(path_buffer));
        waves_fixture(path_buffer, 1);
        return 0;
    }
    if (argc == 2) {
        struct walk_state w = {0};
        CHECK(rom3ds_open(argv[1], &w.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(w.rom, ROM3DS_ROOT, walk, &w) == ROM3DS_OK);
        printf("Read %lu files in %lu directories\n", w.files, w.dirs);
        CHECK(w.files > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    fixture(path, 0, 0, 0);
    CHECK(rom3ds_open(path, &rom) == ROM3DS_OK);
    CHECK(rom3ds_list(rom, ROM3DS_ROOT, collect, &s) == ROM3DS_OK);
    CHECK(s.count == 1 && s.dir == 24);
    CHECK(rom3ds_list(rom, s.dir, collect, &s) == ROM3DS_OK);
    CHECK(s.count == 2 && s.file.size == 5);
    CHECK(rom3ds_read(rom, &s.file, 0, buffer, sizeof(buffer)) == ROM3DS_OK);
    CHECK(memcmp(buffer, "hello", 5) == 0);
    CHECK(rom3ds_read(rom, &s.file, 2, buffer, 3) == ROM3DS_OK);
    CHECK(memcmp(buffer, "llo", 3) == 0);
    CHECK(rom3ds_read(rom, &s.file, 4, buffer, 2) == ROM3DS_INVALID_ARGUMENT);
    rom3ds_close(rom);

    fixture(path, 1, 0, 0);
    CHECK(rom3ds_open(path, &rom) == ROM3DS_ENCRYPTED && rom == NULL);
    fixture(path, 0, 1, 0);
    CHECK(rom3ds_open(path, &rom) == ROM3DS_OK);
    CHECK(rom3ds_list(rom, 24, collect, &s) == ROM3DS_INVALID_FORMAT);
    rom3ds_close(rom);
    fixture(path, 0, 0, 1);
    CHECK(rom3ds_open(path, &rom) == ROM3DS_OK);
    CHECK(rom3ds_list(rom, ROM3DS_ROOT, collect, &s) == ROM3DS_INVALID_FORMAT);
    rom3ds_close(rom);
    fixture(path, 0, 0, 0);
    patch_byte(path, 0x1400 + 0x80 + 37, 0xdc);
    CHECK(rom3ds_open(path, &rom) == ROM3DS_OK);
    CHECK(rom3ds_list(rom, 24, collect, &s) == ROM3DS_INVALID_FORMAT);
    rom3ds_close(rom);
    fixture(path, 0, 0, 0);
    patch_byte(path, 0x200 + 0x1b0, 0);
    CHECK(rom3ds_open(path, &rom) == ROM3DS_NO_ROMFS && rom == NULL);
    fixture(path, 0, 0, 0);
    patch_byte(path, 0x100, 0);
    CHECK(rom3ds_open(path, &rom) == ROM3DS_INVALID_FORMAT && rom == NULL);
    CHECK(remove(path) == 0);
    return 0;
}
