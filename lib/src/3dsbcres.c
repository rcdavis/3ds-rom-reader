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

rom3ds_result bcres_list_models(const void *buffer, size_t size,
                                bcres_model_callback callback, void *user)
{
    const unsigned char *p = buffer;
    uint64_t header, dict, object, name;
    uint32_t count, i;

    if (!buffer || !callback) return ROM3DS_INVALID_ARGUMENT;
    if (size < 0x14 || memcmp(p, "CGFX", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = (uint64_t)p[6] | (uint64_t)p[7] << 8;
    if (header < 0x14 || u32(p + 0xc) > size || u32(p + 0xc) < header)
        return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);

    if (!fits(header, 0x18, size) || memcmp(p + header, "DATA", 4) != 0)
        return ROM3DS_INVALID_FORMAT;
    /* The first dictionary of the DATA block holds the models. */
    count = u32(p + header + 8);
    if (count == 0) return ROM3DS_OK;
    if (!resolve(p, size, header + 0xc, &dict) || !fits(dict, 0x1c, size) ||
        memcmp(p + dict, "DICT", 4) != 0 || u32(p + dict + 8) != count ||
        !fits(dict + 0x1c, (uint64_t)count * 16, size))
        return ROM3DS_INVALID_FORMAT;

    for (i = 0; i < count; i++) {
        uint64_t entry = dict + 0x1c + (uint64_t)i * 16;
        if (!resolve(p, size, entry + 0xc, &object) || !fits(object, 0x10, size) ||
            memcmp(p + object + 4, "CMDL", 4) != 0 ||
            !resolve(p, size, object + 0xc, &name) ||
            !memchr(p + name, '\0', size - (size_t)name))
            return ROM3DS_INVALID_FORMAT;
        if (callback((const char *)p + name, user)) break;
    }
    return ROM3DS_OK;
}
