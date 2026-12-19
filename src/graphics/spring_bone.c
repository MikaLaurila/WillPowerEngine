#define WPE_LOG_MODULE "graphics"
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "core/log.h"
#include "graphics/graphics.h"
#include "graphics/scene_render.h"
#include "scene/scene.h"

#define WPE__SPRING_MAX_STEPS 8u
/* An entity that moved further than this in a frame jumped: its swing starts again from its pose. */
#define WPE__SPRING_JUMP 5.0f
/* m/s^2 the wind pushes a tip with `wind` 1 per meter of the wind's strength (as ropes). */
#define WPE__SPRING_WIND_PUSH 12.0f

WPE_SpringBone wpe_spring_bone_default(void) {
    return (WPE_SpringBone){.tip = wpe_vec3(0.0f, 0.5f, 0.0f),
                            .stiffness = 0.4f,
                            .damping = 0.3f,
                            .drag = 0.5f,
                            .gravity = 0.0f,
                            .wind = 0.5f,
                            .max_angle = 1.2217305f};
}

static WPE_Vec3 wpe__origin_of(const WPE_Mat4* m) {
    return wpe_vec3(m->m[3][0], m->m[3][1], m->m[3][2]);
}

/* The shortest rotation taking unit vector `from` to unit vector `to`. */
static WPE_Quat wpe__arc(WPE_Vec3 from, WPE_Vec3 to) {
    const float d = wpe_vec3_dot(from, to);
    const WPE_Vec3 axis = wpe_vec3_cross(from, to);
    if (d < -0.9999f) {
        /* Opposite: any axis square to `from`. */
        WPE_Vec3 side = wpe_vec3_cross(from, wpe_vec3(1, 0, 0));
        if (wpe_vec3_length(side) < 1e-3f) side = wpe_vec3_cross(from, wpe_vec3(0, 0, 1));
        return wpe_quat_from_axis_angle(wpe_vec3_normalize(side), 3.14159265f);
    }
    return wpe_quat_normalize((WPE_Quat){.x = axis.x, .y = axis.y, .z = axis.z, .w = 1.0f + d});
}

/* Keeps `p` on the sphere of `length` around `origin`, within `max_angle` of the direction to `target`. */
static WPE_Vec3 wpe__limit(WPE_Vec3 p, WPE_Vec3 origin, WPE_Vec3 target, float length, float max_angle) {
    const WPE_Vec3 rest = wpe_vec3_sub(target, origin);
    const float rest_length = wpe_vec3_length(rest);
    WPE_Vec3 d = wpe_vec3_sub(p, origin);
    float dl = wpe_vec3_length(d);
    if (!(rest_length > 1e-6f)) return origin;
    const WPE_Vec3 r = wpe_vec3_scale(rest, 1.0f / rest_length);
    if (!(dl > 1e-6f)) return target;
    WPE_Vec3 u = wpe_vec3_scale(d, 1.0f / dl);
    const float cosine = fminf(fmaxf(wpe_vec3_dot(u, r), -1.0f), 1.0f);
    const float angle = acosf(cosine);
    if (angle > max_angle) {
        /* Turned back onto the cone's edge, in the plane of the two. */
        WPE_Vec3 side = wpe_vec3_sub(u, wpe_vec3_scale(r, cosine));
        const float sl = wpe_vec3_length(side);
        side = sl > 1e-6f ? wpe_vec3_scale(side, 1.0f / sl) : wpe_vec3(0, 0, 0);
        u = wpe_vec3_add(wpe_vec3_scale(r, cosf(max_angle)), wpe_vec3_scale(side, sinf(max_angle)));
    }
    (void)dl;
    return wpe_vec3_add(origin, wpe_vec3_scale(u, length));
}

/* Exactly the same numbers (what the spring wrote, left alone), bit for bit. */
static bool wpe__same_quat(WPE_Quat a, WPE_Quat b) {
    for (int i = 0; i < 4; ++i) {
        uint32_t x, y;
        memcpy(&x, &a.v[i], sizeof x);
        memcpy(&y, &b.v[i], sizeof y);
        if (x != y) return false;
    }
    return true;
}

