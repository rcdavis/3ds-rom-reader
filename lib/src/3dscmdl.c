#include "3dscmdl.h"

#include <string.h>

#define GL_BYTE 0x1400
#define GL_UNSIGNED_BYTE 0x1401
#define GL_SHORT 0x1402
#define GL_UNSIGNED_SHORT 0x1403
#define GL_FLOAT 0x1406
#define INTERLEAVED 0x40000002u
#define FIXED 0x80000000u

#define MODEL_HEADER 0xe0
#define MESH_HEADER 0x28
#define SHAPE_HEADER 0x40
#define INTERLEAVED_HEADER 0x30
#define FIXED_HEADER 0x20
#define ATTRIBUTE_HEADER 0x34
#define SUBMESH_HEADER 0x14
#define FACE_HEADER 0x8
#define DESCRIPTOR_HEADER 0x10
#define SKELETON_HEADER 0x2c
#define BONE_SIZE 0xe0
#define MAX_BILLBOARD 6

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

/*
 * Resolves entry `index` of the list whose count is stored at `field`,
 * followed by the offset of an array of self-relative offsets.
 */
static int list_entry(const unsigned char *p, size_t size, uint64_t field,
                      uint32_t index, uint64_t *out)
{
    uint64_t array;
    uint32_t count;
    if (!fits(field, 8, size)) return 0;
    count = u32(p + field);
    if (index >= count || !resolve(p, size, field + 4, &array) ||
        !fits(array, (uint64_t)count * 4, size))
        return 0;
    return resolve(p, size, array + (uint64_t)index * 4, out);
}

static int charge(uint64_t *budget, uint64_t amount)
{
    if (!budget) return 1;
    if (amount > *budget) return 0;
    *budget -= amount;
    return 1;
}

static uint32_t format_size(cmdl_format format)
{
    switch (format) {
    case CMDL_BYTE:
    case CMDL_UBYTE: return 1;
    case CMDL_SHORT:
    case CMDL_USHORT: return 2;
    default: return 4;
    }
}

static int attribute_format(uint32_t gl, cmdl_format *format)
{
    switch (gl) {
    case GL_BYTE: *format = CMDL_BYTE; return 1;
    case GL_UNSIGNED_BYTE: *format = CMDL_UBYTE; return 1;
    case GL_SHORT: *format = CMDL_SHORT; return 1;
    case GL_UNSIGNED_SHORT: *format = CMDL_USHORT; return 1;
    case GL_FLOAT: *format = CMDL_FLOAT; return 1;
    default: return 0;
    }
}

static int model_shape(const cmdl_model *model, uint32_t index, uint64_t *shape)
{
    return list_entry(model->buffer, model->size, model->object + 0xc4, index, shape) &&
           fits(*shape, SHAPE_HEADER, model->size) &&
           memcmp(model->buffer + *shape + 4, "SOBJ", 4) == 0;
}

static int read_attribute(const cmdl_model *model, uint64_t list_field, uint32_t index,
                          uint32_t stride, cmdl_attribute *attribute)
{
    const unsigned char *p = model->buffer;
    uint64_t at;
    uint32_t elements;

    if (!list_entry(p, model->size, list_field, index, &at) ||
        !fits(at, ATTRIBUTE_HEADER, model->size) ||
        !attribute_format(u32(p + at + 0x24), &attribute->format))
        return 0;
    attribute->usage = u32(p + at + 4);
    elements = u32(p + at + 0x28);
    attribute->elements = elements;
    attribute->scale = f32(p + at + 0x2c);
    attribute->offset = u32(p + at + 0x30);
    return attribute->usage < 16 && elements >= 1 && elements <= 4 &&
           attribute->offset <= stride &&
           (uint64_t)elements * format_size(attribute->format) <= stride - attribute->offset;
}

