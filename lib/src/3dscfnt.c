#include "3dscfnt.h"

#include <string.h>

#define MAX_BLOCKS 4096
#define UNMAPPED 0xffff

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t u16(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/*
 * Checks the block that a stored offset (which points just past the block's
 * magic and size) refers to, and returns its position or 0 if it is invalid.
 */
static size_t block_at(const unsigned char *p, size_t size, uint32_t offset,
                       const char *magic, size_t minimum)
{
    uint64_t length;
    if (offset < 8 || !fits(offset - 8, 8, size) ||
        memcmp(p + offset - 8, magic, 4) != 0)
        return 0;
    length = u32(p + offset - 4);
    if (length < minimum || !fits(offset - 8, length, size)) return 0;
    return offset - 8;
}

/* Number of payload bytes a character map of this method needs, or -1. */
static int64_t map_payload(const unsigned char *block, size_t length)
{
    uint32_t begin = u16(block + 8), end = u16(block + 10), method = u16(block + 12);
    if (begin > end) return -1;
    switch (method) {
    case 0:
        return 2;
    case 1:
        return (int64_t)(end - begin + 1) * 2;
    case 2:
        if (length < 0x16) return -1;
        return 2 + (int64_t)u16(block + 0x14) * 4;
    default:
        return -1;
    }
}

rom3ds_result cfnt_parse(const void *buffer, size_t size, cfnt_info *info)
{
    const unsigned char *p = buffer, *finf, *tglp;
    uint64_t header, offset, sheet_bytes;
    size_t at;
    uint32_t hops;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (size < 0x14 || memcmp(p, "CFNT", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = u16(p + 6);
    if (u32(p + 0xc) > size || u32(p + 0xc) < header) return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);
    if (!fits(header, 0x20, size) || memcmp(p + header, "FINF", 4) != 0 ||
        u32(p + header + 4) < 0x20)
        return ROM3DS_INVALID_FORMAT;
    finf = p + header;

    info->type = finf[8];
    info->line_feed = finf[9];
    info->alternate_index = u16(finf + 0xa);
    info->default_width.left = (int8_t)finf[0xc];
    info->default_width.glyph = finf[0xd];
    info->default_width.character = finf[0xe];
    info->encoding = finf[0xf];
    info->height = finf[0x1c];
    info->width = finf[0x1d];
    info->ascent = finf[0x1e];

    at = block_at(p, size, u32(finf + 0x10), "TGLP", 0x20);
    if (!at) return ROM3DS_INVALID_FORMAT;
    tglp = p + at;
    info->cell_width = tglp[8];
    info->cell_height = tglp[9];
    info->baseline = tglp[10];
    info->max_char_width = tglp[11];
    info->sheet_size = u32(tglp + 0xc);
    info->sheet_count = u16(tglp + 0x10);
    info->columns = u16(tglp + 0x14);
    info->rows = u16(tglp + 0x16);
    info->sheet_width = u16(tglp + 0x18);
    info->sheet_height = u16(tglp + 0x1a);
    if (u16(tglp + 0x12) > BCTEX_ETC1A4 || info->sheet_count == 0 ||
        info->sheet_size == 0 || info->sheet_width == 0 || info->sheet_height == 0)
        goto invalid;
    info->sheet_format = (bctex_format)u16(tglp + 0x12);
    offset = u32(tglp + 0x1c);
    sheet_bytes = (uint64_t)info->sheet_size * info->sheet_count;
    if (!fits(offset, sheet_bytes, size)) goto invalid;
    info->sheets = p + offset;

    at = block_at(p, size, u32(finf + 0x14), "CWDH", 0x10);
    for (hops = 0; at; hops++) {
        uint32_t start = u16(p + at + 8), end = u16(p + at + 10), next = u32(p + at + 12);
        if (hops == MAX_BLOCKS || start > end ||
            0x10 + (uint64_t)(end - start + 1) * 3 > u32(p + at + 4))
            goto invalid;
        if (hops == 0) info->first_width_block = at;
        if (end + 1 > info->glyph_count) info->glyph_count = end + 1;
        if (!next) break;
        at = block_at(p, size, next, "CWDH", 0x10);
        if (!at) goto invalid;
    }
    if (!info->first_width_block) goto invalid;

    at = block_at(p, size, u32(finf + 0x18), "CMAP", 0x14);
    for (hops = 0; at; hops++) {
        int64_t payload = hops == MAX_BLOCKS ? -1 : map_payload(p + at, u32(p + at + 4));
        uint32_t next = u32(p + at + 0x10);
        if (payload < 0 || 0x14 + (uint64_t)payload > u32(p + at + 4))
            goto invalid;
        if (hops == 0) info->first_map_block = at;
        if (!next) break;
        at = block_at(p, size, next, "CMAP", 0x14);
        if (!at) goto invalid;
    }
    if (!info->first_map_block) goto invalid;

    info->buffer = p;
    info->size = size;
    return ROM3DS_OK;

invalid:
    memset(info, 0, sizeof(*info));
    return ROM3DS_INVALID_FORMAT;
}

int cfnt_glyph_index(const cfnt_info *info, uint32_t code, uint32_t *index)
{
    size_t at;
    if (!info || !info->buffer || !index) return 0;
    for (at = info->first_map_block; at;) {
        const unsigned char *block = info->buffer + at;
        uint32_t begin = u16(block + 8), end = u16(block + 10), method = u16(block + 12);
        if (code >= begin && code <= end) {
            const unsigned char *data = block + 0x14;
            uint32_t found = UNMAPPED;
            if (method == 0) {
                found = u16(data) + (code - begin);
            } else if (method == 1) {
                found = u16(data + (size_t)(code - begin) * 2);
            } else {
                uint32_t n = u16(data), i;
                for (i = 0; i < n; i++)
                    if (u16(data + 2 + (size_t)i * 4) == code) {
                        found = u16(data + 4 + (size_t)i * 4);
                        break;
                    }
            }
            if (found != UNMAPPED) {
                *index = found;
                return 1;
            }
        }
        at = u32(block + 0x10) ? u32(block + 0x10) - 8 : 0;
    }
    return 0;
}

int cfnt_glyph_width(const cfnt_info *info, uint32_t index, cfnt_width *width)
{
    size_t at;
    if (!info || !info->buffer || !width) return 0;
    for (at = info->first_width_block; at;) {
        const unsigned char *block = info->buffer + at;
        uint32_t start = u16(block + 8), end = u16(block + 10);
        if (index >= start && index <= end) {
            const unsigned char *entry = block + 0x10 + (size_t)(index - start) * 3;
            width->left = (int8_t)entry[0];
            width->glyph = entry[1];
            width->character = entry[2];
            return 1;
        }
        at = u32(block + 12) ? u32(block + 12) - 8 : 0;
    }
    return 0;
}
