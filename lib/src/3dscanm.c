#include "3dscanm.h"

#include <string.h>

#define CANM_HEADER 0x28
#define ELEMENT_HEADER 0x10
#define GROUP_HEADER 0x14
#define KEYED_GROUP_HEADER 0x18
#define CURVE_HEADER 0x14
#define BOOLEAN_GROUP_HEADER 0x10
#define TRACK_HEADER 0x10
#define TRANSFORM_SLOTS 10
#define MAX_PRIMITIVE CANM_MTX_TRANSFORM

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static float f32(const unsigned char *p)
{
    uint32_t bits = u32(p);
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/* Resolves the self-relative (signed) offset stored at `field`. */
static int resolve(const unsigned char *p, size_t size, uint64_t field, uint64_t *out)
{
    int64_t target;
    if (!fits(field, 4, size)) return 0;
    target = (int64_t)field + (int32_t)u32(p + field);
    if (target < 0 || (uint64_t)target >= size) return 0;
    *out = (uint64_t)target;
    return 1;
}

static int string_at(const unsigned char *p, size_t size, uint64_t field,
                     const char **out)
{
    uint64_t target;
    if (!resolve(p, size, field, &target) ||
        !memchr(p + target, '\0', size - (size_t)target))
        return 0;
    *out = (const char *)p + target;
    return 1;
}

static int is_finite(float value)
{
    return value - value == 0.0f;
}

static uint32_t key_size(canm_key_format format)
{
    static const uint32_t sizes[] = {16, 8, 6, 12, 6, 4, 8, 4};
    return sizes[format];
}

/* Whether the curve header of this format has the scale/offset floats. */
static int has_scaling(canm_key_format format)
{
    return format != CANM_KEYS_HERMITE128 &&
           format != CANM_KEYS_UNIFIED_HERMITE96 &&
           format != CANM_KEYS_STEP_LINEAR64;
}

static int read_loop(unsigned char value, canm_loop *loop)
{
    if (value > CANM_LOOP_RELATIVE_REPEAT) return 0;
    *loop = (canm_loop)value;
    return 1;
}

static int element_object(const canm_animation *a, uint32_t index, uint64_t *object)
{
    const unsigned char *p = a->buffer;
    uint64_t dict;
    if (index >= a->element_count || !resolve(p, a->size, a->object + 0x1c, &dict))
        return 0;
    return resolve(p, a->size, dict + 0x1c + (uint64_t)index * 16 + 0xc, object);
}

uint32_t canm_curve_count(canm_primitive primitive)
{
    switch (primitive) {
    case CANM_FLOAT: return 1;
    case CANM_VECTOR2D: return 2;
    case CANM_VECTOR3D: return 3;
    case CANM_RGBA: return 4;
    case CANM_TRANSFORM: return TRANSFORM_SLOTS;
    default: return 0;
    }
}

static int read_element(const canm_animation *a, uint32_t index, canm_element *out)
{
    const unsigned char *p = a->buffer;
    uint64_t object;
    uint32_t primitive;
    if (!element_object(a, index, &object) || !fits(object, ELEMENT_HEADER, a->size))
        return 0;
    primitive = u32(p + object + 8);
    if (primitive > MAX_PRIMITIVE ||
        !string_at(p, a->size, object + 4, &out->name))
        return 0;
    out->primitive = (canm_primitive)primitive;
    out->flags = u32(p + object);
    return 1;
}

static int read_curve(const canm_animation *a, uint32_t element, uint32_t slot,
                      canm_curve *out)
{
    const unsigned char *p = a->buffer;
    canm_element e;
    canm_curve c;
    uint64_t object, group, curve, keys, bytes;
    uint32_t slots, constant_bit, absent_bit, flags, quantization;
    int32_t curves;

    if (!read_element(a, element, &e)) return 0;
    slots = canm_curve_count(e.primitive);
    if (slot >= slots) return 0;
    element_object(a, element, &object);
    if (e.primitive == CANM_TRANSFORM) {
        constant_bit = 6 + slot;
        absent_bit = 16 + slot;
    } else {
        constant_bit = slot;
        absent_bit = slots + slot;
    }
    if (!fits(object, 0xc + (uint64_t)slots * 4, a->size)) return 0;

    memset(&c, 0, sizeof c);
    c.frame_scale = 1.0f;
    c.value_scale = 1.0f;
    if (e.flags >> absent_bit & 1) {
        c.kind = CANM_CURVE_ABSENT;
        *out = c;
        return 1;
    }
    if (e.flags >> constant_bit & 1) {
        c.kind = CANM_CURVE_CONSTANT;
        c.value = f32(p + object + 0xc + slot * 4);
        *out = c;
        return 1;
    }

    if (!resolve(p, a->size, object + 0xc + slot * 4, &group) ||
        !fits(group, GROUP_HEADER, a->size) ||
        !read_loop(p[group + 8], &c.pre_repeat) ||
        !read_loop(p[group + 9], &c.post_repeat))
        return 0;
    c.start_frame = f32(p + group);
    c.end_frame = f32(p + group + 4);
    flags = u32(p + group + 0xc);
    if (flags >> 1 & 1) {
        c.kind = CANM_CURVE_CONSTANT;
        c.value = f32(p + group + 0x10);
        *out = c;
        return 1;
    }

    curves = (int32_t)u32(p + group + 0x10);
    if (!fits(group, KEYED_GROUP_HEADER, a->size) || curves < 1 ||
        !resolve(p, a->size, group + 0x14, &curve) ||
        !fits(curve, CURVE_HEADER, a->size))
        return 0;
    flags = u32(p + curve + 8);
    quantization = flags >> 5;
    if (quantization > CANM_KEYS_STEP_LINEAR32) return 0;
    c.kind = CANM_CURVE_KEYED;
    c.format = (canm_key_format)quantization;
    c.linear = flags >> 2 & 1;
    c.key_count = u32(p + curve + 0xc);
    keys = curve + CURVE_HEADER;
    if (has_scaling(c.format)) {
        if (!fits(keys, 12, a->size)) return 0;
        c.value_scale = f32(p + keys);
        c.value_offset = f32(p + keys + 4);
        c.frame_scale = f32(p + keys + 8);
        keys += 12;
    }
    bytes = (uint64_t)c.key_count * key_size(c.format);
    if (c.key_count > a->size || !fits(keys, bytes, a->size)) return 0;
    c.keys = p + keys;
    if (!is_finite(c.start_frame) || !is_finite(c.end_frame) ||
        !is_finite(c.value_scale) || !is_finite(c.value_offset) ||
        !is_finite(c.frame_scale))
        return 0;
    *out = c;
    return 1;
}

static int read_boolean(const canm_animation *a, uint32_t element,
                        canm_boolean_track *out)
{
    const unsigned char *p = a->buffer;
    canm_element e;
    canm_boolean_track t;
    uint64_t object, group, bits;
    float frames;

    if (!read_element(a, element, &e) || e.primitive != CANM_BOOLEAN) return 0;
    element_object(a, element, &object);
    if (!fits(object, ELEMENT_HEADER + 4, a->size) ||
        !resolve(p, a->size, object + 0xc, &group) ||
        !fits(group, BOOLEAN_GROUP_HEADER, a->size))
        return 0;
    memset(&t, 0, sizeof t);
    t.start_frame = f32(p + group);
    t.end_frame = f32(p + group + 4);
    frames = t.end_frame - t.start_frame;
    if (!is_finite(frames) || frames < 0 || frames > (float)a->size * 8 ||
        !read_loop(p[group + 8], &t.pre_repeat) ||
        !read_loop(p[group + 9], &t.post_repeat))
        return 0;
    t.count = (uint32_t)frames;
    if (t.count) {
        if (!resolve(p, a->size, group + 0xc, &bits) ||
            !fits(bits, ((uint64_t)t.count + 7) / 8, a->size))
            return 0;
        t.bits = p + bits;
    }
    *out = t;
    return 1;
}

static int read_track(const canm_animation *a, uint64_t object, uint32_t slot,
                      uint32_t constant_bit, uint32_t absent_bit, uint32_t flags,
                      uint32_t components, canm_track *out)
{
    const unsigned char *p = a->buffer;
    canm_track t;
    uint64_t track;
    float frames;

    memset(&t, 0, sizeof t);
    t.components = components;
    if (flags >> absent_bit & 1) {
        *out = t;
        return 1;
    }
    if (!resolve(p, a->size, object + 0xc + slot * 4, &track) ||
        !fits(track, TRACK_HEADER, a->size))
        return 0;
    t.exists = 1;
    t.start_frame = f32(p + track);
    t.end_frame = f32(p + track + 4);
    frames = t.end_frame - t.start_frame;
    if ((flags >> constant_bit & 1) || u32(p + track + 0xc)) {
        t.count = 1;
    } else {
        if (!is_finite(frames) || frames < 0 || frames > (float)a->size) return 0;
        t.count = (uint32_t)frames;
    }
    if (t.count) {
        if (!fits(track + TRACK_HEADER, (uint64_t)t.count * (components + 1) * 4, a->size))
            return 0;
        t.data = p + track + TRACK_HEADER;
    }
    *out = t;
    return 1;
}

static int read_quat_transform(const canm_animation *a, uint32_t element,
                               canm_quat_transform *out)
{
    canm_element e;
    canm_quat_transform q;
    uint64_t object;

    if (!read_element(a, element, &e) || e.primitive != CANM_QUAT_TRANSFORM) return 0;
    element_object(a, element, &object);
    if (!fits(object, ELEMENT_HEADER + 8, a->size)) return 0;
    if (!read_track(a, object, 0, 1, 4, e.flags, 4, &q.rotation) ||
        !read_track(a, object, 1, 0, 3, e.flags, 3, &q.translation) ||
        !read_track(a, object, 2, 2, 5, e.flags, 3, &q.scale))
        return 0;
    *out = q;
    return 1;
}

rom3ds_result canm_open(const void *buffer, size_t size, bcres_type type,
                        uint32_t index, canm_animation *anim)
{
    const unsigned char *p = buffer;
    canm_animation a;
    uint64_t header, dict, entry, object;
    uint32_t count, i;

    if (!buffer || !anim) return ROM3DS_INVALID_ARGUMENT;
    memset(anim, 0, sizeof *anim);
    if (type < BCRES_SKELETAL_ANIMATIONS || type > BCRES_FOG_ANIMATIONS)
        return ROM3DS_INVALID_ARGUMENT;
    if (size < 0x14 || memcmp(p, "CGFX", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = (uint64_t)p[6] | (uint64_t)p[7] << 8;
    if (header < 0x14 || u32(p + 0xc) > size || u32(p + 0xc) < header)
        return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);
    if (!fits(header, 0x8 + 8 * 16, size) || memcmp(p + header, "DATA", 4) != 0)
        return ROM3DS_INVALID_FORMAT;
    count = u32(p + header + 8 + (uint64_t)type * 8);
    if (index >= count ||
        !resolve(p, size, header + 0xc + (uint64_t)type * 8, &dict) ||
        !fits(dict, 0x1c, size) || memcmp(p + dict, "DICT", 4) != 0 ||
        u32(p + dict + 8) != count ||
        !fits(dict + 0x1c, (uint64_t)count * 16, size))
        return ROM3DS_INVALID_FORMAT;
    entry = dict + 0x1c + (uint64_t)index * 16;
    if (!resolve(p, size, entry + 0xc, &object) || !fits(object, CANM_HEADER, size) ||
        memcmp(p + object, "CANM", 4) != 0)
        return ROM3DS_INVALID_FORMAT;

    memset(&a, 0, sizeof a);
    a.buffer = p;
    a.size = size;
    a.object = object;
    if (!string_at(p, size, object + 8, &a.name) ||
        !string_at(p, size, object + 0xc, &a.target))
        return ROM3DS_INVALID_FORMAT;
    a.loop_mode = u32(p + object + 0x10);
    a.frame_count = f32(p + object + 0x14);
    a.element_count = u32(p + object + 0x18);
    if (!is_finite(a.frame_count) || a.element_count > size / 16)
        return ROM3DS_INVALID_FORMAT;
    if (a.element_count) {
        uint64_t elements;
        if (!resolve(p, size, object + 0x1c, &elements) || !fits(elements, 0x1c, size) ||
            memcmp(p + elements, "DICT", 4) != 0 ||
            u32(p + elements + 8) != a.element_count ||
            !fits(elements + 0x1c, (uint64_t)a.element_count * 16, size))
            return ROM3DS_INVALID_FORMAT;
    }

    for (i = 0; i < a.element_count; ++i) {
        canm_element e;
        uint32_t slot;
        if (!read_element(&a, i, &e)) return ROM3DS_INVALID_FORMAT;
        if (e.primitive == CANM_BOOLEAN) {
            canm_boolean_track t;
            if (!read_boolean(&a, i, &t)) return ROM3DS_INVALID_FORMAT;
        } else if (e.primitive == CANM_QUAT_TRANSFORM) {
            canm_quat_transform q;
            if (!read_quat_transform(&a, i, &q)) return ROM3DS_INVALID_FORMAT;
        } else {
            for (slot = 0; slot < canm_curve_count(e.primitive); ++slot) {
                canm_curve c;
                if (!read_curve(&a, i, slot, &c)) return ROM3DS_INVALID_FORMAT;
            }
        }
    }
    *anim = a;
    return ROM3DS_OK;
}

rom3ds_result canm_get_element(const canm_animation *anim, uint32_t index,
                               canm_element *element)
{
    if (!anim || !element) return ROM3DS_INVALID_ARGUMENT;
    return read_element(anim, index, element) ? ROM3DS_OK : ROM3DS_INVALID_ARGUMENT;
}

rom3ds_result canm_get_curve(const canm_animation *anim, uint32_t element,
                             uint32_t slot, canm_curve *curve)
{
    if (!anim || !curve) return ROM3DS_INVALID_ARGUMENT;
    return read_curve(anim, element, slot, curve) ? ROM3DS_OK : ROM3DS_INVALID_ARGUMENT;
}

int canm_get_key(const canm_curve *curve, uint32_t index, canm_key *key)
{
    const unsigned char *k;
    uint32_t v;
    float frame, value, in = 0, out = 0;

    if (!curve || !key || curve->kind != CANM_CURVE_KEYED || index >= curve->key_count)
        return 0;
    k = curve->keys + (size_t)index * key_size(curve->format);
    switch (curve->format) {
    case CANM_KEYS_HERMITE128:
        frame = f32(k);
        value = f32(k + 4);
        in = f32(k + 8);
        out = f32(k + 12);
        break;
    case CANM_KEYS_HERMITE64:
        v = u32(k);
        frame = (float)(v & 0xfff);
        value = (float)(v >> 12);
        in = (float)(int16_t)(k[4] | k[5] << 8) / 256.0f;
        out = (float)(int16_t)(k[6] | k[7] << 8) / 256.0f;
        break;
    case CANM_KEYS_HERMITE48: {
        uint32_t slopes = (uint32_t)k[3] | (uint32_t)k[4] << 8 | (uint32_t)k[5] << 16;
        int32_t a = (int32_t)(slopes & 0xfff), b = (int32_t)(slopes >> 12);
        frame = (float)k[0];
        value = (float)(k[1] | k[2] << 8);
        in = (float)(a >= 0x800 ? a - 0x1000 : a) / 32.0f;
        out = (float)(b >= 0x800 ? b - 0x1000 : b) / 32.0f;
        break;
    }
    case CANM_KEYS_UNIFIED_HERMITE96:
        frame = f32(k);
        value = f32(k + 4);
        in = out = f32(k + 8);
        break;
    case CANM_KEYS_UNIFIED_HERMITE48:
        frame = (float)(k[0] | k[1] << 8) / 32.0f;
        value = (float)(k[2] | k[3] << 8);
        in = out = (float)(int16_t)(k[4] | k[5] << 8) / 256.0f;
        break;
    case CANM_KEYS_UNIFIED_HERMITE32: {
        int32_t s = (int32_t)(u32(k) >> 20);
        frame = (float)k[0];
        value = (float)(u32(k) >> 8 & 0xfff);
        in = out = (float)(s >= 0x800 ? s - 0x1000 : s) / 32.0f;
        break;
    }
    case CANM_KEYS_STEP_LINEAR64:
        frame = f32(k);
        value = f32(k + 4);
        break;
    default:
        v = u32(k);
        frame = (float)(v & 0xfff);
        value = (float)(v >> 12);
        break;
    }
    key->frame = frame * curve->frame_scale;
    if (curve->format == CANM_KEYS_HERMITE128 ||
        curve->format == CANM_KEYS_UNIFIED_HERMITE96 ||
        curve->format == CANM_KEYS_STEP_LINEAR64)
        key->value = value;
    else
        key->value = value * curve->value_scale + curve->value_offset;
    key->in_slope = in;
    key->out_slope = out;
    return 1;
}

rom3ds_result canm_get_boolean(const canm_animation *anim, uint32_t element,
                               canm_boolean_track *track)
{
    if (!anim || !track) return ROM3DS_INVALID_ARGUMENT;
    return read_boolean(anim, element, track) ? ROM3DS_OK : ROM3DS_INVALID_ARGUMENT;
}

int canm_boolean_value(const canm_boolean_track *track, uint32_t index)
{
    if (!track || index >= track->count) return 0;
    return track->bits[index >> 3] >> (index & 7) & 1;
}

rom3ds_result canm_get_quat_transform(const canm_animation *anim, uint32_t element,
                                      canm_quat_transform *transform)
{
    if (!anim || !transform) return ROM3DS_INVALID_ARGUMENT;
    return read_quat_transform(anim, element, transform) ? ROM3DS_OK
                                                         : ROM3DS_INVALID_ARGUMENT;
}

int canm_track_value(const canm_track *track, uint32_t index, float out[4])
{
    const unsigned char *e;
    uint32_t i;

    if (!track || !out || !track->exists || index >= track->count) return 0;
    e = track->data + (size_t)index * (track->components + 1) * 4;
    for (i = 0; i < 4; ++i)
        out[i] = i < track->components ? f32(e + i * 4) : 0.0f;
    return 1;
}

#define FRAME_LIMIT 1e9f

/*
 * Maps `frame` into [start, end] according to the repeat mode that applies.
 * `cycles` receives the whole cycles skipped for relative repeat, else 0.
 */
static float wrap_frame(float start, float end, canm_loop pre, canm_loop post,
                        float frame, float *cycles)
{
    float range = end - start, t, c;
    long long whole;
    canm_loop mode;

    *cycles = 0;
    if (!is_finite(frame)) return start;
    if (frame > FRAME_LIMIT) frame = FRAME_LIMIT;
    if (frame < -FRAME_LIMIT) frame = -FRAME_LIMIT;
    if (!(range > 0)) return start;
    mode = frame < start ? pre : frame > end ? post : CANM_LOOP_NONE;
    if (mode == CANM_LOOP_NONE) return frame < start ? start : frame > end ? end : frame;
    whole = (long long)((frame - start) / range);
    c = (float)whole;
    if (c * range > frame - start) { c -= 1; --whole; }
    t = frame - start - c * range;
    if (t < 0) t = 0;
    if (t > range) t = range;
    if (mode == CANM_LOOP_MIRRORED_REPEAT && (whole & 1)) t = range - t;
    if (mode == CANM_LOOP_RELATIVE_REPEAT) *cycles = c;
    return start + t;
}

int canm_eval_curve(const canm_curve *c, float frame, float *out)
{
    canm_key k0, k1;
    uint32_t lo, hi;
    float f, cycles, dt, t, v;

    if (!c || !out || c->kind == CANM_CURVE_ABSENT) return 0;
    if (c->kind == CANM_CURVE_CONSTANT) {
        *out = c->value;
        return 1;
    }
    if (!c->key_count) {
        *out = 0;
        return 1;
    }
    f = wrap_frame(c->start_frame, c->end_frame, c->pre_repeat, c->post_repeat,
                   frame, &cycles);

    canm_get_key(c, 0, &k0);
    canm_get_key(c, c->key_count - 1, &k1);
    if (cycles != 0) cycles *= k1.value - k0.value;
    if (f <= k0.frame || c->key_count == 1) {
        *out = k0.value + cycles;
        return 1;
    }
    if (f >= k1.frame) {
        *out = k1.value + cycles;
        return 1;
    }

    /* Invariant: key lo is at or before f, key hi after it. */
    lo = 0;
    hi = c->key_count - 1;
    while (hi - lo > 1) {
        uint32_t mid = lo + (hi - lo) / 2;
        canm_get_key(c, mid, &k0);
        if (k0.frame <= f) lo = mid; else hi = mid;
    }
    canm_get_key(c, lo, &k0);
    canm_get_key(c, hi, &k1);
    dt = k1.frame - k0.frame;
    if (!(dt > 0)) {
        *out = k0.value + cycles;
        return 1;
    }
    t = (f - k0.frame) / dt;

    if (c->format == CANM_KEYS_STEP_LINEAR64 || c->format == CANM_KEYS_STEP_LINEAR32) {
        v = c->linear ? k0.value + (k1.value - k0.value) * t : k0.value;
    } else {
        float t2 = t * t, t3 = t2 * t;
        v = (2 * t3 - 3 * t2 + 1) * k0.value +
            (t3 - 2 * t2 + t) * dt * k0.out_slope +
            (-2 * t3 + 3 * t2) * k1.value +
            (t3 - t2) * dt * k1.in_slope;
    }
    *out = v + cycles;
    return 1;
}

int canm_eval_boolean(const canm_boolean_track *t, float frame)
{
    float cycles, f;
    uint32_t index;

    if (!t || !t->count) return 0;
    f = wrap_frame(t->start_frame, t->end_frame, t->pre_repeat, t->post_repeat,
                   frame, &cycles) - t->start_frame;
    index = f > 0 ? (uint32_t)f : 0;
    if (index >= t->count) index = t->count - 1;
    return canm_boolean_value(t, index);
}

int canm_eval_track(const canm_track *t, float frame, float out[4])
{
    float a[4], b[4], f, w, len = 0;
    uint32_t i, index;

    if (!t || !out || !t->exists || !t->count) return 0;
    if (t->count == 1 || !(frame > t->start_frame)) {
        return canm_track_value(t, 0, out);
    }
    f = (frame < t->end_frame ? frame : t->end_frame) - t->start_frame;
    index = (uint32_t)f;
    if (index >= t->count - 1) return canm_track_value(t, t->count - 1, out);
    w = f - (float)index;
    canm_track_value(t, index, a);
    canm_track_value(t, index + 1, b);
    for (i = 0; i < 4; ++i) {
        out[i] = a[i] + (b[i] - a[i]) * w;
        len += out[i] * out[i];
    }
    if (t->components == 4 && len > 0) {
        float inv = 1.0f;
        /* Newton steps for 1/sqrt(len), avoiding libm. */
        float y = len > 1 ? 1.0f / len : 1.0f;
        for (i = 0; i < 8; ++i) y = y * (1.5f - 0.5f * len * y * y);
        inv = y;
        for (i = 0; i < 4; ++i) out[i] *= inv;
    }
    return 1;
}
