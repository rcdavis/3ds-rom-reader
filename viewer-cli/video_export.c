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
#include <libavutil/intreadwrite.h>
#include <libavutil/samplefmt.h>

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
    AVStream *audio_stream;
};

struct audio_decoder {
    moflex_stream stream;
    AVCodecContext *codec;
    AVFrame *frame;
    AVPacket *packet;
    enum AVCodecID output_codec;
};

static rom3ds_result read_source(void *user, uint64_t offset, void *buffer, size_t size)
{
    const struct video_source *source = user;
    return rom3ds_read(source->rom, source->entry, offset, buffer, size);
}

static int writer_open(struct video_writer *w, const moflex_stream *source,
                       int stereo, const struct audio_decoder *audio, const char *output)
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
    if (audio->codec) {
        w->audio_stream = avformat_new_stream(w->format, NULL);
        if (!w->audio_stream) return AVERROR(ENOMEM);
        w->audio_stream->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
        w->audio_stream->codecpar->codec_id = audio->output_codec;
        w->audio_stream->codecpar->sample_rate = (int)audio->stream.sample_rate;
        av_channel_layout_default(&w->audio_stream->codecpar->ch_layout,
                                  (int)audio->stream.channels);
        w->audio_stream->codecpar->bits_per_coded_sample =
            audio->output_codec == AV_CODEC_ID_PCM_F32LE ? 32 : 16;
        w->audio_stream->time_base = (AVRational){1, (int)audio->stream.sample_rate};
    }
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

static int audio_open(struct audio_decoder *a, const moflex_stream *stream)
{
    const AVCodec *decoder;
    enum AVCodecID codec;
    int result;
    if (stream->channels < 1 || stream->channels > 2 || !stream->sample_rate)
        return AVERROR(EINVAL);
    switch (stream->codec) {
    case 0: codec = AV_CODEC_ID_FASTAUDIO; a->output_codec = AV_CODEC_ID_PCM_F32LE; break;
    case 1: codec = AV_CODEC_ID_ADPCM_IMA_MOFLEX; a->output_codec = AV_CODEC_ID_PCM_S16LE; break;
    case 2: codec = AV_CODEC_ID_PCM_S16LE; a->output_codec = AV_CODEC_ID_PCM_S16LE; break;
    default: return AVERROR_DECODER_NOT_FOUND;
    }
    decoder = avcodec_find_decoder(codec);
    if (!decoder) return AVERROR_DECODER_NOT_FOUND;
    a->stream = *stream;
    a->codec = avcodec_alloc_context3(decoder);
    a->frame = av_frame_alloc();
    a->packet = av_packet_alloc();
    if (!a->codec || !a->frame || !a->packet) return AVERROR(ENOMEM);
    a->codec->sample_rate = (int)stream->sample_rate;
    av_channel_layout_default(&a->codec->ch_layout, (int)stream->channels);
    result = avcodec_open2(a->codec, decoder, NULL);
    return result;
}

static void audio_free(struct audio_decoder *a)
{
    av_frame_free(&a->frame);
    av_packet_free(&a->packet);
    avcodec_free_context(&a->codec);
}

