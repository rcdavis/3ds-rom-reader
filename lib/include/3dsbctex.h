#ifndef BCTEX3DS_H
#define BCTEX3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BCTEX_RGBA8 = 0,
    BCTEX_RGB8,
    BCTEX_RGBA5551,
    BCTEX_RGB565,
    BCTEX_RGBA4,
    BCTEX_LA8,
    BCTEX_HILO8,
    BCTEX_L8,
    BCTEX_A8,
    BCTEX_LA4,
    BCTEX_L4,
    BCTEX_A4,
    BCTEX_ETC1,
    BCTEX_ETC1A4
} bctex_format;

typedef struct {
    /* Both pointers refer into the buffer passed to bctex_parse. */
    const char *name;
    /* For a cube map, the first face only. */
    const unsigned char *data;
    size_t data_size;
    uint32_t width;
    uint32_t height;
    uint32_t mip_levels;
    /* Textures declared by the file; only the first is described here. */
    uint32_t texture_count;
    /* 1 for a plain texture, 6 for a cube map. */
    uint32_t face_count;
    bctex_format format;
} bctex_info;

/*
 * Parses a little-endian CGFX (.bctex) file already read into memory.
 * `data` is the raw, still tiled/compressed pixel data for all mip levels;
 * it is not decoded. Returns ROM3DS_INVALID_FORMAT for malformed or truncated
 * input. `info` is zeroed on failure.
 */
rom3ds_result bctex_parse(const void *buffer, size_t size, bctex_info *info);
/*
 * Like bctex_parse, but describes texture `index` of the file. This reads the
 * textures embedded in a .bcres container; an index at or past
 * `texture_count` returns ROM3DS_INVALID_FORMAT.
 */
rom3ds_result bctex_parse_index(const void *buffer, size_t size, uint32_t index,
                                bctex_info *info);
const char *bctex_format_name(bctex_format format);

#ifdef __cplusplus
}
#endif
#endif
