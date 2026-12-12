#define WPE_LOG_MODULE "graphics"
#include <math.h>

#include "core/log.h"
#include "core/alloc.h"
#include "graphics/billboard_internal.h"
#include "graphics/graphics.h"
#include "scene/scene.h"

WPE_Marks wpe_marks_default(void) {
    return (WPE_Marks){.emitting = true,
                       .strength = 1.0f,
                       .width = 0.25f,
                       .color = wpe_vec4(0.05f, 0.05f, 0.05f, 0.6f),
                       .lifetime = 20.0f,
                       .fade = 10.0f,
                       .spacing = 0.5f,
                       .lift = 0.03f,
                       .capacity = 512,
                       .blend = WPE_BILLBOARD_ALPHA,
                       .visible = true};
}

/* ---- Hooks (registered in components.c) ------------------------------------------------------------- */

void wpe__marks_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    (void)entity;
    (void)user_data;
    WPE_Marks* marks = component;
    marks->samples = NULL; /* A copy of another component shares nothing. */
    marks->first = marks->count = marks->allocated = 0;
    marks->laying = false;
}

void wpe__marks_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    (void)entity;
    (void)user_data;
    WPE_Marks* marks = component;
    wpe_free(marks->samples);
    marks->samples = NULL;
    marks->first = marks->count = marks->allocated = 0;
}

/* ---- Update ----------------------------------------------------------------------------------------- */

/* The k-th sample, oldest first (only called with samples allocated: count > 0 needs them). */
static WPE_MarkSample* wpe__mark_at(WPE_Marks* marks, uint32_t k) {
    const uint32_t ring = marks->allocated > 0 ? marks->allocated : 1;
    return &marks->samples[(marks->first + k) % ring];
}

/* Drops the oldest sample; the one after it, if any, now starts its stroke. */
static void wpe__drop_oldest(WPE_Marks* marks) {
    if (marks->count == 0 || marks->allocated == 0) return;
    marks->first = (marks->first + 1) % marks->allocated;
    marks->count -= 1;
    if (marks->count > 0) wpe__mark_at(marks, 0)->joined = false;
}

static void wpe__lay(WPE_Marks* marks, WPE_Vec3 point, WPE_Vec3 up, bool joined) {
    if (marks->count == marks->allocated) wpe__drop_oldest(marks);
    *wpe__mark_at(marks, marks->count) = (WPE_MarkSample){.point = point,
                                                          .up = up,
                                                          .age = 0.0f,
                                                          .strength = marks->strength,
                                                          .joined = joined && marks->count > 0};
    marks->count += 1;
}

/* Samples for `capacity` (dropping the marks when it changed); false when out of memory. */
static bool wpe__marks_storage(WPE_Marks* marks) {
    const uint32_t capacity = marks->capacity < 1                        ? 1
                              : marks->capacity > WPE_MARKS_MAX_CAPACITY ? WPE_MARKS_MAX_CAPACITY
                                                                         : marks->capacity;
    if (marks->samples && marks->allocated == capacity) return true;
    wpe_free(marks->samples);
    marks->first = marks->count = marks->allocated = 0;
    marks->laying = false;
    marks->samples = wpe_alloc((size_t)capacity * sizeof *marks->samples);
    if (!marks->samples) {
        wpe_log_error("out of memory for %u mark samples", capacity);
        return false;
    }
    marks->allocated = capacity;
    return true;
}

WPE_Result wpe_marks_update(WPE_Ecs* ecs, float dt) {
    if (!ecs || !(dt >= 0.0f)) return WPE_RESULT_OK;
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_MARKS)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_Marks* marks = wpe_ecs_iter_get(&it, WPE_COMP_MARKS);
        /* Age, and drop the marks that have faded (the oldest are first). */
        const float gone = fmaxf(marks->lifetime, 0.0f) + fmaxf(marks->fade, 0.0f);
        for (uint32_t k = 0; k < marks->count; ++k)
            wpe__mark_at(marks, k)->age += dt;
        while (marks->count > 0 && wpe__mark_at(marks, 0)->age > gone)
            wpe__drop_oldest(marks);
        const WPE_Transform* t = wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM);
        if (!marks->emitting || !(marks->strength > 0.0f) || !t) {
            marks->laying = false;
            continue;
        }
        if (!wpe__marks_storage(marks)) {
            result = WPE_RESULT_ERROR_OUT_OF_MEMORY;
            continue;
        }
        WPE_Vec3 up = wpe_mat4_transform_dir(&t->world, wpe_vec3(0, 1, 0));
        const float length = wpe_vec3_length(up);
        up = length > 1e-6f ? wpe_vec3_scale(up, 1.0f / length) : wpe_vec3(0, 1, 0);
        const WPE_Vec3 point = wpe_vec3_add(wpe_mat4_transform_point(&t->world, wpe_vec3(0, 0, 0)),
                                            wpe_vec3_scale(up, marks->lift));
        if (!marks->laying || marks->count == 0) {
            wpe__lay(marks, point, up, false);
        } else {
            const float step =
                wpe_vec3_length(wpe_vec3_sub(point, wpe__mark_at(marks, marks->count - 1)->point));
            if (step > WPE_MARKS_JUMP) {
                wpe__lay(marks, point, up, false);
            } else if (step >= fmaxf(marks->spacing, 0.01f)) {
                wpe__lay(marks, point, up, true);
            }
        }
        marks->laying = true;
    }
    return result;
}

void wpe_marks_clear(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_Marks* marks = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_MARKS) : NULL;
    if (!marks) return;
    marks->first = marks->count = 0;
    marks->laying = false;
}
