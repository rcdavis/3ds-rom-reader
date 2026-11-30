#include "3dsarc.h"
#include "3dsbcres.h"
#include "3dspose.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FIXTURE_SIZE 0x560
#define MODEL_DICT 0xa0
#define ANIM_DICT 0xd0
#define MODEL 0x100
#define SKELETON 0x1f0
#define BONE_DICT 0x220
#define BONES 0x260
#define BONE_SIZE 0xe0
#define ANIM 0x420
#define ELEMENT_DICT 0x450
#define QUAT_ELEMENT 0x490
#define ROTATION_TRACK 0x4b0
#define TRANSFORM_ELEMENT 0x4d0
#define NAMES 0x510
#define MAX_BONES 4096
#define PI_2 1.57079632679f

struct walk {
    rom3ds *rom;
    unsigned long parsed;
    unsigned long animated;
};

static unsigned long bind_ok, bind_total;
static unsigned long local_ok, local_total;
static unsigned long vertex_total, vertex_invalid, vertex_bind_ok;

static void put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void putf(unsigned char *p, float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    put32(p, bits);
}

/* Stores the self-relative offset of `target` at `field`. */
static void ref(unsigned char *b, uint32_t field, uint32_t target)
{
    put32(b + field, target - field);
}

static int near(float a, float b)
{
    return a - b < 1e-4f && b - a < 1e-4f;
}

static void fixture(unsigned char *b)
{
    uint32_t i, slot;

    memset(b, 0, FIXTURE_SIZE);
    memcpy(b, "CGFX\xff\xfe", 6);
    b[6] = 0x14;
    put32(b + 0xc, FIXTURE_SIZE);
    put32(b + 0x10, 1);
    memcpy(b + 0x14, "DATA", 4);
    put32(b + 0x14 + 8 + BCRES_MODELS * 8, 1);
    ref(b, 0x14 + 0xc + BCRES_MODELS * 8, MODEL_DICT);
    put32(b + 0x14 + 8 + BCRES_SKELETAL_ANIMATIONS * 8, 1);
    ref(b, 0x14 + 0xc + BCRES_SKELETAL_ANIMATIONS * 8, ANIM_DICT);
    memcpy(b + MODEL_DICT, "DICT", 4);
    put32(b + MODEL_DICT + 8, 1);
    ref(b, MODEL_DICT + 0x1c + 8, NAMES);
    ref(b, MODEL_DICT + 0x1c + 0xc, MODEL);
    memcpy(b + ANIM_DICT, "DICT", 4);
    put32(b + ANIM_DICT + 8, 1);
    ref(b, ANIM_DICT + 0x1c + 8, NAMES + 0x18);
    ref(b, ANIM_DICT + 0x1c + 0xc, ANIM);
    memcpy(b + NAMES, "model", 6);
    memcpy(b + NAMES + 8, "root", 5);
    memcpy(b + NAMES + 0x10, "child", 6);
    memcpy(b + NAMES + 0x18, "anim", 5);
    memcpy(b + NAMES + 0x20, "SkeletalAnimation", 18);

    /* A model with a skeleton and nothing else. */
    put32(b + MODEL, 0x80);
    memcpy(b + MODEL + 4, "CMDL", 4);
    ref(b, MODEL + 0xc, NAMES);
    ref(b, MODEL + 0xe0, SKELETON);
    memcpy(b + SKELETON + 4, "SOBJ", 4);
    put32(b + SKELETON + 0x18, 2);
    ref(b, SKELETON + 0x1c, BONE_DICT);
    put32(b + SKELETON + 0x28, CMDL_SCALING_SOFTIMAGE);
    memcpy(b + BONE_DICT, "DICT", 4);
    put32(b + BONE_DICT + 8, 2);
    for (i = 0; i < 2; ++i) {
        unsigned char *bone = b + BONES + i * BONE_SIZE;
        ref(b, BONE_DICT + 0x1c + i * 16 + 8, NAMES + 8 + i * 8);
        ref(b, BONE_DICT + 0x1c + i * 16 + 0xc, BONES + i * BONE_SIZE);
        ref(b, BONES + i * BONE_SIZE, NAMES + 8 + i * 8);
        put32(bone + 8, i);
        put32(bone + 0xc, i ? 0 : 0xffffffffu);
        for (slot = 0; slot < 3; ++slot) putf(bone + 0x20 + slot * 4, 1.0f);
        putf(bone + 0x38, i ? 0.0f : 5.0f);
        putf(bone + 0x38 + 4, i ? 2.0f : 0.0f);
        for (slot = 0; slot < 3; ++slot) putf(bone + 0xa4 + slot * 20, 1.0f);
    }
    putf(b + BONES + 0xa4 + 12, -5.0f);

    /* One animation: the root has a baked rotation (90 degrees about Z), the child
       a constant Z rotation of 90 degrees and X translation of 1. */
    memcpy(b + ANIM, "CANM", 4);
    ref(b, ANIM + 8, NAMES + 0x18);
    ref(b, ANIM + 0xc, NAMES + 0x20);
    putf(b + ANIM + 0x14, 10.0f);
    put32(b + ANIM + 0x18, 2);
    ref(b, ANIM + 0x1c, ELEMENT_DICT);
    memcpy(b + ELEMENT_DICT, "DICT", 4);
    put32(b + ELEMENT_DICT + 8, 2);
    for (i = 0; i < 2; ++i) {
        uint32_t at = i ? TRANSFORM_ELEMENT : QUAT_ELEMENT;
        ref(b, ELEMENT_DICT + 0x1c + i * 16 + 8, NAMES + 8 + i * 8);
        ref(b, ELEMENT_DICT + 0x1c + i * 16 + 0xc, at);
        ref(b, at + 4, NAMES + 8 + i * 8);
        put32(b + at + 8, i ? CANM_TRANSFORM : CANM_QUAT_TRANSFORM);
    }
    put32(b + QUAT_ELEMENT, 0x2 | 0x8 | 0x20);
    ref(b, QUAT_ELEMENT + 0xc, ROTATION_TRACK);
    put32(b + ROTATION_TRACK + 0xc, 1);
    putf(b + ROTATION_TRACK + 0x10 + 8, 0.70710678f);
    putf(b + ROTATION_TRACK + 0x10 + 12, 0.70710678f);
    {
        uint32_t flags = 0;
        for (slot = 0; slot < 10; ++slot) {
            if (slot == CANM_ROTATION_Z || slot == CANM_TRANSLATION_X) flags |= 1u << (6 + slot);
            else flags |= 1u << (16 + slot);
        }
        put32(b + TRANSFORM_ELEMENT, flags);
    }
    putf(b + TRANSFORM_ELEMENT + 0xc + CANM_ROTATION_Z * 4, PI_2);
    putf(b + TRANSFORM_ELEMENT + 0xc + CANM_TRANSLATION_X * 4, 1.0f);
}

