#define WPE_LOG_MODULE "graphics"
#include <math.h>

#include "core/log.h"
#include "graphics/graphics.h"
#include "graphics/scene_render.h"
#include "scene/scene.h"

#define WPE__CLOTH_MAX_STEPS 8u
/* A cloth whose entity moved further than this in a frame (beyond its own size) jumped: laid out again. */
#define WPE__CLOTH_JUMP 5.0f
/* m/s^2 the wind pushes a cloth with `wind` 1 squarely facing it, per meter of the wind's strength. */
#define WPE__CLOTH_WIND_PUSH 24.0f
/* The share of the wind's push along the wind whatever way the cloth faces (drag: it streams out). */
#define WPE__CLOTH_DRAG 0.6f
/* Passes over the spacing links each step. */
#define WPE__CLOTH_ITERATIONS 6u

WPE_Cloth wpe_cloth_default(void) {
    return (WPE_Cloth){.width = 1.0f,
                       .height = 1.4f,
                       .columns = 10,
                       .rows = 12,
                       .pin = WPE_CLOTH_PIN_TOP,
                       .color = wpe_vec4(0.9f, 0.88f, 0.82f, 1.0f),
                       .image = WPE_ASSET_NONE,
                       .gravity = 9.81f,
                       .wind = 1.0f,
                       .damping = 0.4f,
                       .stiffness = 0.3f,
                       .collider = WPE_ENTITY_NULL,
                       .collider_radius = 0.5f,
                       .blend = WPE_BILLBOARD_CUTOUT,
                       .lit = true,
                       .visible = true};
}

static uint32_t wpe__side(uint32_t n) {
    return n < 2u ? 2u : n > WPE_CLOTH_MAX_SIDE ? WPE_CLOTH_MAX_SIDE : n;
}

bool wpe_cloth_pinned(const WPE_Cloth* cloth, uint32_t column, uint32_t row) {
    const uint32_t columns = wpe__side(cloth->columns);
    switch (cloth->pin) {
    case WPE_CLOTH_PIN_TOP_CORNERS:
        return row == 0 && (column == 0 || column + 1u == columns);
    case WPE_CLOTH_PIN_LEFT:
        return column == 0;
    case WPE_CLOTH_PIN_TOP:
    default:
        return row == 0;
    }
}

/* Point (column, row) at rest, in the entity's space. */
static WPE_Vec3 wpe__rest(const WPE_Cloth* cloth, uint32_t column, uint32_t row) {
    const float u = (float)column / (float)(wpe__side(cloth->columns) - 1u);
    const float v = (float)row / (float)(wpe__side(cloth->rows) - 1u);
    const float left = cloth->pin == WPE_CLOTH_PIN_LEFT ? 0.0f : -0.5f * cloth->width;
    return wpe_vec3(left + u * cloth->width, -v * cloth->height, 0.0f);
}

static uint32_t wpe__layout(const WPE_Cloth* cloth) {
    return wpe__side(cloth->columns) | wpe__side(cloth->rows) << 8 | (uint32_t)cloth->pin << 16;
}

static void wpe__lay_out(WPE_Cloth* cloth, const WPE_Mat4* world) {
    const uint32_t columns = wpe__side(cloth->columns), rows = wpe__side(cloth->rows);
    for (uint32_t r = 0; r < rows; ++r) {
        for (uint32_t c = 0; c < columns; ++c) {
            const uint32_t i = r * columns + c;
            cloth->points[i] = wpe_mat4_transform_point(world, wpe__rest(cloth, c, r));
            cloth->previous[i] = cloth->points[i];
        }
    }
    cloth->point_count = columns * rows;
    cloth->layout = wpe__layout(cloth);
    cloth->last_world = *world;
    cloth->pending = 0.0f;
}

/* Holds points a and b `rest` apart by `strength` (0..1 of the error), pinned points unmoved. */
static void wpe__link(WPE_Cloth* cloth, const bool* pinned, uint32_t a, uint32_t b, float rest,
                      float strength) {
    if (pinned[a] && pinned[b]) return;
    const WPE_Vec3 d = wpe_vec3_sub(cloth->points[b], cloth->points[a]);
    const float length = wpe_vec3_length(d);
    if (!(length > 1e-9f)) return;
    const WPE_Vec3 fix = wpe_vec3_scale(d, strength * (length - rest) / length);
    if (pinned[a]) {
        cloth->points[b] = wpe_vec3_sub(cloth->points[b], fix);
    } else if (pinned[b]) {
        cloth->points[a] = wpe_vec3_add(cloth->points[a], fix);
    } else {
        cloth->points[a] = wpe_vec3_add(cloth->points[a], wpe_vec3_scale(fix, 0.5f));
        cloth->points[b] = wpe_vec3_sub(cloth->points[b], wpe_vec3_scale(fix, 0.5f));
    }
}

