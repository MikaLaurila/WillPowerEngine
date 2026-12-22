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

/* ---- Speed lines -------------------------------------------------------------------------------------- */

static void test_environment_glitch(void) {
    /* Over a picture of white columns on black: whole at strength 0 and in calm moments, broken otherwise,
     * the same for the same moment, a new one each step, only inside the part it is kept to, colors parting.
     */
    enum { W = 128, H = 72 };
    WPE_Renderer* r = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = W, .height = H}, &r));
    WPE_PostChain* chain = NULL;
    WPE_TEST_ASSERT_OK(wpe_postfx_create(&chain));
    const WPE_PostCamera camera = {.near_z = 0.1f, .far_z = 100.0f};
    static WPE_Color picture[W * H], shots[7][W * H];
    for (uint32_t i = 0; i < W * H; ++i)
        picture[i] = (i % W) / 8 % 4 == 0 ? 0xFFFFFFFFu : 0xFF000000u;
    uint32_t white = 0;
    for (uint32_t i = 0; i < W * H; ++i)
        white += picture[i] == 0xFFFFFFFFu;
    WPE_PostFxConfig config = wpe_postfx_config_default(WPE_POSTFX_GLITCH);
    WPE_TEST_ASSERT_EQ_STR("glitch", wpe_postfx_kind_name(config.kind));
    config.glitch.strength = 1.0f;
    config.glitch.calm = 0.0f;
    /* 0: broken, 1: later in the same step, 2: the next step, 3: the right half only, 4: strength 0, 5:
     * always calm, 6: strips and blocks sliding without the colors parting. */
    for (int run = 0; run < 7; ++run) {
        if (run == 1) wpe_postfx_advance(&config, 1, 0.03f); /* (0.42 of a step) */
        if (run == 2) wpe_postfx_advance(&config, 1, 0.05f);
        if (run == 3) config.glitch.left = 0.5f;
        if (run == 4) config.glitch.strength = 0.0f;
        if (run == 5) {
            config.glitch.strength = 1.0f;
            config.glitch.calm = 1.0f;
        }
        if (run == 6) {
            config.glitch = wpe_glitch_default();
            config.glitch.calm = config.glitch.split_pixels = 0.0f;
            config.glitch.blocks = 0;
        }
        const WPE_PostEffect effect = wpe_postfx_from_config(&config);
        WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(
            r, &(WPE_ClearDesc){.clear_color = true, .color = 0xFF000000u, .clear_depth = true, .depth = 1}));
        WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
        memcpy(wpe_renderer_framebuffer_for_write(r)->color, picture, sizeof picture);
        WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
        memcpy(shots[run], wpe_renderer_framebuffer(r)->color, sizeof picture);
    }
    uint32_t broken = 0, tinted = 0, left = 0, right = 0, slid = 0, slid_white = 0;
    for (uint32_t i = 0; i < W * H; ++i) {
        const WPE_Color c = shots[0][i];
        broken += c != picture[i];
        tinted += c != 0xFFFFFFFFu && c != 0xFF000000u;
        if (shots[3][i] != picture[i]) ++*(i % W < W / 2 ? &left : &right);
        slid += shots[6][i] != picture[i];
        slid_white += shots[6][i] == 0xFFFFFFFFu;
        WPE_TEST_ASSERT_EQ_UINT(0xFFu, c >> 24);
    }
    WPE_TEST_ASSERT_MSG(broken > W * H / 10 && tinted > 100, "%u broken, %u tinted", broken, tinted);
    WPE_TEST_ASSERT(memcmp(shots[0], shots[1], sizeof picture) == 0);
    WPE_TEST_ASSERT(memcmp(shots[0], shots[2], sizeof picture) != 0);
    WPE_TEST_ASSERT(left == 0 && right > 100);
    WPE_TEST_ASSERT(memcmp(picture, shots[4], sizeof picture) == 0);
    WPE_TEST_ASSERT(memcmp(picture, shots[5], sizeof picture) == 0);
    WPE_TEST_ASSERT(slid > 100);
    WPE_TEST_ASSERT_EQ_UINT(white, slid_white); /* Rows only slide round: nothing is lost. */

    /* Its clock wraps, and any setting is safe. */
    config.glitch.phase = 4095.9f;
    wpe_postfx_advance(&config, 1, 0.05f);
    WPE_TEST_ASSERT(config.glitch.phase >= 0.0f && config.glitch.phase < 1.0f);
    uint32_t count = 0;
    const WPE_PostFxParam* params = wpe_postfx_params(WPE_POSTFX_GLITCH, &count);
    WPE_TEST_ASSERT_EQ_UINT(13, count);
    for (int high = 0; high < 2; ++high) {
        for (uint32_t k = 0; k < count; ++k)
            wpe_postfx_param_set(&config, &params[k], high ? params[k].max : params[k].min);
        config.glitch.calm = config.glitch.left = config.glitch.top = 0.0f;
        config.glitch.strength = 1.0f;
        const WPE_PostEffect effect = wpe_postfx_from_config(&config);
        WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    }
    wpe_postfx_destroy(chain);
    wpe_renderer_destroy(r);
}

