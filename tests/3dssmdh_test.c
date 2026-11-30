#include "3dsarc.h"
#include "3dssmdh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

struct walk {
    rom3ds *rom;
    unsigned long parsed;
};

static void put16(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
}

static void put32(unsigned char *p, uint32_t n)
{
    put16(p, n & 0xffff);
    put16(p + 2, n >> 16);
}

static void put_text(unsigned char *p, const uint16_t *units)
{
    for (; *units; ++units, p += 2) put16(p, *units);
}

static unsigned char block[SMDH_SIZE];

static void test_synthetic(void)
{
    /* "A", U+00E9, U+20AC, U+1F600 as a surrogate pair, then a lone surrogate. */
    static const uint16_t english[] = {'A', 0xe9, 0x20ac, 0xd83d, 0xde00, 0xd800, 0};
    static const uint16_t publisher[] = {'P', 0};
    smdh_info info;
    unsigned char rgba[SMDH_LARGE_ICON_SIZE * SMDH_LARGE_ICON_SIZE * 4];
    size_t n;

    memset(block, 0, sizeof block);
    memcpy(block, "SMDH", 4);
    put16(block + 4, 0);
    put_text(block + 8 + 0x200 * SMDH_ENGLISH, english);
    put_text(block + 8 + 0x200 * SMDH_ENGLISH + 0x180, publisher);
    block[0x2008] = 12;
    put32(block + 0x2008 + 0x10, 0x7fffffff);
    put32(block + 0x2008 + 0x20, 0x11);
    put16(block + 0x2008 + 0x24, 0x0102);
    put32(block + 0x2008 + 0x2c, 0xabcd);
    /* Large icon: first tile pixel (0,0) red, (1,0) green, (0,1) blue. */
    put16(block + 0x24c0, 0xf800);
    put16(block + 0x24c0 + 2, 0x07e0);
    put16(block + 0x24c0 + 4, 0x001f);
    /* Pixel (8,0) is the first pixel of the second tile. */
    put16(block + 0x24c0 + 64 * 2, 0xffff);

    CHECK(smdh_parse(block, SMDH_SIZE, &info) == ROM3DS_OK);
    CHECK(strcmp(info.titles[SMDH_ENGLISH].short_title,
                 "A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\xef\xbf\xbd") == 0);
    CHECK(strcmp(info.titles[SMDH_ENGLISH].publisher, "P") == 0);
    CHECK(info.titles[SMDH_JAPANESE].short_title[0] == 0);
    CHECK(info.age_ratings[0] == 12 && info.region_lock == 0x7fffffff);
    CHECK(info.flags == 0x11 && info.eula_version == 0x0102 && info.cec_id == 0xabcd);
    smdh_icon_rgba(info.large_icon, SMDH_LARGE_ICON_SIZE, rgba);
    CHECK(rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == 255);
    CHECK(rgba[4] == 0 && rgba[5] == 255 && rgba[6] == 0);
    n = (size_t)SMDH_LARGE_ICON_SIZE * 4;
    CHECK(rgba[n] == 0 && rgba[n + 1] == 0 && rgba[n + 2] == 255);
    CHECK(rgba[8 * 4] == 255 && rgba[8 * 4 + 1] == 255 && rgba[8 * 4 + 2] == 255);

    /* A full-width title field must not overrun its buffer. */
    memset(block + 8, 'x', 0x200);
    CHECK(smdh_parse(block, SMDH_SIZE, &info) == ROM3DS_OK);
    CHECK(strlen(info.titles[0].short_title) == 0x80 * 3);

    CHECK(smdh_parse(block, SMDH_SIZE - 1, &info) == ROM3DS_INVALID_FORMAT);
    block[0] = 'X';
    CHECK(smdh_parse(block, SMDH_SIZE, &info) == ROM3DS_INVALID_FORMAT);
    CHECK(smdh_parse(NULL, SMDH_SIZE, &info) == ROM3DS_INVALID_ARGUMENT);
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
    smdh_info info;

    if (size < 4) return;
    scan.w = w;
    scan.base = data;
    if (memcmp(data, "SMDH", 4) == 0) {
        CHECK(smdh_parse(data, size, &info) == ROM3DS_OK);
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
        printf("Parsed %lu icons\n", w.parsed);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_synthetic();
    return 0;
}
