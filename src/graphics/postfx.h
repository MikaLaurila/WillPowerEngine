/**
 * @file postfx.h
 * @brief Full-screen post-processing chain applied to a finished renderer frame.
 *
 * An effect is a C function run over the framebuffer in one or more passes. Each pass reads `src`
 * (the result of the previous pass) and must write every pixel of its rows into `dst`; the chain
 * swaps them after every pass and copies the final result back into the renderer's framebuffer.
 * Effects may also use `aux`, one float per pixel that persists across the passes of the same
 * effect (e.g. SSAO stores raw occlusion in pass 0 and blurs it in pass 1). An effect that needs work
 * done once for the whole image first (shatter finds its shards) has a `prepare` function, run alone
 * before its passes, which fills `scratch_size` bytes the passes then read. Rows are split across
 * the renderer's job system, so pass functions run concurrently on disjoint row ranges and must
 * only write rows [row_begin, row_end) of dst/aux.
 *
 * Built-in effects: SSAO, chromatic aberration, PS1-style dither + color quantization, vignette,
 * color adjustment (brightness/contrast/saturation), grayscale (with a tint, e.g. sepia), depth of field,
 * the shockwave, radial blur and black hole distortions, cracks (straight cuts across the screen) and shatter
 * (the screen breaking along them). WPE_PostFxConfig describes any of them as data (scene files, scripts).
 *
 * Usage: wpe_renderer_end_frame() → wpe_postfx_apply() → optionally another renderer frame
 * without clearing for HUD/2D that should not be post-processed.
 *
 * - Dependencies: renderer, jobs
 * - Thread affinity: apply on the renderer's owning thread; pass functions on worker threads
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_GRAPHICS_POSTFX_H
#define WPE_GRAPHICS_POSTFX_H

#include <stddef.h>

#include "renderer/renderer.h"
#include "renderer/texture.h"

/** Camera parameters effects need to linearize depth. */
typedef struct WPE_PostCamera {
    float near_z;
    float far_z;
    bool orthographic;
    /* Where the scene's sun is on screen, for effects that follow it (the lens flare): fractions of the
     * screen from its top-left, possibly off it; `has_sun` false when there is none or it is behind the
     * camera. */
    bool has_sun;
    float sun_x, sun_y;
} WPE_PostCamera;

typedef struct WPE_PostContext {
    const WPE_Color* src;
    WPE_Color* dst;
    float* aux;           /* width * height floats, shared by the passes of one effect. */
    const float* depth;   /* Window depth in [0, 1] from the rendered frame. */
    const uint8_t* glow;  /* The rendered frame's glow and post layers (WPE_Framebuffer): where the scene */
    const uint8_t* layer; /* was drawn, so effects moving the image before them leave these behind. */
    uint32_t width;
    uint32_t height;
    WPE_PostCamera camera;
    const void* scratch; /* What the effect's prepare function wrote (NULL without one). */
} WPE_PostContext;

/** Processes rows [row_begin, row_end) of one pass. Runs concurrently on disjoint row ranges. */
typedef void (*WPE_PostPassFn)(const WPE_PostContext* context, const void* params, uint32_t pass,
                               uint32_t row_begin, uint32_t row_end);

/** Runs once, alone, before an effect's passes; fills scratch (the effect's scratch_size bytes). */
typedef void (*WPE_PostPrepareFn)(const WPE_PostContext* context, const void* params, void* scratch);

typedef struct WPE_PostEffect {
    const char* name;
    WPE_PostPassFn pass;
    uint32_t pass_count;
    WPE_PostPrepareFn prepare; /* Optional. */
    size_t scratch_size;       /* Bytes prepare fills (the chain keeps them). */
    const void* params;        /* Borrowed for the duration of wpe_postfx_apply(). */
    bool enabled;
    /* Post layers (bit n: WPE_DrawDesc::post_layer n) whose pixels keep what they were before the effect: a
     * blur or a haze over the scenery while the hero stays crisp. 0 (default): none. */
    uint8_t skip_layers;
} WPE_PostEffect;

typedef struct WPE_PostChain WPE_PostChain;

/** @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_OUT_OF_MEMORY. @thread_safety Any
 * thread */
[[nodiscard]] WPE_Result wpe_postfx_create(WPE_PostChain** out_chain);

/** Destroys a chain; NULL is a no-op. @thread_safety Owning thread */
void wpe_postfx_destroy(WPE_PostChain* chain);

