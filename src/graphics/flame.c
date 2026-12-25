#define WPE_LOG_MODULE "graphics"
#include <math.h>
#include <string.h>

#include "graphics/billboard_internal.h"
#include "graphics/graphics.h"
#include "graphics/scene_render.h"
#include "scene/scene.h"

/* Meters a second the air moves a flame with `wind` 1 per meter of the wind's strength (a breeze of 0.25 m:
 * 1 m/s, which leans a flame rising at 2.5 m/s about 20 degrees). */
#define WPE__FLAME_WIND 4.0f
/* Moving more than this in one update is a jump (a teleport, a respawn): the flame goes along whole. */
#define WPE__FLAME_JUMP 3.0f
/* The least a flame stands, as a share of its height, when its source outruns it upwards. */
#define WPE__FLAME_LEAST_RISE 0.35f
/* How many times its middle line is smoothed. */
#define WPE__FLAME_SMOOTHING 6
/* `rise` wraps here (meters), before the noise loses its fine steps. */
#define WPE__FLAME_RISE_WRAP 16384.0f

WPE_Flame wpe_flame_default(void) {
    return (WPE_Flame){.height = 1.0f,
                       .width = 0.5f,
                       .strength = 1.0f,
                       .speed = 2.5f,
                       .trail = 0.5f,
                       .wind = 1.0f,
                       .turbulence = 0.6f,
                       .tongues = 3.0f,
                       .soft = 0.15f,
                       .core_color = wpe_vec4(1.0f, 0.95f, 0.65f, 1.0f),
                       .color = wpe_vec4(1.0f, 0.55f, 0.12f, 1.0f),
                       .edge_color = wpe_vec4(0.75f, 0.16f, 0.05f, 0.9f),
                       .seed = 0,
                       .blend = WPE_BILLBOARD_ALPHA,
                       .visible = true,
                       .glow = 1.0f};
}

void wpe__flame_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    (void)entity;
    (void)user_data;
    WPE_Flame* f = component;
    f->sample_count = 0;
    f->placed = false;
    f->rise = 0.0f;
}

/* ---- Where it was ---------------------------------------------------------------------------------------
 */

/* Seconds from the root to the tip: how long ago the source was where the tip hangs from. */
static float wpe__flame_life(const WPE_Flame* f) {
    return f->speed > 1e-3f ? fminf(f->height / f->speed, WPE_FLAME_MAX_LIFE) : WPE_FLAME_MAX_LIFE;
}

/* The air's velocity at a point (m/s): the wind with its gusts rolling along it. */
static WPE_Vec3 wpe__flame_air(const WPE_WindSettings* wind, WPE_Vec3 p) {
    if (!wind || !(wind->strength > 0.0f)) return wpe_vec3(0, 0, 0);
    const float length = sqrtf(wind->direction.x * wind->direction.x + wind->direction.y * wind->direction.y);
    if (!(length > 1e-6f)) return wpe_vec3(0, 0, 0);
    const float dx = wind->direction.x / length, dz = wind->direction.y / length;
    const float k = 6.2831853f / fmaxf(wind->gust_size, 0.01f);
    const float gust = 0.5f + 0.5f * sinf(k * (p.x * dx + p.z * dz) - k * wind->gust_speed * wind->time);
    const float speed = wind->strength * WPE__FLAME_WIND * (0.3f + 0.7f * gust);
    return wpe_vec3(dx * speed, 0.0f, dz * speed);
}

void wpe_flame_update(WPE_Ecs* ecs, float dt, const WPE_WindSettings* wind) {
    if (!ecs || !(dt >= 0.0f) || !isfinite(dt)) return;
    WPE_EcsIter it = wpe_ecs_query(
        ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_FLAME) | WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_Flame* f = wpe_ecs_iter_get(&it, WPE_COMP_FLAME);
        const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        const WPE_Vec3 at = wpe_mat4_transform_point(&t->world, wpe_vec3(0, 0, 0));
        if (f->placed) {
            const WPE_Vec3 moved = wpe_vec3_sub(at, f->last);
            if (wpe_vec3_length(moved) > WPE__FLAME_JUMP) {
                for (uint32_t i = 0; i < f->sample_count; ++i)
                    f->samples[i].position = wpe_vec3_add(f->samples[i].position, moved);
            }
        }
        f->last = at;
        f->placed = true;
        if (!(dt > 0.0f)) continue;
        f->rise = fmodf(f->rise + f->speed * dt, WPE__FLAME_RISE_WRAP);
        /* What left the source earlier has drifted with the air since. */
        const WPE_Vec3 drift = wpe_vec3_scale(wpe__flame_air(wind, at), dt);
        for (uint32_t i = 0; i < f->sample_count; ++i) {
            f->samples[i].age += dt;
            f->samples[i].drift = wpe_vec3_add(f->samples[i].drift, drift);
        }
        /* One sample past the tip's age is kept: the tip lies between it and the one before. */
        const float life = wpe__flame_life(f);
        while (f->sample_count > 1 && f->samples[f->sample_count - 2].age >= life)
            --f->sample_count;
        /* Samples close enough that all of them reach from the root past the tip. */
        const float gap = life / (float)(WPE_FLAME_SAMPLES - 3);
        if (f->sample_count > 0 && f->samples[0].age < gap) continue;
        if (f->sample_count == WPE_FLAME_SAMPLES) --f->sample_count;
        memmove(&f->samples[1], &f->samples[0], f->sample_count * sizeof f->samples[0]);
        f->samples[0] = (WPE_FlameSample){.position = at};
        ++f->sample_count;
    }
}

