#ifndef CMDL3DS_H
#define CMDL3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CMDL_MAX_ATTRIBUTES 16

/* Set in cmdl_model.flags for a model that has a skeleton. */
#define CMDL_FLAG_SKELETON 0x80

/* Vertex attribute usages, as stored in the file. */
enum {
    CMDL_POSITION = 0,
    CMDL_NORMAL = 1,
    CMDL_TANGENT = 2,
    CMDL_COLOR = 3,
    CMDL_TEXCOORD0 = 4,
    CMDL_TEXCOORD1 = 5,
    CMDL_TEXCOORD2 = 6,
    CMDL_BONE_INDEX = 7,
    CMDL_BONE_WEIGHT = 8
};

typedef enum {
    CMDL_BYTE,
    CMDL_UBYTE,
    CMDL_SHORT,
    CMDL_USHORT,
    CMDL_FLOAT
} cmdl_format;

typedef enum {
    CMDL_SKINNING_NONE = 0,
    CMDL_SKINNING_RIGID = 1,
    CMDL_SKINNING_SMOOTH = 2
} cmdl_skinning;

typedef struct {
    uint32_t usage; /* CMDL_POSITION and friends */
    cmdl_format format;
    uint32_t elements; /* 1 to 4 */
    /* Stored values are multiplied by this to get the real ones. */
    float scale;
    /* Byte offset inside a vertex. */
    uint32_t offset;
} cmdl_attribute;

/*
 * Either one block of interleaved per-vertex data, or (fixed) one constant
 * attribute that applies to every vertex.
 */
typedef struct {
    int fixed;
    uint32_t attribute_count;
    cmdl_attribute attributes[CMDL_MAX_ATTRIBUTES];
    /* Interleaved: `vertex_count` vertices of `stride` bytes each; refers into
       the buffer passed to cmdl_open. */
    const unsigned char *data;
    uint32_t stride;
    uint32_t vertex_count;
    /* Fixed: the value of attributes[0]. */
    float fixed_value[4];
} cmdl_vertex_buffer;

typedef enum {
    CMDL_INDEX_UBYTE,
    CMDL_INDEX_USHORT
} cmdl_index_format;

/* A list of triangles, three indices each. */
typedef struct {
    cmdl_index_format format;
    uint32_t count;
    const unsigned char *data;
} cmdl_index_buffer;

typedef struct {
    cmdl_skinning skinning;
    /* Skin bone indexes (CMDL_BONE_INDEX values) refer to this table. */
    uint32_t bone_count;
    const unsigned char *bones;
    uint32_t index_buffer_count;
} cmdl_submesh;

typedef struct {
    /* Added to decoded positions. */
    float position_offset[3];
    uint32_t submesh_count;
    uint32_t vertex_buffer_count;
    /* The number of vertices every interleaved buffer is guaranteed to have;
       every index of the shape is below it. */
    uint32_t vertex_count;
} cmdl_shape;

typedef struct {
    const char *name;
    uint32_t shape_index;
    uint32_t material_index;
    const char *material_name;
    int visible;
    uint32_t render_priority;
} cmdl_mesh;

/* How a bone's scale is inherited by its children. */
typedef enum {
    CMDL_SCALING_STANDARD = 0,
    CMDL_SCALING_MAYA = 1,
    CMDL_SCALING_SOFTIMAGE = 2
} cmdl_scaling_rule;

/*
 * A bone. Bone 0 is the root; every other bone's parent has a lower index.
 * Matrices are 3x4, row-major, with the translation in the fourth column,
 * exactly as stored. In this ROM the stored world matrix is usually not the
 * composition of the parent's world and the local matrix; use pose_evaluate
 * (3dspose.h) for world and skinning matrices.
 */
typedef struct {
    const char *name;
    uint32_t flags; /* raw bone flags */
    int32_t parent; /* -1 for the root */
    uint32_t billboard; /* 0 (none) to 6 */
    float scale[3];
    float rotation[3]; /* Euler angles */
    float translation[3];
    float local[12];
    float world[12];
    float inverse_bind[12];
} cmdl_bone;

typedef struct {
    const char *name;
    uint32_t flags;
    float scale[3];
    float rotation[3];
    float translation[3];
    uint32_t mesh_count;
    uint32_t material_count;
    uint32_t shape_count;
    /* 0 unless flags has CMDL_FLAG_SKELETON. */
    uint32_t bone_count;
    cmdl_scaling_rule scaling_rule;

    const unsigned char *buffer;
    size_t size;
    uint64_t object;
    uint64_t bones; /* the bone dictionary */
} cmdl_model;