/**
 * Runs the enabled effects in order on the renderer's framebuffer (between frames).
 *
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_INVALID_ARG (an enabled
 *         effect without a pass function or with zero passes); WPE_RESULT_ERROR_INVALID_STATE (a
 *         frame is recording); WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Renderer's owning thread
 */
WPE_Result wpe_postfx_apply(WPE_PostChain* chain, WPE_Renderer* renderer, const WPE_PostEffect* effects,
                            uint32_t effect_count, const WPE_PostCamera* camera);

/* ---- Built-in effects ---------------------------------------------------------------------------- */

typedef struct WPE_SsaoParams {
    float radius_pixels; /* Sampling radius on screen. */
    float strength;      /* 0 = off, 1 = full darkening where fully occluded. */
    float depth_range;   /* Occluders farther in front than this (view units) are ignored (halo control). */
    float bias;          /* Minimum depth difference (view units) that counts as occlusion. */
} WPE_SsaoParams;

typedef struct WPE_ChromaticAberrationParams {
    float strength_pixels; /* Red/blue channel offset at the screen corners. */
} WPE_ChromaticAberrationParams;

typedef struct WPE_Ps1Params {
    uint32_t levels;       /* Color levels per channel after quantization (e.g. 32 = 15-bit color). */
    float dither_strength; /* Ordered (4x4 Bayer) dither amplitude in quantization steps (0..1). */
} WPE_Ps1Params;

typedef struct WPE_VignetteParams {
    float strength; /* Darkening at the corners (0..1). */
    float radius;   /* Normalized distance from the center where darkening starts (0..1.5). */
} WPE_VignetteParams;

typedef struct WPE_ColorAdjustParams {
    float brightness; /* Added (-1..1). */
    float contrast;   /* Multiplier around 0.5 (1 = unchanged). */
    float saturation; /* 0 = grayscale, 1 = unchanged. */
} WPE_ColorAdjustParams;

/* Grayscale (flashbacks, memories): the image's brightness alone, times a tint ({1, 1, 1}: gray; warmer for
 * sepia), mixed in by strength, so a script can fade into it. */
typedef struct WPE_GrayscaleParams {
    float strength;               /* 0 = unchanged, 1 = fully gray. */
    float tint_r, tint_g, tint_b; /* Multiplies the gray (0..2). */
} WPE_GrayscaleParams;

/* Cracks ("Judgement Cut"): straight cuts across the screen, like broken glass. Each line crosses near a
 * center point at a random angle. Only pixels near a cut change: at the cut the image is pulled across it
 * (a seam), near it the image is sheared along it by an amount that wanders along the cut (the streaks of
 * fractured glass), and on one side a rim tinted by the glow color darkens bright areas and lights dark ones.
 * An optional core blends the cut itself toward the core color. `count`
 * lines show (up to WPE_POSTFX_MAX_CRACKS); a fraction grows the newest one out from where it crosses, so
 * raising count over time draws the cuts in one by one. The same seed, center and spread always give the
 * same lines (wpe_postfx_crack_lines), so other effects can follow them. */
#define WPE_POSTFX_MAX_CRACKS 32u
typedef struct WPE_CracksParams {
    float count;              /* Lines shown (0..32), the last one partly when fractional. */
    uint32_t seed;            /* Which lines. */
    float center_x, center_y; /* Where the cuts cross (fractions of the screen). */
    float spread;             /* How far from it each line may pass (a fraction of the screen's height). */
    float offset_pixels;      /* How far the image is pulled across a cut (each: half to 1.5 times this). */
    float slide_pixels; /* How far each side of a cut slides along it, opposite ways (< 0: the other way). */
    float width_pixels; /* The core's half width (0: no core line). */
    float glow_pixels;  /* The rim's width, on one side of each cut (0: no rim). */
    float bevel_pixels; /* How far from a cut the image is sheared along it (0: no streaks). */
    float
        shear_waves; /* How often the streaks change along a cut, per 100 pixels (0: one slide all along). */
    float strength;  /* 0..1: everything above fades with it. */
    float core_r, core_g, core_b; /* The color the core blends toward. */
    float glow_r, glow_g, glow_b; /* The rim's tint: added over dark areas, darkened toward over bright. */
} WPE_CracksParams;

/* One crack line in pixels: a point it passes through, its unit direction, and how far it reaches from the
 * point each way (the whole screen, or less while it grows). */
