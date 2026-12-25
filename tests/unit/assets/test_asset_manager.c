#include "wpe_test.h"
#include "wpe_test_assets.h"

#include <stdio.h>
#include <string.h>

#include "assets/procedural.h"
#include "core/alloc.h"
#include "core/log.h"
#include "platform/platform.h"

/* Scratch files live below the test's working directory. */
#define ROOT "asset_scratch"

static void quiet(bool on) {
    wpe_log_set_stderr_enabled(!on);
}

static void write_os_file(const char* path, const void* data, size_t size) {
    WPE_File* file = NULL;
    WPE_TEST_ASSERT_OK(wpe_file_open(path, true, &file));
    WPE_TEST_ASSERT_OK(wpe_file_write(file, data, size));
    WPE_TEST_ASSERT_OK(wpe_file_close(file));
}

/* A one-triangle glTF whose buffer lives in a sibling directory ("../buffers/tri.bin"). */
static const char g_tri_gltf[] =
    "{\"asset\":{\"version\":\"2.0\"},"
    "\"buffers\":[{\"uri\":\"../buffers/tri.bin\",\"byteLength\":36}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
    "\"min\":[0,0,0],\"max\":[1,1,0]}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
    "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}],\"scene\":0}";
static const float g_tri_positions[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};

static void write_tri_files(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/dir/models"));
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/dir/buffers"));
    write_os_file(ROOT "/dir/models/tri.gltf", g_tri_gltf, strlen(g_tri_gltf));
    write_os_file(ROOT "/dir/buffers/tri.bin", g_tri_positions, sizeof g_tri_positions);
}

static void test_assets_load_caches_and_counts_references(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 16);
    WPE_AssetHandle a = WPE_ASSET_NONE, b = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "meshes/RiggedFigure.glb", &a));
    /* Equivalent spellings share the asset. */
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "meshes/./../meshes/RiggedFigure.glb", &b));
    WPE_TEST_ASSERT_EQ_UINT(a, b);
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_asset_ref_count(t.assets, a));
    WPE_TEST_ASSERT_EQ_STR("meshes/RiggedFigure.glb", wpe_asset_path(t.assets, a));
    WPE_TEST_ASSERT_EQ_UINT(WPE_ASSET_MODEL, wpe_asset_type(t.assets, a));
    WPE_TEST_ASSERT(wpe_asset_model(t.assets, a) != NULL);
    WPE_TEST_ASSERT(wpe_asset_font(t.assets, a) == NULL); /* Wrong type. */
    WPE_TEST_ASSERT_EQ_UINT(a, wpe_asset_find(t.assets, WPE_ASSET_MODEL, "meshes/RiggedFigure.glb"));
    WPE_TEST_ASSERT_EQ_UINT(WPE_ASSET_NONE,
                            wpe_asset_find(t.assets, WPE_ASSET_FONT, "meshes/RiggedFigure.glb"));

    WPE_AssetStats stats = wpe_asset_manager_stats(t.assets);
    WPE_TEST_ASSERT_EQ_UINT(1, stats.assets);
    WPE_TEST_ASSERT_EQ_UINT(2, stats.references);
    WPE_TEST_ASSERT_EQ_UINT(1, stats.loads);
    WPE_TEST_ASSERT_EQ_UINT(1, stats.hits);

    wpe_asset_retain(t.assets, a);
    wpe_asset_release(t.assets, a);
    wpe_asset_release(t.assets, a);
    WPE_TEST_ASSERT(wpe_asset_is_valid(t.assets, a));
    wpe_asset_release(t.assets, b); /* Last reference: freed. */
    WPE_TEST_ASSERT(!wpe_asset_is_valid(t.assets, a));
    WPE_TEST_ASSERT(wpe_asset_model(t.assets, a) == NULL);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_ref_count(t.assets, a));

    /* Loading again reuses the slot with a new generation: the stale handle stays invalid. */
    WPE_AssetHandle c = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "meshes/RiggedFigure.glb", &c));
    WPE_TEST_ASSERT(c != a);
    WPE_TEST_ASSERT(!wpe_asset_is_valid(t.assets, a));
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_asset_manager_stats(t.assets).loads);
    wpe_asset_release(t.assets, c);
    wpe_asset_release(t.assets, WPE_ASSET_NONE); /* No-op. */
    wpe_test_assets_destroy(&t);
}