/* The cloth's normal at a point, from its neighbours (not normalized; zero when they meet). */
static WPE_Vec3 wpe__normal_at(const WPE_Cloth* cloth, uint32_t columns, uint32_t rows, uint32_t c,
                               uint32_t r) {
    const WPE_Vec3* p = cloth->points;
    const WPE_Vec3 across =
        wpe_vec3_sub(p[r * columns + (c + 1u < columns ? c + 1u : c)], p[r * columns + (c > 0 ? c - 1u : c)]);
    const WPE_Vec3 down =
        wpe_vec3_sub(p[(r + 1u < rows ? r + 1u : r) * columns + c], p[(r > 0 ? r - 1u : r) * columns + c]);
    return wpe_vec3_cross(across, down);
}

static void wpe__step(WPE_Cloth* cloth, const WPE_Mat4* world, const WPE_WindSettings* wind, float time,
                      const WPE_Vec3* sphere) {
    const float h = WPE_ROPE_STEP;
    const uint32_t columns = wpe__side(cloth->columns), rows = wpe__side(cloth->rows);
    const uint32_t count = columns * rows;
    bool pinned[WPE_CLOTH_MAX_SIDE * WPE_CLOTH_MAX_SIDE];
    for (uint32_t r = 0; r < rows; ++r)
        for (uint32_t c = 0; c < columns; ++c)
            pinned[r * columns + c] = wpe_cloth_pinned(cloth, c, r);

    /* The wind: along its direction, gusting as the meshes' and ropes' do, plus a flutter by point. */
    WPE_Vec3 blow = wpe_vec3(0, 0, 0);
    float gust_k = 0.0f, flutter = 0.0f;
    if (wind && cloth->wind != 0.0f && wind->strength > 0.0f) {
        const float length =
            sqrtf(wind->direction.x * wind->direction.x + wind->direction.y * wind->direction.y);
        if (length > 1e-6f) {
            blow = wpe_vec3_scale(wpe_vec3(wind->direction.x / length, 0.0f, wind->direction.y / length),
                                  cloth->wind * wind->strength * WPE__CLOTH_WIND_PUSH);
            gust_k = 6.2831853f / fmaxf(wind->gust_size, 0.01f);
            flutter = fminf(fmaxf(wind->flutter, 0.0f), 1.0f);
        }
    }
    const float blow_length = wpe_vec3_length(blow);
    const float keep = powf(1.0f - fminf(fmaxf(cloth->damping, 0.0f), 0.999f), h);
    for (uint32_t r = 0; r < rows; ++r) {
        for (uint32_t c = 0; c < columns; ++c) {
            const uint32_t i = r * columns + c;
            if (pinned[i]) continue;
            const WPE_Vec3 p = cloth->points[i];
            WPE_Vec3 accel = wpe_vec3(0.0f, -cloth->gravity, 0.0f);
            if (blow_length > 0.0f) {
                const WPE_Vec3 dir = wpe_vec3_scale(blow, 1.0f / blow_length);
                const float gust = 0.5f + 0.5f * sinf(gust_k * (p.x * dir.x + p.z * dir.z) -
                                                      gust_k * wind->gust_speed * time);
                const float wobble = flutter * sinf(time * 9.1f + (float)c * 1.7f + (float)r * 2.3f);
                const float strength = 0.3f + 0.7f * gust + 0.5f * wobble;
                /* Squarely facing the wind it is pushed hardest; edge-on it only drags. */
                const WPE_Vec3 n = wpe_vec3_normalize(wpe__normal_at(cloth, columns, rows, c, r));
                const float facing = wpe_vec3_dot(n, dir);
                const WPE_Vec3 push = wpe_vec3_add(wpe_vec3_scale(n, facing * (1.0f - WPE__CLOTH_DRAG)),
                                                   wpe_vec3_scale(dir, WPE__CLOTH_DRAG));
                accel = wpe_vec3_add(accel, wpe_vec3_scale(push, blow_length * strength));
            }
            const WPE_Vec3 velocity = wpe_vec3_scale(wpe_vec3_sub(p, cloth->previous[i]), keep);
            cloth->previous[i] = p;
            cloth->points[i] = wpe_vec3_add(wpe_vec3_add(p, velocity), wpe_vec3_scale(accel, h * h));
        }
    }
    for (uint32_t r = 0; r < rows; ++r) {
        for (uint32_t c = 0; c < columns; ++c) {
            const uint32_t i = r * columns + c;
            if (!pinned[i]) continue;
            cloth->previous[i] = cloth->points[i];
            cloth->points[i] = wpe_mat4_transform_point(world, wpe__rest(cloth, c, r));
        }
    }
    /* The spacing links (across, down and both diagonals) and, `stiffness` firm, bending links two apart. */
    WPE_Vec3 axis_x, axis_y;
    axis_x = wpe_mat4_transform_dir(world, wpe_vec3(1, 0, 0));
    axis_y = wpe_mat4_transform_dir(world, wpe_vec3(0, 1, 0));
    const float dx = cloth->width / (float)(columns - 1u) * wpe_vec3_length(axis_x);
    const float dy = cloth->height / (float)(rows - 1u) * wpe_vec3_length(axis_y);
    const float diagonal = sqrtf(dx * dx + dy * dy);
    const float bend = 0.5f * fminf(fmaxf(cloth->stiffness, 0.0f), 1.0f);
    for (uint32_t pass = 0; pass < WPE__CLOTH_ITERATIONS; ++pass) {
        for (uint32_t r = 0; r < rows; ++r) {
            for (uint32_t c = 0; c < columns; ++c) {
                const uint32_t i = r * columns + c;
                if (c + 1u < columns) wpe__link(cloth, pinned, i, i + 1u, dx, 1.0f);
                if (r + 1u < rows) wpe__link(cloth, pinned, i, i + columns, dy, 1.0f);
                if (c + 1u < columns && r + 1u < rows) {
                    wpe__link(cloth, pinned, i, i + columns + 1u, diagonal, 0.5f);
                    wpe__link(cloth, pinned, i + 1u, i + columns, diagonal, 0.5f);
                }
                if (bend > 0.0f) {
                    if (c + 2u < columns) wpe__link(cloth, pinned, i, i + 2u, 2.0f * dx, bend);
                    if (r + 2u < rows) wpe__link(cloth, pinned, i, i + 2u * columns, 2.0f * dy, bend);
                }
            }
        }
    }
    if (sphere && cloth->collider_radius > 0.0f) {
        for (uint32_t i = 0; i < count; ++i) {
            if (pinned[i]) continue;
            const WPE_Vec3 d = wpe_vec3_sub(cloth->points[i], *sphere);
            const float distance = wpe_vec3_length(d);
            if (distance < cloth->collider_radius && distance > 1e-6f)
                cloth->points[i] =
                    wpe_vec3_add(*sphere, wpe_vec3_scale(d, cloth->collider_radius / distance));
        }
    }
}