/* How far from the source now something hangs that left it `age` seconds ago, apart from having risen. */
static WPE_Vec3 wpe__flame_lag(const WPE_Flame* f, WPE_Vec3 now, float age) {
    WPE_FlameSample newer = {.position = now};
    WPE_FlameSample older = newer;
    float t = 0.0f;
    for (uint32_t i = 0; i < f->sample_count; ++i) {
        older = f->samples[i];
        if (older.age >= age) {
            const float span = older.age - newer.age;
            t = span > 1e-6f ? (age - newer.age) / span : 1.0f;
            break;
        }
        newer = older; /* (Older than all that is known: the oldest counts.) */
    }
    const WPE_Vec3 moved = wpe_vec3_sub(wpe_vec3_lerp(newer.position, older.position, t), now);
    const WPE_Vec3 drift = wpe_vec3_lerp(newer.drift, older.drift, t);
    return wpe_vec3_add(wpe_vec3_scale(moved, f->trail), wpe_vec3_scale(drift, f->wind));
}

bool wpe_flame_spine(const WPE_Flame* flame, const WPE_Mat4* world, WPE_Vec3 out_points[WPE_FLAME_POINTS],
                     float* out_width) {
    if (!flame || !world || !out_points || !out_width) return false;
    const float strength = fminf(fmaxf(flame->strength, 0.0f), 1.0f);
    const float tall = wpe_vec3_length(wpe_vec3(world->m[1][0], world->m[1][1], world->m[1][2]));
    const float wide = wpe_vec3_length(wpe_vec3(world->m[0][0], world->m[0][1], world->m[0][2]));
    /* Dying down it gets low first, then thin. */
    const float height = flame->height * tall * strength;
    const float width = flame->width * wide * sqrtf(strength);
    *out_width = width;
    if (!(height > 0.0f) || !(width > 0.0f)) return false;
    const WPE_Vec3 now = wpe_mat4_transform_point(world, wpe_vec3(0, 0, 0));
    const float life = wpe__flame_life(flame) * strength;
    /* The foot is round: it reaches a little below the source. */
    const float foot = fminf(0.3f * width, 0.3f * height);
    for (uint32_t i = 0; i < WPE_FLAME_POINTS; ++i) {
        const float v = (float)i / (float)(WPE_FLAME_POINTS - 1);
        const float up = -foot + (height + foot) * v;
        WPE_Vec3 offset = wpe__flame_lag(flame, now, life * v);
        /* Jumping up it flattens but never turns over; falling it streams up. */
        const float least = (WPE__FLAME_LEAST_RISE - 1.0f) * height * v;
        if (offset.y < least) offset.y = least;
        out_points[i] = wpe_vec3(now.x + offset.x, now.y + offset.y + up, now.z + offset.z);
    }
    /* A sharp turn leaves a corner in its path; fire rounds it off. (The ends stay.) */
    for (int pass = 0; pass < WPE__FLAME_SMOOTHING; ++pass) {
        WPE_Vec3 before = out_points[0];
        for (uint32_t i = 1; i + 1 < WPE_FLAME_POINTS; ++i) {
            const WPE_Vec3 here = out_points[i];
            const WPE_Vec3 middle = wpe_vec3_scale(wpe_vec3_add(before, out_points[i + 1]), 0.5f);
            out_points[i] = wpe_vec3_lerp(here, middle, 0.5f);
            before = here;
        }
    }
    return true;
}

/* ---- Shader ---------------------------------------------------------------------------------------------
 */

/* Varying layout. */
enum {
    WPE__FV_ACROSS = 0,   /* -1..1 across the ribbon */
    WPE__FV_UP = 1,       /* 0 at the foot .. 1 at the tip */
    WPE__FV_DISTANCE = 2, /* View distance (fog) */
    WPE__FV_WORLD_Y = 3,  /* World height (height fog) */
    WPE__FV_COUNT = 4,
};

