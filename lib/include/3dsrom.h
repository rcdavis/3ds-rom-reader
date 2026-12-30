#ifndef ROM3DS_H
#define ROM3DS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rom3ds rom3ds;
typedef uint32_t rom3ds_directory;

#define ROM3DS_ROOT ((rom3ds_directory)0)

typedef enum {
    ROM3DS_OK = 0,
    ROM3DS_IO_ERROR,
    ROM3DS_INVALID_FORMAT,
    ROM3DS_ENCRYPTED,
    ROM3DS_NO_ROMFS,
    ROM3DS_OUT_OF_MEMORY,
    ROM3DS_INVALID_ARGUMENT,
    ROM3DS_UNSUPPORTED,
    ROM3DS_LIMIT_EXCEEDED,
    ROM3DS_DECODE_ERROR
} rom3ds_result;

typedef enum {
    ROM3DS_DIRECTORY,
    ROM3DS_FILE
} rom3ds_entry_type;

typedef struct {
    rom3ds_entry_type type;
    /* UTF-8 name; valid only during the callback. */
    const char *name;
    /* Only valid for a directory. */
    rom3ds_directory directory;
    /* Only valid for a file. Copy the entry to retain its data location. */
    uint64_t size;
    uint64_t data_offset;
} rom3ds_entry;

/* Return nonzero to stop listing early. */
typedef int (*rom3ds_entry_callback)(const rom3ds_entry *entry, void *user);

rom3ds_result rom3ds_open(const char *path, rom3ds **out);
void rom3ds_close(rom3ds *rom);
rom3ds_result rom3ds_list(rom3ds *rom, rom3ds_directory directory,
                         rom3ds_entry_callback callback, void *user);
/* Reads exactly length bytes; offset and length must fit within the file. */
rom3ds_result rom3ds_read(rom3ds *rom, const rom3ds_entry *file,
                         uint64_t offset, void *buffer, size_t length);
const char *rom3ds_error_string(rom3ds_result result);

#ifdef __cplusplus
}
#endif
#endif
