#include "3dsbctex.h"
#include "bctex_fixture.h"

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

static void expect_invalid(const unsigned char *b, size_t size)
{
    bctex_info info;
    CHECK(bctex_parse(b, size, &info) == ROM3DS_INVALID_FORMAT);
    CHECK(info.name == NULL && info.data == NULL && info.width == 0);
}

static void test_synthetic(void)
{
    unsigned char b[BCTEX_FIXTURE_SIZE], copy[BCTEX_FIXTURE_SIZE];
    bctex_info info;
    size_t i;

    bctex_fixture(b);
    CHECK(bctex_parse(b, sizeof(b), &info) == ROM3DS_OK);
    CHECK(strcmp(info.name, "Tex") == 0);
    CHECK(info.width == 8 && info.height == 8 && info.mip_levels == 1);
    CHECK(info.format == BCTEX_ETC1A4 && info.texture_count == 1);
    CHECK(info.data == b + 0x180 && info.data_size == 0x40 && info.data[0] == 0xaa);
    CHECK(strcmp(bctex_format_name(info.format), "ETC1A4") == 0);
    CHECK(strcmp(bctex_format_name((bctex_format)99), "unknown") == 0);
    CHECK(bctex_parse(NULL, 0, &info) == ROM3DS_INVALID_ARGUMENT);
    CHECK(bctex_parse(b, sizeof(b), NULL) == ROM3DS_INVALID_ARGUMENT);

    for (i = 0; i < sizeof(b); ++i) expect_invalid(b, i);

    memcpy(copy, b, sizeof(b)); copy[0] = 'X'; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[4] = 0xfe; copy[5] = 0xff;
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); memcpy(copy + 0x14, "NOPE", 4);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x24, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xa4, 2); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); memcpy(copy + 0xcc, "XXXX", 4);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xfc, 14); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xe4, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xf0, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xe4, 0x10000000);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x10c, 0x3f); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x10c, 0x41); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x110, 0x10000);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xd4, 0xffffffff);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); memset(copy + 0x124, 'a', BCTEX_FIXTURE_SIZE - 0x124);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xc, BCTEX_FIXTURE_SIZE + 1);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xc, 0x20); expect_invalid(copy, sizeof(copy));

    /* Two mip levels need 64 + 64 bytes once padded to 8x8 tiles. */
    memcpy(copy, b, sizeof(b)); put32(copy + 0xf0, 2); expect_invalid(copy, sizeof(copy));
}

struct walk { rom3ds *rom; unsigned long parsed; unsigned depth; };

static int walk_entry(const rom3ds_entry *entry, void *user)
{
    struct walk *w = user;
    size_t length = strlen(entry->name);
    if (entry->type == ROM3DS_DIRECTORY) {
        ++w->depth;
        CHECK(w->depth < 100);
        CHECK(rom3ds_list(w->rom, entry->directory, walk_entry, w) == ROM3DS_OK);
        --w->depth;
    } else if (length > 6 && strcmp(entry->name + length - 6, ".bctex") == 0) {
        bctex_info info;
        uint32_t level;
        unsigned char *buffer = malloc(entry->size);
        CHECK(buffer != NULL);
        CHECK(rom3ds_read(w->rom, entry, 0, buffer, entry->size) == ROM3DS_OK);
        CHECK(bctex_parse(buffer, entry->size, &info) == ROM3DS_OK);
        CHECK(info.name[0] != '\0');
        for (level = 0; level < info.mip_levels; ++level) {
            uint32_t width, height;
            unsigned char *rgba;
            CHECK(bctex_level_dimensions(&info, level, &width, &height) == ROM3DS_OK);
            rgba = malloc((size_t)width * height * 4);
            CHECK(rgba != NULL);
            CHECK(bctex_decode(&info, level, rgba, (size_t)width * height * 4) == ROM3DS_OK);
            free(rgba);
        }
        free(buffer);
        ++w->parsed;
    }
    return 0;
}

