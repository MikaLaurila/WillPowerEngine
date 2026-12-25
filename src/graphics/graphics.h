/**
 * @file graphics.h
 * @brief Scene-level graphics: mesh/camera/animator components, model instantiation, animation,
 *        material shading, scene rendering and 2D drawing.
 *
 * Components registered by wpe_graphics_register_components():
 * - WPE_COMP_MESH (WPE_MeshRenderer): draws one mesh of a WPE_Model with its materials. Skinned
 *   meshes reference the joint entities that drive them.
 * - WPE_COMP_CAMERA (WPE_Camera): projection parameters; the entity's Transform places the camera
 *   (it looks down its local -Z axis with +Y up).
 * - WPE_COMP_LIGHT (WPE_Light): directional, point or spot light placed by the entity's Transform.
 * - WPE_COMP_ANIMATOR (WPE_Animator): plays one of a model's animations on the entities created by
 *   wpe_model_instantiate().
 * - WPE_COMP_BILLBOARD (WPE_Billboard): a textured quad (3D sprite) that can turn toward the camera,
 *   with sprite-sheet frames, cutout/alpha/additive blending and optional lighting. Drawn by
 *   wpe_scene_render(); its image reference is held from the add hook to the remove hook.
 *   NOTE(limitation): billboards do not cast shadows, and their images are sampled without mipmaps.
 * - WPE_COMP_PARTICLES (WPE_ParticleEmitter): emits and simulates particles (wpe_particles_update()),
 *   drawn by wpe_scene_render() as screen-facing quads through the billboard shader, one draw per
 *   emitter. Its particle array is owned by the component (freed by its remove hook).
 * - WPE_COMP_TRAIL (WPE_Trail): a ribbon between two moving entities (a blade's base and tip) through where
 *   they were lately (wpe_trail_update()), drawn by wpe_scene_render() through the billboard shader.
 * - WPE_COMP_MARKS (WPE_Marks): marks the entity leaves on the ground where it goes (skid marks, tracks in
 *   snow), lasting and then fading (wpe_marks_update()); drawn by wpe_scene_render() through the billboard
 *   shader, one draw per component. Its samples are owned by the component (freed by its remove hook).
 * - WPE_COMP_LIGHTNING (WPE_Lightning): a branching, flickering lightning arc from the entity to a point or
 *   another entity (wpe_lightning_update() changes its shape), drawn by wpe_scene_render() as camera-facing
 *   ribbons through the billboard shader, one draw per component.
 * - WPE_COMP_ROPE (WPE_Rope): a rope, chain or lock of hair hanging from the entity, swinging under gravity
 *   and wind (wpe_rope_update(), verlet points), maybe tied to another entity or carrying one at its end;
 *   drawn by wpe_scene_render() as a lit, camera-facing ribbon through the billboard shader. Its image is
 *   referenced from its add hook to its remove hook.
 * - WPE_COMP_CLOTH (WPE_Cloth): a sheet of cloth pinned to the entity (a banner, a flag on a pole, a
 *   curtain, a cape), moving under gravity and wind (wpe_cloth_update(), a grid of verlet points); drawn by
 *   wpe_scene_render() as a lit, two-sided sheet through the billboard shader. Its image is referenced from
 *   its add hook to its remove hook.
 * - WPE_COMP_SPRING_BONE (WPE_SpringBone): a bone (or any entity) that swings, trails and settles on top of
 *   the pose its animation gives it (wpe_spring_bones_update()): coat tails, hair, ears, tails, antennae.
 * - WPE_COMP_SLASH (WPE_Slash): a slash sweeping along a Bezier curve (wpe_slash_update()), drawn by
 *   wpe_scene_render() as a camera-facing ribbon, thin at both ends.
 * - WPE_COMP_FLAME (WPE_Flame): a stylized flame burning up from the entity's origin, leaning back from its
 *   movement and with the wind (wpe_flame_update() remembers where it was); drawn by wpe_scene_render() as a
 *   camera-facing ribbon: torches, burning enemies, soul fire.
 * - WPE_COMP_AFTERIMAGES (WPE_Afterimages): fading, tinted copies of the entity's model left where it was
 *   (wpe_afterimages_update()), drawn by wpe_scene_render() like meshes: dashes, double jumps, drifts.
 * - WPE_COMP_BLOB_SHADOW (WPE_BlobShadow): a round shadow on whatever is below the entity.
 * - WPE_COMP_WATER (WPE_Water): makes the entity's mesh a retro water surface: its vertices bob on two
 * crossing waves in world space and brighten and darken as they pass (wpe_surface_update() moves them).
 *
 * Asset lifetime: mesh renderers and animators reference their model by asset handle
 * (`model_asset`). Their add hook takes a reference and resolves the cached `model` pointer; their
 * remove hook releases it, so a model lives as long as any entity uses it. Set `model_asset` before
 * adding the component and treat `model` as read-only; to switch models, remove and re-add the
 * component. An invalid handle leaves `model` NULL and the component is ignored.
 *
 * - Dependencies: core, math, ecs, scene, renderer, assets (asset manager)
 * - Thread affinity: same as the owning WPE_Ecs world
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_GRAPHICS_GRAPHICS_H
#define WPE_GRAPHICS_GRAPHICS_H

#include "assets/asset_manager.h"
#include "assets/model.h"
#include "ecs/ecs.h"
#include "graphics/draw2d.h"
#include "graphics/material_shader.h"
#include "graphics/postfx.h"
#include "jobs/jobs.h"
#include "scene/scene.h"

typedef struct WPE_MeshRenderer {
    WPE_AssetHandle model_asset; /* WPE_ASSET_MODEL; the component holds a reference. */
    const WPE_Model* model;      /* Resolved from model_asset by the add hook (read-only). */
    uint32_t mesh;               /* Index into model->meshes. */
    uint32_t skin;               /* Index into model->skins, or WPE_MODEL_NONE. */
    WPE_Entity* joints; /* Owned (freed by the component's remove hook): one entity per skin joint. */
    uint32_t joint_count;
    bool visible;
    bool unlit; /* Its own colors (texture x material), no lighting; the sun's shadow may still darken it. */
    bool cast_shadows;    /* Drawn into the sun's shadow map (default true). */
    bool receive_shadows; /* Darkened by the sun's shadow (default true). */
    bool double_sided;    /* Both faces drawn and lit even if the material is single-sided (default false). */
    WPE_Vec2
        uv_scroll; /* Texture repeats per second every texture of the mesh moves by (wpe_surface_update). */
    /* Added to the texture coordinates of every texture (after the material's texture transform). Moved by
     * uv_scroll and kept in [0, 2) so it never loses precision; set it to step through frames yourself. */
    WPE_Vec2 uv_offset;
    /* A fixed shift of every texture, in texture repeats, added to uv_offset (saved in scene files, which
     * uv_offset isn't): lines up a tiled texture across neighbouring pieces. 0 by default. */
    WPE_Vec2 texture_offset;
    /* How much the scene's wind sways it (WPE_WindSettings): 0 still (default), 1 its top moves the wind's
     * full `strength`; by height within its whole model (WPE_Model::min_y..max_y), so the bottom stays put
     * and the meshes of one model (a trunk and its leaves) sway together. Grass 1, leaves less. Skinned
     * meshes ignore it. */
    float wind;
    /* How much bulges in the ground (WPE_Bulge) move it: 0 not at all (default), 1 fully. For floors, which
     * need vertices to bend (a box or plane `.prim` with `segments`). Only the picture bends, never the
     * colliders. Skinned meshes ignore it. */
    float bend;
    /* How much it mirrors the environment (WPE_SceneRenderSettings.reflection): 0 none (default) .. 1 fully,
     * screen-blended over the lit color, so bright parts of the environment shine on it and dark ones leave
     * it be; the bright bands and the sun's glint slide over it as it turns. Car paint 0.4..0.7, chrome 1.
     * Lit, not normal-mapped materials only. */
    float reflection;
    /* How much snow settles on it: 0 none (default) .. 1 its faces turned up (the world normal's y from 0.45
     * up to 0.8) take WPE_SNOW_COLOR in place of their color, before lighting, so a snowy ground keeps its
     * shading, shadows and fog and steep rock stays bare. Per vertex (by each vertex's normal). */
    float snow;
    /* Slope-scaled depth bias in pixels (WPE_RenderState.depth_bias), 0 (default) .. 16: a thin layer lying
     * on another surface (snow or puddles on a road, a decal) wins against it instead of flickering, even
     * with vertex snapping. 1..2 is usually enough. */
    float depth_bias;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 (default) .. 1 shines the
     * whole mesh for a bloom effect (emissive light glows anyway, by its brightness); post_layer 0 (default)
     * .. WPE_MAX_POST_LAYER, which effects with that layer in their skip_layers leave alone (a crisp hero).
     */
    float glow;
    uint32_t post_layer;
    /* Dissolve (scripts: wpe.set_dissolve, to tween it): 0 (default) whole .. 1 gone. A noise pattern eats
     * the mesh away, its shadow too, with a glowing edge `dissolve_edge` wide (0..1 of the pattern, default
     * 0.08) in `dissolve_color` (rgb; w how much it glows for bloom, 0 a bare cut; default orange) along the
     * cut. The pattern's cells are `dissolve_scale` meters (default 0.25) in `dissolve_space`'s space (an
     * entity, not saved: scripts set the entity they dissolve, so a whole model dissolves as one; else the
     * mesh's own entity), so it moves and turns with it. Deaths, spawning in (1 down to 0), teleports. */
    float dissolve;
    float dissolve_edge;
    WPE_Vec4 dissolve_color;
    float dissolve_scale;
    WPE_Entity dissolve_space;
    /* Coat (scripts: wpe.set_coat, to tween it): 0 (default) bare .. 1 covered. A second surface grows over
     * the mesh in a noise pattern (stone, ice, rust, char): `coat_color` (rgb; w how fully it hides the
     * surface under it, default 1; default stone grey), mottled by `coat_mottle` (0 flat .. 1, default 0.35)
     * in a finer noise, lit as a matte surface or, by `coat_shine` (0 matte, default .. 1), a glossy one
     * (ice). Along its front runs an edge `coat_edge` wide (0..1 of the pattern, default 0.06) in
     * `coat_edge_color` (rgb; w how much it glows: 0, the default, a lit dark crack; above 0 unlit and
     * glowing for bloom, a burning or frosty line). The pattern's cells are `coat_scale` meters (default
     * 0.25) in `coat_space`'s space (an entity, not saved: scripts set the coated entity, so a model is
     * coated as one; else the mesh's own entity). With `coat_spread` meters (default 0: everywhere at
     * once), it grows outward from `coat_from` (a point in that space, meters, scale removed), reaching
     * `coat_spread` from it when covered; `coat_inward` grows it from far away toward the point instead,
     * so taking a coat away from 1 to 0 then cracks it off from the point outward (a statue coming to
     * life). It changes the look only: the shape and the shadow stay. */
    float coat;
    WPE_Vec4 coat_color;
    float coat_mottle;
    float coat_shine;
    float coat_edge;
    WPE_Vec4 coat_edge_color;
    float coat_scale;
    WPE_Vec3 coat_from;
    float coat_spread;
    bool coat_inward;
    WPE_Entity coat_space;
    /* Hologram (scripts: wpe.set_hologram, to tween it): 0 (default) solid .. 1 a projection: see-through, in
     * the tones of `hologram_color` (rgb; w how much it glows for bloom, default 0.5; default blue), brighter
     * at its outline, with scanlines `hologram_lines` pixels apart (0 none, default 3) and a bright band
     * drifting up it, dimming by `hologram_flicker` (0..1, default 0.15), and now and then slices of it jump
     * up to `hologram_glitch` meters sideways (default 0.15; 0 never). Above 0 it casts and takes no shadow.
     * Moves on the scene's wind clock (game time). */
    float hologram;
    WPE_Vec4 hologram_color;
    float hologram_lines;
    float hologram_flicker;
    float hologram_glitch;
    /* Set by game code (scripts: wpe.set_overlay / set_transparency), not saved in scene files; zero is off.
     * overlay: a color (rgb, 0..1) laid over the shaded result by its `w` (0 none, 1 the color alone): hit
     * flashes, afterimages. transparency: 0 opaque .. 1 invisible; above 0 the mesh blends like a blended
     * material (dithered with the scene's dither_transparency, else alpha-blended but still writing depth,
     * so a see-through character hides its own far side) and casts no shadow. */
    WPE_Vec4 overlay;
    float transparency;
    /* Clip planes (scripts: wpe.set_clip_plane / set_clip_planes), also not saved: the mesh is drawn only on
     * the side of every plane its normal points to, the shadow too, as if cut there: one plane halves it,
     * two or three cut out a wedge or a chunk (a piece of a body diced apart). The planes are kept in
     * `clip_space`'s space (an entity, usually the cut model's root; WPE_ENTITY_NULL: the world), so they
     * move with that entity: a piece of a cut body falls with its cuts. A zero `clip_normal[i]` is an
     * unused slot. cap_color (rgb, 0..1, by its `w`; 0: none): back faces are drawn too, flat in this
     * color, so the cut looks solid. */
    WPE_Entity clip_space;
    WPE_Vec3 clip_point[WPE_MAX_CLIP_PLANES];
    WPE_Vec3 clip_normal[WPE_MAX_CLIP_PLANES];
    WPE_Vec4 cap_color;
} WPE_MeshRenderer;

