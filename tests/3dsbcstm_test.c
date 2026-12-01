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
    unsigned long decoded;
    unsigned long decode_failures;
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
    memcpy(copy, b, sizeof(b)); copy[0x62] = 16;
    put32(copy + 0x70, 0x10000001); put32(copy + 0x74, 0x10000000);
    put32(copy + 0x7c, 0); put32(copy + 0x84, 0);
    expect_invalid(copy, sizeof(copy));

    for (i = 0; i < sizeof(b); ++i) {
        memcpy(copy, b, i);
        (void)bcstm_parse(copy, i, &info);
    }
    expect_invalid(b, sizeof(b) - 1);
}

static void put16(unsigned char *p, uint16_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
}

static void dsp_fixture(unsigned char *b)
{
    memset(b, 0, 0x180);
    memcpy(b, "CSTM\xff\xfe", 6);
    b[6] = 0x40;
    put32(b + 0xc, 0x180);
    b[0x10] = 2;
    put32(b + 0x14, 0x4000);
    put32(b + 0x18, 0x40);
    put32(b + 0x1c, 0x100);
    put32(b + 0x20, 0x4002);
    put32(b + 0x24, 0x140);
    put32(b + 0x28, 0x40);
    memcpy(b + 0x40, "INFO", 4);
    put32(b + 0x44, 0x100);
    put32(b + 0x48, 0x4100);
    put32(b + 0x4c, 0x18);
    put32(b + 0x58, 0x0101);
    put32(b + 0x5c, 0x58);
    b[0x60] = BCSTM_DSP_ADPCM;
    b[0x62] = 2;
    put32(b + 0x64, 24000);
    put32(b + 0x6c, 17);
    put32(b + 0x70, 2);
    put32(b + 0x74, 8);
    put32(b + 0x78, 14);
    put32(b + 0x7c, 3);
    put32(b + 0x80, 3);
    put32(b + 0x84, 8);
    put32(b + 0x90, 0x1f00);
    put32(b + 0x94, 0x18);
    put32(b + 0xa0, 2);
    put32(b + 0xa4, 0x4102);
    put32(b + 0xa8, 0x14);
    put32(b + 0xac, 0x4102);
    put32(b + 0xb0, 0x1c);
    put32(b + 0xb4, 0x0300);
    put32(b + 0xb8, 0x10);
    put32(b + 0xbc, 0x0300);
    put32(b + 0xc0, 0x38);
    put16(b + 0xc4, 2048);
    put16(b + 0xc4 + 0x22, 100);
    put16(b + 0xf4, 2048);
    put16(b + 0xf4 + 0x22, (uint16_t)-100);
    memcpy(b + 0x140, "DATA", 4);
    put32(b + 0x144, 0x40);
    b[0x161] = 0x10;
    b[0x169] = 0xf0;
    b[0x171] = 0xf2;
    b[0x172] = 0x30;
    b[0x179] = 0x21;
    b[0x17a] = 0xf0;
}

