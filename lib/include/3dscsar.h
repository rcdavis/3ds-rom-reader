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
} csar_info;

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
 * Parses the header and INFO tables of a little-endian CSAR sound archive (a
 * `.snd` file) already read into memory. Sound names (the STRG block) are not
 * read: none of the archives in the game's ROM carry one. Returns
 * ROM3DS_INVALID_FORMAT for malformed or truncated input.
 */
rom3ds_result csar_parse(const void *buffer, size_t size, csar_info *info);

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
