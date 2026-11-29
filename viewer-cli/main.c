#include "3dsrom.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    size_t i;
    int status = 0;

    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        printf("Usage: %s <unencrypted.3ds>\n", argv[0]);
        return 0;
    }
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <unencrypted.3ds>\n", argv[0]);
        return 1;
    }
    result = rom3ds_open(argv[1], &rom);
    if (result != ROM3DS_OK) {
        fprintf(stderr, "%s: %s\n", argv[1], rom3ds_error_string(result));
        return 1;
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
        fprintf(stderr, "%s: %s\n", argv[1], rom3ds_error_string(result));
        status = 1;
    }
    for (i = 0; i < listing.count; ++i) free(listing.directories[i].path);
    free(listing.directories);
    rom3ds_close(rom);
    return status;
}