/*
 * Opens model `index` (in dictionary order, as bcres_list lists them) of a
 * CGFX container already read into memory, and validates all of its geometry:
 * every list, vertex buffer, attribute and index buffer is checked to lie
 * inside the buffer, and every index to address an existing vertex. A skeleton
 * is validated the same way, and every submesh bone table entry must name an
 * existing bone. The
 * geometry and bone getters below cannot fail for valid indexes afterwards.
 * Material data is validated separately by cmdl_get_material. `model` and
 * everything obtained from it refer into `buffer`, which must outlive them.
 * Returns ROM3DS_INVALID_FORMAT for malformed or truncated input.
 */
rom3ds_result cmdl_open(const void *buffer, size_t size, uint32_t index,
                        cmdl_model *model);

rom3ds_result cmdl_get_mesh(const cmdl_model *model, uint32_t index, cmdl_mesh *mesh);
rom3ds_result cmdl_get_shape(const cmdl_model *model, uint32_t index, cmdl_shape *shape);
rom3ds_result cmdl_get_vertex_buffer(const cmdl_model *model, uint32_t shape,
                                     uint32_t index, cmdl_vertex_buffer *buffer);
rom3ds_result cmdl_get_submesh(const cmdl_model *model, uint32_t shape,
                               uint32_t index, cmdl_submesh *submesh);
rom3ds_result cmdl_get_index_buffer(const cmdl_model *model, uint32_t shape,
                                    uint32_t submesh, uint32_t index,
                                    cmdl_index_buffer *buffer);

/* Texture wrap modes, as the PICA200 encodes them. */
typedef enum {
    CMDL_WRAP_CLAMP_TO_EDGE = 0,
    CMDL_WRAP_CLAMP_TO_BORDER = 1,
    CMDL_WRAP_REPEAT = 2,
    CMDL_WRAP_MIRRORED_REPEAT = 3
} cmdl_wrap;

typedef struct {
    /* Name of the texture, as listed by the container's texture dictionary. */
    const char *texture_name;
    cmdl_wrap wrap_u;
    cmdl_wrap wrap_v;
    int mag_linear;
    int min_linear;
} cmdl_texture_mapper;

#define CMDL_MAPPER_COUNT 3

typedef struct {
    const char *name;
    float diffuse[4]; /* RGBA, 0 to 1 */
    /* 0 front faces, 1 back faces, 2 always, 3 never: the faces culled. */
    uint32_t face_culling;
    uint32_t translucency_kind;
    /* The raw color operation and blend function register values. */
    uint32_t color_operation;
    uint32_t blend_function;
    /* Each mapper uses the corresponding texture coordinate descriptor. */
    int mapper_used[CMDL_MAPPER_COUNT];
    cmdl_texture_mapper mappers[CMDL_MAPPER_COUNT];
    uint32_t coord_source[CMDL_MAPPER_COUNT];
    uint32_t coord_mapping[CMDL_MAPPER_COUNT];
    float coord_transform[CMDL_MAPPER_COUNT][12]; /* row-major 3x4 */
} cmdl_material;

/*
 * Reads material `index` (below material_count; the same order as the
 * material dictionary, and as cmdl_mesh.material_index). Returns
 * ROM3DS_INVALID_FORMAT for malformed data.
 */
rom3ds_result cmdl_get_material(const cmdl_model *model, uint32_t index,
                                cmdl_material *material);

rom3ds_result cmdl_get_bone(const cmdl_model *model, uint32_t index, cmdl_bone *bone);

/*
 * Returns entry `index` (below bone_count) of a submesh's bone table, a bone
 * index when the model has a skeleton. CMDL_BONE_INDEX vertex values index
 * this table, not the skeleton.
 */
uint32_t cmdl_submesh_bone(const cmdl_submesh *submesh, uint32_t index);

/* Returns index `index` (below count) of an index buffer. */
uint32_t cmdl_index(const cmdl_index_buffer *buffer, uint32_t index);

/*
 * Decodes `attribute` of vertex `vertex` into out[0..3] (unused components
 * are 0). Returns 0 if the vertex does not exist.
 */
int cmdl_read_attribute(const cmdl_vertex_buffer *buffer, const cmdl_attribute *attribute,
                        uint32_t vertex, float out[4]);

#ifdef __cplusplus
}
#endif

#endif