typedef struct WPE_Camera {
    float fov_y;        /* Vertical field of view in radians (perspective). */
    float near_z;       /* Near plane distance, > 0. */
    float far_z;        /* Far plane distance, > near_z. */
    bool orthographic;  /* Use ortho_height instead of fov_y. */
    float ortho_height; /* Visible world-space height for orthographic cameras. */
} WPE_Camera;

typedef enum WPE_LightType {
    WPE_LIGHT_DIRECTIONAL = 0, /* Shines along the entity's local -Z axis; position ignored. */
    WPE_LIGHT_POINT,           /* Omnidirectional from the entity's position. */
    WPE_LIGHT_SPOT,            /* Cone along the entity's local -Z axis. */
} WPE_LightType;

typedef struct WPE_Light {
    WPE_LightType type;
    WPE_Vec3 color; /* Linear-ish RGB in [0, 1] (gamma space shading); multiplied by intensity. */
    float intensity;
    float range;       /* Point/spot: distance at which the light fades to zero (> 0). */
    float inner_cone;  /* Spot: half-angle in radians of full intensity. */
    float outer_cone;  /* Spot: half-angle in radians where intensity reaches zero (>= inner_cone). */
    bool cast_shadows; /* Directional only (the main sun). */
} WPE_Light;

typedef struct WPE_Animator {
    WPE_AssetHandle model_asset; /* WPE_ASSET_MODEL; the component holds a reference. */
    const WPE_Model* model;      /* Resolved from model_asset by the add hook (read-only). */
    uint32_t animation;          /* Index into model->animations. */
    float time;                  /* Current playback position in seconds. */
    float speed;                 /* Playback rate multiplier (negative plays backwards). */
    bool playing;
    bool loop;
    WPE_Entity* node_entities; /* Owned (freed by the remove hook): entity per model node. */
    uint32_t node_count;

    /* Crossfade (wpe_animator_play with a fade): the previous animation keeps playing underneath
     * while `animation` fades in over fade_duration seconds. Not fading while fade_duration is 0. */
    uint32_t from_animation;
    float from_time;
    float from_speed;
    bool from_loop;
    float fade;          /* Seconds into the fade. */
    float fade_duration; /* 0: no crossfade. */

    /* Layer (wpe_animator_play_layer): a second animation over the nodes from `layer_node` down (an
     * upper body: firing while running), blended over the base pose by `layer_weight`. Off while
     * layer_active is false (a zeroed animator has no layer). */
    bool layer_active;
    uint32_t layer_animation; /* Index into model->animations. */
    uint32_t layer_node;      /* Model node the layer starts at; it covers that node's subtree. */
    float layer_time;         /* Playback position in seconds. */
    bool layer_playing;       /* False once a non-looping layer ends (it holds its last pose). */
    bool layer_loop;
    float layer_weight;  /* 0..1: how much of the layer is over the base pose now. */
    float layer_fade;    /* Seconds the weight takes to go between 0 and 1 (0: at once). */
    bool layer_stopping; /* Fading out (wpe_animator_stop_layer); off when the weight reaches 0. */

    /* Private: set when the animations playing change (a play, a fade ending); the next update puts
     * every node the model animates but neither of them keys back to its rest pose. */
    bool wpe__repose;
} WPE_Animator;

/** How a billboard turns. */
typedef enum WPE_BillboardMode {
    WPE_BILLBOARD_FIXED = 0,    /* A double-sided quad in the entity's XY plane, turned by its transform. */
    WPE_BILLBOARD_AXIS_ALIGNED, /* Faces the camera from any side (above too), kept upright (no tilt or roll).
                                 */
    WPE_BILLBOARD_AXIS_ALIGNED_Y, /* Turns about the world's Y axis to face the camera (trees, characters). */
    WPE_BILLBOARD_SCREEN_ALIGNED, /* Always faces the screen (particles, icons). */
} WPE_BillboardMode;

/** How a billboard's pixels combine with what is behind them. */
typedef enum WPE_BillboardBlend {
    WPE_BILLBOARD_CUTOUT = 0, /* Opaque where alpha >= 0.5, cut out elsewhere; no sorting needed. */
    WPE_BILLBOARD_ALPHA,      /* Alpha blended, drawn back to front after opaque geometry. */
    WPE_BILLBOARD_ADDITIVE,   /* Added on top (glows, fire, sparks), drawn after opaque geometry. */
} WPE_BillboardBlend;

