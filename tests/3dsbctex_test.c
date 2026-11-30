#include "3dsbctex.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FILE_SIZE 0x1c0

static void put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

/* An 8x8 ETC1A4 texture laid out like the files in retail images. */
static void make_texture(unsigned char *b)
{
    memset(b, 0, FILE_SIZE);
    memcpy(b, "CGFX", 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x14;
    put32(b + 8, 0x05000000);
    put32(b + 0xc, FILE_SIZE);
    put32(b + 0x10, 2);
    memcpy(b + 0x14, "DATA", 4);
    put32(b + 0x18, 0x164);
    put32(b + 0x24, 1);
    put32(b + 0x28, 0x74);
    memcpy(b + 0x9c, "DICT", 4);
    put32(b + 0xa0, 0x2c);
    put32(b + 0xa4, 1);
    put32(b + 0xc0, 0x64);
    put32(b + 0xc4, 4);
    put32(b + 0xc8, 0x20000011);
    memcpy(b + 0xcc, "TXOB", 4);
    put32(b + 0xd4, 0x50);
    put32(b + 0xe0, 8);
    put32(b + 0xe4, 8);
    put32(b + 0xf0, 1);
    put32(b + 0xfc, BCTEX_ETC1A4);
    put32(b + 0x104, 8);
    put32(b + 0x108, 8);
    put32(b + 0x10c, 0x40);
    put32(b + 0x110, 0x70);
    memcpy(b + 0x124, "Tex", 4);
    memcpy(b + 0x178, "IMAG", 4);
    put32(b + 0x17c, 0x48);
    b[0x180] = 0xaa;
}

static void expect_invalid(const unsigned char *b, size_t size)
{
    bctex_info info;
    CHECK(bctex_parse(b, size, &info) == ROM3DS_INVALID_FORMAT);
    CHECK(info.name == NULL && info.data == NULL && info.width == 0);
}

static void test_synthetic(void)
{
    unsigned char b[FILE_SIZE], copy[FILE_SIZE];
    bctex_info info;
    size_t i;

    make_texture(b);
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
    memcpy(copy, b, sizeof(b)); memset(copy + 0x124, 'a', FILE_SIZE - 0x124);
    expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xc, FILE_SIZE + 1);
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
        unsigned char *buffer = malloc(entry->size);
        CHECK(buffer != NULL);
        CHECK(rom3ds_read(w->rom, entry, 0, buffer, entry->size) == ROM3DS_OK);
        CHECK(bctex_parse(buffer, entry->size, &info) == ROM3DS_OK);
        CHECK(info.name[0] != '\0');
        free(buffer);
        ++w->parsed;
    }
    return 0;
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
    return 0;
}
