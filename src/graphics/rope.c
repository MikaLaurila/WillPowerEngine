#define WPE_LOG_MODULE "graphics"
#include <math.h>

#include "core/log.h"
#include "graphics/graphics.h"
#include "graphics/scene_render.h"
#include "scene/scene.h"

#define WPE__ROPE_MAX_STEPS 8u
/* A rope whose entity moved further than this in a frame (beyond its own length) jumped: it is laid out again
 * rather than dragged there (a respawn, a teleport). */
#define WPE__ROPE_JUMP 5.0f
/* m/s^2 the wind pushes a rope with `wind` 1 per meter of the wind's strength (a breeze of 0.25 m: 3 m/s^2).
 */
#define WPE__ROPE_WIND_PUSH 12.0f

WPE_Rope wpe_rope_default(void) {
    return (WPE_Rope){.target = WPE_ENTITY_NULL,
                      .carry = WPE_ENTITY_NULL,
                      .end_weight = 1.0f,
                      .length = 2.0f,
                      .segments = 12,
                      .width = 0.04f,
                      .width_end = 1.0f,
                      .color = wpe_vec4(0.42f, 0.3f, 0.18f, 1.0f),
                      .image = WPE_ASSET_NONE,
                      .gravity = 9.81f,
                      .wind = 1.0f,
                      .damping = 0.3f,
                      .stiffness = 1.0f,
                      .collider = WPE_ENTITY_NULL,
                      .collider_radius = 0.5f,
                      .blend = WPE_BILLBOARD_CUTOUT,
                      .lit = true,
                      .visible = true};
}

static bool wpe__origin(const WPE_Ecs* ecs, WPE_Entity entity, WPE_Vec3* out) {
    if (entity == WPE_ENTITY_NULL || !wpe_ecs_is_alive(ecs, entity)) return false;
    const WPE_Transform* t = wpe_ecs_get_component(ecs, entity, WPE_COMP_TRANSFORM);
    if (!t) return false;
    *out = wpe_vec3(t->world.m[3][0], t->world.m[3][1], t->world.m[3][2]);
    return true;
}

static uint32_t wpe__segments(const WPE_Rope* rope) {
    return rope->segments < 1u                      ? 1u
           : rope->segments > WPE_ROPE_MAX_SEGMENTS ? WPE_ROPE_MAX_SEGMENTS
                                                    : rope->segments;
}

/* Straight from the anchor: to the target, or down. */
static void wpe__lay_out(WPE_Rope* rope, WPE_Vec3 anchor, const WPE_Vec3* target) {
    const uint32_t segments = wpe__segments(rope);
    const WPE_Vec3 end =
        target ? *target : wpe_vec3_add(anchor, wpe_vec3(0.0f, -fmaxf(rope->length, 0.0f), 0.0f));
    for (uint32_t i = 0; i <= segments; ++i) {
        rope->points[i] = wpe_vec3_lerp(anchor, end, (float)i / (float)segments);
        rope->previous[i] = rope->points[i];
    }
    rope->point_count = segments + 1u;
    rope->anchor = anchor;
    rope->end = end;
    rope->pending = 0.0f;
}

/* The wind's push at a point (m/s^2), with its gusts rolling along it and a flutter varying by point. */
static WPE_Vec3 wpe__wind_push(const WPE_WindSettings* wind, float amount, WPE_Vec3 p, uint32_t index,
                               float time) {
    if (!wind || amount == 0.0f || !(wind->strength > 0.0f)) return wpe_vec3(0, 0, 0);
    const float length = sqrtf(wind->direction.x * wind->direction.x + wind->direction.y * wind->direction.y);
    if (!(length > 1e-6f)) return wpe_vec3(0, 0, 0);
    const float dx = wind->direction.x / length, dz = wind->direction.y / length;
    const float k = 6.2831853f / fmaxf(wind->gust_size, 0.01f);
    const float gust = 0.5f + 0.5f * sinf(k * (p.x * dx + p.z * dz) - k * wind->gust_speed * time);
    const float flutter = fminf(fmaxf(wind->flutter, 0.0f), 1.0f) * sinf(time * 7.3f + (float)index * 1.37f);
    const float push = amount * wind->strength * WPE__ROPE_WIND_PUSH * (0.3f + 0.7f * gust + 0.4f * flutter);
    return wpe_vec3(dx * push, 0.0f, dz * push);
}