/** A textured quad in the world (a 3D sprite), placed by the entity's transform. */
typedef struct WPE_Billboard {
    WPE_AssetHandle image;      /* WPE_ASSET_IMAGE, or WPE_ASSET_NONE for a plain colored quad. */
    const WPE_Texture* texture; /* Resolved from `image` by the add hook (read-only). */
    WPE_Vec2 size;              /* World units (times the entity's world scale). */
    WPE_Vec2 pivot;             /* The point of the quad at the entity's position ((0.5, 0.5) its center,
                                   (0.5, 0) the middle of its bottom edge). */
    float rotation;             /* Radians, in the quad's plane. */
    WPE_Vec4 color;             /* RGBA (0..1) multiplying the image. */
    WPE_Rect source;            /* Region of the image in texels; zero width or height = all of it. */
    /* Sprite-sheet animation: the region is a grid of `columns` x `rows` frames, read left to right, top
     * to bottom. `frame_count` frames are used (0 = all of the grid). */
    uint32_t columns, rows, frame_count;
    uint32_t frame;   /* The frame shown. */
    float fps;        /* Frames per second advanced by wpe_billboard_update() (0 = still). */
    bool loop;        /* Start over after the last frame (else stop on it). */
    float frame_time; /* Time into the current frame (read-only). */
    WPE_BillboardMode mode;
    WPE_BillboardBlend blend;
    bool lit; /* Lit by the scene's lights and the sun's shadow (default: unlit, the image's own colors). */
    bool visible;
    /* Slope-scaled depth bias in pixels (WPE_RenderState.depth_bias), 0 (default) .. 16: a quad lying on a
     * surface (a pool of light on the road) wins depth ties against it, and against layers on it that have a
     * smaller bias of their own. */
    float depth_bias;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 (default) .. 1, how much it
     * shines for a bloom effect; post_layer 0 (default) .. WPE_MAX_POST_LAYER, which effects with that layer
     * in their skip_layers leave alone. */
    float glow;
    uint32_t post_layer;
} WPE_Billboard;

/** @return A white, unlit, visible 1x1 screen-aligned cutout billboard centered on its entity, without an
 * image or frames. @thread_safety Any thread */
WPE_Billboard wpe_billboard_default(void);

/**
 * World-space corners of a billboard as seen from a camera, counter-clockwise when looked at: bottom-left,
 * bottom-right, top-right, top-left; and the quad's normal, which faces the camera (except FIXED quads,
 * whose normal is the entity's +Z). Only FIXED quads follow the entity's rotation; the others use its
 * position and scale.
 *
 * @param world The entity's world matrix. @param camera_world The camera's world matrix.
 * @return false for an empty quad (zero size or scale).
 *
 * @thread_safety Any thread
 */
bool wpe_billboard_corners(const WPE_Billboard* billboard, const WPE_Mat4* world,
                           const WPE_Mat4* camera_world, WPE_Vec3 out_corners[4], WPE_Vec3* out_normal);

/** Advances the sprite-sheet animation of every billboard with fps > 0. @thread_safety Thread owning the
 * world */
void wpe_billboard_update(WPE_Ecs* ecs, float dt);

/** Where new particles appear, around the emitter's origin in its own space. */
typedef enum WPE_ParticleShape {
    WPE_PARTICLES_POINT = 0,   /* At the origin. */
    WPE_PARTICLES_SPHERE,      /* Anywhere inside a sphere of radius shape_size.x. */
    WPE_PARTICLES_BOX,         /* Anywhere inside a box of full extents shape_size. */
    WPE_PARTICLES_HEMISPHERE,  /* Anywhere inside the upper (+Y) half of a sphere of radius shape_size.x. */
    WPE_PARTICLES_DISK,        /* Anywhere on a disk of radius shape_size.x in the XZ plane. */
    WPE_PARTICLES_DISK_EDGE,   /* On the rim of that disk: a ring. */
    WPE_PARTICLES_LINE,        /* On a line along X of length shape_size.x, centered on the origin. */
    WPE_PARTICLES_CURVE,       /* On the cubic Bezier through `curve`, evenly by length. */
    WPE_PARTICLES_SPHERE_EDGE, /* On the surface of a sphere of radius shape_size.x. */
} WPE_ParticleShape;

/** One live particle (in world space, or the emitter's space when not world_space). */
typedef struct WPE_Particle {
    WPE_Vec3 position;
    WPE_Vec3 velocity;
    float age, lifetime;  /* Seconds. */
    float rotation, spin; /* Radians, radians per second. */
    float flutter_phase;  /* Radians: where in its sway the particle started (the emitter's `flutter`). */
    float tumble, tumble_rate; /* Radians and radians per second of its flip (the emitter's `tumble`). */
    bool landed;               /* Lying where it reached the emitter's `land_y`. */
    float ground;              /* Added to the emitter's `land_y` for this particle (`land_local`). */
    float bounce;              /* Its own share of the emitter's `bounce`. */
    float scale;               /* Its size as a share of the emitter's (`size_vary`). */
    uint32_t frame;            /* Its sprite-sheet frame, with the emitter's `random_frame`. */
} WPE_Particle;

/**
 * Emits and simulates particles drawn as screen-facing quads, many per draw. The settings are plain
 * fields; the runtime state at the end belongs to the module (read-only).
 */
typedef struct WPE_ParticleEmitter {
    /* Look. */
    WPE_AssetHandle image;      /* WPE_ASSET_IMAGE, or WPE_ASSET_NONE for plain squares. */
    const WPE_Texture* texture; /* Resolved from `image` by the add hook (read-only). */
    uint32_t columns, rows,
        frame_count;   /* A sprite sheet played over each particle's life (0 frames = all). */
    bool random_frame; /* Each particle shows one frame of the sheet, picked at random (leaves, debris). */
    WPE_BillboardBlend blend;
    bool lit;
    WPE_Vec4 color_start, color_end; /* RGBA (0..1) over each particle's life. */
    float size_start, size_end;      /* World units over each particle's life. */
    /* 0 (default) .. 1: how much smaller than that a particle may be: each is drawn at a random share of the
     * size between 1 - size_vary and 1 (rubble, snow). */
    float size_vary;
    /* Seconds of motion each particle is drawn along (0: square quads). Above 0 a particle is a streak,
     * `size` wide, from where it is back to where its velocity had it `stretch` seconds before (plus half its
     * size at each end), the image's top at the head: rain, sparks, blown sand. Its rotation is then ignored.
     */
    float stretch;
    /* Emission. */
    bool playing;           /* Emitting (particles already out live on when it stops). */
    float duration;         /* Seconds of emission per cycle (0 = endless). */
    bool loop;              /* Start a new cycle (and its burst) after `duration`, else stop playing. */
    float rate;             /* Particles per second while playing. */
    uint32_t burst;         /* Particles emitted at once when a cycle starts. */
    uint32_t max_particles; /* At most this many alive (1..100000); new ones are dropped beyond it. */
    bool world_space;       /* Particles stay where they were emitted; else they move with the emitter. */
    uint32_t seed;          /* Random seed (0 = from the entity), so a scene plays the same every time. */
    WPE_ParticleShape shape;
    WPE_Vec3 shape_size;
    /* The CURVE shape's control points (start, two handles, end) in the emitter's space, the same as a
     * slash's `points`: an emitter beside a slash on its entity, given the slash's points, spawns along it.
     */
    WPE_Vec3 curve[4];
    /* Motion. */
    float lifetime_min, lifetime_max; /* Seconds. */
    float speed_min, speed_max;       /* Initial speed, world units per second. */
    WPE_Vec3 direction;               /* Emission direction in the emitter's space. */
    float spread;                     /* Half-angle (radians) of the cone around `direction`. */
    /* Each particle's cone points away from the emitter's origin through where it spawned (`direction` for
     * particles at the origin): a ring or sphere bursts outward, and a negative speed pulls inward. */
    bool outward;
    WPE_Vec3 gravity; /* Acceleration in world space (units per second squared). */
    float drag;       /* Fraction of velocity lost per second (0..). */
    /* A sideways sway on top of the motion, like snowflakes or leaves: each particle drifts back and forth
     * along world X (and half as much along Z, out of step) at up to `flutter` units per second,
     * `flutter_rate` sways per second, from a random start. It moves the particles without changing their
     * velocity, so streaks and drag don't see it. 0: off. */
    float flutter, flutter_rate;
    WPE_Vec3 attractor;       /* A point in the emitter's space that pulls particles... */
    float attraction;         /* ...with this acceleration (units per second squared; < 0 pushes). */
    float attractor_radius;   /* Particles reaching this close to the attractor die (0: none do). */
    float spin_min, spin_max; /* Radians per second. */
    bool random_rotation;     /* Start each particle at a random angle. */
    /* Flips per second (a random rate between the two, either way round): the quad narrows to its edge and
     * opens again showing its back, like a falling leaf turning over. 0: flat. */
    float tumble_min, tumble_max;
    /* How much the scene's wind carries the particles: they drift along its direction at its strength x
     * `wind` meters per second, more in its gusts (wpe_particles_update_in_wind()). 0: not at all. */
    float wind;
    /* World-space emitters: particles reaching world height `land_y` from above come to rest there (no
     * more motion, spin or flip; drawn lower, lying on the ground) for the rest of their life. */
    bool land;
    float land_y;
    /* `land_y` is measured from the emitter's height when each particle appears, not from the world's zero:
     * one effect then works on any floor, and what it left on another floor stays there. */
    bool land_local;
    /* Debris (with `land`): 0 (default) comes to rest at the first touch, as above; above 0 a particle jumps
     * back up at `bounce` (.. 1; each particle its own 60..100% of it) times the speed it fell at, until it
     * no longer leaves the ground, slides on and stops. Then it tips onto a flat side (plain squares to the
     * nearest quarter turn, images to the nearest half, flips to flat) and lies there at its full size. */
    float bounce;
    /* What the ground takes from the speed along it at each touch, per speed lost to the impact, as real
     * friction does (0 ice, 0.5 default, 1 rough): hard hits brake more, and a slide lasts as long at any
     * frame rate. Only with `bounce`. */
    float friction;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 (default) .. 1, how much it
     * shines for a bloom effect; post_layer 0 (default) .. WPE_MAX_POST_LAYER, which effects with that layer
     * in their skip_layers leave alone. */
    float glow;
    uint32_t post_layer;
    /* Runtime state (read-only; reset by the add hook, freed by the remove hook). */
    WPE_Particle* particles;
    uint32_t count, capacity;
    float time;        /* Into the current cycle. */
    float accumulator; /* Fraction of a particle owed by `rate`. */
    uint64_t random;
    bool started; /* The current cycle's burst has been emitted. */
} WPE_ParticleEmitter;

