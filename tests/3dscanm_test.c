#include "3dsarc.h"
#include "3dsbcres.h"
#include "3dscanm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

#define FIXTURE_SIZE 0x340
#define OBJECT 0xd0
#define ELEMENT_DICT 0x100
#define TRANSFORM 0x1a0
#define GROUP 0x1e0
#define CURVE 0x200
#define KEYS 0x220
#define BOOLEAN 0x240
#define BOOLEAN_GROUP 0x260
#define BITS 0x270
#define QUAT 0x280
#define ROTATION 0x2a0
#define SCALE 0x2e0
#define RGBA 0x310

struct walk {
    rom3ds *rom;
    unsigned long parsed;
};

static void put32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static void put16(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
}

static void putf(unsigned char *p, float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    put32(p, bits);
}

/* Stores the self-relative offset of `target` at `field`. */
static void ref(unsigned char *b, uint32_t field, uint32_t target)
{
    put32(b + field, target - field);
}

static void element(unsigned char *b, uint32_t index, uint32_t at, uint32_t name,
                    uint32_t primitive, uint32_t flags)
{
    ref(b, ELEMENT_DICT + 0x1c + index * 16 + 8, name);
    ref(b, ELEMENT_DICT + 0x1c + index * 16 + 0xc, at);
    put32(b + at, flags);
    ref(b, at + 4, name);
    put32(b + at + 8, primitive);
}

static void fixture(unsigned char *b)
{
    memset(b, 0, FIXTURE_SIZE);
    memcpy(b, "CGFX\xff\xfe", 6);
    b[6] = 0x14;
    put32(b + 0xc, FIXTURE_SIZE);
    put32(b + 0x10, 1);
    memcpy(b + 0x14, "DATA", 4);
    put32(b + 0x14 + 8 + BCRES_SKELETAL_ANIMATIONS * 8, 1);
    ref(b, 0x14 + 0xc + BCRES_SKELETAL_ANIMATIONS * 8, 0xa0);
    memcpy(b + 0xa0, "DICT", 4);
    put32(b + 0xa0 + 8, 1);
    ref(b, 0xa0 + 0x1c + 8, 0x160);
    ref(b, 0xa0 + 0x1c + 0xc, OBJECT);

    memcpy(b + 0x160, "anim", 5);
    memcpy(b + 0x168, "SkeletalAnimation", 18);
    memcpy(b + 0x180, "bone", 5);
    memcpy(b + 0x188, "vis", 4);
    memcpy(b + 0x190, "quat", 5);
    memcpy(b + 0x198, "rgba", 5);

    memcpy(b + OBJECT, "CANM", 4);
    put32(b + OBJECT + 4, 0x07000000);
    ref(b, OBJECT + 8, 0x160);
    ref(b, OBJECT + 0xc, 0x168);
    put32(b + OBJECT + 0x10, 1);
    putf(b + OBJECT + 0x14, 10.0f);
    put32(b + OBJECT + 0x18, 4);
    ref(b, OBJECT + 0x1c, ELEMENT_DICT);
    memcpy(b + ELEMENT_DICT, "DICT", 4);
    put32(b + ELEMENT_DICT + 8, 4);

    /* Constant scale X, keyed translation Z. */
    element(b, 0, TRANSFORM, 0x180, CANM_TRANSFORM, 0x01fe0040);
    putf(b + TRANSFORM + 0xc, 1.0f);
    ref(b, TRANSFORM + 0xc + 9 * 4, GROUP);
    putf(b + GROUP, 0.0f);
    putf(b + GROUP + 4, 4.0f);
    b[GROUP + 8] = CANM_LOOP_REPEAT;
    b[GROUP + 9] = CANM_LOOP_MIRRORED_REPEAT;
    put32(b + GROUP + 0x10, 1);
    ref(b, GROUP + 0x14, CURVE);
    putf(b + CURVE, 0.0f);
    putf(b + CURVE + 4, 2.0f);
    put32(b + CURVE + 8, CANM_KEYS_UNIFIED_HERMITE48 << 5);
    put32(b + CURVE + 0xc, 3);
    putf(b + CURVE + 0x14, 0.5f);
    putf(b + CURVE + 0x18, 10.0f);
    putf(b + CURVE + 0x1c, 1.0f);
    put16(b + KEYS, 0);
    put16(b + KEYS + 2, 100);
    put16(b + KEYS + 4, 256);
    put16(b + KEYS + 6, 32);
    put16(b + KEYS + 8, 200);
    put16(b + KEYS + 10, 0xff00);
    put16(b + KEYS + 12, 64);
    put16(b + KEYS + 14, 300);
    put16(b + KEYS + 16, 0);

    /* Frames 0, 2 and 9 are set. */
    element(b, 1, BOOLEAN, 0x188, CANM_BOOLEAN, 0);
    ref(b, BOOLEAN + 0xc, BOOLEAN_GROUP);
    putf(b + BOOLEAN_GROUP, 0.0f);
    putf(b + BOOLEAN_GROUP + 4, 10.0f);
    ref(b, BOOLEAN_GROUP + 0xc, BITS);
    b[BITS] = 0x05;
    b[BITS + 1] = 0x02;

    /* Baked rotation, constant scale, no translation. */
    element(b, 2, QUAT, 0x190, CANM_QUAT_TRANSFORM, 0x0c);
    ref(b, QUAT + 0xc, ROTATION);
    ref(b, QUAT + 0x14, SCALE);
    putf(b + ROTATION + 4, 2.0f);
    putf(b + ROTATION + 0x10 + 20 + 12, 0.5f);
    putf(b + ROTATION + 0x10 + 12, 1.0f);
    putf(b + SCALE + 4, 1.0f);
    put32(b + SCALE + 0xc, 1);
    putf(b + SCALE + 0x10 + 4, 2.0f);

    /* Constant red and green; blue and alpha are not animated. */
    element(b, 3, RGBA, 0x198, CANM_RGBA, 0xc3);
    putf(b + RGBA + 0xc, 0.25f);
    putf(b + RGBA + 0x10, 0.75f);
}

