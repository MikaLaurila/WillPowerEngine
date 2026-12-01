/**
 * @file color_grade.h
 * @brief Color grading with lookup tables (LUTs): every color of the finished frame is replaced by what a
 *        table maps it to, so a grade made in any image editor (curves, hue shifts, split toning) gives a
 *        scene its mood.
 *
 * A LUT image is a strip of N squares of N x N pixels (width N * N, height N, N from 2 to 64): square b
 * holds the colors with blue b / (N - 1); within a square red grows to the right and green downward. A
 * neutral LUT (wpe_color_lut_neutral_pixels) maps every color to itself: put it next to a screenshot of the
 * game, grade both together in an image editor, and cut the strip out again.
 *
 * WPE_ColorGrader mixes several LUTs (the scene's grade and the environment zones around the camera) into
 * one table, which wpe_postfx_color_lut() applies in a single pass.
 *
 * - Dependencies: graphics (postfx), assets, renderer
 * - Thread affinity: grader on its owner's thread; the pass runs on worker threads
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_GRAPHICS_COLOR_GRADE_H
#define WPE_GRAPHICS_COLOR_GRADE_H

#include <stdint.h>

#include "assets/asset_manager.h"
#include "graphics/postfx.h"
#include "renderer/texture.h"

/** Every LUT is resampled to this many steps per channel. */
#define WPE_COLOR_LUT_SIZE 32u
/** The largest LUT image side (N) accepted: 64 (a 4096 x 64 strip). */
#define WPE_COLOR_LUT_MAX_SOURCE 64u
/** LUTs a mix can hold (besides the neutral one). */
#define WPE_COLOR_GRADE_MAX_LAYERS 8u

/** A lookup table: rgb bytes at ((b * SIZE + g) * SIZE + r) * 3. */
typedef struct WPE_ColorLut {
    uint8_t rgb[WPE_COLOR_LUT_SIZE * WPE_COLOR_LUT_SIZE * WPE_COLOR_LUT_SIZE * 3];
} WPE_ColorLut;

/** Fills `lut` with the neutral table (every color maps to itself). @thread_safety Any thread */
void wpe_color_lut_identity(WPE_ColorLut* lut);

/**
 * Reads a LUT image (the strip layout above) into `out_lut`, resampling it to WPE_COLOR_LUT_SIZE.
 * @return false (and `out_lut` untouched) when the texture is NULL or not N * N by N with N in 2..64.
 * @thread_safety Any thread
 */
bool wpe_color_lut_from_texture(const WPE_Texture* texture, WPE_ColorLut* out_lut);

/**
 * Writes the neutral LUT image of side `size` (2..64) into `out_pixels`, size * size * size texels
 * (0xAARRGGBB rows of size * size, opaque).
 * @return false for a size out of range. @thread_safety Any thread
 */
bool wpe_color_lut_neutral_pixels(uint32_t size, uint32_t* out_pixels);

/** @return The color `lut` maps an sRGB color (0..1 channels) to, interpolated between its entries.
 * @thread_safety Any thread */
WPE_Vec3 wpe_color_lut_sample(const WPE_ColorLut* lut, WPE_Vec3 color);

/**
 * A mix of LUTs: each image asset `luts[i]` by `weights[i]`, the neutral table by what the weights leave
 * (1 - their sum). Build it with wpe_color_grade_mix_add().
 */
typedef struct WPE_ColorGradeMix {
    uint32_t count;
    WPE_AssetHandle luts[WPE_COLOR_GRADE_MAX_LAYERS];
    float weights[WPE_COLOR_GRADE_MAX_LAYERS];
} WPE_ColorGradeMix;

/**
 * Lays a grade over the mix: the result becomes the mix so far blended `weight` (0..1) of the way toward
 * `lut` applied by `strength` (0..1; the rest neutral). A mix starting empty and taking the scene's grade
 * with weight 1 holds that grade; zones go on top by their blend weights. WPE_ASSET_NONE lays the neutral
 * table on (a zone without a grade fades the scene's grade out). When the mix is full, the layer with the
 * smallest weight is folded into the neutral table.
 * @thread_safety Any thread
 */
void wpe_color_grade_mix_add(WPE_ColorGradeMix* mix, WPE_AssetHandle lut, float strength, float weight);

typedef struct WPE_ColorGrader WPE_ColorGrader;

/** @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_OUT_OF_MEMORY. @thread_safety Any
 * thread */
[[nodiscard]] WPE_Result wpe_color_grader_create(WPE_ColorGrader** out_grader);

/** Destroys a grader; NULL is a no-op. @thread_safety Owning thread */
void wpe_color_grader_destroy(WPE_ColorGrader* grader);

/**
 * Bakes `mix` into one table. Each LUT image is read once and kept while later mixes use it; the table is
 * baked again only when the mix changes. An image of the wrong shape is reported once and counts as
 * neutral.
 * @return The table (valid until the next update or destroy), or NULL when the mix is neutral (nothing to
 *         apply) or memory ran out.
 * @thread_safety Owning thread
 */
const WPE_ColorLut* wpe_color_grader_update(WPE_ColorGrader* grader, const WPE_AssetManager* assets,
                                            const WPE_ColorGradeMix* mix);

typedef struct WPE_ColorLutParams {
    const WPE_ColorLut* lut; /* Required; borrowed for the duration of wpe_postfx_apply(). */
    float strength;          /* 0 = unchanged, 1 = the table's colors. */
} WPE_ColorLutParams;

/** @return The effect mapping every pixel through `params->lut` (params required). @thread_safety Any thread
 */
WPE_PostEffect wpe_postfx_color_lut(const WPE_ColorLutParams* params);

#endif /* WPE_GRAPHICS_COLOR_GRADE_H */
