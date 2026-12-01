/*
 * Area looks: color grading lookup tables (graphics/color_grade.h) and environment zones
 * (graphics/env_zone.h).
 */
#include "wpe_test.h"
#include "wpe_test_assets.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "core/alloc.h"
#include "graphics/color_grade.h"
#include "graphics/env_zone.h"
#include "graphics/graphics.h"
#include "scene/scene.h"

enum { N = 16 };

/* A LUT texture of side n mapping each color through `fn`. */
static WPE_Texture* make_lut(uint32_t n, WPE_Vec3 (*fn)(WPE_Vec3)) {
    uint32_t* pixels = wpe_alloc((size_t)n * n * n * sizeof *pixels);
    WPE_TEST_ASSERT(pixels != NULL);
    WPE_TEST_ASSERT(wpe_color_lut_neutral_pixels(n, pixels));
    for (size_t i = 0; i < (size_t)n * n * n; ++i) {
        const WPE_Vec4 c = wpe_color_to_vec4(pixels[i]);
        const WPE_Vec3 out = fn(wpe_vec3(c.x, c.y, c.z));
        pixels[i] = wpe_color_from_vec4(wpe_vec4(out.x, out.y, out.z, 1.0f));
    }
    WPE_Texture* texture = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = n * n, .height = n, .texels = pixels}, &texture));
    wpe_free(pixels);
    return texture;
}

static WPE_Vec3 same(WPE_Vec3 c) {
    return c;
}

static WPE_Vec3 inverted(WPE_Vec3 c) {
    return wpe_vec3(1.0f - c.x, 1.0f - c.y, 1.0f - c.z);
}

static WPE_Vec3 red(WPE_Vec3 c) {
    (void)c;
    return wpe_vec3(1, 0, 0);
}

static WPE_AssetHandle add_lut(WPE_AssetManager* assets, const char* name, WPE_Vec3 (*fn)(WPE_Vec3)) {
    WPE_AssetHandle handle = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_add(assets, WPE_ASSET_IMAGE, name, make_lut(N, fn), &handle));
    return handle;
}

static void assert_color(WPE_Vec3 expected, WPE_Vec3 actual, double tolerance) {
    for (int i = 0; i < 3; ++i)
        WPE_TEST_ASSERT_NEAR(expected.v[i], actual.v[i], tolerance);
}

/* ---- Lookup tables ------------------------------------------------------------------------------------ */

static void test_environment_lut_reading(void) {
    /* A neutral strip of any size reads as the neutral table; a graded one maps colors, interpolating
     * between its entries. */
    WPE_ColorLut* lut = wpe_alloc(sizeof *lut);
    WPE_ColorLut* identity = wpe_alloc(sizeof *identity);
    wpe_color_lut_identity(identity);
    const uint32_t sizes[] = {2, 16, 33, 64};
    for (size_t k = 0; k < sizeof sizes / sizeof sizes[0]; ++k) {
        WPE_Texture* neutral = make_lut(sizes[k], same);
        WPE_TEST_ASSERT(wpe_color_lut_from_texture(neutral, lut));
        int worst = 0;
        for (size_t i = 0; i < sizeof lut->rgb; ++i) {
            const int off = abs((int)lut->rgb[i] - (int)identity->rgb[i]);
            worst = off > worst ? off : worst;
        }
        WPE_TEST_ASSERT_MSG(worst <= 1, "a neutral %u strip is off by %d", sizes[k], worst);
        wpe_texture_destroy(neutral);
    }
    WPE_Texture* invert = make_lut(N, inverted);
    WPE_TEST_ASSERT(wpe_color_lut_from_texture(invert, lut));
    assert_color(wpe_vec3(0.8f, 0.5f, 0.1f), wpe_color_lut_sample(lut, wpe_vec3(0.2f, 0.5f, 0.9f)), 0.01);
    assert_color(wpe_vec3(0.2f, 0.5f, 0.9f), wpe_color_lut_sample(identity, wpe_vec3(0.2f, 0.5f, 0.9f)),
                 0.01);
    wpe_texture_destroy(invert);

    /* Wrong shapes are refused and leave the table as it was. */
    const uint8_t before = lut->rgb[5];
    const uint32_t texels[16 * 16] = {0};
    WPE_Texture* square = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 16, .height = 16, .texels = texels}, &square));
    WPE_TEST_ASSERT(!wpe_color_lut_from_texture(square, lut));
    WPE_TEST_ASSERT(!wpe_color_lut_from_texture(NULL, lut));
    WPE_TEST_ASSERT_EQ_UINT(before, lut->rgb[5]);
    wpe_texture_destroy(square);
    uint32_t pixels[4];
    WPE_TEST_ASSERT(!wpe_color_lut_neutral_pixels(1, pixels) && !wpe_color_lut_neutral_pixels(65, pixels));
    wpe_free(identity);
    wpe_free(lut);
}

