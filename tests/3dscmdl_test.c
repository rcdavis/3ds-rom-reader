#include "3dsarc.h"
#include "3dsbcres.h"
#include "3dscmdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FIXTURE_SIZE 0x5e4
#define OBJECT 0xe0
#define MESH 0x1c4
#define MATERIALS 0x1ec
#define SHAPE 0x21c
#define SUBMESH 0x260
#define FACE 0x280
#define DESCRIPTOR 0x28c
#define INDICES 0x29c
#define BUFFERS 0x2a4
#define INTERLEAVED 0x2ac
#define ATTRIBUTES 0x2dc
#define VERTICES 0x34c
#define FIXED 0x38c
#define SKELETON 0x3b8
#define BONE_DICT 0x3e4
#define BONES 0x420
#define BONE_SIZE 0xe0
#define MESH_ARRAY 0x5e0

struct walk {
    rom3ds *rom;
    unsigned long parsed;
};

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

static void list(unsigned char *b, uint32_t field, uint32_t count, uint32_t array,
                 uint32_t first, uint32_t step)
{
    uint32_t i;
    put32(b + field, count);
    ref(b, field + 4, array);
    for (i = 0; i < count; ++i) ref(b, array + i * 4, first + i * step);
}

static void attribute(unsigned char *b, uint32_t at, uint32_t usage, uint32_t gl,
                      uint32_t elements, float scale, uint32_t offset)
{
    put32(b + at, 0x40000001);
    put32(b + at + 4, usage);
    put32(b + at + 0x24, gl);
    put32(b + at + 0x28, elements);
    putf(b + at + 0x2c, scale);
    put32(b + at + 0x30, offset);
}

/*
 * One model with a two bone skeleton (the second bone is a child of the
 * first), a mesh, a shape and a material. The shape has a submesh with a bone
 * table and one index buffer (two triangles over four vertices), an
 * interleaved buffer (float position, short texture coordinates, stride 16)
 * and a fixed three component normal.
 */
