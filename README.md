# 3ds-rom-reader

A C99 static library for browsing and reading raw files from the application
RomFS in an **unencrypted** 3DS cartridge image (`.3ds`/CCI). Encrypted NCCH
partitions are rejected; decrypt your own image separately. The library parses
selected asset formats described below. It does not read other partitions or
verify cryptographic signatures or IVFC hashes. Treat ROM contents as untrusted.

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

## BCTEX textures

`3dsbctex.h` parses a `.bctex` (little-endian CGFX) file that has been read
into memory, for example with `rom3ds_read`:

```c
#include <3dsbctex.h>

bctex_info info;
if (bctex_parse(buffer, size, &info) == ROM3DS_OK)
    printf("%s: %ux%u %s\n", info.name, info.width, info.height,
           bctex_format_name(info.format));
```

`bctex_info` provides the name, dimensions, mip level count, pixel format, and
a pointer to the raw pixel data (`data`, `data_size`). `name` and `data` point
into your buffer, so keep it alive while using them. The pixel data is not
decoded by `bctex_parse`: it remains in the console's 8x8 tiled layout, with
ETC1/ETC1A4 data still compressed. `bctex_parse` describes the first texture of a file
(`texture_count` reports how many it declares) and `bctex_parse_index` any
other, such as the textures inside a `.bcres`. For a cube map, `face_count` is
6 and `data` points to the first face. Malformed or truncated input
returns `ROM3DS_INVALID_FORMAT`.

`bctex_decode` converts a mip level of the first face to 8-bit RGBA, top row
first, for every format (RGBA8, RGB8, RGBA5551, RGB565, RGBA4, LA8, HILO8, L8,
A8, LA4, L4, A4, ETC1, ETC1A4). `bctex_level_dimensions` gives the level's size:
the width and height halved per level, never below 1.

```c
uint32_t w, h;
if (bctex_level_dimensions(&info, 0, &w, &h) == ROM3DS_OK) {
    unsigned char *rgba = malloc((size_t)w * h * 4);
    if (rgba && bctex_decode(&info, 0, rgba, (size_t)w * h * 4) == ROM3DS_OK)
        use(rgba, w, h);
    free(rgba);
}
```

Luminance formats replicate to red, green and blue, A8 has black colour, and
HILO8 puts its two bytes in red and green. The channel layouts follow the
PICA200 formats and were checked visually against the game's textures.

## Archives and models

`3dsarc.h` reads the archives that hold most 3D data. `darc_list` lists the
entries of a `.arc` (DARC) archive in memory, giving each path (UTF-8, relative
to the archive root) and the offset and size of each file within the buffer.
`lz11_decompress` unpacks a `.zrc` (LZ11) file into a `malloc`ed buffer, which
is usually a DARC archive.

`3dsbcres.h` parses a `.bcres` file (a little-endian CGFX container, also found
with other extensions) already in memory. `bcres_parse` validates the header
and every object dictionary and reports how many objects of each `bcres_type`
it holds (models, textures, LUTs, shaders, cameras, lights, fogs, scenes,
animations, emitters, and so on); `bcres_list` calls back with the name of each
object of one type, and `bcres_list_models` is shorthand for models:

```c
#include <3dsbcres.h>

bcres_info info;
if (bcres_parse(buffer, size, &info) == ROM3DS_OK)
    printf("%u models, %u textures\n", info.counts[BCRES_MODELS],
           info.counts[BCRES_TEXTURES]);
```

Only names and counts are read; object contents such as model geometry are not
decoded. Textures embedded in a container can be described with
`bctex_parse_index` from `3dsbctex.h` (see below). All functions return
`ROM3DS_INVALID_FORMAT` for malformed or truncated input.

For local development, run `cmake -S . -B build`, `cmake --build build`, and
`ctest --test-dir build --output-on-failure`.

## BCSTM sound

`3dsbcstm.h` parses the header of a `.bcstm` stream that has been read into
memory:

```c
bcstm_info info;
if (bcstm_parse(buffer, size, &info) == ROM3DS_OK)
    printf("%s %u Hz, %u channel(s), %u frames\n",
           bcstm_encoding_name(info.encoding), info.sample_rate,
           info.channels, info.sample_count);
```