typedef struct WPE_CrackLine {
    float x, y;
    float dx, dy;
    float reach;
} WPE_CrackLine;

/**
 * The lines a cracks effect draws on a width x height screen, as it draws them.
 *
 * @param out At least WPE_POSTFX_MAX_CRACKS lines.
 * @return How many lines show (those partly grown included).
 *
 * @thread_safety Any thread
 */
uint32_t wpe_postfx_crack_lines(const WPE_CracksParams* params, uint32_t width, uint32_t height,
                                WPE_CrackLine* out);
/* Shatter: the screen breaks along the cracks' lines (the same count, seed, center and spread give the same
 * lines) into the pieces they enclose, and as `time` runs each piece flies outward, turns and falls. The
 * pieces show a frame the host captured (`capture` names it; the engine fills in `image`), or the live
 * frame; behind them the live scene shows, darkened by `background`. At most
 * WPE_POSTFX_MAX_SHATTER_LINES lines break the screen. */
#define WPE_POSTFX_MAX_SHATTER_LINES 16u
typedef struct WPE_ShatterParams {
    float count;
    uint32_t seed;
    float center_x, center_y;
    float spread;
    float time;               /* Seconds since the break. */
    float speed;              /* How fast pieces fly outward (screen heights per second). */
    float gravity;            /* How fast they fall (screen heights per second, per second). */
    float spin;               /* The fastest a piece turns (radians per second). */
    float background;         /* 0: the live scene shows behind the pieces; 1: black. */
    uint32_t capture;         /* Which of the host's captured frames the pieces show (0: the live frame). */
    float fade;               /* Seconds over which the pieces fade into the scene behind (0: they don't). */
    const WPE_Texture* image; /* Not a parameter: the captured frame, set by the host (NULL: live). */
} WPE_ShatterParams;

/* Curve distortion (a slash's wake): the image is pushed across a curve on screen and smeared along the
 * push, with a prismatic fringe, an optional white-hot core and a tint, strongest on the curve and falling
 * off with distance, widest in the curve's middle and pinched at its ends. The host gives the curve as
 * points on screen (the engine projects playing slashes that ask for it, wpe_slash_distortions()); it is not
 * a scene-file effect. */
typedef struct WPE_CurveDistortParams {
    const float* points;  /* Per point along the curve: x, y (pixels from the top left) and window depth. */
    uint32_t point_count; /* At least 2. */
    float amplitude;      /* How far (pixels) the image is pushed across the curve at its strongest. */
    float width;          /* Pixels from the curve at which the effect has fallen to about a third. */
    float taper;          /* 0..1: how much narrower and weaker it gets toward the ends. */
    uint32_t smear_taps;  /* Samples blended across the push (1 = none, at most 16). */
    float smear_spread;   /* Their spread, as a share of the push. */
    float prism;          /* Pixels red and blue are pulled apart across the curve. */
    float core;           /* Half width (pixels) of a white-hot line on the curve (0 = none). */
    float ripple;         /* Pixels the push wavers by (0 = none). */
    float phase;          /* Moves the waver (e.g. seconds). */
    WPE_Vec4 tint;        /* A color cast near the curve, by its alpha. */
    float depth_fade;     /* 0..1: how much weaker it is over surfaces in front of the curve. */
    float strength;       /* 0..1 overall. */
} WPE_CurveDistortParams;

/* Depth of field: what's near `focus_distance` is sharp, and the image blurs with distance from there,
 * in front and behind. Distances are along the view (view units). */
typedef struct WPE_DepthOfFieldParams {
    float focus_distance; /* Sharpest distance. */
    float focus_range;    /* Within this of focus_distance (either side) stays sharp. */
    float falloff;        /* Beyond the sharp range, the blur grows to full over this distance. */
    float radius_pixels;  /* Full blur radius (0..16). */
} WPE_DepthOfFieldParams;

/* A ring that warps the image outward, centered on a screen point; grow `radius` over a moment for a
 * shockwave (an impact, a slash). With a `length`, the center is a straight line instead (centered on the
 * point, turned by `angle`) and the wave spreads out from it on both sides, rounded at its ends: a cut's
 * shock. Positions are fractions of the screen ((0, 0) top-left); distances fractions of its height. */
