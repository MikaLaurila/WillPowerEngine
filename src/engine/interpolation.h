/**
 * @file interpolation.h
 * @brief Private to the engine: render interpolation between the last two fixed steps.
 *
 * The simulation runs in fixed steps, but frames come at the display's pace, so a frame may run zero, one or
 * two steps. Drawn as they are, things moved by the steps would stutter. Instead the engine shows each of
 * them between its pose before the frame's last step and its pose after it, by how far the clock is into the
 * next step (wpe_fixed_step_alpha):
 *
 * 1. wpe__interp_snapshot, before the frame's last fixed step: every transform's local pose (and parent).
 * 2. wpe__interp_collect, after the steps: the entities whose local pose that step changed are the moving
 *    ones, unless they jumped (further than WPE__INTERP_JUMP_SPEED allows, a turn over
 *    WPE__INTERP_JUMP_ANGLE, a mirrored scale, a new parent) or a script asked to skip them.
 * 3. wpe__interp_apply, before on_update: their local poses become the blend, so scripts' updates, the
 *    animation, the effects and the render all see where they are drawn (a camera following the hero moves
 *    smoothly too). Frames without a step keep the list and only blend further.
 * 4. wpe__interp_restore, after the render: the poses go back to the simulated ones, so nothing between
 *    frames (the next steps, physics, tests, the editor) ever sees a blended pose. A pose a script changed
 *    in on_update is kept as written, and the entity leaves the list.
 *
 * - Dependencies: core, math, ecs, scene
 * - Thread affinity: main thread
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_ENGINE_INTERPOLATION_H
#define WPE_ENGINE_INTERPOLATION_H

#include <stdbool.h>
#include <stdint.h>

#include "ecs/ecs.h"
#include "math/wpe_math.h"

/** Metres per second past which a fixed step's move counts as a jump (a teleport), shown at once. */
#define WPE__INTERP_JUMP_SPEED 100.0f
/** Radians a fixed step's turn may reach before it counts as a jump. */
#define WPE__INTERP_JUMP_ANGLE 1.5707964f

typedef struct wpe__InterpPose {
    WPE_Vec3 position;
    WPE_Quat rotation;
    WPE_Vec3 scale;
} wpe__InterpPose;

typedef struct wpe__InterpBefore { /* By entity index: the pose before the last fixed step. */
    WPE_Entity entity;             /* WPE_ENTITY_NULL: no transform then. */
    WPE_Entity parent;
    wpe__InterpPose pose;
} wpe__InterpBefore;

typedef struct wpe__InterpEntry {
    WPE_Entity entity;
    wpe__InterpPose previous; /* Before the last fixed step. */
    wpe__InterpPose current;  /* After it: the simulated pose. */
    wpe__InterpPose shown;    /* What wpe__interp_apply set, to tell scripts' changes apart. */
    bool applied;
} wpe__InterpEntry;

typedef struct wpe__Interpolation {
    wpe__InterpBefore* before; /* [before_capacity], by entity index. */
    uint32_t before_capacity;
    bool snapped; /* The snapshot of the frame's last step was taken (and complete). */
    wpe__InterpEntry* entries;
    uint32_t entry_count, entry_capacity;
    WPE_Entity* skipped; /* wpe__interp_skip, until the next collect. */
    uint32_t skipped_count, skipped_capacity;
} wpe__Interpolation;

/** Frees the buffers; the struct is then empty (zeroed) and usable again. */
void wpe__interp_free(wpe__Interpolation* interp);

/** Forgets the moving entities and the skip requests (scene loads, interpolation turned off). */
void wpe__interp_clear(wpe__Interpolation* interp);

/** Records every transform's local pose; call right before the frame's last fixed step. Out of memory: the
 * frame shows the simulated poses (logged). */
void wpe__interp_snapshot(wpe__Interpolation* interp, WPE_Ecs* ecs);

/** After a frame's fixed steps (at least one, the last snapshotted): rebuilds the moving list. */
void wpe__interp_collect(wpe__Interpolation* interp, WPE_Ecs* ecs, double step_seconds);

/** Sets the moving entities' local poses `alpha` (0..1) of the way from the previous pose to the current. */
void wpe__interp_apply(wpe__Interpolation* interp, WPE_Ecs* ecs, float alpha);

/** Puts the simulated poses back. @return Whether any pose changed (world matrices need updating). */
bool wpe__interp_restore(wpe__Interpolation* interp, WPE_Ecs* ecs);

/** The entity's moves in the coming fixed steps show at once (a teleport). Out of memory: ignored (logged).
 */
void wpe__interp_skip(wpe__Interpolation* interp, WPE_Entity entity);

#endif /* WPE_ENGINE_INTERPOLATION_H */
