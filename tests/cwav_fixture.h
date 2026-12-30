#ifndef CWAV_FIXTURE_H
#define CWAV_FIXTURE_H

#include <stdint.h>
#include <string.h>

#define CWAV_FIXTURE_SIZE 0xe0
#define CWAR_FIXTURE_SIZE (0x68 + CWAV_FIXTURE_SIZE)
#define CSAR_FIXTURE_SIZE (0xc8 + CWAR_FIXTURE_SIZE)

static void wav_put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void wav_header(unsigned char *b, const char *magic, uint32_t size,
                       unsigned first_type, uint32_t first_size,
                       unsigned second_type, uint32_t second_at)
{
    memcpy(b, magic, 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x40;
    wav_put32(b + 0xc, size);
    b[0x10] = 2;
    wav_put32(b + 0x14, first_type);
    wav_put32(b + 0x18, 0x40);
    wav_put32(b + 0x1c, first_size);
    wav_put32(b + 0x20, second_type);
    wav_put32(b + 0x24, second_at);
    wav_put32(b + 0x28, size - second_at);
}

/* A mono 22050 Hz PCM16 wave holding the samples 100, -2 and 32767. */
static void cwav_fixture(unsigned char *b)
{
    static const unsigned char samples[] = {100, 0, 0xfe, 0xff, 0xff, 0x7f};
    memset(b, 0, CWAV_FIXTURE_SIZE);
    wav_header(b, "CWAV", CWAV_FIXTURE_SIZE, 0x7000, 0x80, 0x7001, 0xc0);
    memcpy(b + 0x40, "INFO", 4);
    b[0x48] = 1;
    wav_put32(b + 0x4c, 22050);
    wav_put32(b + 0x54, 3);
    wav_put32(b + 0x5c, 1);
    wav_put32(b + 0x60, 0x7100);
    wav_put32(b + 0x64, 0xc);
    wav_put32(b + 0x68, 0x1f00);
    wav_put32(b + 0x70, 0x0300);
    wav_put32(b + 0x74, 0x14);
    memcpy(b + 0xc0, "DATA", 4);
    memcpy(b + 0xc8, samples, sizeof samples);
}

/* A sound archive whose only file is a wave archive holding that wave. */
static void csar_wave_fixture(unsigned char *b)
{
    unsigned char *info = b + 0x40, *cwar = b + 0xc8;

    memset(b, 0, CSAR_FIXTURE_SIZE);
    wav_header(b, "CSAR", CSAR_FIXTURE_SIZE, 0x2001, 0x80, 0x2002, 0xc0);
    memcpy(info, "INFO", 4);
    wav_put32(info + 8, 0x2106);
    wav_put32(info + 0xc, 0x40);
    wav_put32(info + 0x48, 1);
    wav_put32(info + 0x50, 0xc);
    wav_put32(info + 0x54, 0x220c);
    wav_put32(info + 0x58, 0xc);
    wav_put32(info + 0x60, 0x1f00);
    wav_put32(info + 0x68, CWAR_FIXTURE_SIZE);
    memcpy(b + 0xc0, "FILE", 4);

    wav_header(cwar, "CWAR", CWAR_FIXTURE_SIZE, 0x6800, 0x20, 0x6801, 0x60);
    memcpy(cwar + 0x40, "INFO", 4);
    wav_put32(cwar + 0x48, 1);
    wav_put32(cwar + 0x4c, 0x1f00);
    wav_put32(cwar + 0x54, CWAV_FIXTURE_SIZE);
    memcpy(cwar + 0x60, "FILE", 4);
    cwav_fixture(cwar + 0x68);
}

#endif
