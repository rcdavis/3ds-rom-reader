#include "3dsbcstm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FIXTURE_SIZE 0xe0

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

/* A looping stereo DSP-ADPCM stream with one 0x10-byte block per channel. */
static void fixture(unsigned char *b)
{
    memset(b, 0, FIXTURE_SIZE);
    memcpy(b, "CSTM", 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x40;
    put32(b + 8, 0x02000000);
    put32(b + 0xc, FIXTURE_SIZE);
    b[0x10] = 2;
    put32(b + 0x14, 0x4000);
    put32(b + 0x18, 0x40);
    put32(b + 0x1c, 0x60);
    put32(b + 0x20, 0x4002);
    put32(b + 0x24, 0xa0);
    put32(b + 0x28, 0x40);
    memcpy(b + 0x40, "INFO", 4);
    put32(b + 0x44, 0x60);
    put32(b + 0x48, 0x4100);
    put32(b + 0x4c, 0x18);
    b[0x60] = 2; b[0x61] = 1; b[0x62] = 2;
    put32(b + 0x64, 24000);
    put32(b + 0x68, 0x10);
    put32(b + 0x6c, 25);
    put32(b + 0x70, 1);
    put32(b + 0x74, 0x10);
    put32(b + 0x78, 28);
    put32(b + 0x7c, 0x0e);
    put32(b + 0x80, 25);
    put32(b + 0x84, 0x10);
    put32(b + 0x90, 0x1f00);
    put32(b + 0x94, 0x18);
    memcpy(b + 0xa0, "DATA", 4);
    put32(b + 0xa4, 0x40);
    b[0xc0] = 0xaa;
}

static void expect_invalid(const unsigned char *b, size_t size)
{
    bcstm_info info;
    CHECK(bcstm_parse(b, size, &info) == ROM3DS_INVALID_FORMAT);
    CHECK(info.data == NULL && info.channels == 0 && info.sample_rate == 0);
}

static void test_synthetic(void)
{
    unsigned char b[FIXTURE_SIZE], copy[FIXTURE_SIZE];
    bcstm_info info;
    size_t i;

    fixture(b);
    CHECK(bcstm_parse(b, sizeof(b), &info) == ROM3DS_OK);
    CHECK(info.encoding == BCSTM_DSP_ADPCM && info.loops && info.channels == 2);
    CHECK(info.sample_rate == 24000 && info.loop_start == 0x10 && info.sample_count == 25);
    CHECK(info.block_count == 1 && info.block_size == 0x10 && info.block_samples == 28);
    CHECK(info.last_block_size == 0x0e && info.last_block_padded_size == 0x10);
    CHECK(info.data == b + 0xc0 && info.data_size == 0x20 && info.data[0] == 0xaa);
    CHECK(strcmp(bcstm_encoding_name(info.encoding), "DSP-ADPCM") == 0);
    CHECK(bcstm_parse(NULL, 0, &info) == ROM3DS_INVALID_ARGUMENT);

    memcpy(copy, b, sizeof(b)); memcpy(copy, "CSTX", 4); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[5] = 0xff; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); memcpy(copy + 0x40, "INFX", 4); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[0x60] = 4; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[0x62] = 0; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x64, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x70, 0); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x4c, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x94, 0x1000); expect_invalid(copy, sizeof(copy));
    /* Sample data too short for the declared blocks. */
    memcpy(copy, b, sizeof(b)); put32(copy + 0x70, 2); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x28, 0x38); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x1c, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x84, 0x20); expect_invalid(copy, sizeof(copy));

    for (i = 0; i < sizeof(b); ++i) {
        memcpy(copy, b, i);
        (void)bcstm_parse(copy, i, &info);
    }
    expect_invalid(b, sizeof(b) - 1);
}

static int has_extension(const char *name)
{
    size_t length = strlen(name);
    return length > 6 && strcmp(name + length - 6, ".bcstm") == 0;
}

static int walk_entry(const rom3ds_entry *entry, void *user)
{
    struct walk *w = user;
    unsigned char *buffer;
    bcstm_info info;
    if (entry->type == ROM3DS_DIRECTORY)
        return rom3ds_list(w->rom, entry->directory, walk_entry, w) != ROM3DS_OK;
    if (!has_extension(entry->name)) return 0;
    buffer = malloc((size_t)entry->size);
    CHECK(buffer != NULL);
    CHECK(rom3ds_read(w->rom, entry, 0, buffer, (size_t)entry->size) == ROM3DS_OK);
    CHECK(bcstm_parse(buffer, (size_t)entry->size, &info) == ROM3DS_OK);
    CHECK(info.sample_rate > 0 && info.data_size > 0);
    ++w->parsed;
    free(buffer);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        struct walk w = {0};
        CHECK(rom3ds_open(argv[1], &w.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(w.rom, ROM3DS_ROOT, walk_entry, &w) == ROM3DS_OK);
        printf("Parsed %lu streams\n", w.parsed);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_synthetic();
    return 0;
}
