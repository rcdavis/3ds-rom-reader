#include "3dsarc.h"
#include "3dsbcres.h"
#include "3dsbctex.h"
#include "archive_fixture.h"
#include "bctex_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

struct seen {
    int count;
    char path[3][64];
    int directory[3];
    uint64_t offset, size;
};

static int record(const darc_entry *entry, void *user)
{
    struct seen *s = user;
    if (s->count < 3) {
        snprintf(s->path[s->count], sizeof(s->path[0]), "%s", entry->path);
        s->directory[s->count] = entry->is_directory;
    }
    if (!entry->is_directory) {
        s->offset = entry->offset;
        s->size = entry->size;
    }
    ++s->count;
    return 0;
}

static int stop_first(const darc_entry *entry, void *user)
{
    (void)entry;
    ++*(int *)user;
    return 1;
}

static void test_darc(void)
{
    unsigned char payload[] = "payload", archive[256] = {0}, copy[256];
    struct seen s = {0};
    size_t size = darc_wrap(archive, "dir", "f.bin", payload, sizeof(payload));
    int calls = 0;
    size_t i;

    CHECK(darc_list(archive, size, record, &s) == ROM3DS_OK);
    CHECK(s.count == 2);
    CHECK(strcmp(s.path[0], "dir") == 0 && s.directory[0]);
    CHECK(strcmp(s.path[1], "dir/f.bin") == 0 && !s.directory[1]);
    CHECK(s.size == sizeof(payload));
    CHECK(memcmp(archive + s.offset, "payload", sizeof(payload)) == 0);

    CHECK(darc_list(archive, size, stop_first, &calls) == ROM3DS_OK && calls == 1);
    CHECK(darc_list(archive, 8, record, &s) == ROM3DS_INVALID_FORMAT);
    CHECK(darc_list(NULL, 0, record, &s) == ROM3DS_INVALID_ARGUMENT);

    /* A file that reaches past the end of the archive is rejected. */
    memcpy(copy, archive, size);
    arc_put32(copy + 0x1c + 24 + 8, (uint32_t)size);
    CHECK(darc_list(copy, size, record, &s) == ROM3DS_INVALID_FORMAT);
    /* A directory whose range escapes its parent is rejected. */
    memcpy(copy, archive, size);
    arc_put32(copy + 0x1c + 12 + 8, 9);
    CHECK(darc_list(copy, size, record, &s) == ROM3DS_INVALID_FORMAT);
    /* A name that is not terminated inside the table is rejected. */
    memcpy(copy, archive, size);
    arc_put32(copy + 0x1c + 24, 0xffff);
    CHECK(darc_list(copy, size, record, &s) == ROM3DS_INVALID_FORMAT);
    /* A truncated buffer never reads past its end. */
    for (i = 0; i < size; ++i) {
        memcpy(copy, archive, i);
        (void)darc_list(copy, i, record, &s);
    }
}

static void expect_lz11(const unsigned char *stream, size_t size,
                        const char *expected, size_t length)
{
    void *out;
    size_t out_size;
    CHECK(lz11_decompress(stream, size, 1 << 20, &out, &out_size) == ROM3DS_OK);
    CHECK(out_size == length && memcmp(out, expected, length) == 0);
    free(out);
}

static void test_lz11(void)
{
    static const unsigned char short_ref[] = {
        0x11, 0x0c, 0, 0, 0x10, 'a', 'b', 'c', 0x80, 0x02
    };
    static const unsigned char medium_ref[] = {
        0x11, 0x14, 0, 0, 0x40, 'a', 0x00, 0x20, 0x00
    };
    static const unsigned char long_ref[] = {
        0x11, 0x12, 0x01, 0, 0x40, 'a', 0x10, 0x00, 0x00, 0x00
    };
    static const unsigned char bad_distance[] = {0x11, 3, 0, 0, 0x80, 0x20, 0x00};
    static const unsigned char truncated[] = {0x11, 5, 0, 0, 0x00, 'a'};
    static const unsigned char wrong_type[] = {0x10, 1, 0, 0, 0, 'a'};
    char expected[0x112];
    unsigned char plain[20] = "twenty literal byte", packed[64];
    void *out;
    size_t out_size;

    expect_lz11(short_ref, sizeof(short_ref), "abcabcabcabc", 12);
    memset(expected, 'a', sizeof(expected));
    expect_lz11(medium_ref, sizeof(medium_ref), expected, 0x14);
    expect_lz11(long_ref, sizeof(long_ref), expected, 0x112);

    expect_lz11(packed, lz11_literal(packed, plain, sizeof(plain)),
                (const char *)plain, sizeof(plain));

    CHECK(lz11_decompress(bad_distance, sizeof(bad_distance), 100, &out, &out_size)
          == ROM3DS_INVALID_FORMAT && out == NULL);
    CHECK(lz11_decompress(truncated, sizeof(truncated), 100, &out, &out_size)
          == ROM3DS_INVALID_FORMAT);
    CHECK(lz11_decompress(wrong_type, sizeof(wrong_type), 100, &out, &out_size)
          == ROM3DS_INVALID_FORMAT);
    CHECK(lz11_decompress(short_ref, sizeof(short_ref), 11, &out, &out_size)
          == ROM3DS_INVALID_FORMAT);
}