typedef struct WPE_ShockwaveParams {
    float center_x, center_y;
    float radius;          /* The ring's distance from the center (point or line). */
    float width;           /* How thick the ring is. */
    float strength_pixels; /* How far the ring pushes the image (negative pulls it in). */
    float length;          /* The line's length (0: a point, a round ring). */
    float angle;           /* The line's direction in radians, clockwise on screen from pointing right. */
} WPE_ShockwaveParams;

/* Smears the image toward a screen point (a dash, a heavy hit), more toward the edges. */
typedef struct WPE_RadialBlurParams {
    float center_x, center_y; /* Fractions of the screen. */
    float strength;           /* 0..1: how far toward the center each pixel smears. */
} WPE_RadialBlurParams;

/* A black hole bending the image around a screen point: the image is pulled in toward it (pixels show what
 * lies further out) and swirled around it, most near the event horizon and fading over `reach`; inside the
 * horizon it turns black by `darkness`, and a photon ring glows at its edge. Positions are fractions of the
 * screen, distances fractions of its height. Grow `radius` and `pull_pixels` over a moment for a hole that
 * opens, and shrink them to close it. */
typedef struct WPE_BlackHoleParams {
    float center_x, center_y;
    float radius;                 /* The event horizon. */
    float reach;                  /* How far beyond the horizon the bending fades out (about a third left). */
    float pull_pixels;            /* How far toward the center the image is drawn at the horizon. */
    float swirl;                  /* Radians the image is turned around the center at the horizon. */
    float darkness;               /* 0..1: how black inside the horizon (0 shows the image, swirled). */
    float ring_pixels;            /* Width of the glowing ring at the horizon (0: none). */
    float ring_r, ring_g, ring_b; /* Its color, added (0..4: above 1 it burns out to white sooner). */
} WPE_BlackHoleParams;

/* Frosted glass (an "acrylic" backdrop for menus): the image blurred (two rounds of box blur, close to a
 * Gaussian), its colors saturated, tinted, and given a fine static grain. `strength` (0..1) scales all of it,
 * so fading it in blurs the scene gradually. */
typedef struct WPE_AcrylicParams {
    float strength;               /* 0: off .. 1: full. */
    float radius_pixels;          /* The blur at full strength (each of the two rounds; 0..32). */
    float tint_r, tint_g, tint_b; /* The tint color. */
    float tint;                   /* 0..1: how much of the tint color is mixed in. */
    float saturation;             /* 1: as it is; more makes the blurred colors richer (0..3). */
    float noise;                  /* 0..0.25: the grain's strength. */
} WPE_AcrylicParams;

/* Under water: everything on screen below a water line (and above `bottom`, between `left` and `right`) is
 * tinted toward the water's color, more the further below the line (screen heights, over `deep`) and the
 * farther from the camera (the murk, by depth: distant things fade into the water while near ones stay
 * clear), darkened with the same depth, and wobbled sideways row by row. The line itself waves and can glow;
 * just below it the image ripples, light shafts lean down from it and caustics shimmer, all fading with depth
 * and placed from the water's left edge and line on screen, so they move with the water, not the screen.
 * Positions are fractions of the screen ((0, 0) top-left); a line above the screen (< 0) puts all of it under
 * water. */
typedef struct WPE_UnderwaterParams {
    float surface_y;                 /* The water line, a fraction of the height from the top. */
    float left, right;               /* The water's sides, fractions of the width. */
    float bottom;                    /* The water's floor, a fraction of the height (below it: dry). */
    float color_r, color_g, color_b; /* The water's color (0..1). */
    float tint;                      /* 0..1: how much of the color is mixed in just below the line... */
    float deep_tint;                 /* ...and `deep` below it (in between, by distance). */
    float deep;          /* Screen heights below the line where the tint and darkening are full. */
    float darken;        /* 0..1: brightness lost at `deep` (none at the line). */
    float murk;          /* 0..1: how much of the color distant things take... */
    float murk_start;    /* ...beginning this far from the camera (view units)... */
    float murk_distance; /* ...and reaching `murk` this much farther (0: no murk). */
    float wobble_pixels; /* How far rows sway sideways. */
    float wobble_rows;   /* Pixels from one sway to the next, down the screen. */
    float wobble_speed;  /* Sways per second. */
    float wave_pixels;   /* How far the water line waves up and down. */
    float wave_length;   /* Pixels from one wave to the next along it. */
    float glow;          /* 0..1: brightness added along the line (1-2 pixels). */
    float ripple_pixels; /* How far the image just below the line ripples (refraction)... */
    float ripple_depth;  /* ...fading over this many screen heights below it. */
    float shafts;        /* 0..1: light shafts slanting down from the surface, swaying slowly... */
    float shaft_width;   /* ...about this many pixels apart... */
    float shaft_slant;   /* ...leaning this many pixels sideways per pixel down... */
    float shaft_depth;   /* ...and fading over this many screen heights below the line. */
    float caustics;      /* 0..1: a shimmering net of light near the surface... */
    float caustic_size;  /* ...its cells about this many pixels across... */
    float caustic_depth; /* ...fading over this many screen heights below the line. */
    float time;          /* Not a parameter: seconds, advanced by wpe_postfx_advance() (wraps). */
} WPE_UnderwaterParams;