static int writer_audio(struct video_writer *w, struct audio_decoder *a,
                        const moflex_media_packet *encoded, uint64_t origin)
{
    int result, channels = (int)a->stream.channels, bytes, planar, i, c;
    int64_t pts, samples = 0;
    enum AVSampleFormat packed;
    AVPacket *output = w->packet;
    if (encoded->size > INT_MAX || encoded->timestamp > INT64_MAX || origin > INT64_MAX)
        return AVERROR(EINVAL);
    if ((a->stream.codec == 1 &&
         (encoded->size <= (size_t)channels * 4 ||
          (encoded->size - (size_t)channels * 4) % (channels * 128))) ||
        (a->stream.codec == 0 &&
         (!encoded->size || encoded->size % (channels * 40))) ||
        (a->stream.codec == 2 &&
         (!encoded->size || encoded->size % (channels * 2))))
        return AVERROR_INVALIDDATA;
    if (a->stream.codec == 1) {
        for (c = 0; c < channels; ++c)
            if (AV_RL16(encoded->data + c * 4) > 88) return AVERROR_INVALIDDATA;
    }
    pts = av_rescale_q((int64_t)encoded->timestamp - (int64_t)origin,
                       (AVRational){1, 1000000}, (AVRational){1, (int)a->stream.sample_rate});
    if (pts == AV_NOPTS_VALUE) return AVERROR_INVALIDDATA;
    result = av_new_packet(a->packet, (int)encoded->size);
    if (result < 0) return result;
    memcpy(a->packet->data, encoded->data, encoded->size);
    result = avcodec_send_packet(a->codec, a->packet);
    av_packet_unref(a->packet);
    if (result < 0) return result;
    while ((result = avcodec_receive_frame(a->codec, a->frame)) >= 0) {
        packed = av_get_packed_sample_fmt((enum AVSampleFormat)a->frame->format);
        bytes = av_get_bytes_per_sample(packed);
        planar = av_sample_fmt_is_planar((enum AVSampleFormat)a->frame->format);
        if ((a->output_codec == AV_CODEC_ID_PCM_S16LE && packed != AV_SAMPLE_FMT_S16) ||
            (a->output_codec == AV_CODEC_ID_PCM_F32LE && packed != AV_SAMPLE_FMT_FLT) ||
            a->frame->ch_layout.nb_channels != channels || a->frame->nb_samples <= 0 ||
            a->frame->nb_samples > INT_MAX / channels / bytes) {
            av_frame_unref(a->frame);
            return AVERROR_INVALIDDATA;
        }
        result = av_new_packet(output, a->frame->nb_samples * channels * bytes);
        if (result < 0) {
            av_frame_unref(a->frame);
            return result;
        }
        for (i = 0; i < a->frame->nb_samples; ++i) {
            for (c = 0; c < channels; ++c) {
                const uint8_t *src = a->frame->extended_data[planar ? c : 0] +
                    (planar ? i : i * channels + c) * bytes;
                uint8_t *dst = output->data + (i * channels + c) * bytes;
                if (bytes == 2) {
                    uint16_t value;
                    memcpy(&value, src, sizeof value);
                    AV_WL16(dst, value);
                } else {
                    uint32_t value;
                    memcpy(&value, src, sizeof value);
                    AV_WL32(dst, value);
                }
            }
        }
        if (pts > INT64_MAX - samples) {
            av_frame_unref(a->frame);
            av_packet_unref(output);
            return AVERROR_INVALIDDATA;
        }
        output->pts = output->dts = av_rescale_q(pts + samples,
            (AVRational){1, (int)a->stream.sample_rate}, w->audio_stream->time_base);
        output->duration = av_rescale_q(a->frame->nb_samples,
            (AVRational){1, (int)a->stream.sample_rate}, w->audio_stream->time_base);
        output->stream_index = w->audio_stream->index;
        samples += a->frame->nb_samples;
        av_frame_unref(a->frame);
        result = av_interleaved_write_frame(w->format, output);
        av_packet_unref(output);
        if (result < 0) return result;
    }
    return result == AVERROR(EAGAIN) && samples ? 0 :
           result == AVERROR(EAGAIN) ? AVERROR_INVALIDDATA : result;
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
    struct audio_decoder audio = {0};
    moflex_reader reader;
    moflex_stream stream;
    moflex_media_assembler *assembler = NULL;
    mobiclip_decoder *decoder = NULL;
    moflex_video_frame encoded;
    mobiclip_image image;
    rom3ds_result result;
    const char *context = "video";
    int ff_error = 0, available, stereo, right_first = 0, writer_started = 0;
    int previous_log_level = av_log_get_level();
    int64_t input_frames = 0, output_frames = 0;
    uint64_t origin = 0;
    int audio_id = -1;
    unsigned i;

    av_log_set_level(AV_LOG_QUIET);
    result = moflex_open(&reader, entry->size, read_source, &source);
    if (result != ROM3DS_OK) goto done;
    for (i = 0; i < 256; ++i) {
        if (reader.present[i] && reader.streams[i].type == MOFLEX_AUDIO) {
            audio_id = (int)i;
            break;
        }
    }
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
    if (audio_id >= 0) {
        ff_error = audio_open(&audio, &reader.streams[audio_id]);
        if (ff_error < 0) {
            context = "opening audio decoder";
            result = ff_error == AVERROR(ENOMEM) ? ROM3DS_OUT_OF_MEMORY : ROM3DS_UNSUPPORTED;
            goto done;
        }
    }
    {
        moflex_reader scan = reader;
        moflex_fragment fragment;
        for (;;) {
            result = moflex_next(&scan, &fragment, &available);
            if (result != ROM3DS_OK || !available) break;
            if (fragment.stream_id == stream_id && fragment.end_frame) {
                origin = fragment.timestamp;
                break;
            }
        }
        if (result != ROM3DS_OK) goto done;
        if (!available) {
            context = "empty video";
            result = ROM3DS_INVALID_FORMAT;
            goto done;
        }
    }
    result = mobiclip_decoder_open(&stream, MAX_VIDEO_PIXELS, &decoder);
    if (result != ROM3DS_OK) {
        context = "opening Mobiclip decoder";
        goto done;
    }
    result = moflex_media_assembler_open(&reader, MAX_VIDEO_BUFFER, &assembler);
    if (result != ROM3DS_OK) goto done;
    for (;;) {
        result = moflex_media_assembler_next(assembler, &encoded, &available);
        if (result != ROM3DS_OK || !available) break;
        if (encoded.stream.type == MOFLEX_AUDIO) {
            if (audio_id < 0) {
                context = "audio stream appeared after initial descriptors";
                result = ROM3DS_UNSUPPORTED;
                break;
            }
            if (encoded.stream.id != audio_id) continue;
            if (encoded.stream.codec != audio.stream.codec ||
                encoded.stream.channels != audio.stream.channels ||
                encoded.stream.sample_rate != audio.stream.sample_rate) {
                context = "audio descriptor changed";
                result = ROM3DS_UNSUPPORTED;
                break;
            }
            if (!writer_started) {
                context = "opening MKV output";
                ff_error = writer_open(&writer, &stream, stereo, &audio, output);
                if (ff_error < 0) { result = ROM3DS_IO_ERROR; break; }
                writer_started = 1;
            }
            context = "decoding or writing audio";
            ff_error = writer_audio(&writer, &audio, &encoded, origin);
            if (ff_error < 0) { result = ROM3DS_DECODE_ERROR; break; }
            continue;
        }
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
                ff_error = writer_open(&writer, &stream, stereo, &audio, output);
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
    audio_free(&audio);
    moflex_media_assembler_close(assembler);
    mobiclip_decoder_close(decoder);
    av_log_set_level(previous_log_level);
    return result;
}
