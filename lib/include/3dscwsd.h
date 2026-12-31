#ifndef CWSD3DS_H
#define CWSD3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t sound_count;
    /* Refers into the buffer passed to cwsd_parse; do not modify. */
    const unsigned char *info;
    size_t info_size;
    uint64_t wave_ids;
    uint64_t sounds;
} cwsd_info;

typedef struct {
    /* Entry in the sound archive's wave archive table. */
    uint32_t wave_archive_index;
    /* Wave within that CWAR. */
    uint32_t wave_index;
} cwsd_wave_id;

typedef struct {
    uint8_t attack, decay, sustain, hold, release;
} cwsd_envelope;

typedef struct {
    /* Bits present in the file; optional values not listed below are not decoded. */
    uint32_t flags;
    uint8_t pan, surround_pan;
    float pitch;
    uint8_t main_send;
    /* Points into the CWSD buffer, or NULL when no sends were stored. */
    const unsigned char *aux_sends;
    uint8_t aux_send_count;
    cwsd_envelope envelope;
} cwsd_sound_settings;

/*
 * Parses a little-endian CWSD wave sound data file already read into memory,
 * such as one embedded in a CSAR sound archive. The buffer must outlive
 * `info`. Returns ROM3DS_INVALID_FORMAT for malformed or truncated input.
 */
rom3ds_result cwsd_parse(const void *buffer, size_t size, cwsd_info *info);

/* Gets the number of notes of sound `sound`, below info->sound_count. */
rom3ds_result cwsd_note_count(const cwsd_info *info, uint32_t sound,
                              uint32_t *count);

/* Gets the wave that note `note` of sound `sound` plays. */
rom3ds_result cwsd_note_wave(const cwsd_info *info, uint32_t sound,
                             uint32_t note, cwsd_wave_id *wave);

/* Gets the sound-level playback settings and documented defaults. */
rom3ds_result cwsd_sound_settings_at(const cwsd_info *info, uint32_t sound,
                                      cwsd_sound_settings *settings);

#ifdef __cplusplus
}
#endif
#endif