/** @return The underwater effect (the defaults when `params` is NULL). @thread_safety Any thread */
WPE_PostEffect wpe_postfx_underwater(const WPE_UnderwaterParams* params);

/* Heat haze: the image shimmers as if seen through hot air (a forge, lava, a desert road). Ripples of a
 * smooth noise rise up the screen and push pixels a little sideways and up; with depth, far things shimmer
 * more than near ones (more hot air in between). */
typedef struct WPE_HeatHazeParams {
    float strength_pixels; /* How far pixels are pushed at full haze (0: none). */
    float size_pixels;     /* The ripples' size on screen. */
    float speed;           /* Pixels per second the ripples rise. */
    float start;           /* View distance where the haze begins... */
    float distance;        /* ...and over how many view units it grows to full (0: the same everywhere). */
    float time;            /* Not a parameter: seconds, advanced by wpe_postfx_advance() (wraps). */
} WPE_HeatHazeParams;

/** @return The heat haze effect (the defaults when `params` is NULL). @thread_safety Any thread */
WPE_PostEffect wpe_postfx_heat_haze(const WPE_HeatHazeParams* params);

/** @return The heat haze's default parameters. @thread_safety Any thread */
WPE_HeatHazeParams wpe_heat_haze_default(void);

/* Sun rays: beams of light fanning out from a screen point (a sunrise, a holy light, a blade catching the
 * dawn), added over the image with a screen blend so bright areas don't clip. Each beam has its own
 * brightness and length; `shimmer` makes them flicker over time. With depth, things nearer than
 * `occlusion_distance` view units stand in the light: the beams behind them are shadowed, darkest right
 * behind them (a figure against the sunrise casts shafts; a point hidden behind it shines out around its
 * outline). Positions are fractions of the screen (the point may lie off it),
 * distances fractions of its height. */
typedef struct WPE_SunRaysParams {
    float center_x, center_y;
    float strength;                  /* 0..4: the beams' brightness (0: none). */
    float color_r, color_g, color_b; /* The light's color, 0..4. */
    float length;                    /* How far the longest beams reach. */
    uint32_t beams;                  /* How many beams around the full circle, 1..64. */
    float beam_width;                /* 0..1: how much of its slot a beam fills. */
    float angle;                     /* Radians the beams are turned clockwise (animate it to sweep them). */
    uint32_t seed;                   /* Picks the beams' brightnesses and lengths. */
    float shimmer;                   /* 0..1: how much each beam flickers... */
    float shimmer_speed;             /* ...about this many times per second. */
    float glow;                      /* 0..4: a soft glow around the point... */
    float glow_radius;               /* ...this big. */
    float occlusion;                 /* 0..1: how much near things shadow the beams behind them... */
    float occlusion_distance;        /* ...things nearer than this many view units. */
    float time;                      /* Not a parameter: seconds, advanced by wpe_postfx_advance() (wraps). */
} WPE_SunRaysParams;

/** @return The sun rays effect (the defaults when `params` is NULL). @thread_safety Any thread */
WPE_PostEffect wpe_postfx_sun_rays(const WPE_SunRaysParams* params);

/** @return The sun rays' default parameters. @thread_safety Any thread */
WPE_SunRaysParams wpe_sun_rays_default(void);