/** @return A small endless fountain: 20 white particles a second rising in a 15-degree cone for one second,
 * shrinking and fading out, alpha blended in world space. @thread_safety Any thread */
WPE_ParticleEmitter wpe_particle_emitter_default(void);

/**
 * Advances every emitter by `dt`: cycles, bursts and steady emission, then motion, aging and removal of
 * expired particles. Large emitters are integrated on the job system; results do not depend on it.
 *
 * @param jobs Optional (NULL = this thread).
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_OUT_OF_MEMORY (an emitter could
 *         not grow to max_particles; logged).
 *
 * @thread_safety Thread owning the world (and the job system)
 */
WPE_Result wpe_particles_update(WPE_Ecs* ecs, WPE_JobSystem* jobs, float dt);

struct WPE_WindSettings; /* scene_render.h */

/** wpe_particles_update() with the scene's wind (scene_render.h; its strength, direction, gusts and clock),
 * which carries the particles of emitters with a `wind` amount. `wind` may be NULL (still air).
 * @thread_safety As wpe_particles_update() */
WPE_Result wpe_particles_update_in_wind(WPE_Ecs* ecs, WPE_JobSystem* jobs, float dt,
                                        const struct WPE_WindSettings* wind);

/** Emits `count` particles now (within max_particles), whether or not the emitter plays, from the emitter's
 * current transform (moved since the last wpe_scene_update_transforms() or not). @return The number
 * emitted. @thread_safety Thread owning the world */
uint32_t wpe_particles_emit(WPE_Ecs* ecs, WPE_Entity entity, uint32_t count);

/** Starts the emitter over: no particles, a fresh cycle with its burst, playing. @thread_safety Thread owning
 * the world */
void wpe_particles_restart(WPE_Ecs* ecs, WPE_Entity entity);

/** Removes every live particle and starts the cycle over (its burst comes again); the settings stay, playing
 * included. @thread_safety Thread owning the world */
void wpe_particles_clear(WPE_Ecs* ecs, WPE_Entity entity);

/**
 * Advances one emitter as if it played and looped, then puts `playing` and `loop` back: the editor shows a
 * selected emitter this way without changing the scene.
 *
 * @return As wpe_particles_update().
 *
 * @thread_safety Thread owning the world
 */
WPE_Result wpe_particles_preview(WPE_Ecs* ecs, WPE_Entity entity, float dt);

#define WPE_TRAIL_MAX_SAMPLES 96u

/** Where a trail's two edges were, and how long ago (seconds). */
typedef struct WPE_TrailSample {
    WPE_Vec3 base, tip;
    float age;
} WPE_TrailSample;

/**
 * A weapon trail: while `emitting`, it records each frame where the entities `base` and `tip` are, and draws
 * a ribbon between the two edges through the recent places, smoothed into curves between samples, fading from
 * color_start (the newest) to color_end (the oldest, `lifetime` seconds ago).
 */
typedef struct WPE_Trail {
    WPE_Entity base, tip;            /* The edges, e.g. points on a blade (WPE_ENTITY_NULL: no trail). */
    bool emitting;                   /* Recording (a swing); off, the trail fades away. */
    float lifetime;                  /* Seconds a recorded place lasts: the trail's length in time. */
    WPE_Vec4 color_start, color_end; /* RGBA at the newest and the oldest end. */
    float width_end;    /* At the oldest end the ribbon narrows toward the tip to this share (0..1). */
    uint32_t smoothing; /* Curve segments between samples (1..8; 1 = straight). */
    WPE_BillboardBlend blend;
    bool visible;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 (default) .. 1, how much it
     * shines for a bloom effect; post_layer 0 (default) .. WPE_MAX_POST_LAYER, which effects with that layer
     * in their skip_layers leave alone. */
    float glow;
    uint32_t post_layer;
    /* Runtime state (read-only; reset by the add hook). Newest first. */
    WPE_TrailSample samples[WPE_TRAIL_MAX_SAMPLES];
    uint32_t sample_count;
} WPE_Trail;

/** @return An additive, emitting, pale blue trail lasting 0.2 s, narrowing to 30% with 4 curve segments,
 * without edges yet. @thread_safety Any thread */
WPE_Trail wpe_trail_default(void);

/**
 * Advances every trail: ages its samples and drops those past their lifetime, then, while emitting, records
 * where its edges are now (their world transforms, so call it after wpe_scene_update_transforms()).
 *
 * @thread_safety Thread owning the world
 */
void wpe_trail_update(WPE_Ecs* ecs, float dt);

/** Forgets every recorded place (a teleport, a new swing that shouldn't join the last). @thread_safety Thread
 * owning the world */
void wpe_trail_clear(WPE_Ecs* ecs, WPE_Entity entity);

/** The most samples a marks component keeps (its `capacity`). */
#define WPE_MARKS_MAX_CAPACITY 16384u

/** A place a mark passed: the point (lifted over the ground), the entity's up there, its age and strength. */
typedef struct WPE_MarkSample {
    WPE_Vec3 point;
    WPE_Vec3 up;
    float age;      /* Seconds since it was laid. */
    float strength; /* 0..1: the share of the color's alpha it was laid with. */
    bool joined;    /* The mark runs on from the sample before (false: a stroke starts here). */
} WPE_MarkSample;

/**
 * Marks on the ground (skid marks, tracks in snow): while `emitting`, every `spacing` meters the entity moves
 * it records where it is, and draws a flat strip `width` wide through those places, across the way it went
 * and facing the entity's up (+Y). A pause in emitting, or a jump of over WPE_MARKS_JUMP meters (a teleport),
 * starts a new stroke. A mark stays `lifetime` seconds, then fades out over `fade`; past `capacity` samples
 * the oldest go first. Put the entity where the mark should lie: a tire's contact patch.
 */
typedef struct WPE_Marks {
    bool emitting;     /* Laying marks; off, the stroke ends. */
    float strength;    /* 0..1: the alpha share of marks laid from now on (a light skid, a hard one); 0 lays
                          none. */
    float width;       /* Meters across. */
    WPE_Vec4 color;    /* RGBA (alpha times strength, then the fade). */
    float lifetime;    /* Seconds a mark stays whole. */
    float fade;        /* Seconds it then takes to fade away. */
    float spacing;     /* Meters between samples. */
    float lift;        /* Meters above the entity, along its up (over the ground, against z-fighting). */
    uint32_t capacity; /* Samples kept at most (1..WPE_MARKS_MAX_CAPACITY). */
    WPE_BillboardBlend blend;
    bool visible;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 (default) .. 1, how much it
     * shines for a bloom effect; post_layer 0 (default) .. WPE_MAX_POST_LAYER, which effects with that layer
     * in their skip_layers leave alone. */
    float glow;
    uint32_t post_layer;
    /* Runtime state (read-only; reset by the add hook, freed by the remove hook): a ring, oldest first. */
    WPE_MarkSample* samples;
    uint32_t first, count, allocated;
    bool laying; /* Emitting at the last update: the next sample joins the stroke. */
} WPE_Marks;

/** Over this many meters between two samples a stroke breaks (the entity was moved, not driven). */
#define WPE_MARKS_JUMP 10.0f

/** @return Emitting, dark alpha marks 0.25 m wide (alpha 0.6), lasting 20 s and fading over 10 s, a sample
 * every 0.5 m, 0.03 m up, at most 512 samples. @thread_safety Any thread */
WPE_Marks wpe_marks_default(void);

/**
 * Advances every marks component: ages its samples and drops those past `lifetime + fade`, then, while
 * emitting with a strength above 0, records where its entity is (its world transform, so call it after
 * wpe_scene_update_transforms()). Allocates a component's samples on first use and when its capacity changes
 * (dropping its marks).
 *
 * @return WPE_RESULT_OK, or WPE_RESULT_ERROR_OUT_OF_MEMORY (that component lays nothing this time).
 * @thread_safety Thread owning the world
 */
WPE_Result wpe_marks_update(WPE_Ecs* ecs, float dt);

/** Removes every mark the entity's component has laid. @thread_safety Thread owning the world */
void wpe_marks_clear(WPE_Ecs* ecs, WPE_Entity entity);

