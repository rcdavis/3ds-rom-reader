#ifndef BCRES3DS_H
#define BCRES3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Return nonzero to stop listing early. `name` is valid only during the call. */
typedef int (*bcres_model_callback)(const char *name, void *user);

/*
 * Lists the models of a little-endian CGFX container (.bcres, or a .bin that
 * holds one) already read into memory. A container without models succeeds
 * without invoking the callback. Returns ROM3DS_INVALID_FORMAT for malformed
 * or truncated input.
 */
rom3ds_result bcres_list_models(const void *buffer, size_t size,
                                bcres_model_callback callback, void *user);

#ifdef __cplusplus
}
#endif
#endif
