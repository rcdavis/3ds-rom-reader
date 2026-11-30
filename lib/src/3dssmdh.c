#include "3dssmdh.h"

#include <string.h>

#define TITLES_OFFSET 0x8
#define TITLE_SIZE 0x200
#define SETTINGS_OFFSET 0x2008
#define SMALL_ICON_OFFSET 0x2040
#define LARGE_ICON_OFFSET 0x24c0

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t u16(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

/* Converts up to `units` UTF-16LE units (stopping at NUL) to UTF-8. */
static void to_utf8(const unsigned char *p, size_t units, char *out)
{
    size_t i = 0, n = 0;

    while (i < units) {
        uint32_t c = u16(p + i * 2);
        ++i;
        if (c == 0) break;
        if (c >= 0xd800 && c < 0xdc00 && i < units &&
            u16(p + i * 2) >= 0xdc00 && u16(p + i * 2) < 0xe000) {
            c = 0x10000 + ((c - 0xd800) << 10) + (u16(p + i * 2) - 0xdc00);
            ++i;
        } else if (c >= 0xd800 && c < 0xe000) {
            c = 0xfffd;
        }
        if (c < 0x80) {
            out[n++] = (char)c;
        } else if (c < 0x800) {
            out[n++] = (char)(0xc0 | c >> 6);
            out[n++] = (char)(0x80 | (c & 0x3f));
        } else if (c < 0x10000) {
            out[n++] = (char)(0xe0 | c >> 12);
            out[n++] = (char)(0x80 | (c >> 6 & 0x3f));
            out[n++] = (char)(0x80 | (c & 0x3f));
        } else {
            out[n++] = (char)(0xf0 | c >> 18);
            out[n++] = (char)(0x80 | (c >> 12 & 0x3f));
            out[n++] = (char)(0x80 | (c >> 6 & 0x3f));
            out[n++] = (char)(0x80 | (c & 0x3f));
        }
    }
    out[n] = 0;
}

rom3ds_result smdh_parse(const void *buffer, size_t size, smdh_info *info)
{
    const unsigned char *p = buffer, *s;
    unsigned i;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    if (size < SMDH_SIZE || memcmp(p, "SMDH", 4) != 0) return ROM3DS_INVALID_FORMAT;

    memset(info, 0, sizeof *info);
    info->version = (uint16_t)u16(p + 4);
    for (i = 0; i < SMDH_LANGUAGE_COUNT; ++i) {
        const unsigned char *t = p + TITLES_OFFSET + (size_t)i * TITLE_SIZE;
        to_utf8(t, 0x80, info->titles[i].short_title);
        to_utf8(t + 0x80, 0x100, info->titles[i].long_title);
        to_utf8(t + 0x180, 0x80, info->titles[i].publisher);
    }
    s = p + SETTINGS_OFFSET;
    memcpy(info->age_ratings, s, sizeof info->age_ratings);
    info->region_lock = u32(s + 0x10);
    info->flags = u32(s + 0x20);
    info->eula_version = (uint16_t)u16(s + 0x24);
    info->cec_id = u32(s + 0x2c);
    info->small_icon = p + SMALL_ICON_OFFSET;
    info->large_icon = p + LARGE_ICON_OFFSET;
    return ROM3DS_OK;
}

void smdh_icon_rgba(const unsigned char *icon, unsigned size, unsigned char *rgba)
{
    unsigned x, y;

    for (y = 0; y < size; ++y) {
        for (x = 0; x < size; ++x) {
            unsigned morton = (x & 1) | (y & 1) << 1 | (x & 2) << 1 |
                              (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
            size_t tile = (size_t)(y / 8) * (size / 8) + x / 8;
            const unsigned char *px = icon + (tile * 64 + morton) * 2;
            uint32_t v = u16(px);
            unsigned r = v >> 11, g = v >> 5 & 0x3f, b = v & 0x1f;
            unsigned char *out = rgba + ((size_t)y * size + x) * 4;
            out[0] = (unsigned char)(r << 3 | r >> 2);
            out[1] = (unsigned char)(g << 2 | g >> 4);
            out[2] = (unsigned char)(b << 3 | b >> 2);
            out[3] = 255;
        }
    }
}
