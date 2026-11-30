#include "3dsbctex.h"

#include <string.h>

#define MAX_DIMENSION UINT32_C(65536)
#define MAX_MIP_LEVELS 32
#define CUBE_TYPE 0x09

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/* Resolves the self-relative offset stored at `field`. */
static int resolve(const unsigned char *p, size_t size, uint64_t field, uint64_t *out)
{
    uint64_t target;
    if (!fits(field, 4, size)) return 0;
    target = field + u32(p + field);
    if (target >= size) return 0;
    *out = target;
    return 1;
}

static unsigned bits_per_pixel(uint32_t format)
{
    static const unsigned bits[] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8};
    return bits[format];
}

/* Tiled storage pads every mip level to multiples of 8 pixels. */
static uint64_t pixel_data_size(uint32_t width, uint32_t height, uint32_t levels,
                                uint32_t format)
{
    uint64_t total = 0;
    uint32_t i;
    for (i = 0; i < levels; ++i) {
        uint64_t w = (width >> i) ? (width >> i) : 1;
        uint64_t h = (height >> i) ? (height >> i) : 1;
        w = (w + 7) & ~UINT64_C(7);
        h = (h + 7) & ~UINT64_C(7);
        total += w * h * bits_per_pixel(format) / 8;
    }
    return total;
}

