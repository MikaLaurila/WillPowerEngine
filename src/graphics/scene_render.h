/**
 * @file scene_render.h
 * @brief Submits the visible WPE_MeshRenderer entities of a world to the rasterizer, with lights,
 *        directional shadows, fog and adaptive subdivision.
 *
 * Per call:
 * 1. Builds the camera matrices and gathers WPE_Light entities. The main directional light (the
 *    "sun") is the first one with cast_shadows, else the first directional light. With no light
 *    entities at all, an optional default sun is used.
 * 2. If the sun casts shadows, renders a shadow map (depth-only, orthographic) fitted to the
 *    camera's view up to `shadows.distance`, texel-snapped so shadows do not shimmer.
 * 3. Frustum-culls each primitive by its bounds (skinned meshes are not culled), picks the most
 *    influential point/spot lights per object (WPE_MAX_OBJECT_LIGHTS), chooses render state from
 *    the material and submits draws that render opaque geometry front-to-back and blended
 *    geometry back-to-front afterwards.
 * 4. Billboards (WPE_Billboard): turned toward the camera, culled, lit when asked, and drawn with the
 *    meshes (cut-outs as opaque geometry, blended ones in the back-to-front pass). Particle emitters
 *    likewise, each as one draw of screen-facing quads.
 *
 * Usage per frame: wpe_renderer_begin_frame() → wpe_scene_render() → (2D, etc.) →
 * wpe_renderer_end_frame(). Per-frame data (palettes, shadow map) lives in the scene renderer
 * until its next wpe_scene_render() call, so end the frame before rendering the scene again.
 *
 * - Dependencies: graphics, renderer, scene, ecs
 * - Thread affinity: thread owning the world and the renderer
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_GRAPHICS_SCENE_RENDER_H
#define WPE_GRAPHICS_SCENE_RENDER_H

#include "graphics/graphics.h"
#include "graphics/material_shader.h"
#include "renderer/renderer.h"

typedef struct WPE_ShadowSettings {
    bool enabled;
    uint32_t map_size;      /* Shadow map resolution (square), e.g. 1024. */
    float distance;         /* Shadows cover the camera view up to this distance. */
    float caster_extension; /* Extra distance toward the light in which casters are included. */
    float bias;             /* Depth bias in shadow-map depth units. */
} WPE_ShadowSettings;

typedef enum WPE_SkyMode {
    WPE_SKY_COLOR = 0, /* Nothing drawn: the frame's clear color shows. */
    WPE_SKY_GRADIENT,  /* Zenith, horizon and ground colors by view direction. */
    WPE_SKY_PANORAMA,  /* An equirectangular image around the camera. */
} WPE_SkyMode;

/* The background where no geometry is: drawn behind everything, at the far plane. Colors are sRGB
 * (0..1). With fog, give the horizon the fog's color so distant geometry fades into the sky. */
/* A layer of clouds over the gradient or panorama sky (not the color mode): generated noise on a flat
 * ceiling `height` meters above the camera, so clouds overhead look big and those near the horizon small
 * and packed, and they slide past with parallax as the camera moves sideways. They drift with the wind's
 * direction (+X when there is none) at `speed`, on the game's clock. Thick parts take the `shade` color,
 * edges facing the sun brighten, and they cover the sun's disc. */
typedef struct WPE_SkyClouds {
    float coverage; /* 0..1: how much of the sky they cover (0: no clouds, the default). */
    float height;   /* Meters above the camera (> 0). */
    float scale;    /* Meters across a typical cloud (> 0). */
    float softness; /* 0..1: 0 hard edges, 1 wispy. */
    float opacity;  /* 0..1: how solid the thickest parts are. */
    float speed;    /* Meters per second they drift (negative: against the wind). */
    float fade;     /* Meters away (along the ceiling) where they have dissolved into the sky (> 0). */
    WPE_Vec3 color; /* Thin parts and sunlit edges. */
    WPE_Vec3 shade; /* Thick undersides. */
    WPE_Vec2
        drift; /* Runtime: how far they have drifted, world X and Z (wpe_sky_clouds_advance); not saved. */
} WPE_SkyClouds;

/** @return No clouds (coverage 0), with a fair-weather look ready: white over grey-blue, 200 m up, 150 m
 * across, drifting 8 m/s. @thread_safety Any thread */
WPE_SkyClouds wpe_sky_clouds_default(void);