`info.data` points at the raw, encoded sample data inside `buffer`.
`bcstm_decoder_init` and `bcstm_decoder_read` decode PCM8, PCM16 and DSP-ADPCM
sequentially to interleaved signed 16-bit samples in host byte order:

```c
bcstm_decoder decoder;
int16_t samples[1024 * BCSTM_MAX_CHANNELS];
size_t frames;
rom3ds_result result = bcstm_decoder_init(&info, &decoder);
while (result == ROM3DS_OK) {
    result = bcstm_decoder_read(&decoder, samples, 1024, &frames);
    if (result != ROM3DS_OK || frames == 0) break;
    use_audio(samples, frames, info.channels, info.sample_rate);
}
```

Keep the original buffer alive and unchanged while decoding. Frames are not
looped automatically; `loop_start` and `sample_count` provide the loop range.
IMA ADPCM returns `ROM3DS_UNSUPPORTED`. Inconsistent block sizes or sample
counts return `ROM3DS_INVALID_FORMAT`; the metadata parser can still inspect
such streams. Sounds embedded in CSAR archives are decoded as described under
CWAR and CWAV waves.

## MOFLEX video

`3dsmoflex.h` reads MOFLEX stream descriptors and locates encoded video, audio
and data fragments without loading the entire movie. A callback reads exactly
the requested range; for ROM files it can call `rom3ds_read`:

```c
typedef struct {
    rom3ds *rom;
    rom3ds_entry file;
} movie_source;

static rom3ds_result movie_read(void *user, uint64_t offset, void *data, size_t size)
{
    movie_source *source = user;
    return rom3ds_read(source->rom, &source->file, offset, data, size);
}

/* source.file is a copied ROM file entry; keep source and source.rom alive. */
moflex_reader movie;
moflex_fragment fragment;
int available;
rom3ds_result result = moflex_open(&movie, source.file.size, movie_read, &source);
while (result == ROM3DS_OK) {
    result = moflex_next(&movie, &fragment, &available);
    if (result != ROM3DS_OK || !available) break;
    /* Read fragment.size bytes at fragment.offset with movie_read. */
}
```

Stream descriptors are indexed by stream ID in `movie.streams` and present
when `movie.present[id]` is nonzero. Fragments for each stream must be joined
in order until `end_frame`; they can span blocks and be interleaved with other
streams. `block_timestamp` is the latest sync-block timestamp, not necessarily
the fragment's presentation time. The completed packet's `timestamp` is in
microseconds and is valid when `end_frame` is set.

To assemble encoded video frames across fragments and interleaved streams:

```c
moflex_video_assembler *assembler = NULL;
moflex_video_frame frame;
int available;
rom3ds_result result = moflex_video_assembler_open(&movie, 16 * 1024 * 1024,
                                                    &assembler);
while (result == ROM3DS_OK) {
    result = moflex_video_assembler_next(assembler, &frame, &available);
    if (result != ROM3DS_OK || !available) break;
    /* Process frame.data and frame.size before calling next again. */
}
moflex_video_assembler_close(assembler);
```

Open the assembler at a frame boundary, normally immediately after
`moflex_open`. It consumes the reader exclusively and skips audio and data
streams. Frames are returned in completion order; `frame.stream` is the
descriptor at the first fragment, and the two block timestamps mark the first
and last fragments, not presentation times. Data remains valid until the
next call or close. The limit covers retained payload allocations across all
video streams, including the returned frame; exceeding it returns
`ROM3DS_LIMIT_EXCEEDED`. An unfinished video frame at EOF is invalid.
Close the assembler and reopen the reader after an iteration error.
The assembled data remains encoded. MOFLEX audio is not decoded.
To assemble interleaved audio and video packets instead, use
`moflex_media_assembler_open`, `moflex_media_assembler_next`, and
`moflex_media_assembler_close` with `moflex_media_packet`. The limit includes
both audio and video payloads; data streams are skipped.

### Mobiclip decoding