static float wpe__flame_lattice(int32_t x, int32_t y, uint32_t seed) {
    uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u ^ seed * 0xCB1AB31Fu;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

/* Smooth value noise, 0..1. */
static float wpe__flame_noise(float x, float y, uint32_t seed) {
    const float fx = floorf(x), fy = floorf(y);
    const int32_t ix = (int32_t)fx, iy = (int32_t)fy;
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    const float a = wpe__flame_lattice(ix, iy, seed), b = wpe__flame_lattice(ix + 1, iy, seed);
    const float c = wpe__flame_lattice(ix, iy + 1, seed), d = wpe__flame_lattice(ix + 1, iy + 1, seed);
    const float low = a + (b - a) * tx, high = c + (d - c) * tx;
    return low + (high - low) * ty;
}

float wpe__flame_heat(const wpe__FlameUniforms* u, float across, float up) {
    if (!(up > 0.0f) || !(up < 1.0f)) return -1.0f;
    const float body = across * WPE__FLAME_MARGIN; /* -1..1 is the flame's width at its widest. */
    /* Meters over the tongues' size; tongues are taller than wide, and what they are made of rises. */
    const float cells = u->tongues;
    const float x = 0.5f * body * cells;
    const float y = (up * u->aspect - u->risen) * cells * 0.42f;
    /* The whole flame sways, and what is in it winds from side to side, more toward the tip. */
    const float sway = (wpe__flame_noise(0.5f, y * 0.7f, u->seed ^ 0x51u) - 0.5f) * 1.3f;
    const float wind = (wpe__flame_noise(x * 0.8f, y * 1.3f, u->seed ^ 0xA7u) - 0.5f) * 1.5f;
    const float off = fabsf(body - (sway + wind) * u->turbulence * up);
    /* A drop: round at the foot, widest a fifth up, drawn out to a point. */
    const float belly = 0.2f;
    float outline;
    if (up < belly) {
        const float k = 1.0f - up / belly;
        outline = sqrtf(1.0f - k * k);
    } else {
        const float k = (up - belly) / (1.0f - belly);
        outline = (1.0f - k) * (1.0f + 0.3f * k);
    }
    /* Tongues: the noise eats into it and pushes it out, hardly at the foot and deep near the tip, where
     * pieces come loose. */
    const float bite = 0.7f * wpe__flame_noise(x + 13.7f, y, u->seed) +
                       0.3f * wpe__flame_noise(x * 2.1f + 5.1f, y * 2.1f, u->seed ^ 0x9Du);
    return outline - off - u->turbulence * (0.25f + 1.9f * up) * (bite - 0.4f);
}

static void wpe__flame_vs(const void* uniforms, const void* vertex, WPE_Vec4* out_position, float* out) {
    const wpe__FlameUniforms* u = uniforms;
    const wpe__FlameVertex* v = vertex;
    *out_position =
        wpe_mat4_mul_vec4(&u->view_projection, wpe_vec4(v->position.x, v->position.y, v->position.z, 1.0f));
    out[WPE__FV_ACROSS] = v->across;
    out[WPE__FV_UP] = v->up;
    out[WPE__FV_DISTANCE] = wpe_vec3_length(wpe_vec3_sub(u->camera_position, v->position));
    out[WPE__FV_WORLD_Y] = v->position.y;
}

/* 0 below `edge`, 1 above it, going over within `soft` around it. */
static float wpe__flame_step(float edge, float soft, float x) {
    if (!(soft > 1e-4f)) return x >= edge ? 1.0f : 0.0f;
    const float t = fminf(fmaxf((x - edge) / soft + 0.5f, 0.0f), 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static bool wpe__flame_fs(const void* uniforms, const WPE_FragmentInput* in, WPE_Vec4* out_color) {
    const wpe__FlameUniforms* u = uniforms;
    const float* v = in->varyings;
    const float heat = wpe__flame_heat(u, v[WPE__FV_ACROSS], v[WPE__FV_UP]);
    if (!(heat > 0.0f)) return false;
    /* Three bands, the core low in the flame; `soft` blends them into each other and the edge into the air.
     */
    const float level = heat - 0.7f * fmaxf(v[WPE__FV_UP] - 0.15f, 0.0f);
    const float inner = wpe__flame_step(0.18f, 0.4f * u->soft, level);
    const float core = wpe__flame_step(0.55f, 0.6f * u->soft, level);
    WPE_Vec4 color;
    for (int i = 0; i < 4; ++i) {
        const float outer = u->edge_color.v[i] + (u->color.v[i] - u->edge_color.v[i]) * inner;
        color.v[i] = outer + (u->core_color.v[i] - outer) * core;
    }
    if (u->soft > 0.0f) color.w *= fminf(heat / (0.35f * u->soft), 1.0f);
    if (u->cutout ? !(color.w >= 0.5f) : !(color.w > 0.0f)) return false;
    wpe__finish_effect(&u->fog, u->additive, u->glow, v[WPE__FV_DISTANCE], v[WPE__FV_WORLD_Y], in, &color);
    if (u->cutout) color.w = 1.0f;
    *out_color = color;
    return true;
}

static const WPE_ShaderProgram wpe__flame_program = {
    .vertex = wpe__flame_vs, .fragment = wpe__flame_fs, .varying_count = WPE__FV_COUNT};

const WPE_ShaderProgram* wpe__shader_flame(void) {
    return &wpe__flame_program;
}
