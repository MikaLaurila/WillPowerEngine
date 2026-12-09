/**
 * @file physics.h
 * @brief Rigid body physics (Box3D) driven by ECS components and stepped at a fixed rate.
 *
 * Components registered by wpe_physics_create():
 * - WPE_COMP_PHYSICS_RIGIDBODY (WPE_RigidBody): makes the entity a static, kinematic or dynamic
 *   body. Its colliders are the WPE_Collider on the same entity.
 * - WPE_COMP_PHYSICS_COLLIDER (WPE_Collider): shape, material and trigger flag. A collider on an
 *   entity without a rigid body gets an implicit static body (level geometry).
 * - WPE_COMP_CHARACTER (WPE_CharacterController): a capsule moved by wpe_character_move(), with a
 *   kinematic body that follows the entity like a kinematic rigid body.
 *
 * One collider per entity. Colliders do not combine across the hierarchy: a collider on a child
 * of a rigid body entity gets its own body (an implicit static one unless the child also has a
 * rigid body).
 *
 * Synchronization each wpe_physics_step():
 * 1. Bodies/shapes for new components are created from the entity's current world transform
 *    (world scale is baked into the collider size). Component settings are read at creation only;
 *    call wpe_physics_refresh() after changing them or the entity's scale.
 * 2. When game code moved an entity since the last step, a kinematic body moves to the new pose
 *    with velocity (so it pushes dynamic bodies); any other body is teleported.
 * 3. The world is stepped.
 * 4. Dynamic and kinematic bodies write their pose back into the entity's Transform (relative to
 *    its parent; the local scale is kept).
 * 5. Contact and trigger begin/end events of this step become available via wpe_physics_events().
 *
 * NOTE(limitation): the solver runs single-threaded. Box3D's task API needs asynchronous tasks,
 * which the engine job system (blocking parallel_for) does not provide yet.
 *
 * - Dependencies: core, math, ecs, scene, assets (asset manager, for mesh colliders), Box3D (private)
 * - Thread affinity: thread owning the world
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_PHYSICS_PHYSICS_H
#define WPE_PHYSICS_PHYSICS_H

#include <stdint.h>

#include "assets/asset_manager.h"
#include "core/result.h"
#include "ecs/ecs.h"
#include "math/wpe_math.h"

typedef enum WPE_BodyType {
    WPE_BODY_STATIC = 0,
    WPE_BODY_KINEMATIC,
    WPE_BODY_DYNAMIC,
} WPE_BodyType;

typedef struct WPE_RigidBody {
    WPE_BodyType type;
    float linear_damping;
    float angular_damping;
    float gravity_scale;
    bool lock_rotation; /* Dynamic bodies only rotate when false (e.g. character capsules lock it). */
    bool continuous;    /* Continuous collision for fast-moving dynamic bodies. */
    /* Linear velocity (m/s, world space) the body starts with when it is created (dynamic and
     * kinematic bodies), e.g. a projectile spawned this frame. Later changes need
     * wpe_physics_set_velocity(). */
    WPE_Vec3 initial_velocity;

    /* Private (managed by the physics world). */
    uint64_t wpe__body;
    uint8_t wpe__state;    /* Pending, created or failed (not retried until wpe_physics_refresh()). */
    bool wpe__target_move; /* Kinematic body moved toward its entity's pose by the last step. */
} WPE_RigidBody;

typedef enum WPE_ColliderShape {
    WPE_COLLIDER_BOX = 0, /* size = full extents */
    WPE_COLLIDER_SPHERE,  /* size.x = radius */
    WPE_COLLIDER_CAPSULE, /* size.x = radius, size.y = total height along local Y (>= 2 * radius) */
    WPE_COLLIDER_CONVEX,  /* convex hull of the vertices of mesh `mesh` of model asset `model` (max 64 hull
                             vertices) */
    WPE_COLLIDER_MESH,    /* triangles of the same mesh; static or kinematic bodies only */
} WPE_ColliderShape;