static void test_assets_load_errors(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    WPE_AssetHandle h = 7;
    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NOT_FOUND,
                           wpe_asset_load(t.assets, WPE_ASSET_MODEL, "missing.glb", &h));
    WPE_TEST_ASSERT_EQ_UINT(WPE_ASSET_NONE, h);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_asset_load(t.assets, WPE_ASSET_MODEL, "../x.glb", &h));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_asset_load(t.assets, WPE_ASSET_MODEL, "/abs.glb", &h));
    WPE_TEST_ASSERT_EQ_INT(
        WPE_RESULT_ERROR_NOT_FOUND,
        wpe_asset_load(t.assets, WPE_ASSET_SOUND, "meshes/RiggedFigure.glb", &h)); /* No loader. */
    /* A file of the wrong format fails in the loader and leaves nothing behind. */
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_PARSE,
                           wpe_asset_load(t.assets, WPE_ASSET_MODEL, "fonts/small.png", &h));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NULL_ARG, wpe_asset_load(t.assets, WPE_ASSET_MODEL, NULL, &h));
    quiet(false);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_stats(t.assets).assets);
    WPE_TEST_ASSERT(!wpe_asset_is_valid(t.assets, 0x12345678u));
    WPE_TEST_ASSERT(wpe_asset_get(t.assets, WPE_ASSET_NONE, WPE_ASSET_MODEL) == NULL);
    wpe_test_assets_destroy(&t);
}

static void write_prim(const char* name, const char* text) {
    char path[256];
    snprintf(path, sizeof path, ROOT "/prims/%s", name);
    write_os_file(path, text, strlen(text));
}