The optional FFmpeg-backed decoder converts assembled Mobiclip frames to
8-bit YUV420P. Install FFmpeg development packages for `libavcodec` and
`libavutil` with the Mobiclip decoder enabled, plus `pkg-config`, then build:

```sh
cmake -S . -B build -DROM3DS_ENABLE_MOBICLIP=ON
cmake --build build
```

For the top-level CLI build, `libavformat` development files are also required.
For FetchContent, set `ROM3DS_ENABLE_MOBICLIP` before
`FetchContent_MakeAvailable`, and link to `3dsrom::mobiclip`. This target also
links `3dsrom::3dsrom`; the default build remains independent of FFmpeg.

```c
#include <3dsmobiclip.h>

/* movie was opened with moflex_open; stream_id selects a video stream. */
mobiclip_decoder *decoder = NULL;
moflex_video_assembler *assembler = NULL;
moflex_video_frame encoded;
mobiclip_image image;
int available;
rom3ds_result result = mobiclip_decoder_open(&movie.streams[stream_id],
                                              4096 * 4096, &decoder);
if (result == ROM3DS_OK)
    result = moflex_video_assembler_open(&movie, 16 * 1024 * 1024, &assembler);
while (result == ROM3DS_OK) {
    result = moflex_video_assembler_next(assembler, &encoded, &available);
    if (result != ROM3DS_OK || !available) break;
    if (encoded.stream.id != stream_id) continue;
    result = mobiclip_decoder_decode(decoder, &encoded, &image);
    if (result == ROM3DS_OK)
        use_yuv420p(image.planes, image.strides, image.width, image.height);
}
moflex_video_assembler_close(assembler);
mobiclip_decoder_close(decoder);
/* Check result for errors. */
```

Use one decoder per video stream, starting at its first frame and feeding frames
in order: predicted frames depend on earlier frames. Returned Y, U, and V
planes and signed row strides are valid until the decoder's next call or
close. A descriptor change requires a new decoder starting at a keyframe.
The pixel limit bounds image dimensions; the assembler has a separate
encoded-data limit. A missing Mobiclip decoder returns `ROM3DS_UNSUPPORTED`.
There is no RGB conversion, playback, or MOFLEX audio decoding.