/** The most subdivision steps of a lightning bolt (its `detail`: 2^detail pieces). */
#define WPE_LIGHTNING_MAX_DETAIL 7u
/** The most forks a lightning arc has (its `branches`). */
#define WPE_LIGHTNING_MAX_BRANCHES 16u
/** The largest lightning seed (scripts and scene files keep seeds exact as numbers). */
#define WPE_LIGHTNING_MAX_SEED 16777215u
/** Points wpe_lightning_build() may write: every bolt at the most detail. */
#define WPE_LIGHTNING_MAX_POINTS (((1u << WPE_LIGHTNING_MAX_DETAIL) + 1u) * (WPE_LIGHTNING_MAX_BRANCHES + 1u))

/**
 * A lightning arc: a jagged bolt from the entity's origin to `target`'s (or, without one, to `tip` in the
 * entity's space), with `branches` forks splitting off it. The shape comes from splitting the line in two
 * and pushing the middle aside at random, again and again (`detail` times), and changes every `flicker`
 * seconds. Each bolt is a white-hot `core_color` line `thickness` wide inside a soft `color` glow; `voltage`
 * makes it more jagged, brighter and its glow wider. Drawn facing the camera, additive by default, with
 * `glow` 1 so a bloom effect lights it up. Tesla coils (two terminals, or `spread` to reach out at random),
 * chain lightning (`duration` and wpe_lightning_strike()), sparking machines.
 */
typedef struct WPE_Lightning {
    WPE_Entity target;   /* Where the bolt ends: this entity's origin (WPE_ENTITY_NULL: at `tip`). */
    WPE_Vec3 tip;        /* Where it ends without a target, in the entity's space. */
    float thickness;     /* Meters across the core; the glow around it is 2.5..6 times wider by voltage. */
    uint32_t branches;   /* Forks (0..WPE_LIGHTNING_MAX_BRANCHES), thinner and dimmer than the bolt. */
    float voltage;       /* 0..1: how jagged, how bright and how wide its glow. */
    float flicker;       /* Seconds each shape lasts (0: one shape, until struck again). */
    float spread;        /* Meters the end wanders from where it is, a new place every shape (0: none). */
    uint32_t detail;     /* 1..WPE_LIGHTNING_MAX_DETAIL: 2^detail pieces along the bolt. */
    WPE_Vec4 color;      /* The glow (RGBA 0..1). */
    WPE_Vec4 core_color; /* The core (RGBA 0..1). */
    uint32_t seed;  /* 0..WPE_LIGHTNING_MAX_SEED: shapes come from it, the entity and the shape's number. */
    float duration; /* Seconds it shows after wpe_lightning_strike(), then hides (0: until hidden). */
    WPE_BillboardBlend blend;
    bool visible;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 .. 1 (default 1), how much
     * it shines for a bloom effect; post_layer 0 (default) .. WPE_MAX_POST_LAYER. */
    float glow;
    uint32_t post_layer;
    /* Runtime state (not saved): seconds into the current shape, its number, seconds left to show. */
    float time;
    uint32_t shape;
    float remaining;
} WPE_Lightning;

/** One bolt of a lightning arc: `count` points from `first` in the points wpe_lightning_build() wrote. */
typedef struct WPE_LightningBolt {
    uint32_t first, count;
    float width;      /* Share of the arc's thickness (1 for the main bolt). */
    float brightness; /* Share of its colors' alpha (flickering with each shape). */
    bool tapers;      /* Narrows to nothing at its far end (forks do). */
} WPE_LightningBolt;

/** @return A visible bolt 2 m up the entity's Y axis: 0.04 m core, 3 forks, voltage 0.5, a new shape every
 * 0.05 s, detail 5, blue-white glow around a white core, additive, glow 1. @thread_safety Any thread */
WPE_Lightning wpe_lightning_default(void);

/**
 * Advances every lightning arc: a new shape once `flicker` seconds have passed, and hides struck arcs whose
 * `duration` ran out.
 *
 * @thread_safety Thread owning the world
 */
void wpe_lightning_update(WPE_Ecs* ecs, float dt);

/** Gives the entity's arc a new shape now and shows it (for `duration` seconds, if set): a strike.
 * @thread_safety Thread owning the world */
void wpe_lightning_strike(WPE_Ecs* ecs, WPE_Entity entity);

/**
 * Builds the current shape of an arc running from `start` to `end` (world space; the spread is added to the
 * end here). The main bolt comes first and runs exactly from `start` to the (spread) end; forks follow.
 * Deterministic: the same settings, salt and shape number give the same points.
 *
 * @param salt Mixed into the seed so arcs with the same settings differ (the scene renderer passes the
 *        entity's index).
 * @param points Receives up to WPE_LIGHTNING_MAX_POINTS points.
 * @param bolts Receives up to 1 + WPE_LIGHTNING_MAX_BRANCHES bolts.
 * @return The number of bolts written (1 + branches).
 * @thread_safety Any thread
 */
uint32_t wpe_lightning_build(const WPE_Lightning* lightning, uint32_t salt, WPE_Vec3 start, WPE_Vec3 end,
                             WPE_Vec3* points, WPE_LightningBolt* bolts);

/**
 * Where an entity's arc starts and ends in the world (from its transform and its target's, or `tip`).
 *
 * @return false when the entity has no arc or no transform.
 * @thread_safety Thread owning the world
 */
bool wpe_lightning_ends(const WPE_Ecs* ecs, WPE_Entity entity, WPE_Vec3* out_start, WPE_Vec3* out_end);

/** Places a flame remembers (its past from the root to the tip). */
#define WPE_FLAME_SAMPLES 24u
/** Points along a flame (wpe_flame_spine()). */
#define WPE_FLAME_POINTS 13u
/** The longest ago (seconds) a flame's tip looks back, however tall and slow it is. */
#define WPE_FLAME_MAX_LIFE 4.0f
/** The largest flame seed (scripts and scene files keep seeds exact as numbers). */
#define WPE_FLAME_MAX_SEED 16777215u

/** Where a flame's source was `age` seconds ago, and how far the air has carried what left it since. */
typedef struct WPE_FlameSample {
    WPE_Vec3 position, drift;
    float age;
} WPE_FlameSample;

/**
 * A stylized flame: it burns up (world +Y, however the entity is turned) from the entity's origin, round at
 * the foot, drawn out to a licking tip, in three flat bands of color. What burns at its tip left the source
 * `height / speed` seconds ago, so it leans back from movement, whips round in turns, flattens in a jump and
 * streams up in a fall by itself; the scene's wind bends it. Drawn facing the camera (a flame seen from
 * straight above or below shows little of itself). The entity's scale sizes it (X its width, Y its height).
 */
typedef struct WPE_Flame {
    float height;     /* Meters from the source to the tip, standing still. */
    float width;      /* Meters across at its widest. */
    float strength;   /* 0..1: how high it burns (0: out); tween it to light it or put it out. */
    float speed;      /* Meters a second it rises: faster licks quicker, and trails less behind movement. */
    float trail;      /* 0..2: how much it is left behind by movement (0: upright, 1: as real smoke). */
    float wind;       /* How much the scene's wind bends it (0: not at all). */
    float turbulence; /* 0..1: how wildly it licks and breaks up (0: a smooth drop). */
    float tongues;    /* 1..16: how many tongues fit across it. */
    float soft;       /* 0..1: how much its bands blend into each other (0: flat, like a cartoon's). */
    WPE_Vec4 core_color, color, edge_color; /* From the inside out (RGBA 0..1). */
    uint32_t seed; /* 0..WPE_FLAME_MAX_SEED: its licking comes from it and the entity. */
    WPE_BillboardBlend blend;
    bool visible;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 .. 1 (default 1), how much
     * it shines for a bloom effect; post_layer 0 (default) .. WPE_MAX_POST_LAYER. */
    float glow;
    uint32_t post_layer;
    /* Runtime state (not saved): its past, newest first; where it was at the last update; meters risen. */
    WPE_FlameSample samples[WPE_FLAME_SAMPLES];
    uint32_t sample_count;
    WPE_Vec3 last;
    bool placed;
    float rise;
} WPE_Flame;

/** @return A visible warm flame, 1 m tall and 0.5 m wide, rising at 2.5 m/s, trail 0.5, wind 1, turbulence
 * 0.6, 3 tongues, soft 0.15, alpha blended, glow 1. @thread_safety Any thread */
WPE_Flame wpe_flame_default(void);

/**
 * Moves every flame on: it rises, and remembers where its entity is now. An entity that jumps more than 3 m
 * in one update takes its flame along whole. Call it after wpe_scene_update_transforms(); `wind` may be NULL
 * (still air).
 *
 * @thread_safety Thread owning the world
 */
void wpe_flame_update(WPE_Ecs* ecs, float dt, const struct WPE_WindSettings* wind);

/**
 * A flame's middle line now, from its foot (a little below the source) to its tip, in world space.
 *
 * @param world The entity's world matrix.
 * @param out_width Receives its width in meters (scaled, and thinner as `strength` goes to 0).
 * @return false when there is nothing to draw (strength, height, width or the scale is 0) or an argument is
 *         NULL.
 * @thread_safety Any thread
 */
bool wpe_flame_spine(const WPE_Flame* flame, const WPE_Mat4* world, WPE_Vec3 out_points[WPE_FLAME_POINTS],
                     float* out_width);

/** The most segments a rope has (WPE_Rope.segments); it has one point more. */
#define WPE_ROPE_MAX_SEGMENTS 32u
/** Seconds of one step of a rope's simulation (ropes step this often whatever the frame rate). */
#define WPE_ROPE_STEP (1.0f / 120.0f)