static void test_assets_primitive_models(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/prims"));
    write_prim("box.prim", "{\"shape\": \"box\", \"size\": [2, 4, 6], \"color\": [1, 0.5, 0.25],\n"
                           " \"metallic\": 0.5, \"roughness\": 0.25, \"emissive\": [0.1, 0, 0]}");
    write_prim("ball.prim", "{\"shape\": \"sphere\", \"radius\": 1.5, \"rings\": 8, \"segments\": 12}");
    write_prim("floor.prim", "{\"shape\": \"plane\", \"size\": 10, \"segments\": 4, \"double_sided\": true}");
    write_prim("grid.prim", "{\"shape\": \"box\", \"size\": [2, 4, 6], \"segments\": [4, 2, 3],\n"
                            " \"faces\": {\"front\": {\"top\": [1, 1, 1], \"bottom\": [0, 0.5, 1]}, "
                            "\"top\": {\"color\": [1, 0, 0]}}}");
    write_prim("cubes.prim", "{\"shape\": \"box\", \"segments\": 2}");
    write_prim("nogrid.prim", "{\"shape\": \"box\", \"segments\": 0}");
    write_prim("halfgrid.prim", "{\"shape\": \"box\", \"segments\": [1, 1.5, 1]}");
    write_prim("shortgrid.prim", "{\"shape\": \"box\", \"segments\": [1, 2]}");
    write_prim("hugegrid.prim", "{\"shape\": \"box\", \"segments\": 1024}");
    write_prim("typo.prim", "{\"shape\": \"box\", \"colour\": [1, 1, 1]}");
    write_prim("shape.prim", "{\"shape\": \"torus\"}");
    write_prim("noshape.prim", "{\"size\": [1, 1, 1]}");
    write_prim("badsize.prim", "{\"shape\": \"box\", \"size\": [1, 1]}");
    write_prim("range.prim", "{\"shape\": \"sphere\", \"rings\": 1}");
    write_prim("fraction.prim", "{\"shape\": \"plane\", \"segments\": 2.5}");
    write_prim("syntax.prim", "{\"shape\": \"box\",}");
    WPE_TestAssets t = wpe_test_assets_create(ROOT "/prims", 0);

    WPE_AssetHandle box = WPE_ASSET_NONE, ball = WPE_ASSET_NONE, floor_model = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "box.prim", &box));
    const WPE_Model* m = wpe_asset_model(t.assets, box);
    WPE_TEST_ASSERT(m && m->mesh_count == 1 && m->node_count == 1);
    WPE_TEST_ASSERT_NEAR(-1.0, m->meshes[0].bounds.min.x, 1e-6);
    WPE_TEST_ASSERT_NEAR(3.0, m->meshes[0].bounds.max.z, 1e-6);
    WPE_TEST_ASSERT_NEAR(0.5, m->materials[0].diffuse_factor.y, 1e-6);
    WPE_TEST_ASSERT_NEAR(1.0, m->materials[0].diffuse_factor.w, 1e-6); /* RGB colors are opaque. */
    WPE_TEST_ASSERT_NEAR(0.25, m->materials[0].roughness_factor, 1e-6);
    WPE_TEST_ASSERT_NEAR(0.1, m->materials[0].emissive_factor.x, 1e-6);

    /* Sphere: every vertex on the surface, every triangle facing outwards (counter-clockwise). */
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "ball.prim", &ball));
    m = wpe_asset_model(t.assets, ball);
    WPE_TEST_ASSERT(m != NULL);
    WPE_TEST_ASSERT_EQ_UINT(9 * 13, m->vertex_count);
    WPE_TEST_ASSERT_EQ_UINT((8 - 1) * 12 * 6, m->index_count);
    for (uint32_t v = 0; v < m->vertex_count; ++v) {
        WPE_TEST_ASSERT_NEAR(1.5, wpe_vec3_length(m->vertices[v].position), 1e-5);
        WPE_TEST_ASSERT_NEAR(1.0, wpe_vec3_length(m->vertices[v].normal), 1e-5);
    }
    for (uint32_t i = 0; i < m->index_count; i += 3) {
        const WPE_Vec3 a = m->vertices[m->indices[i]].position, b = m->vertices[m->indices[i + 1]].position,
                       c = m->vertices[m->indices[i + 2]].position;
        const WPE_Vec3 normal = wpe_vec3_cross(wpe_vec3_sub(b, a), wpe_vec3_sub(c, a));
        WPE_TEST_ASSERT_MSG(wpe_vec3_length(normal) > 1e-6f, "degenerate triangle %u", i / 3);
        WPE_TEST_ASSERT_MSG(wpe_vec3_dot(normal, wpe_vec3_add(a, wpe_vec3_add(b, c))) > 0.0f,
                            "triangle %u faces inwards", i / 3);
    }

    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "floor.prim", &floor_model));
    m = wpe_asset_model(t.assets, floor_model);
    WPE_TEST_ASSERT(m && m->vertex_count == 25 && m->materials[0].double_sided);
    WPE_TEST_ASSERT_NEAR(5.0, m->meshes[0].bounds.max.x, 1e-6);

    /* A box split into a grid: the same surface, facing outwards, with the front's gradient going on evenly.
     */
    WPE_AssetHandle grid = WPE_ASSET_NONE, cubes = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "grid.prim", &grid));
    m = wpe_asset_model(t.assets, grid);
    WPE_TEST_ASSERT(m != NULL);
    WPE_TEST_ASSERT_EQ_UINT(2 * (3 * 4 + 5 * 4 + 5 * 3), m->vertex_count);
    WPE_TEST_ASSERT_EQ_UINT(2 * (2 * 3 + 4 * 3 + 4 * 2) * 6, m->index_count);
    WPE_TEST_ASSERT_NEAR(-2.0, m->meshes[0].bounds.min.y, 1e-6);
    WPE_TEST_ASSERT_NEAR(3.0, m->meshes[0].bounds.max.z, 1e-6);
    float area = 0.0f;
    for (uint32_t i = 0; i < m->index_count; i += 3) {
        const WPE_MeshVertex *a = &m->vertices[m->indices[i]], *b = &m->vertices[m->indices[i + 1]],
                             *c = &m->vertices[m->indices[i + 2]];
        const WPE_Vec3 cross =
            wpe_vec3_cross(wpe_vec3_sub(b->position, a->position), wpe_vec3_sub(c->position, a->position));
        area += 0.5f * wpe_vec3_length(cross);
        WPE_TEST_ASSERT_NEAR(1.0, wpe_vec3_dot(wpe_vec3_normalize(cross), a->normal), 1e-5);
    }
    WPE_TEST_ASSERT_NEAR(2.0 * (2 * 4 + 2 * 6 + 4 * 6), area, 1e-3);
    uint32_t middles = 0;
    for (uint32_t v = 0; v < m->vertex_count; ++v) {
        const WPE_MeshVertex* vertex = &m->vertices[v];
        if (vertex->normal.y > 0.5f) WPE_TEST_ASSERT(vertex->color[0] == 1.0f && vertex->color[1] == 0.0f);
        if (vertex->normal.z < 0.5f || fabsf(vertex->position.y) > 1e-6f) continue;
        ++middles; /* Halfway down the front. */
        WPE_TEST_ASSERT_NEAR(0.5, vertex->color[0], 1e-6);
        WPE_TEST_ASSERT_NEAR(0.75, vertex->color[1], 1e-6);
    }
    WPE_TEST_ASSERT_EQ_UINT(5, middles);
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "cubes.prim", &cubes));
    WPE_TEST_ASSERT_EQ_UINT(6 * 9, wpe_asset_model(t.assets, cubes)->vertex_count);

    /* Mistakes are reported, not ignored. */
    quiet(true);
    const char* bad[] = {"typo.prim",     "shape.prim",     "noshape.prim", "badsize.prim",
                         "range.prim",    "fraction.prim",  "syntax.prim",  "nogrid.prim",
                         "halfgrid.prim", "shortgrid.prim", "hugegrid.prim"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        WPE_AssetHandle h = WPE_ASSET_NONE;
        WPE_TEST_ASSERT_MSG(wpe_asset_load(t.assets, WPE_ASSET_MODEL, bad[i], &h) == WPE_RESULT_ERROR_PARSE,
                            "%s was accepted", bad[i]);
    }
    WPE_AssetHandle missing = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NOT_FOUND,
                           wpe_asset_load(t.assets, WPE_ASSET_MODEL, "missing.prim", &missing));
    quiet(false);
    wpe_asset_release(t.assets, box);
    wpe_asset_release(t.assets, ball);
    wpe_asset_release(t.assets, floor_model);
    wpe_asset_release(t.assets, grid);
    wpe_asset_release(t.assets, cubes);
    wpe_test_assets_destroy(&t);
}