static int is_finite(float v)
{
    return v - v == 0.0f;
}

static int near_identity(const float m[12])
{
    int i;
    for (i = 0; i < 12; ++i) {
        float expected = (i == 0 || i == 5 || i == 10) ? 1.0f : 0.0f;
        float tolerance = i % 4 == 3 ? 1.0f : 0.01f;
        float d = m[i] - expected;
        if (!is_finite(m[i]) || d > tolerance || -d > tolerance) return 0;
    }
    return 1;
}

static int close(float a, float b)
{
    float tolerance = 1e-3f * (1.0f + (b < 0 ? -b : b));
    return a - b < tolerance && b - a < tolerance;
}

/* Skins every shape of a posed model and checks the vertices its indices use. */
static void check_skin(const cmdl_model *model, const float (*skin)[12], int bind)
{
    uint32_t s, m;

    for (s = 0; s < model->shape_count; ++s) {
        cmdl_shape shape;
        float (*positions)[3];
        unsigned char *valid;
        CHECK(cmdl_get_shape(model, s, &shape) == ROM3DS_OK);
        positions = malloc((shape.vertex_count + 1) * sizeof *positions);
        valid = malloc(shape.vertex_count + 1);
        CHECK(positions && valid);
        for (m = 0; m < shape.submesh_count; ++m) {
            cmdl_submesh submesh;
            cmdl_vertex_buffer buffers[16];
            uint32_t b, ib, k;
            CHECK(cmdl_get_submesh(model, s, m, &submesh) == ROM3DS_OK);
            CHECK(pose_skin_shape(model, s, m, skin, positions, NULL, valid) == ROM3DS_OK);
            for (b = 0; b < shape.vertex_buffer_count; ++b)
                CHECK(cmdl_get_vertex_buffer(model, s, b, &buffers[b]) == ROM3DS_OK);
            for (ib = 0; ib < submesh.index_buffer_count; ++ib) {
                cmdl_index_buffer indices;
                CHECK(cmdl_get_index_buffer(model, s, m, ib, &indices) == ROM3DS_OK);
                for (k = 0; k < indices.count; ++k) {
                    uint32_t v = cmdl_index(&indices, k);
                    int j;
                    if (bind) ++vertex_total;
                    if (!valid[v]) {
                        ++vertex_invalid;
                        continue;
                    }
                    for (j = 0; j < 3; ++j) CHECK(is_finite(positions[v][j]));
                    if (bind) {
                        cmdl_submesh plain = submesh;
                        float expected[3];
                        plain.skinning = CMDL_SKINNING_NONE;
                        CHECK(pose_skin_vertex(&plain, buffers, shape.vertex_buffer_count, v,
                                               shape.position_offset, skin, model->bone_count,
                                               expected, NULL));
                        if (close(positions[v][0], expected[0]) &&
                            close(positions[v][1], expected[1]) &&
                            close(positions[v][2], expected[2]))
                            ++vertex_bind_ok;
                    }
                }
            }
        }
        free(positions);
        free(valid);
    }
}