static void test_environment_grade_mix(void) {
    /* The scene's grade starts the mix; zones lay theirs over it by their weights. */
    WPE_ColorGradeMix mix = {0};
    wpe_color_grade_mix_add(&mix, 7, 0.5f, 1.0f);
    WPE_TEST_ASSERT_EQ_UINT(1, mix.count);
    WPE_TEST_ASSERT_NEAR(0.5, mix.weights[0], 1e-6);
    wpe_color_grade_mix_add(&mix, 9, 1.0f, 0.25f);
    WPE_TEST_ASSERT_EQ_UINT(2, mix.count);
    WPE_TEST_ASSERT_NEAR(0.375, mix.weights[0], 1e-6);
    WPE_TEST_ASSERT_NEAR(0.25, mix.weights[1], 1e-6);
    /* A zone without a table fades what is there toward neutral; the same table again adds to its weight. */
    wpe_color_grade_mix_add(&mix, WPE_ASSET_NONE, 1.0f, 0.5f);
    WPE_TEST_ASSERT_NEAR(0.1875, mix.weights[0], 1e-6);
    WPE_TEST_ASSERT_NEAR(0.125, mix.weights[1], 1e-6);
    wpe_color_grade_mix_add(&mix, 9, 1.0f, 0.5f);
    WPE_TEST_ASSERT_EQ_UINT(2, mix.count);
    WPE_TEST_ASSERT_NEAR(0.5625, mix.weights[1], 1e-6);
    /* A full weight replaces everything; weight 0 changes nothing. */
    wpe_color_grade_mix_add(&mix, 3, 1.0f, 1.0f);
    WPE_TEST_ASSERT_EQ_UINT(1, mix.count);
    WPE_TEST_ASSERT_EQ_UINT(3, mix.luts[0]);
    wpe_color_grade_mix_add(&mix, 4, 1.0f, 0.0f);
    WPE_TEST_ASSERT_EQ_UINT(1, mix.count);
    /* A full mix lets the smallest layer go. */
    WPE_ColorGradeMix full = {0};
    for (uint32_t i = 0; i < WPE_COLOR_GRADE_MAX_LAYERS + 1; ++i)
        wpe_color_grade_mix_add(&full, 100 + i, 1.0f, 0.1f);
    WPE_TEST_ASSERT_EQ_UINT(WPE_COLOR_GRADE_MAX_LAYERS, full.count);
    for (uint32_t i = 0; i < full.count; ++i)
        WPE_TEST_ASSERT(full.luts[i] != 100); /* The oldest has faded the most. */
}

