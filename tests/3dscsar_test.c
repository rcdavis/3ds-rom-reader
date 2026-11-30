#include "3dsarc.h"
#include "3dscsar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FIXTURE_SIZE 0xf0

struct walk {
    rom3ds *rom;
    unsigned long parsed, files;
};

struct files {
    unsigned count;
    const unsigned char *data;
    uint64_t size;
    char path[16];
};

static void put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void put_ref(unsigned char *p, unsigned type, uint32_t offset)
{
    p[0] = (unsigned char)type;
    p[1] = (unsigned char)(type >> 8);
    p[2] = p[3] = 0;
    put32(p + 4, offset);
}

/* One embedded file ("CWSD") and one external file ("a.bin"), without STRG. */
static void fixture(unsigned char *b)
{
    static const unsigned tables[] = {0x2100, 0x2104, 0x2101, 0x2103, 0x2105, 0x2102};
    size_t i;

    memset(b, 0, FIXTURE_SIZE);
    memcpy(b, "CSAR", 4);
    b[4] = 0xff; b[5] = 0xfe; b[6] = 0x40;
    put32(b + 8, 0x02000000);
    put32(b + 0xc, FIXTURE_SIZE);
    b[0x10] = 3;
    put_ref(b + 0x14, 0x2000, 0xffffffff); put32(b + 0x1c, 0xffffffff);
    put_ref(b + 0x20, 0x2001, 0x40); put32(b + 0x28, 0x90);
    put_ref(b + 0x2c, 0x2002, 0xd0); put32(b + 0x34, 0x20);

    memcpy(b + 0x40, "INFO", 4);
    put32(b + 0x44, 0x90);
    for (i = 0; i < sizeof(tables) / sizeof(tables[0]); i++)
        put_ref(b + 0x48 + i * 8, tables[i], 0x40);
    put_ref(b + 0x78, 0x2106, 0x44);
    put_ref(b + 0x80, 0x220b, 0x40);
    put32(b + 0x8c, 2);
    put_ref(b + 0x90, 0x220a, 0x14);
    put_ref(b + 0x98, 0x220a, 0x2c);
    put_ref(b + 0xa0, 0x220c, 0xc);
    put_ref(b + 0xac, 0x1f00, 0x10); put32(b + 0xb4, 4);
    put_ref(b + 0xb8, 0x220d, 0xc);
    memcpy(b + 0xc4, "a.bin", 6);
    memset(b + 0xca, 0xab, 6);

    memcpy(b + 0xd0, "FILE", 4);
    put32(b + 0xd4, 0x20);
    memcpy(b + 0xe8, "CWSD", 4);
}

static void expect_invalid(const unsigned char *b, size_t size)
{
    csar_info info;
    CHECK(csar_parse(b, size, &info) == ROM3DS_INVALID_FORMAT);
    CHECK(info.info == NULL && info.file_count == 0);
}

static int collect(const csar_file *file, void *user)
{
    struct files *f = user;
    if (f->count++ == 0) {
        f->data = file->data;
        f->size = file->size;
    } else if (file->path) {
        CHECK(strlen(file->path) < sizeof(f->path));
        strcpy(f->path, file->path);
    }
    return 0;
}

