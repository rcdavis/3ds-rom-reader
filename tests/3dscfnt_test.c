#include "3dsarc.h"
#include "3dscfnt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FIXTURE_SIZE 0xa4

struct walk {
    rom3ds *rom;
    unsigned long parsed;
};

static void put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void put16(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
}

/*
 * One 4x4 A4 sheet, widths for glyphs 0 and 1, and two character maps: a table
 * mapping 'A' to glyph 1 (and 'B' to nothing), then 'a' and 'b' directly to
 * glyphs 1 and 2.
 */
static void fixture(unsigned char *b)
{
    memset(b, 0, FIXTURE_SIZE);
    memcpy(b, "CFNT", 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x14;
    put32(b + 8, 0x03000000);
    put32(b + 0xc, FIXTURE_SIZE);
    put32(b + 0x10, 5);

    memcpy(b + 0x14, "FINF", 4);
    put32(b + 0x18, 0x20);
    b[0x1c] = 1; b[0x1d] = 0x1e; put16(b + 0x1e, 3);
    b[0x20] = 0xff; b[0x21] = 8; b[0x22] = 9; b[0x23] = 1;
    put32(b + 0x24, 0x3c);
    put32(b + 0x28, 0x5c);
    put32(b + 0x2c, 0x74);
    b[0x30] = 10; b[0x31] = 11; b[0x32] = 12;

    memcpy(b + 0x34, "TGLP", 4);
    put32(b + 0x38, 0x20);
    b[0x3c] = 4; b[0x3d] = 5; b[0x3e] = 6; b[0x3f] = 7;
    put32(b + 0x40, 8);
    put16(b + 0x44, 1); put16(b + 0x46, 11);
    put16(b + 0x48, 1); put16(b + 0x4a, 1);
    put16(b + 0x4c, 4); put16(b + 0x4e, 4);
    put32(b + 0x50, 0x9c);

    memcpy(b + 0x54, "CWDH", 4);
    put32(b + 0x58, 0x18);
    put16(b + 0x5c, 0); put16(b + 0x5e, 1);
    b[0x64] = 0xff; b[0x65] = 2; b[0x66] = 3;
    b[0x67] = 4; b[0x68] = 5; b[0x69] = 6;

    memcpy(b + 0x6c, "CMAP", 4);
    put32(b + 0x70, 0x18);
    put16(b + 0x74, 0x41); put16(b + 0x76, 0x42); put16(b + 0x78, 1);
    put32(b + 0x7c, 0x8c);
    put16(b + 0x80, 1); put16(b + 0x82, 0xffff);

    memcpy(b + 0x84, "CMAP", 4);
    put32(b + 0x88, 0x18);
    put16(b + 0x8c, 0x61); put16(b + 0x8e, 0x62); put16(b + 0x90, 0);
    put16(b + 0x98, 1);

    b[0x9c] = 0xaa;
}

static void expect_invalid(const unsigned char *b, size_t size)
{
    cfnt_info info;
    CHECK(cfnt_parse(b, size, &info) == ROM3DS_INVALID_FORMAT);
    CHECK(info.buffer == NULL && info.sheet_count == 0);
}

static void test_synthetic(void)
{
    unsigned char b[FIXTURE_SIZE], copy[FIXTURE_SIZE];
    cfnt_info info;
    cfnt_width width;
    uint32_t index;
    size_t i;

    fixture(b);
    CHECK(cfnt_parse(b, sizeof(b), &info) == ROM3DS_OK);
    CHECK(info.type == 1 && info.encoding == 1 && info.line_feed == 0x1e);
    CHECK(info.alternate_index == 3 && info.height == 10 && info.width == 11 && info.ascent == 12);
    CHECK(info.default_width.left == -1 && info.default_width.glyph == 8 &&
          info.default_width.character == 9);
    CHECK(info.cell_width == 4 && info.cell_height == 5 && info.baseline == 6 &&
          info.max_char_width == 7);
    CHECK(info.sheet_count == 1 && info.sheet_size == 8 && info.sheet_width == 4 &&
          info.sheet_height == 4 && info.columns == 1 && info.rows == 1);
    CHECK(info.sheet_format == BCTEX_A4 && info.sheets == b + 0x9c && info.sheets[0] == 0xaa);
    CHECK(info.glyph_count == 2);

    CHECK(cfnt_glyph_index(&info, 'A', &index) && index == 1);
    CHECK(!cfnt_glyph_index(&info, 'B', &index));
    CHECK(cfnt_glyph_index(&info, 'a', &index) && index == 1);
    CHECK(cfnt_glyph_index(&info, 'b', &index) && index == 2);
    CHECK(!cfnt_glyph_index(&info, 'c', &index));
    CHECK(cfnt_glyph_width(&info, 0, &width) && width.left == -1 &&
          width.glyph == 2 && width.character == 3);
    CHECK(cfnt_glyph_width(&info, 1, &width) && width.glyph == 5);
    CHECK(!cfnt_glyph_width(&info, 2, &width));
    CHECK(cfnt_parse(NULL, 0, &info) == ROM3DS_INVALID_ARGUMENT);

    memcpy(copy, b, sizeof(b)); memcpy(copy, "CFNX", 4); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[5] = 0xff; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); memcpy(copy + 0x14, "FINX", 4); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xc, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x24, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x24, 4); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put16(copy + 0x46, 14); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put16(copy + 0x44, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x50, 0x9d); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x28, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put16(copy + 0x5c, 5); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put16(copy + 0x5e, 9); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x2c, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put16(copy + 0x78, 3); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x7c, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x7c, 0x74); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put16(copy + 0x76, 0x40); expect_invalid(copy, sizeof(copy));

    for (i = 0; i < sizeof(b); ++i) {
        memcpy(copy, b, i);
        if (cfnt_parse(copy, i, &info) == ROM3DS_OK) {
            (void)cfnt_glyph_index(&info, 'A', &index);
            (void)cfnt_glyph_width(&info, 1, &width);
        }
    }
    expect_invalid(b, sizeof(b) - 1);
}