static void test_environment_grader(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    const WPE_AssetHandle invert = add_lut(t.assets, "luts/invert", inverted);
    const WPE_AssetHandle all_red = add_lut(t.assets, "luts/red", red);
    const uint32_t square_texels[4 * 4] = {0};
    WPE_Texture* square = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 4, .height = 4, .texels = square_texels}, &square));
    WPE_AssetHandle wrong = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_add(t.assets, WPE_ASSET_IMAGE, "luts/square", square, &wrong));
    WPE_ColorGrader* grader = NULL;
    WPE_TEST_ASSERT_OK(wpe_color_grader_create(&grader));

    /* Nothing, or only neutral and broken tables: nothing to apply. */
    WPE_ColorGradeMix mix = {0};
    WPE_TEST_ASSERT(wpe_color_grader_update(grader, t.assets, &mix) == NULL);
    wpe_color_grade_mix_add(&mix, wrong, 1.0f, 1.0f);
    WPE_TEST_ASSERT(wpe_color_grader_update(grader, t.assets, &mix) == NULL);

    /* Half inverted, a quarter red: the tables' outputs blend by weight with the rest neutral. */
    mix = (WPE_ColorGradeMix){0};
    wpe_color_grade_mix_add(&mix, invert, 1.0f, 1.0f);
    wpe_color_grade_mix_add(&mix, all_red, 1.0f, 0.25f);
    wpe_color_grade_mix_add(&mix, WPE_ASSET_NONE, 1.0f,
                            1.0f / 3.0f); /* 0.5 invert, ~0.167 red, ~0.333 neutral */
    const WPE_ColorLut* lut = wpe_color_grader_update(grader, t.assets, &mix);
    WPE_TEST_ASSERT(lut != NULL);
    const WPE_Vec3 c = wpe_vec3(0.2f, 0.6f, 1.0f);
    const float wi = mix.weights[0], wr = mix.weights[1], wn = 1.0f - wi - wr;
    const WPE_Vec3 expected =
        wpe_vec3(wi * 0.8f + wr * 1.0f + wn * 0.2f, wi * 0.4f + wn * 0.6f, wi * 0.0f + wn * 1.0f);
    assert_color(expected, wpe_color_lut_sample(lut, c), 0.015);
    /* The same mix again gives the same table. */
    WPE_TEST_ASSERT(wpe_color_grader_update(grader, t.assets, &mix) == lut);

    /* The effect maps every pixel, mixed in by its strength. */
    WPE_Renderer* r = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 8, .height = 8}, &r));
    WPE_TEST_ASSERT_OK(
        wpe_renderer_begin_frame(r, &(WPE_ClearDesc){.clear_color = true,
                                                     .color = wpe_color_rgba8(51, 153, 255, 255),
                                                     .clear_depth = true,
                                                     .depth = 1}));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_PostChain* chain = NULL;
    WPE_TEST_ASSERT_OK(wpe_postfx_create(&chain));
    mix = (WPE_ColorGradeMix){0};
    wpe_color_grade_mix_add(&mix, invert, 1.0f, 1.0f);
    const WPE_ColorLutParams params = {.lut = wpe_color_grader_update(grader, t.assets, &mix),
                                       .strength = 0.5f};
    const WPE_PostEffect effect = wpe_postfx_color_lut(&params);
    WPE_TEST_ASSERT(effect.enabled);
    WPE_TEST_ASSERT_OK(
        wpe_postfx_apply(chain, r, &effect, 1, &(WPE_PostCamera){.near_z = 0.1f, .far_z = 10.0f}));
    const WPE_Color px = wpe_renderer_framebuffer(r)->color[0];
    WPE_TEST_ASSERT_NEAR(128, (px >> 16) & 0xFF, 2); /* 51 halfway to 204 */
    WPE_TEST_ASSERT_NEAR(128, (px >> 8) & 0xFF, 2);
    WPE_TEST_ASSERT_NEAR(128, px & 0xFF, 2);
    WPE_TEST_ASSERT_EQ_UINT(0xFFu, px >> 24);
    wpe_postfx_destroy(chain);
    wpe_renderer_destroy(r);

    /* Tables of released images go with them. */
    wpe_asset_release(t.assets, invert);
    wpe_asset_release(t.assets, all_red);
    wpe_asset_release(t.assets, wrong);
    mix = (WPE_ColorGradeMix){0};
    WPE_TEST_ASSERT(wpe_color_grader_update(grader, t.assets, &mix) == NULL);
    wpe_color_grader_destroy(grader);
    wpe_test_assets_destroy(&t);
}

/* ---- Heat haze ---------------------------------------------------------------------------------------- */

