#include "3dseffect.h"
#include "3dscwav.h"
#include "3dscwsd.h"

#include <math.h>
#include <stdlib.h>

enum stage { ATTACK, HOLD, DECAY, SUSTAIN, RELEASE, FINISHED };

struct effect3ds {
    int16_t *samples;
    int16_t *loop_samples;
    uint32_t count, channels, rate, loop_start;
    int loops, wrapped;
    double position, pitch;
    double gain[2][2];
    uint64_t frame, release_frame, tick_phase;
    enum stage stage;
    double level, attack, decay, sustain, release;
    unsigned hold, hold_left;
};

static double rate_for(unsigned value)
{
    if (value == 127) return 65535.0;
    if (value == 126) return 24.0;
    return value < 50 ? (2.0 * value + 1.0) / 640.0 :
                        12.0 / (126.0 - value);
}

static double attack_for(unsigned value)
{
    static const unsigned high[] = {
        0, 1, 5, 14, 26, 38, 51, 63, 73, 84,
        92, 100, 109, 116, 123, 127, 132, 137, 143
    };
    unsigned v = value < 109 ? 255 - value : high[127 - value];
    return pow((double)v / 256.0, 0.2);
}

static int valid_settings(const csar_sound *sound, const cwsd_sound_settings *s)
{
    const cwsd_envelope *e = &s->envelope;
    return sound->volume <= 127 && sound->pan_mode <= 1 &&
           sound->pan_curve <= 8 && s->pan <= 127 &&
           s->main_send <= 127 && isfinite(s->pitch) && s->pitch > 0.0f &&
           s->pitch <= 256.0f && s->pitch >= 1.0f / 256.0f &&
           e->attack <= 127 && e->decay <= 127 && e->sustain <= 127 &&
           e->hold <= 127 && e->release <= 127;
}

static double pan_gain(double position, unsigned curve)
{
    unsigned shape = curve / 3, mode = curve % 3;
    double gain, center;
    if (shape == 0) {
        gain = sqrt(position);
        center = sqrt(0.5);
    } else if (shape == 1) {
        gain = sin(position * 1.5707963267948966);
        center = sqrt(0.5);
    } else {
        gain = position;
        center = 0.5;
    }
    if (mode) gain /= center;
    if (mode == 2 && gain > 1.0) gain = 1.0;
    return gain;
}

static rom3ds_result file_reference_result(rom3ds_result result)
{
    return result == ROM3DS_INVALID_ARGUMENT ? ROM3DS_INVALID_FORMAT : result;
}

static void set_gains(effect3ds *e, const csar_sound *sound,
                      const cwsd_sound_settings *settings)
{
    double pan = settings->pan <= 1 ? ((double)settings->pan - 63.0) / 63.0 :
                                     ((double)settings->pan - 64.0) / 63.0;
    double volume = (double)sound->volume * settings->main_send / (127.0 * 127.0);
    unsigned channel;

    for (channel = 0; channel < e->channels; ++channel) {
        double p = pan;
        if (e->channels == 2 && sound->pan_mode == 0)
            p += channel == 0 ? -1.0 : 1.0;
        if (p < -1.0) p = -1.0;
        if (p > 1.0) p = 1.0;
        e->gain[channel][0] = volume * pan_gain((1.0 - p) * 0.5, sound->pan_curve);
        e->gain[channel][1] = volume * pan_gain((1.0 + p) * 0.5, sound->pan_curve);
        if (e->channels == 2 && sound->pan_mode == 1)
            e->gain[channel][channel == 0 ? 1 : 0] = 0.0;
    }
}