static void fixture(unsigned char *b)
{
    static const unsigned char indices[] = {0, 1, 2, 2, 1, 3};
    unsigned i;

    memset(b, 0, FIXTURE_SIZE);
    memcpy(b, "CGFX\xff\xfe", 6);
    b[6] = 0x14;
    put32(b + 0xc, FIXTURE_SIZE);
    put32(b + 0x10, 1);
    memcpy(b + 0x14, "DATA", 4);
    put32(b + 0x14 + 8, 1);
    ref(b, 0x14 + 0xc, 0x9c);
    memcpy(b + 0x9c, "DICT", 4);
    put32(b + 0x9c + 8, 1);
    ref(b, 0x9c + 0x1c + 8, 0xc8);
    ref(b, 0x9c + 0x1c + 0xc, OBJECT);
    memcpy(b + 0xc8, "Model", 6);
    memcpy(b + 0xce, "Mesh", 5);
    memcpy(b + 0xd3, "Mat", 4);
    memcpy(b + 0xd7, "Root", 5);
    memcpy(b + 0xdc, "Arm", 4);

    memcpy(b + OBJECT + 4, "CMDL", 4);
    put32(b + OBJECT, 0x40000092);
    ref(b, OBJECT + 0xc, 0xc8);
    for (i = 0; i < 3; ++i) putf(b + OBJECT + 0x30 + i * 4, 1.0f + (float)i);
    list(b, OBJECT + 0xb4, 1, MESH_ARRAY, MESH, 0);
    put32(b + OBJECT + 0xbc, 1);
    ref(b, OBJECT + 0xc0, MATERIALS);
    list(b, OBJECT + 0xc4, 1, 0x218, SHAPE, 0);
    ref(b, OBJECT + 0xe0, SKELETON);

    memcpy(b + MESH + 4, "SOBJ", 4);
    ref(b, MESH + 0xc, 0xce);
    put32(b + MESH + 0x18, 0);
    put32(b + MESH + 0x1c, 0);
    b[MESH + 0x24] = 1;
    b[MESH + 0x25] = 5;

    memcpy(b + MATERIALS, "DICT", 4);
    put32(b + MATERIALS + 8, 1);
    ref(b, MATERIALS + 0x1c + 8, 0xd3);
    ref(b, MATERIALS + 0x1c + 0xc, MATERIALS);

    memcpy(b + SHAPE + 4, "SOBJ", 4);
    putf(b + SHAPE + 0x20, 1.0f);
    putf(b + SHAPE + 0x24, 2.0f);
    putf(b + SHAPE + 0x28, 3.0f);
    list(b, SHAPE + 0x2c, 1, 0x25c, SUBMESH, 0);
    list(b, SHAPE + 0x38, 2, BUFFERS, INTERLEAVED, FIXED - INTERLEAVED);

    put32(b + SUBMESH, 2);
    ref(b, SUBMESH + 4, 0x274);
    put32(b + 0x274, 1);
    put32(b + 0x278, 0);
    put32(b + SUBMESH + 8, CMDL_SKINNING_RIGID);
    list(b, SUBMESH + 0xc, 1, 0x27c, FACE, 0);
    list(b, FACE, 1, 0x288, DESCRIPTOR, 0);
    put32(b + DESCRIPTOR, 0x1401);
    put32(b + DESCRIPTOR + 8, sizeof indices);
    ref(b, DESCRIPTOR + 0xc, INDICES);
    memcpy(b + INDICES, indices, sizeof indices);

    put32(b + INTERLEAVED, 0x40000002);
    put32(b + INTERLEAVED + 0x14, 64);
    ref(b, INTERLEAVED + 0x18, VERTICES);
    put32(b + INTERLEAVED + 0x24, 16);
    list(b, INTERLEAVED + 0x28, 2, ATTRIBUTES, ATTRIBUTES + 8, 0x34);
    attribute(b, ATTRIBUTES + 8, CMDL_POSITION, 0x1406, 3, 1.0f, 0);
    attribute(b, ATTRIBUTES + 8 + 0x34, CMDL_TEXCOORD0, 0x1402, 2, 1.0f / 256, 12);
    for (i = 0; i < 4; ++i) {
        unsigned char *v = b + VERTICES + i * 16;
        putf(v, (float)i);
        putf(v + 4, (float)(i * 2));
        putf(v + 8, -1.0f);
        v[12] = (unsigned char)(i * 64);
        v[14] = 0x80;
        v[15] = 0xff; /* -128 as a short: high byte of the second component */
    }

    put32(b + FIXED, 0x80000000);
    put32(b + FIXED + 4, CMDL_NORMAL);
    put32(b + FIXED + 0xc, 0x1406);
    put32(b + FIXED + 0x10, 3);
    put32(b + FIXED + 0x18, 3);
    ref(b, FIXED + 0x1c, 0x3ac);
    putf(b + 0x3ac, 0.0f);
    putf(b + 0x3b0, 1.0f);
    putf(b + 0x3b4, 0.0f);

    memcpy(b + SKELETON + 4, "SOBJ", 4);
    put32(b + SKELETON + 0x18, 2);
    ref(b, SKELETON + 0x1c, BONE_DICT);
    ref(b, SKELETON + 0x20, BONES);
    put32(b + SKELETON + 0x28, CMDL_SCALING_SOFTIMAGE);
    memcpy(b + BONE_DICT, "DICT", 4);
    put32(b + BONE_DICT + 8, 2);
    for (i = 0; i < 2; ++i) {
        unsigned char *bone = b + BONES + i * BONE_SIZE;
        unsigned j;
        ref(b, BONE_DICT + 0x1c + i * 16 + 8, i ? 0xdc : 0xd7);
        ref(b, BONE_DICT + 0x1c + i * 16 + 0xc, BONES + i * BONE_SIZE);
        ref(b, BONES + i * BONE_SIZE, i ? 0xdc : 0xd7);
        put32(bone + 4, 0x19f + i);
        put32(bone + 8, i);
        put32(bone + 0xc, i ? 0 : 0xffffffffu);
        for (j = 0; j < 3; ++j) {
            putf(bone + 0x20 + j * 4, 1.0f);
            putf(bone + 0x2c + j * 4, 0.5f * (float)j);
        }
        putf(bone + 0x38 + 4, (float)i * 2);
        /* local, world and inverse bind: identity, translated by (i, 0, 0) */
        for (j = 0; j < 3; ++j) {
            putf(bone + 0x44 + j * 20, 1.0f);
            putf(bone + 0x74 + j * 20, 1.0f);
            putf(bone + 0xa4 + j * 20, 1.0f);
        }
        putf(bone + 0x44 + 12, (float)i);
        putf(bone + 0x74 + 12, (float)i);
        putf(bone + 0xa4 + 12, -(float)i);
        put32(bone + 0xd4, i * 2);
    }
}

