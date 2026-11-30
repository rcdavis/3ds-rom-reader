#ifndef SMDH3DS_H
#define SMDH3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SMDH_LANGUAGE_COUNT 16
#define SMDH_SIZE 0x36c0
#define SMDH_SMALL_ICON_SIZE 24
#define SMDH_LARGE_ICON_SIZE 48

/* Language slots, in file order. */
enum {
    SMDH_JAPANESE, SMDH_ENGLISH, SMDH_FRENCH, SMDH_GERMAN, SMDH_ITALIAN,
    SMDH_SPANISH, SMDH_SIMPLIFIED_CHINESE, SMDH_KOREAN, SMDH_DUTCH,
    SMDH_PORTUGUESE, SMDH_RUSSIAN, SMDH_TRADITIONAL_CHINESE
};

typedef struct {
    /* NUL-terminated UTF-8 (at most 128, 256 and 128 UTF-16 units each). */
    char short_title[0x80 * 3 + 1];
    char long_title[0x100 * 3 + 1];
    char publisher[0x80 * 3 + 1];
} smdh_title;

typedef struct {
    uint16_t version;
    smdh_title titles[SMDH_LANGUAGE_COUNT];
    unsigned char age_ratings[16];
    uint32_t region_lock;
    uint32_t flags;
    uint16_t eula_version;
    uint32_t cec_id;
    /* Raw little-endian RGB565 pixels, 3DS tiled (Morton order in 8x8 tiles);
       refer into the buffer passed to smdh_parse. */
    const unsigned char *small_icon; /* 24x24 */
    const unsigned char *large_icon; /* 48x48 */
} smdh_info;

/*
 * Parses an SMDH (icon and title block) already read into memory. `info`
 * refers into `buffer`, which must outlive it. Returns ROM3DS_INVALID_FORMAT
 * for a bad magic or a buffer shorter than SMDH_SIZE.
 */
rom3ds_result smdh_parse(const void *buffer, size_t size, smdh_info *info);

/*
 * Decodes an icon into row-major RGBA8 (4 bytes per pixel, top row first).
 * `rgba` must hold size * size * 4 bytes, where size is SMDH_SMALL_ICON_SIZE
 * or SMDH_LARGE_ICON_SIZE.
 */
void smdh_icon_rgba(const unsigned char *icon, unsigned size, unsigned char *rgba);

#ifdef __cplusplus
}
#endif

#endif