static int read_vertex_buffer(const cmdl_model *model, uint64_t shape, uint32_t index,
                              cmdl_vertex_buffer *out, uint64_t *budget)
{
    const unsigned char *p = model->buffer;
    size_t size = model->size;
    cmdl_vertex_buffer vb;
    uint64_t v, data;
    uint32_t type, i;

    memset(&vb, 0, sizeof vb);
    if (!list_entry(p, size, shape + 0x38, index, &v) || !fits(v, 4, size)) return 0;
    type = u32(p + v);
    if (type == INTERLEAVED) {
        uint32_t data_size;
        if (!fits(v, INTERLEAVED_HEADER, size)) return 0;
        data_size = u32(p + v + 0x14);
        vb.stride = u32(p + v + 0x24);
        vb.attribute_count = u32(p + v + 0x28);
        if (vb.stride == 0 || data_size % vb.stride != 0 ||
            vb.attribute_count > CMDL_MAX_ATTRIBUTES ||
            !charge(budget, 1 + vb.attribute_count))
            return 0;
        if (data_size) {
            if (!resolve(p, size, v + 0x18, &data) || !fits(data, data_size, size))
                return 0;
            vb.data = p + data;
        } else {
            vb.data = p;
        }
        vb.vertex_count = data_size / vb.stride;
        for (i = 0; i < vb.attribute_count; ++i)
            if (!read_attribute(model, v + 0x28, i, vb.stride, &vb.attributes[i]))
                return 0;
    } else if (type == FIXED) {
        uint64_t values;
        uint32_t elements, count;
        if (!fits(v, FIXED_HEADER, size) || u32(p + v + 0xc) != GL_FLOAT) return 0;
        elements = u32(p + v + 0x10);
        count = u32(p + v + 0x18);
        if (elements < 1 || elements > 4 || count < elements ||
            !resolve(p, size, v + 0x1c, &values) || !fits(values, (uint64_t)elements * 4, size) ||
            u32(p + v + 4) >= 16 || !charge(budget, 1))
            return 0;
        vb.fixed = 1;
        vb.attribute_count = 1;
        vb.attributes[0].usage = u32(p + v + 4);
        vb.attributes[0].format = CMDL_FLOAT;
        vb.attributes[0].elements = elements;
        vb.attributes[0].scale = 1.0f;
        for (i = 0; i < elements; ++i) vb.fixed_value[i] = f32(p + values + i * 4);
    } else {
        return 0;
    }
    *out = vb;
    return 1;
}

static int read_shape(const cmdl_model *model, uint32_t index, cmdl_shape *out,
                      uint64_t *shape_offset, uint64_t *budget)
{
    const unsigned char *p = model->buffer;
    cmdl_shape shape;
    cmdl_vertex_buffer vb;
    uint64_t s;
    uint32_t i;
    int have_vertices = 0;

    if (!model_shape(model, index, &s)) return 0;
    memset(&shape, 0, sizeof shape);
    for (i = 0; i < 3; ++i) shape.position_offset[i] = f32(p + s + 0x20 + i * 4);
    shape.submesh_count = u32(p + s + 0x2c);
    shape.vertex_buffer_count = u32(p + s + 0x38);
    if (shape.submesh_count > model->size / 4 || shape.vertex_buffer_count > model->size / 4)
        return 0;
    for (i = 0; i < shape.vertex_buffer_count; ++i) {
        if (!read_vertex_buffer(model, s, i, &vb, budget)) return 0;
        if (!vb.fixed && (!have_vertices || vb.vertex_count < shape.vertex_count)) {
            shape.vertex_count = vb.vertex_count;
            have_vertices = 1;
        }
    }
    if (shape_offset) *shape_offset = s;
    if (out) *out = shape;
    return 1;
}