static void test_assets_primitive_textures(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/prims"));
    const WPE_Color checker[4] = {0xFF000000u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFF000000u};
    WPE_TEST_ASSERT_OK(wpe_image_save_png(ROOT "/prims/checker.png", 2, 2, checker));
    write_prim("wall.prim", "{\"shape\": \"box\", \"size\": [4, 2, 1], \"texture\": \"checker.png\",\n"
                            " \"tile\": 2, \"filter\": \"nearest\"}");
    write_prim("platform.prim",
               "{\"shape\": \"box\", \"texture\": \"checker.png\", \"tile_space\": \"object\"}");
    write_prim("own_uvs.prim", "{\"shape\": \"plane\", \"texture\": \"checker.png\", \"tile\": 0}");
    write_prim("lost.prim", "{\"shape\": \"box\", \"texture\": \"nowhere.png\"}");
    write_prim("badtile.prim", "{\"shape\": \"box\", \"texture\": \"checker.png\", \"tile\": -1}");
    write_prim("badspace.prim",
               "{\"shape\": \"box\", \"texture\": \"checker.png\", \"tile_space\": \"screen\"}");
    write_prim("badfilter.prim", "{\"shape\": \"box\", \"filter\": \"cubic\"}");
    write_prim("badtexture.prim", "{\"shape\": \"box\", \"texture\": 3}");
    WPE_TestAssets t = wpe_test_assets_create(ROOT "/prims", 0);

    /* The image becomes the diffuse texture, box-mapped in world space every `tile` meters, crisp. */
    WPE_AssetHandle wall = WPE_ASSET_NONE, platform = WPE_ASSET_NONE, own = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "wall.prim", &wall));
    const WPE_Model* m = wpe_asset_model(t.assets, wall);
    WPE_TEST_ASSERT(m && m->texture_count == 1 && m->textures[0] != NULL);
    const WPE_Material* material = &m->materials[0];
    WPE_TEST_ASSERT_EQ_UINT(0, material->diffuse_texture.texture);
    WPE_TEST_ASSERT_EQ_INT(WPE_FILTER_NEAREST, material->diffuse_texture.sampler.mag_filter);
    WPE_TEST_ASSERT_EQ_INT(WPE_WRAP_REPEAT, material->diffuse_texture.sampler.wrap_u);
    WPE_TEST_ASSERT_EQ_INT(WPE_UV_WORLD, material->uv_projection);
    WPE_TEST_ASSERT_NEAR(2.0, material->uv_tile, 1e-6);

    /* Object space, a meter by default, filtered smoothly. */
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "platform.prim", &platform));
    material = &wpe_asset_model(t.assets, platform)->materials[0];
    WPE_TEST_ASSERT_EQ_INT(WPE_UV_OBJECT, material->uv_projection);
    WPE_TEST_ASSERT_NEAR(1.0, material->uv_tile, 1e-6);
    WPE_TEST_ASSERT_EQ_INT(WPE_FILTER_BILINEAR, material->diffuse_texture.sampler.mag_filter);

    /* Tile 0: the shape's own UVs. */
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "own_uvs.prim", &own));
    material = &wpe_asset_model(t.assets, own)->materials[0];
    WPE_TEST_ASSERT(material->uv_projection == WPE_UV_MESH && material->diffuse_texture.texture == 0);

    quiet(true);
    /* A missing image is reported and the shape loads untextured. */
    WPE_AssetHandle lost = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "lost.prim", &lost));
    m = wpe_asset_model(t.assets, lost);
    WPE_TEST_ASSERT(m->texture_count == 0 && m->materials[0].diffuse_texture.texture == WPE_MODEL_NONE);
    /* Without a VFS (the plain parser) too. */
    WPE_Model* plain = NULL;
    const char* text = "{\"shape\": \"box\", \"texture\": \"checker.png\"}";
    WPE_TEST_ASSERT_OK(wpe_model_parse_primitive(text, strlen(text), "plain", &plain));
    WPE_TEST_ASSERT(plain->texture_count == 0);
    wpe_model_destroy(plain);
    const char* bad[] = {"badtile.prim", "badspace.prim", "badfilter.prim", "badtexture.prim"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        WPE_AssetHandle h = WPE_ASSET_NONE;
        WPE_TEST_ASSERT_MSG(wpe_asset_load(t.assets, WPE_ASSET_MODEL, bad[i], &h) == WPE_RESULT_ERROR_PARSE,
                            "%s was accepted", bad[i]);
    }
    quiet(false);
    wpe_asset_release(t.assets, wall);
    wpe_asset_release(t.assets, platform);
    wpe_asset_release(t.assets, own);
    wpe_asset_release(t.assets, lost);
    wpe_test_assets_destroy(&t);
}