This optional target links to FFmpeg, which is distributed under LGPL or GPL
depending on its build. Distributors must comply with the applicable FFmpeg
license; see [FFmpeg's licensing guidance](https://ffmpeg.org/legal.html).

## MSBT messages

`3dsmsbt.h` parses the game's `msg_*.bin` text files (`MsgStdBn`). They are
found inside archives, so extract one first (see "Archives and models").

```c
msbt_info info;
if (msbt_parse(buffer, size, &info) == ROM3DS_OK) {
    char text[256];
    msbt_message(&info, 0, text, sizeof(text), NULL);  /* UTF-8 */
    msbt_labels(&info, on_label, NULL);                /* label -> index */
}
```

Control tags are written as `{group.type}` and their parameters are dropped.

## CSAR sound archives

`3dscsar.h` parses a `.snd` sound archive (`CSAR`) read into memory:

```c
csar_info info;
if (csar_parse(buffer, size, &info) == ROM3DS_OK)
    csar_list_files(&info, on_file, NULL);
```

`csar_info` reports how many sounds, banks, wave archives, sets, groups,
players and files the archive declares. `csar_list_files` reports each file as
either embedded (`data`/`size` point inside `buffer`; it is itself a sound
format such as CWSD, CWAR, CSEQ or CBNK) or external (`path` names a file such
as a streamed `.bcstm`).

`csar_sound_at` describes each sound definition: its type (stream, wave or
sequence), the file that plays it and, if the archive has a name table (the
STRG block), its name. `name` points inside the buffer and is `NULL` when there
is none. Name tables are optional: the *Fire Emblem Fates* archive names every
sound, while the *Kid Icarus: Uprising* archives carry no names at all.

For a wave sound (`CSAR_SOUND_WAVE`), `file_index` is a CWSD file. `3dscwsd.h`
resolves each of its notes to the wave it plays:

```c
csar_sound sound;
csar_file file;
cwsd_info data;
cwsd_wave_id wave;
uint32_t archive_file;
if (csar_sound_at(&info, i, &sound) == ROM3DS_OK &&
    sound.type == CSAR_SOUND_WAVE &&
    csar_file_at(&info, sound.file_index, &file) == ROM3DS_OK && file.data &&
    cwsd_parse(file.data, file.size, &data) == ROM3DS_OK &&
    cwsd_note_wave(&data, sound.wave_sound_index, 0, &wave) == ROM3DS_OK &&
    csar_wave_archive_file(&info, wave.wave_archive_index,
                           &archive_file) == ROM3DS_OK)
    play(archive_file, wave.wave_index, sound.name); /* CWAR file and wave */
```

`cwsd_note_count` returns the number of notes in a wave sound.
`cwsd_sound_settings_at` reads its sound-level pan, pitch, sends and ADSHR
envelope; absent options use the format's defaults. `csar_sound_at` also
returns the archive's volume and pan mode and curve.

## CWAR and CWAV waves

The audio samples inside a CSAR are CWAV waves, grouped in embedded CWAR wave
archives. `3dscwav.h` reads both. For a `csar_file` whose data starts with
`CWAR`:

```c
cwar_info archive;
if (cwar_parse(file->data, file->size, &archive) == ROM3DS_OK)
    for (uint32_t i = 0; i < archive.wave_count; ++i) {
        const unsigned char *data;
        size_t size;
        cwav_info info;
        cwav_decoder decoder;
        if (cwar_wave(&archive, i, &data, &size) == ROM3DS_OK &&
            cwav_parse(data, size, &info) == ROM3DS_OK &&
            cwav_decoder_init(&info, &decoder) == ROM3DS_OK)
            read_wave(&decoder); /* calls cwav_decoder_read until 0 frames */
    }
```

`cwav_decoder_read` works like the BCSTM decoder: PCM8, PCM16 and DSP-ADPCM
become interleaved signed 16-bit samples, IMA ADPCM returns
`ROM3DS_UNSUPPORTED`, and looping waves are not repeated. All buffers must stay
alive while in use. Sequences (CSEQ) and instrument banks (CBNK) are not
interpreted, so there is no music synthesis.

## Sound-effect rendering

`3dseffect.h` renders a CSAR wave sound's first note to interleaved stereo PCM16,
applying its archive volume and CWSD pitch, pan, main send and ADSHR envelope.
For example:

```c
effect3ds *effect = NULL;
rom3ds_result result = effect3ds_open(&info, sound_index, 0,
                                      64 * 1024 * 1024, &effect);
if (result == ROM3DS_OK) {
    int16_t samples[1024 * 2];
    size_t frames;
    uint32_t rate = effect3ds_sample_rate(effect);
    while ((result = effect3ds_read(effect, samples, 1024, &frames)) == ROM3DS_OK
           && frames != 0)
        consume_samples(samples, frames, rate);
}
effect3ds_close(effect);
/* Check result for errors. */
```

The fourth argument limits decoded sample memory. A looping wave requires a
nonzero duration in milliseconds: after that hold time the envelope releases,
so output includes the release tail. A non-looping wave with duration zero plays
to its natural end. DSP-ADPCM loops restore their stored loop context.
The source archive need not remain in memory after `effect3ds_open`.

The renderer is an approximation, not hardware emulation: pitch uses linear
interpolation, envelope and pan curves are approximated, and output is dry
stereo. Auxiliary sends and game-controlled effects, spatialization, timing and
other runtime changes are not rendered. It supports PCM8, PCM16 and DSP-ADPCM
waves with up to two channels, with CWSD and CWAR files embedded in the CSAR.
Other encodings, unavailable files and unsupported pan settings return
`ROM3DS_UNSUPPORTED`.

## CFNT fonts

`3dscfnt.h` parses a `.bcfnt` bitmap font (`CFNT`) read into memory:

```c
cfnt_info info;
uint32_t glyph;
cfnt_width width;
if (cfnt_parse(buffer, size, &info) == ROM3DS_OK &&
    cfnt_glyph_index(&info, 'A', &glyph) && cfnt_glyph_width(&info, glyph, &width))
    printf("A: glyph %u, %u wide\n", glyph, width.character);
```

`cfnt_info` describes the font and its glyph sheets (`sheets` is the raw,
undecoded pixel data in the format `sheet_format`). All width (CWDH) and
character map (CMAP) blocks are validated up front, so the two lookup functions
cannot read out of bounds. Version 4 (`FFNT`) and the system font's `CFNU`
variant are not supported.

## SMDH icons and titles

`3dssmdh.h` parses an `SMDH` block (the app icon and titles) read into memory:

```c
smdh_info info;
unsigned char rgba[SMDH_LARGE_ICON_SIZE * SMDH_LARGE_ICON_SIZE * 4];
if (smdh_parse(buffer, size, &info) == ROM3DS_OK) {
    puts(info.titles[SMDH_ENGLISH].long_title);
    smdh_icon_rgba(info.large_icon, SMDH_LARGE_ICON_SIZE, rgba);
}
```

Titles of all 16 language slots are converted to UTF-8. `small_icon` (24x24) and
`large_icon` (48x48) are raw tiled RGB565; `smdh_icon_rgba` decodes them.

## CMDL mesh data

`3dscmdl.h` reads the geometry of a model inside a CGFX container (the same
buffer `bcres_parse` takes). `cmdl_open` validates geometry and skeleton
offsets, vertex buffers and indices up front:

```c
cmdl_model model;
if (cmdl_open(buffer, size, 0, &model) == ROM3DS_OK) {
    cmdl_shape shape;
    cmdl_get_shape(&model, 0, &shape);          /* vertex_count, position_offset */
    cmdl_vertex_buffer vb;
    cmdl_get_vertex_buffer(&model, 0, 0, &vb);  /* attributes: usage, format, offset */
    float position[4];
    cmdl_read_attribute(&vb, &vb.attributes[0], 0, position);

    cmdl_bone bone;
    cmdl_get_bone(&model, 0, &bone);            /* name, parent, TRS, matrices */
    cmdl_material material;
    if (cmdl_get_material(&model, 0, &material) == ROM3DS_OK) {
        /* diffuse color, texture references, samplers and UV mappings */
    }
}
```

Meshes, shapes, submeshes, index buffers (triangle lists), interleaved or
fixed vertex attributes and skeletons (`model.bone_count` bones, bone 0 being
the root and every parent coming before its children) are supported. A
submesh's bone table maps the bone indices in vertex data to skeleton bones.
Bone matrices are returned as stored (3x4, row-major). The stored world
matrices of this ROM are usually not the composition of parent and local
matrices (see "Posing" below for that). `cmdl_get_material` separately
validates and reads diffuse color, texture mappers and coordinate descriptors,
culling, and raw blend registers.

## CANM animations

`3dscanm.h` reads the animations (skeletal, material, visibility, camera,
light and fog) of a CGFX container. `canm_open` validates every element up
front, so the getters cannot fail for in-range indexes:

```c
canm_animation anim;
if (canm_open(buffer, size, BCRES_SKELETAL_ANIMATIONS, 0, &anim) == ROM3DS_OK) {
    canm_element element;
    canm_get_element(&anim, 0, &element);       /* name (a bone), primitive */
    canm_curve curve;
    canm_get_curve(&anim, 0, CANM_TRANSLATION_Z, &curve);
    canm_key key;
    if (curve.kind == CANM_CURVE_KEYED)
        canm_get_key(&curve, 0, &key);          /* frame, value, slopes */
}
```

Each component of a float, vector, RGBA or transform element is absent,
constant or a keyed curve (all eight key encodings are decoded; value and
frame scaling is applied, Hermite slopes are returned as stored). Boolean
tracks (`canm_get_boolean`) and baked quaternion transforms
(`canm_get_quat_transform`) are supported too. The contents of integer,
texture and matrix-transform elements are not decoded.

`canm_eval_curve`, `canm_eval_boolean` and `canm_eval_track` sample a curve,
boolean track or baked quaternion track at any frame, applying the pre/post
repeat modes (none, repeat, mirrored, relative). Hermite keys are interpolated
with their stored slopes (value per frame, which fit the ROM data without
further scaling); step/linear keys step unless the curve's linear flag is set.
Absent curves report that so callers can use the bind pose.

## Posing

`3dspose.h` combines a skeleton and a skeletal animation:

```c
float (*world)[12] = malloc(model.bone_count * sizeof *world);
float (*skin)[12] = malloc(model.bone_count * sizeof *skin);
pose_evaluate(&model, &anim, frame, world, skin);   /* anim may be NULL: bind pose */
```

Each bone starts from its bind scale, Euler rotation (radians, Rz * Ry * Rx)
and translation; the components its same-named animation element animates are
replaced by the evaluated curves (or baked quaternion tracks). `world` holds
row-major 3x4 matrices, each the parent's world matrix times the local one;
`skin` is `world` times the bone's inverse bind matrix. On the reference ROM
this composition reproduces the stored inverse bind matrices for 99.8% of
bones (the rest have zero scale). The model's declared scaling rule is
ignored, since it does not match the data. The frame is first mapped onto the
animation's range with `pose_wrap_frame` (clamped if the animation plays once,
wrapped if it loops), so a running time can be passed directly.

