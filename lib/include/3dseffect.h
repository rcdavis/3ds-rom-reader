#ifndef EFFECT3DS_H
#define EFFECT3DS_H

#include "3dscsar.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct effect3ds effect3ds;

/*
 * Opens a dry stereo rendering of a CSAR wave sound. The first CWSD note
 * selects the wave. A looping wave requires a nonzero hold duration in
 * milliseconds; after that duration the envelope releases. A duration of
 * zero lets a non-looping wave finish naturally.
 *
 * max_pcm_bytes bounds the decoded wave allocation. No archive buffer is
 * retained after success. This is an approximation, not hardware emulation:
 * resampling is linear and auxiliary effect buses are not rendered.
 */
rom3ds_result effect3ds_open(const csar_info *archive, uint32_t sound_index,
                             uint32_t duration_ms, size_t max_pcm_bytes,
                             effect3ds **out);
uint32_t effect3ds_sample_rate(const effect3ds *effect);

/* Reads interleaved stereo signed 16-bit samples; zero frames means EOF. */
rom3ds_result effect3ds_read(effect3ds *effect, int16_t *output,
                             size_t capacity_frames, size_t *frames_read);
void effect3ds_close(effect3ds *effect);

#ifdef __cplusplus
}
#endif
#endif
