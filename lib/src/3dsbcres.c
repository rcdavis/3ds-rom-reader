#include "3dsbcres.h"

#include <string.h>

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/* Resolves the self-relative offset stored at `field`. */
static int resolve(const unsigned char *p, size_t size, uint64_t field, uint64_t *out)
{
    uint64_t target;
    if (!fits(field, 4, size)) return 0;
    target = field + u32(p + field);
    if (target >= size) return 0;
    *out = target;
    return 1;
}

/* Magic of the objects in each dictionary; empty where it is not checked. */
static const char *object_magic(bcres_type type)
{
    switch (type) {
    case BCRES_MODELS: return "CMDL";
    case BCRES_TEXTURES: return "TXOB";
    case BCRES_LUTS: return "LUTS";
    case BCRES_SHADERS: return "SHDR";
    case BCRES_CAMERAS: return "CCAM";
    case BCRES_FOGS: return "CFOG";
    case BCRES_SCENES: return "CENV";
    case BCRES_EMITTERS: return "PEMT";
    default: return "";
    }
}

/* Validates the container header and returns its (possibly trimmed) size. */
static rom3ds_result open_container(const unsigned char *p, size_t *size,
                                    uint64_t *data)
{
    uint64_t header;
    if (*size < 0x14 || memcmp(p, "CGFX", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = (uint64_t)p[6] | (uint64_t)p[7] << 8;
    if (header < 0x14 || u32(p + 0xc) > *size || u32(p + 0xc) < header)
        return ROM3DS_INVALID_FORMAT;
    *size = u32(p + 0xc);
    if (!fits(header, 8 + (uint64_t)BCRES_TYPE_COUNT * 8, *size) ||
        memcmp(p + header, "DATA", 4) != 0)
        return ROM3DS_INVALID_FORMAT;
    *data = header;
    return ROM3DS_OK;
}

static rom3ds_result walk_dictionary(const unsigned char *p, size_t size,
                                     uint64_t data, bcres_type type,
                                     bcres_object_callback callback, void *user,
                                     uint32_t *count_out)
{
    uint64_t dict, object, name, field = data + 8 + (uint64_t)type * 8;
    const char *magic = object_magic(type);
    uint32_t count = u32(p + field), i;

    if (count_out) *count_out = count;
    if (count == 0) return ROM3DS_OK;
    if (!resolve(p, size, field + 4, &dict) || !fits(dict, 0x1c, size) ||
        memcmp(p + dict, "DICT", 4) != 0 || u32(p + dict + 8) != count ||
        !fits(dict + 0x1c, (uint64_t)count * 16, size))
        return ROM3DS_INVALID_FORMAT;

    for (i = 0; i < count; i++) {
        uint64_t entry = dict + 0x1c + (uint64_t)i * 16;
        if (!resolve(p, size, entry + 0xc, &object) ||
            (*magic && (!fits(object, 8, size) || memcmp(p + object + 4, magic, 4) != 0)) ||
            !resolve(p, size, entry + 8, &name) ||
            !memchr(p + name, '\0', size - (size_t)name))
            return ROM3DS_INVALID_FORMAT;
        if (callback && callback((const char *)p + name, user)) break;
    }
    return ROM3DS_OK;
}

rom3ds_result bcres_parse(const void *buffer, size_t size, bcres_info *info)
{
    const unsigned char *p = buffer;
    bcres_info result = {{0}};
    uint64_t data;
    rom3ds_result status;
    int type;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    status = open_container(p, &size, &data);
    for (type = 0; status == ROM3DS_OK && type < BCRES_TYPE_COUNT; type++)
        status = walk_dictionary(p, size, data, (bcres_type)type, NULL, NULL,
                                 &result.counts[type]);
    if (status == ROM3DS_OK) *info = result;
    return status;
}

rom3ds_result bcres_list(const void *buffer, size_t size, bcres_type type,
                         bcres_object_callback callback, void *user)
{
    const unsigned char *p = buffer;
    uint64_t data;
    rom3ds_result status;

    if (!buffer || !callback || (unsigned)type >= BCRES_TYPE_COUNT)
        return ROM3DS_INVALID_ARGUMENT;
    status = open_container(p, &size, &data);
    if (status != ROM3DS_OK) return status;
    return walk_dictionary(p, size, data, type, callback, user, NULL);
}

rom3ds_result bcres_list_models(const void *buffer, size_t size,
                                bcres_model_callback callback, void *user)
{
    return bcres_list(buffer, size, BCRES_MODELS, callback, user);
}

const char *bcres_type_name(bcres_type type)
{
    static const char *const names[BCRES_TYPE_COUNT] = {
        "models", "textures", "luts", "materials", "shaders", "cameras",
        "lights", "fogs", "scenes", "skeletal-animations", "material-animations",
        "visibility-animations", "camera-animations", "light-animations",
        "fog-animations", "emitters"
    };
    return (unsigned)type < BCRES_TYPE_COUNT ? names[type] : "unknown";
}