static void test_cube_map(void)
{
    unsigned char b[BCTEX_FIXTURE_SIZE + 6 * 16 + 0x40] = {0}, copy[sizeof(b)];
    bctex_info info;
    const size_t pixels = BCTEX_FIXTURE_SIZE + 6 * 16;
    unsigned face;

    bctex_fixture(b);
    fixture_put32(b + 0xc, sizeof(b));
    fixture_put32(b + 0xc8, 0x20000009);
    for (face = 0; face < 6; ++face) {
        size_t entry = BCTEX_FIXTURE_SIZE + face * 16, field = 0xc8 + 0x38 + face * 4;
        fixture_put32(b + field, (uint32_t)(entry - field));
        fixture_put32(b + entry, 8);
        fixture_put32(b + entry + 4, 8);
        fixture_put32(b + entry + 8, 0x40);
        fixture_put32(b + entry + 0xc, (uint32_t)(pixels - (entry + 0xc)));
    }
    CHECK(bctex_parse(b, sizeof(b), &info) == ROM3DS_OK);
    CHECK(info.face_count == 6 && info.width == 8 && info.data == b + pixels);
    CHECK(info.data_size == 0x40);

    /* A face too small for the declared size, or outside the file, is rejected. */
    memcpy(copy, b, sizeof(b));
    fixture_put32(copy + BCTEX_FIXTURE_SIZE + 5 * 16 + 8, 0x10);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b));
    fixture_put32(copy + 0xc8 + 0x38 + 4 * 4, 0x1000);
    expect_invalid(copy, sizeof(copy));
}

static bctex_info raw_info(const unsigned char *data, size_t size, uint32_t w, uint32_t h,
                           uint32_t levels, bctex_format format)
{
    bctex_info info;
    memset(&info, 0, sizeof info);
    info.data = data;
    info.data_size = size;
    info.width = w;
    info.height = h;
    info.mip_levels = levels;
    info.texture_count = 1;
    info.face_count = 1;
    info.format = format;
    return info;
}