/**
 * A rope: `segments` pieces `length` meters long in all, hanging from the entity's origin and swinging under
 * gravity and the scene's wind (verlet points, so it keeps its length and settles naturally). Tied to
 * `target`'s origin, it hangs between the two; otherwise its end is free and may `carry` an entity there
 * (placed at the end and turned with its +Y up along the rope: a lantern on a chain). A sphere of
 * `collider_radius` around `collider`'s origin pushes it away (a body its hair or a cape falls over). Drawn
 * as a ribbon facing the camera, `width` wide narrowing to `width_end` of it at the end, shaded round like a
 * tube when lit, in `color` times its image (tiled every `tile` meters along it; 0: once along the whole).
 * Hair, chains, cables, vines, bell ropes, mooring lines.
 */
typedef struct WPE_Rope {
    WPE_Entity target; /* The other end is tied here (WPE_ENTITY_NULL: it hangs free). */
    WPE_Entity carry;  /* Hung on the free end by its origin (WPE_ENTITY_NULL: none); a model hangs below it
                        * in a child. */
    float end_weight;  /* 1..1000: how many times as heavy the free end is as each piece of the rope (a
                        * lantern on a chain: 10; it pulls the rope straight and the wind moves it less). */
    float length;      /* Meters, all its segments together (it stretches a little under load). */
    uint32_t segments; /* 1..WPE_ROPE_MAX_SEGMENTS: more bend more smoothly. */
    float width;       /* Meters across. */
    float width_end;   /* 0..1: the share of `width` it narrows to at its end (hair 0.2). */
    WPE_Vec4 color;    /* RGBA, times the image. */
    WPE_AssetHandle image; /* WPE_ASSET_IMAGE or WPE_ASSET_NONE: plain color. */
    float tile;            /* Meters along it per repeat of the image (0: stretched once along it). */
    float gravity;         /* m/s^2 down (9.81: as the world; less floats, like hair in water). */
    float wind;            /* How much the scene's wind pushes it (0: not at all; 1: a cloth rope's share). */
    float damping;         /* 0..1: how much of its swing it loses each second (0 swings on and on). */
    float stiffness;       /* 0..1: how firmly it keeps its length (1: firm; lower: elastic, bouncy). */
    WPE_Entity collider;   /* A sphere around this entity's origin pushes it away (WPE_ENTITY_NULL: none). */
    float collider_radius; /* Meters. */
    WPE_BillboardBlend blend;
    bool lit; /* Shaded by the scene's lights and shadows (else its own colors). */
    bool visible;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer), as other effects'. */
    float glow;
    uint32_t post_layer;
    /* Runtime state (read-only; reset by the add hook). */
    const WPE_Texture* texture; /* Resolved from `image` by the add hook. */
    WPE_Vec3 points[WPE_ROPE_MAX_SEGMENTS + 1u];
    WPE_Vec3 previous[WPE_ROPE_MAX_SEGMENTS + 1u];
    WPE_Vec3 anchor, end; /* Where the ends were pinned at the last step. */
    uint32_t point_count; /* 0 until it is laid out at its first update. */
    float pending;        /* Seconds not stepped yet (under one step). */
} WPE_Rope;

/** @return A 2 m rope of 12 segments, 4 cm thick, brown, lit, swinging in the wind, free at its end.
 * @thread_safety Any thread */
WPE_Rope wpe_rope_default(void);

/**
 * Steps every rope by `dt` seconds of game time in steps of WPE_ROPE_STEP (at most 8 a call: a long frame
 * slows them rather than stretching them), with the ends pinned to their entities' world origins (moving
 * smoothly from the last frame's place over the steps), then places what they carry. A rope that has no
 * points yet, has changed its segments, or whose entity jumped far, is laid out straight (down, or to its
 * target). Call it after wpe_scene_update_transforms(); `wind` may be NULL (still air). With `carry` false
 * (an editor's edit frames) carried entities are left where they are.
 *
 * @return true when a rope placed an entity it carries: update the transforms again for it to show there.
 * @thread_safety Thread owning the world
 */
bool wpe_rope_update(WPE_Ecs* ecs, float dt, const struct WPE_WindSettings* wind, bool carry);

/** Lays a rope out straight again at its next update (after a teleport, or to drop its swing).
 * @thread_safety Thread owning the world */
void wpe_rope_reset(WPE_Ecs* ecs, WPE_Entity entity);

/** The most points a cloth has along either side (WPE_Cloth.columns, rows). */
#define WPE_CLOTH_MAX_SIDE 16u

/** Where a cloth is held. */
typedef enum WPE_ClothPin {
    WPE_CLOTH_PIN_TOP = 0,     /* Its whole top edge: a banner, a curtain, a cape. */
    WPE_CLOTH_PIN_TOP_CORNERS, /* Its two top corners: a sheet on a line, sagging between them. */
    WPE_CLOTH_PIN_LEFT,        /* Its whole left edge: a flag on a pole. */
} WPE_ClothPin;

/**
 * A cloth: a sheet `width` by `height` meters of `columns` x `rows` points, held to the entity where it is
 * pinned and moving under gravity and the scene's wind (verlet points kept at their spacing, plus bending
 * links `stiffness` firm). At rest it hangs in the entity's X-Y plane: pinned at the top it spreads across X
 * either side of the origin and hangs down -Y; pinned at the left it runs from the origin along +X (a flag;
 * the pole is the entity's Y axis, the flag hanging down from the origin). Pinned points follow the entity
 * (a bone, for a cape). The wind pushes it by how squarely it meets it, so a flag ripples and a curtain
 * billows. A sphere of `collider_radius` around `collider`'s origin keeps it off a body. Drawn on both
 * sides, `color` times its image, stretched over it (the image's top-left at the sheet's top-left corner).
 */
typedef struct WPE_Cloth {
    float width, height; /* Meters. */
    uint32_t columns;    /* Points across: 2..WPE_CLOTH_MAX_SIDE. */
    uint32_t rows;       /* Points down: 2..WPE_CLOTH_MAX_SIDE. */
    WPE_ClothPin pin;
    WPE_Vec4 color;        /* RGBA, times the image. */
    WPE_AssetHandle image; /* WPE_ASSET_IMAGE or WPE_ASSET_NONE: plain color. */
    float gravity;         /* m/s^2 down (9.81: as the world). */
    float wind;            /* How much the scene's wind pushes it (1: a flag; 0: not at all). */
    float damping;         /* 0..1: how much of its motion it loses each second. */
    float stiffness;       /* 0..1: how firmly it resists bending (0 silk, 1 canvas). */
    WPE_Entity collider;   /* A sphere around this entity's origin keeps it off (WPE_ENTITY_NULL: none). */
    float collider_radius; /* Meters. */
    WPE_BillboardBlend blend;
    bool lit;
    bool visible;
    float glow;
    uint32_t post_layer;
    /* Runtime state (read-only; reset by the add hook). Points row by row from the top-left. */
    const WPE_Texture* texture; /* Resolved from `image` by the add hook. */
    WPE_Vec3 points[WPE_CLOTH_MAX_SIDE * WPE_CLOTH_MAX_SIDE];
    WPE_Vec3 previous[WPE_CLOTH_MAX_SIDE * WPE_CLOTH_MAX_SIDE];
    WPE_Mat4 last_world;  /* The entity's world matrix at the last update (pinned points slide from it). */
    uint32_t point_count; /* 0 until it is laid out at its first update. */
    uint32_t layout;      /* The grid and pin it was laid out with (a change lays it out again). */
    float pending;        /* Seconds not stepped yet (under one step). */
} WPE_Cloth;

/** @return A 1 x 1.4 m banner of 10 x 12 points pinned along its top, off-white, lit, in the wind.
 * @thread_safety Any thread */
WPE_Cloth wpe_cloth_default(void);

/**
 * Steps every cloth by `dt` seconds of game time in steps of WPE_ROPE_STEP (at most 8 a call), the pinned
 * points following the entity smoothly from the last update's place. A cloth with no points yet, a changed
 * grid or pin, or whose entity jumped far is laid out flat at rest. Call it after
 * wpe_scene_update_transforms(); `wind` may be NULL (still air).
 *
 * @thread_safety Thread owning the world
 */
void wpe_cloth_update(WPE_Ecs* ecs, float dt, const struct WPE_WindSettings* wind);

/** Lays a cloth out flat again at its next update. @thread_safety Thread owning the world */
void wpe_cloth_reset(WPE_Ecs* ecs, WPE_Entity entity);

/** Whether point (column, row) of a cloth is pinned. @thread_safety Any thread */
bool wpe_cloth_pinned(const WPE_Cloth* cloth, uint32_t column, uint32_t row);

/**
 * A spring bone: the entity (a bone of a skinned model, or any child entity) swings around the pose it has
 * each frame (its animation's, or the one it was left in), as if its `tip` were a weight on a spring: when
 * its parent moves it trails behind, overshoots and settles back, gravity and the scene's wind pull on it,
 * and it never turns more than `max_angle` from the pose. Only its rotation changes. Coat tails, capes
 * made of bones, hair, ears, tails, antennae, a hanging sign.
 */
