#include "3dsmoflex.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

struct memory { const unsigned char *data; size_t size; int fail; };

static rom3ds_result read_memory(void *user, uint64_t offset, void *buffer, size_t size)
{
    const struct memory *m = user;
    if (m->fail) return ROM3DS_IO_ERROR;
    if (offset > m->size || size > m->size - offset) return ROM3DS_IO_ERROR;
    memcpy(buffer, m->data + (size_t)offset, size);
    return ROM3DS_OK;
}

static void put_bits(unsigned char *p, unsigned *position, uint32_t value, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; ++i) {
        unsigned bit = count - i - 1;
        if (bit < 32 && ((value >> bit) & 1))
            p[*position / 8] |= (unsigned char)(0x80 >> (*position % 8));
        ++*position;
    }
}

static size_t packet(unsigned char *p, unsigned id, int end, const char *data, size_t size)
{
    unsigned pos = 0;
    put_bits(p, &pos, 1, 1);
    put_bits(p, &pos, id, 1);
    put_bits(p, &pos, (unsigned)end, 1);
    if (end) {
        put_bits(p, &pos, 1, 1);
        put_bits(p, &pos, 0, 1);
        put_bits(p, &pos, 0, 1);
        put_bits(p, &pos, 1, 1);
        put_bits(p, &pos, 0, 28);
    }
    put_bits(p, &pos, (uint32_t)size - 1, 13);
    pos = (pos + 7) / 8;
    memcpy(p + pos, data, size);
    return pos + size;
}

static void fixture(unsigned char *b)
{
    size_t at;
    memset(b, 0, 128);
    b[0] = 0x4c; b[1] = 0x32; b[13] = 63;
    b[14] = 1; b[15] = 12;
    b[16] = 0; b[17] = 0; b[18] = 0; b[19] = 30;
    b[20] = 0; b[21] = 1; b[22] = 1; b[23] = 0x90;
    b[24] = 0; b[25] = 0xf0;
    b[28] = 2; b[29] = 6;
    b[30] = 1; b[31] = 2; b[32] = 0; b[33] = 0xbb; b[34] = 0x7f; b[35] = 1;
    b[36] = 0; b[37] = 0;
    b[38] = 0;
    at = 39;
    at += packet(b + at, 0, 0, "abc", 3);
    at += packet(b + at, 1, 1, "xy", 2);
    CHECK(at < 64);
    b[64] = 0x4c; b[65] = 0x32; b[75] = 123; b[77] = 63;
    b[78] = 0; b[79] = 0;
    b[80] = 0;
    at = 81 + packet(b + 81, 0, 1, "def", 3);
    CHECK(at < 128);
}