static WPE_Model* parse_prim(const char* text) {
    WPE_Model* model = NULL;
    const WPE_Result result = wpe_model_parse_primitive(text, strlen(text), "faces", &model);
    if (result != WPE_RESULT_OK) wpe_model_destroy(model);
    return result == WPE_RESULT_OK ? model : NULL;
}

/* The vertex color of the box face facing `normal`, at its upper (`top`) or lower corners (-1s: none, so the
 * checks fail). */
static const float* face_color(const WPE_Model* m, WPE_Vec3 normal, bool top) {
    static const float none[4] = {-1, -1, -1, -1};
    for (uint32_t v = 0; v < m->vertex_count; ++v) {
        if (wpe_vec3_dot(m->vertices[v].normal, normal) > 0.5f && (m->vertices[v].position.y > 0.0f) == top)
            return m->vertices[v].color;
    }
    return none;
}

static void test_assets_primitive_face_colors(void) {
    WPE_Model* m = parse_prim("{\"shape\": \"box\", \"faces\": {\"sides\": {\"color\": [0.5, 0.5, 0.5]},\n"
                              " \"front\": {\"top\": [0.9, 0.8, 0.7], \"bottom\": [0.2, 0.1, 0.3]},\n"
                              " \"top\": {\"color\": [0, 1, 0]}}}");
    WPE_TEST_ASSERT(m != NULL);
    /* The front fades from its upper edge down; other sides take "sides"; top its own; bottom stays white. */
    const float* front_top = face_color(m, wpe_vec3(0, 0, 1), true);
    const float* front_bottom = face_color(m, wpe_vec3(0, 0, 1), false);
    WPE_TEST_ASSERT_NEAR(0.9, front_top[0], 1e-6);
    WPE_TEST_ASSERT_NEAR(0.3, front_bottom[2], 1e-6);
    WPE_TEST_ASSERT_NEAR(1.0, front_top[3], 1e-6);
    WPE_TEST_ASSERT_NEAR(0.5, face_color(m, wpe_vec3(-1, 0, 0), false)[1], 1e-6);
    WPE_TEST_ASSERT_NEAR(0.5, face_color(m, wpe_vec3(0, 0, -1), true)[2], 1e-6);
    WPE_TEST_ASSERT_NEAR(0.0, face_color(m, wpe_vec3(0, 1, 0), true)[0], 1e-6);
    WPE_TEST_ASSERT_NEAR(1.0, face_color(m, wpe_vec3(0, -1, 0), false)[0], 1e-6);
    wpe_model_destroy(m);

    /* Without "faces", boxes stay white. */
    m = parse_prim("{\"shape\": \"box\"}");
    WPE_TEST_ASSERT(m != NULL);
    for (uint32_t v = 0; v < m->vertex_count; ++v)
        WPE_TEST_ASSERT_NEAR(1.0, m->vertices[v].color[1], 1e-6);
    wpe_model_destroy(m);

    quiet(true);
    const char* bad[] = {
        "{\"shape\": \"sphere\", \"faces\": {\"front\": {\"color\": [1, 0, 0]}}}",
        "{\"shape\": \"box\", \"faces\": {\"forward\": {\"color\": [1, 0, 0]}}}",
        "{\"shape\": \"box\", \"faces\": {\"top\": {\"bottom\": [1, 0, 0]}}}",
        "{\"shape\": \"box\", \"faces\": {\"front\": {\"colour\": [1, 0, 0]}}}",
        "{\"shape\": \"box\", \"faces\": {\"front\": {\"color\": [1, 0, 0, 0.5]}}}",
        "{\"shape\": \"box\", \"faces\": {\"front\": [1, 0, 0]}}",
        "{\"shape\": \"box\", \"faces\": [1]}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i)
        WPE_TEST_ASSERT_MSG(parse_prim(bad[i]) == NULL, "accepted: %s", bad[i]);
    quiet(false);
}

static void test_assets_add_takes_ownership(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Model* box = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), NULL, &box));
    WPE_AssetHandle handle = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_add(t.assets, WPE_ASSET_MODEL, "procedural/box", box, &handle));
    WPE_TEST_ASSERT(wpe_asset_model(t.assets, handle) == box);
    /* Loading by the name returns the added asset (no file needed). */
    WPE_AssetHandle again = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_MODEL, "procedural/box", &again));
    WPE_TEST_ASSERT_EQ_UINT(handle, again);
    wpe_asset_release(t.assets, again);

    /* Names are unique per type; on failure the caller keeps ownership. */
    WPE_Model* second = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(2, 2, 2), NULL, &second));
    WPE_AssetHandle other = WPE_ASSET_NONE;
    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_ALREADY_EXISTS,
                           wpe_asset_add(t.assets, WPE_ASSET_MODEL, "procedural/box", second, &other));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_asset_add(t.assets, WPE_ASSET_MODEL, "a//../..", second, &other));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NOT_FOUND, wpe_asset_add(t.assets, 30, "x", second, &other));
    quiet(false);
    wpe_model_destroy(second);

    /* Destroying the manager with a live reference frees the asset (and warns). */
    quiet(true);
    wpe_test_assets_destroy(&t);
    quiet(false);
}

