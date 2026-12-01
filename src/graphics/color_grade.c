#include "graphics/color_grade.h"

#define WPE_LOG_MODULE "graphics"
#include <math.h>
#include <string.h>

#include "core/alloc.h"
#include "core/log.h"

enum { WPE__N = WPE_COLOR_LUT_SIZE, WPE__CACHE = 16 };

static size_t wpe__index(uint32_t r, uint32_t g, uint32_t b) {
    return (((size_t)b * WPE__N + g) * WPE__N + r) * 3u;
}

void wpe_color_lut_identity(WPE_ColorLut* lut) {
    if (!lut) return;
    for (uint32_t b = 0; b < WPE__N; ++b) {
        for (uint32_t g = 0; g < WPE__N; ++g) {
            for (uint32_t r = 0; r < WPE__N; ++r) {
                uint8_t* out = &lut->rgb[wpe__index(r, g, b)];
                out[0] = (uint8_t)((r * 255u + (WPE__N - 1) / 2) / (WPE__N - 1));
                out[1] = (uint8_t)((g * 255u + (WPE__N - 1) / 2) / (WPE__N - 1));
                out[2] = (uint8_t)((b * 255u + (WPE__N - 1) / 2) / (WPE__N - 1));
            }
        }
    }
}

/* A channel of a strip texel: square b, column r, row g. */
static float wpe__strip(const WPE_TextureLevel* level, uint32_t n, uint32_t r, uint32_t g, uint32_t b,
                        int channel) {
    const uint32_t texel = level->texels[(size_t)g * level->width + (size_t)b * n + r];
    return (float)((texel >> (16 - 8 * channel)) & 0xFFu);
}

/* Splits a coordinate in [0, steps - 1] into its lower step and the fraction toward the next. */
static void wpe__split(float f, uint32_t steps, uint32_t* out_low, float* out_t) {
    if (!(f > 0.0f)) f = 0.0f;
    const float top = (float)(steps - 1);
    if (f > top) f = top;
    uint32_t low = (uint32_t)f;
    if (low >= steps - 1) low = steps - 2;
    *out_low = low;
    *out_t = f - (float)low;
}

bool wpe_color_lut_from_texture(const WPE_Texture* texture, WPE_ColorLut* out_lut) {
    if (!texture || !out_lut || texture->level_count == 0) return false;
    const WPE_TextureLevel* level = &texture->levels[0];
    const uint32_t n = level->height;
    if (n < 2 || n > WPE_COLOR_LUT_MAX_SOURCE || level->width != n * n || !level->texels) return false;
    const float scale = (float)(n - 1) / (float)(WPE__N - 1);
    for (uint32_t b = 0; b < WPE__N; ++b) {
        uint32_t b0;
        float tb;
        wpe__split((float)b * scale, n, &b0, &tb);
        for (uint32_t g = 0; g < WPE__N; ++g) {
            uint32_t g0;
            float tg;
            wpe__split((float)g * scale, n, &g0, &tg);
            for (uint32_t r = 0; r < WPE__N; ++r) {
                uint32_t r0;
                float tr;
                wpe__split((float)r * scale, n, &r0, &tr);
                uint8_t* out = &out_lut->rgb[wpe__index(r, g, b)];
                for (int c = 0; c < 3; ++c) {
                    float v = 0.0f;
                    for (int corner = 0; corner < 8; ++corner) {
                        const uint32_t dr = corner & 1, dg = (corner >> 1) & 1, db = (corner >> 2) & 1;
                        const float w = (dr ? tr : 1.0f - tr) * (dg ? tg : 1.0f - tg) * (db ? tb : 1.0f - tb);
                        if (w > 0.0f) v += w * wpe__strip(level, n, r0 + dr, g0 + dg, b0 + db, c);
                    }
                    out[c] = (uint8_t)fminf(fmaxf(v + 0.5f, 0.0f), 255.0f);
                }
            }
        }
    }
    return true;
}

bool wpe_color_lut_neutral_pixels(uint32_t size, uint32_t* out_pixels) {
    if (size < 2 || size > WPE_COLOR_LUT_MAX_SOURCE || !out_pixels) return false;
    const uint32_t width = size * size;
    for (uint32_t g = 0; g < size; ++g) {
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t r = x % size, b = x / size;
            const uint32_t rr = (r * 255u + (size - 1) / 2) / (size - 1);
            const uint32_t gg = (g * 255u + (size - 1) / 2) / (size - 1);
            const uint32_t bb = (b * 255u + (size - 1) / 2) / (size - 1);
            out_pixels[(size_t)g * width + x] = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
        }
    }
    return true;
}