/* Checks that the bind-pose scale and quaternion rebuild each bone's stored local matrix. */
static void check_local(const cmdl_model *model)
{
    static float trs[MAX_BONES][10];
    uint32_t i;

    CHECK(pose_local_transforms(model, NULL, NULL, 0.0f, trs) == ROM3DS_OK);
    for (i = 0; i < model->bone_count; ++i) {
        cmdl_bone bone;
        const float *t = trs[i];
        float x = t[3], y = t[4], z = t[5], w = t[6];
        float r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                      2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                      2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)};
        int row, col, ok = 1;
        CHECK(cmdl_get_bone(model, i, &bone) == ROM3DS_OK);
        for (row = 0; row < 3; ++row)
            for (col = 0; col < 3; ++col)
                if (!close(r[row * 3 + col] * t[col], bone.local[row * 4 + col])) ok = 0;
        ++local_total;
        local_ok += (unsigned long)ok;
    }
}

/* Poses a model; for the bind pose also counts skin matrices close to identity. */
static void check_pose(const cmdl_model *model, const canm_animation *anim, float frame,
                       int bind)
{
    static float world[MAX_BONES][12], skin[MAX_BONES][12];
    uint32_t i;
    int j;

    CHECK(pose_evaluate(model, anim, frame, world, skin) == ROM3DS_OK);
    for (i = 0; i < model->bone_count; ++i) {
        if (bind) {
            ++bind_total;
            if (near_identity(skin[i])) ++bind_ok;
        } else {
            for (j = 0; j < 12; ++j) CHECK(is_finite(world[i][j]) && is_finite(skin[i][j]));
        }
    }
    check_skin(model, (const float (*)[12])skin, bind);
}

static void test_wrap(void)
{
    canm_animation a;

    memset(&a, 0, sizeof a);
    a.frame_count = 10.0f;
    a.loop_mode = 0;
    CHECK(near(pose_wrap_frame(&a, -2.0f), 0.0f) && near(pose_wrap_frame(&a, 4.0f), 4.0f));
    CHECK(near(pose_wrap_frame(&a, 15.0f), 10.0f));
    a.loop_mode = 1;
    CHECK(near(pose_wrap_frame(&a, 25.0f), 5.0f) && near(pose_wrap_frame(&a, -2.0f), 8.0f));
    a.frame_count = 0.0f;
    CHECK(near(pose_wrap_frame(&a, 25.0f), 25.0f) && near(pose_wrap_frame(NULL, 7.0f), 7.0f));
}