Matching bones to elements by name costs bone count times element count per
call. For playback, resolve it once and reuse it:

```c
int32_t *bindings = malloc(model.bone_count * sizeof *bindings);
pose_bind(&model, &anim, bindings);                 /* element index or -1 per bone */
pose_evaluate_bound(&model, &anim, bindings, frame, world, skin);
```

### Skinning

`pose_skin_shape` turns the `skin` matrices into posed vertices:

```c
float (*positions)[3] = malloc(shape.vertex_count * sizeof *positions);
float (*normals)[3] = malloc(shape.vertex_count * sizeof *normals);   /* optional */
pose_skin_shape(&model, shape_index, submesh_index, skin, positions, normals, NULL);
```

Positions include the shape's position offset. Rigid submeshes use the first
bone index at full weight, smooth ones the weighted sum of up to four bones
(weights are used as stored, not renormalized); normals are rotated by the
linear part of the same matrices and renormalized. A shape's submeshes share
its vertices but have their own bone tables, so only the vertices a submesh's
indices refer to are meaningful; the optional `valid` array marks the ones that
could be skinned. `pose_skin_vertex` does a single vertex. On the reference
ROM every referenced vertex can be skinned, and in the bind pose 99.996% of
them land on their unskinned position.

## CLI viewer

Build the project as above, then list all files in the application RomFS:

