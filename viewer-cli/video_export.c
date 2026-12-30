#include "video_export.h"

#include "3dsmobiclip.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avstring.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
#include <libavutil/mem.h>
#include <libavutil/pixfmt.h>

#define MAX_VIDEO_PIXELS (UINT64_C(4096) * 4096)
#define MAX_VIDEO_BUFFER (16 * 1024 * 1024)

struct video_source {
    rom3ds *rom;
    const rom3ds_entry *entry;
};

struct video_writer {
    AVFormatContext *format;
    AVCodecContext *codec;
    AVStream *stream;
    AVFrame *frame;
    AVPacket *packet;
};

static rom3ds_result read_source(void *user, uint64_t offset, void *buffer, size_t size)
{
    const struct video_source *source = user;
    return rom3ds_read(source->rom, source->entry, offset, buffer, size);
}

static int writer_open(struct video_writer *w, const moflex_stream *source,
                       int stereo, const char *output)
{
    const AVCodec *encoder = avcodec_find_encoder(AV_CODEC_ID_FFV1);
    char *url;
    int result;
    if (!encoder) return AVERROR_ENCODER_NOT_FOUND;
    result = avformat_alloc_output_context2(&w->format, NULL, "matroska", NULL);
    if (result < 0) return result;
    if (!w->format) return AVERROR(ENOMEM);
    w->stream = avformat_new_stream(w->format, NULL);
    w->codec = avcodec_alloc_context3(encoder);
    w->frame = av_frame_alloc();
    w->packet = av_packet_alloc();
    if (!w->stream || !w->codec || !w->frame || !w->packet) return AVERROR(ENOMEM);
    w->codec->width = (int)source->width;
    w->codec->height = (int)source->height;
    w->codec->pix_fmt = AV_PIX_FMT_YUV420P;
    w->codec->time_base = (AVRational){(int)(source->timebase_num * (stereo ? 2 : 1)),
                                       (int)source->timebase_den};
    w->codec->framerate = av_inv_q(w->codec->time_base);
    w->codec->thread_count = 1;
    if (w->format->oformat->flags & AVFMT_GLOBALHEADER)
        w->codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    result = avcodec_open2(w->codec, encoder, NULL);
    if (result < 0) return result;
    result = avcodec_parameters_from_context(w->stream->codecpar, w->codec);
    if (result < 0) return result;
    w->stream->time_base = w->codec->time_base;
    w->stream->avg_frame_rate = w->codec->framerate;
    w->frame->format = w->codec->pix_fmt;
    w->frame->width = w->codec->width;
    w->frame->height = w->codec->height;
    result = av_frame_get_buffer(w->frame, 0);
    if (result < 0) return result;
    url = av_asprintf("file:%s", output);
    if (!url) return AVERROR(ENOMEM);
    result = avio_open(&w->format->pb, url, AVIO_FLAG_WRITE);
    av_free(url);
    if (result < 0) return result;
    return avformat_write_header(w->format, NULL);
}

static int writer_packets(struct video_writer *w, int draining)
{
    int result;
    for (;;) {
        result = avcodec_receive_packet(w->codec, w->packet);
        if (result == AVERROR_EOF) return 0;
        if (result == AVERROR(EAGAIN)) return draining ? AVERROR(EINVAL) : 0;
        if (result < 0) return result;
        av_packet_rescale_ts(w->packet, w->codec->time_base, w->stream->time_base);
        w->packet->stream_index = w->stream->index;
        result = av_interleaved_write_frame(w->format, w->packet);
        av_packet_unref(w->packet);
        if (result < 0) return result;
    }
}

static int writer_frame(struct video_writer *w, const mobiclip_image *image, int64_t pts)
{
    unsigned plane;
    int result = av_frame_make_writable(w->frame);
    if (result < 0) return result;
    for (plane = 0; plane < 3; ++plane) {
        uint32_t y, width = plane ? (image->width + 1) / 2 : image->width;
        uint32_t height = plane ? (image->height + 1) / 2 : image->height;
        for (y = 0; y < height; ++y)
            memcpy(w->frame->data[plane] + (ptrdiff_t)y * w->frame->linesize[plane],
                   image->planes[plane] + (ptrdiff_t)y * image->strides[plane], width);
    }
    w->frame->pts = pts;
    result = avcodec_send_frame(w->codec, w->frame);
    return result < 0 ? result : writer_packets(w, 0);
}

static void writer_free(struct video_writer *w)
{
    av_frame_free(&w->frame);
    av_packet_free(&w->packet);
    avcodec_free_context(&w->codec);
    if (w->format) {
        if (w->format->pb) avio_closep(&w->format->pb);
        avformat_free_context(w->format);
    }
}

