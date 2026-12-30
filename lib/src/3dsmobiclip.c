#include "3dsmobiclip.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/pixfmt.h>

struct mobiclip_decoder {
    moflex_stream stream;
    AVCodecContext *context;
    AVPacket *packet;
    AVFrame *frame;
    rom3ds_result error;
};

static rom3ds_result decoder_error(int error)
{
    if (error == AVERROR(ENOMEM)) return ROM3DS_OUT_OF_MEMORY;
    if (error == AVERROR_INVALIDDATA) return ROM3DS_INVALID_FORMAT;
    return ROM3DS_DECODE_ERROR;
}

rom3ds_result mobiclip_decoder_open(const moflex_stream *stream, uint64_t max_pixels,
                                     mobiclip_decoder **out)
{
    const AVCodec *codec;
    mobiclip_decoder *decoder;
    int result;
    if (!out) return ROM3DS_INVALID_ARGUMENT;
    *out = NULL;
    if (!stream || !max_pixels || !stream->width || !stream->height)
        return ROM3DS_INVALID_ARGUMENT;
    if ((stream->type != MOFLEX_VIDEO && stream->type != MOFLEX_VIDEO_STEREO) ||
        stream->codec != 0)
        return ROM3DS_UNSUPPORTED;
    if ((uint64_t)stream->width * stream->height > max_pixels)
        return ROM3DS_LIMIT_EXCEEDED;
    if (stream->width > INT_MAX || stream->height > INT_MAX)
        return ROM3DS_LIMIT_EXCEEDED;
    codec = avcodec_find_decoder_by_name("mobiclip");
    if (!codec) return ROM3DS_UNSUPPORTED;
    decoder = calloc(1, sizeof *decoder);
    if (!decoder) return ROM3DS_OUT_OF_MEMORY;
    decoder->stream = *stream;
    decoder->context = avcodec_alloc_context3(codec);
    decoder->packet = av_packet_alloc();
    decoder->frame = av_frame_alloc();
    if (!decoder->context || !decoder->packet || !decoder->frame) {
        mobiclip_decoder_close(decoder);
        return ROM3DS_OUT_OF_MEMORY;
    }
    decoder->context->width = (int)stream->width;
    decoder->context->height = (int)stream->height;
    result = avcodec_open2(decoder->context, codec, NULL);
    if (result < 0) {
        mobiclip_decoder_close(decoder);
        return decoder_error(result);
    }
    *out = decoder;
    return ROM3DS_OK;
}

rom3ds_result mobiclip_decoder_decode(mobiclip_decoder *decoder,
                                       const moflex_video_frame *frame,
                                       mobiclip_image *image)
{
    unsigned i;
    int result;
    if (!decoder || !frame || !image || !frame->data || !frame->size)
        return ROM3DS_INVALID_ARGUMENT;
    memset(image, 0, sizeof *image);
    if (decoder->error != ROM3DS_OK) return decoder->error;
    av_frame_unref(decoder->frame);
    if (frame->stream.id != decoder->stream.id ||
        frame->stream.type != decoder->stream.type ||
        frame->stream.codec != decoder->stream.codec ||
        frame->stream.width != decoder->stream.width ||
        frame->stream.height != decoder->stream.height) {
        decoder->error = ROM3DS_UNSUPPORTED;
        return decoder->error;
    }
    if (frame->size > INT_MAX) {
        decoder->error = ROM3DS_LIMIT_EXCEEDED;
        return decoder->error;
    }
    result = av_new_packet(decoder->packet, (int)frame->size);
    if (result >= 0) {
        memcpy(decoder->packet->data, frame->data, frame->size);
        result = avcodec_send_packet(decoder->context, decoder->packet);
    }
    av_packet_unref(decoder->packet);
    if (result >= 0) result = avcodec_receive_frame(decoder->context, decoder->frame);
    if (result < 0) {
        decoder->error = decoder_error(result);
        return decoder->error;
    }
    if (decoder->frame->format != AV_PIX_FMT_YUV420P ||
        decoder->frame->width != (int)decoder->stream.width ||
        decoder->frame->height != (int)decoder->stream.height) {
        decoder->error = ROM3DS_UNSUPPORTED;
        return decoder->error;
    }
    image->width = decoder->stream.width;
    image->height = decoder->stream.height;
    for (i = 0; i < 3; ++i) {
        image->planes[i] = decoder->frame->data[i];
        image->strides[i] = decoder->frame->linesize[i];
    }
    return ROM3DS_OK;
}

void mobiclip_decoder_close(mobiclip_decoder *decoder)
{
    if (!decoder) return;
    av_frame_free(&decoder->frame);
    av_packet_free(&decoder->packet);
    avcodec_free_context(&decoder->context);
    free(decoder);
}