```sh
./build/viewer-cli/3dsrom-viewer "path/to/game.3ds"
```

To list standalone textures instead:

```sh
./build/viewer-cli/3dsrom-viewer --textures "path/to/game.3ds"
```

To parse each texture and print its dimensions, pixel format, mip level count,
and internal name:

```sh
./build/viewer-cli/3dsrom-viewer --texture-info "path/to/game.3ds"
# /us/menu/mrcl/000.bctex 8x8 ETC1A4 mips=1 name=MrDynamic_01000
```

A texture that cannot be parsed is reported on stderr (and the log) without
stopping the rest of the listing, and the viewer then exits nonzero.

To list `.bcstm` sound files, or parse each one and print its encoding, sample
rate, channel count, frame count, and whether it loops:

```sh
./build/viewer-cli/3dsrom-viewer --sounds "path/to/game.3ds"
./build/viewer-cli/3dsrom-viewer --sound-info "path/to/game.3ds"
# /us/sound/stream/MA01.bcstm DSP-ADPCM 32000Hz channels=2 frames=... loop=yes
```

To list standalone `.moflex` videos or inspect their initial stream descriptors:

```sh
./build/viewer-cli/3dsrom-viewer --videos "path/to/game.3ds"
./build/viewer-cli/3dsrom-viewer --video-info "path/to/game.3ds"
```

Video information includes stream IDs, codecs, dimensions and frame rates,
stereo layout, and audio rates and channels when available. It reads initial
descriptors only: later descriptor changes are not shown, fragments are not
validated, and duration is not calculated. This command does not decode media.
Malformed initial descriptors are reported on stderr and in the error log;
the listing continues and exits nonzero.