static void read_element(const canm_animation *anim, uint32_t index)
{
    canm_element e;
    uint32_t slot, key;
    CHECK(canm_get_element(anim, index, &e) == ROM3DS_OK);
    if (e.primitive == CANM_BOOLEAN) {
        canm_boolean_track t;
        CHECK(canm_get_boolean(anim, index, &t) == ROM3DS_OK);
        for (key = 0; key < t.count; ++key) canm_boolean_value(&t, key);
    } else if (e.primitive == CANM_QUAT_TRANSFORM) {
        canm_quat_transform q;
        float v[4];
        CHECK(canm_get_quat_transform(anim, index, &q) == ROM3DS_OK);
        for (key = 0; key < q.rotation.count; ++key) canm_track_value(&q.rotation, key, v);
        for (key = 0; key < q.translation.count; ++key) canm_track_value(&q.translation, key, v);
        for (key = 0; key < q.scale.count; ++key) canm_track_value(&q.scale, key, v);
    } else {
        for (slot = 0; slot < canm_curve_count(e.primitive); ++slot) {
            canm_curve c;
            CHECK(canm_get_curve(anim, index, slot, &c) == ROM3DS_OK);
            for (key = 0; key < c.key_count; ++key) {
                canm_key k;
                CHECK(canm_get_key(&c, key, &k));
                CHECK(canm_eval_curve(&c, k.frame + 0.37f, &k.value) && k.value - k.value == 0.0f);
            }
        }
    }
}

static int near(float a, float b)
{
    return a - b < 1e-6f && b - a < 1e-6f;
}

static void test_eval(void)
{
    static unsigned char b[FIXTURE_SIZE];
    canm_animation anim;
    canm_curve c;
    canm_boolean_track t;
    canm_quat_transform q;
    float v, r[4];

    fixture(b);
    CHECK(canm_open(b, sizeof b, BCRES_SKELETAL_ANIMATIONS, 0, &anim) == ROM3DS_OK);
    CHECK(canm_get_curve(&anim, 0, CANM_SCALE_X, &c) == ROM3DS_OK);
    CHECK(canm_eval_curve(&c, 99.0f, &v) && near(v, 1.0f));
    CHECK(canm_get_curve(&anim, 0, CANM_ROTATION_Y, &c) == ROM3DS_OK);
    v = 7.0f;
    CHECK(!canm_eval_curve(&c, 0.0f, &v) && near(v, 7.0f));

    /* Keys: (0, 60), (1, 110), (2, 160) with slopes 1, -1 (in) and 0.25. */
    CHECK(canm_get_curve(&anim, 0, CANM_TRANSLATION_Z, &c) == ROM3DS_OK);
    CHECK(canm_eval_curve(&c, 0.0f, &v) && near(v, 60.0f));
    CHECK(canm_eval_curve(&c, 2.0f, &v) && near(v, 160.0f));
    CHECK(canm_eval_curve(&c, 1.0f, &v) && near(v, 110.0f));
    CHECK(canm_eval_curve(&c, 0.5f, &v) && v > 60.0f && v < 110.0f);
    /* The group range is 0..4. Mirrored after the end: frame 5 maps to 3 and
       frame 9 (an even cycle) to 1. Repeat before the start: -1 wraps to 3. */
    CHECK(canm_eval_curve(&c, 3.0f, &v) && near(v, 160.0f));
    CHECK(canm_eval_curve(&c, 5.0f, &v) && near(v, 160.0f));
    CHECK(canm_eval_curve(&c, 9.0f, &v) && near(v, 110.0f));
    CHECK(canm_eval_curve(&c, 8.0f, &v) && near(v, 60.0f));
    CHECK(canm_eval_curve(&c, -1.0f, &v) && near(v, 160.0f));
    CHECK(!canm_eval_curve(NULL, 0.0f, &v));

    CHECK(canm_get_boolean(&anim, 1, &t) == ROM3DS_OK);
    CHECK(canm_eval_boolean(&t, 0.0f) && !canm_eval_boolean(&t, 1.5f) &&
          canm_eval_boolean(&t, 2.9f) && canm_eval_boolean(&t, 9.0f));

    CHECK(canm_get_quat_transform(&anim, 2, &q) == ROM3DS_OK);
    CHECK(canm_eval_track(&q.rotation, 0.0f, r) && near(r[3], 1.0f));
    CHECK(canm_eval_track(&q.rotation, 0.5f, r) && r[3] > 0.0f);
    CHECK(canm_eval_track(&q.scale, 9.0f, r) && near(r[1], 2.0f));
    CHECK(!canm_eval_track(&q.translation, 0.0f, r));
}

