#include "3dsarc.h"
#include "3dsbcres.h"
#include "3dsbcstm.h"
#include "3dscfnt.h"
#include "3dscanm.h"
#include "3dscmdl.h"
#include "3dspose.h"
#include "3dscsar.h"
#include "3dscwav.h"
#include "3dscwsd.h"
#include "wave_export.h"
#include "3dssmdh.h"
#include "3dsmsbt.h"
#include "3dsmoflex.h"
#include "3dsbctex.h"
#include "3dsrom.h"
#include "video_export.h"

#include <errno.h>
#include <math.h>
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
#define USAGE "Usage: %s [--textures | --texture-info | --models | --sounds | --sound-info | --videos | --video-info | --messages | --sound-archives | --fonts | --icons | --cgfx-textures | --mesh-info | --anim-info | --pose-info | --bcres-info [archive-path]] <unencrypted.3ds>\n       %s --export-gltf <unencrypted.3ds> <bcres-path> <output.glb> [animation]\n       %s --export-texture <unencrypted.3ds> <bcres-path> <output.png> [index [level]]\n       %s --export-video <unencrypted.3ds> <moflex-path> <output.mkv> [stream-id]\n       %s --waves <unencrypted.3ds> [sound-archive-path]\n       %s --export-wave <unencrypted.3ds> <sound-archive-path> <file> <wave> <output.wav>\n       %s --sound-effects <unencrypted.3ds> [sound-archive-path]\n       %s --export-effect <unencrypted.3ds> <sound-archive-path> <sound-index> <output.wav> [duration-ms]\n"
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
    int videos_only;
    int video_info;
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
    int export_texture;
    int export_video;
    int waves;
    int export_wave;
    int effects;
    int export_effect;
    uint32_t effect_index;
    uint32_t effect_duration_ms;
    uint32_t wave_file;
    uint32_t wave_index;
    int video_done;
    int video_stream;
    uint32_t texture_index;
    uint32_t texture_level;
    const char *export_path;
    const char *export_animation;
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