static void test_fixture(void)
{
    unsigned char b[128];
    struct memory memory = {b, sizeof b, 0};
    moflex_reader r;
    moflex_fragment f;
    int available;
    fixture(b);
    CHECK(moflex_open(&r, sizeof b, read_memory, &memory) == ROM3DS_OK);
    CHECK(r.stream_count == 2 && r.present[0] && r.present[1]);
    CHECK(r.streams[0].type == MOFLEX_VIDEO && r.streams[0].width == 400 &&
          r.streams[0].height == 240 && r.streams[0].timebase_den == 30);
    CHECK(r.streams[1].type == MOFLEX_AUDIO && r.streams[1].sample_rate == 48000 &&
          r.streams[1].channels == 2);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && available);
    CHECK(f.stream_id == 0 && !f.end_frame && f.size == 3 &&
          memcmp(b + f.offset, "abc", 3) == 0);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && available);
    CHECK(f.stream_id == 1 && f.end_frame && f.size == 2 &&
          memcmp(b + f.offset, "xy", 2) == 0);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && available);
    CHECK(f.stream_id == 0 && f.end_frame && f.block_timestamp == 123 &&
          memcmp(b + f.offset, "def", 3) == 0);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && !available);

    fixture(b);
    memmove(b + 29, b + 28, 35);
    b[14] = 3; b[15] = 13; b[28] = 5;
    CHECK(moflex_open(&r, sizeof b, read_memory, &memory) == ROM3DS_OK);
    CHECK(r.streams[0].type == MOFLEX_VIDEO_STEREO && r.streams[0].stereo_layout == 5);
    fixture(b);
    memmove(b + 15, b + 14, 49);
    b[14] = 0x80; b[15] = 1;
    CHECK(moflex_open(&r, sizeof b, read_memory, &memory) == ROM3DS_OK);
    CHECK(r.stream_count == 2 && r.streams[0].width == 400);

    fixture(b);
    b[38] = 1;
    memmove(b + 53, b + 64, 64);
    memory.size = 117;
    CHECK(moflex_open(&r, memory.size, read_memory, &memory) == ROM3DS_OK);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && available && !f.end_frame);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && available && f.stream_id == 1);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && available &&
          f.stream_id == 0 && f.block_timestamp == 123);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_OK && !available);
    memory.size = sizeof b;

    fixture(b);
    b[15] = 2;
    CHECK(moflex_open(&r, sizeof b, read_memory, &memory) == ROM3DS_INVALID_FORMAT);
    fixture(b);
    CHECK(moflex_open(&r, 20, read_memory, &memory) == ROM3DS_INVALID_FORMAT);
    memory.fail = 1;
    CHECK(moflex_open(&r, sizeof b, read_memory, &memory) == ROM3DS_IO_ERROR);
    memory.fail = 0;
    fixture(b);
    CHECK(moflex_open(&r, 40, read_memory, &memory) == ROM3DS_OK);
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_INVALID_FORMAT);
    fixture(b);
    CHECK(moflex_open(&r, sizeof b, read_memory, &memory) == ROM3DS_OK);
    memory.fail = 1;
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_IO_ERROR);
    memory.fail = 0;
    CHECK(moflex_open(&r, sizeof b, read_memory, &memory) == ROM3DS_OK);
    b[39] = 0xff;
    CHECK(moflex_next(&r, &f, &available) == ROM3DS_INVALID_FORMAT);
}

struct walk {
    rom3ds *rom;
    rom3ds_entry file;
    unsigned files;
    uint64_t fragments;
};

static rom3ds_result read_rom(void *user, uint64_t offset, void *buffer, size_t size)
{
    struct walk *w = user;
    return rom3ds_read(w->rom, &w->file, offset, buffer, size);
}

static int visit(const rom3ds_entry *entry, void *user)
{
    struct walk *w = user;
    size_t n = strlen(entry->name);
    moflex_reader reader;
    moflex_fragment fragment;
    int available;
    uint8_t pending[256] = {0};
    uint64_t frames = 0, video_frames = 0;
    unsigned s;
    rom3ds_result result;
    if (entry->type == ROM3DS_DIRECTORY)
        return rom3ds_list(w->rom, entry->directory, visit, w) != ROM3DS_OK;
    if (n < 7 || strcmp(entry->name + n - 7, ".moflex") != 0) return 0;
    w->file = *entry;
    result = moflex_open(&reader, entry->size, read_rom, w);
    while (result == ROM3DS_OK) {
        result = moflex_next(&reader, &fragment, &available);
        if (result != ROM3DS_OK || !available) break;
        pending[fragment.stream_id] = !fragment.end_frame;
        if (fragment.end_frame) {
            ++frames;
            if (reader.streams[fragment.stream_id].type == MOFLEX_VIDEO ||
                reader.streams[fragment.stream_id].type == MOFLEX_VIDEO_STEREO)
                ++video_frames;
        }
        ++w->fragments;
    }
    for (s = 0; s < 256; ++s) CHECK(!pending[s]);
    CHECK(frames > 0 && video_frames > 0);
    if (result != ROM3DS_OK) {
        fprintf(stderr, "%s at %llu/%llu end=%llu block=%u flags=%u: %s\n", entry->name,
                (unsigned long long)reader.cursor, (unsigned long long)reader.size,
                (unsigned long long)reader.block_end, reader.block_size, reader.flags,
                rom3ds_error_string(result));
        exit(1);
    }
    ++w->files;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        struct walk w = {0};
        CHECK(rom3ds_open(argv[1], &w.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(w.rom, ROM3DS_ROOT, visit, &w) == ROM3DS_OK);
        printf("Parsed %u videos, %llu fragments\n", w.files, (unsigned long long)w.fragments);
        CHECK(w.files && w.fragments);
        rom3ds_close(w.rom);
    } else {
        test_fixture();
    }
    return 0;
}
