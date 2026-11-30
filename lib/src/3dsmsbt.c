#include "3dsmsbt.h"

#include <stdio.h>
#include <string.h>

#define HEADER_SIZE 0x20
#define SECTION_HEADER_SIZE 0x10

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t u16(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

rom3ds_result msbt_parse(const void *buffer, size_t size, msbt_info *info)
{
    const unsigned char *p = buffer;
    uint64_t offset = HEADER_SIZE, file_size;
    uint32_t sections, i, j, previous;
    int have_text = 0;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (size < HEADER_SIZE || memcmp(p, "MsgStdBn", 8) != 0 ||
        p[8] != 0xff || p[9] != 0xfe || p[0xc] > 1)
        return ROM3DS_INVALID_FORMAT;
    file_size = u32(p + 0x12);
    if (file_size > size || file_size < HEADER_SIZE) return ROM3DS_INVALID_FORMAT;
    size = (size_t)file_size;
    sections = u16(p + 0xe);

    for (i = 0; i < sections; i++) {
        uint64_t length;
        if (!fits(offset, SECTION_HEADER_SIZE, size)) return ROM3DS_INVALID_FORMAT;
        length = u32(p + offset + 4);
        if (!fits(offset + SECTION_HEADER_SIZE, length, size)) return ROM3DS_INVALID_FORMAT;
        if (memcmp(p + offset, "TXT2", 4) == 0 && !have_text) {
            info->text = p + offset + SECTION_HEADER_SIZE;
            info->text_size = (size_t)length;
            have_text = 1;
        } else if (memcmp(p + offset, "LBL1", 4) == 0 && !info->labels) {
            info->labels = p + offset + SECTION_HEADER_SIZE;
            info->labels_size = (size_t)length;
        }
        /* Sections are padded to 16 bytes. */
        offset = (offset + SECTION_HEADER_SIZE + length + 15) & ~(uint64_t)15;
    }
    if (!have_text || info->text_size < 4) goto invalid;

    info->message_count = u32(info->text);
    if (!fits(4, (uint64_t)info->message_count * 4, info->text_size)) goto invalid;
    previous = 4 + info->message_count * 4;
    for (j = 0; j < info->message_count; j++) {
        uint32_t start = u32(info->text + 4 + (size_t)j * 4);
        if (start < previous || start > info->text_size) goto invalid;
        previous = start;
    }
    info->utf8 = p[0xc] == 0;
    return ROM3DS_OK;

invalid:
    memset(info, 0, sizeof(*info));
    return ROM3DS_INVALID_FORMAT;
}

struct sink {
    char *out;
    size_t capacity;
    size_t length;
};

static void put(struct sink *sink, char c)
{
    if (sink->length + 1 < sink->capacity) sink->out[sink->length] = c;
    sink->length++;
}

static void put_code_point(struct sink *sink, uint32_t c)
{
    if (c < 0x80) {
        put(sink, (char)c);
    } else if (c < 0x800) {
        put(sink, (char)(0xc0 | c >> 6));
        put(sink, (char)(0x80 | (c & 0x3f)));
    } else if (c < 0x10000) {
        put(sink, (char)(0xe0 | c >> 12));
        put(sink, (char)(0x80 | (c >> 6 & 0x3f)));
        put(sink, (char)(0x80 | (c & 0x3f)));
    } else {
        put(sink, (char)(0xf0 | c >> 18));
        put(sink, (char)(0x80 | (c >> 12 & 0x3f)));
        put(sink, (char)(0x80 | (c >> 6 & 0x3f)));
        put(sink, (char)(0x80 | (c & 0x3f)));
    }
}

static void put_tag(struct sink *sink, uint32_t group, uint32_t type)
{
    char text[16];
    int n = snprintf(text, sizeof(text), "{%u.%u}", (unsigned)group, (unsigned)type);
    int i;
    for (i = 0; i < n; i++) put(sink, text[i]);
}

rom3ds_result msbt_message(const msbt_info *info, uint32_t index, char *out,
                           size_t capacity, size_t *length)
{
    struct sink sink;
    const unsigned char *p, *end;
    uint32_t start, stop;

    if (!info || !info->text || (!out && capacity)) return ROM3DS_INVALID_ARGUMENT;
    if (index >= info->message_count) return ROM3DS_INVALID_ARGUMENT;
    start = u32(info->text + 4 + (size_t)index * 4);
    stop = index + 1 < info->message_count
        ? u32(info->text + 4 + (size_t)(index + 1) * 4) : (uint32_t)info->text_size;
    p = info->text + start;
    end = info->text + stop;
    sink.out = out;
    sink.capacity = capacity;
    sink.length = 0;

    if (info->utf8) {
        while (p < end && *p) put(&sink, (char)*p++);
    } else {
        while (end - p >= 2) {
            uint32_t c = u16(p);
            p += 2;
            if (c == 0) break;
            if (c == 0x0e && end - p >= 6) {
                uint32_t group = u16(p), type = u16(p + 2), params = u16(p + 4);
                p += 6;
                put_tag(&sink, group, type);
                if ((uint64_t)(end - p) < params) break;
                p += params;
            } else if (c == 0x0f && end - p >= 4) {
                put_tag(&sink, u16(p), u16(p + 2));
                p += 4;
            } else if (c >= 0xd800 && c < 0xdc00 && end - p >= 2 &&
                       u16(p) >= 0xdc00 && u16(p) < 0xe000) {
                c = 0x10000 + ((c - 0xd800) << 10) + (u16(p) - 0xdc00);
                p += 2;
                put_code_point(&sink, c);
            } else {
                put_code_point(&sink, c);
            }
        }
    }
    if (capacity) sink.out[sink.length < capacity ? sink.length : capacity - 1] = '\0';
    if (length) *length = sink.length;
    return ROM3DS_OK;
}

rom3ds_result msbt_labels(const msbt_info *info, msbt_label_callback callback,
                          void *user)
{
    const unsigned char *p;
    uint32_t groups, g;

    if (!info || !callback) return ROM3DS_INVALID_ARGUMENT;
    if (!info->labels) return ROM3DS_OK;
    p = info->labels;
    if (info->labels_size < 4) return ROM3DS_INVALID_FORMAT;
    groups = u32(p);
    if (!fits(4, (uint64_t)groups * 8, info->labels_size)) return ROM3DS_INVALID_FORMAT;
    for (g = 0; g < groups; g++) {
        uint32_t count = u32(p + 4 + (size_t)g * 8);
        uint64_t at = u32(p + 8 + (size_t)g * 8), i;
        for (i = 0; i < count; i++) {
            uint64_t length, index;
            if (!fits(at, 1, info->labels_size)) return ROM3DS_INVALID_FORMAT;
            length = p[at];
            if (!fits(at + 1, length + 4, info->labels_size)) return ROM3DS_INVALID_FORMAT;
            index = u32(p + at + 1 + length);
            if (index >= info->message_count) return ROM3DS_INVALID_FORMAT;
            if (callback((const char *)p + at + 1, (size_t)length, (uint32_t)index, user))
                return ROM3DS_OK;
            at += 1 + length + 4;
        }
    }
    return ROM3DS_OK;
}
