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

/*
 * The bone's local scale, translation and rotation at `frame`; the rotation is
 * the quaternion if `*have_quaternion` is set, the Euler angles otherwise.
 * `element_index` is the bone's element in `anim`, or -1 for none.
 */
static void local_components(const cmdl_bone *bone, const canm_animation *anim,
                             int32_t element_index, float frame, float scale[3],
                             float angles[3], float translation[3], float quaternion[4],
                             int *have_quaternion)
{
    float v;
    canm_element element;
    uint32_t index = (uint32_t)element_index, i;

    *have_quaternion = 0;

    memcpy(scale, bone->scale, 3 * sizeof *scale);
    memcpy(angles, bone->rotation, 3 * sizeof *angles);
    memcpy(translation, bone->translation, 3 * sizeof *translation);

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
                if (canm_eval_track(&q.scale, frame, t)) memcpy(scale, t, 3 * sizeof *scale);
                if (canm_eval_track(&q.translation, frame, t))
                    memcpy(translation, t, 3 * sizeof *translation);
                *have_quaternion = canm_eval_track(&q.rotation, frame, quaternion);
            }
        }
    }
}

static void local_matrix(const cmdl_bone *bone, const canm_animation *anim,
                         int32_t element_index, float frame, float out[12])
{
    float scale[3], angles[3], translation[3], quaternion[4], rotation[9];
    int have_quaternion;

    local_components(bone, anim, element_index, frame, scale, angles, translation, quaternion,
                     &have_quaternion);
    if (have_quaternion) quaternion_matrix(quaternion, rotation);
    else euler_matrix(angles, rotation);
    compose(rotation, scale, translation, out);
}

