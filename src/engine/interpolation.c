#define WPE_LOG_MODULE "engine"
#include "engine/interpolation.h"

#include <math.h>
#include <string.h>

#include "core/alloc.h"
#include "core/log.h"
#include "scene/scene.h"

static uint32_t wpe__index(WPE_Entity entity) {
    return entity & (WPE_ECS_MAX_ENTITIES - 1u);
}

static wpe__InterpPose wpe__pose_of(const WPE_Transform* t) {
    return (wpe__InterpPose){.position = t->position, .rotation = t->rotation, .scale = t->scale};
}

static bool wpe__same_vec3(WPE_Vec3 a, WPE_Vec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

static bool wpe__same_quat(WPE_Quat a, WPE_Quat b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

static bool wpe__same_pose(const wpe__InterpPose* a, const wpe__InterpPose* b) {
    return wpe__same_vec3(a->position, b->position) && wpe__same_quat(a->rotation, b->rotation) &&
           wpe__same_vec3(a->scale, b->scale);
}

void wpe__interp_free(wpe__Interpolation* interp) {
    wpe_free(interp->before);
    wpe_free(interp->entries);
    wpe_free(interp->skipped);
    *interp = (wpe__Interpolation){0};
}

void wpe__interp_clear(wpe__Interpolation* interp) {
    interp->entry_count = 0;
    interp->skipped_count = 0;
    interp->snapped = false;
}

void wpe__interp_snapshot(wpe__Interpolation* interp, WPE_Ecs* ecs) {
    interp->snapped = false;
    WPE_EcsPoolView view;
    if (wpe_ecs_pool_view(ecs, WPE_COMP_TRANSFORM, &view) != WPE_RESULT_OK) return;
    uint32_t highest = 0;
    for (uint32_t i = 0; i < view.count; ++i) {
        const uint32_t index = wpe__index(view.entities[i]);
        if (index > highest) highest = index;
    }
    if (view.count > 0 && highest >= interp->before_capacity) {
        uint32_t capacity = interp->before_capacity ? interp->before_capacity : 256u;
        while (capacity <= highest)
            capacity *= 2u;
        wpe__InterpBefore* grown = wpe_realloc(interp->before, (size_t)capacity * sizeof *grown);
        if (!grown) {
            wpe_log_error("render interpolation: out of memory for %u entities; this frame isn't blended",
                          capacity);
            return;
        }
        interp->before = grown;
        interp->before_capacity = capacity;
    }
    /* Stale slots are told apart by their entity (a slot without a transform now keeps an old one, which no
     * longer matches any living entity's handle, or matches one whose transform was removed: then it isn't
     * found in the pool at collect time anyway). */
    if (interp->before_capacity > 0)
        memset(interp->before, 0, (size_t)interp->before_capacity * sizeof *interp->before);
    for (uint32_t i = 0; i < view.count; ++i) {
        const WPE_Entity entity = view.entities[i];
        const WPE_Transform* t = (const WPE_Transform*)((const char*)view.data + (size_t)i * view.stride);
        interp->before[wpe__index(entity)] = (wpe__InterpBefore){
            .entity = entity, .parent = wpe_scene_get_parent(ecs, entity), .pose = wpe__pose_of(t)};
    }
    interp->snapped = true;
}

static bool wpe__skipped(const wpe__Interpolation* interp, WPE_Entity entity) {
    for (uint32_t i = 0; i < interp->skipped_count; ++i)
        if (interp->skipped[i] == entity) return true;
    return false;
}

/* Whether a step from `a` to `b` is a jump to show at once rather than a move to blend. */
static bool wpe__jumped(const wpe__InterpPose* a, const wpe__InterpPose* b, double step_seconds) {
    const float reach = WPE__INTERP_JUMP_SPEED * (float)step_seconds;
    if (!(wpe_vec3_length_sq(wpe_vec3_sub(b->position, a->position)) <= reach * reach)) return true;
    const WPE_Quat qa = wpe_quat_normalize(a->rotation), qb = wpe_quat_normalize(b->rotation);
    const float dot = fabsf(qa.x * qb.x + qa.y * qb.y + qa.z * qb.z + qa.w * qb.w);
    if (!(dot >= cosf(WPE__INTERP_JUMP_ANGLE * 0.5f))) return true; /* (A NaN counts as a jump too.) */
    /* A scale through zero (a mirror flipping) would squash the entity flat on the way. */
    if (a->scale.x * b->scale.x <= 0.0f || a->scale.y * b->scale.y <= 0.0f || a->scale.z * b->scale.z <= 0.0f)
        return !wpe__same_vec3(a->scale, b->scale);
    return false;
}

void wpe__interp_collect(wpe__Interpolation* interp, WPE_Ecs* ecs, double step_seconds) {
    interp->entry_count = 0;
    const bool snapped = interp->snapped;
    interp->snapped = false;
    if (!snapped) {
        interp->skipped_count = 0;
        return;
    }
    WPE_EcsPoolView view;
    if (wpe_ecs_pool_view(ecs, WPE_COMP_TRANSFORM, &view) != WPE_RESULT_OK) return;
    for (uint32_t i = 0; i < view.count; ++i) {
        const WPE_Entity entity = view.entities[i];
        const uint32_t index = wpe__index(entity);
        if (index >= interp->before_capacity) continue; /* Spawned in the last step. */
        const wpe__InterpBefore* before = &interp->before[index];
        if (before->entity != entity) continue;
        const WPE_Transform* t = (const WPE_Transform*)((const char*)view.data + (size_t)i * view.stride);
        const wpe__InterpPose now = wpe__pose_of(t);
        if (wpe__same_pose(&before->pose, &now)) continue;
        if (wpe__jumped(&before->pose, &now, step_seconds) ||
            before->parent != wpe_scene_get_parent(ecs, entity) || wpe__skipped(interp, entity))
            continue;
        if (interp->entry_count == interp->entry_capacity) {
            const uint32_t capacity = interp->entry_capacity ? interp->entry_capacity * 2u : 64u;
            wpe__InterpEntry* grown = wpe_realloc(interp->entries, (size_t)capacity * sizeof *grown);
            if (!grown) {
                wpe_log_error("render interpolation: out of memory for %u moving entities", capacity);
                break;
            }
            interp->entries = grown;
            interp->entry_capacity = capacity;
        }
        interp->entries[interp->entry_count++] =
            (wpe__InterpEntry){.entity = entity, .previous = before->pose, .current = now};
    }
    interp->skipped_count = 0;
}

void wpe__interp_apply(wpe__Interpolation* interp, WPE_Ecs* ecs, float alpha) {
    if (!(alpha >= 0.0f)) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < interp->entry_count; ++i) {
        wpe__InterpEntry e = interp->entries[i];
        WPE_Transform* t = wpe_ecs_get_component(ecs, e.entity, WPE_COMP_TRANSFORM);
        /* Gone, or moved from outside the steps since (a frame without steps keeps the list): let it be. */
        if (!t) continue;
        const wpe__InterpPose now = wpe__pose_of(t);
        if (!wpe__same_pose(&now, &e.current)) continue;
        e.shown = (wpe__InterpPose){.position = wpe_vec3_lerp(e.previous.position, e.current.position, alpha),
                                    .rotation = wpe_quat_slerp(wpe_quat_normalize(e.previous.rotation),
                                                               wpe_quat_normalize(e.current.rotation), alpha),
                                    .scale = wpe_vec3_lerp(e.previous.scale, e.current.scale, alpha)};
        /* Parts that didn't move stay exactly as they are (a slerp of equal rotations may round). */
        if (wpe__same_vec3(e.previous.position, e.current.position)) e.shown.position = e.current.position;
        if (wpe__same_quat(e.previous.rotation, e.current.rotation)) e.shown.rotation = e.current.rotation;
        if (wpe__same_vec3(e.previous.scale, e.current.scale)) e.shown.scale = e.current.scale;
        t->position = e.shown.position;
        t->rotation = e.shown.rotation;
        t->scale = e.shown.scale;
        e.applied = true;
        interp->entries[kept++] = e;
    }
    interp->entry_count = kept;
}

bool wpe__interp_restore(wpe__Interpolation* interp, WPE_Ecs* ecs) {
    bool changed = false;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < interp->entry_count; ++i) {
        wpe__InterpEntry e = interp->entries[i];
        if (!e.applied) continue;
        e.applied = false;
        WPE_Transform* t = wpe_ecs_get_component(ecs, e.entity, WPE_COMP_TRANSFORM);
        if (!t) continue;
        /* A part a script set in on_update is the script's: it stays, and the entity leaves the list. */
        bool written = false;
        if (wpe__same_vec3(t->position, e.shown.position))
            t->position = e.current.position;
        else
            written = true;
        if (wpe__same_quat(t->rotation, e.shown.rotation))
            t->rotation = e.current.rotation;
        else
            written = true;
        if (wpe__same_vec3(t->scale, e.shown.scale))
            t->scale = e.current.scale;
        else
            written = true;
        changed = true;
        if (!written) interp->entries[kept++] = e;
    }
    interp->entry_count = kept;
    return changed;
}

void wpe__interp_skip(wpe__Interpolation* interp, WPE_Entity entity) {
    if (entity == WPE_ENTITY_NULL || wpe__skipped(interp, entity)) return;
    if (interp->skipped_count == interp->skipped_capacity) {
        const uint32_t capacity = interp->skipped_capacity ? interp->skipped_capacity * 2u : 16u;
        WPE_Entity* grown = wpe_realloc(interp->skipped, (size_t)capacity * sizeof *grown);
        if (!grown) {
            wpe_log_error("render interpolation: out of memory for %u skipped entities", capacity);
            return;
        }
        interp->skipped = grown;
        interp->skipped_capacity = capacity;
    }
    interp->skipped[interp->skipped_count++] = entity;
}