rom3ds_result export_video(rom3ds *rom, const rom3ds_entry *entry,
                          const char *output, int stream_id,
                          char *error, size_t error_size)
{
    struct video_source source = {rom, entry};
    struct video_writer writer = {0};
    moflex_reader reader;
    moflex_stream stream;
    moflex_video_assembler *assembler = NULL;
    mobiclip_decoder *decoder = NULL;
    moflex_video_frame encoded;
    mobiclip_image image;
    rom3ds_result result;
    const char *context = "video";
    int ff_error = 0, available, stereo, right_first = 0, writer_started = 0;
    int previous_log_level = av_log_get_level();
    int64_t input_frames = 0, output_frames = 0;
    unsigned i;

    av_log_set_level(AV_LOG_QUIET);
    result = moflex_open(&reader, entry->size, read_source, &source);
    if (result != ROM3DS_OK) goto done;
    if (stream_id < 0) {
        for (i = 0; i < 256; ++i) {
            if (reader.present[i] && (reader.streams[i].type == MOFLEX_VIDEO ||
                                      reader.streams[i].type == MOFLEX_VIDEO_STEREO)) {
                stream_id = (int)i;
                break;
            }
        }
    }
    if (stream_id < 0 || stream_id >= 256 || !reader.present[stream_id] ||
        (reader.streams[stream_id].type != MOFLEX_VIDEO &&
         reader.streams[stream_id].type != MOFLEX_VIDEO_STEREO)) {
        context = "video stream not found";
        result = ROM3DS_INVALID_ARGUMENT;
        goto done;
    }
    stream = reader.streams[stream_id];
    stereo = stream.type == MOFLEX_VIDEO_STEREO;
    if (stereo) {
        if (stream.stereo_layout > 1) {
            context = "unsupported stereoscopic layout";
            result = ROM3DS_UNSUPPORTED;
            goto done;
        }
        right_first = stream.stereo_layout == 1;
    }
    if (!stream.timebase_num || !stream.timebase_den ||
        stream.timebase_num > INT_MAX / (stereo ? 2 : 1) ||
        stream.timebase_den > INT_MAX) {
        context = "invalid video frame rate";
        result = ROM3DS_INVALID_FORMAT;
        goto done;
    }
    result = mobiclip_decoder_open(&stream, MAX_VIDEO_PIXELS, &decoder);
    if (result != ROM3DS_OK) {
        context = "opening Mobiclip decoder";
        goto done;
    }
    result = moflex_video_assembler_open(&reader, MAX_VIDEO_BUFFER, &assembler);
    if (result != ROM3DS_OK) goto done;
    for (;;) {
        result = moflex_video_assembler_next(assembler, &encoded, &available);
        if (result != ROM3DS_OK || !available) break;
        if (encoded.stream.id != stream_id) continue;
        if (encoded.stream.timebase_num != stream.timebase_num ||
            encoded.stream.timebase_den != stream.timebase_den ||
            encoded.stream.stereo_layout != stream.stereo_layout) {
            context = "video descriptor changed";
            result = ROM3DS_UNSUPPORTED;
            break;
        }
        result = mobiclip_decoder_decode(decoder, &encoded, &image);
        if (result != ROM3DS_OK) {
            context = "decoding video";
            break;
        }
        if (input_frames == INT64_MAX) {
            result = ROM3DS_LIMIT_EXCEEDED;
            break;
        }
        if (!stereo || (input_frames % 2 == right_first)) {
            if (!writer_started) {
                context = "opening MKV output";
                ff_error = writer_open(&writer, &stream, stereo, output);
                if (ff_error < 0) {
                    result = ROM3DS_IO_ERROR;
                    break;
                }
                writer_started = 1;
            }
            context = "writing MKV frame";
            ff_error = writer_frame(&writer, &image, output_frames);
            if (ff_error < 0) {
                result = ROM3DS_IO_ERROR;
                break;
            }
            ++output_frames;
        }
        ++input_frames;
    }
    if (result != ROM3DS_OK) goto done;
    if (!output_frames || (stereo && input_frames % 2)) {
        context = "empty video or incomplete stereoscopic pair";
        result = ROM3DS_INVALID_FORMAT;
        goto done;
    }
    context = "finishing MKV output";
    ff_error = avcodec_send_frame(writer.codec, NULL);
    if (ff_error >= 0) ff_error = writer_packets(&writer, 1);
    if (ff_error >= 0) ff_error = av_write_trailer(writer.format);
    if (ff_error >= 0) ff_error = avio_closep(&writer.format->pb);
    if (ff_error < 0) result = ROM3DS_IO_ERROR;

done:
    if (result != ROM3DS_OK) {
        char detail[AV_ERROR_MAX_STRING_SIZE];
        if (ff_error < 0 && av_strerror(ff_error, detail, sizeof detail) == 0)
            snprintf(error, error_size, "%s: %s", context, detail);
        else
            snprintf(error, error_size, "%s: %s", context, rom3ds_error_string(result));
    }
    writer_free(&writer);
    moflex_video_assembler_close(assembler);
    mobiclip_decoder_close(decoder);
    av_log_set_level(previous_log_level);
    return result;
}