static int read_submesh(const cmdl_model *model, uint64_t shape, uint32_t index,
                        cmdl_submesh *out, uint64_t *budget)
{
    const unsigned char *p = model->buffer;
    size_t size = model->size;
    cmdl_submesh sm;
    uint64_t s, f, array, buffers = 0;
    uint32_t faces, i;

    if (!list_entry(p, size, shape + 0x2c, index, &s) || !fits(s, SUBMESH_HEADER, size))
        return 0;
    memset(&sm, 0, sizeof sm);
    sm.skinning = (cmdl_skinning)u32(p + s + 8);
    sm.bone_count = u32(p + s);
    faces = u32(p + s + 0xc);
    if (u32(p + s + 8) > CMDL_SKINNING_SMOOTH || !charge(budget, 1 + (uint64_t)sm.bone_count))
        return 0;
    if (sm.bone_count) {
        if (!resolve(p, size, s + 4, &array) || !fits(array, (uint64_t)sm.bone_count * 4, size))
            return 0;
        sm.bones = p + array;
        for (i = 0; model->bone_count && i < sm.bone_count; ++i)
            if (u32(sm.bones + (size_t)i * 4) >= model->bone_count) return 0;
    }
    for (i = 0; i < faces; ++i) {
        if (!list_entry(p, size, s + 0xc, i, &f) || !fits(f, FACE_HEADER, size) ||
            !charge(budget, 1))
            return 0;
        buffers += u32(p + f);
        if (buffers > 0xffffffffu) return 0;
    }
    sm.index_buffer_count = (uint32_t)buffers;
    if (out) *out = sm;
    return 1;
}

static int read_index_buffer(const cmdl_model *model, uint64_t shape, uint32_t submesh,
                             uint32_t index, cmdl_index_buffer *out, uint64_t *budget)
{
    const unsigned char *p = model->buffer;
    size_t size = model->size;
    cmdl_index_buffer ib;
    uint64_t s, f, fd, data;
    uint32_t faces, face, bytes, element, format;

    if (!list_entry(p, size, shape + 0x2c, submesh, &s) || !fits(s, SUBMESH_HEADER, size))
        return 0;
    faces = u32(p + s + 0xc);
    for (face = 0; face < faces; ++face) {
        uint32_t count;
        if (!list_entry(p, size, s + 0xc, face, &f) || !fits(f, FACE_HEADER, size)) return 0;
        count = u32(p + f);
        if (index < count) break;
        index -= count;
    }
    if (face == faces || !list_entry(p, size, f, index, &fd) ||
        !fits(fd, DESCRIPTOR_HEADER, size))
        return 0;
    format = u32(p + fd);
    if (format == GL_UNSIGNED_BYTE) {
        ib.format = CMDL_INDEX_UBYTE;
        element = 1;
    } else if (format == GL_UNSIGNED_SHORT) {
        ib.format = CMDL_INDEX_USHORT;
        element = 2;
    } else {
        return 0;
    }
    bytes = u32(p + fd + 8);
    if (bytes % (element * 3) != 0 || !charge(budget, 1)) return 0;
    ib.count = bytes / element;
    ib.data = p;
    if (bytes) {
        if (!resolve(p, size, fd + 0xc, &data) || !fits(data, bytes, size)) return 0;
        ib.data = p + data;
    }
    *out = ib;
    return 1;
}

static int read_mesh(const cmdl_model *model, uint32_t index, cmdl_mesh *out)
{
    const unsigned char *p = model->buffer;
    size_t size = model->size;
    cmdl_mesh mesh;
    uint64_t m, dict, entry;

    if (!list_entry(p, size, model->object + 0xb4, index, &m) ||
        !fits(m, MESH_HEADER, size) || memcmp(p + m + 4, "SOBJ", 4) != 0 ||
        !string_at(p, size, m + 0xc, &mesh.name))
        return 0;
    mesh.shape_index = u32(p + m + 0x18);
    mesh.material_index = u32(p + m + 0x1c);
    mesh.visible = p[m + 0x24] != 0;
    mesh.render_priority = p[m + 0x25];
    if (mesh.shape_index >= model->shape_count || mesh.material_index >= model->material_count ||
        !resolve(p, size, model->object + 0xc0, &dict) || !fits(dict, 0x1c, size) ||
        memcmp(p + dict, "DICT", 4) != 0 || u32(p + dict + 8) != model->material_count ||
        !fits(dict + 0x1c, (uint64_t)model->material_count * 16, size))
        return 0;
    entry = dict + 0x1c + (uint64_t)mesh.material_index * 16;
    if (!string_at(p, size, entry + 8, &mesh.material_name)) return 0;
    *out = mesh;
    return 1;
}