/* Trilinear lookup of channel values 0..255 at a position in table steps. */
static WPE_Vec3 wpe__lookup(const WPE_ColorLut* lut, float fr, float fg, float fb) {
    uint32_t r0, g0, b0;
    float tr, tg, tb;
    wpe__split(fr, WPE__N, &r0, &tr);
    wpe__split(fg, WPE__N, &g0, &tg);
    wpe__split(fb, WPE__N, &b0, &tb);
    WPE_Vec3 result = wpe_vec3(0.0f, 0.0f, 0.0f);
    for (int corner = 0; corner < 8; ++corner) {
        const uint32_t dr = corner & 1, dg = (corner >> 1) & 1, db = (corner >> 2) & 1;
        const float w = (dr ? tr : 1.0f - tr) * (dg ? tg : 1.0f - tg) * (db ? tb : 1.0f - tb);
        const uint8_t* e = &lut->rgb[wpe__index(r0 + dr, g0 + dg, b0 + db)];
        result.x += w * (float)e[0];
        result.y += w * (float)e[1];
        result.z += w * (float)e[2];
    }
    return result;
}

WPE_Vec3 wpe_color_lut_sample(const WPE_ColorLut* lut, WPE_Vec3 color) {
    const float steps = (float)(WPE__N - 1);
    const WPE_Vec3 v = wpe__lookup(lut, color.x * steps, color.y * steps, color.z * steps);
    return wpe_vec3_scale(v, 1.0f / 255.0f);
}

/* ---- Mixing ------------------------------------------------------------------------------------------ */

void wpe_color_grade_mix_add(WPE_ColorGradeMix* mix, WPE_AssetHandle lut, float strength, float weight) {
    if (!mix || !(weight > 0.0f)) return;
    weight = fminf(weight, 1.0f);
    strength = fminf(fmaxf(strength, 0.0f), 1.0f);
    if (mix->count > WPE_COLOR_GRADE_MAX_LAYERS) mix->count = WPE_COLOR_GRADE_MAX_LAYERS;
    /* What was there fades by the weight... */
    uint32_t kept = 0;
    for (uint32_t i = 0; i < mix->count; ++i) {
        const float w = mix->weights[i] * (1.0f - weight);
        if (w < 1e-4f) continue;
        mix->luts[kept] = mix->luts[i];
        mix->weights[kept++] = w;
    }
    mix->count = kept;
    /* ...and the new grade comes in (the neutral share takes the rest). */
    const float added = weight * strength;
    if (lut == WPE_ASSET_NONE || added < 1e-4f) return;
    for (uint32_t i = 0; i < mix->count; ++i) {
        if (mix->luts[i] == lut) {
            mix->weights[i] += added;
            return;
        }
    }
    if (mix->count == WPE_COLOR_GRADE_MAX_LAYERS) {
        uint32_t smallest = 0;
        for (uint32_t i = 1; i < mix->count; ++i)
            if (mix->weights[i] < mix->weights[smallest]) smallest = i;
        if (mix->weights[smallest] >= added) return; /* The new one is the smallest: it goes. */
        mix->luts[smallest] = lut;
        mix->weights[smallest] = added;
        return;
    }
    mix->luts[mix->count] = lut;
    mix->weights[mix->count++] = added;
}

/* ---- Grader ------------------------------------------------------------------------------------------ */

typedef struct wpe__LutEntry {
    WPE_AssetHandle handle; /* WPE_ASSET_NONE: a free entry. */
    WPE_ColorLut* lut;      /* NULL when the image has the wrong shape (then it counts as neutral). */
    uint64_t used;          /* The update that used it last. */
} wpe__LutEntry;

struct WPE_ColorGrader {
    wpe__LutEntry entries[WPE__CACHE];
    uint64_t updates;
    WPE_ColorGradeMix baked_mix; /* What `baked` holds (count 0: nothing baked yet). */
    bool baked_valid;
    WPE_ColorLut baked;
    WPE_ColorLut identity;
};

WPE_Result wpe_color_grader_create(WPE_ColorGrader** out_grader) {
    if (!out_grader) return WPE_RESULT_ERROR_NULL_ARG;
    *out_grader = wpe_alloc_zeroed(1, sizeof **out_grader);
    if (!*out_grader) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    wpe_color_lut_identity(&(*out_grader)->identity);
    return WPE_RESULT_OK;
}

static void wpe__drop_entry(wpe__LutEntry* entry) {
    wpe_free(entry->lut);
    *entry = (wpe__LutEntry){0};
}

void wpe_color_grader_destroy(WPE_ColorGrader* grader) {
    if (!grader) return;
    for (uint32_t i = 0; i < WPE__CACHE; ++i)
        wpe__drop_entry(&grader->entries[i]);
    wpe_free(grader);
}

