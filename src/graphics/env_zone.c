#include "graphics/env_zone.h"

#define WPE_LOG_MODULE "graphics"
#include <math.h>

#include "core/log.h"
#include "graphics/env_zone_internal.h"
#include "scene/scene.h"

WPE_EnvZone wpe_env_zone_default(void) {
    const WPE_SceneRenderSettings d = wpe_scene_render_settings_default();
    return (WPE_EnvZone){
        .shape = WPE_ENV_ZONE_BOX,
        .size = wpe_vec3(10.0f, 10.0f, 10.0f),
        .radius = 5.0f,
        .blend = 2.0f,
        .strength = 1.0f,
        .ambient = d.ambient,
        .fog_mode = WPE_FOG_LINEAR,
        .fog_color = d.fog.color,
        .fog_start = d.fog.start,
        .fog_end = d.fog.end,
        .fog_density = d.fog.density,
        .height_fog = {.density = 0.2f,
                       .height = 0.0f,
                       .falloff = 1.0f,
                       .color = wpe_vec3(0.75f, 0.78f, 0.8f)},
        .sky_zenith = d.sky.zenith,
        .sky_horizon = d.sky.horizon,
        .sky_ground = d.sky.ground,
        .clouds = {.coverage = 0.75f, /* Overcast, as a starting point. */
                   .softness = 0.5f,
                   .opacity = 0.95f,
                   .speed = d.sky.clouds.speed,
                   .color = wpe_vec3(0.85f, 0.86f, 0.88f),
                   .shade = wpe_vec3(0.45f, 0.47f, 0.52f)},
        .sun_tint = wpe_vec3(1.0f, 1.0f, 1.0f),
        .grade_strength = 1.0f,
        .wind_strength = d.wind.strength,
        .heat_haze = wpe_heat_haze_default(),
    };
}

void wpe__env_zone_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    WPE_EnvZone* zone = component;
    zone->weight = 0.0f;
    zone->wpe__holds_lut = false;
    if (zone->grade_lut == WPE_ASSET_NONE) return;
    if (wpe_asset_image(user_data, zone->grade_lut)) {
        wpe_asset_retain(user_data, zone->grade_lut);
        zone->wpe__holds_lut = true;
    } else {
        wpe_log_error("the environment zone of entity 0x%08x references 0x%08x, which is not a loaded image",
                      entity, zone->grade_lut);
        zone->grade_lut = WPE_ASSET_NONE;
    }
}

void wpe__env_zone_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    (void)entity;
    WPE_EnvZone* zone = component;
    if (zone->wpe__holds_lut) wpe_asset_release(user_data, zone->grade_lut);
    zone->wpe__holds_lut = false;
}

float wpe_env_zone_weight(const WPE_EnvZone* zone, const WPE_Mat4* world, WPE_Vec3 point) {
    WPE_Mat4 inverse;
    if (!zone || !world || !wpe_mat4_inverse(world, &inverse)) return 0.0f;
    const WPE_Vec3 local = wpe_mat4_transform_point(&inverse, point);
    /* The nearest point of the shape, measured in the world (the transform may scale it). */
    WPE_Vec3 nearest = local;
    if (zone->shape == WPE_ENV_ZONE_SPHERE) {
        const float length = wpe_vec3_length(local), radius = fmaxf(zone->radius, 0.0f);
        if (length > radius) nearest = wpe_vec3_scale(local, length > 0.0f ? radius / length : 0.0f);
    } else {
        for (int i = 0; i < 3; ++i) {
            const float half = 0.5f * fmaxf(zone->size.v[i], 0.0f);
            nearest.v[i] = fminf(fmaxf(local.v[i], -half), half);
        }
    }
    const float distance = wpe_vec3_length(wpe_vec3_sub(wpe_mat4_transform_point(world, nearest), point));
    if (!(distance > 1e-5f)) return 1.0f;
    if (!(zone->blend > 0.0f) || distance >= zone->blend) return 0.0f;
    const float t = 1.0f - distance / zone->blend;
    return t * t * (3.0f - 2.0f * t);
}

/* ---- Blending ---------------------------------------------------------------------------------------- */

