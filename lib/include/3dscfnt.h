#ifndef CFNT3DS_H
#define CFNT3DS_H

#include "3dsbctex.h"
#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int8_t left;
    uint8_t glyph;
    uint8_t character;
} cfnt_width;

typedef struct {
    uint32_t type;
    uint32_t encoding;
    uint32_t line_feed;
    uint32_t height;
    uint32_t width;
    uint32_t ascent;
    /* Glyph index drawn for a character the font does not map. */
    uint32_t alternate_index;
    cfnt_width default_width;
    uint32_t cell_width;
    uint32_t cell_height;
    uint32_t baseline;
    uint32_t max_char_width;
    /* Each sheet is a sheet_width x sheet_height texture of columns x rows cells. */
    uint32_t sheet_count;
    uint32_t sheet_width;
    uint32_t sheet_height;
    uint32_t columns;
    uint32_t rows;
    bctex_format sheet_format;
    /* Raw, still tiled/compressed pixels of every sheet, one after another;
       refers into the buffer passed to cfnt_parse. */
    const unsigned char *sheets;
    size_t sheet_size;
    /* One more than the highest glyph index that has a width. */
    uint32_t glyph_count;
    const unsigned char *buffer;
    size_t size;
    size_t first_width_block;
    size_t first_map_block;
} cfnt_info;

/*
 * Parses a little-endian CFNT (.bcfnt) font already read into memory,
 * including every width (CWDH) and character map (CMAP) block. `info` refers
 * into `buffer`, which must outlive it. Returns ROM3DS_INVALID_FORMAT for
 * malformed or truncated input.
 */
rom3ds_result cfnt_parse(const void *buffer, size_t size, cfnt_info *info);

/* Looks up the glyph index of a UTF-16 code unit; returns 0 if it is unmapped. */
int cfnt_glyph_index(const cfnt_info *info, uint32_t code, uint32_t *index);

/* Looks up the widths of a glyph index; returns 0 if it has none. */
int cfnt_glyph_width(const cfnt_info *info, uint32_t index, cfnt_width *width);

#ifdef __cplusplus
}
#endif

#endif
