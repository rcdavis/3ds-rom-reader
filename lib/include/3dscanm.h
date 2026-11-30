#ifndef CANM3DS_H
#define CANM3DS_H

#include "3dsbcres.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CANM_FLOAT = 0,
    CANM_INTEGER,
    CANM_BOOLEAN,
    CANM_VECTOR2D,
    CANM_VECTOR3D,
    CANM_TRANSFORM,
    CANM_RGBA,
    CANM_TEXTURE,
    CANM_QUAT_TRANSFORM,
    CANM_MTX_TRANSFORM
} canm_primitive;

/* What happens outside the frame range of a curve or track. */
typedef enum {
    CANM_LOOP_NONE = 0,
    CANM_LOOP_REPEAT,
    CANM_LOOP_MIRRORED_REPEAT,
    CANM_LOOP_RELATIVE_REPEAT
} canm_loop;

/* The curve slots of a CANM_TRANSFORM element, for canm_get_curve. */
enum {
    CANM_SCALE_X = 0,
    CANM_SCALE_Y,
    CANM_SCALE_Z,
    CANM_ROTATION_X, /* Euler angles */
    CANM_ROTATION_Y,
    CANM_ROTATION_Z,
    CANM_ROTATION_W,
    CANM_TRANSLATION_X,
    CANM_TRANSLATION_Y,
    CANM_TRANSLATION_Z
};

typedef struct {
    const char *name;
    /* The kind of object animated, such as "SkeletalAnimation". */
    const char *target;
    uint32_t loop_mode; /* 0 plays once, 1 loops */
    float frame_count;
    uint32_t element_count;

    const unsigned char *buffer;
    size_t size;
    uint64_t object;
} canm_animation;

typedef struct {
    /* What is animated: a bone name for skeletal animations, or a path such as
       Materials["name"].MaterialColor.Diffuse. */
    const char *name;
    canm_primitive primitive;
    uint32_t flags; /* raw element flags */
} canm_element;

typedef enum {
    CANM_CURVE_ABSENT,   /* the component is not animated */
    CANM_CURVE_CONSTANT, /* `value` for all frames */
    CANM_CURVE_KEYED     /* key frames, read with canm_get_key */
} canm_curve_kind;

typedef enum {
    CANM_KEYS_HERMITE128 = 0,
    CANM_KEYS_HERMITE64,
    CANM_KEYS_HERMITE48,
    CANM_KEYS_UNIFIED_HERMITE96,
    CANM_KEYS_UNIFIED_HERMITE48,
    CANM_KEYS_UNIFIED_HERMITE32,
    CANM_KEYS_STEP_LINEAR64,
    CANM_KEYS_STEP_LINEAR32
} canm_key_format;

typedef struct {
    float frame;
    float value;
    /* Hermite tangents exactly as stored, that is without the curve's value
       scale applied. Formats without separate tangents repeat one slope;
       step/linear formats have none (0). */
    float in_slope;
    float out_slope;
} canm_key;

typedef struct {
    canm_curve_kind kind;
    float value; /* CANM_CURVE_CONSTANT */
    /* Constant and keyed curves. */
    float start_frame;
    float end_frame;
    canm_loop pre_repeat;
    canm_loop post_repeat;
    /* Keyed curves. */
    canm_key_format format;
    int linear; /* the curve's linear-interpolation flag, as stored */
    uint32_t key_count;
    float frame_scale;
    float value_scale;
    float value_offset;
    const unsigned char *keys;
} canm_curve;

/* One bit per frame, from start_frame. */
typedef struct {
    float start_frame;
    float end_frame;
    canm_loop pre_repeat;
    canm_loop post_repeat;
    uint32_t count;
    const unsigned char *bits;
} canm_boolean_track;

/*
 * One component of a CANM_QUAT_TRANSFORM element, baked per frame: `count`
 * values of `components` floats each, or a single value for every frame when
 * `count` is 1.
 */
typedef struct {
    int exists;
    float start_frame;
    float end_frame;
    uint32_t count;
    uint32_t components; /* 3 for scale and translation, 4 for rotation */
    const unsigned char *data;
} canm_track;

typedef struct {
    canm_track scale;
    canm_track rotation;
    canm_track translation;
} canm_quat_transform;

/*
 * Opens animation `index` (in dictionary order, as bcres_list lists them) of
 * one of the animation types BCRES_SKELETAL_ANIMATIONS to
 * BCRES_FOG_ANIMATIONS of a CGFX container already read into memory, and
 * validates every element: each curve, key table, boolean track and baked
 * track of an element whose primitive type is supported is checked to lie
 * inside the buffer. The getters below cannot fail for valid indexes
 * afterwards. `anim` and everything obtained from it refer into `buffer`,
 * which must outlive them. Returns ROM3DS_INVALID_FORMAT for malformed or
 * truncated input.
 *
 * Supported primitives are CANM_FLOAT, CANM_BOOLEAN, CANM_VECTOR2D,
 * CANM_VECTOR3D, CANM_TRANSFORM, CANM_RGBA and CANM_QUAT_TRANSFORM. The
 * contents of CANM_INTEGER, CANM_TEXTURE and CANM_MTX_TRANSFORM elements are
 * not decoded; they are still listed by canm_get_element.
 */
rom3ds_result canm_open(const void *buffer, size_t size, bcres_type type,
                        uint32_t index, canm_animation *anim);

rom3ds_result canm_get_element(const canm_animation *anim, uint32_t index,
                               canm_element *element);

/*
 * Number of curve slots of an element of this primitive type: 1 for float, 2
 * and 3 for the vectors, 4 for RGBA, 10 for transforms (see the CANM_SCALE_X
 * enumeration), 0 for the rest.
 */
uint32_t canm_curve_count(canm_primitive primitive);

/* Reads curve `slot` (below canm_curve_count) of a curve based element. */
rom3ds_result canm_get_curve(const canm_animation *anim, uint32_t element,
                             uint32_t slot, canm_curve *curve);

/* Decodes key `index` of a keyed curve. Returns 0 if there is no such key. */
int canm_get_key(const canm_curve *curve, uint32_t index, canm_key *key);

rom3ds_result canm_get_boolean(const canm_animation *anim, uint32_t element,
                               canm_boolean_track *track);

/* Returns bit `index` (below count) of a boolean track. */
int canm_boolean_value(const canm_boolean_track *track, uint32_t index);

rom3ds_result canm_get_quat_transform(const canm_animation *anim, uint32_t element,
                                      canm_quat_transform *transform);

/*
 * Reads value `index` of a track into out[0..3] (unused components are 0).
 * Returns 0 if there is no such value.
 */
int canm_track_value(const canm_track *track, uint32_t index, float out[4]);

/*
 * Samples a curve at `frame`, applying its pre/post repeat modes outside
 * [start_frame, end_frame]. Constant curves give their value, keyed curves are
 * interpolated (Hermite for the Hermite key formats; for the step/linear
 * formats linear if the curve's linear flag is set, else stepped). Returns 0
 * and leaves `out` untouched for an absent curve, so the caller can use its
 * default.
 */
int canm_eval_curve(const canm_curve *curve, float frame, float *out);

/* Samples a boolean track; frames outside it follow its repeat modes. */
int canm_eval_boolean(const canm_boolean_track *track, float frame);

/*
 * Samples a baked track into out[0..3], linearly interpolating between
 * frames (rotations are renormalized). Returns 0 if the track does not exist.
 */
int canm_eval_track(const canm_track *track, float frame, float out[4]);

#ifdef __cplusplus
}
#endif

#endif