With `ROM3DS_ENABLE_MOBICLIP=ON`, export a standalone MOFLEX video as a
lossless FFV1 Matroska file with decoded audio:

```sh
./build/viewer-cli/3dsrom-viewer --export-video "path/to/game.3ds" \
    "/us/movie/Advertise.moflex" movie.mkv
# Optionally add a stream ID (0–255) after the output path.
```

The path must exactly match a RomFS file. By default the first video stream is
selected. For left-first or right-first interleaved stereo, both views are
decoded but only the left is written, at half the stored frame rate. Other
stereo layouts and rotation are not supported. Video uses the declared
constant frame rate; audio packet timestamps are relative to the first video
packet. The first audio stream, if present, is decoded from mono or stereo
IMA-ADPCM, FastAudio, or PCM16LE to lossless PCM. Unsupported audio codecs and later
audio descriptor changes are reported as errors. Audio streams added after the
initial descriptors are not supported. An existing output is overwritten
(but never the input ROM or the error log); an error during writing can leave a
partial output.

Some desktop players need an extra package for FFV1. GStreamer-based players,
such as COSMIC Media Player, report a missing decoder without the libav plugin
(`sudo apt install gstreamer1.0-libav` on Ubuntu or Pop!_OS).

To print every message, the viewer searches the archives for `MsgStdBn` files
and prints `file-label message-label<TAB>text`, with newlines shown as `\n`:

```sh
./build/viewer-cli/3dsrom-viewer --messages "path/to/game.3ds"
# /us/0.arc!resident/03.bin Cps_001	Dash ch. shot
```

To summarize every `.snd` sound archive found inside the archives:

```sh
./build/viewer-cli/3dsrom-viewer --sound-archives "path/to/game.3ds"
# /us/0.arc!resident/00.snd sounds=204 banks=0 ... files=204 embedded=0 external=204
```

To list the waves embedded in every sound archive (`.snd` inside archives, or a
loose `.bcsar`), and export one to a 16-bit PCM WAV file:

```sh
./build/viewer-cli/3dsrom-viewer --waves "path/to/game.3ds"
# /us/0.arc!resident/02.snd file=41 wave=1 DSP-ADPCM 24000Hz channels=1 frames=10322 loop=no
./build/viewer-cli/3dsrom-viewer --export-wave "path/to/game.3ds" \
    "/us/0.arc!resident/02.snd" 41 1 wave.wav
```

Waves played by named sound effects end with `name=` and a comma-separated list
of those sounds, for example `name=VOICE_AQUA_ATTACK_H_00`. Archives without a
name table, including all of those in *Kid Icarus: Uprising*, show no names.
`--waves` accepts an optional path to limit the listing. WAV export needs no
extra libraries. An existing output is overwritten (but never the input ROM or
the error log).

List wave sound definitions by their CSAR sound index and render one as a dry
stereo WAV:

```sh
./build/viewer-cli/3dsrom-viewer --sound-effects "path/to/game.3ds" \
    "/us/0.arc!resident/02.snd"
./build/viewer-cli/3dsrom-viewer --export-effect "path/to/game.3ds" \
    "/us/0.arc!resident/02.snd" 0 effect.wav
```

For a looping effect, append its hold duration in milliseconds, for example
`effect.wav 3000`; its release tail may extend the output. The same renderer
limitations described above apply. Existing output is overwritten, but not the
input ROM or error log.

To describe each `CFNT` font found inside the archives:

```sh
./build/viewer-cli/3dsrom-viewer --fonts "path/to/game.3ds"
# /us/stage/a2700.zrc!stage/bin.arc/bin/fnt.bin height=30 cell=24x27 sheets=14 128x32 A4 glyphs=67
```

To show the English title and publisher of each `SMDH` block found inside the
archives:

```sh
./build/viewer-cli/3dsrom-viewer --icons "path/to/game.3ds"
```

To list the textures embedded in CGFX containers (`.bcres` files and the `.bin`
files inside archives), one `label#index` line each:

```sh
./build/viewer-cli/3dsrom-viewer --cgfx-textures "path/to/game.3ds"
```

To decode one of those textures to a PNG file (by index, default 0, and mip
level, default 0):

