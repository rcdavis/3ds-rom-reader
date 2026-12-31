#ifndef CWAV3DS_H
#define CWAV3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CWAV_PCM8 = 0,
    CWAV_PCM16,
    CWAV_DSP_ADPCM,
    CWAV_IMA_ADPCM
} cwav_encoding;

#define CWAV_MAX_CHANNELS 16

typedef struct {
    cwav_encoding encoding;
    int loops;
    uint32_t channels;
    uint32_t sample_rate;
    /* Frames per channel; a looping wave loops back from here to loop_start. */
    uint32_t sample_count;
    uint32_t loop_start;
    /* Encoded samples of each channel, inside the buffer passed to cwav_parse.
       data_size is the number of bytes available from that point. */
    const unsigned char *data[CWAV_MAX_CHANNELS];
    size_t data_size[CWAV_MAX_CHANNELS];
    /* Initial DSP-ADPCM state; zero for other encodings. */
    int16_t coefficients[CWAV_MAX_CHANNELS][16];
    int16_t history1[CWAV_MAX_CHANNELS];
    int16_t history2[CWAV_MAX_CHANNELS];
    /* DSP-ADPCM state at the loop start, when looping. */
    int16_t loop_history1[CWAV_MAX_CHANNELS];
    int16_t loop_history2[CWAV_MAX_CHANNELS];
    uint16_t loop_predictor_scale[CWAV_MAX_CHANNELS];
} cwav_info;

/* Decoder state; initialize with cwav_decoder_init and do not modify its fields. */
typedef struct {
    cwav_info info;
    uint32_t position;
    int32_t history1[CWAV_MAX_CHANNELS];
    int32_t history2[CWAV_MAX_CHANNELS];
    int loop_context;
} cwav_decoder;

typedef struct {
    uint32_t wave_count;
    /* Refer into the buffer passed to cwar_parse. */
    const unsigned char *info;
    size_t info_size;
    const unsigned char *file;
    size_t file_size;
} cwar_info;

/*
 * Parses a little-endian CWAR wave archive already read into memory, such as
 * one embedded in a CSAR sound archive. The buffer must outlive `info`.
 */
rom3ds_result cwar_parse(const void *buffer, size_t size, cwar_info *info);

/* Locates wave `index` (a CWAV file) inside the archive's buffer. */
rom3ds_result cwar_wave(const cwar_info *info, uint32_t index,
                        const unsigned char **data, size_t *size);

/*
 * Parses a little-endian CWAV (.bcwav) wave already read into memory. The
 * buffer must outlive `info`. Returns ROM3DS_INVALID_FORMAT for malformed or
 * truncated input. `info` is zeroed on failure.
 */
rom3ds_result cwav_parse(const void *buffer, size_t size, cwav_info *info);
const char *cwav_encoding_name(cwav_encoding encoding);

/*
 * Initializes sequential PCM8, PCM16LE or DSP-ADPCM decoding. IMA ADPCM
 * returns ROM3DS_UNSUPPORTED. Returns ROM3DS_INVALID_FORMAT if the encoded
 * data cannot supply sample_count frames.
 */
rom3ds_result cwav_decoder_init(const cwav_info *info, cwav_decoder *decoder);

/*
 * Reads up to capacity_frames into interleaved signed 16-bit samples in host
 * byte order. The output must hold capacity_frames * info.channels samples.
 * *frames_read is set even on a decoding error; zero frames means end of wave.
 * Calls do not loop automatically.
 */
rom3ds_result cwav_decoder_read(cwav_decoder *decoder, int16_t *output,
                                size_t capacity_frames, size_t *frames_read);
/* Restarts at the loop point, restoring the stored DSP-ADPCM loop context. */
rom3ds_result cwav_decoder_seek_loop(cwav_decoder *decoder);

#ifdef __cplusplus
}
#endif
#endif