static void test_assets_fonts(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    WPE_AssetHandle font = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, WPE_ASSET_FONT, "fonts/small.png", &font));
    const WPE_BitmapFont* f = wpe_asset_font(t.assets, font);
    WPE_TEST_ASSERT(f != NULL && f->line_height > 0);
    /* The same file can be loaded as a different type independently. */
    WPE_TEST_ASSERT_EQ_UINT(WPE_ASSET_NONE, wpe_asset_find(t.assets, WPE_ASSET_MODEL, "fonts/small.png"));
    wpe_asset_release(t.assets, font);
    wpe_test_assets_destroy(&t);
}

/* A user asset type: the file's text, uppercased. */
typedef struct TextAsset {
    char text[64];
} TextAsset;

static WPE_Result load_text(WPE_AssetManager* assets, const char* path, void* user_data, void** out_asset) {
    ++*(int*)user_data;
    void* data = NULL;
    size_t size = 0;
    const WPE_Result result = wpe_vfs_read_all(wpe_asset_manager_vfs(assets), path, &data, &size);
    if (result != WPE_RESULT_OK) return result;
    TextAsset* text = wpe_alloc_zeroed(1, sizeof *text);
    if (text) {
        for (size_t i = 0; i < size && i + 1 < sizeof text->text; ++i) {
            const char c = ((const char*)data)[i];
            text->text[i] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
        }
    }
    wpe_free(data);
    *out_asset = text;
    return text ? WPE_RESULT_OK : WPE_RESULT_ERROR_OUT_OF_MEMORY;
}

