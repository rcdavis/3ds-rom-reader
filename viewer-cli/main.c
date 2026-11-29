#include "3dsrom.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#define ERROR_LOG "3dsrom-viewer-error.log"

static int log_is_input(const char *path)
{
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION input_info, log_info;
    HANDLE input, log;
    int same;

    input = CreateFileA(path, FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_EXISTING, 0, NULL);
    if (input == INVALID_HANDLE_VALUE) return 0;
    log = CreateFileA(ERROR_LOG, FILE_READ_ATTRIBUTES,
                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING, 0, NULL);
    if (log == INVALID_HANDLE_VALUE) {
        CloseHandle(input);
        return 0;
    }
    if (!GetFileInformationByHandle(input, &input_info) ||
        !GetFileInformationByHandle(log, &log_info)) {
        CloseHandle(input);
        CloseHandle(log);
        return -1;
    }
    same = input_info.dwVolumeSerialNumber == log_info.dwVolumeSerialNumber &&
           input_info.nFileIndexHigh == log_info.nFileIndexHigh &&
           input_info.nFileIndexLow == log_info.nFileIndexLow;
    CloseHandle(input);
    CloseHandle(log);
    return same;
#else
    struct stat input_info, log_info;
    if (stat(path, &input_info) != 0 || stat(ERROR_LOG, &log_info) != 0)
        return 0;
    return input_info.st_dev == log_info.st_dev && input_info.st_ino == log_info.st_ino;
#endif
}

static void report_error(FILE *log, const char *format, ...)
{
    va_list args, copy;
    int failed;

    va_start(args, format);
    va_copy(copy, args);
    vfprintf(stderr, format, args);
    failed = vfprintf(log, format, copy) < 0;
    va_end(copy);
    va_end(args);
    if (failed || fflush(log) == EOF)
        fprintf(stderr, "Cannot write to %s: %s\n", ERROR_LOG, strerror(errno));
}

struct directory {
    rom3ds_directory id;
    char *path;
};

struct listing {
    struct directory *directories;
    size_t count;
    size_t capacity;
    const char *path;
    rom3ds_result error;
};

static int add_directory(struct listing *listing, rom3ds_directory id, char *path)
{
    struct directory *directories;
    size_t i, capacity;

    for (i = 0; i < listing->count; ++i) {
        if (listing->directories[i].id == id) {
            listing->error = ROM3DS_INVALID_FORMAT;
            return 0;
        }
    }
    if (listing->count == listing->capacity) {
        if (listing->capacity > SIZE_MAX / 2 / sizeof(*directories)) {
            listing->error = ROM3DS_OUT_OF_MEMORY;
            return 0;
        }
        capacity = listing->capacity ? listing->capacity * 2 : 16;
        directories = realloc(listing->directories, capacity * sizeof(*directories));
        if (!directories) {
            listing->error = ROM3DS_OUT_OF_MEMORY;
            return 0;
        }
        listing->directories = directories;
        listing->capacity = capacity;
    }
    listing->directories[listing->count].id = id;
    listing->directories[listing->count].path = path;
    ++listing->count;
    return 1;
}

static int list_entry(const rom3ds_entry *entry, void *user)
{
    struct listing *listing = user;
    size_t prefix = strlen(listing->path), name = strlen(entry->name);
    char *path;

    if (prefix > SIZE_MAX - 2 || name > SIZE_MAX - prefix - 2) {
        listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    path = malloc(prefix + name + 2);
    if (!path) {
        listing->error = ROM3DS_OUT_OF_MEMORY;
        return 1;
    }
    memcpy(path, listing->path, prefix);
    path[prefix] = '/';
    memcpy(path + prefix + 1, entry->name, name + 1);
    if (entry->type == ROM3DS_DIRECTORY) {
        if (!add_directory(listing, entry->directory, path)) {
            free(path);
            return 1;
        }
    } else {
        if (puts(path) == EOF) listing->error = ROM3DS_IO_ERROR;
        free(path);
    }
    return listing->error != ROM3DS_OK;
}

int main(int argc, char **argv)
{
    rom3ds *rom;
    rom3ds_result result;
    struct listing listing = {0};
    FILE *log;
    size_t i;
    int status = 0;

    if (argc == 2 && strcmp(argv[1], "--help") != 0) {
        int same = log_is_input(argv[1]);
        if (same != 0) {
            fprintf(stderr, same > 0
                    ? "Cannot overwrite %s: it is the input image\n"
                    : "Cannot check whether %s is the input image\n", ERROR_LOG);
            return 1;
        }
    }
    log = fopen(ERROR_LOG, "w");
    if (!log) {
        fprintf(stderr, "Cannot open %s: %s\n", ERROR_LOG, strerror(errno));
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        printf("Usage: %s <unencrypted.3ds>\n", argv[0]);
        goto done;
    }
    if (argc != 2) {
        report_error(log, "Usage: %s <unencrypted.3ds>\n", argv[0]);
        status = 1;
        goto done;
    }
    result = rom3ds_open(argv[1], &rom);
    if (result != ROM3DS_OK) {
        report_error(log, "%s: %s\n", argv[1], rom3ds_error_string(result));
        status = 1;
        goto done;
    }
    if (!add_directory(&listing, ROM3DS_ROOT, NULL)) {
        result = listing.error;
    } else {
        result = ROM3DS_OK;
        for (i = 0; i < listing.count; ++i) {
            listing.path = listing.directories[i].path ? listing.directories[i].path : "";
            result = rom3ds_list(rom, listing.directories[i].id, list_entry, &listing);
            if (listing.error != ROM3DS_OK) result = listing.error;
            if (result != ROM3DS_OK) break;
        }
    }
    if (result == ROM3DS_OK && fflush(stdout) == EOF) result = ROM3DS_IO_ERROR;
    if (result != ROM3DS_OK) {
        report_error(log, "%s: %s\n", argv[1], rom3ds_error_string(result));
        status = 1;
    }
    for (i = 0; i < listing.count; ++i) free(listing.directories[i].path);
    free(listing.directories);
    rom3ds_close(rom);
done:
    if (fclose(log) == EOF) {
        fprintf(stderr, "Cannot close %s: %s\n", ERROR_LOG, strerror(errno));
        status = 1;
    }
    return status;
}
