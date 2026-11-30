#ifndef BCTEX_FIXTURE_H
#define BCTEX_FIXTURE_H

#include "3dsbctex.h"

#include <string.h>

#define BCTEX_FIXTURE_SIZE 0x1c0

static void fixture_put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

/* An 8x8 ETC1A4 texture laid out like the files in retail images. */
static void bctex_fixture(unsigned char *b)
{
    memset(b, 0, BCTEX_FIXTURE_SIZE);
    memcpy(b, "CGFX", 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x14;
    fixture_put32(b + 8, 0x05000000);
    fixture_put32(b + 0xc, BCTEX_FIXTURE_SIZE);
    fixture_put32(b + 0x10, 2);
    memcpy(b + 0x14, "DATA", 4);
    fixture_put32(b + 0x18, 0x164);
    fixture_put32(b + 0x24, 1);
    fixture_put32(b + 0x28, 0x74);
    memcpy(b + 0x9c, "DICT", 4);
    fixture_put32(b + 0xa0, 0x2c);
    fixture_put32(b + 0xa4, 1);
    fixture_put32(b + 0xc0, 0x64);
    fixture_put32(b + 0xc4, 4);
    fixture_put32(b + 0xc8, 0x20000011);
    memcpy(b + 0xcc, "TXOB", 4);
    fixture_put32(b + 0xd4, 0x50);
    fixture_put32(b + 0xe0, 8);
    fixture_put32(b + 0xe4, 8);
    fixture_put32(b + 0xf0, 1);
    fixture_put32(b + 0xfc, BCTEX_ETC1A4);
    fixture_put32(b + 0x104, 8);
    fixture_put32(b + 0x108, 8);
    fixture_put32(b + 0x10c, 0x40);
    fixture_put32(b + 0x110, 0x70);
    memcpy(b + 0x124, "Tex", 4);
    memcpy(b + 0x178, "IMAG", 4);
    fixture_put32(b + 0x17c, 0x48);
    b[0x180] = 0xaa;
}

#endif