/* Collision layers: each collider is on one layer (0..WPE_COLLISION_LAYERS-1) and may ignore layers (a bit
 * per layer). Two colliders touch unless either ignores the other's layer; zeroed (layer 0, ignoring
 * nothing), every collider touches every other. Triggers follow the same rule. Queries see every layer
 * unless their filter's ignore_layers says otherwise. */
#define WPE_COLLISION_LAYERS 32u

typedef struct WPE_Collider {
    WPE_ColliderShape shape;
    WPE_Vec3 size;
    WPE_Vec3 offset;       /* Local-space center offset. */
    WPE_AssetHandle model; /* CONVEX / MESH: a WPE_ASSET_MODEL; the component holds a reference. */
    uint32_t mesh;
    float density;
    float friction;
    float restitution;
    bool is_trigger;        /* Reports overlaps (trigger events) instead of colliding. */
    uint32_t layer;         /* Its collision layer, 0..WPE_COLLISION_LAYERS-1 (0: the default). */
    uint32_t ignore_layers; /* Layers it passes through, a bit per layer (0: none). */

    /* Private (managed by the physics world). */
    uint64_t wpe__shape;
    uint64_t wpe__static_body;      /* Implicit static body when the entity has no rigid body. */
    void* wpe__mesh;                /* Owned collision mesh data (WPE_COLLIDER_MESH). */
    WPE_AssetHandle wpe__model_ref; /* Model reference held by the component. */
    WPE_Vec3 wpe__scale;            /* World scale the shape was built with (wpe_physics_sync). */
    uint8_t wpe__state; /* Pending, created or failed (not retried until wpe_physics_refresh()). */
} WPE_Collider;

typedef enum WPE_PhysicsEventType {
    WPE_PHYSICS_CONTACT_BEGIN = 0,
    WPE_PHYSICS_CONTACT_END,
    WPE_PHYSICS_TRIGGER_ENTER, /* entity_a is the trigger, entity_b the visitor */
    WPE_PHYSICS_TRIGGER_EXIT,
} WPE_PhysicsEventType;

typedef struct WPE_PhysicsEvent {
    WPE_PhysicsEventType type;
    WPE_Entity entity_a;
    WPE_Entity entity_b;
} WPE_PhysicsEvent;

typedef struct WPE_RaycastHit {
    WPE_Entity entity;
    WPE_Vec3 point;
    WPE_Vec3 normal;
    float distance;
} WPE_RaycastHit;

/** Which colliders a query sees. A zero-initialized filter (or NULL) sees every solid collider. */
typedef struct WPE_QueryFilter {
    WPE_Entity ignore;      /* Its collider and character capsule are skipped (WPE_ENTITY_NULL: none). */
    bool include_triggers;  /* Trigger colliders count too. */
    uint32_t ignore_layers; /* Colliders on these collision layers (a bit per layer) are skipped (0: none). */
} WPE_QueryFilter;

/** A shape for shape casts and overlap tests. */
typedef struct WPE_QueryShape {
    WPE_ColliderShape shape; /* BOX, SPHERE or CAPSULE, with `size` as in WPE_Collider */
    WPE_Vec3 size;
    WPE_Quat rotation; /* A capsule stands along its local Y. */
} WPE_QueryShape;

/**
 * A kinematic character: an upright capsule (along world +Y, whatever the entity's rotation and
 * scale) moved by wpe_character_move(), which slides along walls, walks up walkable slopes and
 * steps, stays on the ground and stops at ceilings. The physics world gives it a kinematic body, so
 * it pushes dynamic bodies and enters triggers. The entity shouldn't also have a rigid body or
 * collider.
 */