typedef struct WPE_SkySettings {
    WPE_SkyMode mode;
    WPE_Vec3 zenith;  /* Straight up. */
    WPE_Vec3 horizon; /* Level with the camera. */
    WPE_Vec3 ground;  /* Straight down. */
    float curve; /* How fast the zenith color takes over above the horizon (and the ground below); 1 linear,
                    lower hugs the horizon (default 0.5). */
    const WPE_Texture* panorama; /* PANORAMA: borrowed until the frame ends (the engine resolves `image`). */
    float rotation;              /* PANORAMA: turns the image about the vertical axis, degrees. */
    /* A disc where the sun is (the scene's sun light), drawn in both modes: its angular radius in degrees (0:
     * none), color and a glow around it (0..1). */
    float sun_size;
    WPE_Vec3 sun_color;
    float sun_glow;
    WPE_SkyClouds clouds;
} WPE_SkySettings;

/** @return The color mode, with a daylight gradient and a warm sun ready for the other modes. @thread_safety
 * Any thread */
WPE_SkySettings wpe_sky_settings_default(void);

/** The largest WPE_SceneRenderSettings.vertex_snap scene files and scripts accept, in pixels. */
#define WPE_VERTEX_SNAP_MAX 64

/**
 * Wind: meshes with a `wind` amount (WPE_MeshRenderer) sway, each vertex by its height within its model
 * (squared, so a blade bends: bases stay put, tips move the most; one model's meshes move together). Gusts
 * roll across the world along `direction`, so neighbouring plants move together and a field ripples; a quick
 * flutter on top varies by position. Grass, leaves, flags.
 */
typedef struct WPE_WindSettings {
    WPE_Vec2 direction; /* World X and Z the wind blows toward (normalized when used; zero: no wind). */
    float strength;     /* Meters the top of a mesh with wind 1 moves in a full gust (0: still). */
    float gust_speed;   /* Meters per second the gusts roll along `direction`. */
    float gust_size;    /* Meters from one gust to the next (> 0). */
    float flutter;      /* 0..1: the quick wobble on top of the gusts, as a share of `strength`. */
    float time;         /* Runtime: seconds the wind has blown (wpe_wind_advance); not saved. */
} WPE_WindSettings;

/** @return A breeze toward +X: 0.25 m, gusts 10 m apart at 4 m/s, flutter 0.3. @thread_safety Any thread */
WPE_WindSettings wpe_wind_default(void);

/** Moves the wind's clock by `dt` seconds (wrapped after an hour; negative or non-finite dt is ignored).
 * @thread_safety Not thread-safe on the same settings */
void wpe_wind_advance(WPE_WindSettings* wind, float dt);

/** Moves the clouds `speed` * `dt` meters along the wind's direction (+X when `wind` is NULL or has none),
 * wrapped where the cloud pattern repeats so the numbers stay small. Negative or non-finite dt is ignored.
 * @thread_safety Not thread-safe on the same settings */
void wpe_sky_clouds_advance(WPE_SkyClouds* clouds, const WPE_WindSettings* wind, float speed, float dt);

/**
 * What reflective meshes (WPE_MeshRenderer.reflection) mirror: `image`, an equirectangular panorama (center
 * down -Z), or without one the sky's (a panorama sky's image, else its gradient colors, whatever the sky's
 * mode), with a glint where the sun is.
 */
typedef struct WPE_ReflectionSettings {
    const WPE_Texture*
        image;      /* Borrowed until the frame ends (the engine resolves the scene's image path). */
    float rotation; /* Degrees the image is turned about the vertical axis. */
    bool glint;     /* The sun's glint (default true). */
} WPE_ReflectionSettings;

typedef struct WPE_SceneRenderSettings {
    WPE_Vec3 ambient;
    WPE_FogParams fog;
    WPE_SkySettings sky;
    WPE_ShadowSettings shadows;
    bool dither_transparency; /* Render alpha-blended materials with WPE_BLEND_ALPHA_DITHER. */
    /* With dither_transparency: alpha-blended *materials* (glass) still blend smoothly, sorted back to front,
     * while faded meshes (WPE_MeshRenderer.transparency), billboards and particles keep the dither. */
    bool smooth_materials;
    WPE_TextureFiltering
        texture_filtering; /* Material textures: their own samplers, or one filter for all. */
    bool frustum_culling;
    uint32_t subdivision_levels;   /* 0 disables adaptive subdivision. */
    float subdivision_edge_pixels; /* Split edges longer than this on screen. */
    float vertex_snap; /* PS1 vertex snapping of meshes and billboards (WPE_DrawDesc.vertex_snap; 0 = off). */
    bool affine_textures; /* PS1 affine texture mapping of meshes (WPE_DrawDesc.affine_textures). */
    bool default_sun;     /* Use default_sun_* when the world has no lights at all. */
    WPE_Vec3 default_sun_direction;
    WPE_Vec3 default_sun_color;
    WPE_WindSettings wind;             /* How meshes with a `wind` amount sway. */
    WPE_ReflectionSettings reflection; /* What meshes with a `reflection` amount mirror. */
    /* The sun's color is multiplied by `sun_tint` when `sun_tinted` (environment zones set it; not saved). */
    bool sun_tinted;
    WPE_Vec3 sun_tint;
} WPE_SceneRenderSettings;

