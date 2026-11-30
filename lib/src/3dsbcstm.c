#include "3dsbcstm.h"

#include <string.h>

#define MAX_CHANNELS 16
#define MAX_BLOCKS 16
#define STREAM_INFO_SIZE 0x34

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
    if (encoding > BCSTM_IMA_ADPCM || channels == 0 || channels > MAX_CHANNELS ||
        u32(s + 4) == 0 || blocks == 0 || block_size == 0 ||
        u32(s + 0x1c) > last_padded || last_padded > block_size ||
        u16(s + 0x30) != 0x1f00)
        return ROM3DS_INVALID_FORMAT;
    /* Sample data starts at an offset relative to the end of the DATA header. */
    if (u32(s + 0x34) > data_size - 8) return ROM3DS_INVALID_FORMAT;
    samples = data_at + 8 + u32(s + 0x34);
    if (channels * (((uint64_t)blocks - 1) * block_size + last_padded) >
        data_at + data_size - samples)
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
    return ROM3DS_OK;
}

const char *bcstm_encoding_name(bcstm_encoding encoding)
{
    static const char *const names[] = {"PCM8", "PCM16", "DSP-ADPCM", "IMA-ADPCM"};
    return (unsigned)encoding <= BCSTM_IMA_ADPCM ? names[encoding] : "unknown";
}