typedef struct WPE_CharacterController {
    float radius;    /* Capsule radius (default 0.4). */
    float height;    /* Total capsule height (default 1.8); at most 2 * radius makes it a sphere. */
    WPE_Vec3 offset; /* Capsule center from the entity's origin (default {0, 0.9, 0}: origin at the feet). */
    float max_slope; /* Steepest walkable ground, in degrees (default 45). */
    float step_height;   /* Tallest step (ledge) it walks up onto from the ground (default 0.3). */
    float snap_distance; /* Walking down slopes and steps keeps contact up to this drop (default 0.3). */

    /* State after the latest wpe_character_move() (read only). */
    bool grounded;
    WPE_Vec3 ground_normal; /* {0, 1, 0} in the air. */
    WPE_Entity ground;      /* What it stands on, or WPE_ENTITY_NULL. */

    /* Private (managed by the physics world). */
    uint64_t wpe__body;
    uint8_t wpe__state;
    bool wpe__target_move;
    bool wpe__moved;        /* wpe_character_move() ran since the last step... */
    WPE_Vec3 wpe__moved_to; /* ...and left the entity at this world position. */
} WPE_CharacterController;

typedef struct WPE_PhysicsDesc {
    WPE_Ecs* ecs;             /* Borrowed; scene components must be registered. */
    WPE_AssetManager* assets; /* Optional, borrowed: needed for convex and mesh colliders. */
    WPE_Vec3 gravity;         /* Meters per second squared, e.g. {0, -9.81f, 0}. */
    uint32_t substeps;        /* Solver sub-steps per step (0 = 4). */
} WPE_PhysicsDesc;

typedef struct WPE_PhysicsStats {
    uint32_t bodies;
    uint32_t awake_bodies;
    uint32_t events;
    size_t memory; /* Bytes allocated by Box3D (all worlds). */
} WPE_PhysicsStats;

typedef struct WPE_Physics WPE_Physics;

/** Line callback for debug drawing (world-space segment, 0xRRGGBB color). */
typedef void (*WPE_PhysicsLineFn)(WPE_Vec3 a, WPE_Vec3 b, uint32_t color, void* user_data);

/** @return A body of `type` with no damping and gravity scale 1. @thread_safety Any thread */
WPE_RigidBody wpe_rigidbody_default(WPE_BodyType type);

/** @return A 1x1x1 box collider with density 1, friction 0.6, restitution 0. @thread_safety Any thread */
WPE_Collider wpe_collider_default(WPE_ColliderShape shape);

/**
 * Creates a physics world for an ECS world and registers the physics components. Destroy it
 * before the ECS world.
 *
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_ALREADY_EXISTS (the world
 *         already has physics); WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Thread owning the world
 */
[[nodiscard]] WPE_Result wpe_physics_create(const WPE_PhysicsDesc* desc, WPE_Physics** out_physics);

/** Removes all physics components, destroys the simulation and unregisters the components. @thread_safety
 * Owning thread */
void wpe_physics_destroy(WPE_Physics* physics);

/**
 * Advances the simulation by one fixed step (see file comment for the synchronization rules).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_INVALID_ARG (dt <= 0) or
 *         WPE_RESULT_ERROR_OUT_OF_MEMORY (event buffer).
 *
 * @thread_safety Owning thread
 */
WPE_Result wpe_physics_step(WPE_Physics* physics, float dt);

/**
 * Creates the bodies and shapes of components added since the last step now, instead of at the
 * next wpe_physics_step(), so velocities, forces and raycasts work on them immediately (for
 * example right after loading a scene). Components that fail to build are logged and skipped, as
 * in a step.
 *
 * @return WPE_RESULT_OK or WPE_RESULT_ERROR_NULL_ARG.
 *
 * @thread_safety Owning thread
 */
WPE_Result wpe_physics_create_bodies(WPE_Physics* physics);

/**
 * Moves the entity's collider to collision layer `layer`, ignoring the layers in `ignore_layers` (a bit per
 * layer), at once: the shape keeps its contacts' state but stops or starts touching others from the next
 * step.
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_NOT_FOUND (no collider);
 *         WPE_RESULT_ERROR_INVALID_ARG (layer out of range).
 * @thread_safety Owning thread
 */
WPE_Result wpe_physics_set_collision_layer(WPE_Physics* physics, WPE_Entity entity, uint32_t layer,
                                           uint32_t ignore_layers);