static void test_fixture(void)
{
    static unsigned char b[FIXTURE_SIZE];
    canm_animation anim;
    canm_element e;
    canm_curve c;
    canm_key k;
    canm_boolean_track t;
    canm_quat_transform q;
    float v[4];
    size_t n;

    fixture(b);
    CHECK(canm_open(b, sizeof b, BCRES_SKELETAL_ANIMATIONS, 0, &anim) == ROM3DS_OK);
    CHECK(strcmp(anim.name, "anim") == 0);
    CHECK(strcmp(anim.target, "SkeletalAnimation") == 0);
    CHECK(anim.loop_mode == 1 && near(anim.frame_count, 10.0f));
    CHECK(anim.element_count == 4);

    CHECK(canm_get_element(&anim, 0, &e) == ROM3DS_OK);
    CHECK(strcmp(e.name, "bone") == 0 && e.primitive == CANM_TRANSFORM);
    CHECK(canm_get_curve(&anim, 0, CANM_SCALE_X, &c) == ROM3DS_OK);
    CHECK(c.kind == CANM_CURVE_CONSTANT && near(c.value, 1.0f));
    CHECK(canm_get_curve(&anim, 0, CANM_ROTATION_Y, &c) == ROM3DS_OK);
    CHECK(c.kind == CANM_CURVE_ABSENT);
    CHECK(canm_get_curve(&anim, 0, CANM_TRANSLATION_Z, &c) == ROM3DS_OK);
    CHECK(c.kind == CANM_CURVE_KEYED && c.key_count == 3);
    CHECK(c.format == CANM_KEYS_UNIFIED_HERMITE48);
    CHECK(c.pre_repeat == CANM_LOOP_REPEAT && c.post_repeat == CANM_LOOP_MIRRORED_REPEAT);
    CHECK(near(c.end_frame, 4.0f));
    CHECK(canm_get_key(&c, 0, &k) && near(k.frame, 0) && near(k.value, 60) &&
          near(k.in_slope, 1) && near(k.out_slope, 1));
    CHECK(canm_get_key(&c, 1, &k) && near(k.frame, 1) && near(k.value, 110) &&
          near(k.in_slope, -1));
    CHECK(canm_get_key(&c, 2, &k) && near(k.frame, 2) && near(k.value, 160));
    CHECK(!canm_get_key(&c, 3, &k));
    CHECK(canm_get_curve(&anim, 0, 10, &c) == ROM3DS_INVALID_ARGUMENT);

    CHECK(canm_get_boolean(&anim, 1, &t) == ROM3DS_OK);
    CHECK(t.count == 10);
    for (n = 0; n < t.count; ++n)
        CHECK(canm_boolean_value(&t, (uint32_t)n) == (n == 0 || n == 2 || n == 9));
    CHECK(canm_boolean_value(&t, 10) == 0);
    CHECK(canm_get_boolean(&anim, 0, &t) == ROM3DS_INVALID_ARGUMENT);

    CHECK(canm_get_quat_transform(&anim, 2, &q) == ROM3DS_OK);
    CHECK(q.rotation.exists && q.rotation.count == 2 && q.rotation.components == 4);
    CHECK(canm_track_value(&q.rotation, 0, v) && near(v[3], 1.0f));
    CHECK(canm_track_value(&q.rotation, 1, v) && near(v[3], 0.5f));
    CHECK(!canm_track_value(&q.rotation, 2, v));
    CHECK(!q.translation.exists && !canm_track_value(&q.translation, 0, v));
    CHECK(q.scale.exists && q.scale.count == 1);
    CHECK(canm_track_value(&q.scale, 0, v) && near(v[1], 2.0f) && near(v[3], 0.0f));

    CHECK(canm_get_element(&anim, 3, &e) == ROM3DS_OK && e.primitive == CANM_RGBA);
    CHECK(canm_get_curve(&anim, 3, 1, &c) == ROM3DS_OK && near(c.value, 0.75f));
    CHECK(canm_get_curve(&anim, 3, 3, &c) == ROM3DS_OK && c.kind == CANM_CURVE_ABSENT);
    CHECK(canm_get_element(&anim, 4, &e) == ROM3DS_INVALID_ARGUMENT);

    CHECK(canm_open(b, sizeof b, BCRES_SKELETAL_ANIMATIONS, 1, &anim) == ROM3DS_INVALID_FORMAT);
    CHECK(canm_open(b, sizeof b, BCRES_MODELS, 0, &anim) == ROM3DS_INVALID_ARGUMENT);
    CHECK(canm_open(NULL, 0, BCRES_SKELETAL_ANIMATIONS, 0, &anim) == ROM3DS_INVALID_ARGUMENT);
    for (n = 0; n < sizeof b; ++n)
        CHECK(canm_open(b, n, BCRES_SKELETAL_ANIMATIONS, 0, &anim) == ROM3DS_INVALID_FORMAT);
}