static void test_pose(void)
{
    static unsigned char b[FIXTURE_SIZE];
    cmdl_model model;
    canm_animation anim;
    float world[2][12], skin[2][12];

    fixture(b);
    CHECK(cmdl_open(b, sizeof b, 0, &model) == ROM3DS_OK && model.bone_count == 2);
    CHECK(canm_open(b, sizeof b, BCRES_SKELETAL_ANIMATIONS, 0, &anim) == ROM3DS_OK);

    /* Bind pose: translations add up, inverse bind cancels the root. */
    CHECK(pose_evaluate(&model, NULL, 0.0f, world, skin) == ROM3DS_OK);
    CHECK(near(world[0][3], 5.0f) && near(world[1][3], 5.0f) && near(world[1][7], 2.0f));
    CHECK(near(world[1][0], 1.0f) && near(world[1][5], 1.0f) && near(world[1][10], 1.0f));
    CHECK(near(skin[0][3], 0.0f) && near(skin[0][0], 1.0f));

    /* Both bones rotate 90 degrees about Z; the child's translation (1, 2, 0)
       is rotated by the root. */
    CHECK(pose_evaluate(&model, &anim, 3.0f, world, NULL) == ROM3DS_OK);
    CHECK(near(world[0][0], 0.0f) && near(world[0][4], 1.0f) && near(world[0][1], -1.0f));
    CHECK(near(world[0][3], 5.0f));
    CHECK(near(world[1][0], -1.0f) && near(world[1][5], -1.0f));
    CHECK(near(world[1][3], 3.0f) && near(world[1][7], 1.0f));

    {
        int32_t bindings[2];
        float bworld[2][12], bskin[2][12], uworld[2][12], uskin[2][12];
        int i;
        CHECK(pose_bind(&model, &anim, bindings) == ROM3DS_OK);
        CHECK(bindings[0] >= 0 && bindings[1] >= 0 && bindings[0] != bindings[1]);
        CHECK(pose_evaluate(&model, &anim, 1.5f, uworld, uskin) == ROM3DS_OK);
        CHECK(pose_evaluate_bound(&model, &anim, bindings, 1.5f, bworld, bskin) == ROM3DS_OK);
        for (i = 0; i < 12; ++i)
            CHECK(near(uworld[1][i], bworld[1][i]) && near(uskin[1][i], bskin[1][i]));
        bindings[1] = -1;
        CHECK(pose_evaluate_bound(&model, &anim, bindings, 3.0f, bworld, NULL) == ROM3DS_OK);
        CHECK(near(bworld[1][0], 0.0f) && near(bworld[1][3], 3.0f));
        CHECK(pose_bind(&model, NULL, bindings) == ROM3DS_INVALID_ARGUMENT);
        CHECK(pose_evaluate_bound(&model, &anim, NULL, 0.0f, bworld, NULL) ==
              ROM3DS_INVALID_ARGUMENT);
    }
    {
        float trs[2][10];
        int32_t bindings[2];
        CHECK(pose_local_transforms(&model, NULL, NULL, 0.0f, trs) == ROM3DS_OK);
        CHECK(near(trs[1][0], 1.0f) && near(trs[1][5], 0.0f) && near(trs[1][6], 1.0f));
        CHECK(near(trs[1][7], 0.0f) && near(trs[1][8], 2.0f) && near(trs[0][7], 5.0f));
        CHECK(pose_local_transforms(&model, &anim, NULL, 3.0f, trs) == ROM3DS_OK);
        /* 90 degrees about Z: the child from Euler angles, the root baked. */
        CHECK(near(trs[0][5], 0.70710678f) && near(trs[0][6], 0.70710678f));
        CHECK(near(trs[1][3], 0.0f) && near(trs[1][5], 0.70710678f) && near(trs[1][6], 0.70710678f));
        CHECK(near(trs[1][7], 1.0f) && near(trs[1][8], 2.0f));
        CHECK(pose_bind(&model, &anim, bindings) == ROM3DS_OK);
        CHECK(pose_local_transforms(&model, &anim, bindings, 3.0f, trs) == ROM3DS_OK);
        CHECK(near(trs[1][7], 1.0f));
        CHECK(pose_local_transforms(&model, NULL, bindings, 3.0f, trs) == ROM3DS_INVALID_ARGUMENT);
        CHECK(pose_local_transforms(&model, NULL, NULL, 0.0f, NULL) == ROM3DS_INVALID_ARGUMENT);
    }
    CHECK(pose_evaluate(&model, NULL, 0.0f, NULL, NULL) == ROM3DS_INVALID_ARGUMENT);
    memset(&model, 0, sizeof model);
    CHECK(pose_evaluate(&model, NULL, 0.0f, world, NULL) == ROM3DS_INVALID_ARGUMENT);
}