/**
 * Rebuilds the body and shape of an entity from its current components and transform (after
 * changing collider/rigid body settings or the entity's scale).
 *
 * @thread_safety Owning thread
 */
WPE_Result wpe_physics_refresh(WPE_Physics* physics, WPE_Entity entity);

/**
 * Brings the simulation in line with an edited world without simulating, for hosts that change the
 * world while the simulation is stopped (the editor's edit mode):
 * - Bodies of components added since the last step are created.
 * - Bodies are placed at their entities' world poses (kinematic bodies too, without a move).
 * - Shapes whose entity's world scale changed are rebuilt.
 *
 * Debug drawing, raycasts and the next step then see the world as edited. Don't call it between
 * steps of a running simulation: placing kinematic bodies would cancel their moves.
 *
 * @return WPE_RESULT_OK or WPE_RESULT_ERROR_NULL_ARG.
 *
 * @thread_safety Owning thread
 */
WPE_Result wpe_physics_sync(WPE_Physics* physics);

/**
 * Puts an entity's rigid body at the entity's world pose now, stopped: a jump rather than a move. A
 * kinematic body whose entity is moved otherwise travels there over the next step with velocity,
 * pushing what is in the way; this one pushes nothing and passes through no trigger on the way (a
 * respawn, or replication showing a remote entity that jumped).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_NOT_FOUND (no rigid body
 *         simulated yet, or no usable transform).
 *
 * @thread_safety Owning thread
 */
WPE_Result wpe_physics_teleport(WPE_Physics* physics, WPE_Entity entity);

/** @return Events of the most recent step (borrowed until the next step). @thread_safety Owning thread */
const WPE_PhysicsEvent* wpe_physics_events(const WPE_Physics* physics, uint32_t* out_count);

/** Sets the world gravity. @thread_safety Owning thread */
void wpe_physics_set_gravity(WPE_Physics* physics, WPE_Vec3 gravity);

/** @return The world gravity. @thread_safety Owning thread */
WPE_Vec3 wpe_physics_gravity(const WPE_Physics* physics);

/**
 * Casts a ray and reports the closest hit.
 *
 * @param direction Need not be normalized; zero vectors never hit.
 * @param filter What the ray sees (NULL: every solid collider).
 * @return true when something was hit within max_distance.
 *
 * @thread_safety Owning thread
 */
bool wpe_physics_raycast(const WPE_Physics* physics, WPE_Vec3 origin, WPE_Vec3 direction, float max_distance,
                         const WPE_QueryFilter* filter, WPE_RaycastHit* out_hit);

/**
 * Sweeps a shape from `origin` along `direction` and reports the first collider it touches. A shape
 * that starts overlapping something hits it at distance 0.
 *
 * @param shape A box, sphere or capsule (others never hit).
 * @param filter What the shape sees (NULL: every solid collider).
 * @return true when something was hit within max_distance; `point` and `normal` are where the swept
 *         shape first touches, `distance` how far its center travelled.
 *
 * @thread_safety Owning thread
 */
bool wpe_physics_shape_cast(const WPE_Physics* physics, const WPE_QueryShape* shape, WPE_Vec3 origin,
                            WPE_Vec3 direction, float max_distance, const WPE_QueryFilter* filter,
                            WPE_RaycastHit* out_hit);

/**
 * Finds the entities whose colliders (or character capsules) overlap a shape centered at `center`.
 *
 * @param out_entities Receives up to `capacity` entities, each once, in no particular order (may be
 *                     NULL when `capacity` is 0).
 * @return The number of overlapping entities, which may exceed `capacity`.
 *
 * @thread_safety Owning thread
 */
uint32_t wpe_physics_overlap(const WPE_Physics* physics, const WPE_QueryShape* shape, WPE_Vec3 center,
                             const WPE_QueryFilter* filter, WPE_Entity* out_entities, uint32_t capacity);

/** @return A character controller with the defaults listed in WPE_CharacterController. @thread_safety Any
 * thread */
WPE_CharacterController wpe_character_default(void);