bool wpe_spring_bones_update(WPE_Ecs* ecs, float dt, const WPE_WindSettings* wind) {
    if (!ecs || !(dt >= 0.0f) || !isfinite(dt)) return false;
    bool turned = false;
    WPE_Vec3 blow = wpe_vec3(0, 0, 0);
    float gust_k = 0.0f;
    const float time = wind ? wind->time : 0.0f;
    if (wind && wind->strength > 0.0f) {
        const float length =
            sqrtf(wind->direction.x * wind->direction.x + wind->direction.y * wind->direction.y);
        if (length > 1e-6f) {
            blow = wpe_vec3(wind->direction.x / length, 0.0f, wind->direction.y / length);
            blow = wpe_vec3_scale(blow, wind->strength * WPE__SPRING_WIND_PUSH);
            gust_k = 6.2831853f / fmaxf(wind->gust_size, 0.01f);
        }
    }
    WPE_EcsIter it = wpe_ecs_query(
        ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_SPRING_BONE) | WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_SpringBone* spring = wpe_ecs_iter_get(&it, WPE_COMP_SPRING_BONE);
        WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        /* Its pose: what the animation set this frame, or (left as it was written) the last one found. */
        if (!spring->started || !wpe__same_quat(t->rotation, spring->written)) spring->base = t->rotation;
        /* The posed world matrix: this frame's world with the swing of the last one taken back out. */
        WPE_Mat4 parent = wpe_mat4_identity();
        const WPE_Hierarchy* h = wpe_ecs_get_component(ecs, it.entity, WPE_COMP_HIERARCHY);
        const WPE_Transform* pt = h && h->parent != WPE_ENTITY_NULL
                                      ? wpe_ecs_get_component(ecs, h->parent, WPE_COMP_TRANSFORM)
                                      : NULL;
        if (pt) parent = pt->world;
        const WPE_Mat4 local = wpe_mat4_from_trs(t->position, spring->base, t->scale);
        const WPE_Mat4 posed = wpe_mat4_mul(&parent, &local);
        const WPE_Vec3 origin = wpe__origin_of(&posed);
        const WPE_Vec3 target = wpe_mat4_transform_point(&posed, spring->tip);
        const float length = wpe_vec3_length(wpe_vec3_sub(target, origin));
        if (!(length > 1e-6f)) continue;
        if (!spring->started ||
            !(wpe_vec3_length(wpe_vec3_sub(origin, spring->last_origin)) < WPE__SPRING_JUMP)) {
            spring->point = spring->previous = target;
            spring->last_origin = origin;
            spring->last_target = target;
            spring->pending = 0.0f;
            spring->started = true;
        }
        spring->pending += dt;
        /* (A hair over, so frames of whole steps, 1/60 s, don't lose one to rounding.) */
        uint32_t steps = (uint32_t)((spring->pending + WPE_ROPE_STEP * 1e-3f) / WPE_ROPE_STEP);
        spring->pending -= (float)steps * WPE_ROPE_STEP;
        if (steps > WPE__SPRING_MAX_STEPS) steps = WPE__SPRING_MAX_STEPS;
        const float step = WPE_ROPE_STEP, h2 = step * step;
        /* The spring's pull: a swing of 0.5 Hz (floppy) to 6 Hz (nearly rigid). */
        const float frequency = 0.5f + 5.5f * fminf(fmaxf(spring->stiffness, 0.0f), 1.0f);
        const float omega = 6.2831853f * frequency;
        const float k = omega * omega;
        /* Damping against its motion relative to the pose's (the ratio of critical damping), and drag against
         * its motion through the air (m/s^2 per m/s). */
        const float damp = 2.0f * fminf(fmaxf(spring->damping, 0.0f), 1.0f) * omega;
        const float drag = 3.0f * fmaxf(spring->drag, 0.0f);
        const float max_angle = fminf(fmaxf(spring->max_angle, 0.0f), 3.14159265f);
        for (uint32_t s = 1; s <= steps; ++s) {
            const float f = (float)s / (float)steps;
            const WPE_Vec3 o = wpe_vec3_lerp(spring->last_origin, origin, f);
            const WPE_Vec3 goal = wpe_vec3_lerp(spring->last_target, target, f);
            const WPE_Vec3 goal_before =
                wpe_vec3_lerp(spring->last_target, target, (float)(s - 1u) / (float)steps);
            const WPE_Vec3 p = spring->point;
            const WPE_Vec3 velocity = wpe_vec3_scale(wpe_vec3_sub(p, spring->previous), 1.0f / step);
            const WPE_Vec3 goal_velocity = wpe_vec3_scale(wpe_vec3_sub(goal, goal_before), 1.0f / step);
            WPE_Vec3 accel = wpe_vec3_scale(wpe_vec3_sub(goal, p), k);
            accel = wpe_vec3_sub(accel, wpe_vec3_scale(wpe_vec3_sub(velocity, goal_velocity), damp));
            accel = wpe_vec3_sub(accel, wpe_vec3_scale(velocity, drag));
            accel.y -= spring->gravity;
            if (wind && spring->wind != 0.0f && gust_k > 0.0f) {
                const float gust =
                    0.5f +
                    0.5f * sinf(gust_k * (p.x * blow.x + p.z * blow.z) / fmaxf(wpe_vec3_length(blow), 1e-6f) -
                                gust_k * wind->gust_speed * (time - (float)(steps - s) * WPE_ROPE_STEP));
                accel = wpe_vec3_add(accel, wpe_vec3_scale(blow, spring->wind * (0.3f + 0.7f * gust)));
            }
            spring->previous = p;
            spring->point = wpe__limit(
                wpe_vec3_add(wpe_vec3_add(p, wpe_vec3_scale(velocity, step)), wpe_vec3_scale(accel, h2)), o,
                goal, length, max_angle);
        }
        spring->last_origin = origin;
        spring->last_target = target;
        /* Turned (in its parent's space) from the posed direction to the tip's. */
        WPE_Mat4 inverse;
        if (!wpe_mat4_inverse(&parent, &inverse)) continue;
        const WPE_Vec3 from =
            wpe_vec3_normalize(wpe_mat4_transform_dir(&inverse, wpe_vec3_sub(target, origin)));
        const WPE_Vec3 to =
            wpe_vec3_normalize(wpe_mat4_transform_dir(&inverse, wpe_vec3_sub(spring->point, origin)));
        spring->swing = acosf(fminf(fmaxf(wpe_vec3_dot(from, to), -1.0f), 1.0f));
        t->rotation = wpe_quat_normalize(wpe_quat_mul(wpe__arc(from, to), spring->base));
        spring->written = t->rotation;
        turned = true;
    }
    return turned;
}

void wpe_spring_bone_reset(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_SpringBone* spring = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_SPRING_BONE) : NULL;
    if (spring) spring->started = false;
}