static void test_skin(void)
{
    /* Table entry 0 is bone 1, entry 1 is bone 0. */
    static const unsigned char table[] = {1, 0, 0, 0, 0, 0, 0, 0};
    static unsigned char vertices[2][16];
    cmdl_submesh submesh = {CMDL_SKINNING_SMOOTH, 2, table, 0};
    cmdl_vertex_buffer buffers[2];
    /* Bone 0 stays, bone 1 moves 10 along X and doubles X. */
    float skin[2][12] = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0},
                         {2, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 0}};
    float offset[3] = {0, 0, 1}, p[3], n[3];
    int i;

    memset(buffers, 0, sizeof buffers);
    buffers[0].stride = 16;
    buffers[0].vertex_count = 2;
    buffers[0].data = &vertices[0][0];
    buffers[0].attribute_count = 3;
    buffers[0].attributes[0].usage = CMDL_POSITION;
    buffers[0].attributes[0].format = CMDL_FLOAT;
    buffers[0].attributes[0].elements = 3;
    buffers[0].attributes[0].scale = 1.0f;
    buffers[0].attributes[1].usage = CMDL_BONE_INDEX;
    buffers[0].attributes[1].format = CMDL_UBYTE;
    buffers[0].attributes[1].elements = 2;
    buffers[0].attributes[1].scale = 1.0f;
    buffers[0].attributes[1].offset = 12;
    buffers[0].attributes[2].usage = CMDL_BONE_WEIGHT;
    buffers[0].attributes[2].format = CMDL_UBYTE;
    buffers[0].attributes[2].elements = 2;
    buffers[0].attributes[2].scale = 0.01f;
    buffers[0].attributes[2].offset = 14;
    buffers[1].fixed = 1;
    buffers[1].attribute_count = 1;
    buffers[1].attributes[0].usage = CMDL_NORMAL;
    buffers[1].attributes[0].format = CMDL_FLOAT;
    buffers[1].attributes[0].elements = 3;
    buffers[1].attributes[0].scale = 1.0f;
    buffers[1].fixed_value[0] = 1.0f;

    /* Vertex 0: (1, 2, 3) split evenly between bone 1 (entry 0) and bone 0
       (entry 1). Vertex 1 uses table entry 7, which does not exist. */
    putf(vertices[0], 1.0f);
    putf(vertices[0] + 4, 2.0f);
    putf(vertices[0] + 8, 3.0f);
    vertices[0][12] = 0;
    vertices[0][13] = 1;
    vertices[0][14] = 50;
    vertices[0][15] = 50;
    putf(vertices[1], 4.0f);
    vertices[1][12] = 7;
    vertices[1][14] = 100;

    {
        uint32_t bones[4];
        float weights[4];
        CHECK(pose_vertex_influences(&submesh, buffers, 2, 0, 2, bones, weights) == 2);
        CHECK(bones[0] == 1 && bones[1] == 0 && near(weights[0], 0.5f) && near(weights[1], 0.5f));
        CHECK(pose_vertex_influences(&submesh, buffers, 2, 1, 2, bones, weights) == -1);
        CHECK(pose_vertex_influences(&submesh, buffers, 2, 0, 1, bones, weights) == -1);
        submesh.skinning = CMDL_SKINNING_RIGID;
        CHECK(pose_vertex_influences(&submesh, buffers, 2, 0, 2, bones, weights) == 1);
        CHECK(bones[0] == 1 && near(weights[0], 1.0f));
        submesh.skinning = CMDL_SKINNING_NONE;
        CHECK(pose_vertex_influences(&submesh, buffers, 2, 0, 2, bones, weights) == 0);
        submesh.skinning = CMDL_SKINNING_SMOOTH;
    }
    CHECK(pose_skin_vertex(&submesh, buffers, 2, 0, offset, skin, 2, p, n));
    /* Position (1, 2, 4): bone 1 gives (12, 2, 4), bone 0 gives (1, 2, 4). */
    CHECK(near(p[0], 6.5f) && near(p[1], 2.0f) && near(p[2], 4.0f));
    /* Normal (1, 0, 0): (2, 0, 0) and (1, 0, 0) average to (1.5, 0, 0). */
    CHECK(near(n[0], 1.0f) && near(n[1], 0.0f));

    submesh.skinning = CMDL_SKINNING_RIGID; /* first index only, full weight */
    CHECK(pose_skin_vertex(&submesh, buffers, 2, 0, offset, skin, 2, p, n));
    CHECK(near(p[0], 12.0f) && near(p[2], 4.0f));

    CHECK(!pose_skin_vertex(&submesh, buffers, 2, 1, offset, skin, 2, p, n));
    CHECK(near(p[0], 4.0f) && near(p[2], 1.0f)); /* unskinned fallback */
    CHECK(!pose_skin_vertex(&submesh, buffers, 2, 0, offset, skin, 1, p, n)); /* bone 1 missing */
    CHECK(!pose_skin_vertex(&submesh, buffers, 2, 2, offset, skin, 2, p, n)); /* no vertex 2 */
    for (i = 0; i < 3; ++i) CHECK(p[i] == 0.0f);

    submesh.skinning = CMDL_SKINNING_NONE;
    CHECK(pose_skin_vertex(&submesh, buffers, 2, 0, NULL, skin, 2, p, NULL));
    CHECK(near(p[0], 1.0f) && near(p[2], 3.0f));
}