struct scan {
    struct walk *w;
    const unsigned char *base;
};

static void scan_buffer(struct walk *w, const unsigned char *data, size_t size);

static int scan_entry(const darc_entry *entry, void *user)
{
    const struct scan *scan = user;
    if (!entry->is_directory && entry->size >= 4)
        scan_buffer(scan->w, scan->base + entry->offset, (size_t)entry->size);
    return 0;
}

static void scan_buffer(struct walk *w, const unsigned char *data, size_t size)
{
    struct scan scan;
    void *unpacked;
    size_t unpacked_size;
    cfnt_info info;
    uint32_t index;

    if (size < 4) return;
    scan.w = w;
    scan.base = data;
    if (memcmp(data, "CFNT", 4) == 0) {
        CHECK(cfnt_parse(data, size, &info) == ROM3DS_OK);
        CHECK(cfnt_glyph_index(&info, 'A', &index));
        ++w->parsed;
    } else if (memcmp(data, "darc", 4) == 0) {
        CHECK(darc_list(data, size, scan_entry, &scan) == ROM3DS_OK);
    } else if (data[0] == 0x11 &&
               lz11_decompress(data, size, (size_t)256 << 20, &unpacked,
                               &unpacked_size) == ROM3DS_OK) {
        scan_buffer(w, unpacked, unpacked_size);
        free(unpacked);
    }
}

static int walk_entry(const rom3ds_entry *entry, void *user)
{
    struct walk *w = user;
    unsigned char *buffer;
    const char *dot;
    if (entry->type == ROM3DS_DIRECTORY)
        return rom3ds_list(w->rom, entry->directory, walk_entry, w) != ROM3DS_OK;
    dot = strrchr(entry->name, '.');
    if (!dot || (strcmp(dot, ".arc") != 0 && strcmp(dot, ".zrc") != 0) ||
        entry->size > ((uint64_t)256 << 20))
        return 0;
    buffer = malloc((size_t)entry->size);
    CHECK(buffer != NULL);
    CHECK(rom3ds_read(w->rom, entry, 0, buffer, (size_t)entry->size) == ROM3DS_OK);
    scan_buffer(w, buffer, (size_t)entry->size);
    free(buffer);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        struct walk w = {0};
        CHECK(rom3ds_open(argv[1], &w.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(w.rom, ROM3DS_ROOT, walk_entry, &w) == ROM3DS_OK);
        printf("Parsed %lu fonts\n", w.parsed);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_synthetic();
    return 0;
}
