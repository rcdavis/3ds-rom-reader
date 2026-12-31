#include "3dscsar.h"
#include "3dscwav.h"
#include "3dscwsd.h"
#include "3dseffect.h"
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

    b[0x80 + 0x48 + 0x14 + 8] = 90;
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x14, 2);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x18, 0x0201);
    CHECK(csar_sound_at(&sounds, 0, &sound) == ROM3DS_OK);
    CHECK(sound.volume == 90 && sound.pan_mode == 1 && sound.pan_curve == 2);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x14, 3);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x18, 0);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x1c, 0x0301);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x10, 0x20);
    CHECK(csar_sound_at(&sounds, 0, &sound) == ROM3DS_OK);
    CHECK(strcmp(sound.name, "SE_B") == 0 &&
          sound.pan_mode == 1 && sound.pan_curve == 3);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x10, 0x1c);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x1c, 0);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x14, 1);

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

static void test_sound_settings(void)
{
    unsigned char b[0xc0] = {0};
    unsigned char *settings = b + 0x80;
    cwsd_info info;
    cwsd_sound_settings sound;

    cwsd_fixture(b);
    wav_put32(b + 0xc, sizeof b);
    wav_put32(b + 0x1c, sizeof b - 0x20);
    wav_put32(b + 0x50, 0x4901);
    wav_put32(b + 0x54, 0x30);
    CHECK(cwsd_parse(b, sizeof b, &info) == ROM3DS_OK);
    CHECK(cwsd_sound_settings_at(&info, 0, &sound) == ROM3DS_OK);
    CHECK(sound.flags == 0 && sound.pan == 64 && sound.surround_pan == 0);
    CHECK(sound.pitch == 1.0f && sound.main_send == 127 && sound.aux_sends == NULL);
    CHECK(sound.envelope.attack == 127 && sound.envelope.release == 127);
    CHECK(cwsd_sound_settings_at(&info, 1, &sound) == ROM3DS_INVALID_ARGUMENT);

    wav_put32(settings, 0x303);
    wav_put32(settings + 4, 0x2030);
    wav_put32(settings + 8, 0x3fc00000); /* 1.5 */
    wav_put32(settings + 12, 0x18);
    wav_put32(settings + 16, 0x20);
    settings[0x18] = 100;
    settings[0x19] = 2;
    settings[0x1a] = 7;
    settings[0x1b] = 8;
    wav_put32(settings + 0x24, 8);
    settings[0x28] = 1;
    settings[0x29] = 2;
    settings[0x2a] = 3;
    settings[0x2b] = 4;
    settings[0x2c] = 5;
    CHECK(cwsd_sound_settings_at(&info, 0, &sound) == ROM3DS_OK);
    CHECK(sound.pan == 48 && sound.surround_pan == 32 && sound.pitch == 1.5f);
    CHECK(sound.main_send == 100 && sound.aux_send_count == 2);
    CHECK(sound.aux_sends[0] == 7 && sound.aux_sends[1] == 8);
    CHECK(sound.envelope.attack == 1 && sound.envelope.decay == 2);
    CHECK(sound.envelope.sustain == 3 && sound.envelope.hold == 4 &&
          sound.envelope.release == 5);

    wav_put32(settings + 12, 0x3f);
    CHECK(cwsd_sound_settings_at(&info, 0, &sound) == ROM3DS_INVALID_FORMAT);
    wav_put32(settings + 12, 0x18);
    wav_put32(settings + 0x24, 0xffffffff);
    CHECK(cwsd_sound_settings_at(&info, 0, &sound) == ROM3DS_INVALID_FORMAT);
    wav_put32(b + 0x54, 0x6e);
    CHECK(cwsd_sound_settings_at(&info, 0, &sound) == ROM3DS_INVALID_FORMAT);
}