/* How far fog of one mode reaches as the other: exponential fog is 95% thick at 3 / density. */
static float wpe__fog_reach(float density) {
    return 3.0f / fmaxf(density, 1e-6f);
}

/* `fog` moved `w` of the way toward the zone's distance fog. Fog fading in from none (or out to none) keeps
 * its look and pushes its distances away (or thins it), so it never jumps. */
static void wpe__blend_fog(WPE_FogParams* fog, const WPE_EnvZone* z, float w) {
    if (z->fog_mode == WPE_FOG_NONE) {
        if (fog->mode == WPE_FOG_NONE) return;
        if (w >= 1.0f) {
            fog->mode = WPE_FOG_NONE;
        } else if (fog->mode == WPE_FOG_LINEAR) {
            fog->start /= 1.0f - w;
            fog->end /= 1.0f - w;
        } else {
            fog->density *= 1.0f - w;
        }
        return;
    }
    if (fog->mode == WPE_FOG_NONE) {
        fog->mode = z->fog_mode;
        fog->color = z->fog_color;
        if (z->fog_mode == WPE_FOG_LINEAR) {
            fog->start = z->fog_start / w;
            fog->end = z->fog_end / w;
        } else {
            fog->density = z->fog_density * w;
        }
        return;
    }
    if (fog->mode != z->fog_mode) { /* Converted to the zone's mode first. */
        if (z->fog_mode == WPE_FOG_EXPONENTIAL) {
            fog->density = 3.0f / fmaxf(fog->end, 1e-3f);
        } else {
            fog->start = 0.0f;
            fog->end = wpe__fog_reach(fog->density);
        }
        fog->mode = z->fog_mode;
    }
    fog->color = wpe_vec3_lerp(fog->color, z->fog_color, w);
    fog->start += (z->fog_start - fog->start) * w;
    fog->end += (z->fog_end - fog->end) * w;
    fog->density += (z->fog_density - fog->density) * w;
}

static void wpe__blend_height_fog(WPE_HeightFog* h, const WPE_HeightFog* z, float w) {
    if (!(h->density > 0.0f)) { /* Fades in where the zone puts it. */
        *h = *z;
        h->density = z->density * w;
        return;
    }
    if (!(z->density > 0.0f)) { /* Thins away where it is. */
        h->density *= 1.0f - w;
        return;
    }
    h->density += (z->density - h->density) * w;
    h->height += (z->height - h->height) * w;
    h->falloff += (z->falloff - h->falloff) * w;
    h->color = wpe_vec3_lerp(h->color, z->color, w);
}

/* Haze fades in from none with the zone's ripples; between two hazes everything blends. */
static void wpe__blend_haze(WPE_HeatHazeParams* h, const WPE_HeatHazeParams* z, float w) {
    if (!(h->strength_pixels > 0.0f)) {
        const float time = h->time;
        *h = *z;
        h->time = time;
        h->strength_pixels = z->strength_pixels * w;
        return;
    }
    h->strength_pixels += (z->strength_pixels - h->strength_pixels) * w;
    h->size_pixels += (z->size_pixels - h->size_pixels) * w;
    h->speed += (z->speed - h->speed) * w;
    h->start += (z->start - h->start) * w;
    h->distance += (z->distance - h->distance) * w;
}