static void destroy_text(void* asset, void* user_data) {
    --*(int*)user_data;
    wpe_free(asset);
}

static void test_assets_custom_type_from_pak(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT));
    WPE_PakWriter* writer = NULL;
    WPE_TEST_ASSERT_OK(wpe_pak_writer_create(ROOT "/text.pak", 0, &writer));
    WPE_TEST_ASSERT_OK(wpe_pak_writer_add(writer, "greeting.txt", "hello", 5, WPE_PAK_COMPRESS_ALWAYS));
    WPE_TEST_ASSERT_OK(wpe_pak_writer_finish(writer));
    wpe_pak_writer_destroy(writer);

    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_TEST_ASSERT_OK(wpe_vfs_mount_pak(t.vfs, ROOT "/text.pak"));
    int live = 0;
    const WPE_AssetType text_type = WPE_ASSET_USER_FIRST;
    const WPE_AssetLoader loader = {
        .name = "text", .load = load_text, .destroy = destroy_text, .user_data = &live};
    WPE_TEST_ASSERT_OK(wpe_asset_manager_register_type(t.assets, text_type, &loader));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_ALREADY_EXISTS,
                           wpe_asset_manager_register_type(t.assets, text_type, &loader));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_asset_manager_register_type(t.assets, WPE_ASSET_MAX_TYPES, &loader));

    WPE_AssetHandle h = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(t.assets, text_type, "greeting.txt", &h));
    WPE_TEST_ASSERT_EQ_STR("HELLO", ((const TextAsset*)wpe_asset_get(t.assets, h, text_type))->text);
    WPE_TEST_ASSERT_EQ_INT(1, live);
    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_STATE,
                           wpe_asset_manager_unregister_type(t.assets, text_type));
    quiet(false);
    wpe_asset_release(t.assets, h);
    WPE_TEST_ASSERT_EQ_INT(0, live);
    WPE_TEST_ASSERT_OK(wpe_asset_manager_unregister_type(t.assets, text_type));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NOT_FOUND,
                           wpe_asset_manager_unregister_type(t.assets, text_type));
    wpe_test_assets_destroy(&t);
}

/* Loads models/tri.gltf (with its "../buffers/tri.bin") and checks the triangle. */
static void check_tri_model(WPE_AssetManager* assets) {
    WPE_AssetHandle h = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(assets, WPE_ASSET_MODEL, "models/tri.gltf", &h));
    const WPE_Model* model = wpe_asset_model(assets, h);
    WPE_TEST_ASSERT_EQ_UINT(3, model->vertex_count);
    WPE_TEST_ASSERT_NEAR(1.0, model->vertices[1].position.x, 0);
    WPE_TEST_ASSERT_NEAR(1.0, model->vertices[2].position.y, 0);
    wpe_asset_release(assets, h);
}

static void test_assets_gltf_with_relative_buffer_from_directory_and_pak(void) {
    write_tri_files();
    WPE_TestAssets dir = wpe_test_assets_create(ROOT "/dir", 0);
    check_tri_model(dir.assets);
    wpe_test_assets_destroy(&dir);

    /* The same files packed into an archive. */
    WPE_PakWriter* writer = NULL;
    WPE_TEST_ASSERT_OK(wpe_pak_writer_create(ROOT "/tri.pak", 0, &writer));
    WPE_TEST_ASSERT_OK(
        wpe_pak_writer_add(writer, "models/tri.gltf", g_tri_gltf, strlen(g_tri_gltf), WPE_PAK_COMPRESS_AUTO));
    WPE_TEST_ASSERT_OK(wpe_pak_writer_add(writer, "buffers/tri.bin", g_tri_positions, sizeof g_tri_positions,
                                          WPE_PAK_COMPRESS_NONE));
    WPE_TEST_ASSERT_OK(wpe_pak_writer_finish(writer));
    wpe_pak_writer_destroy(writer);
    WPE_TestAssets pak = wpe_test_assets_create(NULL, 0);
    WPE_TEST_ASSERT_OK(wpe_vfs_mount_pak(pak.vfs, ROOT "/tri.pak"));
    check_tri_model(pak.assets);
    wpe_test_assets_destroy(&pak);
}