static void test_environment_speed_lines(void) {
    /* Streaks over a black frame around the edges: the middle stays clear, both sides get some, the lines are
     * wedges (thicker further out), and nothing is drawn outside the part of the screen they are kept to. */
    enum { W = 128, H = 72 };
    WPE_Renderer* r = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = W, .height = H}, &r));
    WPE_PostChain* chain = NULL;
    WPE_TEST_ASSERT_OK(wpe_postfx_create(&chain));
    const WPE_PostCamera camera = {.near_z = 0.1f, .far_z = 100.0f};
    const WPE_Color black = wpe_color_rgba8(0, 0, 0, 255);
    const WPE_ClearDesc clear = {.clear_color = true, .color = black, .clear_depth = true, .depth = 1};
    WPE_PostFxConfig config = wpe_postfx_config_default(WPE_POSTFX_SPEED_LINES);
    WPE_TEST_ASSERT_EQ_STR("speed_lines", wpe_postfx_kind_name(config.kind));
    config.speed_lines.strength = 1.0f;
    static WPE_Color first[W * H];
    /* 0: whole screen, 1: the same moment again, 2: later, 3: only the bottom half, 4: strength 0. */
    for (int run = 0; run < 5; ++run) {
        if (run == 2) {
            wpe_postfx_advance(&config, 1, 0.1f);
            WPE_TEST_ASSERT_NEAR(0.3, config.speed_lines.phase, 1e-5); /* (3 passes a second) */
        }
        if (run == 3) {
            config.speed_lines.top = 0.5f;
            config.speed_lines.center_y = 0.75f;
        }
        if (run == 4) config.speed_lines.strength = 0.0f;
        const WPE_PostEffect effect = wpe_postfx_from_config(&config);
        WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(r, &clear));
        WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
        WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
        const WPE_Color* color = wpe_renderer_framebuffer(r)->color;
        uint32_t left = 0, right = 0, inside = 0, upper = 0, changed = 0;
        for (uint32_t y = 0; y < H; ++y) {
            for (uint32_t x = 0; x < W; ++x) {
                const bool lit = color[y * W + x] != black;
                const float ex = ((float)x + 0.5f - W * 0.5f) / (W * 0.5f);
                const float ey = ((float)y + 0.5f - H * 0.5f) / (H * 0.5f);
                if (lit && ex * ex + ey * ey < 0.6f * 0.6f) ++inside;
                if (lit && x < W / 2) ++left;
                if (lit && x >= W / 2) ++right;
                if (lit && y < H / 2) ++upper;
                if (run > 0 && color[y * W + x] != first[y * W + x]) ++changed;
                if (run == 0) first[y * W + x] = color[y * W + x];
            }
        }
        if (run < 3) {
            WPE_TEST_ASSERT_EQ_UINT(0, inside);
            WPE_TEST_ASSERT_MSG(left > 60 && right > 60 && left + right < W * H / 3, "%u left, %u right",
                                left, right);
        }
        if (run == 1) WPE_TEST_ASSERT_EQ_UINT(0, changed);
        if (run == 2) WPE_TEST_ASSERT(changed > 100);
        if (run == 3) WPE_TEST_ASSERT(upper == 0 && left > 20 && right > 20);
        if (run == 4) WPE_TEST_ASSERT_EQ_UINT(0, left + right);
    }

    /* Its clock wraps at a whole number of passes, and any setting is safe. */
    config.speed_lines.phase = 4095.9f;
    wpe_postfx_advance(&config, 1, 0.1f);
    WPE_TEST_ASSERT(config.speed_lines.phase >= 0.0f && config.speed_lines.phase < 1.0f);
    uint32_t count = 0;
    const WPE_PostFxParam* params = wpe_postfx_params(WPE_POSTFX_SPEED_LINES, &count);
    WPE_TEST_ASSERT_EQ_UINT(16, count);
    for (int high = 0; high < 2; ++high) {
        for (uint32_t k = 0; k < count; ++k)
            wpe_postfx_param_set(&config, &params[k], high ? params[k].max : params[k].min);
        const WPE_PostEffect effect = wpe_postfx_from_config(&config);
        WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    }
    wpe_postfx_destroy(chain);
    wpe_renderer_destroy(r);
}

