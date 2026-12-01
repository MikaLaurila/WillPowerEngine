/**
 * @file env_zone.h
 * @brief Environment zones: volumes that give an area its own look. Each frame the zones around the camera
 *        blend their settings over the scene's (ambient light, distance fog, height fog, sky colors, clouds,
 * the sun's tint, the color grade and the wind), fading in over a distance outside the volume, so walking
 *        from a meadow into a forge warms and darkens the picture over a few meters.
 *
 * - WPE_COMP_ENV_ZONE (WPE_EnvZone): a box or sphere in the entity's space (its transform places, turns and
 *   scales it). Only the parts a zone enables change anything. Zones go on top of each other by priority,
 *   then by spawn order. wpe_graphics_register_components() registers it; its hooks hold the grade's LUT
 *   image.
 *
 * - Dependencies: graphics, scene, ecs, assets
 * - Thread affinity: thread owning the world
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_GRAPHICS_ENV_ZONE_H
#define WPE_GRAPHICS_ENV_ZONE_H

#include "assets/asset_manager.h"
#include "ecs/ecs.h"
#include "graphics/color_grade.h"
#include "graphics/scene_render.h"

typedef enum WPE_EnvZoneShape {
    WPE_ENV_ZONE_BOX = 0,
    WPE_ENV_ZONE_SPHERE,
} WPE_EnvZoneShape;

/** The most zones that blend at once (the nearest are not chosen: further ones are dropped in spawn
 * order). */
#define WPE_ENV_ZONE_MAX_ACTIVE 64u

typedef struct WPE_EnvZone {
    WPE_EnvZoneShape shape;
    WPE_Vec3 size;    /* BOX: its full size in the entity's space. */
    float radius;     /* SPHERE: in the entity's space. */
    float blend;      /* Meters outside the shape over which the zone fades in (0: a hard edge). */
    int32_t priority; /* Higher goes on top; equal ones by spawn order. */
    float strength;   /* 0..1: how much of the zone shows inside it (scripts fade zones in and out). */

    bool ambient_enabled;
    WPE_Vec3 ambient;

    bool fog_enabled; /* The distance fog (its mode, color and distances); "none" clears it. */
    WPE_FogMode fog_mode;
    WPE_Vec3 fog_color;
    float fog_start, fog_end, fog_density;

    bool height_fog_enabled;
    WPE_HeightFog height_fog;

    bool sky_enabled; /* The gradient sky's colors (and the clear color, toward the horizon). */
    WPE_Vec3 sky_zenith, sky_horizon, sky_ground;
    bool
        clouds_enabled; /* The sky's clouds: coverage, softness, opacity, speed, color and shade (their
                           height, scale and fade stay the scene's: blending those would slide the clouds). */
    WPE_SkyClouds clouds;

    bool sun_enabled;
    WPE_Vec3 sun_tint; /* Multiplies the sun's color. */

    bool grade_enabled;
    WPE_AssetHandle grade_lut; /* A LUT image (color_grade.h), or WPE_ASSET_NONE: neutral (the scene's grade
                                  fades out). The component holds its own reference. */
    float grade_strength;      /* 0..1. */

    bool wind_enabled;
    float wind_strength; /* Meters, as WPE_WindSettings.strength. */

    bool heat_haze_enabled; /* A shimmer over the picture (postfx.h); its `time` is unused. */
    WPE_HeatHazeParams heat_haze;

    /* Runtime: how much the zone showed at the last blend (0..1), and whether the add hook took a reference
     * to grade_lut. */
    float weight;
    bool wpe__holds_lut;
} WPE_EnvZone;

/** @return A 10 m box with a 2 m blend, strength 1, nothing enabled; its colors and settings start as the
 * scene defaults. @thread_safety Any thread */
WPE_EnvZone wpe_env_zone_default(void);

/** @return How much a zone shows for a point (0..1, before its strength): 1 inside, fading to 0 at `blend`
 * meters outside. `world` is the zone entity's world matrix. @thread_safety Any thread */
float wpe_env_zone_weight(const WPE_EnvZone* zone, const WPE_Mat4* world, WPE_Vec3 point);

/**
 * Blends the zones around `position` (the camera, or what the game follows) over the scene's settings:
 * `io_render` and `io_clear_color` start as the scene's and receive the blend; each zone with a grade lays it
 * over `io_grade` (which should already hold the scene's grade); zones with heat haze blend it into `io_haze`
 * (start it at strength 0: none). `io_grade` and `io_haze` may be NULL. Sets every zone's `weight`. World
 * transforms must be current.
 * @return How many zones showed (weight > 0). @thread_safety Thread owning the world
 */
uint32_t wpe_env_zones_blend(WPE_Ecs* ecs, WPE_Vec3 position, WPE_SceneRenderSettings* io_render,
                             WPE_Vec3* io_clear_color, WPE_ColorGradeMix* io_grade,
                             WPE_HeatHazeParams* io_haze);

/** Points zones whose LUT image was hot-reloaded at the new copy (wpe_asset_manager_reload_changed()).
 * @thread_safety Thread owning the world */
void wpe_env_zones_refresh_assets(WPE_Ecs* ecs, WPE_AssetManager* assets);

#endif /* WPE_GRAPHICS_ENV_ZONE_H */