/* Rewrites a file until its modification time moves (file clocks can be coarse). */
static void rewrite_os_file(const char* path, const char* text) {
    int64_t before = 0;
    WPE_TEST_ASSERT_OK(wpe_file_modified_time(path, &before));
    int64_t after = before;
    for (int attempt = 0; attempt < 400 && after == before; ++attempt) {
        if (attempt > 0) wpe_platform_sleep_ms(5);
        write_os_file(path, text, strlen(text));
        WPE_TEST_ASSERT_OK(wpe_file_modified_time(path, &after));
    }
    WPE_TEST_ASSERT(after != before);
}

static const char g_ball_8[] = "{\"shape\": \"sphere\", \"radius\": 0.5, \"rings\": 8, \"segments\": 8}";
static const char g_ball_16[] = "{\"shape\": \"sphere\", \"radius\": 0.5, \"rings\": 16, \"segments\": 16}";

static void test_assets_reload_changed_files(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/reload"));
    write_os_file(ROOT "/reload/ball.prim", g_ball_8, strlen(g_ball_8));
    WPE_TestAssets t = wpe_test_assets_create(ROOT "/reload", 0);
    const WPE_AssetHandle old = wpe_test_load_model(t.assets, "ball.prim");
    const uint32_t old_vertices = wpe_asset_model(t.assets, old)->vertex_count;
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_reload_changed(t.assets)); /* Nothing changed yet. */
    WPE_TEST_ASSERT(!wpe_asset_is_outdated(t.assets, old));

    rewrite_os_file(ROOT "/reload/ball.prim", g_ball_16);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_manager_reload_changed(t.assets));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_reload_changed(t.assets)); /* Once per change. */
    /* The old one stays usable for its holder; loads get the new file. */
    WPE_TEST_ASSERT(wpe_asset_is_outdated(t.assets, old));
    WPE_TEST_ASSERT_EQ_UINT(old_vertices, wpe_asset_model(t.assets, old)->vertex_count);
    const WPE_AssetHandle fresh = wpe_test_load_model(t.assets, "ball.prim");
    WPE_TEST_ASSERT(fresh != old);
    WPE_TEST_ASSERT(!wpe_asset_is_outdated(t.assets, fresh));
    WPE_TEST_ASSERT(wpe_asset_model(t.assets, fresh)->vertex_count > old_vertices);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_ref_count(t.assets, fresh));
    WPE_TEST_ASSERT_EQ_UINT(fresh, wpe_asset_find(t.assets, WPE_ASSET_MODEL, "ball.prim"));
    wpe_asset_release(t.assets, old);
    WPE_TEST_ASSERT(!wpe_asset_is_valid(t.assets, old));
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_manager_stats(t.assets).assets);

    /* A broken version keeps the working one (once: not retried until the file changes again). */
    quiet(true);
    rewrite_os_file(ROOT "/reload/ball.prim", "{\"shape\": ");
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_reload_changed(t.assets));
    quiet(false);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_reload_changed(t.assets));
    WPE_TEST_ASSERT(!wpe_asset_is_outdated(t.assets, fresh));
    WPE_TEST_ASSERT_EQ_UINT(fresh, wpe_asset_find(t.assets, WPE_ASSET_MODEL, "ball.prim"));

    /* Fixed again; a fresh copy nobody takes is freed by the next check. */
    rewrite_os_file(ROOT "/reload/ball.prim", g_ball_8);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_manager_reload_changed(t.assets));
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_asset_manager_stats(t.assets).assets);
    wpe_asset_release(t.assets, fresh);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_manager_stats(t.assets).assets);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_reload_changed(t.assets));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_stats(t.assets).assets);
    wpe_test_assets_destroy(&t);
}

WPE_TEST_MAIN(WPE_TEST_CASE(test_assets_load_caches_and_counts_references),
              WPE_TEST_CASE(test_assets_primitive_models), WPE_TEST_CASE(test_assets_primitive_textures),
              WPE_TEST_CASE(test_assets_primitive_face_colors), WPE_TEST_CASE(test_assets_load_errors),
              WPE_TEST_CASE(test_assets_add_takes_ownership), WPE_TEST_CASE(test_assets_fonts),
              WPE_TEST_CASE(test_assets_custom_type_from_pak),
              WPE_TEST_CASE(test_assets_gltf_with_relative_buffer_from_directory_and_pak),
              WPE_TEST_CASE(test_assets_reload_changed_files))