#define MATERIAL_SIZE 0x2a0

/* The sampler commands start at the unit's first texture register. */
static int read_mapper(const unsigned char *p, size_t size, uint64_t mapper,
                       uint32_t unit_register, cmdl_texture_mapper *out)
{
    uint64_t ref;
    uint32_t param;
    if (!fits(mapper, 0x30, size) || !resolve(p, size, mapper + 8, &ref) ||
        !fits(ref, 0x1c, size) || memcmp(p + ref + 4, "TXOB", 4) != 0 ||
        !string_at(p, size, ref + 0x18, &out->texture_name) ||
        (u32(p + mapper + 0x1c) & 0xffff) != unit_register)
        return 0;
    param = u32(p + mapper + 0x24);

    out->wrap_v = (cmdl_wrap)((param >> 8) & 3);
    out->wrap_u = (cmdl_wrap)((param >> 12) & 3);
    out->mag_linear = (param >> 1) & 1;
    out->min_linear = (param >> 2) & 1;
    return 1;
}

static int read_material(const cmdl_model *model, uint32_t index, cmdl_material *out)
{
    const unsigned char *p = model->buffer;
    size_t size = model->size;
    cmdl_material mat;
    uint64_t dict, entry, m, mapper;
    static const uint32_t unit_registers[CMDL_MAPPER_COUNT] = {0x81, 0x91, 0x99};
    uint32_t i;

    memset(&mat, 0, sizeof mat);
    if (index >= model->material_count ||
        !resolve(p, size, model->object + 0xc0, &dict) || !fits(dict, 0x1c, size) ||
        memcmp(p + dict, "DICT", 4) != 0 || u32(p + dict + 8) != model->material_count ||
        !fits(dict + 0x1c, (uint64_t)model->material_count * 16, size))
        return 0;
    entry = dict + 0x1c + (uint64_t)index * 16;
    if (!resolve(p, size, entry + 0xc, &m) || !fits(m, MATERIAL_SIZE, size) ||
        memcmp(p + m + 4, "MTOB", 4) != 0 || !string_at(p, size, entry + 8, &mat.name))
        return 0;
    for (i = 0; i < 4; ++i) mat.diffuse[i] = p[m + 0xdc + i] / 255.0f;
    mat.translucency_kind = u32(p + m + 0x20);
    mat.face_culling = u32(p + m + 0x108);
    mat.color_operation = u32(p + m + 0x140);
    mat.blend_function = u32(p + m + 0x148);
    for (i = 0; i < CMDL_MAPPER_COUNT; ++i) {
        uint64_t field = m + 0x274 + 4 * (uint64_t)i;
        uint64_t coord = m + 0x16c + 0x58 * (uint64_t)i;
        unsigned j;
        mat.coord_source[i] = u32(p + coord);
        mat.coord_mapping[i] = u32(p + coord + 4);
        for (j = 0; j < 12; ++j)
            mat.coord_transform[i][j] = f32(p + coord + 0x28 + j * 4);
        if (u32(p + field) == 0) continue;
        if (!resolve(p, size, field, &mapper) ||
            !read_mapper(p, size, mapper, unit_registers[i], &mat.mappers[i]))
            return 0;
        mat.mapper_used[i] = 1;
    }
    *out = mat;
    return 1;
}