static void test_synthetic(void)
{
    unsigned char b[FIXTURE_SIZE], copy[FIXTURE_SIZE];
    csar_info info;
    struct files files = {0};
    size_t i;

    fixture(b);
    CHECK(csar_parse(b, sizeof(b), &info) == ROM3DS_OK);
    CHECK(info.file_count == 2 && info.sound_count == 0 && info.bank_count == 0);
    CHECK(csar_list_files(&info, collect, &files) == ROM3DS_OK);
    CHECK(files.count == 2 && files.size == 4 && files.data == b + 0xe8);
    CHECK(memcmp(files.data, "CWSD", 4) == 0 && strcmp(files.path, "a.bin") == 0);
    CHECK(csar_parse(NULL, 0, &info) == ROM3DS_INVALID_ARGUMENT);

    memcpy(copy, b, sizeof(b)); memcpy(copy, "CSAX", 4); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[5] = 0xff; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); memcpy(copy + 0x40, "INFX", 4); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[0x20] = 0; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x28, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0xc, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x10, 0x100); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x7c, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x8c, 1000); expect_invalid(copy, sizeof(copy));

    /* Entries that are only checked while listing. */
    memcpy(copy, b, sizeof(b)); copy[0xa0] = 0x0e;
    CHECK(csar_parse(copy, sizeof(copy), &info) == ROM3DS_OK);
    CHECK(csar_list_files(&info, collect, &files) == ROM3DS_INVALID_FORMAT);
    memcpy(copy, b, sizeof(b)); put32(copy + 0xb0, 0x1000);
    CHECK(csar_parse(copy, sizeof(copy), &info) == ROM3DS_OK);
    CHECK(csar_list_files(&info, collect, &files) == ROM3DS_INVALID_FORMAT);
    memcpy(copy, b, sizeof(b)); put32(copy + 0xb4, 0x1000);
    CHECK(csar_parse(copy, sizeof(copy), &info) == ROM3DS_OK);
    CHECK(csar_list_files(&info, collect, &files) == ROM3DS_INVALID_FORMAT);
    memcpy(copy, b, sizeof(b)); copy[0xc9] = 'x';
    CHECK(csar_parse(copy, sizeof(copy), &info) == ROM3DS_OK);
    memset(copy + 0xc9, 'x', 7);
    CHECK(csar_list_files(&info, collect, &files) == ROM3DS_INVALID_FORMAT);

    for (i = 0; i < sizeof(b); ++i) {
        memcpy(copy, b, i);
        if (csar_parse(copy, i, &info) == ROM3DS_OK)
            (void)csar_list_files(&info, collect, &files);
    }
    expect_invalid(b, sizeof(b) - 1);
}

struct scan {
    struct walk *w;
    const unsigned char *base;
};

static void scan_buffer(struct walk *w, const unsigned char *data, size_t size);

static int count_file(const csar_file *file, void *user)
{
    struct walk *w = user;
    ++w->files;
    CHECK(file->path ? file->data == NULL : 1);
    return 0;
}

static int scan_entry(const darc_entry *entry, void *user)
{
    const struct scan *scan = user;
    if (!entry->is_directory && entry->size >= 4)
        scan_buffer(scan->w, scan->base + entry->offset, (size_t)entry->size);
    return 0;
}

static void scan_buffer(struct walk *w, const unsigned char *data, size_t size)
{
    struct scan scan;
    void *unpacked;
    size_t unpacked_size;
    csar_info info;

    if (size < 4) return;
    scan.w = w;
    scan.base = data;
    if (memcmp(data, "CSAR", 4) == 0) {
        CHECK(csar_parse(data, size, &info) == ROM3DS_OK);
        CHECK(csar_list_files(&info, count_file, w) == ROM3DS_OK);
        ++w->parsed;
    } else if (memcmp(data, "darc", 4) == 0) {
        CHECK(darc_list(data, size, scan_entry, &scan) == ROM3DS_OK);
    } else if (data[0] == 0x11 &&
               lz11_decompress(data, size, (size_t)256 << 20, &unpacked,
                               &unpacked_size) == ROM3DS_OK) {
        scan_buffer(w, unpacked, unpacked_size);
        free(unpacked);
    }
}

static int walk_entry(const rom3ds_entry *entry, void *user)
{
    struct walk *w = user;
    unsigned char *buffer;
    const char *dot;
    if (entry->type == ROM3DS_DIRECTORY)
        return rom3ds_list(w->rom, entry->directory, walk_entry, w) != ROM3DS_OK;
    dot = strrchr(entry->name, '.');
    if (!dot || (strcmp(dot, ".arc") != 0 && strcmp(dot, ".zrc") != 0) ||
        entry->size > ((uint64_t)256 << 20))
        return 0;
    buffer = malloc((size_t)entry->size);
    CHECK(buffer != NULL);
    CHECK(rom3ds_read(w->rom, entry, 0, buffer, (size_t)entry->size) == ROM3DS_OK);
    scan_buffer(w, buffer, (size_t)entry->size);
    free(buffer);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        struct walk w = {0};
        CHECK(rom3ds_open(argv[1], &w.rom) == ROM3DS_OK);
        CHECK(rom3ds_list(w.rom, ROM3DS_ROOT, walk_entry, &w) == ROM3DS_OK);
        printf("Parsed %lu sound archives, %lu files\n", w.parsed, w.files);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_synthetic();
    return 0;
}
