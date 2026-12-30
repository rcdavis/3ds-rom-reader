#include "3dsmoflex.h"

#include <stdlib.h>
#include <string.h>

static int fits(uint64_t at, uint64_t length, uint64_t end)
{
    return at <= end && length <= end - at;
}

static rom3ds_result take(moflex_reader *r, uint64_t limit, void *out, size_t count)
{
    rom3ds_result result;
    if (!fits(r->cursor, count, limit) || !fits(r->cursor, count, r->size))
        return ROM3DS_INVALID_FORMAT;
    result = r->read(r->user, r->cursor, out, count);
    if (result == ROM3DS_OK) r->cursor += count;
    return result;
}

static uint32_t be16(const unsigned char *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

static uint64_t be64(const unsigned char *p)
{
    uint64_t v = 0;
    unsigned i;
    for (i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

static rom3ds_result varint(moflex_reader *r, uint64_t end, uint32_t *value)
{
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < 4; ++i) {
        unsigned char c;
        rom3ds_result result = take(r, end, &c, 1);
        if (result != ROM3DS_OK) return result;
        if (i == 3) {
            *value = (v << 7) | c;
            return ROM3DS_OK;
        }
        v = (v << 7) | (c & 0x7f);
        if (!(c & 0x80)) {
            *value = v;
            return ROM3DS_OK;
        }
    }
    return ROM3DS_INVALID_FORMAT;
}

static rom3ds_result sync_block(moflex_reader *r, uint64_t start)
{
    unsigned char header[14];
    uint64_t end;
    rom3ds_result result;
    result = take(r, r->size, header, sizeof header);
    if (result != ROM3DS_OK) return result;
    if (header[0] != 0x4c || header[1] != 0x32) return ROM3DS_INVALID_FORMAT;
    r->timestamp = be64(header + 4);
    r->block_size = be16(header + 12) + 1;
    if (r->block_size < sizeof header + 3)
        return ROM3DS_INVALID_FORMAT;
    end = r->block_size > r->size - start ? r->size : start + r->block_size;
    for (;;) {
        uint32_t type, length;
        unsigned char bytes[13];
        moflex_stream stream;
        result = varint(r, end, &type);
        if (result != ROM3DS_OK) return result;
        result = varint(r, end, &length);
        if (result != ROM3DS_OK) return result;
        if (!fits(r->cursor, length, end)) return ROM3DS_INVALID_FORMAT;
        if (type == 0) {
            r->cursor += length;
            break;
        }
        if ((type == 1 && length < 12) || (type == 2 && length < 6) ||
            (type == 3 && length < 13) || (type == 4 && length < 2))
            return ROM3DS_INVALID_FORMAT;
        if (!length) continue;
        memset(&stream, 0, sizeof stream);
        result = take(r, end, bytes, length < sizeof bytes ? length : sizeof bytes);
        if (result != ROM3DS_OK) return result;
        if (length > sizeof bytes) r->cursor += length - sizeof bytes;
        stream.id = bytes[0];
        stream.descriptor_type = type;
        stream.type = type <= 4 ? (moflex_stream_type)type : MOFLEX_OTHER;
        if (type == 1 || type == 3) {
            stream.codec = bytes[1];
            stream.timebase_den = be16(bytes + 2);
            stream.timebase_num = be16(bytes + 4);
            stream.width = be16(bytes + 6);
            stream.height = be16(bytes + 8);
            if (type == 3) stream.stereo_layout = bytes[12];
        } else if (type == 2) {
            stream.codec = bytes[1];
            stream.sample_rate = ((uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 8 |
                                  bytes[4]) + 1;
            stream.channels = (uint32_t)bytes[5] + 1;
        }
        if (!r->present[stream.id]) ++r->stream_count;
        r->present[stream.id] = 1;
        r->streams[stream.id] = stream;
    }
    return ROM3DS_OK;
}

rom3ds_result moflex_open(moflex_reader *reader, uint64_t size,
                          moflex_read_callback read, void *user)
{
    rom3ds_result result;
    if (!reader || !read) return ROM3DS_INVALID_ARGUMENT;
    memset(reader, 0, sizeof *reader);
    reader->read = read;
    reader->user = user;
    reader->size = size;
    result = sync_block(reader, 0);
    if (result != ROM3DS_OK) {
        memset(reader, 0, sizeof *reader);
        return result;
    }
    reader->cursor = 0;
    return ROM3DS_OK;
}

typedef struct {
    moflex_reader *reader;
    uint64_t end;
    unsigned byte, remaining;
} bit_reader;

static rom3ds_result bits(bit_reader *b, unsigned count, uint32_t *value)
{
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < count; ++i) {
        if (!b->remaining) {
            unsigned char byte;
            rom3ds_result result = take(b->reader, b->end, &byte, 1);
            if (result != ROM3DS_OK) return result;
            b->byte = byte;
            b->remaining = 8;
        }
        --b->remaining;
        if (i + 32 >= count) v = (v << 1) | ((b->byte >> b->remaining) & 1);
    }
    *value = v;
    return ROM3DS_OK;
}

static rom3ds_result bit_length(bit_reader *b, unsigned *length)
{
    uint32_t bit;
    unsigned n = 1;
    rom3ds_result result;
    do {
        result = bits(b, 1, &bit);
        if (result != ROM3DS_OK) return result;
        if (!bit && ++n > 32) return ROM3DS_INVALID_FORMAT;
    } while (!bit);
    *length = n;
    return ROM3DS_OK;
}

rom3ds_result moflex_next(moflex_reader *r, moflex_fragment *fragment, int *available)
{
    rom3ds_result result;
    if (!r || !fragment || !available || !r->read) return ROM3DS_INVALID_ARGUMENT;
    *available = 0;
    for (;;) {
        if (!r->in_block) {
            uint64_t start = r->cursor;
            unsigned char marker[2], flag;
            if (start == r->size) return ROM3DS_OK;
            result = take(r, r->size, marker, 2);
            if (result != ROM3DS_OK) return result;
            r->cursor = start;
            if (marker[0] == 0x4c && marker[1] == 0x32) {
                result = sync_block(r, start);
                if (result != ROM3DS_OK) return result;
            } else if (!r->block_size) {
                return ROM3DS_INVALID_FORMAT;
            }

            r->block_end = r->block_size > r->size - start ? r->size : start + r->block_size;
            result = take(r, r->block_end, &flag, 1);
            if (result != ROM3DS_OK) return result;
            r->flags = flag;
            if (flag & 2) {
                unsigned char extra[2];
                result = take(r, r->block_end, extra, 2);
                if (result != ROM3DS_OK) return result;
            }
            r->in_block = 1;
        }
        if (r->cursor < r->block_end) {
            unsigned char first;
            result = take(r, r->block_end, &first, 1);
            if (result != ROM3DS_OK) return result;
            if (first) {
                bit_reader b;
                uint32_t stream, end_frame, ignored, size;
                unsigned count;
                --r->cursor;
                memset(&b, 0, sizeof b);
                b.reader = r;
                b.end = r->block_end;
                result = bit_length(&b, &count);
                if (result == ROM3DS_OK) result = bits(&b, count, &stream);
                if (result == ROM3DS_OK) result = bits(&b, 1, &end_frame);
                if (result != ROM3DS_OK) return result;
                if (stream > 255 || !r->present[stream]) return ROM3DS_INVALID_FORMAT;
                if (end_frame) {
                    result = bit_length(&b, &count);
                    if (result == ROM3DS_OK) result = bits(&b, count, &ignored);
                    if (result == ROM3DS_OK) result = bits(&b, 1, &ignored);
                    if (result == ROM3DS_OK) result = bit_length(&b, &count);
                    if (result == ROM3DS_OK) result = bits(&b, count * 2 + 26, &ignored);
                    if (result != ROM3DS_OK) return result;
                }
                result = bits(&b, 13, &size);
                if (result != ROM3DS_OK) return result;
                ++size;
                if (!fits(r->cursor, size, r->block_end)) return ROM3DS_INVALID_FORMAT;
                fragment->stream_id = (uint8_t)stream;
                fragment->end_frame = (int)end_frame;
                fragment->offset = r->cursor;
                fragment->size = size;
                fragment->block_timestamp = r->timestamp;
                r->cursor += size;
                *available = 1;
                return ROM3DS_OK;
            }
        }
        if (!(r->flags & 1)) r->cursor = r->block_end;
        r->in_block = 0;
    }
}

typedef struct {
    unsigned char *data;
    size_t size, capacity;
    moflex_stream stream;
    uint64_t first_timestamp;
} video_pending;

struct moflex_video_assembler {
    moflex_reader *reader;
    size_t limit, allocated;
    video_pending pending[256];
    unsigned char *returned;
    size_t returned_capacity;
    rom3ds_result error;
};

rom3ds_result moflex_video_assembler_open(moflex_reader *reader, size_t max_buffered_bytes,
                                          moflex_video_assembler **out)
{
    moflex_video_assembler *assembler;
    if (!out) return ROM3DS_INVALID_ARGUMENT;
    *out = NULL;
    if (!reader || !reader->read || !max_buffered_bytes) return ROM3DS_INVALID_ARGUMENT;
    assembler = calloc(1, sizeof *assembler);
    if (!assembler) return ROM3DS_OUT_OF_MEMORY;
    assembler->reader = reader;
    assembler->limit = max_buffered_bytes;
    *out = assembler;
    return ROM3DS_OK;
}

rom3ds_result moflex_video_assembler_next(moflex_video_assembler *a,
                                          moflex_video_frame *frame, int *available)
{
    moflex_fragment fragment;
    rom3ds_result result;
    int found;

    if (!a || !frame || !available) return ROM3DS_INVALID_ARGUMENT;
    *available = 0;
    memset(frame, 0, sizeof *frame);
    if (a->error != ROM3DS_OK) return a->error;
    free(a->returned);
    a->returned = NULL;
    a->allocated -= a->returned_capacity;
    a->returned_capacity = 0;
    for (;;) {
        video_pending *p;
        const moflex_stream *stream;
        size_t required, capacity, maximum;
        unsigned char *data;

        result = moflex_next(a->reader, &fragment, &found);
        if (result != ROM3DS_OK) break;
        if (!found) {
            unsigned i;
            for (i = 0; i < 256; ++i) {
                if (a->pending[i].size) {
                    result = ROM3DS_INVALID_FORMAT;
                    break;
                }
            }
            break;
        }
        p = &a->pending[fragment.stream_id];
        stream = &a->reader->streams[fragment.stream_id];
        if (stream->type != MOFLEX_VIDEO && stream->type != MOFLEX_VIDEO_STEREO) {
            if (p->size) {
                result = ROM3DS_INVALID_FORMAT;
                break;
            }
            continue;
        }
        if (!p->size) {
            p->stream = *stream;
            p->first_timestamp = fragment.block_timestamp;
        }
        maximum = a->limit - (a->allocated - p->capacity);
        if (fragment.size > maximum - p->size) {
            result = ROM3DS_LIMIT_EXCEEDED;
            break;
        }
        required = p->size + fragment.size;
        if (required > p->capacity) {
            capacity = p->capacity ? p->capacity : required;
            while (capacity < required) {
                if (capacity > maximum / 2) {
                    capacity = maximum;
                    break;
                }
                capacity *= 2;
            }
            data = realloc(p->data, capacity);
            if (!data) {
                result = ROM3DS_OUT_OF_MEMORY;
                break;
            }
            a->allocated += capacity - p->capacity;
            p->data = data;
            p->capacity = capacity;
        }
        result = a->reader->read(a->reader->user, fragment.offset,
                                 p->data + p->size, fragment.size);
        if (result != ROM3DS_OK) break;
        p->size = required;
        if (fragment.end_frame) {
            frame->stream = p->stream;
            frame->data = p->data;
            frame->size = p->size;
            frame->first_block_timestamp = p->first_timestamp;
            frame->last_block_timestamp = fragment.block_timestamp;
            a->returned = p->data;
            a->returned_capacity = p->capacity;
            memset(p, 0, sizeof *p);
            *available = 1;
            return ROM3DS_OK;
        }
    }
    a->error = result;
    return result;
}

void moflex_video_assembler_close(moflex_video_assembler *assembler)
{
    unsigned i;
    if (!assembler) return;
    for (i = 0; i < 256; ++i) free(assembler->pending[i].data);
    free(assembler->returned);
    free(assembler);
}