static int name_is_mdl(const char *name, void *user)
{
    ++*(int *)user;
    return strcmp(name, "Mdl") != 0;
}

static void test_models(void)
{
    unsigned char b[MODEL_FIXTURE_SIZE], copy[MODEL_FIXTURE_SIZE];
    int calls = 0;
    size_t i;

    model_fixture(b);
    CHECK(bcres_list_models(b, sizeof(b), name_is_mdl, &calls) == ROM3DS_OK);
    CHECK(calls == 1);

    /* A container without models is valid and reports nothing. */
    memcpy(copy, b, sizeof(b));
    arc_put32(copy + 0x1c, 0);
    calls = 0;
    CHECK(bcres_list_models(copy, sizeof(copy), name_is_mdl, &calls) == ROM3DS_OK);
    CHECK(calls == 0);

    memcpy(copy, b, sizeof(b));
    memcpy(copy + 0xcc, "TXOB", 4);
    CHECK(bcres_list_models(copy, sizeof(copy), name_is_mdl, &calls) == ROM3DS_INVALID_FORMAT);
    memcpy(copy, b, sizeof(b));
    copy[0xdb] = 'x';
    CHECK(bcres_list_models(copy, sizeof(copy), name_is_mdl, &calls) == ROM3DS_INVALID_FORMAT);
    memcpy(copy, b, sizeof(b));
    arc_put32(copy + 0xa4, 2);
    CHECK(bcres_list_models(copy, sizeof(copy), name_is_mdl, &calls) == ROM3DS_INVALID_FORMAT);
    CHECK(bcres_list_models(NULL, 0, name_is_mdl, &calls) == ROM3DS_INVALID_ARGUMENT);
    for (i = 0; i < sizeof(b); ++i) {
        memcpy(copy, b, i);
        (void)bcres_list_models(copy, i, name_is_mdl, &calls);
    }
}

static int count_names(const char *name, void *user)
{
    (void)name;
    ++*(int *)user;
    return 0;
}

static void test_parse(void)
{
    unsigned char model[MODEL_FIXTURE_SIZE], copy[MODEL_FIXTURE_SIZE];
    unsigned char texture[BCTEX_FIXTURE_SIZE];
    bcres_info info;
    bctex_info tex;
    int calls = 0, type;

    model_fixture(model);
    CHECK(bcres_parse(model, sizeof(model), &info) == ROM3DS_OK);
    for (type = 0; type < BCRES_TYPE_COUNT; ++type)
        CHECK(info.counts[type] == (type == BCRES_MODELS ? 1u : 0u));
    CHECK(bcres_list(model, sizeof(model), BCRES_MODELS, name_is_mdl, &calls) == ROM3DS_OK);
    CHECK(bcres_list(model, sizeof(model), BCRES_TEXTURES, count_names, &calls) == ROM3DS_OK);
    CHECK(calls == 1);
    CHECK(bcres_list(model, sizeof(model), BCRES_TYPE_COUNT, count_names, &calls)
          == ROM3DS_INVALID_ARGUMENT);
    CHECK(strcmp(bcres_type_name(BCRES_EMITTERS), "emitters") == 0);

    /* A dictionary other than the models must be validated too. */
    memcpy(copy, model, sizeof(model));
    arc_put32(copy + 0x24, 1);
    arc_put32(copy + 0x28, 0x70);
    CHECK(bcres_parse(copy, sizeof(copy), &info) == ROM3DS_INVALID_FORMAT);
    CHECK(info.counts[BCRES_MODELS] == 0);

    bctex_fixture(texture);
    CHECK(bcres_parse(texture, sizeof(texture), &info) == ROM3DS_OK);
    CHECK(info.counts[BCRES_TEXTURES] == 1 && info.counts[BCRES_MODELS] == 0);
    CHECK(bctex_parse_index(texture, sizeof(texture), 0, &tex) == ROM3DS_OK);
    CHECK(tex.width == 8);
    CHECK(bctex_parse_index(texture, sizeof(texture), 1, &tex) == ROM3DS_INVALID_FORMAT);
}

int main(void)
{
    test_parse();
    test_darc();
    test_lz11();
    test_models();
    return 0;
}