static void test_decode(void)
{
    unsigned char data[1024], out[16 * 16 * 4];
    unsigned x, y, i;
    uint32_t w, h;
    bctex_info info;

    /* L8: texels are stored in 8x8 tiles, in Z order inside a tile. */
    for (i = 0; i < 128; ++i) data[i] = (unsigned char)i;
    info = raw_info(data, 128, 16, 8, 1, BCTEX_L8);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    for (y = 0; y < 8; ++y) {
        for (x = 0; x < 16; ++x) {
            unsigned z = 0, bit, expected;
            for (bit = 0; bit < 3; ++bit)
                z |= ((x >> bit & 1) << (2 * bit)) | ((y >> bit & 1) << (2 * bit + 1));
            expected = (x / 8) * 64 + z;
            CHECK(out[(y * 16 + x) * 4] == expected && out[(y * 16 + x) * 4 + 1] == expected);
            CHECK(out[(y * 16 + x) * 4 + 3] == 255);
        }
    }

    /* A second mip level starts after the padded first one. */
    memset(data, 0, sizeof data);
    data[256] = 77;
    info = raw_info(data, 256 + 64, 16, 16, 2, BCTEX_L8);
    CHECK(bctex_level_dimensions(&info, 1, &w, &h) == ROM3DS_OK && w == 8 && h == 8);
    CHECK(bctex_level_dimensions(&info, 2, &w, &h) == ROM3DS_INVALID_ARGUMENT);
    CHECK(bctex_decode(&info, 1, out, 8 * 8 * 4) == ROM3DS_OK && out[0] == 77);
    CHECK(bctex_decode(&info, 1, out, 8 * 8 * 4 - 1) == ROM3DS_INVALID_ARGUMENT);
    CHECK(bctex_decode(&info, 2, out, sizeof out) == ROM3DS_INVALID_ARGUMENT);
    info.data_size = 256 + 63;
    CHECK(bctex_decode(&info, 1, out, sizeof out) == ROM3DS_INVALID_FORMAT);

    /* Channel layouts. */
    memset(data, 0, sizeof data);
    data[0] = 0x11; data[1] = 0x22; data[2] = 0x33; data[3] = 0x44; /* A B G R */
    info = raw_info(data, 256, 8, 8, 1, BCTEX_RGBA8);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[0] == 0x44 && out[1] == 0x33 && out[2] == 0x22 && out[3] == 0x11);

    memset(data, 0, sizeof data);
    data[0] = 0x00; data[1] = 0xf8;
    info = raw_info(data, 128, 8, 8, 1, BCTEX_RGB565);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[0] == 255 && out[1] == 0 && out[2] == 0 && out[3] == 255);

    data[0] = 0x0f; data[1] = 0xf0; /* R 15, G 0, B 0, A 15 for RGBA4 */
    info = raw_info(data, 128, 8, 8, 1, BCTEX_RGBA4);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[0] == 255 && out[1] == 0 && out[2] == 0 && out[3] == 255);

    data[0] = 0x80; data[1] = 0x40; /* alpha, luminance */
    info = raw_info(data, 128, 8, 8, 1, BCTEX_LA8);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[0] == 0x40 && out[2] == 0x40 && out[3] == 0x80);

    /* 4-bit formats hold the first texel in the low nibble. */
    memset(data, 0, sizeof data);
    data[0] = 0xf1;
    info = raw_info(data, 32, 8, 8, 1, BCTEX_L4);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[0] == 17 && out[4] == 255);
    info = raw_info(data, 32, 8, 8, 1, BCTEX_A4);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[3] == 17 && out[7] == 255 && out[0] == 0);

    /* ETC1, individual mode: base 0x88 -> 136, table 0 modifiers +-2 and +-8. */
    memset(data, 0, sizeof data);
    for (i = 0; i < 4; ++i) {
        unsigned char *block = data + i * 8;
        block[5] = block[6] = block[7] = 0x88;
        block[7] = (unsigned char)((i + 1) << 4 | 8);
    }
    data[0] = 1; data[2] = 1; /* bits 0 and 16: texel (0, 0) uses index 3 */
    info = raw_info(data, 32, 8, 8, 1, BCTEX_ETC1);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[1] == 136 - 8 && out[2] == 136 - 8 && out[3] == 255);
    CHECK(out[(1 * 8 + 1) * 4 + 1] == 136 + 2);
    /* Blocks run top-left, top-right, bottom-left, bottom-right. */
    CHECK(out[(0 * 8 + 4) * 4] == 17 * 2 + 2);
    CHECK(out[(4 * 8 + 0) * 4] == 17 * 3 + 2);
    CHECK(out[(4 * 8 + 4) * 4] == 17 * 4 + 2);

    /* ETC1 differential mode with the flip bit clear: left and right halves differ. */
    memset(data, 0, sizeof data);
    data[7] = 0x81; /* red: base 16, delta +1 */
    data[4] = 0x02; /* differential mode */
    info = raw_info(data, 32, 8, 8, 1, BCTEX_ETC1);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[0] == 134 && out[1] == 2 && out[2] == 2);
    CHECK(out[2 * 4] == 142);

    /* ETC1A4: the alpha word comes first, one nibble per texel, column by column. */
    memset(data, 0, sizeof data);
    data[0] = 0x0f;
    info = raw_info(data, 64, 8, 8, 1, BCTEX_ETC1A4);
    CHECK(bctex_decode(&info, 0, out, sizeof out) == ROM3DS_OK);
    CHECK(out[3] == 255 && out[8 * 4 + 3] == 0 && out[4 + 3] == 0);
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        struct walk w = {0};
        CHECK(rom3ds_open(argv[1], &w.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(w.rom, ROM3DS_ROOT, walk_entry, &w) == ROM3DS_OK);
        printf("Parsed %lu textures\n", w.parsed);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_synthetic();
    test_cube_map();
    test_decode();
    return 0;
}