typedef struct WPE_SpringBone {
    WPE_Vec3 tip;    /* The swinging end, in the entity's own space (glTF bones point along +Y: 0.5 m up). */
    float stiffness; /* 0..1: how quickly it springs back to its pose (0 floppy, 1 nearly rigid). */
    float damping;   /* 0..1: 0 wobbles on and on, 1 settles back without overshooting (a damping ratio). */
    float drag;      /* How much moving through the air pushes the tip back (0: none; coat tails 1). */
    float gravity;   /* m/s^2 pulling the tip down beyond the pose (0: the pose already hangs). */
    float wind;      /* How much the scene's wind pushes the tip (0: not at all). */
    float max_angle; /* Radians it may turn from its pose, 0..pi. */
    /* Runtime state (read-only; reset by the add hook). */
    WPE_Vec3 point, previous;          /* The tip's simulated world position, now and a step ago. */
    WPE_Vec3 last_origin, last_target; /* The entity's origin and posed tip at the last update. */
    WPE_Quat base;                     /* The local rotation its pose had (what it swings around). */
    WPE_Quat written; /* The local rotation it was last given (unchanged: the pose wasn't redone). */
    float swing;      /* Radians it is turned from its pose now. */
    bool started;     /* False until its first update. */
    float pending;    /* Seconds not stepped yet (under one step). */
} WPE_SpringBone;

/** @return A spring bone with its tip 0.5 m along +Y, stiffness 0.4, damping 0.3, drag 0.5, no gravity,
 * wind 0.5, max angle 70 degrees. @thread_safety Any thread */
WPE_SpringBone wpe_spring_bone_default(void);

/**
 * Swings every spring bone by `dt` seconds of game time (steps of WPE_ROPE_STEP, at most 8 a call) and
 * turns it to where its tip is. Call it after the animation and wpe_scene_update_transforms(): it reads the
 * posed world matrices. `wind` may be NULL.
 *
 * @return true when it turned any: update the transforms again for them (and their children) to show it.
 * @thread_safety Thread owning the world
 */
bool wpe_spring_bones_update(WPE_Ecs* ecs, float dt, const struct WPE_WindSettings* wind);

/** Drops a spring bone's swing: it starts from its pose again at its next update. @thread_safety Thread
 * owning the world */
void wpe_spring_bone_reset(WPE_Ecs* ecs, WPE_Entity entity);

/** The most images one afterimages component keeps. */
#define WPE_AFTERIMAGES_MAX 32u

/** One mesh of an afterimage, posed as it was. */
typedef struct WPE_AfterimageMesh {
    WPE_MeshRenderer look; /* The mesh as it was (no joints; a reference to its model is held). */
    WPE_Mat4 world;        /* Its world matrix (identity for skinned meshes). */
    WPE_Mat4* palette;     /* look.joint_count world-space skinning matrices, or NULL. */
} WPE_AfterimageMesh;

typedef struct WPE_Afterimage {
    WPE_AfterimageMesh* meshes; /* Owned: one block with the palettes. */
    uint32_t mesh_count;
    float age; /* Seconds since it was left. */
} WPE_Afterimage;

/**
 * Afterimages: while `emitting`, every `interval` seconds (once it has moved `spacing` meters) a copy of all
 * the meshes in the entity's subtree (a skinned character, its hat, the sword in its hand) stays behind,
 * posed as they were, unlit, tinted `color`, and fades out over `lifetime`. Put it on the model's top entity.
 * The copies are pictures, not entities: they cast no shadow, collide with nothing and need no cleaning up,
 * but they go with the entity (turn `emitting` off and let them fade first).
 */
typedef struct WPE_Afterimages {
    bool emitting;       /* Leaving images; turned on, the first is left at once. */
    float interval;      /* Seconds between images (at most one a frame). */
    float spacing;       /* Meters it must move between images (0: also in place, a flip on the spot). */
    float lifetime;      /* Seconds an image takes to fade out. */
    WPE_Vec4 color;      /* Tint: rgb, laid over the texture by its w (1: the color alone). */
    float transparency;  /* 0..1: how see-through an image starts. */
    WPE_Vec3 offset;     /* World-space shift of images (a little away from the camera: behind the model). */
    uint32_t max_images; /* 1..WPE_AFTERIMAGES_MAX; past it the oldest goes. */
    bool visible;
    float glow; /* 0 (default) .. 1: how much images shine for a bloom effect (at least the mesh's own). */
    /* Runtime state (read-only; reset by the add hook, freed by the remove hook). */
    WPE_Afterimage images[WPE_AFTERIMAGES_MAX]; /* Oldest first. */
    uint32_t count;
    float wait;               /* Seconds to the next image. */
    WPE_Vec3 last;            /* Where the entity was at the last image. */
    bool started;             /* Has left one since emitting was turned on. */
    bool leave;               /* wpe_afterimages_leave(): one more at the next update. */
    WPE_AssetManager* assets; /* Borrowed: holds the images' models. */
} WPE_Afterimages;

/** @return Emitting, an image every 0.05 s and 0.1 m, fading over 0.3 s from 35% see-through, tinted cyan
 * (0.65 of the color), at most 16. @thread_safety Any thread */
WPE_Afterimages wpe_afterimages_default(void);

/**
 * Ages every component's images by `dt` seconds of game time, frees the faded ones and leaves new ones. Call
 * it after everything that moves entities or poses bones (it reads world matrices).
 *
 * @return WPE_RESULT_OK, or WPE_RESULT_ERROR_OUT_OF_MEMORY (that image is not left).
 * @thread_safety Thread owning the world
 */
WPE_Result wpe_afterimages_update(WPE_Ecs* ecs, float dt);

/** Leaves one image at the next update, emitting or not. @thread_safety Thread owning the world */
void wpe_afterimages_leave(WPE_Ecs* ecs, WPE_Entity entity);

/** Removes every image the entity has left. @thread_safety Thread owning the world */
void wpe_afterimages_clear(WPE_Ecs* ecs, WPE_Entity entity);

/**
 * A slash: a cubic Bezier curve (four control points in the entity's space) along which a glowing ribbon
 * sweeps when played. The visible piece is `length` of the curve long: its head runs from the start to the
 * end over `duration` seconds and its tail follows until the slash is gone. The ribbon faces the camera and
 * is `width` wide in its middle, thin at both ends; its color goes from color_tail to color_head.
 */
typedef struct WPE_Slash {
    WPE_Vec3 points[4]; /* Control points in the entity's space (start, two handles, end). */
    float width;        /* Widest, in the middle of the visible piece (world units). */
    float length;       /* The visible piece's share of the curve (0..16; above 1: whole for a while). */
    float duration;     /* Seconds for the whole sweep. */
    WPE_Vec4 color_head, color_tail; /* RGBA at the leading and trailing ends. */
    WPE_BillboardBlend blend;
    uint32_t segments; /* Quads along the visible piece (2..64). */
    WPE_Entity head;   /* Optional: a child of the entity moved to the head as it sweeps (sparks, a light). */
    bool even;         /* Sweep at an even speed along the curve (else at the curve parameter's pace). */
    bool visible;
    /* Post-processing looks (also scripts: wpe.set_glow / set_post_layer): glow 0 (default) .. 1, how much it
     * shines for a bloom effect; post_layer 0 (default) .. WPE_MAX_POST_LAYER, which effects with that layer
     * in their skip_layers leave alone. */
    float glow;
    uint32_t post_layer;
    bool playing;             /* Sweeping; it stops (and disappears) at the end. */
    float time;               /* Seconds into the sweep. */
    float distortion;         /* Pixels the screen around the visible piece is pushed across it (0: none). */
    float distortion_width;   /* Pixels from the piece at which the push has fallen to about a third. */
    WPE_Vec4 distortion_tint; /* A color cast in the distortion, by its alpha. */
} WPE_Slash;

/** @return A 1.2 m crescent in the entity's XY plane, 0.25 m wide, sweeping evenly in 0.3 s with half of it
 * visible, additive white-blue, not playing. @thread_safety Any thread */
WPE_Slash wpe_slash_default(void);

/** @return The point at `t` (0..1) along a slash's curve, in the entity's space. @thread_safety Any thread */
WPE_Vec3 wpe_slash_point(const WPE_Slash* slash, float t);

/** @return The point `along` (0..1) of the way along a slash's curve, in the entity's space: by length when
 * `even`, else at the curve parameter `along`. The sweep and its head go this way. @thread_safety Any thread
 */
WPE_Vec3 wpe_slash_point_along(const WPE_Slash* slash, float along);

/** Plays a slash from the start. @thread_safety Thread owning the world */
void wpe_slash_play(WPE_Ecs* ecs, WPE_Entity entity);

/**
 * Advances playing slashes and moves each one's `head` entity to where its head is.
 *
 * @thread_safety Thread owning the world
 */
void wpe_slash_update(WPE_Ecs* ecs, float dt);

/**
 * Retro water (after the Sega Saturn's): on an entity with a WPE_MeshRenderer, the vertex shader lifts each
 * vertex by two sine waves crossing along world X and Z (so neighbouring water meshes line up), tilts its
 * lighting normal with the slope and changes its brightness by `shimmer`. Only vertices move, so the mesh
 * needs enough of them (a plane with a segment every meter or so). Pair it with the mesh's uv_scroll for
 * flow.
 */