/* Lens flare: the sun shining into the camera, as racing games of the 1990s drew it: a glow on the sun, a
 * horizontal streak through it and a chain of tinted ghosts (polygons, the lens's aperture) along the line
 * from the sun through the middle of the screen, screen-blended over the image, plus a `wash` lightening the
 * whole screen the more directly the camera looks at it. It follows the scene's sun (WPE_PostCamera.sun_*)
 * unless `follow_sun` is 0, then the point `center_x`, `center_y` (fractions of the screen). With depth,
 * anything in front of the sun (nearer than the far plane: the sky has nothing nearer) hides it: the flare
 * fades by how much of the sun's disc (`sun_radius` screen heights) is covered, so it flickers through trees.
 * It fades out as the sun leaves the screen. Distances are fractions of the screen's height. */
typedef struct WPE_LensFlareParams {
    float strength;      /* 0..4: everything at once (0: none). */
    uint32_t follow_sun; /* 1: at the scene's sun (default); 0: at center_x, center_y. */
    float center_x, center_y;
    float color_r, color_g, color_b; /* The light's color, 0..4 (the ghosts tint it). */
    float glow;                      /* 0..4: the glow on the sun... */
    float glow_radius;               /* ...this big. */
    float streak;                    /* 0..4: the horizontal streak... */
    float streak_length;             /* ...reaching this far either side. */
    float ghosts;                    /* 0..4: the ghosts' brightness... */
    float ghost_size;                /* ...and size (1 as designed). */
    uint32_t sides;                  /* The ghosts' corners, 3..12 (6: hexagons), or 0: round. */
    float wash;                      /* 0..1: how much the whole screen lightens, looking at the sun. */
    float occlusion;                 /* 0..1: how much things in front of the sun hide the flare... */
    float sun_radius;                /* ...looking this far around its center. */
} WPE_LensFlareParams;

/** @return The lens flare effect (the defaults when `params` is NULL). @thread_safety Any thread */
WPE_PostEffect wpe_postfx_lens_flare(const WPE_LensFlareParams* params);

/** @return The lens flare's default parameters. @thread_safety Any thread */
WPE_LensFlareParams wpe_lens_flare_default(void);

/* Bloom: what shines bleeds light into its neighbourhood: pixels by their glow (WPE_Framebuffer::glow:
 * emissive light, glowing meshes, billboards, particles, trails and slashes), and with `threshold` below 1
 * also pixels brighter than it. The light is blurred `radius_pixels` far and added by `intensity`. Put it
 * before effects that move the image (the glow stays where the scene drew it). */
typedef struct WPE_BloomParams {
    float threshold;     /* 0..1: pixels whose brightest channel is above it bloom too (1: glow only). */
    float intensity;     /* 0..8: how much of the blurred light is added. */
    float radius_pixels; /* 0.5..32: how far the light reaches. */
} WPE_BloomParams;

/** @return The bloom effect (the defaults when `params` is NULL). @thread_safety Any thread */
WPE_PostEffect wpe_postfx_bloom(const WPE_BloomParams* params);

/* Speed lines, as comics and anime draw them: crisp streaks around the screen's edges rushing out from a
 * point (a car in a slipstream, a dash), leaving the middle clear. Each streak is a thin wedge pointing at
 * the center, with its own angle, length and strength, new ones every time it has passed. They are laid over
 * the image in their color (white by day; black works too). The effect can be kept to a part of the screen
 * (one view of a split screen); positions are fractions of the whole screen, `clear` and `length` are
 * measured so that 1 is from the center to the middle of the area's sides (an ellipse as wide as the area).
 */
#define WPE_POSTFX_MAX_SPEED_LINES 256u
typedef struct WPE_SpeedLinesParams {
    float center_x, center_y;
    float strength;                  /* 0..1: how solid the lines are (0: none). */
    float color_r, color_g, color_b; /* The lines' color (0..1). */
    uint32_t lines;                  /* Slots around the full circle, 4..256, each with one line. */
    float clear;                     /* How far around the center stays clear. */
    float length;                    /* How long the lines are (each: half to all of it). */
    float width_pixels;              /* How thick the thickest lines are at their outer end. */
    float speed;   /* How many times per second each line rushes past (0: they stand still). */
    uint32_t seed; /* Picks the lines. */
    float left, top, right, bottom; /* The part of the screen they are drawn in (fractions). */
    float phase; /* Not a parameter: passes so far, advanced by wpe_postfx_advance() (wraps). */
} WPE_SpeedLinesParams;

/** @return The speed lines effect (the defaults when `params` is NULL). @thread_safety Any thread */
WPE_PostEffect wpe_postfx_speed_lines(const WPE_SpeedLinesParams* params);

