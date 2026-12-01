#ifndef BCSTM3DS_H
#define BCSTM3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BCSTM_PCM8 = 0,
    BCSTM_PCM16,
    BCSTM_DSP_ADPCM,
    BCSTM_IMA_ADPCM
} bcstm_encoding;

typedef struct {
    bcstm_encoding encoding;
    int loops;
    uint32_t channels;
    uint32_t sample_rate;
    /* Frames per channel as declared by the header; a looping stream loops back
       from here to loop_start. */
    uint32_t sample_count;
    uint32_t loop_start;
    uint32_t block_count;
    /* Bytes per channel in every block but the last. */
    uint32_t block_size;
    /* Frames in every block but the last. */
    uint32_t block_samples;
    uint32_t last_block_size;
    uint32_t last_block_padded_size;
    /* Refers into the buffer passed to bcstm_parse; not decoded. */
    const unsigned char *data;
    size_t data_size;
    /* Internal references into the original CSTM, used to initialize a decoder. */
    const unsigned char *buffer;
    size_t size;
    uint64_t info_offset;
    uint64_t info_size;
} bcstm_info;

#define BCSTM_MAX_CHANNELS 16

/* Decoder state; initialize with bcstm_decoder_init and do not modify its fields. */
typedef struct {
    bcstm_info info;
    uint32_t position;
    int16_t coefficients[BCSTM_MAX_CHANNELS][16];
    int32_t history1[BCSTM_MAX_CHANNELS];
    int32_t history2[BCSTM_MAX_CHANNELS];
} bcstm_decoder;

/*
 * Parses the header of a little-endian CSTM (.bcstm) stream already read into
 * memory. `data` is the raw sample data: blocks are stored one after another
 * and each holds `block_size` bytes of every channel in turn. It is not
 * decoded. Returns ROM3DS_INVALID_FORMAT for malformed or truncated input.
 * `info` is zeroed on failure.
 */
rom3ds_result bcstm_parse(const void *buffer, size_t size, bcstm_info *info);
const char *bcstm_encoding_name(bcstm_encoding encoding);

/*
 * Initializes sequential PCM8, PCM16LE or DSP-ADPCM decoding. IMA ADPCM is
 * not yet supported. The input buffer must remain alive and unchanged.
 * Returns ROM3DS_INVALID_FORMAT if the encoded data cannot supply sample_count
 * frames, and ROM3DS_UNSUPPORTED for an unsupported encoding.
 */
rom3ds_result bcstm_decoder_init(const bcstm_info *info, bcstm_decoder *decoder);

/*
 * Reads up to capacity_frames into interleaved signed 16-bit samples in host
 * byte order. The output must hold capacity_frames * info.channels samples.
 * *frames_read is set even on a decoding error; zero frames means end of
 * stream. Calls do not loop automatically; initialize again to replay.
 */
rom3ds_result bcstm_decoder_read(bcstm_decoder *decoder, int16_t *output,
                                 size_t capacity_frames, size_t *frames_read);

#ifdef __cplusplus
}
#endif
#endif