static int read_bone(const cmdl_model *model, uint32_t index, cmdl_bone *out)
{
    const unsigned char *p = model->buffer;
    size_t size = model->size;
    cmdl_bone bone;
    uint64_t entry = model->bones + 0x1c + (uint64_t)index * 16, b;
    uint32_t parent, i;

    if (!resolve(p, size, entry + 0xc, &b) || !fits(b, BONE_SIZE, size) ||
        !string_at(p, size, b, &bone.name) || u32(p + b + 8) != index)
        return 0;
    parent = u32(p + b + 0xc);
    if (parent == 0xffffffffu ? index != 0 : parent >= index) return 0;
    bone.parent = parent == 0xffffffffu ? -1 : (int32_t)parent;
    bone.flags = u32(p + b + 4);
    bone.billboard = u32(p + b + 0xd4);
    if (bone.billboard > MAX_BILLBOARD) return 0;
    for (i = 0; i < 3; ++i) {
        bone.scale[i] = f32(p + b + 0x20 + i * 4);
        bone.rotation[i] = f32(p + b + 0x2c + i * 4);
        bone.translation[i] = f32(p + b + 0x38 + i * 4);
    }
    for (i = 0; i < 12; ++i) {
        bone.local[i] = f32(p + b + 0x44 + i * 4);
        bone.world[i] = f32(p + b + 0x74 + i * 4);
        bone.inverse_bind[i] = f32(p + b + 0xa4 + i * 4);
    }
    *out = bone;
    return 1;
}

static int read_skeleton(cmdl_model *m, uint64_t *budget)
{
    const unsigned char *p = m->buffer;
    size_t size = m->size;
    uint64_t sk, dict;
    uint32_t count, i;

    if (!(m->flags & CMDL_FLAG_SKELETON)) return 1;
    if (!resolve(p, size, m->object + 0xe0, &sk) || !fits(sk, SKELETON_HEADER, size) ||
        memcmp(p + sk + 4, "SOBJ", 4) != 0 || u32(p + sk + 0x28) > CMDL_SCALING_SOFTIMAGE)
        return 0;
    count = u32(p + sk + 0x18);
    if (!resolve(p, size, sk + 0x1c, &dict) || !fits(dict, 0x1c, size) ||
        memcmp(p + dict, "DICT", 4) != 0 || u32(p + dict + 8) != count ||
        count > size / 16 || !fits(dict + 0x1c, (uint64_t)count * 16, size))
        return 0;
    m->scaling_rule = (cmdl_scaling_rule)u32(p + sk + 0x28);
    m->bones = dict;
    m->bone_count = count;
    for (i = 0; i < count; ++i) {
        cmdl_bone bone;
        if (!charge(budget, 1) || !read_bone(m, i, &bone)) return 0;
    }
    return 1;
}

static int check_indices(const cmdl_model *model, uint64_t shape,
                         const cmdl_shape *info, uint64_t *budget)
{
    uint32_t sm, i, j;
    cmdl_submesh submesh;
    cmdl_index_buffer ib;

    for (sm = 0; sm < info->submesh_count; ++sm) {
        if (!read_submesh(model, shape, sm, &submesh, budget)) return 0;
        for (i = 0; i < submesh.index_buffer_count; ++i) {
            if (!read_index_buffer(model, shape, sm, i, &ib, budget) ||
                !charge(budget, ib.count))
                return 0;
            for (j = 0; j < ib.count; ++j)
                if (cmdl_index(&ib, j) >= info->vertex_count) return 0;
        }
    }
    return 1;
}

