#define main viewer_main
#include "../viewer-cli/main.c"
#undef main

#include "bctex_fixture.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

int main(void)
{
    unsigned char data[BCTEX_FIXTURE_SIZE];
    struct gltf g = {0};
    struct listing listing = {0};
    cmdl_material mat = {0};
    int image_of = -1;
    float uv[4] = {0.25f, 0.5f, 0, 0}, out[2];
    const float transform[12] = {2, 0, 0, 0.25f, 0, 3, 0, -0.5f};
    unsigned accessor, view;

    gltf_texcoord(out, uv, transform);
    CHECK(out[0] == 0.75f && out[1] == 0.0f);
    gltf_texcoord(out, uv, NULL);
    CHECK(out[0] == 0.25f && out[1] == 0.5f);

    bctex_fixture(data);
    g.buffer = data;
    g.size = sizeof data;
    g.container_textures = 1;
    g.image_of = &image_of;
    g.listing = &listing;
    g.label = "fixture";
    listing.log = stderr;
    mat.name = "Mat";
    mat.diffuse[0] = mat.diffuse[1] = mat.diffuse[2] = mat.diffuse[3] = 1.0f;
    mat.mapper_used[0] = 1;
    mat.mappers[0].texture_name = "Tex";
    mat.mappers[0].wrap_u = CMDL_WRAP_REPEAT;
    mat.mappers[0].wrap_v = CMDL_WRAP_MIRRORED_REPEAT;
    mat.mappers[0].mag_linear = 1;
    mat.face_culling = 1;

    accessor = gltf_add_floats(&g, uv, 1, 2, 34962, 0);
    CHECK(accessor == 0 && g.view_count == 1);
    CHECK(gltf_add_material(&g, &mat, 0) == 0);
    CHECK(g.error == ROM3DS_OK && g.image_count == 1 && g.texture_count == 1);
    CHECK(g.bin.size > 16 && memcmp(g.bin.data + 8, "\x89PNG\r\n\x1a\n", 8) == 0);
    CHECK(gltf_add_material(&g, &mat, 0) == 1);
    CHECK(g.image_count == 1 && g.texture_count == 2);
    CHECK(gltf_add_material(&g, &mat, -1) == 2);
    CHECK(g.image_count == 1 && g.texture_count == 2);
    view = gltf_add_floats(&g, uv, 1, 2, 34962, 0);
    CHECK(view == 1 && g.view_count == 3);
    membuf_add(&g.materials, "", 1);
    membuf_add(&g.tex_samplers, "", 1);
    membuf_add(&g.accessors, "", 1);
    CHECK(strstr((const char *)g.materials.data, "\"baseColorTexture\":{\"index\":0}") != NULL);
    CHECK(strstr((const char *)g.tex_samplers.data, "\"wrapS\":10497,\"wrapT\":33648") != NULL);
    CHECK(strstr((const char *)g.accessors.data, "\"bufferView\":2") != NULL);

    image_of = -1;
    data[0] = 0;
    gltf_add_material(&g, &mat, 0);
    CHECK(g.error == ROM3DS_INVALID_FORMAT);
    g.image_of = NULL;
    gltf_free(&g);
    return 0;
}