static void test_effect(void)
{
    unsigned char b[NAMED_CSAR_FIXTURE_SIZE];
    unsigned char *wsd = b + 0x188 + CWAR_FIXTURE_SIZE;
    unsigned char *wav = b + 0x188 + 0x68;
    csar_info archive;
    effect3ds *effect;
    int16_t samples[512];
    size_t frames, total;

    csar_named_fixture(b);
    CHECK(csar_parse(b, sizeof b, &archive) == ROM3DS_OK);
    CHECK(effect3ds_open(&archive, 0, 0, 1, &effect) == ROM3DS_LIMIT_EXCEEDED);
    wav_put32(wsd + 0x40, 4);
    CHECK(effect3ds_open(&archive, 0, 0, 1024, &effect) == ROM3DS_INVALID_FORMAT);
    wav_put32(wsd + 0x40, 0);
    CHECK(effect3ds_open(&archive, 0, 0, 1024, &effect) == ROM3DS_OK);
    CHECK(effect3ds_sample_rate(effect) == 22050);
    CHECK(effect3ds_read(effect, samples, 2, &frames) == ROM3DS_OK && frames == 2);
    CHECK(samples[0] == 71 && samples[1] == 71);
    CHECK(samples[2] == -1 && samples[3] == -1);
    CHECK(effect3ds_read(effect, samples, 256, &frames) == ROM3DS_OK && frames == 1);
    CHECK(samples[0] == 23170 && samples[1] == 23170);
    CHECK(effect3ds_read(effect, samples, 256, &frames) == ROM3DS_OK && frames == 0);
    effect3ds_close(effect);

    /* A left-panned sound at twice the source pitch. */
    wav_put32(wsd + 0x80, 3);
    wav_put32(wsd + 0x84, 0);
    wav_put32(wsd + 0x88, 0x40000000);
    CHECK(effect3ds_open(&archive, 0, 0, 1024, &effect) == ROM3DS_OK);
    CHECK(effect3ds_read(effect, samples, 256, &frames) == ROM3DS_OK && frames == 2);
    CHECK(samples[0] == 100 && samples[1] == 0);
    CHECK(samples[2] == 32767 && samples[3] == 0);
    effect3ds_close(effect);

    /* A center-normalized pan curve retains unity gain in the center. */
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x14, 2);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x18, 0x0100);
    wav_put32(wsd + 0x80, 0);
    CHECK(effect3ds_open(&archive, 0, 0, 1024, &effect) == ROM3DS_OK);
    CHECK(effect3ds_read(effect, samples, 1, &frames) == ROM3DS_OK && frames == 1);
    CHECK(samples[0] == 100 && samples[1] == 100);
    effect3ds_close(effect);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x14, 1);
    wav_put32(b + 0x80 + 0x48 + 0x14 + 0x18, 0);

    /* A loop must have an explicit hold time and stops after release. */
    wav_put32(wsd + 0x80, 0);
    wav[0x49] = 1;
    CHECK(effect3ds_open(&archive, 0, 0, 1024, &effect) == ROM3DS_INVALID_ARGUMENT);
    CHECK(effect3ds_open(&archive, 0, 1, 1024, &effect) == ROM3DS_OK);
    total = 0;
    do {
        CHECK(effect3ds_read(effect, samples, 17, &frames) == ROM3DS_OK);
        total += frames;
    } while (frames);
    CHECK(total >= 23 && total <= 134);
    effect3ds_close(effect);

    /* A DSP loop uses its stored history rather than the first-pass history. */
    wav[0x48] = CWAV_DSP_ADPCM;
    wav_put32(wav + 0x50, 1);
    wav[0x7d] = 8;
    wav[0x7c + 5] = 4;
    wav[0x7c + 0x22] = 10;
    wav[0x7c + 0x26] = 0x10;
    wav[0x7c + 0x28] = 20;
    wav[0xc8] = 0;
    wav[0xc9] = 0x1f;
    wav[0xca] = 0x70;
    CHECK(effect3ds_open(&archive, 0, 1, 1024, &effect) == ROM3DS_OK);
    CHECK(effect3ds_read(effect, samples, 5, &frames) == ROM3DS_OK && frames == 5);
    CHECK(samples[0] == 8 && samples[2] == 7 && samples[4] == 12);
    CHECK(samples[6] == 6 && samples[8] == 8);
    effect3ds_close(effect);
    wav[0x7c + 0x26] = 0x80;
    CHECK(effect3ds_open(&archive, 0, 1, 1024, &effect) == ROM3DS_INVALID_FORMAT);

    cwav_fixture(wav);
    wav[0x49] = 1;
    wav_put32(wsd + 0x80, 0x200);
    wav_put32(wsd + 0x84, 0x10);
    wav_put32(wsd + 0x94, 8);
    wsd[0x98] = wsd[0x99] = wsd[0x9a] = wsd[0x9b] = 127;
    wsd[0x9c] = 126;
    CHECK(effect3ds_open(&archive, 0, 10, 1024, &effect) == ROM3DS_OK);
    total = 0;
    do {
        CHECK(effect3ds_read(effect, samples, 256, &frames) == ROM3DS_OK);
        total += frames;
    } while (frames);
    CHECK(total >= 990 && total <= 1300);
    effect3ds_close(effect);

    wav_put32(wav + 0x4c, 10);
    CHECK(effect3ds_open(&archive, 0, 1, 1024, &effect) == ROM3DS_OK);
    CHECK(effect3ds_read(effect, samples, 256, &frames) == ROM3DS_OK && frames == 1);
    effect3ds_close(effect);

    wav[0x49] = 0;
    wav_put32(wsd + 0x80, 0x200);
    wav_put32(wsd + 0x84, 0x10);
    wav_put32(wsd + 0x94, 8);
    wsd[0x98] = 0;
    wsd[0x99] = wsd[0x9a] = wsd[0x9b] = wsd[0x9c] = 127;
    CHECK(effect3ds_open(&archive, 0, 0, 1024, &effect) == ROM3DS_OK);
    CHECK(effect3ds_read(effect, samples, 256, &frames) == ROM3DS_OK && frames == 3);
    CHECK(samples[4] < 100);
    effect3ds_close(effect);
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
    test_sound_settings();
    test_effect();
    test_dsp();
    test_invalid();
    return 0;
}