static void test_decode(void)
{
    unsigned char b[0x180];
    bcstm_info info;
    bcstm_decoder decoder;
    int16_t pcm[34];
    size_t read, i;

    dsp_fixture(b);
    CHECK(bcstm_parse(b, sizeof b, &info) == ROM3DS_OK);
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(bcstm_decoder_read(&decoder, pcm, 1, &read) == ROM3DS_OK && read == 1);
    CHECK(pcm[0] == 101 && pcm[1] == -101);
    CHECK(bcstm_decoder_read(&decoder, pcm + 2, 16, &read) == ROM3DS_OK && read == 16);
    for (i = 1; i < 14; ++i) CHECK(pcm[i * 2] == 101 && pcm[i * 2 + 1] == -101);
    CHECK(pcm[28] == 100 && pcm[29] == -99);
    CHECK(pcm[30] == 102 && pcm[31] == -98);
    CHECK(pcm[32] == 105 && pcm[33] == -99);
    CHECK(bcstm_decoder_read(&decoder, pcm, 1, &read) == ROM3DS_OK && read == 0);
    CHECK(bcstm_decoder_read(&decoder, NULL, 0, &read) == ROM3DS_OK && read == 0);
    CHECK(bcstm_decoder_read(&decoder, NULL, 1, &read) == ROM3DS_INVALID_ARGUMENT);

    put16(b + 0xc4, 0x7fff);
    put16(b + 0xc4 + 0x22, 0x7fff);
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(bcstm_decoder_read(&decoder, pcm, 1, &read) == ROM3DS_OK && pcm[0] == 32767);
    put16(b + 0xc4, 2048);
    put16(b + 0xc4 + 0x22, 100);
    b[0x170] = 0x80;
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(bcstm_decoder_read(&decoder, pcm, 17, &read) == ROM3DS_INVALID_FORMAT && read == 14);
    b[0x170] = 0;
    put32(b + 0xb8, 0xffffffffu);
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_INVALID_FORMAT);
    dsp_fixture(b);
    CHECK(bcstm_parse(b, sizeof b, &info) == ROM3DS_OK);
    ++info.sample_count;
    info.last_block_size = 1;
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_INVALID_FORMAT);
    info.encoding = BCSTM_IMA_ADPCM;
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_UNSUPPORTED);

    fixture(b);
    b[0x60] = BCSTM_PCM8;
    put32(b + 0x6c, 3);
    b[0xc0] = 0x80; b[0xc1] = 0; b[0xc2] = 0x7f;
    b[0xd0] = 1; b[0xd1] = 0xff; b[0xd2] = 2;
    CHECK(bcstm_parse(b, FIXTURE_SIZE, &info) == ROM3DS_OK);
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(bcstm_decoder_read(&decoder, pcm, 3, &read) == ROM3DS_OK && read == 3);
    CHECK(pcm[0] == -32768 && pcm[1] == 256 && pcm[2] == 0 &&
          pcm[3] == -256 && pcm[4] == 32512 && pcm[5] == 512);

    b[0x60] = BCSTM_PCM16;
    put16(b + 0xc0, 0x8000); put16(b + 0xc2, 0x7fff); put16(b + 0xc4, 0x1234);
    put16(b + 0xd0, 0xffff); put16(b + 0xd2, 0); put16(b + 0xd4, 0x4321);
    CHECK(bcstm_parse(b, FIXTURE_SIZE, &info) == ROM3DS_OK);
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(bcstm_decoder_read(&decoder, pcm, 3, &read) == ROM3DS_OK && read == 3);
    CHECK(pcm[0] == -32768 && pcm[1] == -1 && pcm[2] == 32767 &&
          pcm[3] == 0 && pcm[4] == 0x1234 && pcm[5] == 0x4321);

    dsp_fixture(b);
    b[0x60] = BCSTM_PCM8;
    put32(b + 0x6c, 5);
    put32(b + 0x78, 2);
    b[0x160] = 1; b[0x161] = 2;
    b[0x168] = 11; b[0x169] = 12;
    b[0x170] = 3; b[0x171] = 4; b[0x172] = 5;
    b[0x178] = 13; b[0x179] = 14; b[0x17a] = 15;
    CHECK(bcstm_parse(b, sizeof b, &info) == ROM3DS_OK);
    CHECK(bcstm_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(bcstm_decoder_read(&decoder, pcm, 5, &read) == ROM3DS_OK && read == 5);
    for (i = 0; i < 5; ++i) {
        CHECK(pcm[i * 2] == (int16_t)((i + 1) * 256));
        CHECK(pcm[i * 2 + 1] == (int16_t)((i + 11) * 256));
    }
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
    {
        bcstm_decoder decoder;
        int16_t samples[1024 * BCSTM_MAX_CHANNELS];
        size_t read;
        rom3ds_result result = bcstm_decoder_init(&info, &decoder);
        do {
            read = 0;
            if (result == ROM3DS_OK)
                result = bcstm_decoder_read(&decoder, samples, 1024, &read);
        } while (result == ROM3DS_OK && read != 0);
        if (result != ROM3DS_OK) {
            fprintf(stderr, "%s: %s (samples=%u blocks=%u block=%u/%u last=%u/%u data=%lu channels=%u)\n",
                    entry->name, rom3ds_error_string(result), info.sample_count,
                    info.block_count, info.block_size, info.block_samples,
                    info.last_block_size, info.last_block_padded_size,
                    (unsigned long)info.data_size, info.channels);
            ++w->decode_failures;
        } else {
            ++w->decoded;
        }
    }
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
        printf("Parsed %lu streams, decoded %lu, failed %lu\n",
               w.parsed, w.decoded, w.decode_failures);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return w.decode_failures ? 1 : 0;
    }
    test_synthetic();
    test_decode();
    return 0;
}
