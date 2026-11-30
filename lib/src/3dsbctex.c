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