static int is_video(const char *name)
{
    return has_extension(name, ".moflex");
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

struct video_source {
    rom3ds *rom;
    const rom3ds_entry *entry;
};

static rom3ds_result read_video(void *user, uint64_t offset, void *buffer, size_t size)
{
    const struct video_source *source = user;
    return rom3ds_read(source->rom, source->entry, offset, buffer, size);
}

static const char *video_codec_name(const moflex_stream *stream)
{
    if (stream->type == MOFLEX_AUDIO) {
        switch (stream->codec) {
        case 0: return "FastAudio";
        case 1: return "IMA-ADPCM";
        case 2: return "PCM16LE";
        default: return "unknown";
        }
    }
    return stream->codec == 0 ? "Mobiclip" : "unknown";
}

static int print_video(struct listing *listing, const rom3ds_entry *entry, const char *path)
{
    struct video_source source = {listing->rom, entry};
    moflex_reader reader;
    rom3ds_result result = moflex_open(&reader, entry->size, read_video, &source);
    unsigned i;

    if (result == ROM3DS_INVALID_FORMAT) {
        report_error(listing->log, "%s: %s\n", path, rom3ds_error_string(result));
        ++listing->failures;
        return 0;
    }
    if (result != ROM3DS_OK) {
        listing->error = result;
        return 1;
    }
    printf("%s streams=%u\n", path, reader.stream_count);
    for (i = 0; i < 256; ++i) {
        const moflex_stream *s;
        if (!reader.present[i]) continue;
        s = &reader.streams[i];
        if (s->type == MOFLEX_VIDEO || s->type == MOFLEX_VIDEO_STEREO) {
            printf("  #%u video codec=%s(%u) %ux%u fps=%u/%u", i,
                   video_codec_name(s), s->codec, s->width, s->height,
                   s->timebase_den, s->timebase_num);
            if (s->type == MOFLEX_VIDEO_STEREO) printf(" stereo-layout=%u", s->stereo_layout);
            putchar('\n');
        } else if (s->type == MOFLEX_AUDIO) {
            printf("  #%u audio codec=%s(%u) %uHz channels=%u\n",
                   i, video_codec_name(s), s->codec, s->sample_rate, s->channels);
        } else if (s->type == MOFLEX_DATA) {
            printf("  #%u data descriptor=%u\n", i, s->descriptor_type);
        } else {
            printf("  #%u unknown descriptor=%u\n", i, s->descriptor_type);
        }
    }
    if (ferror(stdout)) listing->error = ROM3DS_IO_ERROR;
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
    if (b->failed || !length) return;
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

static float finite_or_zero(float value)
{
    return value - value == 0.0f ? value : 0.0f;
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *data, size_t length)
{
    uint32_t i, k;
    static uint32_t table[256];

    if (!table[1]) {
        for (i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    }
    crc = ~crc;
    while (length--) crc = table[(crc ^ *data++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

static void put_be32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)(n >> 24);
    p[1] = (unsigned char)(n >> 16);
    p[2] = (unsigned char)(n >> 8);
    p[3] = (unsigned char)n;
}

static void png_chunk(struct membuf *out, const char *type, const unsigned char *data,
                      size_t length)
{
    unsigned char word[4];
    uint32_t crc;

    put_be32(word, (uint32_t)length);
    membuf_add(out, word, 4);
    membuf_add(out, type, 4);
    if (length) membuf_add(out, data, length);
    crc = crc32_update(0, (const unsigned char *)type, 4);
    if (length) crc = crc32_update(crc, data, length);
    put_be32(word, crc);
    membuf_add(out, word, 4);
}

/* Encodes RGBA8 pixels as a PNG held in `out`, using stored (uncompressed) deflate blocks. */
static int png_encode(struct membuf *out, uint32_t width, uint32_t height,
                      const unsigned char *rgba)
{
    static const unsigned char signature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    size_t stride = (size_t)width * 4 + 1, raw_size = stride * height, blocks, z_size, pos = 0;
    unsigned char *raw, *z, header[13];
    uint32_t a = 1, b = 0, y;
    size_t i, offset = 2;

    if (height && raw_size / height != stride) return 0;
    blocks = raw_size / 65535 + 1;
    z_size = raw_size + blocks * 5 + 6;
    raw = malloc(raw_size);
    z = malloc(z_size);
    if (!raw || !z) {
        free(raw);
        free(z);
        return 0;
    }
    for (y = 0; y < height; ++y) {
        raw[(size_t)y * stride] = 0;
        memcpy(raw + (size_t)y * stride + 1, rgba + (size_t)y * width * 4, (size_t)width * 4);
    }
    for (i = 0; i < raw_size; ++i) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    z[0] = 0x78;
    z[1] = 0x01;
    while (pos < raw_size || offset == 2) {
        size_t n = raw_size - pos > 65535 ? 65535 : raw_size - pos;
        z[offset++] = pos + n == raw_size;
        z[offset++] = (unsigned char)n;
        z[offset++] = (unsigned char)(n >> 8);
        z[offset++] = (unsigned char)~n;
        z[offset++] = (unsigned char)(~n >> 8);
        memcpy(z + offset, raw + pos, n);
        offset += n;
        pos += n;
        if (!n) break;
    }
    put_be32(z + offset, b << 16 | a);
    offset += 4;

    put_be32(header, width);
    put_be32(header + 4, height);
    header[8] = 8;
    header[9] = 6;
    header[10] = header[11] = header[12] = 0;
    membuf_add(out, signature, 8);
    png_chunk(out, "IHDR", header, 13);
    png_chunk(out, "IDAT", z, offset);
    png_chunk(out, "IEND", NULL, 0);
    free(raw);
    free(z);
    return !out->failed;
}

#define GLTF_FPS 30.0f
#define GLTF_MAX_FRAMES 20000
#define GLTF_MAX_BUFFERS 16

/* The glTF being assembled: the binary chunk plus the JSON arrays, each element
   comma-separated by its own count. */
struct gltf {
    struct membuf bin, accessors, views, meshes, nodes, scene, skins, samplers, channels;
    struct membuf materials, textures, images, tex_samplers;
    unsigned accessor_count, view_count, mesh_count, node_count, scene_count, skin_count,
        channel_count, material_count, texture_count, image_count, tex_sampler_count;
    /* The container being exported, and for each of its textures the glTF image
       made from it (-1 until needed). */
    const unsigned char *buffer;
    size_t size;
    int *image_of;
    uint32_t container_textures;
    struct listing *listing;
    const char *label;
    rom3ds_result error;
};

static int gltf_failed(const struct gltf *g)
{
    return g->bin.failed | g->accessors.failed | g->views.failed | g->meshes.failed |
           g->nodes.failed | g->scene.failed | g->skins.failed | g->samplers.failed |
           g->channels.failed | g->materials.failed | g->textures.failed | g->images.failed |
           g->tex_samplers.failed;
}

static void gltf_free(struct gltf *g)
{
    free(g->bin.data);
    free(g->accessors.data);
    free(g->views.data);
    free(g->meshes.data);
    free(g->nodes.data);
    free(g->scene.data);
    free(g->skins.data);
    free(g->samplers.data);
    free(g->channels.data);
    free(g->materials.data);
    free(g->textures.data);
    free(g->images.data);
    free(g->tex_samplers.data);
    free(g->image_of);
}

/* Pads the binary chunk to a multiple of four bytes, as accessors need. */
static void gltf_align(struct gltf *g)
{
    static const unsigned char zeros[4] = {0, 0, 0, 0};
    membuf_add(&g->bin, zeros, (4 - g->bin.size % 4) % 4);
}

/* Appends `bytes` of data to the binary chunk as its own view; returns the view's index. */
static unsigned gltf_add_view(struct gltf *g, const void *data, size_t bytes, unsigned target)
{
    unsigned index = g->view_count++;

    gltf_align(g);
    membuf_printf(&g->views, "%s{\"buffer\":0,\"byteOffset\":%lu,\"byteLength\":%lu",
                  index ? "," : "", (unsigned long)g->bin.size, (unsigned long)bytes);
    if (target) membuf_printf(&g->views, ",\"target\":%u", target);
    membuf_add(&g->views, "}", 1);
    membuf_add(&g->bin, data, bytes);
    return index;
}

/*
 * Appends `bytes` of data to the binary chunk with its own view and accessor, and
 * returns the accessor's index. `target` is the view's buffer target (or 0),
 * `components` the number of values of `min` and `max` (or 0 for none).
 */
static unsigned gltf_add_accessor(struct gltf *g, const void *data, size_t bytes, unsigned target,
                                  unsigned component_type, uint32_t count, const char *type,
                                  unsigned components, const float *min, const float *max)
{
    unsigned index = g->accessor_count++, c;
    unsigned view = gltf_add_view(g, data, bytes, target);

    membuf_printf(&g->accessors, "%s{\"bufferView\":%u,\"componentType\":%u,\"count\":%lu,"
                  "\"type\":\"%s\"", index ? "," : "", view, component_type,
                  (unsigned long)count, type);
    if (components) {
        membuf_add(&g->accessors, ",\"min\":[", 8);
        for (c = 0; c < components; ++c)
            membuf_printf(&g->accessors, "%s%.9g", c ? "," : "", min[c]);
        membuf_add(&g->accessors, "],\"max\":[", 9);
        for (c = 0; c < components; ++c)
            membuf_printf(&g->accessors, "%s%.9g", c ? "," : "", max[c]);
        membuf_add(&g->accessors, "]", 1);
    }
    membuf_add(&g->accessors, "}", 1);
    return index;
}

/* Appends a float accessor of `count` entries of `components` values. */
static unsigned gltf_add_floats(struct gltf *g, const float *values, uint32_t count,
                                unsigned components, unsigned target, int bounds)
{
    static const char *const types[] = {"", "SCALAR", "VEC2", "VEC3", "VEC4"};
    struct membuf data = {0};
    float min[4] = {0, 0, 0, 0}, max[4] = {0, 0, 0, 0};
    uint32_t i;
    unsigned c, index;

    for (i = 0; i < count; ++i) {
        for (c = 0; c < components; ++c) {
            float v = finite_or_zero(values[(size_t)i * components + c]);
            if (i == 0 || v < min[c]) min[c] = v;
            if (i == 0 || v > max[c]) max[c] = v;
            add_float(&data, v);
        }
    }
    if (data.failed) g->bin.failed = 1;
    index = gltf_add_accessor(g, data.data, data.size, target, 5126, count, types[components],
                              bounds ? components : 0, min, max);
    free(data.data);
    return index;
}

/* The matrix of a model's bones as a column-major 4x4 inverse bind matrix. */
static unsigned gltf_add_inverse_binds(struct gltf *g, const cmdl_model *model)
{
    struct membuf data = {0};
    uint32_t b;
    unsigned index;
    int row, col;

    for (b = 0; b < model->bone_count; ++b) {
        cmdl_bone bone;
        if (cmdl_get_bone(model, b, &bone) != ROM3DS_OK) memset(&bone, 0, sizeof bone);
        for (col = 0; col < 4; ++col) {
            for (row = 0; row < 3; ++row) add_float(&data, finite_or_zero(bone.inverse_bind[row * 4 + col]));
            add_float(&data, col == 3 ? 1.0f : 0.0f);
        }
    }
    index = gltf_add_accessor(g, data.data, data.size, 0, 5126, model->bone_count, "MAT4", 0,
                              NULL, NULL);
    free(data.data);
    return index;
}

/* Adds the bone nodes of a model; the first is node g->node_count (not yet advanced). */
static rom3ds_result gltf_add_bones(struct gltf *g, const cmdl_model *model)
{
    float (*trs)[10] = malloc((size_t)model->bone_count * sizeof *trs);
    rom3ds_result result;
    uint32_t b, c;

    if (!trs) return ROM3DS_OUT_OF_MEMORY;
    result = pose_local_transforms(model, NULL, NULL, 0.0f, trs);
    for (b = 0; b < model->bone_count && result == ROM3DS_OK; ++b) {
        cmdl_bone bone, other;
        int children = 0;
        float q[4];
        double length;

        result = cmdl_get_bone(model, b, &bone);
        if (result != ROM3DS_OK) break;
        memcpy(q, trs[b] + 3, sizeof q);
        length = sqrt((double)q[0] * q[0] + (double)q[1] * q[1] + (double)q[2] * q[2] +
                      (double)q[3] * q[3]);
        if (!(length > 0.0)) {
            q[0] = q[1] = q[2] = 0.0f;
            q[3] = 1.0f;
        } else {
            for (c = 0; c < 4; ++c) q[c] = (float)(q[c] / length);
        }
        membuf_printf(&g->nodes, "%s{\"name\":\"", g->node_count + b ? "," : "");
        membuf_add_name(&g->nodes, bone.name);
        membuf_printf(&g->nodes, "\",\"translation\":[%.9g,%.9g,%.9g],\"rotation\":[%.9g,%.9g,"
                      "%.9g,%.9g],\"scale\":[%.9g,%.9g,%.9g]", finite_or_zero(trs[b][7]),
                      finite_or_zero(trs[b][8]), finite_or_zero(trs[b][9]), q[0], q[1], q[2], q[3],
                      finite_or_zero(trs[b][0]), finite_or_zero(trs[b][1]),
                      finite_or_zero(trs[b][2]));
        for (c = b + 1; c < model->bone_count; ++c) {
            if (cmdl_get_bone(model, c, &other) != ROM3DS_OK || other.parent != (int32_t)b)
                continue;
            membuf_printf(&g->nodes, "%s%u", children++ ? "," : ",\"children\":[",
                          g->node_count + c);
        }
        membuf_add(&g->nodes, children ? "]}" : "}", children ? 2 : 1);
        if (bone.parent < 0) membuf_printf(&g->scene, "%s%u", g->scene_count++ ? "," : "",
                                           g->node_count + b);
    }
    free(trs);
    return result;
}

/*
 * Samples an animation of a model's bones at every frame and adds one
 * translation, rotation and scale channel for each animated bone. `first` is the
 * node index of the model's first bone, `times` the accessor of the frame times.
 */
static rom3ds_result gltf_add_animation(struct gltf *g, const cmdl_model *model,
                                        const canm_animation *anim, unsigned first,
                                        unsigned times, uint32_t frames)
{
    static const char *const paths[3] = {"translation", "rotation", "scale"};
    static const unsigned components[3] = {3, 4, 3};
    int32_t *bindings = malloc((size_t)model->bone_count * sizeof *bindings);
    float (*samples)[10] = NULL;
    float *values = malloc((size_t)frames * 4 * sizeof *values);
    rom3ds_result result = bindings && values ? pose_bind(model, anim, bindings)
                                              : ROM3DS_OUT_OF_MEMORY;
    uint32_t f, b;

    if (result == ROM3DS_OK) {
        if ((size_t)model->bone_count > SIZE_MAX / sizeof *samples / frames) {
            result = ROM3DS_OUT_OF_MEMORY;
        } else {
            samples = malloc((size_t)model->bone_count * frames * sizeof *samples);
            if (!samples) result = ROM3DS_OUT_OF_MEMORY;
        }
    }
    for (f = 0; f < frames && result == ROM3DS_OK; ++f)
        result = pose_local_transforms(model, anim, bindings, (float)f,
                                       samples + (size_t)f * model->bone_count);
    for (b = 0; b < model->bone_count && result == ROM3DS_OK; ++b) {
        unsigned path;
        if (bindings[b] < 0) continue;
        for (path = 0; path < 3; ++path) {
            static const unsigned offsets[3] = {7, 3, 0};
            unsigned c, output;
            for (f = 0; f < frames; ++f) {
                const float *t = samples[(size_t)f * model->bone_count + b];
                float *v = values + (size_t)f * components[path];
                for (c = 0; c < components[path]; ++c) v[c] = t[offsets[path] + c];
                if (path == 1) {
                    double length = sqrt((double)v[0] * v[0] + (double)v[1] * v[1] +
                                         (double)v[2] * v[2] + (double)v[3] * v[3]);
                    float *previous = v - 4;
                    for (c = 0; c < 4; ++c) v[c] = length > 0.0 ? (float)(v[c] / length) : (c == 3);
                    /* Keep to the same hemisphere as the previous key so that
                       interpolation takes the short way round. */
                    if (f > 0 && previous[0] * v[0] + previous[1] * v[1] + previous[2] * v[2] +
                                 previous[3] * v[3] < 0.0f)
                        for (c = 0; c < 4; ++c) v[c] = -v[c];
                }
            }
            output = gltf_add_floats(g, values, frames, components[path], 0, 0);
            membuf_printf(&g->samplers, "%s{\"input\":%u,\"output\":%u,\"interpolation\":"
                          "\"LINEAR\"}", g->channel_count ? "," : "", times, output);
            membuf_printf(&g->channels, "%s{\"sampler\":%u,\"target\":{\"node\":%u,\"path\":"
                          "\"%s\"}}", g->channel_count ? "," : "", g->channel_count,
                          first + b, paths[path]);
            ++g->channel_count;
        }
    }
    free(bindings);
    free(values);
    free(samples);
    return result;
}

/* Returns the glTF image made from level 0 of the container's texture `index`, or -1. */
static int gltf_image(struct gltf *g, uint32_t index)
{
    bctex_info info;
    struct membuf png = {0};
    unsigned char *rgba;
    uint32_t width, height;
    rom3ds_result result;

    if (g->image_of[index] != -1) return g->image_of[index];
    result = bctex_parse_index(g->buffer, g->size, index, &info);
    if (result == ROM3DS_OK) result = bctex_level_dimensions(&info, 0, &width, &height);
    if (result != ROM3DS_OK) {
        g->error = result;
        return -1;
    }
    if ((uint64_t)width * height > MAX_TEXTURE_SIZE / 4) {
        report_error(g->listing->log, "%s: texture %s is too large\n", g->label, info.name);
        g->error = ROM3DS_INVALID_FORMAT;
        return -1;
    }
    rgba = malloc((size_t)width * height * 4);
    if (!rgba) {
        g->error = ROM3DS_OUT_OF_MEMORY;
        return -1;
    }
    result = bctex_decode(&info, 0, rgba, (size_t)width * height * 4);
    if (result == ROM3DS_OK && !png_encode(&png, width, height, rgba))
        result = ROM3DS_OUT_OF_MEMORY;
    if (result == ROM3DS_OK) {
        unsigned view = gltf_add_view(g, png.data, png.size, 0);
        membuf_printf(&g->images, "%s{\"bufferView\":%u,\"mimeType\":\"image/png\"}",
                      g->image_count ? "," : "", view);
        g->image_of[index] = (int)g->image_count++;
    }
    g->error = result;
    free(rgba);
    free(png.data);
    return g->image_of[index];
}

static unsigned gltf_wrap(cmdl_wrap wrap)
{
    return wrap == CMDL_WRAP_REPEAT ? 10497 : wrap == CMDL_WRAP_MIRRORED_REPEAT ? 33648 : 33071;
}

/*
 * Appends material `index` of the model: its diffuse color, the texture of its
 * chosen texture unit if it is in the container, culling, and blending when the
 * blend function does not simply replace the framebuffer. Returns its index.
 */
static unsigned gltf_add_material(struct gltf *g, const cmdl_material *material, int mapper_index)
{
    const cmdl_material *mat = material;
    unsigned index = g->material_count++;
    int texture = -1;

    if (mapper_index >= 0) {
        const cmdl_texture_mapper *mapper = &mat->mappers[mapper_index];
        uint32_t t;
        for (t = 0; t < g->container_textures; ++t) {
            bctex_info info;
            int image;
            g->error = bctex_parse_index(g->buffer, g->size, t, &info);
            if (g->error != ROM3DS_OK) break;
            if (!info.name || strcmp(info.name, mapper->texture_name) != 0)
                continue;
            image = gltf_image(g, t);
            if (image >= 0) {
                membuf_printf(&g->tex_samplers,
                              "%s{\"magFilter\":%u,\"minFilter\":%u,\"wrapS\":%u,\"wrapT\":%u}",
                              g->tex_sampler_count ? "," : "", mapper->mag_linear ? 9729 : 9728,
                              mapper->min_linear ? 9729 : 9728, gltf_wrap(mapper->wrap_u),
                              gltf_wrap(mapper->wrap_v));
                membuf_printf(&g->textures, "%s{\"sampler\":%u,\"source\":%d}",
                              g->texture_count ? "," : "", g->tex_sampler_count++, image);
                texture = (int)g->texture_count++;
            }
            break;
        }
        if (t == g->container_textures)
            report_error(g->listing->log, "%s: texture %s is not embedded; material %s is untextured\n",
                         g->label, mapper->texture_name, mat->name);
    } else if (mat->mapper_used[0] || mat->mapper_used[1] || mat->mapper_used[2]) {
        report_error(g->listing->log, "%s: material %s has no supported texture coordinates\n",
                     g->label, mat->name);
    }
    membuf_printf(&g->materials, "%s{\"name\":\"", index ? "," : "");
    membuf_add_name(&g->materials, mat->name);
    membuf_printf(&g->materials, "\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[%.9g,%.9g,%.9g,%.9g]",
                  mat->diffuse[0], mat->diffuse[1], mat->diffuse[2], mat->diffuse[3]);
    if (texture >= 0) membuf_printf(&g->materials, ",\"baseColorTexture\":{\"index\":%d}", texture);
    membuf_printf(&g->materials, ",\"metallicFactor\":0,\"roughnessFactor\":1},\"doubleSided\":%s,"
                  "\"alphaMode\":\"%s\"}", mat->face_culling == 1 ? "false" : "true",
                  (mat->blend_function >> 20 & 0xf) ? "BLEND" : "OPAQUE");
    return index;
}

static void gltf_texcoord(float out[2], const float uv[4], const float *t)
{
    out[0] = t ? t[0] * uv[0] + t[1] * uv[1] + t[3] : uv[0];
    out[1] = 1.0f - (t ? t[4] * uv[0] + t[5] * uv[1] + t[7] : uv[1]);
}

/*
 * Adds the visible meshes of a model. Submeshes with skinning get joints and
 * weights and a node that refers to the model's skin (created on first use);
 * the others are static. Vertices are in the bind pose.
 */
static rom3ds_result gltf_add_meshes(struct gltf *g, const cmdl_model *model, unsigned first_bone)
{
    int skin = -1;
    int *material_of = malloc(((size_t)model->material_count * 2 + 1) * sizeof *material_of);
    uint32_t m, j;
    size_t slot;
    rom3ds_result result = ROM3DS_OK;

    if (!material_of) return ROM3DS_OUT_OF_MEMORY;
    for (slot = 0; slot < (size_t)model->material_count * 2; ++slot) material_of[slot] = -1;

    for (m = 0; m < model->mesh_count && result == ROM3DS_OK; ++m) {
        cmdl_mesh mesh;
        cmdl_material material;
        cmdl_shape shape;
        cmdl_vertex_buffer buffers[GLTF_MAX_BUFFERS];
        float *positions, *normals, *uvs;
        uint32_t b, v;

        if (cmdl_get_mesh(model, m, &mesh) != ROM3DS_OK || !mesh.visible ||
            cmdl_get_shape(model, mesh.shape_index, &shape) != ROM3DS_OK || !shape.vertex_count)
            continue;
        const cmdl_vertex_buffer *uv_buffer = NULL;
        const cmdl_attribute *uv_attribute = NULL;
        int mapper_index = -1;
        result = cmdl_get_material(model, mesh.material_index, &material);
        if (result != ROM3DS_OK) break;
        if (shape.vertex_buffer_count > GLTF_MAX_BUFFERS) {
            result = ROM3DS_INVALID_FORMAT;
            break;
        }
        for (b = 0; b < shape.vertex_buffer_count; ++b)
            if ((result = cmdl_get_vertex_buffer(model, mesh.shape_index, b, &buffers[b])) !=
                ROM3DS_OK)
                break;
        if (result != ROM3DS_OK) break;
        for (b = 0; b < CMDL_MAPPER_COUNT; ++b) {
            uint32_t vb;
            if (!material.mapper_used[b] || material.coord_mapping[b] != 0 ||
                material.coord_source[b] >= 3 ||
                (mapper_index >= 0 &&
                 strcmp(material.mappers[b].texture_name, material.name) != 0))
                continue;
            for (vb = 0; vb < shape.vertex_buffer_count; ++vb) {
                uint32_t a;
                for (a = 0; a < buffers[vb].attribute_count; ++a) {
                    if (buffers[vb].attributes[a].usage ==
                        CMDL_TEXCOORD0 + material.coord_source[b]) {
                        uv_buffer = &buffers[vb];
                        uv_attribute = &buffers[vb].attributes[a];
                        mapper_index = (int)b;
                        break;
                    }
                }
            }
        }
        if (!uv_attribute) {
            for (b = 0; b < shape.vertex_buffer_count && !uv_attribute; ++b) {
                uint32_t a;
                for (a = 0; a < buffers[b].attribute_count; ++a)
                    if (buffers[b].attributes[a].usage == CMDL_TEXCOORD0) {
                        uv_buffer = &buffers[b];
                        uv_attribute = &buffers[b].attributes[a];
                        break;
                    }
            }
        }
        positions = malloc((size_t)shape.vertex_count * 8 * sizeof *positions);
        if (!positions) {
            result = ROM3DS_OUT_OF_MEMORY;
            break;
        }
        normals = positions + (size_t)shape.vertex_count * 3;
        uvs = positions + (size_t)shape.vertex_count * 6;

        for (j = 0; j < shape.submesh_count && result == ROM3DS_OK; ++j) {
            cmdl_submesh submesh, plain;
            struct membuf indices_data = {0}, joints = {0}, weights = {0};
            uint64_t index_count = 0;
            int skinned = 0;
            unsigned position_accessor, normal_accessor, index_accessor;
            uint32_t k;

            if (cmdl_get_submesh(model, mesh.shape_index, j, &submesh) != ROM3DS_OK) continue;
            plain = submesh;
            plain.skinning = CMDL_SKINNING_NONE;
            for (b = 0; b < shape.vertex_buffer_count && model->bone_count; ++b) {
                uint32_t a;
                for (a = 0; a < buffers[b].attribute_count; ++a)
                    if (buffers[b].attributes[a].usage == CMDL_BONE_INDEX) skinned = 1;
            }
            skinned = skinned && submesh.skinning != CMDL_SKINNING_NONE;

            for (k = 0; k < submesh.index_buffer_count; ++k) {
                cmdl_index_buffer indices;
                uint32_t t;
                if (cmdl_get_index_buffer(model, mesh.shape_index, j, k, &indices) != ROM3DS_OK)
                    continue;
                for (t = 0; t < indices.count / 3 * 3; ++t) {
                    unsigned char bytes[4];
                    put_le32(bytes, cmdl_index(&indices, t));
                    membuf_add(&indices_data, bytes, sizeof bytes);
                }
                index_count += indices.count / 3 * 3;
            }
            if (!index_count || index_count > UINT32_MAX / 4) {
                free(indices_data.data);
                continue;
            }

            for (v = 0; v < shape.vertex_count; ++v) {
                float p[3], n[3];
                pose_skin_vertex(&plain, buffers, shape.vertex_buffer_count, v,
                                 shape.position_offset, NULL, 0, p, n);
                memcpy(positions + (size_t)v * 3, p, sizeof p);
                memcpy(normals + (size_t)v * 3, n, sizeof n);
                if (uv_attribute) {
                    float uv[4];
                    if (!cmdl_read_attribute(uv_buffer, uv_attribute, v, uv)) {
                        result = ROM3DS_INVALID_FORMAT;
                        break;
                    }
                    gltf_texcoord(uvs + (size_t)v * 2, uv,
                                  mapper_index >= 0 ? material.coord_transform[mapper_index] : NULL);
                }
                if (skinned) {
                    uint32_t bones[4] = {0, 0, 0, 0};
                    float w[4] = {0, 0, 0, 0}, sum = 0.0f;
                    int count = pose_vertex_influences(&submesh, buffers, shape.vertex_buffer_count,
                                                       v, model->bone_count, bones, w);
                    int i;
                    for (i = 0; i < count; ++i) sum += w[i] > 0.0f ? w[i] : 0.0f;
                    if (count <= 0 || !(sum > 0.0f)) {
                        count = 1;
                        bones[0] = 0;
                        w[0] = sum = 1.0f;
                    }
                    for (i = 0; i < 4; ++i) {
                        unsigned char bytes[2];
                        bytes[0] = (unsigned char)(i < count ? bones[i] : 0);
                        bytes[1] = (unsigned char)((i < count ? bones[i] : 0) >> 8);
                        membuf_add(&joints, bytes, sizeof bytes);
                        add_float(&weights, i < count && w[i] > 0.0f ? w[i] / sum : 0.0f);
                    }
                }
            }

            if (result != ROM3DS_OK) {
                free(indices_data.data);
                free(joints.data);
                free(weights.data);
                break;
            }
            position_accessor = gltf_add_floats(g, positions, shape.vertex_count, 3, 34962, 1);
            normal_accessor = gltf_add_floats(g, normals, shape.vertex_count, 3, 34962, 0);
            membuf_printf(&g->meshes, "%s{\"name\":\"", g->mesh_count ? "," : "");
            membuf_add_name(&g->meshes, model->name);
            membuf_add(&g->meshes, "_", 1);
            membuf_add_name(&g->meshes, mesh.name);
            membuf_printf(&g->meshes, "_%u\",\"primitives\":[{\"attributes\":{\"POSITION\":%u,"
                          "\"NORMAL\":%u", j, position_accessor, normal_accessor);
            if (uv_attribute)
                membuf_printf(&g->meshes, ",\"TEXCOORD_0\":%u",
                              gltf_add_floats(g, uvs, shape.vertex_count, 2, 34962, 0));
            if (skinned) {
                unsigned joints_accessor = gltf_add_accessor(g, joints.data, joints.size, 34962,
                                                             5123, shape.vertex_count, "VEC4", 0,
                                                             NULL, NULL);
                unsigned weights_accessor = gltf_add_accessor(g, weights.data, weights.size,
                                                              34962, 5126, shape.vertex_count,
                                                              "VEC4", 0, NULL, NULL);
                membuf_printf(&g->meshes, ",\"JOINTS_0\":%u,\"WEIGHTS_0\":%u", joints_accessor,
                              weights_accessor);
            }
            index_accessor = gltf_add_accessor(g, indices_data.data, indices_data.size, 34963,
                                               5125, (uint32_t)index_count, "SCALAR", 0, NULL,
                                               NULL);
            {
                int have_uv = uv_attribute && mapper_index >= 0;
                size_t material_slot = (size_t)mesh.material_index * 2 + (unsigned)have_uv;
                if (material_of[material_slot] < 0)
                    material_of[material_slot] =
                        (int)gltf_add_material(g, &material, have_uv ? mapper_index : -1);
                membuf_printf(&g->meshes, "},\"indices\":%u,\"material\":%d,\"mode\":4}]}",
                              index_accessor, material_of[material_slot]);
                if (g->error != ROM3DS_OK) result = g->error;
            }

            if (skinned && skin < 0) {
                uint32_t i;
                unsigned inverse_binds = gltf_add_inverse_binds(g, model);
                skin = (int)g->skin_count++;
                membuf_printf(&g->skins, "%s{\"inverseBindMatrices\":%u,\"joints\":[",
                              skin ? "," : "", inverse_binds);
                for (i = 0; i < model->bone_count; ++i)
                    membuf_printf(&g->skins, "%s%u", i ? "," : "", first_bone + i);
                membuf_add(&g->skins, "]}", 2);
            }
            membuf_printf(&g->nodes, "%s{\"mesh\":%u", g->node_count ? "," : "", g->mesh_count);
            if (skinned) membuf_printf(&g->nodes, ",\"skin\":%d", skin);
            membuf_add(&g->nodes, "}", 1);
            membuf_printf(&g->scene, "%s%u", g->scene_count++ ? "," : "", g->node_count++);
            ++g->mesh_count;
            free(indices_data.data);
            free(joints.data);
            free(weights.data);
        }
        free(positions);
    }
    free(material_of);
    return result;
}

/*
 * Writes the visible meshes of every model of a CGFX container to one binary
 * glTF (.glb) file: bind-pose geometry, the skeleton and skinning of models
 * that have one, and, if an animation is named, that skeletal animation
 * sampled at every frame. Materials are reduced to a diffuse color, one
 * UV-mapped texture and sampler, culling and blending; other texture units,
 * lighting and model transforms are not written.
 */
static rom3ds_result export_gltf(struct listing *listing, const char *label,
                                 const unsigned char *buffer, size_t size)
{
    struct gltf g;
    struct membuf json = {0};
    bcres_info info;
    canm_animation anim;
    int have_anim = 0;
    unsigned times = 0;
    int have_times = 0;
    uint32_t frames = 0;
    rom3ds_result result = bcres_parse(buffer, size, &info);
    uint32_t i, a;

    memset(&g, 0, sizeof g);
    if (result != ROM3DS_OK || !info.counts[BCRES_MODELS] ||
        (listing->filter && !inside(label, listing->filter)))
        return result;
    g.buffer = buffer;
    g.size = size;
    g.container_textures = info.counts[BCRES_TEXTURES];
    g.listing = listing;
    g.label = label;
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
        if (!(anim.frame_count >= 0.0f) || anim.frame_count > GLTF_MAX_FRAMES) {
            report_error(listing->log, "%s: animation %s has an unsupported frame count\n",
                         label, listing->export_animation);
            ++listing->failures;
            return ROM3DS_OK;
        }
        frames = (uint32_t)ceilf(anim.frame_count) + 1;
    }
    g.image_of = malloc(((size_t)g.container_textures + 1) * sizeof *g.image_of);
    if (!g.image_of) return ROM3DS_OUT_OF_MEMORY;
    for (i = 0; i < g.container_textures; ++i) g.image_of[i] = -1;

    for (i = 0; i < info.counts[BCRES_MODELS] && result == ROM3DS_OK; ++i) {
        cmdl_model model;
        unsigned first;

        result = cmdl_open(buffer, size, i, &model);
        if (result != ROM3DS_OK) break;
        first = g.node_count;
        if (model.bone_count) {
            result = gltf_add_bones(&g, &model);
            g.node_count += model.bone_count;
            if (result == ROM3DS_OK && have_anim && frames > 1) {
                if (!have_times) {
                    float *t = malloc((size_t)frames * sizeof *t);
                    uint32_t f;
                    if (!t) {
                        result = ROM3DS_OUT_OF_MEMORY;
                        break;
                    }
                    for (f = 0; f < frames; ++f) t[f] = (float)f / GLTF_FPS;
                    times = gltf_add_floats(&g, t, frames, 1, 0, 1);
                    have_times = 1;
                    free(t);
                }
                result = gltf_add_animation(&g, &model, &anim, first, times, frames);
            }
        }
        if (result == ROM3DS_OK) result = gltf_add_meshes(&g, &model, first);
    }

    if (result == ROM3DS_OK && !g.mesh_count) {
        report_error(listing->log, "%s: no visible geometry to export\n", label);
        ++listing->failures;
    } else if (result == ROM3DS_OK && !gltf_failed(&g)) {
        unsigned char header[20], chunk[8];
        size_t json_padding, bin_padding;
        static const unsigned char zeros[4] = {0, 0, 0, 0};
        FILE *f;

        membuf_printf(&json, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"3ds-rom-reader\"},"
                      "\"scene\":0,\"scenes\":[{\"nodes\":[");
        membuf_add(&json, g.scene.data, g.scene.size);
        membuf_printf(&json, "]}],\"nodes\":[");
        membuf_add(&json, g.nodes.data, g.nodes.size);
        membuf_printf(&json, "],\"meshes\":[");
        membuf_add(&json, g.meshes.data, g.meshes.size);
        membuf_printf(&json, "],\"materials\":[");
        membuf_add(&json, g.materials.data, g.materials.size);
        if (g.texture_count) {
            membuf_printf(&json, "],\"textures\":[");
            membuf_add(&json, g.textures.data, g.textures.size);
            membuf_printf(&json, "],\"images\":[");
            membuf_add(&json, g.images.data, g.images.size);
            membuf_printf(&json, "],\"samplers\":[");
            membuf_add(&json, g.tex_samplers.data, g.tex_samplers.size);
        }
        if (g.skin_count) {
            membuf_printf(&json, "],\"skins\":[");
            membuf_add(&json, g.skins.data, g.skins.size);
        }
        if (g.channel_count) {
            membuf_printf(&json, "],\"animations\":[{\"name\":\"");
            membuf_add_name(&json, listing->export_animation);
            membuf_printf(&json, "\",\"samplers\":[");
            membuf_add(&json, g.samplers.data, g.samplers.size);
            membuf_printf(&json, "],\"channels\":[");
            membuf_add(&json, g.channels.data, g.channels.size);
            membuf_printf(&json, "]}");
        }
        membuf_printf(&json, "],\"accessors\":[");
        membuf_add(&json, g.accessors.data, g.accessors.size);
        membuf_printf(&json, "],\"bufferViews\":[");
        membuf_add(&json, g.views.data, g.views.size);
        membuf_printf(&json, "],\"buffers\":[{\"byteLength\":%lu}]}", (unsigned long)g.bin.size);
        json_padding = (4 - json.size % 4) % 4;
        bin_padding = (4 - g.bin.size % 4) % 4;
        if (json.failed || json.size + json_padding + g.bin.size + bin_padding > UINT32_MAX - 28) {
            result = json.failed ? ROM3DS_OUT_OF_MEMORY : ROM3DS_INVALID_FORMAT;
        } else {
            f = fopen(listing->export_path, "wb");
            if (!f) {
                report_error(listing->log, "%s: %s\n", listing->export_path, strerror(errno));
                ++listing->failures;
            } else {
                memcpy(header, "glTF", 4);
                put_le32(header + 4, 2);
                put_le32(header + 8, (uint32_t)(28 + json.size + json_padding + g.bin.size +
                                                bin_padding));
                put_le32(header + 12, (uint32_t)(json.size + json_padding));
                memcpy(header + 16, "JSON", 4);
                fwrite(header, 1, sizeof header, f);
                fwrite(json.data, 1, json.size, f);
                while (json_padding--) fputc(' ', f);
                put_le32(chunk, (uint32_t)(g.bin.size + bin_padding));
                memcpy(chunk + 4, "BIN", 4);
                chunk[7] = 0;
                fwrite(chunk, 1, sizeof chunk, f);
                fwrite(g.bin.data, 1, g.bin.size, f);
                fwrite(zeros, 1, bin_padding, f);
                {
                    int write_failed = ferror(f);
                    if (fclose(f) == EOF) write_failed = 1;
                    if (write_failed) {
                        report_error(listing->log, "%s: cannot write the file\n",
                                     listing->export_path);
                        ++listing->failures;
                    }
                }
            }
        }
    } else if (result == ROM3DS_OK) {
        result = ROM3DS_OUT_OF_MEMORY;
    }
    gltf_free(&g);
    free(json.data);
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

static int write_png(const char *path, uint32_t width, uint32_t height,
                     const unsigned char *rgba)
{
    struct membuf png = {0};
    FILE *f;
    int ok;

    if (!png_encode(&png, width, height, rgba)) {
        free(png.data);
        errno = ENOMEM;
        return 0;
    }
    f = fopen(path, "wb");
    ok = f && fwrite(png.data, 1, png.size, f) == png.size;
    if (f) {
        int write_failed = ferror(f);
        if (fclose(f) == EOF) write_failed = 1;
        if (write_failed) ok = 0;
    }
    free(png.data);
    return ok;
}

/* Decodes one texture of the requested container to a PNG file. */
static rom3ds_result export_texture(struct listing *listing, const char *label,
                                    const unsigned char *buffer, size_t size)
{
    bcres_info counts;
    bctex_info info;
    uint32_t width, height;
    unsigned char *rgba;
    rom3ds_result result = bcres_parse(buffer, size, &counts);

    if (result != ROM3DS_OK || !counts.counts[BCRES_TEXTURES] ||
        (listing->filter && !inside(label, listing->filter)))
        return result;
    listing->matched = 1;
    listing->exported = 1;
    if (listing->texture_index >= counts.counts[BCRES_TEXTURES])
        result = ROM3DS_INVALID_ARGUMENT;
    else
        result = bctex_parse_index(buffer, size, listing->texture_index, &info);
    if (result == ROM3DS_OK)
        result = bctex_level_dimensions(&info, listing->texture_level, &width, &height);
    if (result == ROM3DS_INVALID_ARGUMENT) {
        report_error(listing->log, "%s: no texture %u level %u\n", label,
                     listing->texture_index, listing->texture_level);
        ++listing->failures;
        return ROM3DS_OK;
    }
    if (result != ROM3DS_OK) return result;
    if ((uint64_t)width * height > MAX_TEXTURE_SIZE / 4) {
        report_error(listing->log, "%s: texture is too large\n", label);
        ++listing->failures;
        return ROM3DS_OK;
    }
    rgba = malloc((size_t)width * height * 4);
    if (!rgba) return ROM3DS_OUT_OF_MEMORY;
    result = bctex_decode(&info, listing->texture_level, rgba, (size_t)width * height * 4);
    if (result == ROM3DS_OK && !write_png(listing->export_path, width, height, rgba)) {
        report_error(listing->log, "%s: cannot write the file: %s\n", listing->export_path,
                     strerror(errno));
        ++listing->failures;
    } else if (result == ROM3DS_OK) {
        printf("%s#%u %ux%u %s level=%u\n", label, listing->texture_index, width, height,
               bctex_format_name(info.format), listing->texture_level);
    }
    free(rgba);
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

/* A named wave sound and the wave it plays. */
struct wave_name {
    uint32_t file, wave;
    const char *name;
};

struct wave_scan {
    struct listing *listing;
    const char *label;
    int found;
    struct wave_name *names;
    size_t name_count, name_capacity;
};

static int compare_wave_names(const void *a, const void *b)
{
    const struct wave_name *x = a, *y = b;
    if (x->file != y->file) return x->file < y->file ? -1 : 1;
    if (x->wave != y->wave) return x->wave < y->wave ? -1 : 1;
    return strcmp(x->name, y->name);
}

static int add_wave_name(struct wave_scan *scan, uint32_t file, uint32_t wave,
                         const char *name)
{
    if (scan->name_count == scan->name_capacity) {
        size_t capacity = scan->name_capacity ? scan->name_capacity * 2 : 64;
        struct wave_name *names;
        if (capacity > SIZE_MAX / sizeof(*names) ||
            !(names = realloc(scan->names, capacity * sizeof(*names))))
            return 0;
        scan->names = names;
        scan->name_capacity = capacity;
    }
    scan->names[scan->name_count].file = file;
    scan->names[scan->name_count].wave = wave;
    scan->names[scan->name_count++].name = name;
    return 1;
}

/* Records the name of one wave sound under each wave its CWSD entry plays. */
static rom3ds_result name_sound_waves(struct wave_scan *scan,
                                      const csar_info *info,
                                      const csar_sound *sound)
{
    csar_file file;
    cwsd_info data;
    uint32_t note, notes;
    rom3ds_result result = csar_file_at(info, sound->file_index, &file);

    /* A CWSD stored in a group outside this archive cannot be followed. */
    if (result != ROM3DS_OK || !file.data) return result;
    result = cwsd_parse(file.data, (size_t)file.size, &data);
    if (result == ROM3DS_OK)
        result = cwsd_note_count(&data, sound->wave_sound_index, &notes);
    for (note = 0; result == ROM3DS_OK && note < notes; note++) {
        cwsd_wave_id id;
        uint32_t archive;
        result = cwsd_note_wave(&data, sound->wave_sound_index, note, &id);
        if (result == ROM3DS_OK)
            result = csar_wave_archive_file(info, id.wave_archive_index, &archive);
        if (result == ROM3DS_OK &&
            !add_wave_name(scan, archive, id.wave_index, sound->name))
            result = ROM3DS_OUT_OF_MEMORY;
    }
    return result;
}

static void collect_wave_names(struct wave_scan *scan, const csar_info *info)
{
    uint32_t i, failed = 0;

    if (!info->strings) return;
    for (i = 0; i < info->sound_count; i++) {
        csar_sound sound;
        rom3ds_result result = csar_sound_at(info, i, &sound);
        if (result == ROM3DS_OK && sound.type == CSAR_SOUND_WAVE && sound.name)
            result = name_sound_waves(scan, info, &sound);
        if (result == ROM3DS_OUT_OF_MEMORY) {
            scan->listing->error = result;
            return;
        }
        if (result != ROM3DS_OK) ++failed;
    }
    if (failed) {
        report_error(scan->listing->log, "%s: cannot name the waves of %u sound(s)\n",
                     scan->label, failed);
        ++scan->listing->failures;
    }
    if (scan->name_count)
        qsort(scan->names, scan->name_count, sizeof(*scan->names),
              compare_wave_names);
}

/* Prints ` name=A,B` for the sounds that play a wave, if any are known. */
static void print_wave_names(const struct wave_scan *scan, uint32_t file,
                             uint32_t wave)
{
    size_t low = 0, high = scan->name_count, first;

    while (low < high) {
        size_t middle = low + (high - low) / 2;
        const struct wave_name *entry = &scan->names[middle];
        if (entry->file < file || (entry->file == file && entry->wave < wave))
            low = middle + 1;
        else
            high = middle;
    }
    for (first = low; low < scan->name_count && scan->names[low].file == file &&
                      scan->names[low].wave == wave; low++) {
        if (low > first && strcmp(scan->names[low].name,
                                  scan->names[low - 1].name) == 0)
            continue;
        fputs(low == first ? " name=" : ",", stdout);
        print_name(scan->names[low].name);
    }
}

static void report_wave(struct wave_scan *scan, uint32_t file, uint32_t wave,
                        rom3ds_result result)
{
    report_error(scan->listing->log, "%s file=%u wave=%u: %s\n", scan->label,
                 file, wave, rom3ds_error_string(result));
    ++scan->listing->failures;
}

static int print_wave_archive(const csar_file *file, void *user)
{
    struct wave_scan *scan = user;
    cwar_info archive;
    uint32_t i;

    if (!file->data || file->size < 4 || memcmp(file->data, "CWAR", 4) != 0)
        return 0;
    if (cwar_parse(file->data, (size_t)file->size, &archive) != ROM3DS_OK) {
        report_error(scan->listing->log, "%s file=%u: invalid wave archive\n",
                     scan->label, file->index);
        ++scan->listing->failures;
        return 0;
    }
    for (i = 0; i < archive.wave_count; i++) {
        const unsigned char *data;
        size_t size;
        cwav_info info;
        rom3ds_result result = cwar_wave(&archive, i, &data, &size);

        if (result == ROM3DS_OK) result = cwav_parse(data, size, &info);
        if (result != ROM3DS_OK) {
            report_wave(scan, file->index, i, result);
            continue;
        }
        printf("%s file=%u wave=%u %s %uHz channels=%u frames=%u loop=%s",
               scan->label, file->index, i, cwav_encoding_name(info.encoding),
               info.sample_rate, info.channels, info.sample_count,
               info.loops ? "yes" : "no");
        print_wave_names(scan, file->index, i);
        putchar('\n');
        if (ferror(stdout)) {
            scan->listing->error = ROM3DS_IO_ERROR;
            return 1;
        }
    }
    return 0;
}

static int export_archive_wave(const csar_file *file, void *user)
{
    struct wave_scan *scan = user;
    struct listing *listing = scan->listing;
    cwar_info archive;
    cwav_info info;
    const unsigned char *data;
    size_t size;
    rom3ds_result result;

    if (file->index != listing->wave_file) return 0;
    if (!file->data || file->size < 4 || memcmp(file->data, "CWAR", 4) != 0 ||
        cwar_parse(file->data, (size_t)file->size, &archive) != ROM3DS_OK ||
        listing->wave_index >= archive.wave_count)
        return 1;
    scan->found = 1;
    result = cwar_wave(&archive, listing->wave_index, &data, &size);
    if (result == ROM3DS_OK) result = cwav_parse(data, size, &info);
    if (result == ROM3DS_OK) result = export_wave(&info, listing->export_path);
    if (result != ROM3DS_OK)
        report_wave(scan, file->index, listing->wave_index, result);
    else if (printf("%s file=%u wave=%u -> %s\n", scan->label, file->index,
                    listing->wave_index, listing->export_path) < 0)
        listing->error = ROM3DS_IO_ERROR;
    return 1;
}

static rom3ds_result scan_waves(struct listing *listing, const char *label,
                                const unsigned char *buffer, size_t size)
{
    struct wave_scan scan = {listing, label, 0, NULL, 0, 0};
    csar_info info;
    rom3ds_result result;

    if (listing->filter && (listing->export_wave ? strcmp(label, listing->filter) != 0
                                                 : !inside(label, listing->filter)))
        return ROM3DS_OK;
    result = csar_parse(buffer, size, &info);
    if (result != ROM3DS_OK) return result;
    listing->matched = 1;
    if (!listing->export_wave) {
        collect_wave_names(&scan, &info);
        if (listing->error == ROM3DS_OK)
            result = csar_list_files(&info, print_wave_archive, &scan);
        free(scan.names);
        return result;
    }
    listing->exported = 1;
    result = csar_list_files(&info, export_archive_wave, &scan);
    if (result == ROM3DS_OK && !scan.found) {
        report_error(listing->log, "%s: no wave %u in file %u\n", label,
                     listing->wave_index, listing->wave_file);
        ++listing->failures;
    }
    return result;
}

static rom3ds_result scan_effects(struct listing *listing, const char *label,
                                 const unsigned char *buffer, size_t size)
{
    csar_info archive;
    uint32_t i;
    rom3ds_result result;

    if (listing->filter && (listing->export_effect ?
        strcmp(label, listing->filter) != 0 : !inside(label, listing->filter)))
        return ROM3DS_OK;
    result = csar_parse(buffer, size, &archive);
    if (result != ROM3DS_OK) return result;
    listing->matched = 1;
    if (listing->export_effect) {
        effect3ds *effect = NULL;
        if (listing->effect_index >= archive.sound_count) {
            report_error(listing->log, "%s: no sound %u\n", label, listing->effect_index);
            ++listing->failures;
            return ROM3DS_OK;
        }
        result = effect3ds_open(&archive, listing->effect_index,
                                listing->effect_duration_ms, MAX_CONTAINER_SIZE, &effect);
        if (result == ROM3DS_OK) result = export_effect(effect, listing->export_path);
        effect3ds_close(effect);
        if (result != ROM3DS_OK) {
            report_error(listing->log, "%s sound=%u: %s%s\n", label,
                         listing->effect_index, rom3ds_error_string(result),
                         result == ROM3DS_INVALID_ARGUMENT && !listing->effect_duration_ms ?
                         " (looping effects require duration-ms)" : "");
            ++listing->failures;
        } else if (printf("%s sound=%u -> %s\n", label, listing->effect_index,
                          listing->export_path) < 0) {
            listing->error = ROM3DS_IO_ERROR;
        }
        listing->exported = 1;
        return ROM3DS_OK;
    }
    for (i = 0; i < archive.sound_count; ++i) {
        csar_sound sound;
        result = csar_sound_at(&archive, i, &sound);
        if (result != ROM3DS_OK) return result;
        if (sound.type != CSAR_SOUND_WAVE) continue;
        printf("%s sound=%u", label, i);
        if (sound.name) {
            fputs(" name=", stdout);
            print_name(sound.name);
        }
        if (putchar('\n') == EOF) return ROM3DS_IO_ERROR;
    }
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
    } else if (listing->export_texture) {
        result = export_texture(listing, label, buffer, size);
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
        result = size >= 4 && memcmp(buffer, "CSAR", 4) != 0 ? ROM3DS_OK
            : listing->effects || listing->export_effect
            ? scan_effects(listing, label, buffer, size)
            : listing->waves || listing->export_wave
            ? scan_waves(listing, label, buffer, size)
            : print_csar(listing, label, buffer, size);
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
        if (listing->export_video) {
            if (strcmp(path, listing->filter) == 0) {
                listing->matched = 1;
                listing->video_done = 1;
#ifdef ROM3DS_ENABLE_MOBICLIP
                {
                    char error[256];
                    rom3ds_result result = export_video(listing->rom, entry, listing->export_path,
                                                        listing->video_stream, error, sizeof error);
                    if (result != ROM3DS_OK) {
                        report_error(listing->log, "%s: %s\n", path, error);
                        ++listing->failures;
                    } else if (printf("%s -> %s\n", path, listing->export_path) < 0) {
                        listing->error = ROM3DS_IO_ERROR;
                    }
                }
#endif
                free(path);
                return 1;
            }
        } else if (listing->models) {
            if ((has_extension(entry->name, ".bcres") ||
                 has_extension(entry->name, ".arc") ||
                 has_extension(entry->name, ".zrc") ||
                 (listing->csar && has_extension(entry->name, ".bcsar"))) &&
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
        } else if (listing->video_info) {
            if (is_video(entry->name) && print_video(listing, entry, path)) {
                free(path);
                return 1;
            }
        } else if ((!listing->textures_only && !listing->sounds_only && !listing->videos_only) ||
                   (listing->textures_only && is_texture(entry->name)) ||
                   (listing->sounds_only && is_sound(entry->name)) ||
                   (listing->videos_only && is_video(entry->name))) {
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

    listing.video_stream = -1;
    if (argc == 2 && strcmp(argv[1], "--help") != 0 &&
        strcmp(argv[1], "--textures") != 0 &&
        strcmp(argv[1], "--texture-info") != 0 &&
        strcmp(argv[1], "--models") != 0 &&
        strcmp(argv[1], "--sounds") != 0 &&
        strcmp(argv[1], "--sound-info") != 0 &&
        strcmp(argv[1], "--videos") != 0 &&
        strcmp(argv[1], "--video-info") != 0 &&
        strcmp(argv[1], "--messages") != 0 &&
        strcmp(argv[1], "--sound-archives") != 0 &&
        strcmp(argv[1], "--fonts") != 0 &&
        strcmp(argv[1], "--icons") != 0 &&
        strcmp(argv[1], "--cgfx-textures") != 0 &&
        strcmp(argv[1], "--mesh-info") != 0 &&
        strcmp(argv[1], "--anim-info") != 0 &&
        strcmp(argv[1], "--pose-info") != 0 &&
        strcmp(argv[1], "--export-gltf") != 0 &&
        strcmp(argv[1], "--export-texture") != 0 &&
        strcmp(argv[1], "--export-video") != 0 &&
        strcmp(argv[1], "--waves") != 0 &&
        strcmp(argv[1], "--export-wave") != 0 &&
        strcmp(argv[1], "--sound-effects") != 0 &&
        strcmp(argv[1], "--export-effect") != 0 &&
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
    } else if (argc == 3 && strcmp(argv[1], "--videos") == 0) {
        listing.videos_only = 1;
        rom_path = argv[2];
    } else if (argc == 3 && strcmp(argv[1], "--video-info") == 0) {
        listing.video_info = 1;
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
    } else if (argc >= 5 && argc <= 6 && strcmp(argv[1], "--export-gltf") == 0) {
        listing.models = 1;
        listing.export_gltf = 1;
        rom_path = argv[2];
        listing.filter = argv[3];
        listing.export_path = argv[4];
        if (argc >= 6) listing.export_animation = argv[5];
    } else if (argc >= 5 && argc <= 7 && strcmp(argv[1], "--export-texture") == 0) {
        char *end;
        unsigned long value;
        listing.models = 1;
        listing.export_texture = 1;
        rom_path = argv[2];
        listing.filter = argv[3];
        listing.export_path = argv[4];
        if (argc >= 6) {
            value = strtoul(argv[5], &end, 10);
            if (!*argv[5] || *end || value > UINT32_MAX) rom_path = NULL;
            listing.texture_index = (uint32_t)value;
        }
        if (argc == 7) {
            value = strtoul(argv[6], &end, 10);
            if (!*argv[6] || *end || value > UINT32_MAX) rom_path = NULL;
            listing.texture_level = (uint32_t)value;
        }
    } else if (argc >= 5 && argc <= 6 && strcmp(argv[1], "--export-video") == 0) {
        listing.export_video = 1;
        rom_path = argv[2];
        listing.filter = argv[3];
        listing.export_path = argv[4];
        if (argc == 6) {
            char *end;
            unsigned long value;
            errno = 0;
            value = strtoul(argv[5], &end, 10);
            if (!*argv[5] || *end || errno == ERANGE || value > 255) rom_path = NULL;
            else listing.video_stream = (int)value;
        }
    } else if ((argc == 3 || argc == 4) && strcmp(argv[1], "--waves") == 0) {
        listing.models = 1;
        listing.csar = 1;
        listing.waves = 1;
        rom_path = argv[2];
        if (argc == 4) listing.filter = argv[3];
    } else if (argc == 7 && strcmp(argv[1], "--export-wave") == 0) {
        uint32_t *numbers[2] = {&listing.wave_file, &listing.wave_index};
        listing.models = 1;
        listing.csar = 1;
        listing.export_wave = 1;
        rom_path = argv[2];
        listing.filter = argv[3];
        listing.export_path = argv[6];
        for (i = 0; i < 2; ++i) {
            char *end;
            unsigned long value;
            errno = 0;
            value = strtoul(argv[4 + i], &end, 10);
            if (argv[4 + i][0] < '0' || argv[4 + i][0] > '9' || *end ||
                errno == ERANGE || value > UINT32_MAX) rom_path = NULL;
            else *numbers[i] = (uint32_t)value;
        }
    } else if ((argc == 3 || argc == 4) && strcmp(argv[1], "--sound-effects") == 0) {
        listing.models = listing.csar = listing.effects = 1;
        rom_path = argv[2];
        if (argc == 4) listing.filter = argv[3];
    } else if ((argc == 6 || argc == 7) && strcmp(argv[1], "--export-effect") == 0) {
        uint32_t *numbers[2] = {&listing.effect_index, &listing.effect_duration_ms};
        int args[2] = {4, 6};
        listing.models = listing.csar = listing.export_effect = 1;
        rom_path = argv[2];
        listing.filter = argv[3];
        listing.export_path = argv[5];
        for (i = 0; i < (argc == 7 ? 2u : 1u); ++i) {
            char *end;
            unsigned long value;
            errno = 0;
            value = strtoul(argv[args[i]], &end, 10);
            if (argv[args[i]][0] < '0' || argv[args[i]][0] > '9' || *end ||
                errno == ERANGE || value > UINT32_MAX || (i == 1 && value == 0))
                rom_path = NULL;
            else *numbers[i] = (uint32_t)value;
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
        printf(USAGE, argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0]);
        goto done;
    }
    if (!rom_path) {
        report_error(log, USAGE, argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0]);
        status = 1;
        goto done;
    }
    if ((listing.export_gltf || listing.export_texture || listing.export_video ||
         listing.export_wave || listing.export_effect) && (same_file(listing.export_path, rom_path) != 0 ||
                               same_file(listing.export_path, ERROR_LOG) != 0 ||
                               strcmp(listing.export_path, ERROR_LOG) == 0)) {
        report_error(log, "Cannot overwrite %s: it is the input image or the error log\n",
                     listing.export_path);
        status = 1;
        goto done;
    }
#ifndef ROM3DS_ENABLE_MOBICLIP
    if (listing.export_video) {
        report_error(log, "--export-video requires a build with ROM3DS_ENABLE_MOBICLIP=ON\n");
        status = 1;
        goto done;
    }
#endif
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
            if (result != ROM3DS_OK || listing.video_done) break;
        }
    }
    if (result == ROM3DS_OK && fflush(stdout) == EOF) result = ROM3DS_IO_ERROR;
    if (result != ROM3DS_OK) {
        report_error(log, "%s: %s\n", rom_path, rom3ds_error_string(result));
        status = 1;
    }
    if (listing.filter && result == ROM3DS_OK && !listing.matched) {
        report_error(log, listing.export_video ? "%s: no video found at %s\n" :
                     listing.csar ? "%s: no sound archive found at %s\n" :
                     "%s: no bcres found at %s\n", rom_path, listing.filter);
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