struct scan {
    struct walk *w;
    const unsigned char *base;
};

static void scan_buffer(struct walk *w, const unsigned char *data, size_t size);

static int scan_entry(const darc_entry *entry, void *user)
{
    const struct scan *scan = user;
    if (!entry->is_directory && entry->size >= 4)
        scan_buffer(scan->w, scan->base + entry->offset, (size_t)entry->size);
    return 0;
}

static void scan_buffer(struct walk *w, const unsigned char *data, size_t size)
{
    struct scan scan;
    void *unpacked;
    size_t unpacked_size;
    bcres_info info;
    uint32_t i;

    if (size < 4) return;
    scan.w = w;
    scan.base = data;
    if (memcmp(data, "CGFX", 4) == 0) {
        CHECK(bcres_parse(data, size, &info) == ROM3DS_OK);
        for (i = 0; i < info.counts[BCRES_MODELS]; ++i) {
            cmdl_model model;
            uint32_t a;
            CHECK(cmdl_open(data, size, i, &model) == ROM3DS_OK);
            if (!model.bone_count || model.bone_count > MAX_BONES) continue;
            check_pose(&model, NULL, 0.0f, 1);
            check_local(&model);
            ++w->parsed;
            for (a = 0; a < info.counts[BCRES_SKELETAL_ANIMATIONS]; ++a) {
                canm_animation anim;
                CHECK(canm_open(data, size, BCRES_SKELETAL_ANIMATIONS, a, &anim) == ROM3DS_OK);
                check_pose(&model, &anim, 0.0f, 0);
                check_pose(&model, &anim, anim.frame_count / 2, 0);
                check_pose(&model, &anim, anim.frame_count + 3, 0);
                ++w->animated;
            }
        }
    } else if (memcmp(data, "darc", 4) == 0) {
        CHECK(darc_list(data, size, scan_entry, &scan) == ROM3DS_OK);
    } else if (data[0] == 0x11 &&
               lz11_decompress(data, size, (size_t)256 << 20, &unpacked,
                               &unpacked_size) == ROM3DS_OK) {
        scan_buffer(w, unpacked, unpacked_size);
        free(unpacked);
    }
}

static int walk_entry(const rom3ds_entry *entry, void *user)
{
    struct walk *w = user;
    unsigned char *buffer;
    const char *dot;
    if (entry->type == ROM3DS_DIRECTORY)
        return rom3ds_list(w->rom, entry->directory, walk_entry, w) != ROM3DS_OK;
    dot = strrchr(entry->name, '.');
    if (!dot || (strcmp(dot, ".arc") != 0 && strcmp(dot, ".zrc") != 0 &&
                 strcmp(dot, ".bcres") != 0) ||
        entry->size > ((uint64_t)256 << 20))
        return 0;
    buffer = malloc((size_t)entry->size);
    CHECK(buffer != NULL);
    CHECK(rom3ds_read(w->rom, entry, 0, buffer, (size_t)entry->size) == ROM3DS_OK);
    scan_buffer(w, buffer, (size_t)entry->size);
    free(buffer);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        struct walk w = {0};
        CHECK(rom3ds_open(argv[1], &w.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(w.rom, ROM3DS_ROOT, walk_entry, &w) == ROM3DS_OK);
        printf("Posed %lu models, %lu with animations; bind skin matrices: %lu of %lu near identity\n",
               w.parsed, w.animated, bind_ok, bind_total);
        printf("Skinned %lu referenced vertices, %lu unskinnable; %lu match the bind pose\n",
               vertex_total, vertex_invalid, vertex_bind_ok);
        printf("Local transforms rebuilt for %lu of %lu bones\n", local_ok, local_total);
        CHECK(local_ok * 100 >= local_total * 99);
        CHECK(w.parsed > 0 && bind_ok * 100 >= bind_total * 99);
        CHECK(vertex_invalid == 0 && vertex_bind_ok * 100 >= vertex_total * 98);
        rom3ds_close(w.rom);
        return 0;
    }
    test_pose();
    test_wrap();
    test_skin();
    return 0;
}