/**
 * Moves a character for one frame of `velocity` (world units per second, over `dt` seconds):
 * - It slides along what it touches and stops at ceilings; triggers don't block it.
 * - Ground no steeper than `max_slope` is walkable: standing there, a velocity pointing down doesn't
 *   slide it downhill, and walking off a slope or a step keeps it on the ground for drops up to
 *   `snap_distance` (unless the velocity points up, as in a jump).
 * - On the ground, a ledge up to `step_height` tall (stairs, a curb) is stepped onto, when its top
 *   is walkable and not a dynamic body (those are pushed instead).
 * - Dynamic bodies are solid, and the character's body pushes them at the next physics step.
 *
 * The entity's position changes at once (rotation and scale are kept), and the controller's
 * `grounded`, `ground_normal` and `ground` describe the result.
 *
 * Gravity is up to the caller: add it to the velocity each frame. The returned velocity has the
 * parts that ran into something removed (falling onto the ground zeroes the downward speed, running
 * into a wall the speed into it), ready to be the next frame's velocity.
 *
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_NOT_FOUND (no character
 *         controller or transform); WPE_RESULT_ERROR_INVALID_ARG (non-finite velocity, dt <= 0, or a
 *         controller with a non-positive radius or height).
 *
 * @thread_safety Owning thread
 */
WPE_Result wpe_character_move(WPE_Physics* physics, WPE_Entity entity, WPE_Vec3 velocity, float dt,
                              WPE_Vec3* out_velocity);

/**
 * Whether a character's capsule would fit at its current position with another size (headroom
 * before standing up from a crouch, unrolling from a ball): nothing solid overlaps the capsule of
 * `radius`, `height` and `offset` (as in WPE_CharacterController) by more than a small tolerance, so
 * resting on the ground or against a wall still fits.
 *
 * Static and kinematic colliders and other characters block; triggers, dynamic bodies (the
 * character pushes those) and the entity's own capsule don't.
 *
 * @return false also when the entity has no character controller or transform, or the size is
 *         invalid (radius and height must be positive and finite).
 *
 * @thread_safety Owning thread
 */
bool wpe_character_fits(const WPE_Physics* physics, WPE_Entity entity, float radius, float height,
                        WPE_Vec3 offset);

/**
 * Changes a character's capsule when the new one fits (see wpe_character_fits()) or lies inside the
 * current one (shrinking always works); otherwise nothing changes. The body is rebuilt at once, and
 * the other settings and the ground state are kept.
 *
 * @param out_resized Optional: whether the size changed.
 * @return WPE_RESULT_OK (also when blocked); WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_NOT_FOUND (no
 *         character controller or transform); WPE_RESULT_ERROR_INVALID_ARG (a non-positive or
 *         non-finite size).
 *
 * @thread_safety Owning thread
 */
WPE_Result wpe_character_resize(WPE_Physics* physics, WPE_Entity entity, float radius, float height,
                                WPE_Vec3 offset, bool* out_resized);

/* Body control. These fail with WPE_RESULT_ERROR_NOT_FOUND when the entity has no simulated
 * rigid body yet (bodies are created at the next step); forces apply to dynamic bodies only. */
WPE_Result wpe_physics_apply_force(WPE_Physics* physics, WPE_Entity entity, WPE_Vec3 force);
WPE_Result wpe_physics_apply_impulse(WPE_Physics* physics, WPE_Entity entity, WPE_Vec3 impulse);
WPE_Result wpe_physics_set_velocity(WPE_Physics* physics, WPE_Entity entity, WPE_Vec3 velocity);
WPE_Result wpe_physics_get_velocity(const WPE_Physics* physics, WPE_Entity entity, WPE_Vec3* out_velocity);

/** Emits wireframe lines for every collider (debug visualization). @thread_safety Owning thread */
void wpe_physics_debug_draw(const WPE_Physics* physics, WPE_PhysicsLineFn line, void* user_data);

/** @return Current statistics. @thread_safety Owning thread */
WPE_PhysicsStats wpe_physics_stats(const WPE_Physics* physics);

#endif /* WPE_PHYSICS_PHYSICS_H */