rom3ds_result cmdl_open(const void *buffer, size_t size, uint32_t index, cmdl_model *model)
{
    const unsigned char *p = buffer;
    cmdl_model m;
    uint64_t header, dict, entry, object, budget;
    uint32_t count, i;

    if (!buffer || !model) return ROM3DS_INVALID_ARGUMENT;
    memset(model, 0, sizeof *model);
    if (size < 0x14 || memcmp(p, "CGFX", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = (uint64_t)p[6] | (uint64_t)p[7] << 8;
    if (header < 0x14 || u32(p + 0xc) > size || u32(p + 0xc) < header)
        return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);
    if (!fits(header, 0x10, size) || memcmp(p + header, "DATA", 4) != 0)
        return ROM3DS_INVALID_FORMAT;
    count = u32(p + header + 8);
    if (index >= count || !resolve(p, size, header + 0xc, &dict) || !fits(dict, 0x1c, size) ||
        memcmp(p + dict, "DICT", 4) != 0 || u32(p + dict + 8) != count ||
        !fits(dict + 0x1c, (uint64_t)count * 16, size))
        return ROM3DS_INVALID_FORMAT;
    entry = dict + 0x1c + (uint64_t)index * 16;
    if (!resolve(p, size, entry + 0xc, &object) || !fits(object, MODEL_HEADER, size) ||
        memcmp(p + object + 4, "CMDL", 4) != 0)
        return ROM3DS_INVALID_FORMAT;

    memset(&m, 0, sizeof m);
    m.buffer = p;
    m.size = size;
    m.object = object;
    m.flags = u32(p + object);
    if (!string_at(p, size, object + 0xc, &m.name)) return ROM3DS_INVALID_FORMAT;
    for (i = 0; i < 3; ++i) {
        m.scale[i] = f32(p + object + 0x30 + i * 4);
        m.rotation[i] = f32(p + object + 0x3c + i * 4);
        m.translation[i] = f32(p + object + 0x48 + i * 4);
    }
    m.mesh_count = u32(p + object + 0xb4);
    m.material_count = u32(p + object + 0xbc);
    m.shape_count = u32(p + object + 0xc4);
    if (m.mesh_count > size / 4 || m.material_count > size / 16 || m.shape_count > size / 4)
        return ROM3DS_INVALID_FORMAT;

    budget = (uint64_t)size * 4 + 1024;
    if (!read_skeleton(&m, &budget)) return ROM3DS_INVALID_FORMAT;
    for (i = 0; i < m.shape_count; ++i) {
        cmdl_shape shape;
        uint64_t offset;
        if (!read_shape(&m, i, &shape, &offset, &budget) ||
            !check_indices(&m, offset, &shape, &budget))
            return ROM3DS_INVALID_FORMAT;
    }
    for (i = 0; i < m.mesh_count; ++i) {
        cmdl_mesh mesh;
        if (!read_mesh(&m, i, &mesh)) return ROM3DS_INVALID_FORMAT;
    }
    *model = m;
    return ROM3DS_OK;
}

rom3ds_result cmdl_get_mesh(const cmdl_model *model, uint32_t index, cmdl_mesh *mesh)
{
    if (!model || !mesh || index >= model->mesh_count) return ROM3DS_INVALID_ARGUMENT;
    return read_mesh(model, index, mesh) ? ROM3DS_OK : ROM3DS_INVALID_FORMAT;
}

rom3ds_result cmdl_get_bone(const cmdl_model *model, uint32_t index, cmdl_bone *bone)
{
    if (!model || !bone || index >= model->bone_count) return ROM3DS_INVALID_ARGUMENT;
    return read_bone(model, index, bone) ? ROM3DS_OK : ROM3DS_INVALID_FORMAT;
}

rom3ds_result cmdl_get_shape(const cmdl_model *model, uint32_t index, cmdl_shape *shape)
{
    if (!model || !shape || index >= model->shape_count) return ROM3DS_INVALID_ARGUMENT;
    return read_shape(model, index, shape, NULL, NULL) ? ROM3DS_OK : ROM3DS_INVALID_FORMAT;
}

rom3ds_result cmdl_get_vertex_buffer(const cmdl_model *model, uint32_t shape,
                                     uint32_t index, cmdl_vertex_buffer *buffer)
{
    uint64_t s;
    if (!model || !buffer || shape >= model->shape_count) return ROM3DS_INVALID_ARGUMENT;
    if (!model_shape(model, shape, &s)) return ROM3DS_INVALID_FORMAT;
    if (index >= u32(model->buffer + s + 0x38)) return ROM3DS_INVALID_ARGUMENT;
    return read_vertex_buffer(model, s, index, buffer, NULL) ? ROM3DS_OK
                                                             : ROM3DS_INVALID_FORMAT;
}

rom3ds_result cmdl_get_submesh(const cmdl_model *model, uint32_t shape,
                               uint32_t index, cmdl_submesh *submesh)
{
    uint64_t s;
    if (!model || !submesh || shape >= model->shape_count) return ROM3DS_INVALID_ARGUMENT;
    if (!model_shape(model, shape, &s)) return ROM3DS_INVALID_FORMAT;
    if (index >= u32(model->buffer + s + 0x2c)) return ROM3DS_INVALID_ARGUMENT;
    return read_submesh(model, s, index, submesh, NULL) ? ROM3DS_OK : ROM3DS_INVALID_FORMAT;
}

rom3ds_result cmdl_get_index_buffer(const cmdl_model *model, uint32_t shape,
                                    uint32_t submesh, uint32_t index,
                                    cmdl_index_buffer *buffer)
{
    uint64_t s;
    cmdl_submesh info;
    if (!model || !buffer || shape >= model->shape_count) return ROM3DS_INVALID_ARGUMENT;
    if (!model_shape(model, shape, &s)) return ROM3DS_INVALID_FORMAT;
    if (submesh >= u32(model->buffer + s + 0x2c)) return ROM3DS_INVALID_ARGUMENT;
    if (!read_submesh(model, s, submesh, &info, NULL)) return ROM3DS_INVALID_FORMAT;
    if (index >= info.index_buffer_count) return ROM3DS_INVALID_ARGUMENT;
    return read_index_buffer(model, s, submesh, index, buffer, NULL) ? ROM3DS_OK
                                                                     : ROM3DS_INVALID_FORMAT;
}

uint32_t cmdl_submesh_bone(const cmdl_submesh *submesh, uint32_t index)
{
    return index < submesh->bone_count ? u32(submesh->bones + (size_t)index * 4) : 0;
}

uint32_t cmdl_index(const cmdl_index_buffer *buffer, uint32_t index)
{
    if (index >= buffer->count) return 0;
    if (buffer->format == CMDL_INDEX_UBYTE) return buffer->data[index];
    return (uint32_t)buffer->data[(size_t)index * 2] |
           (uint32_t)buffer->data[(size_t)index * 2 + 1] << 8;
}

int cmdl_read_attribute(const cmdl_vertex_buffer *buffer, const cmdl_attribute *attribute,
                        uint32_t vertex, float out[4])
{
    const unsigned char *p;
    uint32_t i, size;

    memset(out, 0, 4 * sizeof *out);
    if (buffer->fixed) {
        memcpy(out, buffer->fixed_value, sizeof buffer->fixed_value);
        return 1;
    }
    if (vertex >= buffer->vertex_count) return 0;
    size = format_size(attribute->format);
    p = buffer->data + (size_t)vertex * buffer->stride + attribute->offset;
    for (i = 0; i < attribute->elements; ++i, p += size) {
        float value;
        switch (attribute->format) {
        case CMDL_BYTE: value = (float)(signed char)p[0]; break;
        case CMDL_UBYTE: value = (float)p[0]; break;
        case CMDL_SHORT: value = (float)(int16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8); break;
        case CMDL_USHORT: value = (float)((uint16_t)p[0] | (uint16_t)p[1] << 8); break;
        default: value = f32(p); break;
        }
        out[i] = value * attribute->scale;
    }
    return 1;
}

rom3ds_result cmdl_get_material(const cmdl_model *model, uint32_t index,
                                cmdl_material *material)
{
    if (!model || !material || index >= model->material_count) return ROM3DS_INVALID_ARGUMENT;
    if (!read_material(model, index, material)) return ROM3DS_INVALID_FORMAT;
    return ROM3DS_OK;
}