rom3ds_result effect3ds_open(const csar_info *archive, uint32_t sound_index,
                             uint32_t duration_ms, size_t max_pcm_bytes,
                             effect3ds **out)
{
    csar_sound sound;
    csar_file file;
    cwsd_info wsd;
    cwsd_sound_settings settings;
    cwsd_wave_id wave;
    cwar_info war;
    cwav_info wav;
    cwav_decoder decoder;
    const unsigned char *data;
    size_t size, bytes, loop_bytes = 0, decoded;
    uint64_t decoded_bytes, loop_size = 0;
    uint32_t file_index, notes;
    effect3ds *effect;
    rom3ds_result r;

    if (!out) return ROM3DS_INVALID_ARGUMENT;
    *out = NULL;
    r = csar_sound_at(archive, sound_index, &sound);
    if (r != ROM3DS_OK) return r;
    if (sound.type != CSAR_SOUND_WAVE) return ROM3DS_UNSUPPORTED;
    r = csar_file_at(archive, sound.file_index, &file);
    if (r != ROM3DS_OK) return file_reference_result(r);
    if (!file.data || file.size > SIZE_MAX) return ROM3DS_UNSUPPORTED;
    r = cwsd_parse(file.data, (size_t)file.size, &wsd);
    if (r == ROM3DS_OK) r = cwsd_sound_settings_at(&wsd, sound.wave_sound_index, &settings);
    if (r == ROM3DS_OK) r = cwsd_note_count(&wsd, sound.wave_sound_index, &notes);
    if (r != ROM3DS_OK) return file_reference_result(r);
    if (!notes) return ROM3DS_INVALID_FORMAT;
    if (!valid_settings(&sound, &settings)) return ROM3DS_UNSUPPORTED;
    r = cwsd_note_wave(&wsd, sound.wave_sound_index, 0, &wave);
    if (r == ROM3DS_OK) r = csar_wave_archive_file(archive, wave.wave_archive_index, &file_index);
    if (r == ROM3DS_OK) r = csar_file_at(archive, file_index, &file);
    if (r != ROM3DS_OK) return file_reference_result(r);
    if (!file.data || file.size > SIZE_MAX) return ROM3DS_UNSUPPORTED;
    r = cwar_parse(file.data, (size_t)file.size, &war);
    if (r == ROM3DS_OK) r = cwar_wave(&war, wave.wave_index, &data, &size);
    if (r == ROM3DS_OK) r = cwav_parse(data, size, &wav);
    if (r != ROM3DS_OK) return file_reference_result(r);
    if (wav.channels > 2) return ROM3DS_UNSUPPORTED;
    if (!wav.sample_count || (wav.loops && wav.loop_start >= wav.sample_count))
        return ROM3DS_INVALID_FORMAT;
    if (wav.loops && !duration_ms) return ROM3DS_INVALID_ARGUMENT;
    if (wav.loops && wav.encoding == CWAV_DSP_ADPCM)
        loop_size = (uint64_t)(wav.sample_count - wav.loop_start) *
                    wav.channels * sizeof(int16_t);
    decoded_bytes = (uint64_t)wav.sample_count * wav.channels * sizeof(int16_t);
    if (decoded_bytes + loop_size > max_pcm_bytes)
        return ROM3DS_LIMIT_EXCEEDED;
    bytes = (size_t)decoded_bytes;
    loop_bytes = (size_t)loop_size;
    r = cwav_decoder_init(&wav, &decoder);
    if (r != ROM3DS_OK) return r;
    effect = calloc(1, sizeof(*effect));
    if (!effect) return ROM3DS_OUT_OF_MEMORY;
    effect->samples = malloc(bytes);
    if (!effect->samples) { free(effect); return ROM3DS_OUT_OF_MEMORY; }
    r = cwav_decoder_read(&decoder, effect->samples, wav.sample_count, &decoded);
    if (r != ROM3DS_OK || decoded != wav.sample_count) {
        effect3ds_close(effect);
        return r != ROM3DS_OK ? r : ROM3DS_INVALID_FORMAT;
    }
    if (loop_bytes) {
        effect->loop_samples = malloc(loop_bytes);
        if (!effect->loop_samples) {
            effect3ds_close(effect);
            return ROM3DS_OUT_OF_MEMORY;
        }
        r = cwav_decoder_seek_loop(&decoder);
        if (r == ROM3DS_OK)
            r = cwav_decoder_read(&decoder, effect->loop_samples,
                                  wav.sample_count - wav.loop_start, &decoded);
        if (r != ROM3DS_OK || decoded != wav.sample_count - wav.loop_start) {
            effect3ds_close(effect);
            return r != ROM3DS_OK ? r : ROM3DS_INVALID_FORMAT;
        }
    }
    effect->count = wav.sample_count;
    effect->channels = wav.channels;
    effect->rate = wav.sample_rate;
    effect->loop_start = wav.loop_start;
    effect->loops = wav.loops;
    effect->pitch = settings.pitch;
    effect->release_frame = duration_ms ?
        ((uint64_t)duration_ms * wav.sample_rate + 999) / 1000 : UINT64_MAX;
    effect->stage = ATTACK;
    effect->level = -904.0;
    effect->attack = attack_for(settings.envelope.attack);
    effect->decay = rate_for(settings.envelope.decay);
    effect->release = rate_for(settings.envelope.release);
    effect->sustain = settings.envelope.sustain ?
        fmax(-723.0, round(400.0 * log10(settings.envelope.sustain / 127.0))) :
        -723.0;
    effect->hold = ((unsigned)settings.envelope.hold + 1) *
                   ((unsigned)settings.envelope.hold + 1) / 4;
    set_gains(effect, &sound, &settings);
    *out = effect;
    return ROM3DS_OK;
}

