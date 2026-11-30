#ifndef MSBT3DS_H
#define MSBT3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* Number of messages in the TXT2 section. */
    uint32_t message_count;
    /* Nonzero if the text is UTF-8 rather than UTF-16. */
    int utf8;
    /* Sections inside the buffer passed to msbt_parse; the label section is
       empty if the file has none. */
    const unsigned char *text;
    size_t text_size;
    const unsigned char *labels;
    size_t labels_size;
} msbt_info;

/*
 * Parses the header and sections of a little-endian MSBT message file
 * ("MsgStdBn", as found in the game's `msg_*.bin` files) already read into
 * memory. `info` refers into `buffer`, which must outlive it. Returns
 * ROM3DS_INVALID_FORMAT for malformed input, including message offsets that
 * reach outside the text section.
 */
rom3ds_result msbt_parse(const void *buffer, size_t size, msbt_info *info);

/*
 * Converts message `index` to UTF-8, NUL-terminated. Control tags are written
 * as "{group.type}" and their parameters are dropped. At most `capacity`
 * bytes are written, and `*length` (if not NULL) receives the full length
 * without the terminator, so a result of `*length >= capacity` was truncated.
 * Returns ROM3DS_INVALID_ARGUMENT for an index out of range.
 */
rom3ds_result msbt_message(const msbt_info *info, uint32_t index, char *out,
                           size_t capacity, size_t *length);

/* Return nonzero to stop listing early. `name` is not NUL-terminated. */
typedef int (*msbt_label_callback)(const char *name, size_t length,
                                   uint32_t index, void *user);

/* Calls `callback` for every label and the message index it names. */
rom3ds_result msbt_labels(const msbt_info *info, msbt_label_callback callback,
                          void *user);

#ifdef __cplusplus
}
#endif

#endif
