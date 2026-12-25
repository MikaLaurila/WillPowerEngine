/**
 * @file billboard_internal.h
 * @brief Private: the billboard shader shared by billboard.c, particles.c and scene_render.c, the flame's
 * shader, and the particle, trail, marks and flame hooks. Not a public API.
 */
#ifndef WPE_GRAPHICS_BILLBOARD_INTERNAL_H
#define WPE_GRAPHICS_BILLBOARD_INTERNAL_H

#include "graphics/graphics.h"
#include "graphics/material_shader.h"

/* A billboard corner in world space. */
typedef struct wpe__BillboardVertex {
    WPE_Vec3 position;
    WPE_Vec3 normal;
    float u, v;
    float color[4];
} wpe__BillboardVertex;

typedef struct wpe__BillboardUniforms {
    WPE_Mat4 view_projection;
    WPE_Vec3 camera_position;
    const WPE_Texture* texture; /* NULL: white. Borrowed until the frame ends. */
    WPE_FogParams fog;
    bool cutout;   /* Discard texels with alpha below 0.5. */
    bool additive; /* Fog fades the color to nothing instead of to the fog color. */
    bool lit;
    bool wrap;  /* The texture repeats (else its edges stretch on). */
    float glow; /* Written for bloom (WPE_FragmentInput::glow), faded by fog. */
    WPE_Vec3 ambient;
    bool has_sun;
    WPE_Vec3 sun_direction;              /* Direction the light travels (normalized). */
    WPE_Vec3 sun_color;                  /* Pre-multiplied by intensity. */
    const WPE_ShadowSampler* sun_shadow; /* NULL = unshadowed. Borrowed until the frame ends. */
    WPE_Mat4 shadow_matrix;
    WPE_ShaderLight lights[WPE_MAX_OBJECT_LIGHTS];
    uint32_t light_count;
} wpe__BillboardUniforms;

/* The billboard program (static storage): vertices are wpe__BillboardVertex, uniforms
 * wpe__BillboardUniforms. Particles draw through it too. */
const WPE_ShaderProgram* wpe__shader_billboard(void);

/* The last step of an effect's pixel: the fog over `color`, and what it shines for bloom (`glow`, faded by
 * fog). `additive`: fog hides the light rather than coloring it. */
void wpe__finish_effect(const WPE_FogParams* fog, bool additive, float glow, float distance, float world_y,
                        const WPE_FragmentInput* in, WPE_Vec4* color);

/* A corner of a flame's ribbon in world space. */
typedef struct wpe__FlameVertex {
    WPE_Vec3 position;
    float across; /* -1 .. 1 */
    float up;     /* 0 at the foot .. 1 at the tip */
} wpe__FlameVertex;

/* The ribbon's width over the flame's own: room for tongues to sway in. */
#define WPE__FLAME_MARGIN 2.0f

typedef struct wpe__FlameUniforms {
    WPE_Mat4 view_projection;
    WPE_Vec3 camera_position;
    WPE_FogParams fog;
    WPE_Vec4 core_color, color, edge_color;
    float turbulence, tongues, soft, glow;
    float aspect; /* Height over width. */
    float risen;  /* How far its stuff has risen, in widths. */
    uint32_t seed;
    bool cutout, additive;
} wpe__FlameUniforms;

/* The flame program (flame.c, static storage): wpe__FlameVertex vertices, wpe__FlameUniforms. */
const WPE_ShaderProgram* wpe__shader_flame(void);

/* How hot the flame is at a point of its ribbon (the shader's shape): above 0 it burns there. */
float wpe__flame_heat(const wpe__FlameUniforms* u, float across, float up);

/* The flame's add hook (flame.c): a copy starts without a past. */
void wpe__flame_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);

/* Particle emitter hooks (particles.c), registered by wpe_graphics_register_components(); `user_data` is the
 * asset manager. */
void wpe__particles_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);
void wpe__particles_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);

/* The trail's add hook (trail.c): a copy starts without recorded places. */
void wpe__trail_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);

/* Marks hooks (marks.c): a copy starts without marks; the remove hook frees the samples. */
void wpe__marks_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);
void wpe__marks_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);

#endif /* WPE_GRAPHICS_BILLBOARD_INTERNAL_H */
