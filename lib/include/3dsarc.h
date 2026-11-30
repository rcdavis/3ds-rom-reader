#ifndef ARC3DS_H
#define ARC3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* UTF-8 path relative to the archive root, valid only during the callback. */
    const char *path;
    int is_directory;
    /* Only valid for a file: location within the buffer passed to darc_list. */
    uint64_t offset;
    uint64_t size;
} darc_entry;

/* Return nonzero to stop listing early. */
typedef int (*darc_callback)(const darc_entry *entry, void *user);

/*
 * Lists every entry of a little-endian DARC (.arc) archive already read into
 * memory. Returns ROM3DS_INVALID_FORMAT for malformed or truncated input,
 * including entries that reach outside the buffer.
 */
rom3ds_result darc_list(const void *buffer, size_t size,
                        darc_callback callback, void *user);

/*
 * Decompresses an LZ11 stream (a .zrc file). On success `*out` is allocated
 * with malloc and owned by the caller. A stream declaring more than
 * `max_size` bytes is rejected with ROM3DS_INVALID_FORMAT.
 */
rom3ds_result lz11_decompress(const void *buffer, size_t size, size_t max_size,
                              void **out, size_t *out_size);

#ifdef __cplusplus
}
#endif
#endif