/* ---- Sun rays ----------------------------------------------------------------------------------------- */

static uint32_t wpe__red(WPE_Color c) {
    return (c >> 16) & 0xFFu;
}

static void test_environment_sun_rays(void) {
    /* Beams of light fan out from the point over a black frame: lit and dark slots around it, brighter near
     * it, nothing beyond their length; a near wall in the way shadows the beams behind it. */
    enum { W = 64, H = 64 };
    WPE_Renderer* r = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = W, .height = H}, &r));
    WPE_PostChain* chain = NULL;
    WPE_TEST_ASSERT_OK(wpe_postfx_create(&chain));
    const WPE_PostCamera camera = {.near_z = 0.1f, .far_z = 100.0f};
    const WPE_ClearDesc black = {
        .clear_color = true, .color = wpe_color_rgba8(0, 0, 0, 255), .clear_depth = true, .depth = 1};
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(r, &black));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_SunRaysParams rays = wpe_sun_rays_default();
    rays.strength = 0.0f;
    rays.glow = 0.0f;
    WPE_PostEffect effect = wpe_postfx_sun_rays(&rays);
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    for (uint32_t i = 0; i < W * H; ++i)
        WPE_TEST_ASSERT_EQ_UINT(wpe_color_rgba8(0, 0, 0, 255), wpe_renderer_framebuffer(r)->color[i]);

    rays.strength = 2.0f;
    rays.color_r = rays.color_g = rays.color_b = 1.0f;
    rays.beams = 8;
    rays.beam_width = 0.5f;
    rays.shimmer = 0.0f;
    rays.length = 0.45f;
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    const WPE_Color* lit = wpe_renderer_framebuffer(r)->color;
    /* Around a circle of radius 12 pixels: some lit, some dark. */
    uint32_t bright = 0, dark = 0, best = 0;
    float best_angle = 0.0f;
    for (int k = 0; k < 64; ++k) {
        const float a = 6.2831853f * (float)k / 64.0f;
        const int x = 32 + (int)lroundf(12.0f * cosf(a)), y = 32 + (int)lroundf(12.0f * sinf(a));
        const uint32_t v = wpe__red(lit[y * W + x]);
        bright += v > 40;
        dark += v == 0;
        if (v > best) best = v, best_angle = a;
    }
    WPE_TEST_ASSERT_MSG(bright >= 8 && dark >= 8, "%u lit and %u dark around the point", bright, dark);
    /* Along the brightest beam: dimmer further out, and dark past the longest beam (0.45 of 64 pixels). */
    const int nx = 32 + (int)lroundf(6.0f * cosf(best_angle)),
              ny = 32 + (int)lroundf(6.0f * sinf(best_angle));
    const int fx = 32 + (int)lroundf(20.0f * cosf(best_angle)),
              fy = 32 + (int)lroundf(20.0f * sinf(best_angle));
    WPE_TEST_ASSERT(wpe__red(lit[ny * W + nx]) > wpe__red(lit[fy * W + fx]));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe__red(lit[2 * W + 2]));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe__red(lit[(H - 2) * W + W - 2]));
    WPE_Color open[W * H];
    memcpy(open, lit, sizeof open);

    /* A near wall (depth 0) in columns 36..39: beams right behind it go dark (fading further out), those left
     * of it stay. */
    rays.occlusion = 1.0f;
    rays.occlusion_distance = 5.0f;
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(r, &black));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_Framebuffer* fb = wpe_renderer_framebuffer_for_write(r);
    for (uint32_t y = 0; y < H; ++y)
        for (uint32_t x = 36; x < 40; ++x)
            fb->depth[y * W + x] = 0.0f;
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    uint32_t left_open = 0, left_shadowed = 0, right_open = 0, right_shadowed = 0;
    for (uint32_t y = 0; y < H; ++y) {
        for (uint32_t x = 0; x < W; ++x) {
            const uint32_t before = wpe__red(open[y * W + x]), after = wpe__red(lit[y * W + x]);
            if (x < 32) left_open += before, left_shadowed += after;
            if (x >= 40 && x < 44) right_open += before, right_shadowed += after;
        }
    }
    WPE_TEST_ASSERT_EQ_UINT(left_open, left_shadowed);
    WPE_TEST_ASSERT_MSG(right_open > 0 && right_shadowed < right_open / 3, "behind the wall %u -> %u",
                        right_open, right_shadowed);
    /* Far behind it the shadow has faded: more light than right behind it, by share. */
    uint32_t far_open = 0, far_shadowed = 0;
    for (uint32_t y = 0; y < H; ++y) {
        for (uint32_t x = 56; x < W; ++x)
            far_open += wpe__red(open[y * W + x]), far_shadowed += wpe__red(lit[y * W + x]);
    }
    WPE_TEST_ASSERT((uint64_t)far_shadowed * right_open > (uint64_t)right_shadowed * far_open);

    /* A configured one takes its parameters by name and shimmers on its clock. */
    WPE_PostFxConfig config = wpe_postfx_config_default(WPE_POSTFX_SUN_RAYS);
    WPE_TEST_ASSERT_EQ_STR("sun_rays", wpe_postfx_kind_name(config.kind));
    uint32_t count = 0;
    const WPE_PostFxParam* params = wpe_postfx_params(WPE_POSTFX_SUN_RAYS, &count);
    WPE_TEST_ASSERT(params != NULL && count == 17);
    wpe_postfx_advance(&config, 1, 0.5f);
    WPE_TEST_ASSERT_NEAR(0.5, config.sun_rays.time, 1e-6);
    WPE_TEST_ASSERT(wpe_postfx_from_config(&config).pass != NULL);
    wpe_postfx_destroy(chain);
    wpe_renderer_destroy(r);
}

