#include "3dspose.h"

#include <math.h>
#include <string.h>

/* out = a * b for row-major 3x4 affine matrices; `out` may alias either. */
static void multiply(const float *a, const float *b, float *out)
{
    float t[12];
    int r, c, k;
    for (r = 0; r < 3; ++r) {
        for (c = 0; c < 4; ++c) {
            float v = c == 3 ? a[r * 4 + 3] : 0.0f;
            for (k = 0; k < 3; ++k) v += a[r * 4 + k] * b[k * 4 + c];
            t[r * 4 + c] = v;
        }
    }
    memcpy(out, t, sizeof t);
}

static void euler_matrix(const float angles[3], float m[9])
{
    float cx = cosf(angles[0]), sx = sinf(angles[0]);
    float cy = cosf(angles[1]), sy = sinf(angles[1]);
    float cz = cosf(angles[2]), sz = sinf(angles[2]);
    /* Rz * Ry * Rx */
    m[0] = cz * cy; m[1] = cz * sy * sx - sz * cx; m[2] = cz * sy * cx + sz * sx;
    m[3] = sz * cy; m[4] = sz * sy * sx + cz * cx; m[5] = sz * sy * cx - cz * sx;
    m[6] = -sy;     m[7] = cy * sx;                m[8] = cy * cx;
}

static void quaternion_matrix(const float q[4], float m[9])
{
    float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - z * w); m[2] = 2 * (x * z + y * w);
    m[3] = 2 * (x * y + z * w); m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - x * w);
    m[6] = 2 * (x * z - y * w); m[7] = 2 * (y * z + x * w); m[8] = 1 - 2 * (x * x + y * y);
}

static void compose(const float rotation[9], const float scale[3],
                    const float translation[3], float out[12])
{
    int r, c;
    for (r = 0; r < 3; ++r) {
        for (c = 0; c < 3; ++c) out[r * 4 + c] = rotation[r * 3 + c] * scale[c];
        out[r * 4 + 3] = translation[r];
    }
}

static int find_element(const canm_animation *anim, const char *name, uint32_t *index)
{
    uint32_t i;
    canm_element element;
    for (i = 0; i < anim->element_count; ++i) {
        if (canm_get_element(anim, i, &element) == ROM3DS_OK && strcmp(element.name, name) == 0) {
            *index = i;
            return 1;
        }
    }
    return 0;
}

/* `element_index` is the bone's element in `anim`, or -1 for none. */
static void local_matrix(const cmdl_bone *bone, const canm_animation *anim,
                         int32_t element_index, float frame, float out[12])
{
    float scale[3], angles[3], translation[3], rotation[9], v;
    canm_element element;
    uint32_t index = (uint32_t)element_index, i;
    int have_quaternion = 0;
    float quaternion[4];

    memcpy(scale, bone->scale, sizeof scale);
    memcpy(angles, bone->rotation, sizeof angles);
    memcpy(translation, bone->translation, sizeof translation);

    if (anim && element_index >= 0 && canm_get_element(anim, index, &element) == ROM3DS_OK) {
        if (element.primitive == CANM_TRANSFORM) {
            canm_curve curve;
            for (i = 0; i < 3; ++i) {
                if (canm_get_curve(anim, index, CANM_SCALE_X + i, &curve) == ROM3DS_OK &&
                    canm_eval_curve(&curve, frame, &v))
                    scale[i] = v;
                if (canm_get_curve(anim, index, CANM_ROTATION_X + i, &curve) == ROM3DS_OK &&
                    canm_eval_curve(&curve, frame, &v))
                    angles[i] = v;
                if (canm_get_curve(anim, index, CANM_TRANSLATION_X + i, &curve) == ROM3DS_OK &&
                    canm_eval_curve(&curve, frame, &v))
                    translation[i] = v;
            }
        } else if (element.primitive == CANM_QUAT_TRANSFORM) {
            canm_quat_transform q;
            float t[4];
            if (canm_get_quat_transform(anim, index, &q) == ROM3DS_OK) {
                if (canm_eval_track(&q.scale, frame, t)) memcpy(scale, t, sizeof scale);
                if (canm_eval_track(&q.translation, frame, t))
                    memcpy(translation, t, sizeof translation);
                have_quaternion = canm_eval_track(&q.rotation, frame, quaternion);
            }
        }
    }
    if (have_quaternion) quaternion_matrix(quaternion, rotation);
    else euler_matrix(angles, rotation);
    compose(rotation, scale, translation, out);
}

float pose_wrap_frame(const canm_animation *anim, float frame)
{
    float count;

    if (!anim || !(anim->frame_count > 0.0f) || frame - frame != 0.0f) return frame;
    count = anim->frame_count;
    if (anim->loop_mode == 0) return frame < 0.0f ? 0.0f : frame > count ? count : frame;
    frame = fmodf(frame, count);
    return frame < 0.0f ? frame + count : frame;
}

rom3ds_result pose_bind(const cmdl_model *model, const canm_animation *anim,
                        int32_t *bindings)
{
    uint32_t i;

    if (!model || !anim || !bindings || model->bone_count == 0)
        return ROM3DS_INVALID_ARGUMENT;
    for (i = 0; i < model->bone_count; ++i) {
        cmdl_bone bone;
        uint32_t index;
        rom3ds_result result = cmdl_get_bone(model, i, &bone);
        if (result != ROM3DS_OK) return result;
        bindings[i] = find_element(anim, bone.name, &index) ? (int32_t)index : -1;
    }
    return ROM3DS_OK;
}

static rom3ds_result evaluate(const cmdl_model *model, const canm_animation *anim,
                              const int32_t *bindings, float frame, float (*world)[12],
                              float (*skin)[12])
{
    uint32_t i;

    if (!model || !world || model->bone_count == 0) return ROM3DS_INVALID_ARGUMENT;
    frame = pose_wrap_frame(anim, frame);
    for (i = 0; i < model->bone_count; ++i) {
        cmdl_bone bone;
        float local[12];
        int32_t element = -1;
        rom3ds_result result = cmdl_get_bone(model, i, &bone);
        if (result != ROM3DS_OK) return result;
        if (anim) {
            uint32_t found;
            if (bindings) element = bindings[i];
            else if (find_element(anim, bone.name, &found)) element = (int32_t)found;
        }
        local_matrix(&bone, anim, element, frame, local);
        if (bone.parent < 0) memcpy(world[i], local, sizeof local);
        else multiply(world[bone.parent], local, world[i]);
        if (skin) multiply(world[i], bone.inverse_bind, skin[i]);
    }
    return ROM3DS_OK;
}

rom3ds_result pose_evaluate(const cmdl_model *model, const canm_animation *anim,
                            float frame, float (*world)[12], float (*skin)[12])
{
    return evaluate(model, anim, NULL, frame, world, skin);
}

rom3ds_result pose_evaluate_bound(const cmdl_model *model, const canm_animation *anim,
                                  const int32_t *bindings, float frame,
                                  float (*world)[12], float (*skin)[12])
{
    if (!anim || !bindings) return ROM3DS_INVALID_ARGUMENT;
    return evaluate(model, anim, bindings, frame, world, skin);
}