/** @return The speed lines' default parameters. @thread_safety Any thread */
WPE_SpeedLinesParams wpe_speed_lines_default(void);

/* Glitch: a broken video signal. Several times a second a new broken picture: strips of it slide sideways,
 * blocks show another part of it, red and blue come apart, and now and then it tears (everything below a line
 * slides). Between them it is whole for a moment (`calm`). For a hard hit, a corrupted machine, a title. What
 * slides out on one side comes in on the other. It can be kept to a part of the screen.
 */
#define WPE_POSTFX_MAX_GLITCH_BLOCKS 64u
typedef struct WPE_GlitchParams {
    float strength;     /* 0..1: how much breaks and how far it goes (0: none). */
    float shift_pixels; /* The farthest a strip slides (blocks and tears go up to twice as far). */
    float split_pixels; /* How far red and blue part where it breaks (less elsewhere). */
    float strip_pixels; /* How tall the strips are (blocks are up to 2.5 times as tall). */
    uint32_t blocks;    /* Blocks a picture has at full strength, 0..64. */
    float tear;         /* 0..1: how often a picture is torn (times the strength). */
    float calm;         /* 0..1: the share of moments that are whole. */
    float rate;         /* Pictures per second (0: it stands still). */
    uint32_t seed;      /* Picks the pictures. */
    float left, top, right, bottom; /* The part of the screen that breaks (fractions). */
    float phase; /* Not a parameter: pictures so far, advanced by wpe_postfx_advance() (wraps). */
} WPE_GlitchParams;

/** @return The glitch effect (the defaults when `params` is NULL). @thread_safety Any thread */
WPE_PostEffect wpe_postfx_glitch(const WPE_GlitchParams* params);

/** @return The glitch's default parameters. @thread_safety Any thread */
WPE_GlitchParams wpe_glitch_default(void);

/* ---- Configured effects (scene files, scripts) ---------------------------------------------------- */

#define WPE_POSTFX_MAX_EFFECTS 8u /* Effects a scene can have. */
#define WPE_POSTFX_MAX_PARAMS 32u /* Parameters an effect kind can have. */

typedef enum WPE_PostFxKind {
    WPE_POSTFX_SSAO = 0,
    WPE_POSTFX_CHROMATIC_ABERRATION,
    WPE_POSTFX_PS1,
    WPE_POSTFX_VIGNETTE,
    WPE_POSTFX_COLOR_ADJUST,
    WPE_POSTFX_DEPTH_OF_FIELD,
    WPE_POSTFX_SHOCKWAVE,
    WPE_POSTFX_RADIAL_BLUR,
    WPE_POSTFX_GRAYSCALE,
    WPE_POSTFX_CRACKS,
    WPE_POSTFX_SHATTER,
    WPE_POSTFX_BLACK_HOLE,
    WPE_POSTFX_ACRYLIC,
    WPE_POSTFX_UNDERWATER,
    WPE_POSTFX_HEAT_HAZE,
    WPE_POSTFX_SUN_RAYS,
    WPE_POSTFX_LENS_FLARE,
    WPE_POSTFX_BLOOM,
    WPE_POSTFX_SPEED_LINES,
    WPE_POSTFX_GLITCH,
} WPE_PostFxKind;
#define WPE_POSTFX_KIND_COUNT 20u

/** One configured built-in effect; only the parameters matching `kind` are used. */
typedef struct WPE_PostFxConfig {
    WPE_PostFxKind kind;
    bool enabled;
    WPE_SsaoParams ssao;
    WPE_ChromaticAberrationParams chromatic_aberration;
    WPE_Ps1Params ps1;
    WPE_VignetteParams vignette;
    WPE_ColorAdjustParams color_adjust;
    WPE_DepthOfFieldParams depth_of_field;
    WPE_ShockwaveParams shockwave;
    WPE_RadialBlurParams radial_blur;
    WPE_GrayscaleParams grayscale;
    WPE_CracksParams cracks;
    WPE_ShatterParams shatter;
    WPE_BlackHoleParams black_hole;
    WPE_AcrylicParams acrylic;
    WPE_UnderwaterParams underwater;
    WPE_HeatHazeParams heat_haze;
    WPE_SunRaysParams sun_rays;
    WPE_LensFlareParams lens_flare;
    WPE_BloomParams bloom;
    WPE_SpeedLinesParams speed_lines;
    WPE_GlitchParams glitch;
    uint32_t skip_layers; /* WPE_PostEffect::skip_layers (0..255), a parameter every kind has. */
    uint32_t script_id;   /* Scripts' handle for it (wpe.add_postfx), given when they first see it; 0 = none
                             yet. Not saved. */
} WPE_PostFxConfig;