/* Applies a change to a fresh fixture and expects canm_open to reject it. */
static void reject(uint32_t offset, uint32_t value, int bytes)
{
    static unsigned char b[FIXTURE_SIZE];
    canm_animation anim;

    fixture(b);
    if (bytes == 1) b[offset] = (unsigned char)value;
    else put32(b + offset, value);
    CHECK(canm_open(b, sizeof b, BCRES_SKELETAL_ANIMATIONS, 0, &anim) == ROM3DS_INVALID_FORMAT);
}

static void test_corruption(void)
{
    reject(OBJECT, 'X', 1);
    reject(0x14 + 8 + BCRES_SKELETAL_ANIMATIONS * 8, 2, 4);
    reject(OBJECT + 8, 0x7fffff00, 4);
    reject(OBJECT + 0xc, 0x7fffff00, 4);
    reject(OBJECT + 0x14, 0x7fc00000, 4);
    reject(OBJECT + 0x18, 5, 4);
    reject(OBJECT + 0x18, 0x7fffffff, 4);
    reject(ELEMENT_DICT, 'X', 1);
    reject(TRANSFORM + 8, CANM_MTX_TRANSFORM + 1, 4);
    reject(TRANSFORM + 4, 0x7fffff00, 4);
    reject(TRANSFORM + 0x30, 0x7fffff00, 4);
    reject(GROUP + 8, 9, 1);
    reject(GROUP + 0x10, 0, 4);
    reject(GROUP + 0x14, 0x7fffff00, 4);
    reject(CURVE + 8, 8 << 5, 4);
    reject(CURVE + 0xc, 0x7fffffff, 4);
    reject(CURVE + 0xc, 0x100, 4);
    reject(CURVE + 0x1c, 0x7fc00000, 4);
    reject(BOOLEAN + 0xc, 0x7fffff00, 4);
    reject(BOOLEAN_GROUP + 4, 0x7149f2ca, 4);
    reject(BOOLEAN_GROUP + 4, 0xbf800000, 4);
    reject(BOOLEAN_GROUP + 0xc, 0x7fffff00, 4);
    reject(QUAT + 0xc, 0x7fffff00, 4);
    reject(ROTATION + 4, 0x7149f2ca, 4);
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
    bcres_info info;
    bcres_type type;
    uint32_t i;

    if (size < 4) return;
    scan.w = w;
    scan.base = data;
    if (memcmp(data, "CGFX", 4) == 0) {
        CHECK(bcres_parse(data, size, &info) == ROM3DS_OK);
        for (type = BCRES_SKELETAL_ANIMATIONS; type <= BCRES_FOG_ANIMATIONS; ++type)
            for (i = 0; i < info.counts[type]; ++i) {
                canm_animation anim;
                uint32_t e;
                CHECK(canm_open(data, size, type, i, &anim) == ROM3DS_OK);
                for (e = 0; e < anim.element_count; ++e) read_element(&anim, e);
                ++w->parsed;
            }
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
    if (!dot || (strcmp(dot, ".arc") != 0 && strcmp(dot, ".zrc") != 0 &&
                 strcmp(dot, ".bcres") != 0) ||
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
        printf("Parsed %lu animations\n", w.parsed);
        CHECK(w.parsed > 0);
        rom3ds_close(w.rom);
        return 0;
    }
    test_fixture();
    test_eval();
    test_corruption();
    return 0;
}