typedef struct WPE_SceneRenderStats {
    uint32_t primitives_submitted;
    uint32_t primitives_culled;
    uint32_t shadow_casters; /* Primitives drawn into the shadow map. */
    uint32_t lights;         /* Point/spot lights in the world. */
    uint32_t billboards_submitted;
    uint32_t billboards_culled;
    uint32_t particles_drawn;          /* Particles of the emitters drawn (one draw per emitter). */
    uint32_t particle_emitters_culled; /* Emitters whose particles were all outside the view. */
} WPE_SceneRenderStats;

typedef struct WPE_SceneRenderer WPE_SceneRenderer;

/* Split screen: up to this many views, each a camera and the part of the screen it fills. */
#define WPE_MAX_SCREEN_VIEWS 4u

typedef struct WPE_ScreenView {
    WPE_Entity camera;
    float x, y, width, height; /* Fractions of the screen from its top-left, 0..1. */
} WPE_ScreenView;

/**
 * @return The view's rectangle on a `width` x `height` screen, in pixels. Edges round the same way for every
 *         view, so views sharing an edge meet without a gap or an overlap; at least 1x1 and inside the
 *         screen (all zeros for NULL or an empty screen).
 * @thread_safety Any thread
 */
WPE_Viewport wpe_screen_view_pixels(const WPE_ScreenView* view, uint32_t width, uint32_t height);

/**
 * @return Defaults: dim ambient, no fog, 1024 shadows over 30 units, culling on, subdivision of
 *         edges longer than 24 pixels (3 levels), a default sun when the world has no lights.
 * @thread_safety Any thread
 */
WPE_SceneRenderSettings wpe_scene_render_settings_default(void);

/** @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_OUT_OF_MEMORY. @thread_safety Any
 * thread */
[[nodiscard]] WPE_Result wpe_scene_renderer_create(WPE_SceneRenderer** out_scene_renderer);

/** Destroys the scene renderer; NULL is a no-op. @thread_safety Owning thread */
void wpe_scene_renderer_destroy(WPE_SceneRenderer* scene_renderer);

/**
 * Computes the view and projection matrices for a camera entity at the given aspect ratio.
 *
 * @return false if the entity lacks a Transform or Camera, or the camera parameters are invalid.
 *
 * @thread_safety Thread owning the world
 */
bool wpe_scene_camera_matrices(const WPE_Ecs* ecs, WPE_Entity camera, float aspect, WPE_Mat4* out_view,
                               WPE_Mat4* out_projection);

/**
 * The scene's sun as wpe_scene_render lights with it: the first directional light that casts shadows, else
 * the first directional light, else (with no lights at all and `settings->default_sun`) the default sun.
 * @param settings Optional (NULL = defaults).
 * @param out_direction The way its light travels (unit). @param out_color Optional: its color x intensity.
 * @return Whether there is one.
 * @thread_safety Thread owning the world
 */
bool wpe_scene_sun(const WPE_Ecs* ecs, const WPE_SceneRenderSettings* settings, WPE_Vec3* out_direction,
                   WPE_Vec3* out_color);

/**
 * Submits all visible meshes as seen from `camera`. Requires world matrices to be current
 * (call wpe_scene_update_transforms() first) and a frame to be recording on `renderer`.
 *
 * @param settings Optional (NULL = defaults).
 * @param out_stats Optional.
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_INVALID_ARG (camera entity
 *         lacks Transform/Camera or has invalid parameters); WPE_RESULT_ERROR_OUT_OF_MEMORY; or a
 *         renderer error.
 *
 * @thread_safety Thread owning the world and the renderer
 */
WPE_Result wpe_scene_render(WPE_SceneRenderer* scene_renderer, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                            WPE_Entity camera, const WPE_SceneRenderSettings* settings,
                            WPE_SceneRenderStats* out_stats);

/**
 * @return The shadow map rendered by the last wpe_scene_render() call, or NULL if none (for
 *         debugging/visualization). Valid until the next call.
 *
 * @thread_safety Owning thread
 */
const WPE_ShadowSampler* wpe_scene_renderer_shadow_map(const WPE_SceneRenderer* scene_renderer);

#endif /* WPE_GRAPHICS_SCENE_RENDER_H */