static void wpe__apply_zone(const WPE_EnvZone* z, float w, WPE_SceneRenderSettings* r, WPE_Vec3* clear,
                            WPE_ColorGradeMix* grade, WPE_HeatHazeParams* haze) {
    if (z->ambient_enabled) r->ambient = wpe_vec3_lerp(r->ambient, z->ambient, w);
    if (z->fog_enabled) wpe__blend_fog(&r->fog, z, w);
    if (z->height_fog_enabled) wpe__blend_height_fog(&r->fog.height, &z->height_fog, w);
    if (z->sky_enabled) {
        r->sky.zenith = wpe_vec3_lerp(r->sky.zenith, z->sky_zenith, w);
        r->sky.horizon = wpe_vec3_lerp(r->sky.horizon, z->sky_horizon, w);
        r->sky.ground = wpe_vec3_lerp(r->sky.ground, z->sky_ground, w);
        *clear = wpe_vec3_lerp(*clear, z->sky_horizon, w);
    }
    if (z->clouds_enabled) {
        WPE_SkyClouds* c = &r->sky.clouds;
        c->coverage += (z->clouds.coverage - c->coverage) * w;
        c->softness += (z->clouds.softness - c->softness) * w;
        c->opacity += (z->clouds.opacity - c->opacity) * w;
        c->speed += (z->clouds.speed - c->speed) * w;
        c->color = wpe_vec3_lerp(c->color, z->clouds.color, w);
        c->shade = wpe_vec3_lerp(c->shade, z->clouds.shade, w);
    }
    if (z->sun_enabled) {
        const WPE_Vec3 tint = r->sun_tinted ? r->sun_tint : wpe_vec3(1.0f, 1.0f, 1.0f);
        r->sun_tint = wpe_vec3_lerp(tint, z->sun_tint, w);
        r->sun_tinted = true;
    }
    if (z->grade_enabled && grade) wpe_color_grade_mix_add(grade, z->grade_lut, z->grade_strength, w);
    if (z->wind_enabled) r->wind.strength += (z->wind_strength - r->wind.strength) * w;
    if (z->heat_haze_enabled && haze) wpe__blend_haze(haze, &z->heat_haze, w);
}

typedef struct wpe__ActiveZone {
    const WPE_EnvZone* zone;
    float weight;
    int32_t priority;
    uint64_t serial;
} wpe__ActiveZone;

uint32_t wpe_env_zones_blend(WPE_Ecs* ecs, WPE_Vec3 position, WPE_SceneRenderSettings* io_render,
                             WPE_Vec3* io_clear_color, WPE_ColorGradeMix* io_grade,
                             WPE_HeatHazeParams* io_haze) {
    if (!ecs || !io_render || !io_clear_color) return 0;
    wpe__ActiveZone active[WPE_ENV_ZONE_MAX_ACTIVE];
    uint32_t count = 0;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_ENV_ZONE)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_EnvZone* zone = wpe_ecs_iter_get(&it, WPE_COMP_ENV_ZONE);
        const WPE_Transform* t = wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM);
        const WPE_Mat4 identity = wpe_mat4_identity();
        const float strength = fminf(fmaxf(zone->strength, 0.0f), 1.0f);
        zone->weight = strength > 0.0f
                           ? strength * wpe_env_zone_weight(zone, t ? &t->world : &identity, position)
                           : 0.0f;
        if (!(zone->weight > 0.0f) || count == WPE_ENV_ZONE_MAX_ACTIVE) continue;
        /* In order: priority, then spawn order (insertion; few zones overlap). */
        const wpe__ActiveZone entry = {.zone = zone,
                                       .weight = zone->weight,
                                       .priority = zone->priority,
                                       .serial = wpe_ecs_spawn_serial(ecs, it.entity)};
        uint32_t at = count++;
        while (at > 0 &&
               (active[at - 1].priority > entry.priority ||
                (active[at - 1].priority == entry.priority && active[at - 1].serial > entry.serial))) {
            active[at] = active[at - 1];
            --at;
        }
        active[at] = entry;
    }
    for (uint32_t i = 0; i < count; ++i)
        wpe__apply_zone(active[i].zone, active[i].weight, io_render, io_clear_color, io_grade, io_haze);
    return count;
}

void wpe_env_zones_refresh_assets(WPE_Ecs* ecs, WPE_AssetManager* assets) {
    if (!ecs || !assets) return;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_ENV_ZONE)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_EnvZone* zone = wpe_ecs_iter_get(&it, WPE_COMP_ENV_ZONE);
        if (!zone->wpe__holds_lut || !wpe_asset_is_outdated(assets, zone->grade_lut)) continue;
        WPE_AssetHandle fresh = WPE_ASSET_NONE;
        const char* path = wpe_asset_path(assets, zone->grade_lut);
        if (!path || wpe_asset_load(assets, WPE_ASSET_IMAGE, path, &fresh) != WPE_RESULT_OK) continue;
        wpe_asset_release(assets, zone->grade_lut); /* The new handle's reference is the zone's now. */
        zone->grade_lut = fresh;
    }
}