static void test_fixture(void)
{
    static unsigned char b[FIXTURE_SIZE];
    cmdl_model model;
    cmdl_mesh mesh;
    cmdl_bone bone;
    cmdl_shape shape;
    cmdl_submesh submesh;
    cmdl_index_buffer ib;
    cmdl_vertex_buffer vb;
    float v[4];
    unsigned i;

    fixture(b);
    CHECK(cmdl_open(b, sizeof b, 0, &model) == ROM3DS_OK);
    CHECK(strcmp(model.name, "Model") == 0);
    CHECK(model.flags == 0x40000092 && model.scale[2] == 3.0f);
    CHECK(model.mesh_count == 1 && model.shape_count == 1 && model.material_count == 1);
    CHECK(model.bone_count == 2 && model.scaling_rule == CMDL_SCALING_SOFTIMAGE);

    CHECK(cmdl_get_bone(&model, 0, &bone) == ROM3DS_OK);
    CHECK(strcmp(bone.name, "Root") == 0 && bone.parent == -1 && bone.flags == 0x19f);
    CHECK(bone.billboard == 0 && bone.scale[2] == 1.0f && bone.rotation[2] == 1.0f);
    CHECK(bone.local[0] == 1.0f && bone.local[5] == 1.0f && bone.local[10] == 1.0f);
    CHECK(cmdl_get_bone(&model, 1, &bone) == ROM3DS_OK);
    CHECK(strcmp(bone.name, "Arm") == 0 && bone.parent == 0 && bone.billboard == 2);
    CHECK(bone.translation[1] == 2.0f && bone.local[3] == 1.0f);
    CHECK(bone.world[3] == 1.0f && bone.inverse_bind[3] == -1.0f);
    CHECK(cmdl_get_bone(&model, 2, &bone) == ROM3DS_INVALID_ARGUMENT);

    CHECK(cmdl_get_mesh(&model, 0, &mesh) == ROM3DS_OK);
    CHECK(strcmp(mesh.name, "Mesh") == 0 && strcmp(mesh.material_name, "Mat") == 0);
    CHECK(mesh.shape_index == 0 && mesh.material_index == 0);
    CHECK(mesh.visible && mesh.render_priority == 5);

    CHECK(cmdl_get_shape(&model, 0, &shape) == ROM3DS_OK);
    CHECK(shape.position_offset[0] == 1.0f && shape.position_offset[2] == 3.0f);
    CHECK(shape.submesh_count == 1 && shape.vertex_buffer_count == 2);
    CHECK(shape.vertex_count == 4);

    CHECK(cmdl_get_submesh(&model, 0, 0, &submesh) == ROM3DS_OK);
    CHECK(submesh.skinning == CMDL_SKINNING_RIGID && submesh.bone_count == 2);
    CHECK(cmdl_submesh_bone(&submesh, 0) == 1 && cmdl_submesh_bone(&submesh, 1) == 0);
    CHECK(submesh.index_buffer_count == 1);
    CHECK(cmdl_get_index_buffer(&model, 0, 0, 0, &ib) == ROM3DS_OK);
    CHECK(ib.format == CMDL_INDEX_UBYTE && ib.count == 6);
    CHECK(cmdl_index(&ib, 5) == 3 && cmdl_index(&ib, 6) == 0);

    CHECK(cmdl_get_vertex_buffer(&model, 0, 0, &vb) == ROM3DS_OK);
    CHECK(!vb.fixed && vb.stride == 16 && vb.vertex_count == 4 && vb.attribute_count == 2);
    CHECK(vb.attributes[0].usage == CMDL_POSITION && vb.attributes[0].format == CMDL_FLOAT);
    CHECK(cmdl_read_attribute(&vb, &vb.attributes[0], 3, v));
    CHECK(v[0] == 3.0f && v[1] == 6.0f && v[2] == -1.0f && v[3] == 0.0f);
    CHECK(vb.attributes[1].format == CMDL_SHORT);
    CHECK(cmdl_read_attribute(&vb, &vb.attributes[1], 1, v));
    CHECK(v[0] == 0.25f && v[1] == -128.0f / 256);
    CHECK(!cmdl_read_attribute(&vb, &vb.attributes[0], 4, v));

    CHECK(cmdl_get_vertex_buffer(&model, 0, 1, &vb) == ROM3DS_OK);
    CHECK(vb.fixed && vb.attribute_count == 1 && vb.attributes[0].usage == CMDL_NORMAL);
    CHECK(cmdl_read_attribute(&vb, &vb.attributes[0], 99, v) && v[1] == 1.0f);

    CHECK(cmdl_get_mesh(&model, 1, &mesh) == ROM3DS_INVALID_ARGUMENT);
    CHECK(cmdl_get_vertex_buffer(&model, 0, 2, &vb) == ROM3DS_INVALID_ARGUMENT);
    CHECK(cmdl_get_index_buffer(&model, 0, 0, 1, &ib) == ROM3DS_INVALID_ARGUMENT);
    CHECK(cmdl_open(b, sizeof b, 1, &model) == ROM3DS_INVALID_FORMAT);
    CHECK(cmdl_open(NULL, sizeof b, 0, &model) == ROM3DS_INVALID_ARGUMENT);

    for (i = 0; i < sizeof b; ++i)
        CHECK(cmdl_open(b, i, 0, &model) == ROM3DS_INVALID_FORMAT);

    /* Without the skeleton flag the skeleton is not looked at. */
    put32(b + OBJECT, 0x40000012);
    put32(b + OBJECT + 0xe0, 0x7fffffff);
    CHECK(cmdl_open(b, sizeof b, 0, &model) == ROM3DS_OK && model.bone_count == 0);
    CHECK(cmdl_get_bone(&model, 0, &bone) == ROM3DS_INVALID_ARGUMENT);
}

