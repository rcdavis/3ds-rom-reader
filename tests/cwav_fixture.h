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

#define CWSD_FIXTURE_SIZE 0xc0
#define NAMED_CSAR_FIXTURE_SIZE (0x188 + CWAR_FIXTURE_SIZE + CWSD_FIXTURE_SIZE)

static void cwar_fixture(unsigned char *b)
{
    memset(b, 0, CWAR_FIXTURE_SIZE);
    wav_header(b, "CWAR", CWAR_FIXTURE_SIZE, 0x6800, 0x20, 0x6801, 0x60);
    memcpy(b + 0x40, "INFO", 4);
    wav_put32(b + 0x48, 1);
    wav_put32(b + 0x4c, 0x1f00);
    wav_put32(b + 0x54, CWAV_FIXTURE_SIZE);
    memcpy(b + 0x60, "FILE", 4);
    cwav_fixture(b + 0x68);
}

/* One wave sound with one note, playing wave 0 of wave archive 0. */
static void cwsd_fixture(unsigned char *b)
{
    unsigned char *info = b + 0x20;

    memset(b, 0, CWSD_FIXTURE_SIZE);
    memcpy(b, "CWSD", 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x20;
    wav_put32(b + 0xc, CWSD_FIXTURE_SIZE);
    b[0x10] = 1;
    wav_put32(b + 0x14, 0x6800);
    wav_put32(b + 0x18, 0x20);
    wav_put32(b + 0x1c, CWSD_FIXTURE_SIZE - 0x20);
    memcpy(info, "INFO", 4);
    wav_put32(info + 8, 0x0100);
    wav_put32(info + 0xc, 0x10);
    wav_put32(info + 0x10, 0x0101);
    wav_put32(info + 0x14, 0x1c);
    wav_put32(info + 0x18, 1);          /* wave IDs */
    wav_put32(info + 0x1c, 0x05000000);
    wav_put32(info + 0x24, 1);          /* wave sounds */
    wav_put32(info + 0x28, 0x4900);
    wav_put32(info + 0x2c, 0xc);
    wav_put32(info + 0x30, 0x4901);
    wav_put32(info + 0x34, 0x30);
    wav_put32(info + 0x40, 0x0101);     /* note table reference */
    wav_put32(info + 0x44, 0x18);
    wav_put32(info + 0x48, 1);
    wav_put32(info + 0x4c, 0x4902);
    wav_put32(info + 0x50, 0xc);
}

/* A named archive: wave sounds "SE_B" and "SE_A" both play the same wave. */
static void csar_named_fixture(unsigned char *b)
{
    unsigned char *strg = b + 0x40, *info = b + 0x80, *sounds = info + 0x48;
    unsigned char *archives = info + 0xa0, *files = info + 0xb0;
    int i;

    memset(b, 0, NAMED_CSAR_FIXTURE_SIZE);
    wav_header(b, "CSAR", NAMED_CSAR_FIXTURE_SIZE, 0x2000, 0x40, 0x2001, 0x80);
    wav_put32(b + 0x28, 0x100);
    b[0x10] = 3;
    wav_put32(b + 0x2c, 0x2002);
    wav_put32(b + 0x30, 0x180);
    wav_put32(b + 0x34, NAMED_CSAR_FIXTURE_SIZE - 0x180);

    memcpy(strg, "STRG", 4);
    wav_put32(strg + 8, 0x2400);
    wav_put32(strg + 0xc, 0x10);
    wav_put32(strg + 0x18, 2);
    for (i = 0; i < 2; i++) {
        wav_put32(strg + 0x1c + i * 12, 0x1f01);
        wav_put32(strg + 0x20 + i * 12, 0x1c + (uint32_t)i * 5);
        wav_put32(strg + 0x24 + i * 12, 5);
    }
    memcpy(strg + 0x34, "SE_B\0SE_A", 10);

    memcpy(info, "INFO", 4);
    wav_put32(info + 8, 0x2100);
    wav_put32(info + 0xc, 0x40);
    wav_put32(info + 0x10, 0x2103);
    wav_put32(info + 0x14, 0x98);
    wav_put32(info + 0x18, 0x2106);
    wav_put32(info + 0x1c, 0xa8);
    wav_put32(sounds, 2);
    for (i = 0; i < 2; i++) {
        unsigned char *sound = sounds + 0x14 + i * 0x20;
        wav_put32(sounds + 4 + i * 8, 0x2200);
        wav_put32(sounds + 8 + i * 8, 0x14 + (uint32_t)i * 0x20);
        wav_put32(sound, 1);            /* played by file 1 */
        sound[8] = 127;
        wav_put32(sound + 0xc, 0x2202);
        wav_put32(sound + 0x10, 0x1c);
        wav_put32(sound + 0x14, 1);     /* has a name */
        wav_put32(sound + 0x18, (uint32_t)i);
    }
    wav_put32(archives, 1);
    wav_put32(archives + 4, 0x2207);
    wav_put32(archives + 8, 0xc);
    wav_put32(files, 2);
    for (i = 0; i < 2; i++) {
        unsigned char *entry = files + 0x14 + i * 0x14;
        wav_put32(files + 4 + i * 8, 0x220c);
        wav_put32(files + 8 + i * 8, 0x14 + (uint32_t)i * 0x14);
        wav_put32(entry, 0x220c);
        wav_put32(entry + 4, 8);
        wav_put32(entry + 8, 0x1f00);
        wav_put32(entry + 0xc, i ? CWAR_FIXTURE_SIZE : 0);
        wav_put32(entry + 0x10, i ? CWSD_FIXTURE_SIZE : CWAR_FIXTURE_SIZE);
    }
    memcpy(b + 0x180, "FILE", 4);
    cwar_fixture(b + 0x188);
    cwsd_fixture(b + 0x188 + CWAR_FIXTURE_SIZE);
}

/* A sound archive whose only file is a wave archive holding that wave. */
static void csar_wave_fixture(unsigned char *b)
{
    unsigned char *info = b + 0x40;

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
    cwar_fixture(b + 0xc8);
}

#endif
