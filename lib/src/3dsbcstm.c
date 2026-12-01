#include "3dsbcstm.h"

#include <string.h>

#define MAX_BLOCKS 16
#define STREAM_INFO_SIZE 0x38

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t u16(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/* Finds the header block of `type` and checks its magic; returns 0 if absent. */
static int find_block(const unsigned char *p, size_t size, uint32_t count,
                      uint32_t type, const char *magic, uint64_t *offset,
                      uint64_t *length)
{
    uint32_t i;
    for (i = 0; i < count; i++) {
        const unsigned char *ref = p + 0x14 + (size_t)i * 12;
        if (u16(ref) != type) continue;
        *offset = u32(ref + 4);
        *length = u32(ref + 8);
        return *length >= 8 && fits(*offset, *length, size) &&
               memcmp(p + *offset, magic, 4) == 0;
    }
    return 0;
}

rom3ds_result bcstm_parse(const void *buffer, size_t size, bcstm_info *info)
{
    const unsigned char *p = buffer, *s;
    uint64_t header, info_at, info_size, data_at, data_size, stream, samples;
    uint32_t blocks, encoding, channels, block_size, last_padded;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (size < 0x14 || memcmp(p, "CSTM", 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return ROM3DS_INVALID_FORMAT;
    header = u16(p + 6);
    if (u32(p + 0xc) > size || u32(p + 0xc) < header) return ROM3DS_INVALID_FORMAT;
    size = u32(p + 0xc);
    blocks = u16(p + 0x10);
    if (blocks == 0 || blocks > MAX_BLOCKS || !fits(0x14, (uint64_t)blocks * 12, header) ||
        header > size)
        return ROM3DS_INVALID_FORMAT;
    if (!find_block(p, size, blocks, 0x4000, "INFO", &info_at, &info_size) ||
        !find_block(p, size, blocks, 0x4002, "DATA", &data_at, &data_size))
        return ROM3DS_INVALID_FORMAT;

    /* The first INFO reference locates the stream description. */
    if (info_size < 0x10 || u16(p + info_at + 8) != 0x4100)
        return ROM3DS_INVALID_FORMAT;
    stream = info_at + 8 + u32(p + info_at + 0xc);
    if (!fits(stream, STREAM_INFO_SIZE, info_at + info_size))
        return ROM3DS_INVALID_FORMAT;
    s = p + stream;

    encoding = s[0];
    channels = s[2];
    blocks = u32(s + 0x10);
    block_size = u32(s + 0x14);
    last_padded = u32(s + 0x24);
    if (encoding > BCSTM_IMA_ADPCM || channels == 0 || channels > BCSTM_MAX_CHANNELS ||
        u32(s + 4) == 0 || blocks == 0 || block_size == 0 ||
        u32(s + 0x1c) > last_padded || last_padded > block_size ||
        u16(s + 0x30) != 0x1f00)
        return ROM3DS_INVALID_FORMAT;
    /* Sample data starts at an offset relative to the end of the DATA header. */
    if (u32(s + 0x34) > data_size - 8) return ROM3DS_INVALID_FORMAT;
    samples = data_at + 8 + u32(s + 0x34);
    if (((uint64_t)blocks - 1) * block_size + last_padded >
        (data_at + data_size - samples) / channels)
        return ROM3DS_INVALID_FORMAT;

    info->encoding = (bcstm_encoding)encoding;
    info->loops = s[1] != 0;
    info->channels = channels;
    info->sample_rate = u32(s + 4);
    info->loop_start = u32(s + 8);
    info->sample_count = u32(s + 0xc);
    info->block_count = blocks;
    info->block_size = block_size;
    info->block_samples = u32(s + 0x18);
    info->last_block_size = u32(s + 0x1c);
    info->last_block_padded_size = last_padded;
    info->data = p + samples;
    info->data_size = (size_t)(data_at + data_size - samples);
    info->buffer = p;
    info->size = size;
    info->info_offset = info_at;
    info->info_size = info_size;
    return ROM3DS_OK;
}

const char *bcstm_encoding_name(bcstm_encoding encoding)
{
    static const char *const names[] = {"PCM8", "PCM16", "DSP-ADPCM", "IMA-ADPCM"};
    return (unsigned)encoding <= BCSTM_IMA_ADPCM ? names[encoding] : "unknown";
}

static int32_t signed16(const unsigned char *p)
{
    uint32_t v = u16(p);
    return v < 0x8000 ? (int32_t)v : (int32_t)v - 0x10000;
}

static int read_dsp_channels(const bcstm_info *info, bcstm_decoder *decoder)
{
    const unsigned char *p = info->buffer;
    uint64_t start = info->info_offset, end = start + info->info_size;
    uint64_t table, entry, channel, adpcm;
    uint32_t c, j;
    if (!fits(start, info->info_size, info->size) || info->info_size < 0x20 ||
        u16(p + start + 0x18) != 0x0101 ||
        u32(p + start + 0x1c) == UINT32_MAX)
        return 0;
    table = start + 8 + u32(p + start + 0x1c);
    if (table < start || !fits(table, 4, end) || u32(p + table) != info->channels ||
        !fits(table + 4, (uint64_t)info->channels * 8, end))
        return 0;
    for (c = 0; c < info->channels; ++c) {
        entry = table + 4 + (uint64_t)c * 8;
        if (u16(p + entry) != 0x4102 || u32(p + entry + 4) == UINT32_MAX) return 0;
        channel = table + u32(p + entry + 4);
        if (channel < start || !fits(channel, 8, end) ||
            u16(p + channel) != 0x0300 || u32(p + channel + 4) == UINT32_MAX)
            return 0;
        adpcm = channel + u32(p + channel + 4);
        if (adpcm < start || !fits(adpcm, 0x2e, end)) return 0;
        for (j = 0; j < 16; ++j)
            decoder->coefficients[c][j] = (int16_t)signed16(p + adpcm + j * 2);
        decoder->history1[c] = signed16(p + adpcm + 0x22);
        decoder->history2[c] = signed16(p + adpcm + 0x24);
    }
    return 1;
}

static uint64_t samples_fit(bcstm_encoding encoding, uint32_t bytes)
{
    if (encoding == BCSTM_PCM8) return bytes;
    if (encoding == BCSTM_PCM16) return bytes / 2;
    return (uint64_t)(bytes / 8) * 14 + (bytes % 8 ? (bytes % 8 - 1) * 2 : 0);
}

rom3ds_result bcstm_decoder_init(const bcstm_info *info, bcstm_decoder *decoder)
{
    uint64_t full_frames, last_frames, data_bytes;
    bcstm_decoder d;
    if (!info || !decoder) return ROM3DS_INVALID_ARGUMENT;
    memset(decoder, 0, sizeof *decoder);
    if (info->encoding == BCSTM_IMA_ADPCM) return ROM3DS_UNSUPPORTED;
    if ((unsigned)info->encoding > BCSTM_IMA_ADPCM || !info->buffer || !info->data ||
        info->channels == 0 || info->channels > BCSTM_MAX_CHANNELS ||
        !info->block_count || !info->block_size || !info->block_samples ||
        info->last_block_size > info->last_block_padded_size ||
        info->last_block_padded_size > info->block_size)
        return ROM3DS_INVALID_FORMAT;
    full_frames = (uint64_t)(info->block_count - 1) * info->block_samples;
    data_bytes = (uint64_t)(info->block_count - 1) * info->block_size +
                 info->last_block_padded_size;
    if (data_bytes > info->data_size / info->channels || info->sample_count < full_frames ||
        (info->block_count > 1 &&
         info->block_samples > samples_fit(info->encoding, info->block_size)))
        return ROM3DS_INVALID_FORMAT;
    last_frames = info->sample_count - full_frames;
    if (last_frames > samples_fit(info->encoding, info->last_block_size))
        return ROM3DS_INVALID_FORMAT;
    memset(&d, 0, sizeof d);
    d.info = *info;
    if (info->encoding == BCSTM_DSP_ADPCM && !read_dsp_channels(info, &d))
        return ROM3DS_INVALID_FORMAT;
    *decoder = d;
    return ROM3DS_OK;
}

static int16_t clamp_sample(int64_t v)
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

rom3ds_result bcstm_decoder_read(bcstm_decoder *decoder, int16_t *output,
                                 size_t capacity_frames, size_t *frames_read)
{
    const bcstm_info *info;
    size_t n = 0;
    if (!frames_read) return ROM3DS_INVALID_ARGUMENT;
    *frames_read = 0;
    if (!decoder || (capacity_frames && !output)) return ROM3DS_INVALID_ARGUMENT;
    info = &decoder->info;
    if (!info->data || !info->channels || !info->block_samples ||
        capacity_frames > SIZE_MAX / sizeof(*output) / info->channels)
        return ROM3DS_INVALID_ARGUMENT;
    while (n < capacity_frames && decoder->position < info->sample_count) {
        uint32_t block = decoder->position / info->block_samples;
        uint32_t sample;
        if (block >= info->block_count) block = info->block_count - 1;
        sample = decoder->position - block * info->block_samples;
        uint32_t stride = block == info->block_count - 1
                          ? info->last_block_padded_size : info->block_size;
        uint64_t block_offset = (uint64_t)block * info->block_size * info->channels;
        uint32_t c;
        if (info->encoding == BCSTM_DSP_ADPCM) {
            for (c = 0; c < info->channels; ++c) {
                const unsigned char *p = info->data + block_offset + (uint64_t)c * stride;
                if ((p[(sample / 14) * 8] >> 4) > 7) {
                    *frames_read = n;
                    return ROM3DS_INVALID_FORMAT;
                }
            }
        }
        for (c = 0; c < info->channels; ++c) {
            const unsigned char *p = info->data + block_offset + (uint64_t)c * stride;
            int16_t value;
            if (info->encoding == BCSTM_PCM8) {
                int32_t v = p[sample];
                value = (int16_t)((v < 128 ? v : v - 256) * 256);
            } else if (info->encoding == BCSTM_PCM16) {
                value = (int16_t)signed16(p + (size_t)sample * 2);
            } else {
                uint32_t index = sample % 14, offset = (sample / 14) * 8;
                unsigned header = p[offset], byte = p[offset + 1 + index / 2];
                int nibble = index % 2 ? byte & 15 : byte >> 4;
                int64_t v;
                int32_t rounded;
                if (nibble >= 8) nibble -= 16;
                v = (int64_t)nibble * (1 << (header & 15)) * 2048 + 1024 +
                    (int64_t)decoder->coefficients[c][(header >> 4) * 2] *
                    decoder->history1[c] +
                    (int64_t)decoder->coefficients[c][(header >> 4) * 2 + 1] *
                    decoder->history2[c];
                rounded = (int32_t)(v >= 0 ? v / 2048 : -((-v + 2047) / 2048));
                value = clamp_sample(rounded);
                decoder->history2[c] = decoder->history1[c];
                decoder->history1[c] = value;
            }
            output[n * info->channels + c] = value;
        }
        ++n;
        ++decoder->position;
    }
    *frames_read = n;
    return ROM3DS_OK;
}
