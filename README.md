# 3ds-rom-reader

A C99 static library for browsing and reading raw files from the application
RomFS in an **unencrypted** 3DS cartridge image (`.3ds`/CCI). Encrypted NCCH
partitions are rejected; decrypt your own image separately. The library does
not decode game-specific asset formats, read other partitions, or verify
cryptographic signatures or IVFC hashes. Treat ROM contents as untrusted.

## CMake

```cmake
include(FetchContent)
FetchContent_Declare(3ds_rom_reader
    GIT_REPOSITORY https://github.com/rcdavis/3ds-rom-reader.git
    GIT_TAG <commit-or-tag>
)
FetchContent_MakeAvailable(3ds_rom_reader)
target_link_libraries(your_target PRIVATE 3dsrom::3dsrom)
```

## Usage

```c
#include <3dsrom.h>
#include <stdio.h>

static int print_entry(const rom3ds_entry *entry, void *user)
{
    (void)user;
    printf("%s%s\n", entry->name,
           entry->type == ROM3DS_DIRECTORY ? "/" : "");
    return 0;
}

int main(int argc, char **argv)
{
    rom3ds *rom;
    rom3ds_result result;
    if (argc != 2) return 1;
    result = rom3ds_open(argv[1], &rom);
    if (result != ROM3DS_OK) {
        fprintf(stderr, "%s\n", rom3ds_error_string(result));
        return 1;
    }
    result = rom3ds_list(rom, ROM3DS_ROOT, print_entry, NULL);
    if (result != ROM3DS_OK)
        fprintf(stderr, "%s\n", rom3ds_error_string(result));
    rom3ds_close(rom);
    return result != ROM3DS_OK;
}
```

List subdirectories using their `directory` value and read file contents with
`rom3ds_read`, including partial reads. A callback may copy a file entry for
later reads, but its `name` pointer is valid only during the callback.
Directory identifiers and file entries are valid only with the open ROM from
which they came. Return nonzero from a callback to stop listing. Names are
converted from UTF-16LE to UTF-8. Calls on the same ROM handle must not run
concurrently. Always check returned errors.

For local development, run `cmake -S . -B build`, `cmake --build build`, and
`ctest --test-dir build --output-on-failure`.

## CLI viewer

Build the project as above, then list all files in the application RomFS:

```sh
./build/viewer-cli/3dsrom-viewer "path/to/game.3ds"
```

To list standalone textures instead:

```sh
./build/viewer-cli/3dsrom-viewer --textures "path/to/game.3ds"
```

Texture listing matches `.bctex` filenames case-insensitively. It does not
validate their contents, recognize other texture formats, or inspect archives
for embedded textures.

The viewer prints one UTF-8 path per file, starting with `/`, including files
in subdirectories. It reports errors on stderr and exits nonzero if the image
cannot be opened or fully listed. Errors are also written to
`3dsrom-viewer-error.log` in the current working directory. The file is
created or overwritten on every run, including successful runs; failure to
open or write it is reported on stderr. The viewer refuses to overwrite the
input image if it is also the log file. Only unencrypted cartridge images are
supported. The viewer is built only when this project is the top-level CMake
project, not when it is included through FetchContent.