static void test_environment_heat_haze(void) {
    /* A flat color stays that color wherever the pixels come from; stripes get pushed around; no strength, or
     * everything nearer than where the haze starts, leaves the image alone. */
    enum { W = 32, H = 32 };
    WPE_Renderer* r = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = W, .height = H}, &r));
    WPE_PostChain* chain = NULL;
    WPE_TEST_ASSERT_OK(wpe_postfx_create(&chain));
    const WPE_PostCamera camera = {.near_z = 0.1f, .far_z = 100.0f};
    WPE_TEST_ASSERT_OK(
        wpe_renderer_begin_frame(r, &(WPE_ClearDesc){.clear_color = true,
                                                     .color = wpe_color_rgba8(200, 120, 40, 255),
                                                     .clear_depth = true,
                                                     .depth = 1}));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_HeatHazeParams haze = wpe_heat_haze_default();
    haze.strength_pixels = 4.0f;
    haze.time = 1.3f;
    WPE_PostEffect effect = wpe_postfx_heat_haze(&haze);
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    for (uint32_t i = 0; i < W * H; ++i)
        WPE_TEST_ASSERT_EQ_UINT(wpe_color_rgba8(200, 120, 40, 255), wpe_renderer_framebuffer(r)->color[i]);

    /* Vertical stripes, 2 pixels wide. */
    WPE_Color stripes[W * H];
    WPE_Framebuffer* fb = wpe_renderer_framebuffer_for_write(r);
    for (uint32_t i = 0; i < W * H; ++i)
        fb->color[i] = stripes[i] = (i % W) / 2 % 2 ? 0xFFFFFFFFu : 0xFF000000u;
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    uint32_t changed = 0;
    for (uint32_t i = 0; i < W * H; ++i)
        changed += wpe_renderer_framebuffer(r)->color[i] != stripes[i];
    WPE_TEST_ASSERT_MSG(changed > W * H / 4, "only %u pixels shimmered", changed);
    /* Later, the ripples have risen: a different picture. */
    WPE_Color first[W * H];
    memcpy(first, wpe_renderer_framebuffer(r)->color, sizeof first);
    fb = wpe_renderer_framebuffer_for_write(r);
    memcpy(fb->color, stripes, sizeof stripes);
    haze.time = 2.0f;
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    WPE_TEST_ASSERT(memcmp(first, wpe_renderer_framebuffer(r)->color, sizeof first) != 0);
    /* The whole frame is at the far plane (depth 1): starting beyond it, nothing moves. */
    haze.start = 200.0f;
    haze.distance = 10.0f;
    fb = wpe_renderer_framebuffer_for_write(r);
    memcpy(fb->color, stripes, sizeof stripes);
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    WPE_TEST_ASSERT(memcmp(stripes, wpe_renderer_framebuffer(r)->color, sizeof stripes) == 0);
    /* A configured one takes its parameters by name and runs on its clock. */
    WPE_PostFxConfig config = wpe_postfx_config_default(WPE_POSTFX_HEAT_HAZE);
    WPE_TEST_ASSERT_EQ_STR("heat_haze", wpe_postfx_kind_name(config.kind));
    wpe_postfx_advance(&config, 1, 0.25f);
    WPE_TEST_ASSERT_NEAR(0.25, config.heat_haze.time, 1e-6);
    WPE_TEST_ASSERT(wpe_postfx_from_config(&config).pass != NULL);
    wpe_postfx_destroy(chain);
    wpe_renderer_destroy(r);
}

/* ---- Zones -------------------------------------------------------------------------------------------- */

static void test_environment_zone_weight(void) {
    /* 1 inside, a smooth fade over `blend` meters outside, measured in the world under a scaled transform. */
    WPE_EnvZone box = wpe_env_zone_default();
    box.size = wpe_vec3(4, 4, 4);
    box.blend = 2.0f;
    const WPE_Mat4 identity = wpe_mat4_identity();
    WPE_TEST_ASSERT_NEAR(1.0, wpe_env_zone_weight(&box, &identity, wpe_vec3(1.9f, 0, 0)), 0);
    WPE_TEST_ASSERT_NEAR(0.5, wpe_env_zone_weight(&box, &identity, wpe_vec3(3, 0, 0)), 1e-5);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_env_zone_weight(&box, &identity, wpe_vec3(4, 0, 0)), 0);
    WPE_TEST_ASSERT(wpe_env_zone_weight(&box, &identity, wpe_vec3(2.5f, 0, 0)) > 0.8f);
    const WPE_Mat4 scaled = wpe_mat4_from_trs(wpe_vec3(10, 0, 0), wpe_quat_identity(), wpe_vec3(2, 1, 1));
    WPE_TEST_ASSERT_NEAR(1.0, wpe_env_zone_weight(&box, &scaled, wpe_vec3(13.9f, 0, 0)), 0);
    WPE_TEST_ASSERT_NEAR(0.5, wpe_env_zone_weight(&box, &scaled, wpe_vec3(15, 0, 0)), 1e-5);
    WPE_TEST_ASSERT_NEAR(0.5, wpe_env_zone_weight(&box, &scaled, wpe_vec3(10, 3, 0)), 1e-5);
    box.blend = 0.0f; /* A hard edge. */
    WPE_TEST_ASSERT_NEAR(0.0, wpe_env_zone_weight(&box, &identity, wpe_vec3(2.01f, 0, 0)), 0);
    WPE_EnvZone ball = wpe_env_zone_default();
    ball.shape = WPE_ENV_ZONE_SPHERE;
    ball.radius = 2.0f;
    ball.blend = 2.0f;
    WPE_TEST_ASSERT_NEAR(1.0, wpe_env_zone_weight(&ball, &identity, wpe_vec3(1, 1, 1)), 0);
    WPE_TEST_ASSERT_NEAR(0.5, wpe_env_zone_weight(&ball, &identity, wpe_vec3(0, 0, -3)), 1e-5);
}