static void test_material(void)
{
    enum { MAT = FIXTURE_SIZE, MAPPER = MAT + 0x2a0, REF = MAPPER + 0x60,
           PATH = REF + 0x20, SIZE = PATH + 16 };
    unsigned char b[SIZE];
    cmdl_model model;
    cmdl_material mat;

    fixture(b);
    memset(b + FIXTURE_SIZE, 0, SIZE - FIXTURE_SIZE);
    put32(b + 0xc, SIZE);
    ref(b, MATERIALS + 0x1c + 0xc, MAT);
    memcpy(b + MAT + 4, "MTOB", 4);
    b[MAT + 0xdc] = 255;
    b[MAT + 0xdd] = 128;
    b[MAT + 0xdf] = 255;
    put32(b + MAT + 0x108, 1);
    put32(b + MAT + 0x16c, 2);
    putf(b + MAT + 0x194, 2.0f);
    putf(b + MAT + 0x1a0, 0.25f);
    ref(b, MAT + 0x274, MAPPER);
    ref(b, MAPPER + 8, REF);
    put32(b + MAPPER + 0x1c, 0x809f0081);
    put32(b + MAPPER + 0x24, 0x3206);
    memcpy(b + REF + 4, "TXOB", 4);
    ref(b, REF + 0x18, PATH);
    memcpy(b + PATH, "Texture", 8);

    CHECK(cmdl_open(b, sizeof b, 0, &model) == ROM3DS_OK);
    CHECK(cmdl_get_material(&model, 0, &mat) == ROM3DS_OK);
    CHECK(strcmp(mat.name, "Mat") == 0 && mat.diffuse[0] == 1.0f);
    CHECK(mat.diffuse[1] > 0.5f && mat.diffuse[1] < 0.51f);
    CHECK(mat.mapper_used[0] && !mat.mapper_used[1]);
    CHECK(strcmp(mat.mappers[0].texture_name, "Texture") == 0);
    CHECK(mat.mappers[0].wrap_u == CMDL_WRAP_MIRRORED_REPEAT);
    CHECK(mat.mappers[0].wrap_v == CMDL_WRAP_REPEAT);
    CHECK(mat.mappers[0].mag_linear && mat.mappers[0].min_linear);
    CHECK(mat.coord_source[0] == 2 && mat.coord_mapping[0] == 0);
    CHECK(mat.coord_transform[0][0] == 2.0f && mat.coord_transform[0][3] == 0.25f);
    CHECK(cmdl_get_material(&model, 1, &mat) == ROM3DS_INVALID_ARGUMENT);
    put32(b + REF + 0x18, 0x7fffffff);
    CHECK(cmdl_get_material(&model, 0, &mat) == ROM3DS_INVALID_FORMAT);
}