static WPE_Mat4 wpe__lerp_matrix(const WPE_Mat4* a, const WPE_Mat4* b, float t) {
    WPE_Mat4 m;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            m.m[c][r] = a->m[c][r] + (b->m[c][r] - a->m[c][r]) * t;
    return m;
}

void wpe_cloth_update(WPE_Ecs* ecs, float dt, const WPE_WindSettings* wind) {
    if (!ecs || !(dt >= 0.0f) || !isfinite(dt)) return;
    const float time = wind ? wind->time : 0.0f;
    WPE_EcsIter it = wpe_ecs_query(
        ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_CLOTH) | WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_Cloth* cloth = wpe_ecs_iter_get(&it, WPE_COMP_CLOTH);
        const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        const WPE_Mat4 world = t->world;
        const WPE_Vec3 now = wpe_vec3(world.m[3][0], world.m[3][1], world.m[3][2]);
        const WPE_Vec3 before =
            wpe_vec3(cloth->last_world.m[3][0], cloth->last_world.m[3][1], cloth->last_world.m[3][2]);
        const float reach = fmaxf(cloth->width, cloth->height) + WPE__CLOTH_JUMP;
        if (cloth->point_count == 0 || cloth->layout != wpe__layout(cloth) ||
            !(wpe_vec3_length(wpe_vec3_sub(now, before)) < reach))
            wpe__lay_out(cloth, &world);
        WPE_Vec3 sphere = wpe_vec3(0, 0, 0);
        bool pushed = false;
        if (cloth->collider != WPE_ENTITY_NULL && wpe_ecs_is_alive(ecs, cloth->collider)) {
            const WPE_Transform* c = wpe_ecs_get_component(ecs, cloth->collider, WPE_COMP_TRANSFORM);
            if (c) {
                sphere = wpe_vec3(c->world.m[3][0], c->world.m[3][1], c->world.m[3][2]);
                pushed = true;
            }
        }
        cloth->pending += dt;
        /* (A hair over, so frames of whole steps, 1/60 s, don't lose one to rounding.) */
        uint32_t steps = (uint32_t)((cloth->pending + WPE_ROPE_STEP * 1e-3f) / WPE_ROPE_STEP);
        cloth->pending -= (float)steps * WPE_ROPE_STEP;
        if (steps > WPE__CLOTH_MAX_STEPS) steps = WPE__CLOTH_MAX_STEPS;
        const WPE_Mat4 from = cloth->last_world;
        for (uint32_t s = 1; s <= steps; ++s) {
            const WPE_Mat4 at = wpe__lerp_matrix(&from, &world, (float)s / (float)steps);
            wpe__step(cloth, &at, wind, time - (float)(steps - s) * WPE_ROPE_STEP, pushed ? &sphere : NULL);
        }
        cloth->last_world = world;
    }
}

void wpe_cloth_reset(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_Cloth* cloth = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_CLOTH) : NULL;
    if (cloth) cloth->point_count = 0;
}