rom3ds_result bctex_parse_index(const void *buffer, size_t size, uint32_t index,
                                bctex_info *info)
{
    const unsigned char *p = buffer;
    uint64_t header, data, dict, object, name, pixels, first = 0;
    uint32_t first_size = 0;
    uint32_t count, width, height, levels, format, data_size, faces = 1, face;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (size < 0x14 || memcmp(p, "CGFX", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = (uint64_t)p[6] | (uint64_t)p[7] << 8;
    if (header < 0x14 || u32(p + 0xc) > size || u32(p + 0xc) < header)
        return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);

    data = header;
    if (!fits(data, 0x18, size) || memcmp(p + data, "DATA", 4) != 0)
        return ROM3DS_INVALID_FORMAT;
    count = u32(p + data + 0x10);
    if (count == 0 || !resolve(p, size, data + 0x14, &dict))
        return ROM3DS_INVALID_FORMAT;
    if (!fits(dict, 0x2c, size) || memcmp(p + dict, "DICT", 4) != 0 ||
        u32(p + dict + 8) != count)
        return ROM3DS_INVALID_FORMAT;
    if (index >= count ||
        !resolve(p, size, dict + 0x1c + (uint64_t)index * 16 + 0xc, &object) || !fits(object, 0x4c, size) ||
        memcmp(p + object + 4, "TXOB", 4) != 0)
        return ROM3DS_INVALID_FORMAT;

    if (!resolve(p, size, object + 0xc, &name) ||
        !memchr(p + name, '\0', size - (size_t)name))
        return ROM3DS_INVALID_FORMAT;
    height = u32(p + object + 0x18);
    width = u32(p + object + 0x1c);
    levels = u32(p + object + 0x28);
    format = u32(p + object + 0x34);
    if (!width || !height || width > MAX_DIMENSION || height > MAX_DIMENSION ||
        !levels || levels > MAX_MIP_LEVELS || format > BCTEX_ETC1A4)
        return ROM3DS_INVALID_FORMAT;

    if ((u32(p + object) & 0x1f) == CUBE_TYPE) {
        /* Cube maps list six faces, each with its own size and data offset. */
        faces = 6;
        for (face = 0; face < faces; ++face) {
            uint64_t entry;
            if (!resolve(p, size, object + 0x38 + (uint64_t)face * 4, &entry) ||
                !fits(entry, 0x10, size))
                return ROM3DS_INVALID_FORMAT;
            data_size = u32(p + entry + 8);
            if (!resolve(p, size, entry + 0xc, &pixels) || !fits(pixels, data_size, size) ||
                data_size < pixel_data_size(width, height, levels, format))
                return ROM3DS_INVALID_FORMAT;
            if (face == 0) {
                first = pixels;
                first_size = data_size;
            }
        }
    } else {
        data_size = u32(p + object + 0x44);
        if (!resolve(p, size, object + 0x48, &pixels) || !fits(pixels, data_size, size) ||
            data_size < pixel_data_size(width, height, levels, format))
            return ROM3DS_INVALID_FORMAT;
        first = pixels;
        first_size = data_size;
    }

    info->name = (const char *)p + name;
    info->data = p + first;
    info->data_size = first_size;
    info->width = width;
    info->height = height;
    info->mip_levels = levels;
    info->texture_count = count;
    info->face_count = faces;
    info->format = (bctex_format)format;
    return ROM3DS_OK;
}

const char *bctex_format_name(bctex_format format)
{
    static const char *const names[] = {
        "RGBA8", "RGB8", "RGBA5551", "RGB565", "RGBA4", "LA8", "HILO8",
        "L8", "A8", "LA4", "L4", "A4", "ETC1", "ETC1A4"
    };
    return (unsigned)format <= BCTEX_ETC1A4 ? names[format] : "unknown";
}

rom3ds_result bctex_parse(const void *buffer, size_t size, bctex_info *info)
{
    return bctex_parse_index(buffer, size, 0, info);
}

/* Interleaves the low three bits of x and y (x in the even bits). */
static unsigned morton(unsigned x, unsigned y)
{
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

static unsigned char clamp8(int v)
{
    return (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static unsigned char expand4(unsigned v)
{
    return (unsigned char)(v * 17);
}

static unsigned char expand5(unsigned v)
{
    return (unsigned char)(v << 3 | v >> 2);
}

static unsigned char expand6(unsigned v)
{
    return (unsigned char)(v << 2 | v >> 4);
}

/* Decodes one 4x4 ETC1 block (stored as a little-endian 64-bit word); pixel (x, y) is out[y * 4 + x]. */
static void etc1_block(const unsigned char *src, unsigned char out[16][3])
{
    static const int tables[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42},
                                     {18, 60}, {24, 80}, {33, 106}, {47, 183}};
    uint32_t hi = u32(src + 4), lo = u32(src);
    int diff = (hi >> 1) & 1, flip = hi & 1;
    int base[2][3], table[2], x, y, c;

    table[0] = (hi >> 5) & 7;
    table[1] = (hi >> 2) & 7;
    for (c = 0; c < 3; ++c) {
        unsigned byte = (hi >> (24 - 8 * c)) & 0xff;
        if (diff) {
            int delta = (int)(byte & 7);
            if (delta >= 4) delta -= 8;
            base[0][c] = expand5(byte >> 3);
            base[1][c] = expand5((unsigned)((int)(byte >> 3) + delta) & 31);
        } else {
            base[0][c] = expand4(byte >> 4);
            base[1][c] = expand4(byte & 15);
        }
    }
    for (x = 0; x < 4; ++x) {
        for (y = 0; y < 4; ++y) {
            unsigned i = (unsigned)(x * 4 + y);
            unsigned index = ((lo >> (16 + i)) & 1) << 1 | ((lo >> i) & 1);
            int sub = flip ? y >= 2 : x >= 2;
            int modifier = tables[table[sub]][index & 1] * (index & 2 ? -1 : 1);
            for (c = 0; c < 3; ++c) out[y * 4 + x][c] = clamp8(base[sub][c] + modifier);
        }
    }
}

/* Reads one texel of a non-ETC format at texel number `n` of the data. */
static void read_texel(const unsigned char *src, uint32_t format, size_t n, unsigned char px[4])
{
    unsigned value = 0;

    switch (format) {
    case BCTEX_RGBA8:
        src += n * 4;
        px[0] = src[3]; px[1] = src[2]; px[2] = src[1]; px[3] = src[0];
        break;
    case BCTEX_RGB8:
        src += n * 3;
        px[0] = src[2]; px[1] = src[1]; px[2] = src[0]; px[3] = 255;
        break;
    case BCTEX_RGBA5551:
        value = (unsigned)src[n * 2] | (unsigned)src[n * 2 + 1] << 8;
        px[0] = expand5(value >> 11); px[1] = expand5((value >> 6) & 31);
        px[2] = expand5((value >> 1) & 31); px[3] = (value & 1) ? 255 : 0;
        break;
    case BCTEX_RGB565:
        value = (unsigned)src[n * 2] | (unsigned)src[n * 2 + 1] << 8;
        px[0] = expand5(value >> 11); px[1] = expand6((value >> 5) & 63);
        px[2] = expand5(value & 31); px[3] = 255;
        break;
    case BCTEX_RGBA4:
        value = (unsigned)src[n * 2] | (unsigned)src[n * 2 + 1] << 8;
        px[0] = expand4(value >> 12); px[1] = expand4((value >> 8) & 15);
        px[2] = expand4((value >> 4) & 15); px[3] = expand4(value & 15);
        break;
    case BCTEX_LA8:
        px[0] = px[1] = px[2] = src[n * 2 + 1]; px[3] = src[n * 2];
        break;
    case BCTEX_HILO8:
        px[0] = src[n * 2 + 1]; px[1] = src[n * 2]; px[2] = 0; px[3] = 255;
        break;
    case BCTEX_L8:
        px[0] = px[1] = px[2] = src[n]; px[3] = 255;
        break;
    case BCTEX_A8:
        px[0] = px[1] = px[2] = 0; px[3] = src[n];
        break;
    case BCTEX_LA4:
        px[0] = px[1] = px[2] = expand4(src[n] >> 4); px[3] = expand4(src[n] & 15);
        break;
    default: /* L4 and A4 pack two texels per byte, the first in the low nibble. */
        value = (n & 1) ? src[n / 2] >> 4 : src[n / 2] & 15;
        if (format == BCTEX_L4) {
            px[0] = px[1] = px[2] = expand4(value); px[3] = 255;
        } else {
            px[0] = px[1] = px[2] = 0; px[3] = expand4(value);
        }
        break;
    }
}

rom3ds_result bctex_level_dimensions(const bctex_info *info, uint32_t level,
                                     uint32_t *width, uint32_t *height)
{
    if (!info || !width || !height || !info->width || level >= info->mip_levels)
        return ROM3DS_INVALID_ARGUMENT;
    *width = (info->width >> level) ? info->width >> level : 1;
    *height = (info->height >> level) ? info->height >> level : 1;
    return ROM3DS_OK;
}

rom3ds_result bctex_decode(const bctex_info *info, uint32_t level, unsigned char *rgba,
                           size_t rgba_size)
{
    uint32_t width, height, tiles_x, tiles_y, tx, ty, i;
    const unsigned char *src;
    rom3ds_result result = bctex_level_dimensions(info, level, &width, &height);

    if (result != ROM3DS_OK || !rgba || !info->data || info->format > BCTEX_ETC1A4 ||
        rgba_size / 4 / width < height)
        return ROM3DS_INVALID_ARGUMENT;
    src = info->data + pixel_data_size(info->width, info->height, level, info->format);
    if (pixel_data_size(info->width, info->height, level + 1, info->format) > info->data_size)
        return ROM3DS_INVALID_FORMAT;
    tiles_x = (width + 7) / 8;
    tiles_y = (height + 7) / 8;

    for (ty = 0; ty < tiles_y; ++ty) {
        for (tx = 0; tx < tiles_x; ++tx) {
            size_t tile = (size_t)ty * tiles_x + tx;
            if (info->format >= BCTEX_ETC1) {
                /* Four blocks per tile: top-left, top-right, bottom-left, bottom-right. */
                size_t block_size = info->format == BCTEX_ETC1 ? 8 : 16;
                unsigned b, k;
                for (b = 0; b < 4; ++b) {
                    const unsigned char *data = src + (tile * 4 + b) * block_size;
                    unsigned char block[16][3];
                    etc1_block(data + block_size - 8, block);
                    for (k = 0; k < 16; ++k) {
                        uint32_t x = tx * 8 + (b & 1) * 4 + (k & 3);
                        uint32_t y = ty * 8 + (b >> 1) * 4 + (k >> 2);
                        unsigned char px[4];
                        if (x >= width || y >= height) continue;
                        memcpy(px, block[k], 3);
                        px[3] = 255;
                        if (info->format == BCTEX_ETC1A4) {
                            /* Alpha nibbles run down each column of the block. */
                            unsigned n = (k & 3) * 4 + (k >> 2);
                            px[3] = expand4((data[n / 2] >> (4 * (n & 1))) & 15);
                        }
                        memcpy(rgba + ((size_t)y * width + x) * 4, px, 4);
                    }
                }
            } else {
                for (i = 0; i < 64; ++i) {
                    uint32_t x = tx * 8 + (i & 7), y = ty * 8 + (i >> 3);
                    unsigned char px[4];
                    if (x >= width || y >= height) continue;
                    read_texel(src, info->format, tile * 64 + morton(i & 7, i >> 3), px);
                    memcpy(rgba + ((size_t)y * width + x) * 4, px, 4);
                }
            }
        }
    }
    return ROM3DS_OK;
}