static void euler_quaternion(const float angles[3], float q[4])
{
    float cx = cosf(angles[0] / 2), sx = sinf(angles[0] / 2);
    float cy = cosf(angles[1] / 2), sy = sinf(angles[1] / 2);
    float cz = cosf(angles[2] / 2), sz = sinf(angles[2] / 2);
    /* Rz * Ry * Rx */
    q[0] = sx * cy * cz - cx * sy * sz;
    q[1] = cx * sy * cz + sx * cy * sz;
    q[2] = cx * cy * sz - sx * sy * cz;
    q[3] = cx * cy * cz + sx * sy * sz;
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

rom3ds_result pose_local_transforms(const cmdl_model *model, const canm_animation *anim,
                                    const int32_t *bindings, float frame, float (*out)[10])
{
    uint32_t i;

    if (!model || !out || model->bone_count == 0 || (bindings && !anim))
        return ROM3DS_INVALID_ARGUMENT;
    frame = pose_wrap_frame(anim, frame);
    for (i = 0; i < model->bone_count; ++i) {
        cmdl_bone bone;
        float angles[3], quaternion[4];
        int32_t element = -1;
        int have_quaternion;
        rom3ds_result result = cmdl_get_bone(model, i, &bone);
        if (result != ROM3DS_OK) return result;
        if (anim) {
            uint32_t found;
            if (bindings) element = bindings[i];
            else if (find_element(anim, bone.name, &found)) element = (int32_t)found;
        }
        local_components(&bone, anim, element, frame, out[i], angles, out[i] + 7, quaternion,
                         &have_quaternion);
        if (!have_quaternion) euler_quaternion(angles, quaternion);
        memcpy(out[i] + 3, quaternion, sizeof quaternion);
    }
    return ROM3DS_OK;
}

static int find_attribute(const cmdl_vertex_buffer *buffers, uint32_t buffer_count,
                          uint32_t usage, const cmdl_vertex_buffer **buffer,
                          const cmdl_attribute **attribute)
{
    uint32_t i, j;
    for (i = 0; i < buffer_count; ++i) {
        for (j = 0; j < buffers[i].attribute_count; ++j) {
            if (buffers[i].attributes[j].usage == usage) {
                *buffer = &buffers[i];
                *attribute = &buffers[i].attributes[j];
                return 1;
            }
        }
    }
    return 0;
}

static void transform_point(const float *m, const float p[3], float out[3])
{
    int r;
    for (r = 0; r < 3; ++r)
        out[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
}

static void transform_direction(const float *m, const float n[3], float out[3])
{
    int r;
    for (r = 0; r < 3; ++r)
        out[r] = m[r * 4] * n[0] + m[r * 4 + 1] * n[1] + m[r * 4 + 2] * n[2];
}

int pose_vertex_influences(const cmdl_submesh *submesh, const cmdl_vertex_buffer *buffers,
                           uint32_t buffer_count, uint32_t vertex, uint32_t bone_count,
                           uint32_t bones[4], float weights[4])
{
    const cmdl_vertex_buffer *buffer;
    const cmdl_attribute *attribute;
    float indices[4] = {0, 0, 0, 0}, stored[4] = {0, 0, 0, 0};
    uint32_t index_count, weight_count = 0, i;
    int count = 0;

    if (!submesh || !buffers || !bones || !weights) return -1;
    if (submesh->skinning == CMDL_SKINNING_NONE ||
        !find_attribute(buffers, buffer_count, CMDL_BONE_INDEX, &buffer, &attribute))
        return 0;
    if (!cmdl_read_attribute(buffer, attribute, vertex, indices)) return -1;
    index_count = attribute->elements;
    if (find_attribute(buffers, buffer_count, CMDL_BONE_WEIGHT, &buffer, &attribute) &&
        cmdl_read_attribute(buffer, attribute, vertex, stored))
        weight_count = attribute->elements;
    if (submesh->skinning == CMDL_SKINNING_RIGID || weight_count == 0) {
        memset(stored, 0, sizeof stored);
        stored[0] = 1.0f;
        index_count = 1;
    }

    for (i = 0; i < index_count && i < 4; ++i) {
        uint32_t entry, bone;
        if (stored[i] == 0.0f) continue;
        if (!(indices[i] >= 0.0f) || indices[i] > 65535.0f) return -1;
        entry = (uint32_t)(indices[i] + 0.5f);
        if (entry >= submesh->bone_count) return -1;
        bone = cmdl_submesh_bone(submesh, entry);
        if (bone >= bone_count) return -1;
        bones[count] = bone;
        weights[count] = stored[i];
        ++count;
    }
    return count;
}

int pose_skin_vertex(const cmdl_submesh *submesh, const cmdl_vertex_buffer *buffers,
                     uint32_t buffer_count, uint32_t vertex, const float position_offset[3],
                     const float (*skin)[12], uint32_t skin_count, float position[3],
                     float normal[3])
{
    const cmdl_vertex_buffer *buffer;
    const cmdl_attribute *attribute;
    float p[4], n[4] = {0, 0, 0, 0}, weights[4];
    float skinned_p[3] = {0, 0, 0}, skinned_n[3] = {0, 0, 0};
    uint32_t bones[4];
    int count, i, r;

    if (position) memset(position, 0, 3 * sizeof *position);
    if (normal) memset(normal, 0, 3 * sizeof *normal);
    if (!submesh || !buffers || !position ||
        !find_attribute(buffers, buffer_count, CMDL_POSITION, &buffer, &attribute) ||
        !cmdl_read_attribute(buffer, attribute, vertex, p))
        return 0;
    for (r = 0; r < 3; ++r) p[r] += position_offset ? position_offset[r] : 0.0f;
    if (find_attribute(buffers, buffer_count, CMDL_NORMAL, &buffer, &attribute))
        cmdl_read_attribute(buffer, attribute, vertex, n);
    memcpy(position, p, 3 * sizeof *position);
    if (normal) memcpy(normal, n, 3 * sizeof *normal);

    count = pose_vertex_influences(submesh, buffers, buffer_count, vertex, skin_count, bones,
                                   weights);
    if (count <= 0) return count == 0;
    if (!skin) return 0;
    for (i = 0; i < count; ++i) {
        float tp[3], tn[3];
        transform_point(skin[bones[i]], p, tp);
        transform_direction(skin[bones[i]], n, tn);
        for (r = 0; r < 3; ++r) {
            skinned_p[r] += weights[i] * tp[r];
            skinned_n[r] += weights[i] * tn[r];
        }
    }
    memcpy(position, skinned_p, sizeof skinned_p);
    if (normal) {
        float length = sqrtf(skinned_n[0] * skinned_n[0] + skinned_n[1] * skinned_n[1] +
                             skinned_n[2] * skinned_n[2]);
        for (r = 0; r < 3; ++r) normal[r] = length > 0.0f ? skinned_n[r] / length : 0.0f;
    }
    return 1;
}

#define MAX_SHAPE_BUFFERS 16

rom3ds_result pose_skin_shape(const cmdl_model *model, uint32_t shape, uint32_t submesh,
                              const float (*skin)[12], float (*positions)[3],
                              float (*normals)[3], unsigned char *valid)
{
    cmdl_shape s;
    cmdl_submesh sm;
    cmdl_vertex_buffer buffers[MAX_SHAPE_BUFFERS];
    uint32_t i;
    rom3ds_result result;

    if (!model || !skin || !positions) return ROM3DS_INVALID_ARGUMENT;
    if ((result = cmdl_get_shape(model, shape, &s)) != ROM3DS_OK) return result;
    if ((result = cmdl_get_submesh(model, shape, submesh, &sm)) != ROM3DS_OK) return result;
    if (s.vertex_buffer_count > MAX_SHAPE_BUFFERS) return ROM3DS_INVALID_FORMAT;
    for (i = 0; i < s.vertex_buffer_count; ++i)
        if ((result = cmdl_get_vertex_buffer(model, shape, i, &buffers[i])) != ROM3DS_OK)
            return result;
    for (i = 0; i < s.vertex_count; ++i) {
        float n[3];
        int ok = pose_skin_vertex(&sm, buffers, s.vertex_buffer_count, i, s.position_offset,
                                  skin, model->bone_count, positions[i], n);
        if (normals) memcpy(normals[i], n, sizeof n);
        if (valid) valid[i] = (unsigned char)ok;
    }
    return ROM3DS_OK;
}
