#ifndef MOBICLIP3DS_H
#define MOBICLIP3DS_H

#include "3dsmoflex.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mobiclip_decoder mobiclip_decoder;

/* YUV420P planes in Y, U, V order; rows are separated by the signed stride.
   Chroma dimensions are (width + 1) / 2 by (height + 1) / 2. */
typedef struct {
    uint32_t width, height;
    const unsigned char *planes[3];
    ptrdiff_t strides[3];
} mobiclip_image;

/*
 * Open one decoder per video stream. max_pixels bounds the dimensions of
 * untrusted inputs; both dimensions and the limit must be nonzero.
 * Returns ROM3DS_UNSUPPORTED for an unsupported stream or missing decoder.
 */
rom3ds_result mobiclip_decoder_open(const moflex_stream *stream, uint64_t max_pixels,
                                     mobiclip_decoder **out);

/*
 * Decode complete frames from the beginning of the stream, in order. Interframe
 * prediction requires keeping the same decoder. The image is owned by the
 * decoder and valid until the next decode call or close. A change of stream ID,
 * dimensions, codec or type requires a new decoder starting at a keyframe.
 * Returns ROM3DS_INVALID_FORMAT for invalid encoded data, or
 * ROM3DS_DECODE_ERROR for other decoder failures.
 * After an error other than invalid arguments, close and reopen the decoder.
 */
rom3ds_result mobiclip_decoder_decode(mobiclip_decoder *decoder,
                                       const moflex_video_frame *frame,
                                       mobiclip_image *image);
void mobiclip_decoder_close(mobiclip_decoder *decoder);

#ifdef __cplusplus
}
#endif
#endif