/* Holds the points at their segments' length: `iterations` passes, the pinned ends unmoved. */
static void wpe__constrain(WPE_Rope* rope, float rest, bool tied, uint32_t iterations) {
    const uint32_t last = rope->point_count - 1u;
    /* The free end's share of a fix, by its weight (each point takes the other's share of the mass). */
    const float end_share = 1.0f / (1.0f + fminf(fmaxf(rope->end_weight, 1.0f), 1000.0f));
    for (uint32_t pass = 0; pass < iterations; ++pass) {
        for (uint32_t i = 0; i < last; ++i) {
            WPE_Vec3* a = &rope->points[i];
            WPE_Vec3* b = &rope->points[i + 1u];
            const WPE_Vec3 d = wpe_vec3_sub(*b, *a);
            const float length = wpe_vec3_length(d);
            if (!(length > 1e-9f)) continue;
            const bool a_pinned = i == 0, b_pinned = tied && i + 1u == last;
            if (a_pinned && b_pinned) continue;
            const WPE_Vec3 fix = wpe_vec3_scale(d, (length - rest) / length);
            if (a_pinned) {
                *b = wpe_vec3_sub(*b, fix);
            } else if (b_pinned) {
                *a = wpe_vec3_add(*a, fix);
            } else {
                const float b_share = i + 1u == last ? end_share : 0.5f;
                *a = wpe_vec3_add(*a, wpe_vec3_scale(fix, 1.0f - b_share));
                *b = wpe_vec3_sub(*b, wpe_vec3_scale(fix, b_share));
            }
        }
    }
}

/* One step of WPE_ROPE_STEP seconds with the ends at `anchor` and (tied) `end`. */
static void wpe__step(WPE_Rope* rope, WPE_Vec3 anchor, const WPE_Vec3* end, const WPE_WindSettings* wind,
                      float time, const WPE_Vec3* sphere, float radius) {
    const float h = WPE_ROPE_STEP;
    const uint32_t last = rope->point_count - 1u;
    const float keep = powf(1.0f - fminf(fmaxf(rope->damping, 0.0f), 0.999f), h);
    const WPE_Vec3 fall = wpe_vec3(0.0f, -rope->gravity * h * h, 0.0f);
    for (uint32_t i = 1; i <= last; ++i) {
        if (end && i == last) break;
        const WPE_Vec3 p = rope->points[i];
        const WPE_Vec3 velocity = wpe_vec3_scale(wpe_vec3_sub(p, rope->previous[i]), keep);
        /* (The wind pushes a heavy end less; gravity pulls everything alike.) */
        const float mass = i == last ? fminf(fmaxf(rope->end_weight, 1.0f), 1000.0f) : 1.0f;
        const WPE_Vec3 push = wpe_vec3_scale(wpe__wind_push(wind, rope->wind, p, i, time), h * h / mass);
        rope->previous[i] = p;
        rope->points[i] = wpe_vec3_add(wpe_vec3_add(p, velocity), wpe_vec3_add(fall, push));
    }
    rope->previous[0] = rope->points[0];
    rope->points[0] = anchor;
    if (end) {
        rope->previous[last] = rope->points[last];
        rope->points[last] = *end;
    }
    const float stiffness = fminf(fmaxf(rope->stiffness, 0.0f), 1.0f);
    const uint32_t iterations = 1u + (uint32_t)(stiffness * 11.0f + 0.5f);
    wpe__constrain(rope, fmaxf(rope->length, 0.0f) / (float)last, end != NULL, iterations);
    if (sphere && radius > 0.0f) {
        for (uint32_t i = 1; i <= last; ++i) {
            if (end && i == last) break;
            const WPE_Vec3 d = wpe_vec3_sub(rope->points[i], *sphere);
            const float distance = wpe_vec3_length(d);
            if (distance < radius && distance > 1e-6f)
                rope->points[i] = wpe_vec3_add(*sphere, wpe_vec3_scale(d, radius / distance));
        }
    }
}

