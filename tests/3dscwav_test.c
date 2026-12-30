#include "3dscsar.h"
#include "3dscwav.h"
#include "3dscwsd.h"
#include "cwav_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

static int first_file(const csar_file *file, void *user)
{
    *(csar_file *)user = *file;
    return 1;
}

static void test_archive(void)
{
    unsigned char b[CSAR_FIXTURE_SIZE];
    csar_info sounds;
    csar_file file = {0};
    cwar_info waves;
    const unsigned char *data;
    size_t size, frames;
    cwav_info info;
    cwav_decoder decoder;
    int16_t samples[4];

    csar_wave_fixture(b);
    CHECK(csar_parse(b, sizeof b, &sounds) == ROM3DS_OK);
    CHECK(csar_list_files(&sounds, first_file, &file) == ROM3DS_OK);
    CHECK(cwar_parse(file.data, (size_t)file.size, &waves) == ROM3DS_OK);
    CHECK(waves.wave_count == 1);
    CHECK(cwar_wave(&waves, 1, &data, &size) == ROM3DS_INVALID_ARGUMENT);
    CHECK(cwar_wave(&waves, 0, &data, &size) == ROM3DS_OK);
    CHECK(cwav_parse(data, size, &info) == ROM3DS_OK);
    CHECK(info.sample_rate == 22050 && info.channels == 1 && !info.loops);
    CHECK(cwav_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(cwav_decoder_read(&decoder, samples, 2, &frames) == ROM3DS_OK);
    CHECK(frames == 2 && samples[0] == 100 && samples[1] == -2);
    CHECK(cwav_decoder_read(&decoder, samples, 4, &frames) == ROM3DS_OK);
    CHECK(frames == 1 && samples[0] == 32767);

    /* A wave reaching outside the FILE block. */
    wav_put32(b + 0xc8 + 0x54, CWAV_FIXTURE_SIZE + 1);
    CHECK(cwar_wave(&waves, 0, &data, &size) == ROM3DS_INVALID_FORMAT);
    /* A count larger than the INFO block. */
    wav_put32(b + 0xc8 + 0x48, 0x20000000);
    CHECK(cwar_parse(file.data, (size_t)file.size, &waves) == ROM3DS_INVALID_FORMAT);
}

static void test_names(void)
{
    unsigned char b[NAMED_CSAR_FIXTURE_SIZE];
    csar_info sounds;
    csar_sound sound;
    csar_file file;
    cwsd_info data;
    cwsd_wave_id wave;
    uint32_t notes, archive;

    csar_named_fixture(b);
    CHECK(csar_parse(b, sizeof b, &sounds) == ROM3DS_OK);
    CHECK(csar_sound_at(&sounds, 1, &sound) == ROM3DS_OK);
    CHECK(sound.type == CSAR_SOUND_WAVE && strcmp(sound.name, "SE_A") == 0);
    CHECK(sound.file_index == 1 && sound.wave_sound_index == 0);
    CHECK(csar_sound_at(&sounds, 2, &sound) == ROM3DS_INVALID_ARGUMENT);
    CHECK(csar_file_at(&sounds, 1, &file) == ROM3DS_OK);
    CHECK(cwsd_parse(file.data, (size_t)file.size, &data) == ROM3DS_OK);
    CHECK(data.sound_count == 1);
    CHECK(cwsd_note_count(&data, 0, &notes) == ROM3DS_OK && notes == 1);
    CHECK(cwsd_note_count(&data, 1, &notes) == ROM3DS_INVALID_ARGUMENT);
    CHECK(cwsd_note_wave(&data, 0, 1, &wave) == ROM3DS_INVALID_ARGUMENT);
    CHECK(cwsd_note_wave(&data, 0, 0, &wave) == ROM3DS_OK);
    CHECK(wave.wave_archive_index == 0 && wave.wave_index == 0);
    CHECK(csar_wave_archive_file(&sounds, 0, &archive) == ROM3DS_OK && archive == 0);

    /* A note naming a wave ID that does not exist. */
    wav_put32(b + 0x188 + CWAR_FIXTURE_SIZE + 0x20 + 0x54, 1);
    CHECK(cwsd_note_wave(&data, 0, 0, &wave) == ROM3DS_INVALID_FORMAT);
    /* A name index past the table, then a string without its terminator. */
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x18, 2);
    CHECK(csar_sound_at(&sounds, 0, &sound) == ROM3DS_INVALID_FORMAT);
    wav_put32(b + 0x40 + 0x30, 4);
    CHECK(csar_sound_at(&sounds, 1, &sound) == ROM3DS_INVALID_FORMAT);
    /* A string count larger than the block. */
    wav_put32(b + 0x40 + 0x18, 0x20000000);
    CHECK(csar_parse(b, sizeof b, &sounds) == ROM3DS_INVALID_FORMAT);
}

static void test_dsp(void)
{
    unsigned char b[CWAV_FIXTURE_SIZE];
    cwav_info info;
    cwav_decoder decoder;
    int16_t samples[3];
    size_t frames;

    cwav_fixture(b);
    b[0x48] = CWAV_DSP_ADPCM;
    b[0x7c + 1] = 8;       /* coefficient 0 = 2048 */
    b[0x7c + 0x22] = 10;   /* initial history */
    b[0xc8] = 0;
    b[0xc9] = 0x1f;        /* nibbles 1, -1 */
    b[0xca] = 0x70;        /* nibble 7 */
    CHECK(cwav_parse(b, sizeof b, &info) == ROM3DS_OK);
    CHECK(cwav_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(cwav_decoder_read(&decoder, samples, 3, &frames) == ROM3DS_OK);
    CHECK(frames == 3 && samples[0] == 11 && samples[1] == 10 && samples[2] == 17);

    b[0xc8] = 0x80;        /* predictor index out of range */
    CHECK(cwav_decoder_init(&info, &decoder) == ROM3DS_OK);
    CHECK(cwav_decoder_read(&decoder, samples, 3, &frames) == ROM3DS_INVALID_FORMAT);
    CHECK(frames == 0);
}

static void test_invalid(void)
{
    unsigned char b[CWAV_FIXTURE_SIZE];
    cwav_info info;
    cwav_decoder decoder;

    cwav_fixture(b);
    CHECK(cwav_parse(b, sizeof b - 1, &info) == ROM3DS_INVALID_FORMAT);
    wav_put32(b + 0x6c, 0x19);    /* samples start outside DATA */
    CHECK(cwav_parse(b, sizeof b, &info) == ROM3DS_INVALID_FORMAT);

    cwav_fixture(b);
    wav_put32(b + 0x54, 13);      /* more frames than DATA holds */
    CHECK(cwav_parse(b, sizeof b, &info) == ROM3DS_OK);
    CHECK(cwav_decoder_init(&info, &decoder) == ROM3DS_INVALID_FORMAT);

    cwav_fixture(b);
    b[0x48] = CWAV_IMA_ADPCM;
    CHECK(cwav_parse(b, sizeof b, &info) == ROM3DS_OK);
    CHECK(cwav_decoder_init(&info, &decoder) == ROM3DS_UNSUPPORTED);
}

int main(void)
{
    test_archive();
    test_names();
    test_dsp();
    test_invalid();
    return 0;
}
