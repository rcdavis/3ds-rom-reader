#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixfmt.h>
#include <libavutil/intreadwrite.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

static void check_frames(AVCodecContext *decoder, AVStream *stream, AVFrame *frame,
                         int *count, int mode)
{
    static const uint64_t sums[4] = {384, 13056, 24960, 36864};
    static const uint64_t weighted[4] = {73920, 2513280, 4820672, 7096320};
    int result;
    while ((result = avcodec_receive_frame(decoder, frame)) >= 0) {
        uint64_t sum = 0, weight = 0, n = 0;
        int plane, source_frame = mode == 2 ? *count : 2 * *count + mode;
        int64_t expected_ms = av_rescale_q(*count, (AVRational){1, mode == 2 ? 60 : 30},
                                           (AVRational){1, 1000});
        CHECK(*count < (mode == 2 ? 4 : 2) && frame->width == 16 && frame->height == 16);
        CHECK(frame->format == AV_PIX_FMT_YUV420P);
        CHECK(av_rescale_q(frame->pts, stream->time_base, (AVRational){1, 1000}) ==
              expected_ms);
        for (plane = 0; plane < 3; ++plane) {
            int width = plane ? 8 : 16, height = plane ? 8 : 16;
            int y, x;
            for (y = 0; y < height; ++y) {
                const uint8_t *row = frame->data[plane] + y * frame->linesize[plane];
                for (x = 0; x < width; ++x) {
                    sum += row[x];
                    weight += ++n * row[x];
                }
            }
        }
        CHECK(sum == sums[source_frame]);
        CHECK(weight == weighted[source_frame]);
        ++*count;
        av_frame_unref(frame);
    }
    CHECK(result == AVERROR(EAGAIN) || result == AVERROR_EOF);
}

int main(int argc, char **argv)
{
    AVFormatContext *format = NULL;
    AVCodecContext *decoder;
    const AVCodec *codec;
    AVFrame *frame;
    AVPacket *packet;
    AVStream *stream;
    int count = 0, mode, result, audio = 0, audio_samples = 0;

    CHECK(argc == 3);
    audio = strcmp(argv[2], "audio") == 0 ? 1 :
            strcmp(argv[2], "pcm") == 0 ? 2 :
            strcmp(argv[2], "fast") == 0 ? 3 : 0;
    mode = strcmp(argv[2], "right-first") == 0 ? 1 :
           (strcmp(argv[2], "mono") == 0 || audio) ? 2 : 0;
    CHECK(mode || strcmp(argv[2], "left-first") == 0);
    CHECK(avformat_open_input(&format, argv[1], NULL, NULL) == 0);
    CHECK(avformat_find_stream_info(format, NULL) >= 0);
    CHECK(strstr(format->iformat->name, "matroska") &&
          format->nb_streams == (unsigned)(audio ? 2 : 1));
    stream = format->streams[0];
    if (audio) {
        AVCodecParameters *p = format->streams[1]->codecpar;
        CHECK(p->codec_id == (audio == 3 ? AV_CODEC_ID_PCM_F32LE : AV_CODEC_ID_PCM_S16LE) &&
              p->sample_rate == 24000 &&
              p->ch_layout.nb_channels == 2);
    }
    CHECK(stream->codecpar->codec_id == AV_CODEC_ID_FFV1);
    CHECK(av_cmp_q(stream->avg_frame_rate,
                   mode == 1 ? (AVRational){2997, 100} :
                               (AVRational){mode == 2 ? 60 : 30, 1}) == 0);
    codec = avcodec_find_decoder(stream->codecpar->codec_id);
    CHECK(codec != NULL);
    decoder = avcodec_alloc_context3(codec);
    frame = av_frame_alloc();
    packet = av_packet_alloc();
    CHECK(decoder && frame && packet);
    CHECK(avcodec_parameters_to_context(decoder, stream->codecpar) >= 0);
    CHECK(avcodec_open2(decoder, codec, NULL) >= 0);
    while ((result = av_read_frame(format, packet)) >= 0) {
        if (packet->stream_index == 1 && audio) {
            int i;
            CHECK(av_rescale_q(packet->pts, format->streams[1]->time_base,
                               (AVRational){1, 1000}) == 5);
            CHECK(packet->size == (audio == 2 ? 264 : audio == 3 ? 2048 : 1024));
            if (audio == 1) {
                for (i = 0; i < 256; ++i) {
                    CHECK(AV_RL16(packet->data + i * 4) == 1000);
                    CHECK(AV_RL16(packet->data + i * 4 + 2) == (uint16_t)-1000);
                }
            } else if (audio == 2) {
                CHECK(AV_RL16(packet->data) == 0);
                CHECK(AV_RL16(packet->data + 2) == 1000);
                CHECK(AV_RL16(packet->data + 4) == 0);
                CHECK(AV_RL16(packet->data + 6) == (uint16_t)-1000);
            }
            audio_samples += audio == 2 ? 66 : 256;
            av_packet_unref(packet);
            continue;
        }
        CHECK(packet->stream_index == 0);
        CHECK(avcodec_send_packet(decoder, packet) >= 0);
        av_packet_unref(packet);
        check_frames(decoder, stream, frame, &count, mode);
    }
    CHECK(result == AVERROR_EOF);
    CHECK(avcodec_send_packet(decoder, NULL) >= 0);
    check_frames(decoder, stream, frame, &count, mode);
    CHECK(count == (mode == 2 ? 4 : 2));
    CHECK(audio_samples == (audio == 2 ? 66 : audio ? 256 : 0));
    av_packet_free(&packet);
    av_frame_free(&frame);
    avcodec_free_context(&decoder);
    avformat_close_input(&format);
    return 0;
}