```sh
./build/viewer-cli/3dsrom-viewer --export-texture "path/to/game.3ds" "/us/demo/006.zrc!demo/mdl.arc/mdl/22.bcres" face.png 3
```

An existing output file is overwritten (but never the ROM or the error log).

To list the geometry of every model (meshes, shapes, bones, vertices,
triangles), or the full detail, including every bone, of the models whose label
contains a path:

```sh
./build/viewer-cli/3dsrom-viewer --mesh-info "path/to/game.3ds"
./build/viewer-cli/3dsrom-viewer --mesh-info "path/to/game.3ds" "/us/0.arc!resident/02.bcres"
```

To list the animations of every container, or the elements and curves
(`-` absent, a number constant, `keys=n` keyed) of those whose label contains a
path:

```sh
./build/viewer-cli/3dsrom-viewer --anim-info "path/to/game.3ds"
./build/viewer-cli/3dsrom-viewer --anim-info "path/to/game.3ds" "/us/0.arc!resident/01.bcres"
```

To list the models with a skeleton (bone count, skeletal animations in the
same container, and how many of those animate one of the bones), or the
bind-pose world position of every bone of those whose label contains a path:

```sh
./build/viewer-cli/3dsrom-viewer --pose-info "path/to/game.3ds"
./build/viewer-cli/3dsrom-viewer --pose-info "path/to/game.3ds" "/us/0.arc!resident/02.bcres"
```

To export the visible meshes of a container to a binary glTF (`.glb`) file
(positions, normals and triangles) with the skeleton and skinning, and
optionally one of the skeletal animations in the same container:

```sh
./build/viewer-cli/3dsrom-viewer --export-gltf "path/to/game.3ds" "/us/demo/006.zrc!demo/mdl.arc/mdl/22.bcres" model.glb
./build/viewer-cli/3dsrom-viewer --export-gltf "path/to/game.3ds" "/us/demo/006.zrc!demo/mdl.arc/mdl/22.bcres" animated.glb c02_020_magnh
```

Each submesh becomes one glTF mesh and node. Models with a skeleton get bone
nodes, a skin (joints, inverse bind matrices, `JOINTS_0`/`WEIGHTS_0`) and, if an
animation is named, translation, rotation and scale channels sampled at every
frame at an assumed 30 frames per second. Materials include diffuse color,
an embedded PNG for one UV-mapped texture, its coordinate transform and
sampler, and approximate culling and blending. The exporter prefers a
texture whose name matches the material, otherwise the first UV-mapped unit.
Other texture units, texture combiners, alpha tests, lighting, model transforms
and external textures are not exported. Clamp-to-border is approximated by
clamp-to-edge. UV vertical orientation is not yet independently verified.
An existing output file is overwritten (but never the ROM or the error log).

To list the 3D models, the viewer searches every `.bcres` file, and every
`.arc` and `.zrc` archive (including archives nested inside archives), for
models:

```sh
./build/viewer-cli/3dsrom-viewer --models "path/to/game.3ds"
# /us/player/m501.zrc!character/fmdl.arc/fmdl/00.bcres name=WpnPillar01
```

Each line is the file in the image, then `!` and the path inside the archive
for embedded models, then the model name. Only entries that start with the
`CGFX` or `darc` signature are inspected inside archives. A file that cannot be
parsed is reported like a bad texture. Archives are decompressed in memory and
limited to 256 MiB.

To parse every `.bcres` and print how many objects of each type it holds, or
to parse a single one and print each of its objects by type and name, pass the
path as printed by `--models`:

```sh
./build/viewer-cli/3dsrom-viewer --bcres-info "path/to/game.3ds"
# /us/0.arc!resident/02.bcres models=237 textures=95 skeletal-animations=13 ...
./build/viewer-cli/3dsrom-viewer --bcres-info "path/to/game.3ds" \
    "/us/player/m501.zrc!character/fmdl.arc/fmdl/00.bcres"
#   models WpnPillar01
#   textures WpnPillar01_Mask
```

The path may also name an archive, which parses every `.bcres` inside it. An
unknown path is an error. Only the object names and counts are read, not
model geometry.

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