/** A parameter of an effect kind: its name (in scene files and scripts), where it lives in a
 * WPE_PostFxConfig (a float, or a uint32_t when `integer`) and its allowed range. */
typedef struct WPE_PostFxParam {
    const char* name;
    size_t offset;
    double min, max;
    bool integer;
} WPE_PostFxParam;

/** Moves the clocks of animated configured effects (the underwater wobble and waves, the heat haze, the
 * sun rays' shimmer, the speed lines' rush, the glitch's pictures) on by `dt` seconds.
 * @thread_safety Thread owning the configs */
void wpe_postfx_advance(WPE_PostFxConfig* configs, uint32_t count, float dt);

/** @return The kind's name ("ssao", "depth_of_field", ...), or NULL. @thread_safety Any thread */
const char* wpe_postfx_kind_name(WPE_PostFxKind kind);

/** @return Whether `name` is a kind's name (then *out_kind receives it). @thread_safety Any thread */
bool wpe_postfx_kind_from_name(const char* name, WPE_PostFxKind* out_kind);

/** @return The kind's parameters in their file order (static storage); *out_count receives how many.
 * @thread_safety Any thread */
const WPE_PostFxParam* wpe_postfx_params(WPE_PostFxKind kind, uint32_t* out_count);

/** @return The parameters every kind has besides its own (static storage: "skip_layers"); scene files write
 * them only when they differ from the default (0). *out_count receives how many. @thread_safety Any thread */
const WPE_PostFxParam* wpe_postfx_common_params(uint32_t* out_count);

/** @return A parameter's value in a config. @thread_safety Any thread */
double wpe_postfx_param_get(const WPE_PostFxConfig* config, const WPE_PostFxParam* param);

/** Sets a parameter (clamped to its range; rounded for integers). @thread_safety Any thread */
void wpe_postfx_param_set(WPE_PostFxConfig* config, const WPE_PostFxParam* param, double value);

/** @return An enabled config of `kind` with its default parameters. @thread_safety Any thread */
WPE_PostFxConfig wpe_postfx_config_default(WPE_PostFxKind kind);

/** @return The effect a config describes (`params` points into `config`, which must outlive its use).
 * @thread_safety Any thread */
WPE_PostEffect wpe_postfx_from_config(const WPE_PostFxConfig* config);

/** @return The built-in effect with its default parameters (`params` points at static defaults).
 * @thread_safety Any thread */
WPE_PostEffect wpe_postfx_ssao(const WPE_SsaoParams* params);
WPE_PostEffect wpe_postfx_chromatic_aberration(const WPE_ChromaticAberrationParams* params);
WPE_PostEffect wpe_postfx_ps1(const WPE_Ps1Params* params);
WPE_PostEffect wpe_postfx_vignette(const WPE_VignetteParams* params);
WPE_PostEffect wpe_postfx_color_adjust(const WPE_ColorAdjustParams* params);
WPE_PostEffect wpe_postfx_depth_of_field(const WPE_DepthOfFieldParams* params);
WPE_PostEffect wpe_postfx_shockwave(const WPE_ShockwaveParams* params);
WPE_PostEffect wpe_postfx_radial_blur(const WPE_RadialBlurParams* params);
WPE_PostEffect wpe_postfx_grayscale(const WPE_GrayscaleParams* params);
WPE_PostEffect wpe_postfx_cracks(const WPE_CracksParams* params);
WPE_PostEffect wpe_postfx_shatter(const WPE_ShatterParams* params);
WPE_PostEffect wpe_postfx_black_hole(const WPE_BlackHoleParams* params);
WPE_PostEffect wpe_postfx_acrylic(const WPE_AcrylicParams* params);
WPE_PostEffect wpe_postfx_curve_distort(const WPE_CurveDistortParams* params); /* params required. */

/** @return Linear view-space depth for a window depth value. @thread_safety Any thread */
float wpe_postfx_linear_depth(const WPE_PostCamera* camera, float window_depth);

#endif /* WPE_GRAPHICS_POSTFX_H */
