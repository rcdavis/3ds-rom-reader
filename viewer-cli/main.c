#include "3dsarc.h"
#include "3dsbcres.h"
#include "3dsbcstm.h"
#include "3dscfnt.h"
#include "3dscanm.h"
#include "3dscmdl.h"
#include "3dspose.h"
#include "3dscsar.h"
#include "3dssmdh.h"
#include "3dsmsbt.h"
#include "3dsbctex.h"
#include "3dsrom.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#define ERROR_LOG "3dsrom-viewer-error.log"
#define USAGE "Usage: %s [--textures | --texture-info | --models | --sounds | --sound-info | --messages | --sound-archives | --fonts | --icons | --cgfx-textures | --mesh-info | --anim-info | --pose-info | --bcres-info [archive-path]] <unencrypted.3ds>\n       %s --export-gltf <unencrypted.3ds> <bcres-path> <output.glb> [animation [frame]]\n"
#define MAX_TEXTURE_SIZE (UINT64_C(256) << 20)
#define MAX_CONTAINER_SIZE (UINT64_C(256) << 20)
#define MAX_ARCHIVE_DEPTH 8

/* Returns 1 if both paths name the same file, 0 if not or one is missing, -1 on error. */
static int same_file(const char *path, const char *other)
{
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION input_info, log_info;
    HANDLE input, log;
    int same;

    input = CreateFileA(path, FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_EXISTING, 0, NULL);
    if (input == INVALID_HANDLE_VALUE) return 0;
    log = CreateFileA(other, FILE_READ_ATTRIBUTES,
                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING, 0, NULL);
    if (log == INVALID_HANDLE_VALUE) {
        CloseHandle(input);
        return 0;
    }
    if (!GetFileInformationByHandle(input, &input_info) ||
        !GetFileInformationByHandle(log, &log_info)) {
        CloseHandle(input);
        CloseHandle(log);
        return -1;
    }
    same = input_info.dwVolumeSerialNumber == log_info.dwVolumeSerialNumber &&
           input_info.nFileIndexHigh == log_info.nFileIndexHigh &&
           input_info.nFileIndexLow == log_info.nFileIndexLow;
    CloseHandle(input);
    CloseHandle(log);
    return same;
#else
    struct stat input_info, log_info;
    if (stat(path, &input_info) != 0 || stat(other, &log_info) != 0)
        return 0;
    return input_info.st_dev == log_info.st_dev && input_info.st_ino == log_info.st_ino;
#endif
}

static int log_is_input(const char *path)
{
    return same_file(path, ERROR_LOG);
}

static void report_error(FILE *log, const char *format, ...)
{
    va_list args, copy;
    int failed;

    va_start(args, format);
    va_copy(copy, args);
    vfprintf(stderr, format, args);
    failed = vfprintf(log, format, copy) < 0;
    va_end(copy);
    va_end(args);
    if (failed || fflush(log) == EOF)
        fprintf(stderr, "Cannot write to %s: %s\n", ERROR_LOG, strerror(errno));
}

struct directory {
    rom3ds_directory id;
    char *path;
};

struct listing {
    struct directory *directories;
    size_t count;
    size_t capacity;
    const char *path;
    rom3ds_result error;
    int textures_only;
    int texture_info;
    int sounds_only;
    int sound_info;
    int models;
    int bcres_info;
    int messages;
    int csar;
    int fonts;
    int icons;
    int cgfx_textures;
    int mesh_info;
    int anim_info;
    int pose_info;
    int export_gltf;
    const char *export_path;
    const char *export_animation;
    float export_frame;
    int exported;
    const char *filter;
    int matched;
    rom3ds *rom;
    FILE *log;
    unsigned long failures;
};

static int has_extension(const char *name, const char *expected)
{
    const char *extension = strrchr(name, '.');
    if (!extension) return 0;
    while (*extension && *expected) {
        unsigned char c = (unsigned char)*extension++;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
        if (c != (unsigned char)*expected++) return 0;
    }
    return *extension == '\0' && *expected == '\0';
}

static int is_texture(const char *name)
{
    return has_extension(name, ".bctex");
}

static int is_sound(const char *name)
{
    return has_extension(name, ".bcstm");
}

static void print_name(const char *name)
{
    for (; *name; ++name)
        putchar((unsigned char)*name < 0x20 || *name == 0x7f ? '?' : *name);
}

