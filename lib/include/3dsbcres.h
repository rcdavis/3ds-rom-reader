#ifndef BCRES3DS_H
#define BCRES3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The object dictionaries of a CGFX container, in file order. */
typedef enum {
    BCRES_MODELS = 0,
    BCRES_TEXTURES,
    BCRES_LUTS,
    BCRES_MATERIALS,
    BCRES_SHADERS,
    BCRES_CAMERAS,
    BCRES_LIGHTS,
    BCRES_FOGS,
    BCRES_SCENES,
    BCRES_SKELETAL_ANIMATIONS,
    BCRES_MATERIAL_ANIMATIONS,
    BCRES_VISIBILITY_ANIMATIONS,
    BCRES_CAMERA_ANIMATIONS,
    BCRES_LIGHT_ANIMATIONS,
    BCRES_FOG_ANIMATIONS,
    BCRES_EMITTERS,
    BCRES_TYPE_COUNT
} bcres_type;

typedef struct {
    /* Number of objects of each bcres_type. */
    uint32_t counts[BCRES_TYPE_COUNT];
} bcres_info;

/* Return nonzero to stop listing early. `name` is valid only during the call. */
typedef int (*bcres_object_callback)(const char *name, void *user);
typedef bcres_object_callback bcres_model_callback;

/*
 * Parses the header and every object dictionary of a little-endian CGFX
 * container (.bcres, or a .bin that holds one) already read into memory, and
 * reports how many objects of each type it holds. Object contents are not
 * decoded. Returns ROM3DS_INVALID_FORMAT for malformed or truncated input;
 * `info` is zeroed on failure.
 */
rom3ds_result bcres_parse(const void *buffer, size_t size, bcres_info *info);

/* Lists the names of the objects of one type, in dictionary order. */
rom3ds_result bcres_list(const void *buffer, size_t size, bcres_type type,
                         bcres_object_callback callback, void *user);

/* Shorthand for bcres_list with BCRES_MODELS. */
rom3ds_result bcres_list_models(const void *buffer, size_t size,
                                bcres_model_callback callback, void *user);

const char *bcres_type_name(bcres_type type);

/*
 * Textures embedded in a container can be read with bctex_parse_index from
 * 3dsbctex.h, for indexes below `counts[BCRES_TEXTURES]`.
 */

#ifdef __cplusplus
}
#endif
#endif
