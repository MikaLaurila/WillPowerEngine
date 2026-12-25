/**
 * @file bulge.c
 * @brief Bulges in the ground: collected for the shader, which bends the floors by them.
 *
 * @author WillPowerEngine Team
 */
#include <math.h>

#include "graphics/bulge_internal.h"
#include "graphics/graphics.h"

WPE_Bulge wpe_bulge_default(void) {
    return (WPE_Bulge){.shape = WPE_BULGE_RIDGE,
                       .height = 0.6f,
                       .width = 2.0f,
                       .length = 4.0f,
                       .depth = 1.0f,
                       .rough = 0.3f,
                       .visible = true};
}

/* A bulge where its entity stands; false when it moves nothing. */
static bool wpe__bulge_uniforms(const WPE_Bulge* b, const WPE_Mat4* world, WPE_BulgeUniforms* out) {
    if (!b->visible || b->height == 0.0f || !isfinite(b->height) || !(b->width > 0.0f) ||
        !(b->depth > 0.0f) || (b->shape == WPE_BULGE_RIDGE && !(b->length > 0.0f)))
        return false;
    const float x = world->m[0][0], z = world->m[0][2], length = sqrtf(x * x + z * z);
    *out = (WPE_BulgeUniforms){.center = wpe_vec3(world->m[3][0], world->m[3][1], world->m[3][2]),
                               .dir_x = length > 1e-6f ? x / length : 1.0f,
                               .dir_z = length > 1e-6f ? z / length : 0.0f,
                               .height = b->height,
                               .half_width = b->width * 0.5f,
                               .half_length = b->length * 0.5f,
                               .radius = fmaxf(b->radius, 0.0f),
                               .depth = b->depth,
                               .lean = b->lean,
                               .rough = fminf(fmaxf(b->rough, 0.0f), 1.0f),
                               .ring = b->shape == WPE_BULGE_RING};
    return true;
}

uint32_t wpe__collect_bulges(const WPE_Ecs* ecs, WPE_BulgeUniforms* out, uint32_t max) {
    uint32_t count = 0;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_BULGE) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_Transform* transform = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        WPE_BulgeUniforms bulge;
        if (wpe__bulge_uniforms(wpe_ecs_iter_get(&it, WPE_COMP_BULGE), &transform->world, &bulge) &&
            count < max)
            out[count++] = bulge;
    }
    return count;
}

uint32_t wpe__select_bulges(const WPE_BulgeUniforms* bulges, uint32_t count, const WPE_Aabb* box,
                            WPE_BulgeUniforms* out, float* out_reach) {
    uint32_t chosen = 0;
    *out_reach = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const WPE_BulgeUniforms* b = &bulges[i];
        /* A circle around the whole of it on the ground, and its depth up and down. */
        const float r = b->ring ? b->radius + b->half_width
                                : sqrtf(b->half_width * b->half_width + b->half_length * b->half_length);
        if (b->center.x + r < box->min.x || b->center.x - r > box->max.x || b->center.z + r < box->min.z ||
            b->center.z - r > box->max.z || b->center.y + b->depth < box->min.y ||
            b->center.y - b->depth > box->max.y)
            continue;
        out[chosen++] = *b;
        *out_reach += fabsf(b->height) * (1.0f + fabsf(b->lean));
    }
    return chosen;
}

float wpe_bulge_lift(const WPE_Ecs* ecs, WPE_Vec3 point) {
    if (!ecs) return 0.0f;
    float lift = 0.0f;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_BULGE) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_Transform* transform = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        WPE_BulgeUniforms bulge;
        if (wpe__bulge_uniforms(wpe_ecs_iter_get(&it, WPE_COMP_BULGE), &transform->world, &bulge))
            lift += wpe_bulge_offset(&bulge, 1, point).y;
    }
    return lift;
}
