#define WPE_LOG_MODULE "graphics"
#include <math.h>

#include "core/log.h"
#include "graphics/graphics.h"
#include "scene/scene.h"

WPE_Lightning wpe_lightning_default(void) {
    return (WPE_Lightning){.target = WPE_ENTITY_NULL,
                           .tip = wpe_vec3(0.0f, 2.0f, 0.0f),
                           .thickness = 0.04f,
                           .branches = 3,
                           .voltage = 0.5f,
                           .flicker = 0.05f,
                           .spread = 0.0f,
                           .detail = 5,
                           .color = wpe_vec4(0.45f, 0.65f, 1.0f, 0.45f),
                           .core_color = wpe_vec4(1.0f, 1.0f, 1.0f, 1.0f),
                           .seed = 0,
                           .duration = 0.0f,
                           .blend = WPE_BILLBOARD_ADDITIVE,
                           .visible = true,
                           .glow = 1.0f};
}

void wpe_lightning_update(WPE_Ecs* ecs, float dt) {
    if (!ecs || !(dt >= 0.0f)) return;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_LIGHTNING)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_Lightning* l = wpe_ecs_iter_get(&it, WPE_COMP_LIGHTNING);
        if (l->flicker > 0.0f) {
            l->time += dt;
            if (l->time >= l->flicker) {
                const float shapes = floorf(l->time / l->flicker);
                l->shape += shapes < 1e6f ? (uint32_t)shapes : 1u;
                l->time = fmodf(l->time, l->flicker);
            }
        }
        if (l->remaining > 0.0f) {
            l->remaining -= dt;
            if (!(l->remaining > 0.0f)) {
                l->remaining = 0.0f;
                l->visible = false;
            }
        }
    }
}

void wpe_lightning_strike(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_Lightning* l = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_LIGHTNING) : NULL;
    if (!l) return;
    l->shape += 1;
    l->time = 0.0f;
    l->visible = true;
    l->remaining = l->duration > 0.0f ? l->duration : 0.0f;
}

bool wpe_lightning_ends(const WPE_Ecs* ecs, WPE_Entity entity, WPE_Vec3* out_start, WPE_Vec3* out_end) {
    if (!ecs) return false;
    const WPE_Lightning* l = wpe_ecs_get_component(ecs, entity, WPE_COMP_LIGHTNING);
    const WPE_Transform* t = wpe_ecs_get_component(ecs, entity, WPE_COMP_TRANSFORM);
    if (!l || !t) return false;
    *out_start = wpe_mat4_transform_point(&t->world, wpe_vec3(0, 0, 0));
    const WPE_Transform* target =
        l->target != WPE_ENTITY_NULL ? wpe_ecs_get_component(ecs, l->target, WPE_COMP_TRANSFORM) : NULL;
    *out_end = target ? wpe_mat4_transform_point(&target->world, wpe_vec3(0, 0, 0))
                      : wpe_mat4_transform_point(&t->world, l->tip);
    return true;
}

/* ---- Shapes ----------------------------------------------------------------------------------------- */

/* A small PCG generator: every shape draws its own sequence from (seed, salt, shape). */
typedef struct wpe__Spark {
    uint64_t state;
} wpe__Spark;

static uint32_t wpe__spark_next(wpe__Spark* r) {
    const uint64_t old = r->state;
    r->state = old * UINT64_C(6364136223846793005) + UINT64_C(1442695040888963407);
    const uint32_t shifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    const uint32_t rot = (uint32_t)(old >> 59u);
    return (shifted >> rot) | (shifted << ((32u - rot) & 31u));
}

/* Uniform in [0, 1). */
static float wpe__spark_unit(wpe__Spark* r) {
    return (float)(wpe__spark_next(r) >> 8) * (1.0f / 16777216.0f);
}

/* Uniform in [-1, 1). */
static float wpe__spark_signed(wpe__Spark* r) {
    return wpe__spark_unit(r) * 2.0f - 1.0f;
}

static wpe__Spark wpe__spark_seed(uint32_t seed, uint32_t salt, uint32_t shape) {
    uint64_t h = ((uint64_t)seed << 32) ^ ((uint64_t)salt * UINT64_C(0x9E3779B97F4A7C15)) ^
                 ((uint64_t)shape * UINT64_C(0xC2B2AE3D27D4EB4F));
    h ^= h >> 33;
    h *= UINT64_C(0xFF51AFD7ED558CCD);
    h ^= h >> 33;
    wpe__Spark r = {.state = h};
    (void)wpe__spark_next(&r);
    return r;
}

/* Two unit vectors across `direction` (any length; a zero one counts as up). */
static void wpe__across(WPE_Vec3 direction, WPE_Vec3* u, WPE_Vec3* w) {
    const float length = wpe_vec3_length(direction);
    const WPE_Vec3 d = length > 1e-6f ? wpe_vec3_scale(direction, 1.0f / length) : wpe_vec3(0, 1, 0);
    const WPE_Vec3 helper = fabsf(d.y) < 0.9f ? wpe_vec3(0, 1, 0) : wpe_vec3(1, 0, 0);
    *u = wpe_vec3_normalize(wpe_vec3_cross(d, helper));
    *w = wpe_vec3_cross(d, *u);
}

/* One bolt of 2^detail pieces from `a` to `b` into points[0..2^detail]: the middle of every piece pushed
 * aside by up to `jag` of the piece's length, from the whole line down to the smallest pieces. */