/* Places what a rope carries at its free end, turned with its +Y up the rope, keeping its world scale. */
static void wpe__place_carried(WPE_Ecs* ecs, const WPE_Rope* rope, WPE_Entity carried) {
    WPE_Transform* t = wpe_ecs_get_component(ecs, carried, WPE_COMP_TRANSFORM);
    if (!t || rope->point_count < 2u) return;
    const WPE_Vec3 tip = rope->points[rope->point_count - 1u];
    const WPE_Vec3 up = wpe_vec3_sub(rope->points[rope->point_count - 2u], tip);
    WPE_Quat rotation = wpe_quat_identity();
    const float length = wpe_vec3_length(up);
    if (length > 1e-6f) {
        /* The shortest turn from +Y to `up`. */
        const WPE_Vec3 u = wpe_vec3_scale(up, 1.0f / length);
        const WPE_Vec3 axis = wpe_vec3_cross(wpe_vec3(0, 1, 0), u);
        const float s = wpe_vec3_length(axis);
        const float angle = atan2f(s, u.y);
        if (s > 1e-6f)
            rotation = wpe_quat_from_axis_angle(wpe_vec3_scale(axis, 1.0f / s), angle);
        else if (u.y < 0.0f)
            rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), 3.14159265f);
    }
    WPE_Vec3 position, scale;
    WPE_Quat old;
    if (!wpe_mat4_decompose(&t->world, &position, &old, &scale)) scale = wpe_vec3(1, 1, 1);
    WPE_Mat4 world = wpe_mat4_from_trs(tip, rotation, scale);
    const WPE_Hierarchy* h = wpe_ecs_get_component(ecs, carried, WPE_COMP_HIERARCHY);
    const WPE_Transform* parent =
        h && h->parent != WPE_ENTITY_NULL ? wpe_ecs_get_component(ecs, h->parent, WPE_COMP_TRANSFORM) : NULL;
    if (parent) {
        WPE_Mat4 inverse;
        if (!wpe_mat4_inverse(&parent->world, &inverse)) return;
        world = wpe_mat4_mul(&inverse, &world);
    }
    WPE_Vec3 local_position, local_scale;
    WPE_Quat local_rotation;
    if (!wpe_mat4_decompose(&world, &local_position, &local_rotation, &local_scale)) return;
    t->position = local_position;
    t->rotation = local_rotation;
    t->scale = local_scale;
}

bool wpe_rope_update(WPE_Ecs* ecs, float dt, const WPE_WindSettings* wind, bool carry) {
    if (!ecs || !(dt >= 0.0f) || !isfinite(dt)) return false;
    bool carried = false;
    const float time = wind ? wind->time : 0.0f;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_ROPE)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_Rope* rope = wpe_ecs_iter_get(&it, WPE_COMP_ROPE);
        WPE_Vec3 anchor, target;
        if (!wpe__origin(ecs, it.entity, &anchor)) continue;
        const bool tied = wpe__origin(ecs, rope->target, &target);
        const float reach = fmaxf(rope->length, 0.0f) + WPE__ROPE_JUMP;
        if (rope->point_count != wpe__segments(rope) + 1u ||
            !(wpe_vec3_length(wpe_vec3_sub(anchor, rope->anchor)) < reach) ||
            (tied && !(wpe_vec3_length(wpe_vec3_sub(target, rope->end)) < reach))) {
            wpe__lay_out(rope, anchor, tied ? &target : NULL);
        }
        WPE_Vec3 sphere;
        const bool pushed = wpe__origin(ecs, rope->collider, &sphere);
        rope->pending += dt;
        /* (A hair over, so frames of whole steps, 1/60 s, don't lose one to rounding.) */
        uint32_t steps = (uint32_t)((rope->pending + WPE_ROPE_STEP * 1e-3f) / WPE_ROPE_STEP);
        rope->pending -= (float)steps * WPE_ROPE_STEP;
        if (steps > WPE__ROPE_MAX_STEPS) steps = WPE__ROPE_MAX_STEPS;
        const WPE_Vec3 anchor_from = rope->anchor, end_from = tied ? rope->end : target;
        for (uint32_t s = 1; s <= steps; ++s) {
            /* The ends slide from the last frame's places to this one's over the steps. */
            const float t = (float)s / (float)steps;
            const WPE_Vec3 a = wpe_vec3_lerp(anchor_from, anchor, t);
            const WPE_Vec3 e = tied ? wpe_vec3_lerp(end_from, target, t) : a;
            wpe__step(rope, a, tied ? &e : NULL, wind, time - (float)(steps - s) * WPE_ROPE_STEP,
                      pushed ? &sphere : NULL, rope->collider_radius);
        }
        rope->anchor = anchor;
        if (tied) rope->end = target;
        if (carry && !tied && rope->carry != WPE_ENTITY_NULL && rope->carry != it.entity &&
            wpe_ecs_is_alive(ecs, rope->carry)) {
            wpe__place_carried(ecs, rope, rope->carry);
            carried = true;
        }
    }
    return carried;
}

void wpe_rope_reset(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_Rope* rope = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_ROPE) : NULL;
    if (rope) rope->point_count = 0;
}
