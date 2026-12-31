#include "3dscwav.h"
#include "dspadpcm.h"

#include <string.h>

#define ABSENT 0xffffffffu

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t u16(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static int16_t s16(const unsigned char *p)
{
    int32_t v = (int32_t)u16(p);
    return (int16_t)(v < 0x8000 ? v : v - 0x10000);
}

static int fits(uint64_t offset, uint64_t length, uint64_t size)
{
    return offset <= size && length <= size - offset;
}

/*
 * CWAR and CWAV share a header: two blocks, located by typed references. Each
 * block starts with its magic and a size.
 */
static int blocks(const unsigned char *p, size_t size, const char *magic,
                  const unsigned types[2], const char *const names[2],
                  const unsigned char *block[2], size_t block_size[2])
{
    uint32_t header, count, i, j;

    if (size < 0x14 || memcmp(p, magic, 4) != 0 || p[4] != 0xff || p[5] != 0xfe)
        return 0;
    header = u16(p + 6);
    if (u32(p + 0xc) > size || u32(p + 0xc) < header) return 0;
    size = u32(p + 0xc);
    count = u16(p + 0x10);
    if (count < 2 || !fits(0x14, (uint64_t)count * 12, header)) return 0;
    for (j = 0; j < 2; j++) {
        block[j] = NULL;
        for (i = 0; i < count; i++) {
            const unsigned char *ref = p + 0x14 + (size_t)i * 12;
            uint32_t offset = u32(ref + 4), length = u32(ref + 8);
            if (u16(ref) != types[j]) continue;
            if (length < 8 || !fits(offset, length, size) ||
                memcmp(p + offset, names[j], 4) != 0)
                return 0;
            block[j] = p + offset;
            block_size[j] = length;
            break;
        }
        if (!block[j]) return 0;
    }
    return 1;
}

rom3ds_result cwar_parse(const void *buffer, size_t size, cwar_info *info)
{
    static const unsigned types[2] = {0x6800, 0x6801};
    static const char *const names[2] = {"INFO", "FILE"};
    const unsigned char *block[2];
    size_t block_size[2];

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (!blocks(buffer, size, "CWAR", types, names, block, block_size) ||
        block_size[0] < 12 || u32(block[0] + 8) > (block_size[0] - 12) / 12)
        return ROM3DS_INVALID_FORMAT;
    info->wave_count = u32(block[0] + 8);
    info->info = block[0];
    info->info_size = block_size[0];
    info->file = block[1];
    info->file_size = block_size[1];
    return ROM3DS_OK;
}

rom3ds_result cwar_wave(const cwar_info *info, uint32_t index,
                        const unsigned char **data, size_t *size)
{
    const unsigned char *ref;
    uint32_t offset, length;

    if (!info || !info->info || !data || !size || index >= info->wave_count)
        return ROM3DS_INVALID_ARGUMENT;
    ref = info->info + 12 + (size_t)index * 12;
    offset = u32(ref + 4);
    length = u32(ref + 8);
    /* Offsets are relative to the data following the FILE block header. */
    if (u16(ref) != 0x1f00 || offset == ABSENT ||
        !fits(8 + (uint64_t)offset, length, info->file_size))
        return ROM3DS_INVALID_FORMAT;
    *data = info->file + 8 + offset;
    *size = length;
    return ROM3DS_OK;
}

/* Fills channel `c` of `info` from its entry in the INFO block. */
static int channel(cwav_info *info, uint32_t c, const unsigned char *block,
                   size_t block_size, uint64_t table, const unsigned char *data,
                   size_t data_size)
{
    const unsigned char *ref = block + table + 4 + (size_t)c * 8;
    uint64_t at = table + u32(ref + 4), adpcm;
    uint32_t samples, i;

    if (u16(ref) != 0x7100 || !fits(at, 0x14, block_size) ||
        u16(block + at) != 0x1f00)
        return 0;
    samples = u32(block + at + 4);
    if (samples == ABSENT || !fits(8, samples, data_size)) return 0;
    info->data[c] = data + 8 + samples;
    info->data_size[c] = data_size - 8 - samples;
    if (info->encoding != CWAV_DSP_ADPCM) return 1;
    if (u16(block + at + 8) != 0x0300 || u32(block + at + 0xc) == ABSENT)
        return 0;
    adpcm = at + u32(block + at + 0xc);
    if (!fits(adpcm, 0x26, block_size)) return 0;
    for (i = 0; i < 16; i++)
        info->coefficients[c][i] = s16(block + adpcm + i * 2);
    info->history1[c] = s16(block + adpcm + 0x22);
    info->history2[c] = s16(block + adpcm + 0x24);
    if (info->loops) {
        if (!fits(adpcm, 0x2c, block_size)) return 0;
        info->loop_predictor_scale[c] = (uint16_t)u16(block + adpcm + 0x26);
        info->loop_history1[c] = s16(block + adpcm + 0x28);
        info->loop_history2[c] = s16(block + adpcm + 0x2a);
    }
    return 1;
}

rom3ds_result cwav_parse(const void *buffer, size_t size, cwav_info *info)
{
    static const unsigned types[2] = {0x7000, 0x7001};
    static const char *const names[2] = {"INFO", "DATA"};
    const unsigned char *block[2], *p;
    size_t block_size[2];
    uint32_t channels, c;
    const uint64_t table = 0x1c;

    if (!buffer || !info) return ROM3DS_INVALID_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (!blocks(buffer, size, "CWAV", types, names, block, block_size) ||
        block_size[0] < table + 4)
        return ROM3DS_INVALID_FORMAT;
    p = block[0];
    channels = u32(p + table);
    if (p[8] > CWAV_IMA_ADPCM || u32(p + 0xc) == 0 || channels == 0 ||
        channels > CWAV_MAX_CHANNELS || u32(p + 0x10) > u32(p + 0x14) ||
        !fits(table + 4, (uint64_t)channels * 8, block_size[0]))
        return ROM3DS_INVALID_FORMAT;
    info->encoding = (cwav_encoding)p[8];
    info->loops = p[9] != 0;
    info->sample_rate = u32(p + 0xc);
    info->loop_start = u32(p + 0x10);
    info->sample_count = u32(p + 0x14);
    info->channels = channels;
    for (c = 0; c < channels; c++)
        if (!channel(info, c, p, block_size[0], table, block[1], block_size[1])) {
            memset(info, 0, sizeof(*info));
            return ROM3DS_INVALID_FORMAT;
        }
    return ROM3DS_OK;
}

const char *cwav_encoding_name(cwav_encoding encoding)
{
    static const char *const names[] = {"PCM8", "PCM16", "DSP-ADPCM", "IMA-ADPCM"};
    return (unsigned)encoding <= CWAV_IMA_ADPCM ? names[encoding] : "unknown";
}

rom3ds_result cwav_decoder_init(const cwav_info *info, cwav_decoder *decoder)
{
    uint64_t bytes;
    uint32_t c;

    if (!info || !decoder) return ROM3DS_INVALID_ARGUMENT;
    memset(decoder, 0, sizeof(*decoder));
    if (info->encoding == CWAV_IMA_ADPCM) return ROM3DS_UNSUPPORTED;
    if ((unsigned)info->encoding > CWAV_IMA_ADPCM || info->channels == 0 ||
        info->channels > CWAV_MAX_CHANNELS)
        return ROM3DS_INVALID_FORMAT;
    bytes = info->sample_count;
    if (info->encoding == CWAV_PCM16) bytes *= 2;
    if (info->encoding == CWAV_DSP_ADPCM)
        bytes = bytes / 14 * 8 + (bytes % 14 ? 1 + (bytes % 14 + 1) / 2 : 0);
    for (c = 0; c < info->channels; c++)
        if (!info->data[c] || bytes > info->data_size[c])
            return ROM3DS_INVALID_FORMAT;
    decoder->info = *info;
    for (c = 0; c < info->channels; c++) {
        decoder->history1[c] = info->history1[c];
        decoder->history2[c] = info->history2[c];
    }
    return ROM3DS_OK;
}

rom3ds_result cwav_decoder_read(cwav_decoder *decoder, int16_t *output,
                                size_t capacity_frames, size_t *frames_read)
{
    const cwav_info *info;
    size_t n = 0;

    if (!frames_read) return ROM3DS_INVALID_ARGUMENT;
    *frames_read = 0;
    if (!decoder || (capacity_frames && !output)) return ROM3DS_INVALID_ARGUMENT;
    info = &decoder->info;
    if (!info->channels ||
        capacity_frames > SIZE_MAX / sizeof(*output) / info->channels)
        return ROM3DS_INVALID_ARGUMENT;
    while (n < capacity_frames && decoder->position < info->sample_count) {
        uint32_t position = decoder->position, c;
        if (info->encoding == CWAV_DSP_ADPCM)
            for (c = 0; c < info->channels; c++) {
                unsigned header = decoder->loop_context &&
                    position / 14 == info->loop_start / 14 ?
                    info->loop_predictor_scale[c] :
                    info->data[c][(size_t)(position / 14) * 8];
                if (header > 255 || (header >> 4) > 7) {
                    *frames_read = n;
                    return ROM3DS_INVALID_FORMAT;
                }
            }
        for (c = 0; c < info->channels; c++) {
            const unsigned char *p = info->data[c];
            int16_t value;
            if (info->encoding == CWAV_PCM8)
                value = (int16_t)((p[position] < 128 ? p[position]
                                                     : p[position] - 256) * 256);
            else if (info->encoding == CWAV_PCM16)
                value = s16(p + (size_t)position * 2);
            else if (decoder->loop_context && position / 14 == info->loop_start / 14)
                value = dsp_adpcm_sample_header(p, position, info->coefficients[c],
                                                &decoder->history1[c],
                                                &decoder->history2[c],
                                                info->loop_predictor_scale[c]);
            else
                value = dsp_adpcm_sample(p, position, info->coefficients[c],
                                         &decoder->history1[c], &decoder->history2[c]);
            output[n * info->channels + c] = value;
        }
        ++n;
        ++decoder->position;
    }
    *frames_read = n;
    return ROM3DS_OK;
}

rom3ds_result cwav_decoder_seek_loop(cwav_decoder *decoder)
{
    uint32_t c;
    if (!decoder || !decoder->info.channels) return ROM3DS_INVALID_ARGUMENT;
    if (!decoder->info.loops || decoder->info.loop_start >= decoder->info.sample_count)
        return ROM3DS_INVALID_ARGUMENT;
    decoder->position = decoder->info.loop_start;
    decoder->loop_context = 1;
    for (c = 0; c < decoder->info.channels; ++c) {
        decoder->history1[c] = decoder->info.loop_history1[c];
        decoder->history2[c] = decoder->info.loop_history2[c];
    }
    return ROM3DS_OK;
}