static WPE_EnvZone* spawn_zone(WPE_Ecs* ecs, WPE_Vec3 position, const WPE_EnvZone* zone, WPE_Entity* out) {
    const WPE_Entity e = wpe_ecs_spawn(ecs);
    WPE_Transform transform = wpe_transform_identity();
    transform.position = position;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_TRANSFORM, &transform, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_ENV_ZONE, zone, NULL));
    if (out) *out = e;
    return wpe_ecs_get_component(ecs, e, WPE_COMP_ENV_ZONE);
}

static void test_environment_zones_blend(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = NULL;
    WPE_TEST_ASSERT_OK(wpe_ecs_create(&ecs));
    WPE_TEST_ASSERT_OK(wpe_scene_register_components(ecs));
    WPE_TEST_ASSERT_OK(wpe_graphics_register_components(ecs, t.assets));
    const WPE_AssetHandle invert = add_lut(t.assets, "luts/invert", inverted);

    /* The blue zone is made first but has the higher priority, so it goes on top of the red one. */
    WPE_EnvZone blue = wpe_env_zone_default();
    blue.priority = 1;
    blue.blend = 4.0f;
    blue.ambient_enabled = true;
    blue.ambient = wpe_vec3(0, 0, 1);
    blue.grade_enabled = true;
    blue.grade_lut = invert;
    blue.grade_strength = 1.0f;
    WPE_Entity blue_entity;
    spawn_zone(ecs, wpe_vec3(12, 0, 0), &blue, &blue_entity); /* Its edge at x = 7: 2 m away from x = 5. */
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_asset_ref_count(t.assets, invert)); /* The zone holds its own. */
    WPE_EnvZone red = wpe_env_zone_default();
    red.ambient_enabled = true;
    red.ambient = wpe_vec3(1, 0, 0);
    red.fog_enabled = true;
    red.fog_mode = WPE_FOG_LINEAR;
    red.fog_start = 10.0f;
    red.fog_end = 20.0f;
    red.height_fog_enabled = true;
    red.height_fog =
        (WPE_HeightFog){.density = 0.4f, .height = 2.0f, .falloff = 1.0f, .color = wpe_vec3(1, 1, 1)};
    red.sun_enabled = true;
    red.sun_tint = wpe_vec3(1, 0.5f, 0.5f);
    red.wind_enabled = true;
    red.wind_strength = 2.0f;
    red.clouds_enabled = true;
    red.clouds.coverage = 0.8f;
    red.clouds.speed = 20.0f;
    red.clouds.shade = wpe_vec3(0, 0, 0);
    red.heat_haze_enabled = true;
    red.heat_haze.strength_pixels = 3.0f;
    red.heat_haze.size_pixels = 20.0f;
    spawn_zone(ecs, wpe_vec3(0, 0, 0), &red, NULL);
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));

    const WPE_SceneRenderSettings base = wpe_scene_render_settings_default();
    WPE_SceneRenderSettings render = base;
    WPE_Vec3 clear = wpe_vec3(0, 0, 0);
    WPE_ColorGradeMix grade = {0};
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_env_zones_blend(ecs, wpe_vec3(5, 0, 0), &render, &clear, &grade, NULL));
    WPE_TEST_ASSERT_NEAR(
        0.5, ((const WPE_EnvZone*)wpe_ecs_get_component(ecs, blue_entity, WPE_COMP_ENV_ZONE))->weight, 1e-5);
    /* Inside the red zone (its edge at x = 5), halfway into the blue one's blend. */
    assert_color(wpe_vec3(0.5f, 0, 0.5f), render.ambient, 1e-5);
    /* Fog from none takes the zone's look at full weight; height fog likewise; the sun's tint and the wind.
     */
    WPE_TEST_ASSERT_EQ_INT(WPE_FOG_LINEAR, render.fog.mode);
    WPE_TEST_ASSERT_NEAR(10.0, render.fog.start, 1e-5);
    WPE_TEST_ASSERT_NEAR(0.4, render.fog.height.density, 1e-6);
    WPE_TEST_ASSERT(render.sun_tinted);
    assert_color(wpe_vec3(1, 0.5f, 0.5f), render.sun_tint, 1e-6);
    WPE_TEST_ASSERT_NEAR(2.0, render.wind.strength, 1e-6);
    /* Clouds: the zone's coverage, speed and colors; height and scale stay the scene's. */
    WPE_TEST_ASSERT_NEAR(0.8, render.sky.clouds.coverage, 1e-6);
    WPE_TEST_ASSERT_NEAR(20.0, render.sky.clouds.speed, 1e-5);
    assert_color(wpe_vec3(0, 0, 0), render.sky.clouds.shade, 1e-6);
    WPE_TEST_ASSERT(render.sky.clouds.height == base.sky.clouds.height &&
                    render.sky.clouds.scale == base.sky.clouds.scale);
    WPE_TEST_ASSERT_EQ_UINT(1, grade.count);
    WPE_TEST_ASSERT_NEAR(0.5, grade.weights[0], 1e-5);

    /* Halfway into the red zone's blend: fog from none comes in from twice as far, mist at half density. */
    render = base;
    grade = (WPE_ColorGradeMix){0};
    WPE_HeatHazeParams haze = {.time = 7.0f};
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_env_zones_blend(ecs, wpe_vec3(-6, 0, 0), &render, &clear, &grade, &haze));
    WPE_TEST_ASSERT_NEAR(0.4, render.sky.clouds.coverage, 1e-5); /* Half the way from none. */
    WPE_TEST_ASSERT_NEAR(1.5, haze.strength_pixels, 1e-5);       /* Fading in, with the zone's ripples... */
    WPE_TEST_ASSERT_NEAR(20.0, haze.size_pixels, 0);
    WPE_TEST_ASSERT_NEAR(7.0, haze.time, 0); /* ...on the clock it was given. */
    WPE_TEST_ASSERT_NEAR(20.0, render.fog.start, 1e-4);
    WPE_TEST_ASSERT_NEAR(40.0, render.fog.end, 1e-4);
    WPE_TEST_ASSERT_NEAR(0.2, render.fog.height.density, 1e-6);
    assert_color(wpe_vec3(0.625f, 0.13f, 0.15f), render.ambient, 1e-2);
    WPE_TEST_ASSERT_EQ_UINT(0, grade.count);

    /* Far from both: nothing changes. A zone at strength 0 doesn't show even inside. */
    render = base;
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_env_zones_blend(ecs, wpe_vec3(-50, 0, 0), &render, &clear, &grade, NULL));
    WPE_TEST_ASSERT(!render.sun_tinted && render.fog.mode == base.fog.mode);
    WPE_EnvZone* live_blue = wpe_ecs_get_component(ecs, blue_entity, WPE_COMP_ENV_ZONE);
    live_blue->strength = 0.0f;
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_env_zones_blend(ecs, wpe_vec3(12, 0, 0), &render, &clear, &grade, NULL));
    WPE_TEST_ASSERT_NEAR(0.0, live_blue->weight, 0);

    /* Removing the zone gives its table back. */
    WPE_TEST_ASSERT_OK(wpe_ecs_remove_component(ecs, blue_entity, WPE_COMP_ENV_ZONE));
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_ref_count(t.assets, invert));
    wpe_asset_release(t.assets, invert);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

WPE_TEST_MAIN(WPE_TEST_CASE(test_environment_lut_reading), WPE_TEST_CASE(test_environment_grade_mix),
              WPE_TEST_CASE(test_environment_grader), WPE_TEST_CASE(test_environment_heat_haze),
              WPE_TEST_CASE(test_environment_zone_weight), WPE_TEST_CASE(test_environment_zones_blend))
