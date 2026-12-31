#ifndef MOFLEX3DS_H
#define MOFLEX3DS_H

#include "3dsrom.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Read exactly length bytes at offset, or return an error. */
typedef rom3ds_result (*moflex_read_callback)(void *user, uint64_t offset,
                                              void *buffer, size_t length);

typedef enum {
    MOFLEX_VIDEO = 1,
    MOFLEX_AUDIO = 2,
    MOFLEX_VIDEO_STEREO = 3,
    MOFLEX_DATA = 4,
    MOFLEX_OTHER = 5
} moflex_stream_type;

typedef struct {
    uint8_t id;
    moflex_stream_type type;
    uint32_t descriptor_type;
    uint8_t codec;
    uint8_t stereo_layout; /* raw layout byte for descriptor type 3 */
    uint32_t width, height;
    /* Video frame rate is timebase_den / timebase_num. */
    uint32_t timebase_num, timebase_den;
    uint32_t sample_rate, channels;
} moflex_stream;

/* One encoded fragment. Fragments of a frame can span multiple blocks; append
   fragments with the same stream ID until end_frame is set. */
typedef struct {
    uint8_t stream_id;
    int end_frame;
    uint64_t offset;
    uint32_t size;
    uint64_t block_timestamp; /* microseconds, most recent sync block */
    uint64_t timestamp; /* packet timestamp in microseconds, valid at end_frame */
} moflex_fragment;

/* Parser state. The callback and its context must remain valid while in use. */
typedef struct {
    moflex_read_callback read;
    void *user;
    uint64_t size, cursor, block_end, timestamp;
    uint32_t block_size;
    uint8_t flags;
    int in_block;
    uint8_t present[256];
    moflex_stream streams[256];
    uint32_t stream_count;
} moflex_reader;

/*
 * Opens a MOFLEX stream without reading the whole file. Initial descriptors
 * are available in streams[id] when present[id] is nonzero. Later sync blocks
 * can update or add descriptors while iterating. Video codec 0 is Mobiclip;
 * audio codecs 0, 1 and 2 are FastAudio, IMA ADPCM and PCM16LE respectively.
 * Unknown codec numbers are preserved. Does not decode media.
 */
rom3ds_result moflex_open(moflex_reader *reader, uint64_t size,
                          moflex_read_callback read, void *user);

/*
 * Reads the next encoded fragment's location. *available is 0 at clean EOF.
 * The fragment remains in the source; use the callback at offset for size
 * bytes. Errors include ROM3DS_INVALID_FORMAT and callback errors; after an
 * error the reader must be reopened before iterating again.
 */
rom3ds_result moflex_next(moflex_reader *reader, moflex_fragment *fragment,
                          int *available);

typedef struct moflex_video_assembler moflex_video_assembler;

typedef struct {
    /* Descriptor as it was when the first fragment was read. */
    moflex_stream stream;
    const unsigned char *data;
    size_t size;
    uint64_t first_block_timestamp, last_block_timestamp;
    uint64_t timestamp; /* packet timestamp in microseconds */
} moflex_video_frame;

typedef moflex_video_assembler moflex_media_assembler;
typedef moflex_video_frame moflex_media_packet;

/* Assemble video and audio packets in completion order, skipping data streams.
 * The buffer limit, lifetime, and error rules match the video assembler. */
rom3ds_result moflex_media_assembler_open(moflex_reader *reader, size_t max_buffered_bytes,
                                          moflex_media_assembler **out);
rom3ds_result moflex_media_assembler_next(moflex_media_assembler *assembler,
                                          moflex_media_packet *packet, int *available);
void moflex_media_assembler_close(moflex_media_assembler *assembler);

/*
 * Start at a video-frame boundary, normally immediately after moflex_open.
 * The reader and its callback must remain alive and must not be used directly
 * until the assembler is closed. max_buffered_bytes limits the total retained
 * payload allocation across all video streams; it must be nonzero.
 */
rom3ds_result moflex_video_assembler_open(moflex_reader *reader,
                                          size_t max_buffered_bytes,
                                          moflex_video_assembler **out);

/*
 * Return the next complete encoded video frame, in completion order; skip
 * non-video streams. The frame data is valid until the next call or close.
 * The first/last block timestamps are not presentation timestamps;
 * timestamp is the completed packet's timestamp.
 * A clean EOF sets *available to 0; an unfinished video frame is invalid.
 * If the limit is exceeded, returns ROM3DS_LIMIT_EXCEEDED. After an iteration
 * error, close the assembler and reopen the reader.
 */
rom3ds_result moflex_video_assembler_next(moflex_video_assembler *assembler,
                                          moflex_video_frame *frame,
                                          int *available);
void moflex_video_assembler_close(moflex_video_assembler *assembler);

#ifdef __cplusplus
}
#endif
#endif
