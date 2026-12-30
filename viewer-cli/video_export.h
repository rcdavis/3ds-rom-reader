#ifndef VIDEO_EXPORT_H
#define VIDEO_EXPORT_H

#include "3dsrom.h"

rom3ds_result export_video(rom3ds *rom, const rom3ds_entry *entry,
                          const char *output, int stream_id,
                          char *error, size_t error_size);

#endif