static void tick(effect3ds *e)
{
    unsigned ms = 5, i;
    if (e->stage == ATTACK) {
        for (i = 0; i < ms; ++i) {
            e->level *= e->attack;
            if (e->level > -0.03125) {
                e->level = 0.0;
                e->hold_left = e->hold;
                e->stage = HOLD;
                break;
            }
        }
    } else if (e->stage == HOLD) {
        if (ms < e->hold_left) e->hold_left -= ms;
        else {
            ms -= e->hold_left;
            e->stage = DECAY;
            e->level -= e->decay * ms;
        }
    } else if (e->stage == DECAY) {
        e->level -= e->decay * ms;
    } else if (e->stage == RELEASE) {
        e->level -= e->release * ms;
        if (e->level <= -904.0) e->stage = FINISHED;
    }
    if (e->stage == DECAY && e->level <= e->sustain) {
        e->level = e->sustain;
        e->stage = SUSTAIN;
    }
}

uint32_t effect3ds_sample_rate(const effect3ds *effect)
{
    return effect ? effect->rate : 0;
}

rom3ds_result effect3ds_read(effect3ds *effect, int16_t *output,
                             size_t capacity_frames, size_t *frames_read)
{
    size_t written = 0;
    if (!frames_read) return ROM3DS_INVALID_ARGUMENT;
    *frames_read = 0;
    if (!effect || (capacity_frames && !output) ||
        capacity_frames > SIZE_MAX / (2 * sizeof(*output)))
        return ROM3DS_INVALID_ARGUMENT;
    while (written < capacity_frames && effect->stage != FINISHED) {
        uint32_t index, next, c, side;
        double fraction, amplitude, mixed[2] = {0.0, 0.0};
        if (effect->frame >= effect->release_frame && effect->stage != RELEASE)
            effect->stage = RELEASE;
        if (effect->frame == 0) tick(effect);
        while (effect->tick_phase >= effect->rate && effect->stage != FINISHED) {
            effect->tick_phase -= effect->rate;
            tick(effect);
        }
        if (effect->stage == FINISHED) break;
        if (effect->position >= effect->count) {
            if (!effect->loops) break;
            effect->position = effect->loop_start +
                fmod(effect->position - effect->loop_start, effect->count - effect->loop_start);
            effect->wrapped = 1;
        }
        index = (uint32_t)effect->position;
        fraction = effect->position - index;
        next = index + 1;
        if (next == effect->count) next = effect->loops ? effect->loop_start : index;
        amplitude = pow(10.0, effect->level / 200.0);
        for (c = 0; c < effect->channels; ++c) {
            double a = effect->loop_samples && effect->wrapped ?
                effect->loop_samples[(size_t)(index - effect->loop_start) * effect->channels + c] :
                effect->samples[(size_t)index * effect->channels + c];
            double b = effect->loop_samples &&
                (effect->wrapped || (effect->loops && index + 1 == effect->count)) ?
                effect->loop_samples[(size_t)(next - effect->loop_start) * effect->channels + c] :
                effect->samples[(size_t)next * effect->channels + c];
            for (side = 0; side < 2; ++side)
                mixed[side] += (a + (b - a) * fraction) * effect->gain[c][side] * amplitude;
        }
        for (side = 0; side < 2; ++side) {
            double sample = mixed[side];
            if (sample < -32768.0) sample = -32768.0;
            if (sample > 32767.0) sample = 32767.0;
            output[written * 2 + side] = (int16_t)lrint(sample);
        }
        effect->position += effect->pitch;
        ++effect->frame;
        effect->tick_phase += 200;
        ++written;
    }
    *frames_read = written;
    return ROM3DS_OK;
}

void effect3ds_close(effect3ds *effect)
{
    if (effect) {
        free(effect->samples);
        free(effect->loop_samples);
        free(effect);
    }
}
