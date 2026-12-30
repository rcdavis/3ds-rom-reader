#include "3dsmobiclip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

static void check_pixels(const mobiclip_image *image)
{
    unsigned plane, x, y;
    CHECK(image->width == 16 && image->height == 16);
    for (plane = 0; plane < 3; ++plane) {
        unsigned width = plane ? 8 : 16;
        unsigned height = plane ? 8 : 16;
        CHECK(image->planes[plane] != NULL);
        for (y = 0; y < height; ++y) {
            const unsigned char *row = image->planes[plane] + y * image->strides[plane];
            for (x = 0; x < width; ++x) CHECK(row[x] == 1);
        }
    }
}

static int test_decoder(void)
{
    /* Encoded from three 16x16 zero-filled YUV420P frames. */
    static const unsigned char key[] = {
        0x01, 0xef, 0x83, 0x6b, 0x7e, 0xe0, 0x83, 0x6b,
        0x7e, 0xe0, 0x1f, 0x6c, 0xf3, 0x03, 0x00, 0x40
    };
    static const unsigned char predicted1[] = {0x00, 0x13};
    static const unsigned char predicted2[] = {0x00, 0x70};
    static const unsigned char invalid[] = {0};
    moflex_stream stream = {0};
    moflex_video_frame frame = {0};
    mobiclip_decoder *decoder = NULL;
    mobiclip_image image;
    rom3ds_result result;

    stream.type = MOFLEX_VIDEO;
    stream.width = stream.height = 16;
    CHECK(mobiclip_decoder_open(&stream, 255, &decoder) == ROM3DS_LIMIT_EXCEEDED && !decoder);
    stream.codec = 7;
    CHECK(mobiclip_decoder_open(&stream, 256, &decoder) == ROM3DS_UNSUPPORTED && !decoder);
    stream.codec = 0;
    result = mobiclip_decoder_open(&stream, 256, &decoder);
    if (result == ROM3DS_UNSUPPORTED) {
        fprintf(stderr, "FFmpeg was built without the Mobiclip decoder\n");
        return 77;
    }
    CHECK(result == ROM3DS_OK && decoder);
    frame.stream = stream;
    frame.data = key;
    frame.size = sizeof key;
    CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_OK);
    check_pixels(&image);
    frame.data = predicted1;
    frame.size = sizeof predicted1;
    CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_OK);
    check_pixels(&image);
    frame.data = predicted2;
    frame.size = sizeof predicted2;
    CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_OK);
    check_pixels(&image);
    frame.stream.id = 1;
    CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_UNSUPPORTED);
    frame.stream = stream;
    CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_UNSUPPORTED);
    mobiclip_decoder_close(decoder);
    CHECK(mobiclip_decoder_open(&stream, 256, &decoder) == ROM3DS_OK);
    frame.data = invalid;
    frame.size = sizeof invalid;
    CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_INVALID_FORMAT);
    CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_INVALID_FORMAT);
    mobiclip_decoder_close(decoder);
    return 0;
}

struct rom_test {
    rom3ds *rom;
    rom3ds_entry file;
    int found;
};

static rom3ds_result read_rom(void *user, uint64_t offset, void *buffer, size_t size)
{
    struct rom_test *test = user;
    return rom3ds_read(test->rom, &test->file, offset, buffer, size);
}

static int visit(const rom3ds_entry *entry, void *user)
{
    struct rom_test *test = user;
    size_t name_length = strlen(entry->name);
    moflex_reader reader;
    moflex_video_assembler *assembler;
    mobiclip_decoder *decoder = NULL;
    moflex_video_frame frame;
    mobiclip_image image;
    unsigned count = 0, stream_id = 256;
    int available;

    if (entry->type == ROM3DS_DIRECTORY) {
        CHECK(rom3ds_list(test->rom, entry->directory, visit, test) == ROM3DS_OK);
        return test->found;
    }
    if (name_length < 7 || strcmp(entry->name + name_length - 7, ".moflex")) return 0;
    test->file = *entry;
    CHECK(moflex_open(&reader, entry->size, read_rom, test) == ROM3DS_OK);
    for (unsigned i = 0; i < 256; ++i) {
        if (reader.present[i] && (reader.streams[i].type == MOFLEX_VIDEO ||
                                  reader.streams[i].type == MOFLEX_VIDEO_STEREO) &&
            reader.streams[i].codec == 0) {
            stream_id = i;
            break;
        }
    }
    if (stream_id == 256) return 0;
    CHECK(mobiclip_decoder_open(&reader.streams[stream_id], 4096 * 4096, &decoder) == ROM3DS_OK);
    CHECK(moflex_video_assembler_open(&reader, 16 * 1024 * 1024, &assembler) == ROM3DS_OK);
    while (count < 50) {
        CHECK(moflex_video_assembler_next(assembler, &frame, &available) == ROM3DS_OK);
        if (!available) break;
        if (frame.stream.id != stream_id) continue;
        CHECK(mobiclip_decoder_decode(decoder, &frame, &image) == ROM3DS_OK);
        CHECK(image.planes[0] && image.planes[1] && image.planes[2]);
        ++count;
    }
    CHECK(count > 0);
    printf("Decoded %u frames from %s\n", count, entry->name);
    moflex_video_assembler_close(assembler);
    mobiclip_decoder_close(decoder);
    test->found = 1;
    return 1;
}

int main(int argc, char **argv)
{
    if (argc == 1) {
        return test_decoder();
    } else if (argc == 2) {
        struct rom_test test = {0};
        CHECK(rom3ds_open(argv[1], &test.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(test.rom, ROM3DS_ROOT, visit, &test) == ROM3DS_OK);
        CHECK(test.found);
        rom3ds_close(test.rom);
    } else {
        fprintf(stderr, "Usage: %s [rom]\n", argv[0]);
        return 1;
    }
    return 0;
}
