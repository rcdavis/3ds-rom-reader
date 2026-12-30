#include "wave_export.h"

#include <stdio.h>
#include <string.h>

#define CHUNK_FRAMES 1024

static void put_le(unsigned char *p, uint32_t value, int bytes)
{
    int i;
    for (i = 0; i < bytes; i++) p[i] = (unsigned char)(value >> (8 * i));
}

rom3ds_result export_wave(const cwav_info *info, const char *output)
{
    cwav_decoder decoder;
    int16_t samples[CHUNK_FRAMES * CWAV_MAX_CHANNELS];
    unsigned char bytes[CHUNK_FRAMES * CWAV_MAX_CHANNELS * 2], header[44];
    uint64_t data_size;
    uint32_t block;
    size_t frames, i;
    FILE *file;
    rom3ds_result result = cwav_decoder_init(info, &decoder);

    if (result != ROM3DS_OK) return result;
    block = info->channels * 2;
    data_size = (uint64_t)info->sample_count * block;
    if (data_size > UINT32_MAX - 36 || info->sample_rate > UINT32_MAX / block)
        return ROM3DS_LIMIT_EXCEEDED;
    memcpy(header, "RIFF....WAVEfmt ", 16);
    put_le(header + 4, (uint32_t)data_size + 36, 4);
    put_le(header + 16, 16, 4);
    put_le(header + 20, 1, 2);
    put_le(header + 22, info->channels, 2);
    put_le(header + 24, info->sample_rate, 4);
    put_le(header + 28, info->sample_rate * block, 4);
    put_le(header + 32, block, 2);
    put_le(header + 34, 16, 2);
    memcpy(header + 36, "data", 4);
    put_le(header + 40, (uint32_t)data_size, 4);

    file = fopen(output, "wb");
    if (!file) return ROM3DS_IO_ERROR;
    if (fwrite(header, 1, sizeof header, file) != sizeof header)
        result = ROM3DS_IO_ERROR;
    while (result == ROM3DS_OK) {
        result = cwav_decoder_read(&decoder, samples, CHUNK_FRAMES, &frames);
        if (result != ROM3DS_OK || frames == 0) break;
        for (i = 0; i < frames * info->channels; i++)
            put_le(bytes + i * 2, (uint16_t)samples[i], 2);
        if (fwrite(bytes, block, frames, file) != frames) result = ROM3DS_IO_ERROR;
    }
    if (fclose(file) == EOF && result == ROM3DS_OK) result = ROM3DS_IO_ERROR;
    if (result != ROM3DS_OK) remove(output);
    return result;
}