static uint32_t wpe__flare_sum(const WPE_Color* c, int x, int y, int w) {
    const WPE_Color v = c[y * w + x];
    return ((v >> 16) & 0xFFu) + ((v >> 8) & 0xFFu) + (v & 0xFFu);
}

static void test_environment_lens_flare(void) {
    /* The sun at (16, 24) of a black 64 x 64 frame showing sky (depth 1): a glow on it, a streak through it
     * sideways, ghosts along the line through the middle; nothing without a sun, behind something or far off
     * the screen. */
    enum { W = 64, H = 64 };
    WPE_Renderer* r = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = W, .height = H}, &r));
    WPE_PostChain* chain = NULL;
    WPE_TEST_ASSERT_OK(wpe_postfx_create(&chain));
    WPE_PostCamera camera = {
        .near_z = 0.1f, .far_z = 100.0f, .has_sun = true, .sun_x = 0.25f, .sun_y = 0.375f};
    const WPE_ClearDesc black = {
        .clear_color = true, .color = wpe_color_rgba8(0, 0, 0, 255), .clear_depth = true, .depth = 1};
    WPE_LensFlareParams flare = wpe_lens_flare_default();
    flare.color_r = flare.color_g = flare.color_b = 1.0f;
    flare.wash = 0.0f;
    const WPE_PostEffect effect = wpe_postfx_lens_flare(&flare);
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(r, &black));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    const WPE_Color* c = wpe_renderer_framebuffer(r)->color;
    WPE_TEST_ASSERT(wpe__flare_sum(c, 16, 24, W) > 600);
    /* The streak: 12 pixels to the side brighter than 12 above. */
    WPE_TEST_ASSERT_MSG(wpe__flare_sum(c, 28, 24, W) > wpe__flare_sum(c, 16, 12, W) + 20, "side %u, above %u",
                        wpe__flare_sum(c, 28, 24, W), wpe__flare_sum(c, 16, 12, W));
    /* A ghost past the middle (t = 1.32 along sun -> middle: a ring of 6 pixels at (37.1, 34.6)), brighter on
     * its rim than off the line. */
    uint32_t rim = 0;
    for (int k = 0; k < 6; ++k) {
        const float a = 6.2831853f * (float)k / 6.0f + 0.5f;
        rim = fmaxf(rim, wpe__flare_sum(c, (int)lroundf(37.1f + 5.5f * cosf(a)),
                                        (int)lroundf(34.6f + 5.5f * sinf(a)), W));
    }
    WPE_TEST_ASSERT_MSG(rim > wpe__flare_sum(c, 37, 56, W) + 10, "rim %u", rim);
    /* Far from it all, the corner stays black. */
    WPE_TEST_ASSERT_EQ_UINT(0, wpe__flare_sum(c, W - 1, 0, W));

    /* The wash lightens the whole screen when looking at the sun. */
    flare.wash = 0.5f;
    camera.sun_x = camera.sun_y = 0.5f;
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(r, &black));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    WPE_TEST_ASSERT(wpe__flare_sum(c, W - 1, 0, W) > 3 * 100);
    flare.wash = 0.0f;

    /* Hidden: everything near (depth 0.5), no sun, or far off the screen: untouched. */
    const WPE_ClearDesc near = {
        .clear_color = true, .color = wpe_color_rgba8(0, 0, 0, 255), .clear_depth = true, .depth = 0.5f};
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(r, &near));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    for (uint32_t i = 0; i < W * H; ++i)
        WPE_TEST_ASSERT_EQ_UINT(wpe_color_rgba8(0, 0, 0, 255), c[i]);
    camera.has_sun = false;
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(r, &black));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(r));
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    for (uint32_t i = 0; i < W * H; ++i)
        WPE_TEST_ASSERT_EQ_UINT(wpe_color_rgba8(0, 0, 0, 255), c[i]);
    camera.has_sun = true;
    camera.sun_x = -1.0f;
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    for (uint32_t i = 0; i < W * H; ++i)
        WPE_TEST_ASSERT_EQ_UINT(wpe_color_rgba8(0, 0, 0, 255), c[i]);
    /* Not following the sun: at its own point. */
    flare.follow_sun = 0;
    flare.center_x = 0.75f;
    flare.center_y = 0.5f;
    WPE_TEST_ASSERT_OK(wpe_postfx_apply(chain, r, &effect, 1, &camera));
    WPE_TEST_ASSERT(wpe__flare_sum(c, 48, 32, W) > 600);

    WPE_PostFxConfig config = wpe_postfx_config_default(WPE_POSTFX_LENS_FLARE);
    WPE_TEST_ASSERT_EQ_STR("lens_flare", wpe_postfx_kind_name(config.kind));
    uint32_t count = 0;
    WPE_TEST_ASSERT(wpe_postfx_params(WPE_POSTFX_LENS_FLARE, &count) != NULL && count == 17);
    WPE_TEST_ASSERT(wpe_postfx_from_config(&config).prepare != NULL);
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
              WPE_TEST_CASE(test_environment_speed_lines), WPE_TEST_CASE(test_environment_glitch),
              WPE_TEST_CASE(test_environment_sun_rays), WPE_TEST_CASE(test_environment_lens_flare),
              WPE_TEST_CASE(test_environment_zone_weight), WPE_TEST_CASE(test_environment_zones_blend))