typedef struct WPE_Water {
    float amplitude;  /* Meters the surface rises and falls (each wave half of it). 0: flat. */
    float wavelength; /* Meters between crests (> 0); the second wave's are 3/4 of it. */
    float speed;      /* Meters per second the crests travel. */
    float shimmer;    /* 0..1: how much vertices brighten and darken as the waves pass. */
    float wpe__time;  /* Runtime: seconds into the wave cycle (wrapped), moved by wpe_surface_update(). */
} WPE_Water;

/** @return Waves 0.1 m high, 3 m apart, moving at 1 m/s, with a 0.2 shimmer. @thread_safety Any thread */
WPE_Water wpe_water_default(void);

/** The shapes of a WPE_Bulge. */
typedef enum WPE_BulgeShape {
    WPE_BULGE_RIDGE = 0, /* A straight ridge across its way: a shockwave running along the floor. */
    WPE_BULGE_RING       /* A ring of `radius` around it; radius 0: a round hump. */
} WPE_BulgeShape;

/**
 * A swelling in the ground: the vertex shader pushes up the vertices of every mesh with a `bend`
 * (WPE_MeshRenderer) around the entity, with their lighting and shadows. Its entity stands on the surface:
 * move it and the bulge travels through the floor. It keeps its size in meters whatever the entity's scale.
 * Colliders stay flat (it is a picture), so what stands there can be lifted by wpe_bulge_lift().
 */
typedef struct WPE_Bulge {
    WPE_BulgeShape shape;
    float height; /* Meters the crest rises; negative: a dent. */
    float width;  /* Meters from flat ground over the crest to flat ground (> 0). */
    float length; /* Ridges: meters across (> 0); the ends slope down. */
    float radius; /* Rings: meters from the entity to the crest (>= 0). */
    float depth;  /* Meters below (and above) the entity over which the bulge fades (> 0): how far down a
                     floor's front face stretches. */
    float lean;   /* Meters the crest leans toward the entity's +X (a ring's: outward) per meter it rises. */
    float rough;  /* 0..1: how lumpy it is, as broken ground. */
    bool visible;
} WPE_Bulge;

/** @return A visible ridge 0.6 m high, 2 m wide and 4 m long, fading over 1 m, not leaning, 0.3 rough (a
 * ring's radius 0). @thread_safety Any thread */
WPE_Bulge wpe_bulge_default(void);

/** @return How many meters the world's bulges lift the ground at a point on it (of a mesh with `bend` 1):
 * negative in a dent. Entities' world matrices as last updated. @thread_safety Thread owning the world */
float wpe_bulge_lift(const WPE_Ecs* ecs, WPE_Vec3 point);

/**
 * A round shadow dropped straight down from a point of the entity (its origin plus `offset`, in the entity's
 * space), darkening every mesh below it that receives shadows, except the entity's own (and its children's):
 * it shows where something stands or will land, which a side view hides. It shrinks (by `shrink`) and fades
 * out as the ground falls away, gone `reach` meters down. Surfaces up to half the radius above the point (a
 * slope rising beside the feet) take it too. Billboards and particles don't.
 */
typedef struct WPE_BlobShadow {
    float radius;    /* Meters, on the ground right below. */
    float opacity;   /* 0..1: how dark its middle gets right below. */
    float reach;     /* Meters down it reaches (> 0). */
    float softness;  /* 0..1: the share of the radius over which its edge fades (0: a hard edge). */
    float shrink;    /* 0..1: the share of the radius gone at `reach` (0: the same size all the way down). */
    WPE_Vec3 offset; /* Where it drops from, in the entity's space. */
} WPE_BlobShadow;

/** @return Radius 0.4 m, opacity 0.5, reach 8 m, softness 0.5, shrink 0.5, from the origin. @thread_safety
 * Any thread */
WPE_BlobShadow wpe_blob_shadow_default(void);

/**
 * Animates surfaces: moves every mesh's uv_offset by its uv_scroll and advances every water's waves.
 *
 * @thread_safety Thread owning the world
 */
void wpe_surface_update(WPE_Ecs* ecs, float dt);

/** Points in each curve wpe_slash_distortions() fills (x, y and depth each). */
#define WPE_SLASH_DISTORTION_POINTS 33u

/**
 * The screen distortions of playing, visible slashes with a `distortion`, for wpe_postfx_curve_distort():
 * each one's visible piece projected onto a width x height screen through view_projection (world matrices
 * as last updated). Points behind the camera end a curve. The distortion fades out over the sweep's last
 * fifth.
 *
 * @param out_points  max * WPE_SLASH_DISTORTION_POINTS * 3 floats; out_params[k].points point into them.
 * @return How many of out_params were filled (at most max).
 * @thread_safety Thread owning the world
 */
uint32_t wpe_slash_distortions(WPE_Ecs* ecs, const WPE_Mat4* view_projection, uint32_t width, uint32_t height,
                               WPE_CurveDistortParams* out_params, float* out_points, uint32_t max);
/** @return A visible, lit, single-sided (as the material says) mesh renderer of `mesh` in `model` that casts
 * and receives shadows, without a skin. @thread_safety Any thread */
WPE_MeshRenderer wpe_mesh_renderer_default(WPE_AssetHandle model, uint32_t mesh);

/** @return A perspective camera with a 60 degree vertical FOV, near 0.1, far 500. @thread_safety Any thread
 */
WPE_Camera wpe_camera_default(void);

/** The defaults of a mesh's dissolve settings (wpe_mesh_renderer_default() uses them). */
#define WPE_DISSOLVE_EDGE 0.08f
#define WPE_DISSOLVE_COLOR wpe_vec4(1.0f, 0.55f, 0.15f, 1.0f)
#define WPE_DISSOLVE_SCALE 0.25f

/** The defaults of a mesh's coat settings (wpe_mesh_renderer_default() uses them): weathered stone. */
#define WPE_COAT_COLOR wpe_vec4(0.56f, 0.55f, 0.52f, 1.0f)
#define WPE_COAT_MOTTLE 0.35f
#define WPE_COAT_EDGE 0.06f
#define WPE_COAT_EDGE_COLOR wpe_vec4(0.16f, 0.15f, 0.14f, 0.0f)
#define WPE_COAT_SCALE 0.25f
/** A hologram's defaults (WPE_MeshRenderer.hologram_*). */
#define WPE_HOLOGRAM_COLOR wpe_vec4(0.3f, 0.75f, 1.0f, 0.5f)
#define WPE_HOLOGRAM_LINES 3.0f
#define WPE_HOLOGRAM_FLICKER 0.15f
#define WPE_HOLOGRAM_GLITCH 0.15f

/** @return A white light of the given type: intensity 1, range 10, cones 20/30 degrees. @thread_safety Any
 * thread */
WPE_Light wpe_light_default(WPE_LightType type);

/**
 * Registers WPE_COMP_MESH, WPE_COMP_CAMERA, WPE_COMP_LIGHT, WPE_COMP_ANIMATOR, WPE_COMP_BILLBOARD and
 * WPE_COMP_PARTICLES, WPE_COMP_TRAIL, WPE_COMP_MARKS, WPE_COMP_LIGHTNING, WPE_COMP_FLAME, WPE_COMP_ROPE,
 * WPE_COMP_CLOTH, WPE_COMP_SPRING_BONE, WPE_COMP_SLASH, WPE_COMP_WATER, WPE_COMP_BLOB_SHADOW,
 * WPE_COMP_ANIM_STATES and WPE_COMP_ENV_ZONE (graphics/env_zone.h). Scene components must be registered too
 * (wpe_scene_register_components()).
 *
 * @param assets Borrowed; must outlive the world (component hooks release model references).
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or a registration error.
 *
 * @thread_safety Thread owning the world (which must also own the asset manager)
 */
[[nodiscard]] WPE_Result wpe_graphics_register_components(WPE_Ecs* ecs, WPE_AssetManager* assets);

typedef struct WPE_InstantiateOptions {
    uint32_t animation; /* Animation to attach (WPE_MODEL_NONE for none). Attached paused at time 0. */
    bool play;          /* Start the attached animation immediately (looping). */
} WPE_InstantiateOptions;

/**
 * Creates entities for a model's default scene: a root entity named "model" with one entity per
 * node beneath it, carrying Transform, Hierarchy, Name and, for mesh nodes, WPE_MeshRenderer.
 * Skins are bound to the created joint entities.
 *
 * @param assets The manager given to wpe_graphics_register_components().
 * @param model A WPE_ASSET_MODEL handle. Every created mesh renderer (and the animator) holds its
 *              own reference, so the caller may release theirs afterwards.
 * @param options Optional (NULL = no animator).
 * @param out_root Receives the root entity; destroy the instance with wpe_scene_destroy_recursive().
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_INVALID_ARG (not a model handle,
 *         or bad animation index), WPE_RESULT_ERROR_PARSE (skin references joints outside the
 *         model), or an ECS error. On failure every entity created so far is destroyed.
 *
 * @thread_safety Thread owning the world
 */
[[nodiscard]] WPE_Result wpe_model_instantiate(WPE_Ecs* ecs, WPE_AssetManager* assets, WPE_AssetHandle model,
                                               const WPE_InstantiateOptions* options, WPE_Entity* out_root);

#endif /* WPE_GRAPHICS_GRAPHICS_H */