static void wpe__bolt(wpe__Spark* r, WPE_Vec3 a, WPE_Vec3 b, uint32_t detail, float jag, WPE_Vec3* points) {
    const uint32_t n = 1u << detail;
    points[0] = a;
    points[n] = b;
    WPE_Vec3 u, w;
    wpe__across(wpe_vec3_sub(b, a), &u, &w);
    for (uint32_t step = n / 2; step >= 1; step /= 2) {
        for (uint32_t i = step; i < n; i += 2 * step) {
            const WPE_Vec3 from = points[i - step], to = points[i + step];
            const float push = wpe_vec3_length(wpe_vec3_sub(to, from)) * jag;
            const WPE_Vec3 offset = wpe_vec3_add(wpe_vec3_scale(u, wpe__spark_signed(r)),
                                                 wpe_vec3_scale(w, wpe__spark_signed(r)));
            points[i] =
                wpe_vec3_add(wpe_vec3_scale(wpe_vec3_add(from, to), 0.5f), wpe_vec3_scale(offset, push));
        }
    }
}

static uint32_t wpe__clamp_u32(uint32_t value, uint32_t low, uint32_t high) {
    return value < low ? low : (value > high ? high : value);
}

uint32_t wpe_lightning_build(const WPE_Lightning* lightning, uint32_t salt, WPE_Vec3 start, WPE_Vec3 end,
                             WPE_Vec3* points, WPE_LightningBolt* bolts) {
    if (!lightning || !points || !bolts) return 0;
    wpe__Spark r = wpe__spark_seed(lightning->seed, salt, lightning->shape);
    const float voltage = fminf(fmaxf(lightning->voltage, 0.0f), 1.0f);
    const float jag = 0.2f + 0.3f * voltage;
    const float bright = 0.55f + 0.45f * voltage;
    const uint32_t detail = wpe__clamp_u32(lightning->detail, 1, WPE_LIGHTNING_MAX_DETAIL);
    const uint32_t branches = wpe__clamp_u32(lightning->branches, 0, WPE_LIGHTNING_MAX_BRANCHES);

    if (lightning->spread > 0.0f) {
        /* A point in the ball around the end (rejection sampling, then the last try pulled in). */
        WPE_Vec3 offset = wpe_vec3(0, 0, 0);
        for (int tries = 0; tries < 8; ++tries) {
            offset = wpe_vec3(wpe__spark_signed(&r), wpe__spark_signed(&r), wpe__spark_signed(&r));
            if (wpe_vec3_length_sq(offset) <= 1.0f) break;
            if (tries == 7) offset = wpe_vec3_scale(offset, 0.5f);
        }
        end = wpe_vec3_add(end, wpe_vec3_scale(offset, lightning->spread));
    }

    wpe__bolt(&r, start, end, detail, jag, points);
    bolts[0] = (WPE_LightningBolt){.first = 0,
                                   .count = (1u << detail) + 1u,
                                   .width = 1.0f,
                                   .brightness = bright * (0.75f + 0.25f * wpe__spark_unit(&r)),
                                   .tapers = false};
    uint32_t used = bolts[0].count;
    uint32_t count = 1;
    uint32_t details[1 + WPE_LIGHTNING_MAX_BRANCHES] = {detail};
    for (uint32_t b = 0; b < branches; ++b) {
        /* Mostly off the main bolt; sometimes off a fork, which forks again. */
        uint32_t parent = 0;
        if (count > 1 && wpe__spark_unit(&r) < 0.3f) parent = 1 + wpe__spark_next(&r) % (count - 1);
        const WPE_LightningBolt* from = &bolts[parent];
        const uint32_t pieces = from->count - 1;
        const uint32_t low = pieces * 15 / 100, high = pieces * 80 / 100;
        const uint32_t k = low + (high > low ? wpe__spark_next(&r) % (high - low) : 0);
        const WPE_Vec3* p = &points[from->first];
        const WPE_Vec3 origin = p[k];
        const WPE_Vec3 tangent = wpe_vec3_sub(p[k + 1], p[k > 0 ? k - 1 : k]);
        const float reach = wpe_vec3_length(wpe_vec3_sub(p[pieces], p[0]));
        WPE_Vec3 u, w;
        wpe__across(tangent, &u, &w);
        const WPE_Vec3 ahead =
            wpe_vec3_length(tangent) > 1e-6f ? wpe_vec3_normalize(tangent) : wpe_vec3(0, 1, 0);
        const WPE_Vec3 away =
            wpe_vec3_add(wpe_vec3_scale(u, wpe__spark_signed(&r)), wpe_vec3_scale(w, wpe__spark_signed(&r)));
        const WPE_Vec3 direction = wpe_vec3_normalize(wpe_vec3_add(ahead, wpe_vec3_scale(away, 1.2f)));
        const float length = reach * (0.25f + 0.3f * wpe__spark_unit(&r));
        const uint32_t fork_detail = details[parent] > 1 ? details[parent] - 1 : 1;
        wpe__bolt(&r, origin, wpe_vec3_add(origin, wpe_vec3_scale(direction, length)), fork_detail, jag,
                  &points[used]);
        bolts[count] =
            (WPE_LightningBolt){.first = used,
                                .count = (1u << fork_detail) + 1u,
                                .width = from->width * 0.7f,
                                .brightness = from->brightness * (0.75f + 0.2f * wpe__spark_unit(&r)),
                                .tapers = true};
        details[count] = fork_detail;
        used += bolts[count].count;
        ++count;
    }
    return count;
}