/* The table of an image asset, read on first use. NULL: neutral (wrong shape, or out of memory). */
static const WPE_ColorLut* wpe__entry_lut(WPE_ColorGrader* grader, const WPE_AssetManager* assets,
                                          WPE_AssetHandle handle) {
    for (uint32_t i = 0; i < WPE__CACHE; ++i) {
        wpe__LutEntry* e = &grader->entries[i];
        if (e->handle == handle) {
            e->used = grader->updates;
            return e->lut;
        }
    }
    /* A free entry, else the one unused the longest. */
    wpe__LutEntry* slot = &grader->entries[0];
    for (uint32_t i = 0; i < WPE__CACHE && slot->handle != WPE_ASSET_NONE; ++i) {
        wpe__LutEntry* e = &grader->entries[i];
        if (e->handle == WPE_ASSET_NONE || e->used < slot->used) slot = e;
    }
    wpe__drop_entry(slot);
    slot->handle = handle;
    slot->used = grader->updates;
    const WPE_Texture* texture = wpe_asset_image(assets, handle);
    slot->lut = wpe_alloc(sizeof *slot->lut);
    if (slot->lut && !wpe_color_lut_from_texture(texture, slot->lut)) {
        const WPE_TextureLevel* level = texture ? &texture->levels[0] : NULL;
        wpe_log_warn("'%s' (%ux%u) is not a color lookup table: it must be N*N by N pixels, N 2..64",
                     wpe_asset_path(assets, handle), level ? level->width : 0, level ? level->height : 0);
        wpe_free(slot->lut);
        slot->lut = NULL;
    }
    return slot->lut;
}

static bool wpe__same_mix(const WPE_ColorGradeMix* a, const WPE_ColorGradeMix* b) {
    if (a->count != b->count) return false;
    for (uint32_t i = 0; i < a->count; ++i)
        if (a->luts[i] != b->luts[i] || a->weights[i] != b->weights[i]) return false;
    return true;
}

const WPE_ColorLut* wpe_color_grader_update(WPE_ColorGrader* grader, const WPE_AssetManager* assets,
                                            const WPE_ColorGradeMix* mix) {
    if (!grader || !assets || !mix) return NULL;
    ++grader->updates;
    /* Tables of assets that are gone go too (a handle is never reused). */
    for (uint32_t i = 0; i < WPE__CACHE; ++i) {
        wpe__LutEntry* e = &grader->entries[i];
        if (e->handle != WPE_ASSET_NONE && !wpe_asset_image(assets, e->handle)) wpe__drop_entry(e);
    }
    const uint32_t count = mix->count < WPE_COLOR_GRADE_MAX_LAYERS ? mix->count : WPE_COLOR_GRADE_MAX_LAYERS;
    const WPE_ColorLut* luts[WPE_COLOR_GRADE_MAX_LAYERS];
    float weights[WPE_COLOR_GRADE_MAX_LAYERS];
    uint32_t used = 0;
    float identity = 1.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const float w = fminf(fmaxf(mix->weights[i], 0.0f), 1.0f);
        const WPE_ColorLut* lut = w > 0.0f ? wpe__entry_lut(grader, assets, mix->luts[i]) : NULL;
        if (!lut) continue;
        luts[used] = lut;
        weights[used++] = w;
        identity -= w;
    }
    if (used == 0) return NULL;
    if (grader->baked_valid && wpe__same_mix(&grader->baked_mix, mix)) return &grader->baked;
    if (identity < 0.0f) identity = 0.0f;
    const size_t bytes = sizeof grader->baked.rgb;
    for (size_t k = 0; k < bytes; ++k) {
        float v = identity * (float)grader->identity.rgb[k];
        for (uint32_t i = 0; i < used; ++i)
            v += weights[i] * (float)luts[i]->rgb[k];
        grader->baked.rgb[k] = (uint8_t)fminf(fmaxf(v + 0.5f, 0.0f), 255.0f);
    }
    grader->baked_mix = *mix;
    grader->baked_mix.count = count;
    grader->baked_valid = true;
    return &grader->baked;
}

/* ---- The effect -------------------------------------------------------------------------------------- */

static void wpe__color_lut_pass(const WPE_PostContext* c, const void* params_ptr, uint32_t pass,
                                uint32_t row_begin, uint32_t row_end) {
    (void)pass;
    const WPE_ColorLutParams* p = params_ptr;
    const float strength = fminf(fmaxf(p->strength, 0.0f), 1.0f);
    const float steps = (float)(WPE__N - 1) / 255.0f;
    for (uint32_t y = row_begin; y < row_end; ++y) {
        for (uint32_t x = 0; x < c->width; ++x) {
            const size_t i = (size_t)y * c->width + x;
            const WPE_Color in = c->src[i];
            const float r = (float)((in >> 16) & 0xFFu), g = (float)((in >> 8) & 0xFFu),
                        b = (float)(in & 0xFFu);
            const WPE_Vec3 graded = wpe__lookup(p->lut, r * steps, g * steps, b * steps);
            const float out[3] = {r + (graded.x - r) * strength, g + (graded.y - g) * strength,
                                  b + (graded.z - b) * strength};
            uint32_t packed = in & 0xFF000000u;
            for (int k = 0; k < 3; ++k)
                packed |= (uint32_t)fminf(fmaxf(out[k] + 0.5f, 0.0f), 255.0f) << (16 - 8 * k);
            c->dst[i] = packed;
        }
    }
}

WPE_PostEffect wpe_postfx_color_lut(const WPE_ColorLutParams* params) {
    return (WPE_PostEffect){.name = "color_lut",
                            .pass = wpe__color_lut_pass,
                            .pass_count = 1,
                            .params = params,
                            .enabled = params && params->lut};
}
