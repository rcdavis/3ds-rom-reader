#ifndef DSPADPCM3DS_H
#define DSPADPCM3DS_H

#include <stdint.h>

/*
 * Decodes sample `position` of one channel. Data is a sequence of 8-byte
 * frames, each a predictor/scale byte and 14 nibbles. The caller must check
 * that the frame is in bounds and its predictor index is at most 7.
 */
static int16_t dsp_adpcm_sample_header(const unsigned char *data, uint32_t position,
                                       const int16_t coefficients[16],
                                       int32_t *history1, int32_t *history2,
                                       unsigned header)
{
    const unsigned char *frame = data + (size_t)(position / 14) * 8;
    uint32_t index = position % 14;
    unsigned byte = frame[1 + index / 2];
    int nibble = index % 2 ? byte & 15 : byte >> 4;
    int64_t v;

    if (nibble >= 8) nibble -= 16;
    v = (int64_t)nibble * (1 << (header & 15)) * 2048 + 1024 +
        (int64_t)coefficients[(header >> 4) * 2] * *history1 +
        (int64_t)coefficients[(header >> 4) * 2 + 1] * *history2;
    v = v >= 0 ? v / 2048 : -((-v + 2047) / 2048);
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    *history2 = *history1;
    *history1 = (int32_t)v;
    return (int16_t)v;
}

static int16_t dsp_adpcm_sample(const unsigned char *data, uint32_t position,
                                const int16_t coefficients[16],
                                int32_t *history1, int32_t *history2)
{
    unsigned header = data[(size_t)(position / 14) * 8];
    return dsp_adpcm_sample_header(data, position, coefficients, history1,
                                   history2, header);
}

#endif
