#ifndef WAVE_EXPORT_H
#define WAVE_EXPORT_H

#include "3dscwav.h"

/* Decodes a whole wave to a 16-bit PCM WAV file. A partial file is removed. */
rom3ds_result export_wave(const cwav_info *info, const char *output);

#endif