/* Returns nonzero only for errors that must stop the listing. */
static int print_texture(struct listing *listing, const rom3ds_entry *entry,
                         const char *path)
{
    unsigned char *buffer;
    bctex_info info;
    rom3ds_result result;

    if (entry->size > MAX_TEXTURE_SIZE) {
        report_error(listing->log, "%s: texture is too large\n", path);
        ++listing->failures;
        return 0;
    }
    buffer = malloc(entry->size ? (size_t)entry->size : 1);
    if (!buffer) {
        listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    result = rom3ds_read(listing->rom, entry, 0, buffer, (size_t)entry->size);
    if (result == ROM3DS_OK) result = bctex_parse(buffer, (size_t)entry->size, &info);
    if (result != ROM3DS_OK) {
        if (result == ROM3DS_INVALID_FORMAT) {
            report_error(listing->log, "%s: %s\n", path, rom3ds_error_string(result));
            ++listing->failures;
            free(buffer);
            return 0;
        }
        listing->error = result;
        free(buffer);
        return 1;
    }
    printf("%s %ux%u %s mips=%u name=", path, info.width, info.height,
           bctex_format_name(info.format), info.mip_levels);
    print_name(info.name);
    if (putchar('\n') == EOF) listing->error = ROM3DS_IO_ERROR;
    free(buffer);
    return listing->error != ROM3DS_OK;
}

/* Returns nonzero only for errors that must stop the listing. */
static int print_sound(struct listing *listing, const rom3ds_entry *entry,
                       const char *path)
{
    unsigned char *buffer;
    bcstm_info info;
    rom3ds_result result;

    if (entry->size > MAX_CONTAINER_SIZE) {
        report_error(listing->log, "%s: sound is too large\n", path);
        ++listing->failures;
        return 0;
    }
    buffer = malloc(entry->size ? (size_t)entry->size : 1);
    if (!buffer) {
        listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    result = rom3ds_read(listing->rom, entry, 0, buffer, (size_t)entry->size);
    if (result == ROM3DS_OK) result = bcstm_parse(buffer, (size_t)entry->size, &info);
    free(buffer);
    if (result == ROM3DS_INVALID_FORMAT) {
        report_error(listing->log, "%s: %s\n", path, rom3ds_error_string(result));
        ++listing->failures;
        return 0;
    }
    if (result != ROM3DS_OK) {
        listing->error = result;
        return 1;
    }
    if (printf("%s %s %uHz channels=%u frames=%u loop=%s\n", path,
               bcstm_encoding_name(info.encoding), info.sample_rate,
               info.channels, info.sample_count, info.loops ? "yes" : "no") < 0)
        listing->error = ROM3DS_IO_ERROR;
    return listing->error != ROM3DS_OK;
}

/* True if `a` is `b` or lies inside it ("b!x", "b/x"). */
static int inside(const char *a, const char *b)
{
    size_t n = strlen(b);
    return strncmp(a, b, n) == 0 && (a[n] == '\0' || a[n] == '!' || a[n] == '/');
}

/* Whether `label` can lead to, or contain, the requested bcres. */
static int wanted(const struct listing *listing, const char *label)
{
    if (listing->exported) return 0;
    return !listing->filter || inside(label, listing->filter) ||
           inside(listing->filter, label);
}

struct object_print {
    struct listing *listing;
    bcres_type type;
};

static int print_object(const char *name, void *user)
{
    const struct object_print *print = user;
    printf("  %s ", bcres_type_name(print->type));
    print_name(name);
    if (putchar('\n') == EOF) print->listing->error = ROM3DS_IO_ERROR;
    return print->listing->error != ROM3DS_OK;
}

/*
 * Without a requested path, prints the object counts of a bcres on one line.
 * With one, prints its label and then every object by type and name.
 */
static rom3ds_result describe_bcres(struct listing *listing, const char *label,
                                    const unsigned char *buffer, size_t size)
{
    bcres_info info;
    struct object_print print;
    rom3ds_result result = bcres_parse(buffer, size, &info);
    int type;

    if (result != ROM3DS_OK || (listing->filter && !inside(label, listing->filter)))
        return result;
    listing->matched = 1;
    printf("%s", label);
    for (type = 0; type < BCRES_TYPE_COUNT && !listing->filter; ++type)
        if (info.counts[type]) printf(" %s=%u", bcres_type_name((bcres_type)type),
                                      info.counts[type]);
    if (putchar('\n') == EOF) listing->error = ROM3DS_IO_ERROR;
    print.listing = listing;
    for (type = 0; listing->filter && result == ROM3DS_OK &&
                   listing->error == ROM3DS_OK && type < BCRES_TYPE_COUNT; ++type) {
        print.type = (bcres_type)type;
        if (info.counts[type])
            result = bcres_list(buffer, size, print.type, print_object, &print);
    }
    return result;
}

static const char *usage_name(uint32_t usage)
{
    static const char *const names[] = {
        "position", "normal", "tangent", "color", "texcoord0", "texcoord1",
        "texcoord2", "bone-index", "bone-weight"
    };
    return usage < sizeof names / sizeof *names ? names[usage] : "user";
}

static const char *format_name(cmdl_format format)
{
    static const char *const names[] = {"byte", "ubyte", "short", "ushort", "float"};
    return names[format];
}

static const char *skinning_name(cmdl_skinning skinning)
{
    static const char *const names[] = {"none", "rigid", "smooth"};
    return names[skinning];
}

/* Prints every mesh, shape, vertex buffer and submesh of an opened model. */
static void print_model_details(const cmdl_model *model)
{
    uint32_t i, j, k;
    cmdl_mesh mesh;
    cmdl_shape shape;
    cmdl_vertex_buffer vb;
    cmdl_submesh submesh;
    cmdl_bone bone;

    for (i = 0; i < model->bone_count; ++i) {
        if (cmdl_get_bone(model, i, &bone) != ROM3DS_OK) continue;
        printf("  bone %u ", i);
        print_name(bone.name);
        printf(" parent=%d translation=(%g, %g, %g) rotation=(%g, %g, %g) scale=(%g, %g, %g)\n",
               bone.parent, bone.translation[0], bone.translation[1], bone.translation[2],
               bone.rotation[0], bone.rotation[1], bone.rotation[2],
               bone.scale[0], bone.scale[1], bone.scale[2]);
    }
    for (i = 0; i < model->mesh_count; ++i) {
        if (cmdl_get_mesh(model, i, &mesh) != ROM3DS_OK) continue;
        printf("  mesh ");
        print_name(mesh.name);
        printf(" shape=%u material=", mesh.shape_index);
        print_name(mesh.material_name);
        printf(" visible=%d priority=%u\n", mesh.visible, mesh.render_priority);
    }
    for (i = 0; i < model->shape_count; ++i) {
        if (cmdl_get_shape(model, i, &shape) != ROM3DS_OK) continue;
        printf("  shape %u offset=(%g, %g, %g) vertices=%u\n", i,
               shape.position_offset[0], shape.position_offset[1],
               shape.position_offset[2], shape.vertex_count);
        for (j = 0; j < shape.vertex_buffer_count; ++j) {
            if (cmdl_get_vertex_buffer(model, i, j, &vb) != ROM3DS_OK) continue;
            if (vb.fixed)
                printf("    fixed %s", usage_name(vb.attributes[0].usage));
            else
                printf("    vertex-buffer stride=%u", vb.stride);
            for (k = 0; k < vb.attribute_count; ++k)
                if (!vb.fixed)
                    printf(" %s:%s*%u@%u", usage_name(vb.attributes[k].usage),
                           format_name(vb.attributes[k].format),
                           vb.attributes[k].elements, vb.attributes[k].offset);
            for (k = 0; vb.fixed && k < vb.attributes[0].elements; ++k)
                printf(" %g", vb.fixed_value[k]);
            putchar('\n');
        }
        for (j = 0; j < shape.submesh_count; ++j) {
            uint32_t indices = 0;
            if (cmdl_get_submesh(model, i, j, &submesh) != ROM3DS_OK) continue;
            for (k = 0; k < submesh.index_buffer_count; ++k) {
                cmdl_index_buffer ib;
                if (cmdl_get_index_buffer(model, i, j, k, &ib) == ROM3DS_OK)
                    indices += ib.count;
            }
            printf("    submesh %u skinning=%s bones=%u triangles=%u\n", j,
                   skinning_name(submesh.skinning), submesh.bone_count, indices / 3);
        }
    }
}

/*
 * Without a requested path, prints a one-line summary of every model of a
 * bcres. With one, prints the geometry of its models too.
 */
static rom3ds_result describe_meshes(struct listing *listing, const char *label,
                                     const unsigned char *buffer, size_t size)
{
    bcres_info info;
    rom3ds_result result = bcres_parse(buffer, size, &info);
    uint32_t i, s, j, k;

    if (result != ROM3DS_OK || (listing->filter && !inside(label, listing->filter)))
        return result;
    listing->matched = 1;
    for (i = 0; i < info.counts[BCRES_MODELS] && listing->error == ROM3DS_OK; ++i) {
        cmdl_model model;
        cmdl_shape shape;
        cmdl_submesh submesh;
        uint64_t vertices = 0, triangles = 0;

        result = cmdl_open(buffer, size, i, &model);
        if (result != ROM3DS_OK) return result;
        for (s = 0; s < model.shape_count; ++s) {
            if (cmdl_get_shape(&model, s, &shape) != ROM3DS_OK) continue;
            vertices += shape.vertex_count;
            for (j = 0; j < shape.submesh_count; ++j) {
                if (cmdl_get_submesh(&model, s, j, &submesh) != ROM3DS_OK) continue;
                for (k = 0; k < submesh.index_buffer_count; ++k) {
                    cmdl_index_buffer ib;
                    if (cmdl_get_index_buffer(&model, s, j, k, &ib) == ROM3DS_OK)
                        triangles += ib.count / 3;
                }
            }
        }
        printf("%s#%u ", label, i);
        print_name(model.name);
        printf(" meshes=%u shapes=%u materials=%u bones=%u vertices=%lu triangles=%lu\n",
               model.mesh_count, model.shape_count, model.material_count, model.bone_count,
               (unsigned long)vertices, (unsigned long)triangles);
        if (listing->filter) print_model_details(&model);
        if (ferror(stdout)) listing->error = ROM3DS_IO_ERROR;
    }
    return ROM3DS_OK;
}

static const char *primitive_name(canm_primitive primitive)
{
    static const char *const names[] = {"float", "integer", "boolean", "vector2d",
                                        "vector3d", "transform", "rgba", "texture",
                                        "quat-transform", "mtx-transform"};
    return names[primitive];
}

static void print_curve(const canm_curve *curve)
{
    if (curve->kind == CANM_CURVE_ABSENT) {
        printf(" -");
    } else if (curve->kind == CANM_CURVE_CONSTANT) {
        printf(" %g", curve->value);
    } else {
        printf(" keys=%u", curve->key_count);
    }
}

/* Prints each element of an opened animation with its curves. */
static void print_animation_details(const canm_animation *anim)
{
    uint32_t i, slot;
    canm_element element;

    for (i = 0; i < anim->element_count; ++i) {
        if (canm_get_element(anim, i, &element) != ROM3DS_OK) continue;
        printf("  element ");
        print_name(element.name);
        printf(" %s", primitive_name(element.primitive));
        if (element.primitive == CANM_BOOLEAN) {
            canm_boolean_track track;
            if (canm_get_boolean(anim, i, &track) == ROM3DS_OK)
                printf(" frames=%u", track.count);
        } else if (element.primitive == CANM_QUAT_TRANSFORM) {
            canm_quat_transform q;
            if (canm_get_quat_transform(anim, i, &q) == ROM3DS_OK)
                printf(" rotation=%u translation=%u scale=%u", q.rotation.count,
                       q.translation.count, q.scale.count);
        } else {
            for (slot = 0; slot < canm_curve_count(element.primitive); ++slot) {
                canm_curve curve;
                if (canm_get_curve(anim, i, slot, &curve) == ROM3DS_OK)
                    print_curve(&curve);
            }
        }
        printf("\n");
    }
}

/*
 * Prints the animations of a CGFX container. With a path filter, prints each
 * animation's elements too.
 */
static rom3ds_result describe_animations(struct listing *listing, const char *label,
                                         const unsigned char *buffer, size_t size)
{
    bcres_info info;
    rom3ds_result result = bcres_parse(buffer, size, &info);
    bcres_type type;
    uint32_t i;

    if (result != ROM3DS_OK || (listing->filter && !inside(label, listing->filter)))
        return result;
    listing->matched = 1;
    for (type = BCRES_SKELETAL_ANIMATIONS; type <= BCRES_FOG_ANIMATIONS; ++type) {
        for (i = 0; i < info.counts[type] && listing->error == ROM3DS_OK; ++i) {
            canm_animation anim;
            result = canm_open(buffer, size, type, i, &anim);
            if (result != ROM3DS_OK) return result;
            printf("%s#%u:%u ", label, (unsigned)type, i);
            print_name(anim.name);
            printf(" %s frames=%g loop=%u elements=%u\n", anim.target,
                   anim.frame_count, anim.loop_mode, anim.element_count);
            if (listing->filter) print_animation_details(&anim);
            if (ferror(stdout)) listing->error = ROM3DS_IO_ERROR;
        }
    }
    return ROM3DS_OK;
}

/* Counts the skeletal animations of a container with an element for some bone. */
static uint32_t count_animating(const unsigned char *buffer, size_t size, uint32_t animations,
                                const cmdl_model *model)
{
    uint32_t a, e, b, count = 0;

    for (a = 0; a < animations; ++a) {
        canm_animation anim;
        int found = 0;
        if (canm_open(buffer, size, BCRES_SKELETAL_ANIMATIONS, a, &anim) != ROM3DS_OK)
            continue;
        for (e = 0; e < anim.element_count && !found; ++e) {
            canm_element element;
            if (canm_get_element(&anim, e, &element) != ROM3DS_OK) continue;
            for (b = 0; b < model->bone_count && !found; ++b) {
                cmdl_bone bone;
                found = cmdl_get_bone(model, b, &bone) == ROM3DS_OK &&
                        strcmp(bone.name, element.name) == 0;
            }
        }
        count += (uint32_t)found;
    }
    return count;
}

/*
 * Prints the posable models of a CGFX container. With a path filter, prints
 * each bone's bind-pose world position too.
 */
static rom3ds_result describe_poses(struct listing *listing, const char *label,
                                    const unsigned char *buffer, size_t size)
{
    bcres_info info;
    rom3ds_result result = bcres_parse(buffer, size, &info);
    uint32_t i, b;

    if (result != ROM3DS_OK || (listing->filter && !inside(label, listing->filter)))
        return result;
    listing->matched = 1;
    for (i = 0; i < info.counts[BCRES_MODELS] && listing->error == ROM3DS_OK; ++i) {
        cmdl_model model;
        float (*world)[12];

        result = cmdl_open(buffer, size, i, &model);
        if (result != ROM3DS_OK) return result;
        if (!model.bone_count) continue;
        world = malloc((size_t)model.bone_count * sizeof *world);
        if (!world) {
            listing->error = ROM3DS_OUT_OF_MEMORY;
            return ROM3DS_OUT_OF_MEMORY;
        }
        result = pose_evaluate(&model, NULL, 0.0f, world, NULL);
        if (result == ROM3DS_OK) {
            printf("%s#%u ", label, i);
            print_name(model.name);
            printf(" bones=%u animations=%u animating=%u\n", model.bone_count,
                   info.counts[BCRES_SKELETAL_ANIMATIONS],
                   count_animating(buffer, size, info.counts[BCRES_SKELETAL_ANIMATIONS],
                                   &model));
            for (b = 0; listing->filter && b < model.bone_count; ++b) {
                cmdl_bone bone;
                if (cmdl_get_bone(&model, b, &bone) != ROM3DS_OK) continue;
                printf("  bone ");
                print_name(bone.name);
                printf(" parent=%d world=(%g, %g, %g)\n", bone.parent, world[b][3],
                       world[b][7], world[b][11]);
            }
            if (ferror(stdout)) listing->error = ROM3DS_IO_ERROR;
        }
        free(world);
        if (result != ROM3DS_OK) return result;
    }
    return ROM3DS_OK;
}

/* Prints every texture embedded in a CGFX container (.bcres or .bin). */
struct membuf {
    unsigned char *data;
    size_t size, capacity;
    int failed;
};

static void membuf_add(struct membuf *b, const void *data, size_t length)
{
    if (b->failed) return;
    if (length > SIZE_MAX / 2 - b->size) {
        b->failed = 1;
        return;
    }
    if (b->size + length > b->capacity) {
        size_t capacity = b->capacity ? b->capacity : 4096;
        unsigned char *grown;
        while (capacity < b->size + length) capacity *= 2;
        grown = realloc(b->data, capacity);
        if (!grown) {
            b->failed = 1;
            return;
        }
        b->data = grown;
        b->capacity = capacity;
    }
    memcpy(b->data + b->size, data, length);
    b->size += length;
}

static void membuf_printf(struct membuf *b, const char *format, ...)
{
    char text[512];
    va_list args;
    int n;

    va_start(args, format);
    n = vsnprintf(text, sizeof text, format, args);
    va_end(args);
    if (n < 0 || (size_t)n >= sizeof text) b->failed = 1;
    else membuf_add(b, text, (size_t)n);
}

/* Adds `text` as the contents of a JSON string, replacing what would need escaping. */
static void membuf_add_name(struct membuf *b, const char *text)
{
    for (; *text; ++text) {
        char c = (unsigned char)*text < 0x20 || (unsigned char)*text >= 0x7f ||
                 *text == '"' || *text == '\\' ? '_' : *text;
        membuf_add(b, &c, 1);
    }
}

static void put_le32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void add_float(struct membuf *b, float value)
{
    unsigned char bytes[4];
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    put_le32(bytes, bits);
    membuf_add(b, bytes, sizeof bytes);
}

/* Appends a float3 accessor over vertex data already added to `bin` at `offset`. */
static void add_vec3_accessor(struct membuf *accessors, struct membuf *views, unsigned *view_count,
                              size_t offset, uint32_t count, int with_bounds,
                              const float min[3], const float max[3])
{
    membuf_printf(views, "%s{\"buffer\":0,\"byteOffset\":%lu,\"byteLength\":%lu,\"target\":34962}",
                  *view_count ? "," : "", (unsigned long)offset, (unsigned long)count * 12);
    membuf_printf(accessors, "%s{\"bufferView\":%u,\"componentType\":5126,\"count\":%lu,"
                  "\"type\":\"VEC3\"", *view_count ? "," : "", *view_count,
                  (unsigned long)count);
    if (with_bounds)
        membuf_printf(accessors, ",\"min\":[%.9g,%.9g,%.9g],\"max\":[%.9g,%.9g,%.9g]",
                      min[0], min[1], min[2], max[0], max[1], max[2]);
    membuf_add(accessors, "}", 1);
    ++*view_count;
}

/*
 * Writes the visible meshes of every model of a CGFX container to one binary
 * glTF (.glb) file, posed at a frame of the named skeletal animation (or in the
 * bind pose). The geometry is baked: no skeleton or animation is written, and
 * model transforms, materials and texture coordinates are not either.
 */
static rom3ds_result export_gltf(struct listing *listing, const char *label,
                                 const unsigned char *buffer, size_t size)
{
    static float no_skin[1][12];
    struct membuf bin = {0}, json = {0}, accessors = {0}, views = {0}, meshes = {0},
                  nodes = {0}, scene = {0};
    unsigned view_count = 0, primitives = 0;
    bcres_info info;
    canm_animation anim;
    int have_anim = 0;
    FILE *f;
    rom3ds_result result = bcres_parse(buffer, size, &info);
    uint32_t i, m, j, a;

    if (result != ROM3DS_OK || !info.counts[BCRES_MODELS] ||
        (listing->filter && !inside(label, listing->filter)))
        return result;
    listing->matched = 1;
    listing->exported = 1;
    if (listing->export_animation) {
        for (a = 0; a < info.counts[BCRES_SKELETAL_ANIMATIONS] && !have_anim; ++a) {
            have_anim = canm_open(buffer, size, BCRES_SKELETAL_ANIMATIONS, a, &anim) ==
                            ROM3DS_OK &&
                        strcmp(anim.name, listing->export_animation) == 0;
        }
        if (!have_anim) {
            report_error(listing->log, "%s: no skeletal animation named %s\n", label,
                         listing->export_animation);
            ++listing->failures;
            return ROM3DS_OK;
        }
    }

    for (i = 0; i < info.counts[BCRES_MODELS] && result == ROM3DS_OK; ++i) {
        cmdl_model model;
        float (*skin)[12] = no_skin;
        float (*world)[12] = NULL;

        result = cmdl_open(buffer, size, i, &model);
        if (result != ROM3DS_OK) break;
        if (model.bone_count) {
            world = malloc((size_t)model.bone_count * 2 * sizeof *world);
            if (!world) {
                result = ROM3DS_OUT_OF_MEMORY;
                break;
            }
            skin = world + model.bone_count;
            result = pose_evaluate(&model, have_anim ? &anim : NULL, listing->export_frame,
                                   world, skin);
        }
        for (m = 0; m < model.mesh_count && result == ROM3DS_OK; ++m) {
            cmdl_mesh mesh;
            cmdl_shape shape;
            float (*positions)[3], (*normals)[3];

            if (cmdl_get_mesh(&model, m, &mesh) != ROM3DS_OK || !mesh.visible ||
                cmdl_get_shape(&model, mesh.shape_index, &shape) != ROM3DS_OK ||
                !shape.vertex_count)
                continue;
            positions = malloc(((size_t)shape.vertex_count + 1) * 2 * sizeof *positions);
            if (!positions) {
                result = ROM3DS_OUT_OF_MEMORY;
                break;
            }
            normals = positions + shape.vertex_count + 1;
            for (j = 0; j < shape.submesh_count && result == ROM3DS_OK; ++j) {
                cmdl_submesh submesh;
                uint64_t index_count = 0;
                float min[3] = {0, 0, 0}, max[3] = {0, 0, 0};
                size_t position_offset, normal_offset, index_offset;
                uint32_t k, v;
                int c;

                result = pose_skin_shape(&model, mesh.shape_index, j, (const float (*)[12])skin,
                                         positions, normals, NULL);
                if (result != ROM3DS_OK || cmdl_get_submesh(&model, mesh.shape_index, j,
                                                            &submesh) != ROM3DS_OK)
                    break;
                for (k = 0; k < submesh.index_buffer_count; ++k) {
                    cmdl_index_buffer indices;
                    if (cmdl_get_index_buffer(&model, mesh.shape_index, j, k, &indices) ==
                        ROM3DS_OK)
                        index_count += indices.count / 3 * 3;
                }
                if (!index_count || index_count > UINT32_MAX / 4) continue;

                for (v = 0; v < shape.vertex_count; ++v) {
                    for (c = 0; c < 3; ++c) {
                        if (positions[v][c] - positions[v][c] != 0.0f) positions[v][c] = 0.0f;
                        if (normals[v][c] - normals[v][c] != 0.0f) normals[v][c] = 0.0f;
                        if (v == 0 || positions[v][c] < min[c]) min[c] = positions[v][c];
                        if (v == 0 || positions[v][c] > max[c]) max[c] = positions[v][c];
                    }
                }
                position_offset = bin.size;
                for (v = 0; v < shape.vertex_count; ++v)
                    for (c = 0; c < 3; ++c) add_float(&bin, positions[v][c]);
                normal_offset = bin.size;
                for (v = 0; v < shape.vertex_count; ++v)
                    for (c = 0; c < 3; ++c) add_float(&bin, normals[v][c]);
                index_offset = bin.size;
                for (k = 0; k < submesh.index_buffer_count; ++k) {
                    cmdl_index_buffer indices;
                    uint32_t t;
                    unsigned char bytes[4];
                    if (cmdl_get_index_buffer(&model, mesh.shape_index, j, k, &indices) !=
                        ROM3DS_OK)
                        continue;
                    for (t = 0; t < indices.count / 3 * 3; ++t) {
                        put_le32(bytes, cmdl_index(&indices, t));
                        membuf_add(&bin, bytes, sizeof bytes);
                    }
                }

                add_vec3_accessor(&accessors, &views, &view_count, position_offset,
                                  shape.vertex_count, 1, min, max);
                add_vec3_accessor(&accessors, &views, &view_count, normal_offset,
                                  shape.vertex_count, 0, NULL, NULL);
                membuf_printf(&views, ",{\"buffer\":0,\"byteOffset\":%lu,\"byteLength\":%lu,"
                              "\"target\":34963}", (unsigned long)index_offset,
                              (unsigned long)index_count * 4);
                membuf_printf(&accessors, ",{\"bufferView\":%u,\"componentType\":5125,"
                              "\"count\":%lu,\"type\":\"SCALAR\"}", view_count,
                              (unsigned long)index_count);
                ++view_count;

                membuf_printf(&meshes, "%s{\"name\":\"", primitives ? "," : "");
                membuf_add_name(&meshes, model.name);
                membuf_add(&meshes, "_", 1);
                membuf_add_name(&meshes, mesh.name);
                membuf_printf(&meshes, "_%u\",\"primitives\":[{\"attributes\":{\"POSITION\":%u,"
                              "\"NORMAL\":%u},\"indices\":%u,\"mode\":4}]}", j,
                              view_count - 3, view_count - 2, view_count - 1);
                membuf_printf(&nodes, "%s{\"mesh\":%u}", primitives ? "," : "", primitives);
                membuf_printf(&scene, "%s%u", primitives ? "," : "", primitives);
                ++primitives;
            }
            free(positions);
        }
        free(world);
    }

    if (result == ROM3DS_OK && !primitives) {
        report_error(listing->log, "%s: no visible geometry to export\n", label);
        ++listing->failures;
    } else if (result == ROM3DS_OK && !(bin.failed | accessors.failed | views.failed |
                                        meshes.failed | nodes.failed | scene.failed)) {
        unsigned char header[20], chunk[8];
        size_t json_padding, bin_padding;
        static const unsigned char zeros[4] = {0, 0, 0, 0};

        membuf_printf(&json, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"3ds-rom-reader\"},"
                      "\"scene\":0,\"scenes\":[{\"nodes\":[");
        membuf_add(&json, scene.data, scene.size);
        membuf_printf(&json, "]}],\"nodes\":[");
        membuf_add(&json, nodes.data, nodes.size);
        membuf_printf(&json, "],\"meshes\":[");
        membuf_add(&json, meshes.data, meshes.size);
        membuf_printf(&json, "],\"accessors\":[");
        membuf_add(&json, accessors.data, accessors.size);
        membuf_printf(&json, "],\"bufferViews\":[");
        membuf_add(&json, views.data, views.size);
        membuf_printf(&json, "],\"buffers\":[{\"byteLength\":%lu}]}", (unsigned long)bin.size);
        json_padding = (4 - json.size % 4) % 4;
        bin_padding = (4 - bin.size % 4) % 4;
        if (json.failed || json.size + json_padding + bin.size + bin_padding > UINT32_MAX - 28) {
            result = json.failed ? ROM3DS_OUT_OF_MEMORY : ROM3DS_INVALID_FORMAT;
        } else {
            f = fopen(listing->export_path, "wb");
            if (!f) {
                report_error(listing->log, "%s: %s\n", listing->export_path, strerror(errno));
                ++listing->failures;
            } else {
                memcpy(header, "glTF", 4);
                put_le32(header + 4, 2);
                put_le32(header + 8, (uint32_t)(28 + json.size + json_padding + bin.size +
                                                bin_padding));
                put_le32(header + 12, (uint32_t)(json.size + json_padding));
                memcpy(header + 16, "JSON", 4);
                fwrite(header, 1, sizeof header, f);
                fwrite(json.data, 1, json.size, f);
                while (json_padding--) fputc(' ', f);
                put_le32(chunk, (uint32_t)(bin.size + bin_padding));
                memcpy(chunk + 4, "BIN", 4);
                chunk[7] = 0;
                fwrite(chunk, 1, sizeof chunk, f);
                fwrite(bin.data, 1, bin.size, f);
                fwrite(zeros, 1, bin_padding, f);
                if (ferror(f) | (fclose(f) == EOF)) {
                    report_error(listing->log, "%s: cannot write the file\n",
                                 listing->export_path);
                    ++listing->failures;
                }
            }
        }
    } else if (result == ROM3DS_OK) {
        result = ROM3DS_OUT_OF_MEMORY;
    }
    free(bin.data);
    free(json.data);
    free(accessors.data);
    free(views.data);
    free(meshes.data);
    free(nodes.data);
    free(scene.data);
    if (result != ROM3DS_OK && result != ROM3DS_INVALID_FORMAT) listing->error = result;
    return result;
}

static rom3ds_result print_cgfx_textures(struct listing *listing, const char *label,
                                         const unsigned char *buffer, size_t size)
{
    bcres_info counts;
    bctex_info info;
    uint32_t i;
    rom3ds_result result = bcres_parse(buffer, size, &counts);

    for (i = 0; result == ROM3DS_OK && i < counts.counts[BCRES_TEXTURES] &&
                listing->error == ROM3DS_OK; ++i) {
        result = bctex_parse_index(buffer, size, i, &info);
        if (result != ROM3DS_OK) break;
        printf("%s#%u %ux%u %s mips=%u name=", label, i, info.width, info.height,
               bctex_format_name(info.format), info.mip_levels);
        print_name(info.name);
        if (putchar('\n') == EOF) listing->error = ROM3DS_IO_ERROR;
    }
    return result;
}

static void print_text(const char *text)
{
    for (; *text; ++text) {
        if (*text == '\n') fputs("\\n", stdout);
        else putchar((unsigned char)*text < 0x20 || *text == 0x7f ? '?' : *text);
    }
}

struct message_print {
    struct listing *listing;
    const msbt_info *info;
    const char *label;
};

static int print_message(const char *name, size_t length, uint32_t index, void *user)
{
    const struct message_print *print = user;
    size_t needed;
    char *text;
    rom3ds_result result = msbt_message(print->info, index, NULL, 0, &needed);

    if (result != ROM3DS_OK || needed > SIZE_MAX - 1 ||
        !(text = malloc(needed + 1))) {
        print->listing->error = result == ROM3DS_OK ? ROM3DS_OUT_OF_MEMORY : result;
        return 1;
    }
    msbt_message(print->info, index, text, needed + 1, NULL);
    printf("%s %.*s\t", print->label, (int)length, name);
    print_text(text);
    if (putchar('\n') == EOF) print->listing->error = ROM3DS_IO_ERROR;
    free(text);
    return print->listing->error != ROM3DS_OK;
}

static rom3ds_result print_messages(struct listing *listing, const char *label,
                                    const unsigned char *buffer, size_t size)
{
    msbt_info info;
    struct message_print print;
    rom3ds_result result = msbt_parse(buffer, size, &info);

    print.listing = listing;
    print.info = &info;
    print.label = label;
    return result == ROM3DS_OK ? msbt_labels(&info, print_message, &print) : result;
}

struct csar_count {
    unsigned embedded, external;
};

static int count_csar_file(const csar_file *file, void *user)
{
    struct csar_count *count = user;
    if (file->path) ++count->external;
    else if (file->data) ++count->embedded;
    return 0;
}

static rom3ds_result print_csar(struct listing *listing, const char *label,
                                const unsigned char *buffer, size_t size)
{
    csar_info info;
    struct csar_count count = {0, 0};
    rom3ds_result result = csar_parse(buffer, size, &info);

    if (result == ROM3DS_OK) result = csar_list_files(&info, count_csar_file, &count);
    if (result != ROM3DS_OK) return result;
    printf("%s sounds=%u banks=%u wave-archives=%u sets=%u groups=%u players=%u "
           "files=%u embedded=%u external=%u\n", label, info.sound_count,
           info.bank_count, info.wave_archive_count, info.set_count,
           info.group_count, info.player_count, info.file_count, count.embedded,
           count.external);
    if (ferror(stdout)) listing->error = ROM3DS_IO_ERROR;
    return ROM3DS_OK;
}

static rom3ds_result print_font(struct listing *listing, const char *label,
                                const unsigned char *buffer, size_t size)
{
    cfnt_info info;
    rom3ds_result result = cfnt_parse(buffer, size, &info);

    if (result != ROM3DS_OK) return result;
    if (printf("%s height=%u cell=%ux%u sheets=%u %ux%u %s glyphs=%u\n", label,
               info.height, info.cell_width, info.cell_height, info.sheet_count,
               info.sheet_width, info.sheet_height,
               bctex_format_name(info.sheet_format), info.glyph_count) < 0)
        listing->error = ROM3DS_IO_ERROR;
    return ROM3DS_OK;
}

static rom3ds_result print_icon(struct listing *listing, const char *label,
                                const unsigned char *buffer, size_t size)
{
    smdh_info info;
    rom3ds_result result = smdh_parse(buffer, size, &info);
    const smdh_title *title;

    if (result != ROM3DS_OK) return result;
    title = &info.titles[SMDH_ENGLISH];
    if (printf("%s version=%u region_lock=0x%x \"%s\" by \"%s\"\n", label,
               info.version, info.region_lock, title->short_title,
               title->publisher) < 0)
        listing->error = ROM3DS_IO_ERROR;
    return ROM3DS_OK;
}

struct model_scan {
    struct listing *listing;
    const char *label;
    const unsigned char *base;
    int depth;
};

static void scan_models(struct listing *listing, const char *label,
                        const unsigned char *buffer, size_t size, int depth);

static int print_model(const char *name, void *user)
{
    const struct model_scan *scan = user;
    printf("%s name=", scan->label);
    print_name(name);
    if (putchar('\n') == EOF) scan->listing->error = ROM3DS_IO_ERROR;
    return scan->listing->error != ROM3DS_OK;
}

static int scan_archive_entry(const darc_entry *entry, void *user)
{
    const struct model_scan *scan = user;
    const unsigned char *data = scan->base + entry->offset;
    size_t label_size, length;
    char *label;

    if (entry->is_directory || entry->size < 4 ||
        (memcmp(data, scan->listing->messages ? "MsgS" :
                      scan->listing->csar ? "CSAR" :
                      scan->listing->fonts ? "CFNT" :
                      scan->listing->icons ? "SMDH" : "CGFX", 4) != 0 &&
         memcmp(data, "darc", 4) != 0))
        return 0;
    length = strlen(scan->label);
    label_size = strlen(entry->path);
    if (label_size > SIZE_MAX - length - 2) {
        scan->listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    label = malloc(length + label_size + 2);
    if (!label) {
        scan->listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    memcpy(label, scan->label, length);
    label[length] = scan->depth == 0 ? '!' : '/';
    memcpy(label + length + 1, entry->path, label_size + 1);
    if (wanted(scan->listing, label))
        scan_models(scan->listing, label, data, (size_t)entry->size, scan->depth + 1);
    free(label);
    return scan->listing->error != ROM3DS_OK;
}

/* Lists models of a CGFX file, or of every CGFX inside a DARC archive. */
static void scan_models(struct listing *listing, const char *label,
                        const unsigned char *buffer, size_t size, int depth)
{
    struct model_scan scan;
    rom3ds_result result;

    scan.listing = listing;
    scan.label = label;
    scan.base = buffer;
    scan.depth = depth;
    if (depth > MAX_ARCHIVE_DEPTH) {
        report_error(listing->log, "%s: archives are nested too deeply\n", label);
        ++listing->failures;
        return;
    }
    if (size >= 4 && memcmp(buffer, "darc", 4) == 0) {
        result = darc_list(buffer, size, scan_archive_entry, &scan);
    } else if (listing->mesh_info) {
        result = describe_meshes(listing, label, buffer, size);
    } else if (listing->anim_info) {
        result = describe_animations(listing, label, buffer, size);
    } else if (listing->export_gltf) {
        result = export_gltf(listing, label, buffer, size);
    } else if (listing->pose_info) {
        result = describe_poses(listing, label, buffer, size);
    } else if (listing->cgfx_textures) {
        result = print_cgfx_textures(listing, label, buffer, size);
    } else if (listing->icons) {
        result = size >= 4 && memcmp(buffer, "SMDH", 4) == 0
            ? print_icon(listing, label, buffer, size) : ROM3DS_OK;
    } else if (listing->fonts) {
        result = size >= 4 && memcmp(buffer, "CFNT", 4) == 0
            ? print_font(listing, label, buffer, size) : ROM3DS_OK;
    } else if (listing->csar) {
        result = size >= 4 && memcmp(buffer, "CSAR", 4) == 0
            ? print_csar(listing, label, buffer, size) : ROM3DS_OK;
    } else if (listing->messages) {
        result = size >= 4 && memcmp(buffer, "MsgS", 4) == 0
            ? print_messages(listing, label, buffer, size) : ROM3DS_OK;
    } else if (listing->bcres_info) {
        result = describe_bcres(listing, label, buffer, size);
    } else {
        result = bcres_list_models(buffer, size, print_model, &scan);
    }
    if (result == ROM3DS_INVALID_FORMAT) {
        report_error(listing->log, "%s: %s\n", label, rom3ds_error_string(result));
        ++listing->failures;
    } else if (result != ROM3DS_OK) {
        listing->error = result;
    }
}

/* Returns nonzero only for errors that must stop the listing. */
static int print_models(struct listing *listing, const rom3ds_entry *entry,
                        const char *path)
{
    unsigned char *buffer, *unpacked = NULL;
    size_t size = (size_t)entry->size;
    rom3ds_result result;

    if (!wanted(listing, path)) return 0;
    if (entry->size > MAX_CONTAINER_SIZE) {
        report_error(listing->log, "%s: file is too large\n", path);
        ++listing->failures;
        return 0;
    }
    buffer = malloc(size ? size : 1);
    if (!buffer) {
        listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    result = rom3ds_read(listing->rom, entry, 0, buffer, size);
    if (result == ROM3DS_OK && has_extension(entry->name, ".zrc")) {
        void *out;
        result = lz11_decompress(buffer, size, (size_t)MAX_CONTAINER_SIZE, &out, &size);
        if (result == ROM3DS_OK) unpacked = out;
    }
    if (result == ROM3DS_OK) {
        scan_models(listing, path, unpacked ? unpacked : buffer, size, 0);
    } else if (result == ROM3DS_INVALID_FORMAT) {
        report_error(listing->log, "%s: %s\n", path, rom3ds_error_string(result));
        ++listing->failures;
    } else {
        listing->error = result;
    }
    free(unpacked);
    free(buffer);
    return listing->error != ROM3DS_OK;
}

static int add_directory(struct listing *listing, rom3ds_directory id, char *path)
{
    struct directory *directories;
    size_t i, capacity;

    for (i = 0; i < listing->count; ++i) {
        if (listing->directories[i].id == id) {
            listing->error = ROM3DS_INVALID_FORMAT;
            return 0;
        }
    }
    if (listing->count == listing->capacity) {
        if (listing->capacity > SIZE_MAX / 2 / sizeof(*directories)) {
            listing->error = ROM3DS_OUT_OF_MEMORY;
            return 0;
        }
        capacity = listing->capacity ? listing->capacity * 2 : 16;
        directories = realloc(listing->directories, capacity * sizeof(*directories));
        if (!directories) {
            listing->error = ROM3DS_OUT_OF_MEMORY;
            return 0;
        }
        listing->directories = directories;
        listing->capacity = capacity;
    }
    listing->directories[listing->count].id = id;
    listing->directories[listing->count].path = path;
    ++listing->count;
    return 1;
}

static int list_entry(const rom3ds_entry *entry, void *user)
{
    struct listing *listing = user;
    size_t prefix = strlen(listing->path), name = strlen(entry->name);
    char *path;

    if (prefix > SIZE_MAX - 2 || name > SIZE_MAX - prefix - 2) {
        listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    path = malloc(prefix + name + 2);
    if (!path) {
        listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    memcpy(path, listing->path, prefix);
    path[prefix] = '/';
    memcpy(path + prefix + 1, entry->name, name + 1);
    if (entry->type == ROM3DS_DIRECTORY) {
        if (!add_directory(listing, entry->directory, path)) {
            free(path);
            return 1;
        }
    } else {
        if (listing->models) {
            if ((has_extension(entry->name, ".bcres") ||
                 has_extension(entry->name, ".arc") ||
                 has_extension(entry->name, ".zrc")) &&
                print_models(listing, entry, path)) {
                free(path);
                return 1;
            }
        } else if (listing->texture_info) {
            if (is_texture(entry->name) && print_texture(listing, entry, path)) {
                free(path);
                return 1;
            }
        } else if (listing->sound_info) {
            if (is_sound(entry->name) && print_sound(listing, entry, path)) {
                free(path);
                return 1;
            }
        } else if ((!listing->textures_only && !listing->sounds_only) ||
                   (listing->textures_only && is_texture(entry->name)) ||
                   (listing->sounds_only && is_sound(entry->name))) {
            if (puts(path) == EOF) listing->error = ROM3DS_IO_ERROR;
        }
        free(path);
    }
    return listing->error != ROM3DS_OK;
}
int main(int argc, char **argv)
{
    rom3ds *rom;
    rom3ds_result result;
    struct listing listing = {0};
    FILE *log;
    const char *rom_path = NULL;
    size_t i;
    int status = 0;

    if (argc == 2 && strcmp(argv[1], "--help") != 0 &&
        strcmp(argv[1], "--textures") != 0 &&
        strcmp(argv[1], "--texture-info") != 0 &&
        strcmp(argv[1], "--models") != 0 &&
        strcmp(argv[1], "--sounds") != 0 &&
        strcmp(argv[1], "--sound-info") != 0 &&
        strcmp(argv[1], "--messages") != 0 &&
        strcmp(argv[1], "--sound-archives") != 0 &&
        strcmp(argv[1], "--fonts") != 0 &&
        strcmp(argv[1], "--icons") != 0 &&
        strcmp(argv[1], "--cgfx-textures") != 0 &&
        strcmp(argv[1], "--mesh-info") != 0 &&
        strcmp(argv[1], "--anim-info") != 0 &&
        strcmp(argv[1], "--pose-info") != 0 &&
        strcmp(argv[1], "--export-gltf") != 0 &&
        strcmp(argv[1], "--bcres-info") != 0) {
        rom_path = argv[1];
    } else if (argc == 3 && strcmp(argv[1], "--textures") == 0) {
        listing.textures_only = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--texture-info") == 0) {
        listing.texture_info = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--sounds") == 0) {
        listing.sounds_only = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--sound-info") == 0) {
        listing.sound_info = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--messages") == 0) {
        listing.models = 1;
        listing.messages = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--sound-archives") == 0) {
        listing.models = 1;
        listing.csar = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--cgfx-textures") == 0) {
        listing.models = 1;
        listing.cgfx_textures = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--icons") == 0) {
        listing.models = 1;
        listing.icons = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--fonts") == 0) {
        listing.models = 1;
        listing.fonts = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--models") == 0) {
        listing.models = 1;
        rom_path = argv[2];
    } else if ((argc == 3 || argc == 4) && strcmp(argv[1], "--mesh-info") == 0) {
        listing.models = 1;
        listing.mesh_info = 1;
        rom_path = argv[2];
        if (argc == 4) listing.filter = argv[3];
    } else if ((argc == 3 || argc == 4) && strcmp(argv[1], "--anim-info") == 0) {
        listing.models = 1;
        listing.anim_info = 1;
        rom_path = argv[2];
        if (argc == 4) listing.filter = argv[3];
    } else if ((argc == 3 || argc == 4) && strcmp(argv[1], "--pose-info") == 0) {
        listing.models = 1;
        listing.pose_info = 1;
        rom_path = argv[2];
        if (argc == 4) listing.filter = argv[3];
    } else if (argc >= 5 && argc <= 7 && strcmp(argv[1], "--export-gltf") == 0) {
        listing.models = 1;
        listing.export_gltf = 1;
        rom_path = argv[2];
        listing.filter = argv[3];
        listing.export_path = argv[4];
        if (argc >= 6) listing.export_animation = argv[5];
        if (argc == 7) {
            char *end;
            listing.export_frame = strtof(argv[6], &end);
            if (end == argv[6] || *end || listing.export_frame - listing.export_frame != 0.0f)
                rom_path = NULL;
        }
    } else if ((argc == 3 || argc == 4) && strcmp(argv[1], "--bcres-info") == 0) {
        listing.models = 1;
        listing.bcres_info = 1;
        rom_path = argv[2];
        if (argc == 4) listing.filter = argv[3];
    }
    if (rom_path) {
        int same = log_is_input(rom_path);
        if (same != 0) {
            fprintf(stderr, same > 0
                    ? "Cannot overwrite %s: it is the input image\n"
                    : "Cannot check whether %s is the input image\n", ERROR_LOG);
            return 1;
        }
    }
    log = fopen(ERROR_LOG, "w");
    if (!log) {
        fprintf(stderr, "Cannot open %s: %s\n", ERROR_LOG, strerror(errno));
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        printf(USAGE, argv[0], argv[0]);
        goto done;
    }
    if (!rom_path) {
        report_error(log, USAGE, argv[0], argv[0]);
        status = 1;
        goto done;
    }
    if (listing.export_gltf && (same_file(listing.export_path, rom_path) != 0 ||
                               same_file(listing.export_path, ERROR_LOG) != 0 ||
                               strcmp(listing.export_path, ERROR_LOG) == 0)) {
        report_error(log, "Cannot overwrite %s: it is the input image or the error log\n",
                     listing.export_path);
        status = 1;
        goto done;
    }
    result = rom3ds_open(rom_path, &rom);
    if (result != ROM3DS_OK) {
        report_error(log, "%s: %s\n", rom_path, rom3ds_error_string(result));
        status = 1;
        goto done;
    }
    listing.rom = rom;
    listing.log = log;
    if (!add_directory(&listing, ROM3DS_ROOT, NULL)) {
        result = listing.error;
    } else {
        result = ROM3DS_OK;
        for (i = 0; i < listing.count; ++i) {
            listing.path = listing.directories[i].path ? listing.directories[i].path : "";
            result = rom3ds_list(rom, listing.directories[i].id, list_entry, &listing);
            if (listing.error != ROM3DS_OK) result = listing.error;
            if (result != ROM3DS_OK) break;
        }
    }
    if (result == ROM3DS_OK && fflush(stdout) == EOF) result = ROM3DS_IO_ERROR;
    if (result != ROM3DS_OK) {
        report_error(log, "%s: %s\n", rom_path, rom3ds_error_string(result));
        status = 1;
    }
    if (listing.filter && result == ROM3DS_OK && !listing.matched) {
        report_error(log, "%s: no bcres found at %s\n", rom_path, listing.filter);
        status = 1;
    }
    if (listing.failures) status = 1;
    for (i = 0; i < listing.count; ++i) free(listing.directories[i].path);
    free(listing.directories);
    rom3ds_close(rom);
done:
    if (fclose(log) == EOF) {
        fprintf(stderr, "Cannot close %s: %s\n", ERROR_LOG, strerror(errno));
        status = 1;
    }
    return status;
}
