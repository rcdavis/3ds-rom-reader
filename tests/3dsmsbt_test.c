#include "3dsarc.h"
#include "3dsmsbt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FIXTURE_SIZE 0xc0

struct walk {
    rom3ds *rom;
    unsigned long parsed, messages;
};

struct labels {
    unsigned count;
    char first[16];
    uint32_t first_index;
};

static void put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void put16s(unsigned char *p, const unsigned *units, size_t n)
{
    size_t i;
    for (i = 0; i < n; ++i) {
        p[i * 2] = (unsigned char)units[i];
        p[i * 2 + 1] = (unsigned char)(units[i] >> 8);
    }
}

/*
 * Two messages: "Hi{0.2}!" with a tag carrying 2 parameter bytes, and a
 * surrogate pair (U+1F600) after a non-ASCII character. Labels "A" and "B".
 */
static void fixture(unsigned char *b)
{
    static const unsigned first[] = {'H', 'i', 0x0e, 0, 2, 2, 0xaaaa, '!', 0};
    static const unsigned second[] = {0xe9, 0xd83d, 0xde00, 0};

    memset(b, 0xab, FIXTURE_SIZE);
    memcpy(b, "MsgStdBn", 8);
    b[8] = 0xff; b[9] = 0xfe; b[0xa] = b[0xb] = 0;
    b[0xc] = 1; b[0xd] = 3; b[0xe] = 2; b[0xf] = 0;
    b[0x10] = b[0x11] = 0;
    put32(b + 0x12, FIXTURE_SIZE);
    memset(b + 0x16, 0, 10);

    memcpy(b + 0x20, "LBL1", 4);
    put32(b + 0x24, 0x1c);
    memset(b + 0x28, 0, 8);
    put32(b + 0x30, 1);
    put32(b + 0x34, 2);
    put32(b + 0x38, 12);
    b[0x3c] = 1; b[0x3d] = 'A'; put32(b + 0x3e, 0);
    b[0x42] = 1; b[0x43] = 'B'; put32(b + 0x44, 1);

    memcpy(b + 0x50, "TXT2", 4);
    put32(b + 0x54, 0x4c);
    memset(b + 0x58, 0, 8);
    put32(b + 0x60, 2);
    put32(b + 0x64, 12);
    put32(b + 0x68, 12 + sizeof(first));
    put16s(b + 0x6c, first, sizeof(first) / sizeof(first[0]));
    put16s(b + 0x6c + sizeof(first), second, sizeof(second) / sizeof(second[0]));
}

static void expect_invalid(const unsigned char *b, size_t size)
{
    msbt_info info;
    CHECK(msbt_parse(b, size, &info) == ROM3DS_INVALID_FORMAT);
    CHECK(info.text == NULL && info.message_count == 0);
}

static int collect(const char *name, size_t length, uint32_t index, void *user)
{
    struct labels *l = user;
    if (l->count++ == 0) {
        CHECK(length < sizeof(l->first));
        memcpy(l->first, name, length);
        l->first[length] = '\0';
        l->first_index = index;
    }
    return 0;
}

static void test_synthetic(void)
{
    unsigned char b[FIXTURE_SIZE], copy[FIXTURE_SIZE];
    msbt_info info;
    struct labels labels = {0};
    char text[32];
    size_t length, i;

    fixture(b);
    CHECK(msbt_parse(b, sizeof(b), &info) == ROM3DS_OK);
    CHECK(info.message_count == 2 && !info.utf8 && info.labels != NULL);
    CHECK(msbt_message(&info, 0, text, sizeof(text), &length) == ROM3DS_OK);
    CHECK(strcmp(text, "Hi{0.2}!") == 0 && length == 8);
    CHECK(msbt_message(&info, 1, text, sizeof(text), &length) == ROM3DS_OK);
    CHECK(strcmp(text, "\xc3\xa9\xf0\x9f\x98\x80") == 0 && length == 6);
    CHECK(msbt_message(&info, 0, text, 4, &length) == ROM3DS_OK);
    CHECK(strcmp(text, "Hi{") == 0 && length == 8);
    CHECK(msbt_message(&info, 2, text, sizeof(text), &length) == ROM3DS_INVALID_ARGUMENT);
    CHECK(msbt_labels(&info, collect, &labels) == ROM3DS_OK);
    CHECK(labels.count == 2 && strcmp(labels.first, "A") == 0 && labels.first_index == 0);
    CHECK(msbt_parse(NULL, 0, &info) == ROM3DS_INVALID_ARGUMENT);

    memcpy(copy, b, sizeof(b)); memcpy(copy, "MsgStdBx", 8); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[8] = 0xfe; copy[9] = 0xff; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[0xc] = 2; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x12, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x54, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); copy[0xe] = 1; expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x60, 1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x64, 0x1000); expect_invalid(copy, sizeof(copy));
    memcpy(copy, b, sizeof(b)); put32(copy + 0x68, 8); expect_invalid(copy, sizeof(copy));

    /* A label naming a missing message is rejected when labels are listed. */
    memcpy(copy, b, sizeof(b)); put32(copy + 0x44, 5);
    CHECK(msbt_parse(copy, sizeof(copy), &info) == ROM3DS_OK);
    CHECK(msbt_labels(&info, collect, &labels) == ROM3DS_INVALID_FORMAT);
    memcpy(copy, b, sizeof(b)); copy[0x3c] = 0xff;
    CHECK(msbt_parse(copy, sizeof(copy), &info) == ROM3DS_OK);
    CHECK(msbt_labels(&info, collect, &labels) == ROM3DS_INVALID_FORMAT);

    /* A tag whose parameters run past the message is cut off, not overread. */
    memcpy(copy, b, sizeof(b)); copy[0x6c + 8] = 0xff;
    CHECK(msbt_parse(copy, sizeof(copy), &info) == ROM3DS_OK);
    CHECK(msbt_message(&info, 0, text, sizeof(text), &length) == ROM3DS_OK);

    for (i = 0; i < sizeof(b); ++i) {
        memcpy(copy, b, i);
        if (msbt_parse(copy, i, &info) == ROM3DS_OK) {
            uint32_t m;
            for (m = 0; m < info.message_count; ++m)
                (void)msbt_message(&info, m, text, sizeof(text), &length);
            (void)msbt_labels(&info, collect, &labels);
        }
    }
    expect_invalid(b, sizeof(b) - 1);
}

static void check_messages(struct walk *w, const unsigned char *data, size_t size)
{
    msbt_info info;
    uint32_t i;
    CHECK(msbt_parse(data, size, &info) == ROM3DS_OK);
    for (i = 0; i < info.message_count; ++i) {
        char text[8192];
        size_t length;
        CHECK(msbt_message(&info, i, text, sizeof(text), &length) == ROM3DS_OK);
        CHECK(length < sizeof(text));
    }
    CHECK(msbt_labels(&info, collect, &(struct labels){0}) == ROM3DS_OK);
    w->messages += info.message_count;
    ++w->parsed;
}

struct scan {
    struct walk *w;
    const unsigned char *base;
};

static void scan_buffer(struct walk *w, const unsigned char *data, size_t size);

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

    if (size < 4) return;
    scan.w = w;
    scan.base = data;
    if (memcmp(data, "MsgS", 4) == 0) {
        check_messages(w, data, size);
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
        printf("Parsed %lu message files, %lu messages\n", w.parsed, w.messages);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_synthetic();
    return 0;
}
