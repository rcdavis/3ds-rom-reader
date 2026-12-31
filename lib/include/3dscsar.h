#ifndef CSAR3DS_H
#define CSAR3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* Entries in each INFO table. */
    uint32_t sound_count;
    uint32_t bank_count;
    uint32_t player_count;
    uint32_t wave_archive_count;
    uint32_t set_count;
    uint32_t group_count;
    uint32_t file_count;
    /* Blocks inside the buffer passed to csar_parse; the buffer must outlive
       this structure. */
    const unsigned char *info;
    size_t info_size;
    const unsigned char *file;
    size_t file_size;
    /* Name table from the STRG block; NULL if the archive has no names. */
    const unsigned char *strings;
    size_t strings_size;
} csar_info;

typedef enum {
    CSAR_SOUND_STREAM,
    CSAR_SOUND_WAVE,
    CSAR_SOUND_SEQUENCE
} csar_sound_type;

typedef struct {
    csar_sound_type type;
    /* NUL-terminated, inside the archive's buffer; NULL if it has no name. */
    const char *name;
    /* The file that plays the sound (a CWSD for a wave sound). */
    uint32_t file_index;
    /* For a wave sound, its entry in the CWSD file; otherwise zero. */
    uint32_t wave_sound_index;
    /* Archive volume (0-127) and the stored pan mode and curve. */
    uint8_t volume, pan_mode, pan_curve;
} csar_sound;

typedef struct {
    uint32_t index;
    /*
     * A file stored in the archive has `data` and `size` set (and `path`
     * NULL). One stored outside it, such as a streamed .bcstm, has `path` set
     * to its location relative to the ROM's sound directory and a NULL `data`.
     * A file with neither was not given a place in the main FILE block.
     */
    const unsigned char *data;
    uint64_t size;
    const char *path;
} csar_file;

/* Return nonzero to stop listing early. */
typedef int (*csar_file_callback)(const csar_file *file, void *user);

/*
 * Parses the header, INFO tables and, if present, the STRG name table of a
 * little-endian CSAR sound archive (a `.snd` or `.bcsar` file) already read
 * into memory. Returns ROM3DS_INVALID_FORMAT for malformed or truncated input.
 */
rom3ds_result csar_parse(const void *buffer, size_t size, csar_info *info);

/* Describes sound `index`, which must be below info->sound_count. */
rom3ds_result csar_sound_at(const csar_info *info, uint32_t index,
                            csar_sound *sound);

/* Locates entry `index` of the file table, below info->file_count. */
rom3ds_result csar_file_at(const csar_info *info, uint32_t index,
                           csar_file *file);

/*
 * Gets the file table index of wave archive `index` (a CWAR), which must be
 * below info->wave_archive_count.
 */
rom3ds_result csar_wave_archive_file(const csar_info *info, uint32_t index,
                                     uint32_t *file_index);

/*
 * Lists the entries of the file table. The embedded files are themselves
 * sound formats (CWSD, CWAR, CSEQ, CBNK, CSTM, CGRP, ...), recognizable by
 * their first four bytes.
 */
rom3ds_result csar_list_files(const csar_info *info, csar_file_callback callback,
                              void *user);

#ifdef __cplusplus
}
#endif

#endif