/* Applies `set` to a fresh fixture and expects cmdl_open to reject it. */
static void reject(uint32_t offset, uint32_t value, int bytes)
{
    static unsigned char b[FIXTURE_SIZE];
    cmdl_model model;

    fixture(b);
    if (bytes == 1) b[offset] = (unsigned char)value;
    else put32(b + offset, value);
    CHECK(cmdl_open(b, sizeof b, 0, &model) == ROM3DS_INVALID_FORMAT);
}

static void test_corruption(void)
{
    reject(OBJECT + 4, 0x12345678, 4);
    reject(OBJECT + 0xb4, 0x1000, 4);
    reject(OBJECT + 0xbc, 2, 4);
    reject(OBJECT + 0xc4, 0x40000000, 4);
    reject(MESH + 0x18, 1, 4);
    reject(MESH + 0x1c, 1, 4);
    reject(MESH + 4, 0, 4);
    reject(SHAPE + 4, 0, 4);
    reject(SHAPE + 0x2c, 0x7fffffff, 4);
    reject(SUBMESH + 8, 3, 4);
    reject(SUBMESH, 0x7fffffff, 4);
    reject(DESCRIPTOR, 0x1402 + 0x100, 4);
    reject(DESCRIPTOR + 8, 7, 4);
    reject(DESCRIPTOR + 8, 0x10000, 4);
    reject(INDICES + 5, 4, 1);
    reject(INTERLEAVED, 0x12345678, 4);
    reject(INTERLEAVED + 0x14, 63, 4);
    reject(INTERLEAVED + 0x14, 0x100000, 4);
    reject(INTERLEAVED + 0x24, 0, 4);
    reject(INTERLEAVED + 0x24, 15, 4);
    reject(INTERLEAVED + 0x28, 17, 4);
    reject(ATTRIBUTES + 8 + 0x24, 0x1405, 4);
    reject(ATTRIBUTES + 8 + 0x28, 0, 4);
    reject(ATTRIBUTES + 8 + 0x28, 5, 4);
    reject(ATTRIBUTES + 8 + 0x30, 8, 4);
    reject(ATTRIBUTES + 8 + 4, 16, 4);
    reject(FIXED + 0xc, 0x1401, 4);
    reject(FIXED + 0x10, 5, 4);
    reject(FIXED + 0x18, 2, 4);
    reject(FIXED + 0x1c, 0x1000, 4);
    reject(MATERIALS + 8, 2, 4);
    reject(0x9c, 0, 4);
    reject(0x274, 2, 4);
    reject(OBJECT + 0xe0, 0x7fffffff, 4);
    reject(SKELETON + 4, 0, 4);
    reject(SKELETON + 0x18, 3, 4);
    reject(SKELETON + 0x18, 0x40000000, 4);
    reject(SKELETON + 0x28, 3, 4);
    reject(BONE_DICT, 0, 4);
    reject(BONES, 0x7fffffff, 4);
    reject(BONES + BONE_SIZE + 8, 5, 4);
    reject(BONES + BONE_SIZE + 0xc, 1, 4);
    reject(BONES + BONE_SIZE + 0xc, 0xffffffffu, 4);
    reject(BONES + 0xc, 0, 4);
    reject(BONES + 0xd4, 7, 4);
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
            cmdl_shape shape;
            uint32_t s;
            CHECK(cmdl_open(data, size, i, &model) == ROM3DS_OK);
            for (s = 0; s < model.shape_count; ++s)
                CHECK(cmdl_get_shape(&model, s, &shape) == ROM3DS_OK);
            for (s = 0; s < model.material_count; ++s) {
                cmdl_material mat;
                CHECK(cmdl_get_material(&model, s, &mat) == ROM3DS_OK);
            }
            ++w->parsed;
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
        printf("Parsed %lu models\n", w.parsed);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_fixture();
    test_material();
    test_corruption();
    return 0;
}
