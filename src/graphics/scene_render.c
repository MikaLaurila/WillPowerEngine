#define WPE_LOG_MODULE "graphics"
#include "graphics/scene_render.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "core/alloc.h"
#include "core/arena.h"
#include "core/debug.h"
#include "core/log.h"
#include "graphics/billboard_internal.h"
#include "graphics/bulge_internal.h"
#include "graphics/mesh_internal.h"
#include "graphics/sky_internal.h"

struct WPE_SceneRenderer {
    WPE_Arena frame;           /* Per-call data; valid until the next wpe_scene_render(). */
    WPE_Renderer* shadow_pass; /* Depth-only renderer for the sun's shadow map (created on demand). */
    WPE_ShadowSampler shadow;
    bool has_shadow;
};

/* Per-mesh-entity data computed once and shared by the shadow and main passes. */
typedef struct wpe__MeshInstance {
    WPE_Entity entity;
    const WPE_MeshRenderer* mesh;
    WPE_Mat4 world; /* Identity for skinned meshes (palette is world space). */
    const WPE_Mat4* palette;
    /* Drawn mirrored (a negative scale on an odd number of axes): the winding flips, so the culled face does
     * too. A skinned mesh's comes from its joints (a mirrored character's root scales them all). */
    bool mirrored;
    WPE_Vec3 sphere_center; /* World-space bounding sphere for light selection. */
    float sphere_radius;
    const WPE_Water* water; /* Or NULL. */
    bool wind;              /* Sways in the wind (`winds`). */
    WPE_WindUniforms winds;
    const WPE_BulgeUniforms* bulges; /* The ground bulges that move it, the first bulge_count. */
    uint32_t bulge_count;
    float cull_margin; /* Object-space padding of the bounds for culling (how far waves, wind and bulges move
                          vertices). */
    /* The mesh's clip planes in world space (WPE_MaterialUniforms.clip_planes), the first clip_count. */
    WPE_Vec4 clip_planes[WPE_MAX_CLIP_PLANES];
    uint32_t clip_count;
    bool capped;             /* Clipped with a cap color: back faces drawn too. */
    WPE_Mat4 dissolve_space; /* World to dissolve-noise cells (while dissolving). */
    WPE_Mat4 coat_space;     /* World to coat-noise cells (while coated). */
    bool nearest_only; /* Blended, only its nearest surface shows (afterimages, holograms): depth goes first.
                        */
} wpe__MeshInstance;

/* A view's edge at fraction `f` of `size` pixels. */
static uint32_t wpe__view_edge(float f, uint32_t size) {
    const float clamped = f > 0.0f ? (f < 1.0f ? f : 1.0f) : 0.0f; /* (NaN: 0.) */
    return (uint32_t)lroundf(clamped * (float)size);
}

WPE_Viewport wpe_screen_view_pixels(const WPE_ScreenView* view, uint32_t width, uint32_t height) {
    if (!view || width == 0 || height == 0) return (WPE_Viewport){0};
    uint32_t x0 = wpe__view_edge(view->x, width), x1 = wpe__view_edge(view->x + view->width, width);
    uint32_t y0 = wpe__view_edge(view->y, height), y1 = wpe__view_edge(view->y + view->height, height);
    x0 = x0 < width ? x0 : width - 1;
    y0 = y0 < height ? y0 : height - 1;
    x1 = x1 > x0 ? x1 : x0 + 1;
    y1 = y1 > y0 ? y1 : y0 + 1;
    return (WPE_Viewport){.x = x0, .y = y0, .width = x1 - x0, .height = y1 - y0};
}

WPE_SceneRenderSettings wpe_scene_render_settings_default(void) {
    return (WPE_SceneRenderSettings){
        .ambient = wpe_vec3(0.25f, 0.26f, 0.30f),
        .fog = {.mode = WPE_FOG_NONE,
                .color = wpe_vec3(0.5f, 0.55f, 0.6f),
                .start = 20.0f,
                .end = 100.0f,
                .density = 0.02f,
                /* No height fog (density 0); the rest is ready for when it is turned on. */
                .height = {.falloff = 1.0f, .color = {{0.75f, 0.78f, 0.8f}}}},
        .sky = wpe_sky_settings_default(),
        .shadows = {.enabled = true,
                    .map_size = 1024,
                    .distance = 30.0f,
                    .caster_extension = 50.0f,
                    .bias = 0.0015f},
        .frustum_culling = true,
        .subdivision_levels = 3,
        .subdivision_edge_pixels = 24.0f,
        .default_sun = true,
        .default_sun_direction = wpe_vec3_normalize(wpe_vec3(-0.4f, -1.0f, -0.6f)),
        .default_sun_color = wpe_vec3(0.85f, 0.85f, 0.80f),
        .wind = wpe_wind_default(),
        .reflection = {.glint = true},
    };
}

WPE_WindSettings wpe_wind_default(void) {
    return (WPE_WindSettings){.direction = {.x = 1.0f, .y = 0.0f},
                              .strength = 0.25f,
                              .gust_speed = 4.0f,
                              .gust_size = 10.0f,
                              .flutter = 0.3f};
}

void wpe_wind_advance(WPE_WindSettings* wind, float dt) {
    if (!wind || !(dt >= 0.0f) || !isfinite(dt)) return;
    /* Wrapped so the sines keep their precision; the jump once an hour is a single small step. */
    wind->time = fmodf(wind->time + dt, 3600.0f);
}

WPE_Result wpe_scene_renderer_create(WPE_SceneRenderer** out_scene_renderer) {
    if (!out_scene_renderer) return WPE_RESULT_ERROR_NULL_ARG;
    WPE_SceneRenderer* sr = wpe_alloc_zeroed(1, sizeof *sr);
    if (!sr) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    wpe_arena_init(&sr->frame, (size_t)64 * 1024);
    *out_scene_renderer = sr;
    return WPE_RESULT_OK;
}

void wpe_scene_renderer_destroy(WPE_SceneRenderer* scene_renderer) {
    if (!scene_renderer) return;
    wpe_renderer_destroy(scene_renderer->shadow_pass);
    wpe_arena_release(&scene_renderer->frame);
    wpe_free(scene_renderer);
}

const WPE_ShadowSampler* wpe_scene_renderer_shadow_map(const WPE_SceneRenderer* scene_renderer) {
    return scene_renderer && scene_renderer->has_shadow ? &scene_renderer->shadow : NULL;
}

/* Rigid camera-to-world matrix (scale stripped). */
static bool wpe__camera_rigid_world(const WPE_Transform* t, WPE_Mat4* out) {
    WPE_Vec3 position, scale;
    WPE_Quat rotation;
    if (!wpe_mat4_decompose(&t->world, &position, &rotation, &scale)) return false;
    *out = wpe_mat4_from_trs(position, rotation, wpe_vec3(1, 1, 1));
    return true;
}

bool wpe_scene_camera_matrices(const WPE_Ecs* ecs, WPE_Entity camera, float aspect, WPE_Mat4* out_view,
                               WPE_Mat4* out_projection) {
    if (!ecs || !out_view || !out_projection || !(aspect > 0.0f)) return false;
    const WPE_Transform* t = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    const WPE_Camera* c = wpe_ecs_get_component(ecs, camera, WPE_COMP_CAMERA);
    if (!t || !c) return false;
    if (!(c->near_z > 0.0f) || !(c->far_z > c->near_z)) return false;

    WPE_Mat4 rigid;
    if (!wpe__camera_rigid_world(t, &rigid) || !wpe_mat4_inverse(&rigid, out_view)) return false;
    if (c->orthographic) {
        if (!(c->ortho_height > 0.0f)) return false;
        const float half_h = c->ortho_height * 0.5f, half_w = half_h * aspect;
        *out_projection = wpe_mat4_orthographic(-half_w, half_w, -half_h, half_h, c->near_z, c->far_z);
    } else {
        if (!(c->fov_y > 0.0f && c->fov_y < WPE_PI)) return false;
        *out_projection = wpe_mat4_perspective(c->fov_y, aspect, c->near_z, c->far_z);
    }
    return true;
}

/* ---- Culling -------------------------------------------------------------------------------------- */

typedef struct wpe__Frustum {
    WPE_Vec4 planes[6]; /* a*x + b*y + c*z + d >= 0 inside. */
} wpe__Frustum;

/* Extracts clip planes in the space that `m` maps to clip space (Gribb-Hartmann, OpenGL depth). */
static wpe__Frustum wpe__frustum_from_matrix(const WPE_Mat4* m) {
    WPE_Vec4 row[4];
    for (int r = 0; r < 4; ++r)
        row[r] = wpe_vec4(m->m[0][r], m->m[1][r], m->m[2][r], m->m[3][r]);
    wpe__Frustum f;
    for (int axis = 0; axis < 3; ++axis) {
        for (int sign = 0; sign < 2; ++sign) {
            const float s = sign ? -1.0f : 1.0f;
            f.planes[axis * 2 + sign] = wpe_vec4(row[3].x + s * row[axis].x, row[3].y + s * row[axis].y,
                                                 row[3].z + s * row[axis].z, row[3].w + s * row[axis].w);
        }
    }
    return f;
}

/* Conservative test: false only when the box is entirely outside one plane. */
static bool wpe__aabb_visible(const wpe__Frustum* f, const WPE_Aabb* box) {
    for (int p = 0; p < 6; ++p) {
        const WPE_Vec4 pl = f->planes[p];
        const float x = pl.x >= 0.0f ? box->max.x : box->min.x;
        const float y = pl.y >= 0.0f ? box->max.y : box->min.y;
        const float z = pl.z >= 0.0f ? box->max.z : box->min.z;
        if (pl.x * x + pl.y * y + pl.z * z + pl.w < 0.0f) return false;
    }
    return true;
}

/* ---- Helpers -------------------------------------------------------------------------------------- */

/* A primitive's bounds padded by `margin` on every side. */
static WPE_Aabb wpe__padded(const WPE_Aabb* box, float margin) {
    const WPE_Vec3 pad = wpe_vec3(margin, margin, margin);
    return (WPE_Aabb){.min = wpe_vec3_sub(box->min, pad), .max = wpe_vec3_add(box->max, pad)};
}

/* The world-space box around a box in a mesh's space. */
static WPE_Aabb wpe__world_box(const WPE_Mat4* world, const WPE_Aabb* box) {
    const WPE_Vec3 center =
        wpe_mat4_transform_point(world, wpe_vec3_scale(wpe_vec3_add(box->min, box->max), 0.5f));
    const WPE_Vec3 half = wpe_vec3_scale(wpe_vec3_sub(box->max, box->min), 0.5f);
    WPE_Vec3 reach;
    for (int i = 0; i < 3; ++i)
        reach.v[i] =
            fabsf(world->m[0][i]) * half.x + fabsf(world->m[1][i]) * half.y + fabsf(world->m[2][i]) * half.z;
    return (WPE_Aabb){.min = wpe_vec3_sub(center, reach), .max = wpe_vec3_add(center, reach)};
}

/* The wind as `mesh` sways in it, by its height in the whole model (so a tree's trunk and leaves move
 * together); false when it doesn't. */
static bool wpe__wind_uniforms(const WPE_WindSettings* wind, float amount, const WPE_Model* model,
                               const WPE_Mesh* mesh, WPE_WindUniforms* out) {
    const float length = sqrtf(wind->direction.x * wind->direction.x + wind->direction.y * wind->direction.y);
    const float height = model->max_y - model->min_y;
    amount *= wind->strength;
    if (!(length > 1e-6f) || !(height > 1e-6f) || !(fabsf(amount) > 0.0f) || !isfinite(amount)) return false;
    *out = (WPE_WindUniforms){
        .dir_x = wind->direction.x / length,
        .dir_z = wind->direction.y / length,
        .amount = amount,
        .gust_k = wind->gust_size > 1e-3f ? 2.0f * WPE_PI / wind->gust_size : 0.0f,
        .gust_speed = wind->gust_speed,
        .flutter = wind->flutter,
        .time = wind->time,
        .height = wpe_vec3_scale(wpe_vec3(mesh->model_y.x, mesh->model_y.y, mesh->model_y.z), 1.0f / height),
        .height_base = (mesh->model_y.w - model->min_y) / height};
    return true;
}

/* The material uniforms that depend on the mesh instance alone: animated UVs, water, wind and bulges. */
static void wpe__surface_uniforms(const wpe__MeshInstance* inst, const WPE_Mat4* view_projection,
                                  WPE_MaterialUniforms* uniforms) {
    const WPE_MeshRenderer* mesh = inst->mesh;
    const WPE_Water* water = inst->water;
    uniforms->uv_offset = (WPE_Vec2){.x = mesh->uv_offset.x + mesh->texture_offset.x,
                                     .y = mesh->uv_offset.y + mesh->texture_offset.y};
    if (inst->wind) {
        uniforms->wind = true;
        uniforms->winds = inst->winds;
        uniforms->view_projection = *view_projection;
    }
    if (inst->bulge_count > 0) {
        uniforms->bulges = inst->bulges;
        uniforms->bulge_count = inst->bulge_count;
        uniforms->bend = mesh->bend;
        uniforms->view_projection = *view_projection;
    }
    if (!water) return;
    uniforms->water = true;
    uniforms->view_projection = *view_projection;
    uniforms->waves = (WPE_WaveUniforms){.amplitude = water->amplitude,
                                         .wavelength = water->wavelength,
                                         .speed = water->speed,
                                         .shimmer = water->shimmer,
                                         .time = water->wpe__time};
}

static uint32_t wpe__depth_key(float depth) {
    if (!(depth > 0.0f)) return 0;
    uint32_t bits;
    memcpy(&bits, &depth, sizeof bits);
    return bits;
}

static float wpe__material_gloss(const WPE_Material* m) {
    return m->workflow == WPE_MATERIAL_METALLIC_ROUGHNESS ? 1.0f - m->roughness_factor : m->glossiness_factor;
}

static const WPE_Material* wpe__primitive_material(const WPE_Model* model, const WPE_MeshPrimitive* prim) {
    return &model->materials[prim->material < model->material_count ? prim->material
                                                                    : model->material_count - 1];
}

static float wpe__determinant3(const WPE_Mat4* m) {
    return wpe_vec3_dot(wpe_vec3_cross(wpe_vec3(m->m[0][0], m->m[0][1], m->m[0][2]),
                                       wpe_vec3(m->m[1][0], m->m[1][1], m->m[1][2])),
                        wpe_vec3(m->m[2][0], m->m[2][1], m->m[2][2]));
}

static WPE_Vec3 wpe__forward(const WPE_Mat4* world) {
    return wpe_vec3_normalize(wpe_mat4_transform_dir(world, wpe_vec3(0, 0, -1)));
}

bool wpe__mesh_skinned(const WPE_MeshRenderer* mesh) {
    return mesh->skin != WPE_MODEL_NONE && mesh->skin < mesh->model->skin_count && mesh->joints;
}

uint32_t wpe__palette_size(const WPE_MeshRenderer* mesh) {
    const uint32_t joints = mesh->model->skins[mesh->skin].joint_count;
    return mesh->joint_count < joints ? mesh->joint_count : joints;
}

void wpe__fill_palette(const WPE_Ecs* ecs, const WPE_MeshRenderer* mesh, WPE_Mat4* out) {
    const WPE_Model* model = mesh->model;
    const WPE_Skin* skin = &model->skins[mesh->skin];
    const uint32_t count = wpe__palette_size(mesh);
    for (uint32_t j = 0; j < count; ++j) {
        const WPE_Transform* joint = wpe_ecs_get_component(ecs, mesh->joints[j], WPE_COMP_TRANSFORM);
        const WPE_Mat4 joint_world = joint ? joint->world : wpe_mat4_identity();
        out[j] = wpe_mat4_mul(&joint_world, &model->inverse_bind_matrices[skin->first_joint + j]);
    }
}

/* Computes world-space skinning matrices for a skinned mesh renderer. */
static WPE_Mat4* wpe__build_palette(WPE_SceneRenderer* sr, const WPE_Ecs* ecs, const WPE_MeshRenderer* mesh) {
    const uint32_t count = wpe__palette_size(mesh);
    WPE_Mat4* palette = wpe_arena_alloc(&sr->frame, (size_t)(count ? count : 1) * sizeof *palette, 16);
    if (palette) wpe__fill_palette(ecs, mesh, palette);
    return palette;
}

/* The mesh's clip planes (kept in its clip_space entity's space) in world space, the used slots packed
 * first; returns how many. */
static uint32_t wpe__world_clip_planes(const WPE_Ecs* ecs, const WPE_MeshRenderer* mesh,
                                       WPE_Vec4 out[WPE_MAX_CLIP_PLANES]) {
    bool any = false;
    for (uint32_t i = 0; i < WPE_MAX_CLIP_PLANES; ++i) {
        const WPE_Vec3 n = mesh->clip_normal[i];
        any |= n.x != 0.0f || n.y != 0.0f || n.z != 0.0f;
    }
    if (!any) return 0;
    const WPE_Transform* space = mesh->clip_space != WPE_ENTITY_NULL
                                     ? wpe_ecs_get_component(ecs, mesh->clip_space, WPE_COMP_TRANSFORM)
                                     : NULL;
    const WPE_Mat4 world = space ? space->world : wpe_mat4_identity();
    WPE_Mat4 inverse;
    if (!wpe_mat4_inverse(&world, &inverse)) return 0;
    uint32_t count = 0;
    for (uint32_t p = 0; p < WPE_MAX_CLIP_PLANES; ++p) {
        const WPE_Vec3 n = mesh->clip_normal[p];
        if (n.x == 0.0f && n.y == 0.0f && n.z == 0.0f) continue;
        /* Normals go through the inverse transpose; only the plane's side matters, so no normalizing. */
        WPE_Vec3 normal;
        for (int i = 0; i < 3; ++i)
            normal.v[i] = inverse.m[i][0] * n.x + inverse.m[i][1] * n.y + inverse.m[i][2] * n.z;
        const WPE_Vec3 point = wpe_mat4_transform_point(&world, mesh->clip_point[p]);
        out[count++] = wpe_vec4(normal.x, normal.y, normal.z, -wpe_vec3_dot(normal, point));
    }
    return count;
}

/* World space to a dissolving or coated mesh's noise cells: the inverse of its space entity's pose (rotation
 * and position only, so cells stay `scale` meters however the entity is scaled), over the scale. */
static WPE_Mat4 wpe__noise_space(const WPE_Ecs* ecs, WPE_Entity entity, float scale, float fallback,
                                 const WPE_Mat4* own) {
    const WPE_Transform* space =
        entity != WPE_ENTITY_NULL ? wpe_ecs_get_component(ecs, entity, WPE_COMP_TRANSFORM) : NULL;
    const WPE_Mat4* pose = space ? &space->world : own;
    const float cells = 1.0f / (scale > 1e-4f ? scale : fallback);
    WPE_Vec3 axes[3];
    for (int c = 0; c < 3; ++c) {
        const WPE_Vec3 axis = wpe_vec3(pose->m[c][0], pose->m[c][1], pose->m[c][2]);
        const float length = wpe_vec3_length(axis);
        axes[c] = length > 1e-9f ? wpe_vec3_scale(axis, 1.0f / length)
                                 : wpe_vec3(c == 0 ? 1.0f : 0.0f, c == 1 ? 1.0f : 0.0f, c == 2 ? 1.0f : 0.0f);
    }
    const WPE_Vec3 origin = wpe_vec3(pose->m[3][0], pose->m[3][1], pose->m[3][2]);
    /* The rows of the inverse rotation are the axes (not orthogonalized: sheared poses are rare). */
    WPE_Mat4 m = wpe_mat4_identity();
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            m.m[c][r] = axes[r].v[c] * cells;
        m.m[3][r] = -wpe_vec3_dot(axes[r], origin) * cells;
    }
    return m;
}

/* A dissolving mesh's settings into its uniforms (both passes). */
static void wpe__dissolve_uniforms(const wpe__MeshInstance* inst, WPE_MaterialUniforms* uniforms) {
    if (!(inst->mesh->dissolve > 0.0f)) return;
    uniforms->dissolve = inst->mesh->dissolve;
    uniforms->dissolve_edge = inst->mesh->dissolve_edge;
    uniforms->dissolve_color = inst->mesh->dissolve_color;
    uniforms->dissolve_space = inst->dissolve_space;
}

/* A coated mesh's settings into its uniforms (the color pass: a coat leaves the shape alone). */
static void wpe__coat_uniforms(const wpe__MeshInstance* inst, WPE_MaterialUniforms* uniforms) {
    const WPE_MeshRenderer* mesh = inst->mesh;
    if (!(mesh->coat > 0.0f)) return;
    const float cells = 1.0f / (mesh->coat_scale > 1e-4f ? mesh->coat_scale : WPE_COAT_SCALE);
    uniforms->coat = mesh->coat;
    uniforms->coat_color = mesh->coat_color;
    uniforms->coat_mottle = mesh->coat_mottle;
    uniforms->coat_shine = mesh->coat_shine;
    uniforms->coat_edge = mesh->coat_edge;
    uniforms->coat_edge_color = mesh->coat_edge_color;
    uniforms->coat_space = inst->coat_space;
    uniforms->coat_from = wpe_vec3_scale(mesh->coat_from, cells);
    uniforms->coat_spread = mesh->coat_spread > 0.0f ? mesh->coat_spread * cells : 0.0f;
    uniforms->coat_inward = mesh->coat_inward;
}

static uint32_t wpe__count_afterimage_meshes(const WPE_Ecs* ecs) {
    uint32_t count = 0;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_AFTERIMAGES)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_Afterimages* a = wpe_ecs_iter_get(&it, WPE_COMP_AFTERIMAGES);
        for (uint32_t i = 0; a->visible && i < a->count; ++i)
            count += a->images[i].mesh_count;
    }
    return count;
}

/* Appends the afterimages' meshes: unlit, tinted, fading faster and faster. (They need no bounding sphere:
 * no light or shadow falls on them.) */
static WPE_Result wpe__gather_afterimages(WPE_SceneRenderer* sr, const WPE_Ecs* ecs,
                                          wpe__MeshInstance* instances, uint32_t* count) {
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_AFTERIMAGES)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_Afterimages* a = wpe_ecs_iter_get(&it, WPE_COMP_AFTERIMAGES);
        for (uint32_t i = 0; a->visible && i < a->count; ++i) {
            const WPE_Afterimage* image = &a->images[i];
            const float t = a->lifetime > 0.0f ? fminf(image->age / a->lifetime, 1.0f) : 1.0f;
            const float shown = (1.0f - a->transparency) * (1.0f - t * t);
            if (!(shown > 0.0f)) continue;
            for (uint32_t m = 0; m < image->mesh_count; ++m) {
                const WPE_AfterimageMesh* mesh = &image->meshes[m];
                WPE_MeshRenderer* look = wpe_arena_alloc(&sr->frame, sizeof *look, 16);
                if (!look) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
                *look = mesh->look;
                look->overlay = a->color;
                look->transparency = 1.0f - shown * (1.0f - look->transparency);
                look->glow = fmaxf(look->glow, a->glow);
                instances[(*count)++] = (wpe__MeshInstance){
                    .entity = it.entity,
                    .mesh = look,
                    .world = mesh->world,
                    .palette = mesh->palette,
                    .nearest_only = true,
                    .mirrored = wpe__determinant3(mesh->palette ? mesh->palette : &mesh->world) < 0.0f};
            }
        }
    }
    return WPE_RESULT_OK;
}

/* A hologram's settings into its uniforms (after the surface's: it needs the view projection too). */
static void wpe__hologram_uniforms(const wpe__MeshInstance* inst, const WPE_Mat4* view,
                                   const WPE_Mat4* view_projection, float time,
                                   WPE_MaterialUniforms* uniforms) {
    const WPE_MeshRenderer* mesh = inst->mesh;
    if (!(mesh->hologram > 0.0f)) return;
    uniforms->view_projection = *view_projection;
    uniforms->sun_shadow = NULL;
    uniforms->hologram = mesh->hologram;
    uniforms->hologram_color = mesh->hologram_color;
    uniforms->hologram_lines = mesh->hologram_lines;
    uniforms->hologram_flicker = fmaxf(mesh->hologram_flicker, 0.0f);
    uniforms->hologram_glitch = mesh->hologram_glitch;
    uniforms->hologram_side = wpe_vec3(view->m[0][0], view->m[1][0], view->m[2][0]);
    uniforms->hologram_time = time;
}

/* Collects visible mesh entities with their world matrices, palettes and bounding spheres. */
static WPE_Result wpe__gather_meshes(WPE_SceneRenderer* sr, const WPE_Ecs* ecs,
                                     const WPE_SceneRenderSettings* settings, wpe__MeshInstance** out,
                                     uint32_t* out_count) {
    const uint32_t capacity = wpe_ecs_component_count(ecs, WPE_COMP_MESH) + wpe__count_afterimage_meshes(ecs);
    wpe__MeshInstance* instances =
        wpe_arena_alloc(&sr->frame, (size_t)(capacity ? capacity : 1) * sizeof *instances, 16);
    if (!instances) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    const uint32_t bulge_capacity = wpe_ecs_component_count(ecs, WPE_COMP_BULGE);
    WPE_BulgeUniforms* bulges = NULL;
    uint32_t bulge_count = 0;
    if (bulge_capacity > 0) {
        bulges = wpe_arena_alloc(&sr->frame, (size_t)bulge_capacity * sizeof *bulges, 0);
        if (!bulges) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        bulge_count = wpe__collect_bulges(ecs, bulges, bulge_capacity);
    }

    uint32_t count = 0;
    /* A mesh without a Transform sits at the origin (a scene file's "transform" is optional, as for physics).
     */
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_MESH)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_MeshRenderer* mesh = wpe_ecs_iter_get(&it, WPE_COMP_MESH);
        const WPE_Transform* transform = wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM);
        const WPE_Mat4 world = transform ? transform->world : wpe_mat4_identity();
        if (!mesh->visible || !mesh->model || mesh->mesh >= mesh->model->mesh_count) continue;
        if (mesh->dissolve >= 1.0f) continue; /* All eaten away, its shadow too. */
        wpe__MeshInstance* inst = &instances[count];
        *inst = (wpe__MeshInstance){.entity = it.entity, .mesh = mesh, .world = world};
        if (mesh->dissolve > 0.0f)
            inst->dissolve_space =
                wpe__noise_space(ecs, mesh->dissolve_space, mesh->dissolve_scale, WPE_DISSOLVE_SCALE, &world);
        if (mesh->coat > 0.0f)
            inst->coat_space =
                wpe__noise_space(ecs, mesh->coat_space, mesh->coat_scale, WPE_COAT_SCALE, &world);
        inst->clip_count = wpe__world_clip_planes(ecs, mesh, inst->clip_planes);
        inst->nearest_only = mesh->hologram > 0.0f;
        inst->capped = mesh->cap_color.w > 0.0f && inst->clip_count > 0;
        const WPE_Aabb bounds = mesh->model->meshes[mesh->mesh].bounds;
        const WPE_Vec3 local_center = wpe_vec3_scale(wpe_vec3_add(bounds.min, bounds.max), 0.5f);
        const float local_radius = wpe_vec3_length(wpe_vec3_sub(bounds.max, local_center));

        if (wpe__mesh_skinned(mesh)) {
            WPE_Mat4* palette = wpe__build_palette(sr, ecs, mesh);
            if (!palette) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
            inst->palette = palette;
            inst->world = wpe_mat4_identity();
            inst->mirrored = mesh->joint_count > 0 && wpe__determinant3(&palette[0]) < 0.0f;
            /* Sphere around the joints, padded by the mesh's own extent. */
            WPE_Vec3 sum = wpe_vec3(0, 0, 0);
            for (uint32_t j = 0; j < mesh->joint_count; ++j) {
                sum = wpe_vec3_add(sum, wpe_vec3(palette[j].m[3][0], palette[j].m[3][1], palette[j].m[3][2]));
            }
            inst->sphere_center = mesh->joint_count ? wpe_vec3_scale(sum, 1.0f / (float)mesh->joint_count)
                                                    : wpe_vec3(world.m[3][0], world.m[3][1], world.m[3][2]);
            float radius = local_radius;
            for (uint32_t j = 0; j < mesh->joint_count; ++j) {
                const WPE_Transform* joint = wpe_ecs_get_component(ecs, mesh->joints[j], WPE_COMP_TRANSFORM);
                if (!joint) continue;
                const float d = wpe_vec3_length(
                    wpe_vec3_sub(wpe_vec3(joint->world.m[3][0], joint->world.m[3][1], joint->world.m[3][2]),
                                 inst->sphere_center));
                radius = d + local_radius * 0.25f > radius ? d + local_radius * 0.25f : radius;
            }
            inst->sphere_radius = radius;
        } else {
            inst->mirrored = wpe__determinant3(&inst->world) < 0.0f;
            inst->sphere_center = wpe_mat4_transform_point(&inst->world, local_center);
            const float sx =
                wpe_vec3_length(wpe_vec3(inst->world.m[0][0], inst->world.m[0][1], inst->world.m[0][2]));
            const float sy =
                wpe_vec3_length(wpe_vec3(inst->world.m[1][0], inst->world.m[1][1], inst->world.m[1][2]));
            const float sz =
                wpe_vec3_length(wpe_vec3(inst->world.m[2][0], inst->world.m[2][1], inst->world.m[2][2]));
            inst->sphere_radius = local_radius * fmaxf(sx, fmaxf(sy, sz));
            inst->water = wpe_ecs_get_component(ecs, it.entity, WPE_COMP_WATER);
            inst->wind =
                mesh->wind != 0.0f && wpe__wind_uniforms(&settings->wind, mesh->wind, mesh->model,
                                                         &mesh->model->meshes[mesh->mesh], &inst->winds);
            float bulge_reach = 0.0f;
            if (bulge_count > 0 && mesh->bend != 0.0f && isfinite(mesh->bend)) {
                const WPE_Aabb box = wpe__world_box(&inst->world, &bounds);
                WPE_BulgeUniforms* chosen =
                    wpe_arena_alloc(&sr->frame, (size_t)bulge_count * sizeof *chosen, 0);
                if (!chosen) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
                inst->bulges = chosen;
                inst->bulge_count = wpe__select_bulges(bulges, bulge_count, &box, chosen, &bulge_reach);
                bulge_reach *= fabsf(mesh->bend);
            }
            /* A hologram's slices jump up to its glitch, waves move vertices up to `amplitude` in world
             * space, the wind up to its amount with all the flutter: that much in the smallest scaled axis.
             */
            const float reach =
                (inst->water ? fabsf(inst->water->amplitude) : 0.0f) +
                (inst->wind ? fabsf(inst->winds.amount) * (1.0f + fabsf(inst->winds.flutter)) : 0.0f) +
                (mesh->hologram > 0.0f ? fabsf(mesh->hologram_glitch) : 0.0f) + bulge_reach;
            if (reach > 0.0f) {
                const float smallest = fminf(sx, fminf(sy, sz));
                inst->cull_margin = smallest > 1e-6f ? reach / smallest : 1e30f;
                inst->sphere_radius += reach;
            }
        }
        ++count;
    }
    const WPE_Result ghosts = wpe__gather_afterimages(sr, ecs, instances, &count);
    *out = instances;
    *out_count = count;
    return ghosts;
}

/* ---- Lights --------------------------------------------------------------------------------------- */

typedef struct wpe__Sun {
    bool present;
    bool cast_shadows;
    WPE_Vec3 direction;
    WPE_Vec3 color;
} wpe__Sun;

/* The sun: a shadow-casting directional light, else the first one, else the default sun in a world without
 * lights. */
static wpe__Sun wpe__find_sun(const WPE_Ecs* ecs, const WPE_SceneRenderSettings* settings) {
    wpe__Sun sun = {0};
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_LIGHT) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_Light* light = wpe_ecs_iter_get(&it, WPE_COMP_LIGHT);
        if (light->type != WPE_LIGHT_DIRECTIONAL) continue;
        /* Prefer a shadow-casting sun; otherwise keep the first directional light. */
        if (!sun.present || (light->cast_shadows && !sun.cast_shadows)) {
            const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
            sun = (wpe__Sun){.present = true,
                             .cast_shadows = light->cast_shadows,
                             .direction = wpe__forward(&t->world),
                             .color = wpe_vec3_scale(light->color, light->intensity)};
        }
    }
    if (wpe_ecs_component_count(ecs, WPE_COMP_LIGHT) == 0 && settings->default_sun) {
        sun = (wpe__Sun){.present = true,
                         .direction = wpe_vec3_normalize(settings->default_sun_direction),
                         .color = settings->default_sun_color};
    }
    return sun;
}

bool wpe_scene_sun(const WPE_Ecs* ecs, const WPE_SceneRenderSettings* settings, WPE_Vec3* out_direction,
                   WPE_Vec3* out_color) {
    if (!ecs || !out_direction) return false;
    const WPE_SceneRenderSettings defaults = wpe_scene_render_settings_default();
    const wpe__Sun sun = wpe__find_sun(ecs, settings ? settings : &defaults);
    if (!sun.present) return false;
    *out_direction = wpe_vec3_normalize(sun.direction);
    if (out_color) *out_color = sun.color;
    return true;
}

static WPE_Result wpe__gather_lights(WPE_SceneRenderer* sr, const WPE_Ecs* ecs,
                                     const WPE_SceneRenderSettings* settings, wpe__Sun* out_sun,
                                     WPE_ShaderLight** out_lights, uint32_t* out_count) {
    const uint32_t capacity = wpe_ecs_component_count(ecs, WPE_COMP_LIGHT);
    WPE_ShaderLight* lights =
        wpe_arena_alloc(&sr->frame, (size_t)(capacity ? capacity : 1) * sizeof *lights, 0);
    if (!lights) return WPE_RESULT_ERROR_OUT_OF_MEMORY;

    wpe__Sun sun = {0};
    uint32_t count = 0;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_LIGHT) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_Light* light = wpe_ecs_iter_get(&it, WPE_COMP_LIGHT);
        const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        const WPE_Vec3 color = wpe_vec3_scale(light->color, light->intensity);
        if (light->type == WPE_LIGHT_DIRECTIONAL) continue; /* (The sun: wpe__find_sun.) */
        if (!(light->range > 0.0f)) continue;
        const float outer = light->outer_cone > light->inner_cone ? light->outer_cone : light->inner_cone;
        lights[count++] = (WPE_ShaderLight){
            .position = wpe_vec3(t->world.m[3][0], t->world.m[3][1], t->world.m[3][2]),
            .direction = wpe__forward(&t->world),
            .color = color,
            .range = light->range,
            .cos_inner = cosf(light->inner_cone),
            .cos_outer = cosf(outer),
            .spot = light->type == WPE_LIGHT_SPOT,
        };
    }
    sun = wpe__find_sun(ecs, settings);
    *out_sun = sun;
    *out_lights = lights;
    *out_count = count;
    return WPE_RESULT_OK;
}

/* Picks the most influential lights for a bounding sphere (deterministic: ties keep world order). */
static uint32_t wpe__select_lights(const WPE_ShaderLight* lights, uint32_t count, WPE_Vec3 center,
                                   float radius, WPE_ShaderLight out[WPE_MAX_OBJECT_LIGHTS]) {
    float scores[WPE_MAX_OBJECT_LIGHTS];
    uint32_t chosen = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const float distance = wpe_vec3_length(wpe_vec3_sub(lights[i].position, center)) - radius;
        const float attenuation = wpe_light_attenuation(distance > 0.0f ? distance : 0.0f, lights[i].range);
        if (!(attenuation > 0.0f)) continue;
        const float score = attenuation * (lights[i].color.x + lights[i].color.y + lights[i].color.z);
        uint32_t slot = chosen < WPE_MAX_OBJECT_LIGHTS ? chosen++ : WPE_MAX_OBJECT_LIGHTS;
        if (slot == WPE_MAX_OBJECT_LIGHTS) {
            /* Replace the weakest selected light if this one is stronger. */
            uint32_t weakest = 0;
            for (uint32_t k = 1; k < WPE_MAX_OBJECT_LIGHTS; ++k)
                weakest = scores[k] < scores[weakest] ? k : weakest;
            if (!(score > scores[weakest])) continue;
            slot = weakest;
        }
        out[slot] = lights[i];
        scores[slot] = score;
    }
    return chosen;
}

/* ---- Blob shadows --------------------------------------------------------------------------------- */

typedef struct wpe__Blob {
    WPE_Entity entity;
    WPE_BlobShadowUniforms shader;
    float camera_distance; /* Its rank when a mesh is under too many. */
} wpe__Blob;

/* Collects the world's blob shadows (those that can darken anything). */
static WPE_Result wpe__gather_blobs(WPE_SceneRenderer* sr, const WPE_Ecs* ecs, WPE_Vec3 camera_position,
                                    wpe__Blob** out, uint32_t* out_count) {
    *out = NULL;
    *out_count = 0;
    const uint32_t capacity = wpe_ecs_component_count(ecs, WPE_COMP_BLOB_SHADOW);
    if (capacity == 0) return WPE_RESULT_OK;
    wpe__Blob* blobs = wpe_arena_alloc(&sr->frame, (size_t)capacity * sizeof *blobs, 0);
    if (!blobs) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    uint32_t count = 0;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_BLOB_SHADOW) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_BlobShadow* blob = wpe_ecs_iter_get(&it, WPE_COMP_BLOB_SHADOW);
        const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        if (!(blob->radius > 0.0f && blob->opacity > 0.0f && blob->reach > 0.0f)) continue;
        const WPE_Vec3 position = wpe_mat4_transform_point(&t->world, blob->offset);
        blobs[count++] =
            (wpe__Blob){.entity = it.entity,
                        .shader = {.position = position,
                                   .radius = blob->radius,
                                   .opacity = blob->opacity,
                                   .reach = blob->reach,
                                   .softness = blob->softness,
                                   .shrink = blob->shrink},
                        .camera_distance = wpe_vec3_length(wpe_vec3_sub(position, camera_position))};
    }
    *out = blobs;
    *out_count = count;
    return WPE_RESULT_OK;
}

/* Whether `entity` is `ancestor` or below it. */
static bool wpe__within(const WPE_Ecs* ecs, WPE_Entity entity, WPE_Entity ancestor) {
    for (uint32_t depth = 0; depth < 256 && entity != WPE_ENTITY_NULL; ++depth) {
        if (entity == ancestor) return true;
        const WPE_Hierarchy* node = wpe_ecs_get_component(ecs, entity, WPE_COMP_HIERARCHY);
        entity = node ? node->parent : WPE_ENTITY_NULL;
    }
    return false;
}

/* Picks the blob shadows that can fall on a mesh instance (not its own). When there are too many (a long
 * floor under a crowd), those nearest the camera win, being the ones in view (deterministic: ties keep world
 * order). */
static uint32_t wpe__select_blobs(const WPE_Ecs* ecs, const wpe__Blob* blobs, uint32_t count,
                                  const wpe__MeshInstance* inst,
                                  WPE_BlobShadowUniforms out[WPE_MAX_DRAW_BLOB_SHADOWS]) {
    if (count == 0 || !inst->mesh->receive_shadows) return 0;
    float distances[WPE_MAX_DRAW_BLOB_SHADOWS];
    uint32_t chosen = 0;
    const WPE_Vec3 c = inst->sphere_center;
    const float r = inst->sphere_radius;
    for (uint32_t i = 0; i < count; ++i) {
        const WPE_BlobShadowUniforms* b = &blobs[i].shader;
        /* Its reach is a cylinder from half the radius above the point down `reach`. */
        if (c.y - r > b->position.y + 0.5f * b->radius || c.y + r < b->position.y - b->reach) continue;
        const float dx = c.x - b->position.x, dz = c.z - b->position.z;
        if (!(sqrtf(dx * dx + dz * dz) - r < b->radius)) continue;
        if (wpe__within(ecs, inst->entity, blobs[i].entity)) continue;
        const float distance = blobs[i].camera_distance;
        uint32_t slot = chosen < WPE_MAX_DRAW_BLOB_SHADOWS ? chosen++ : WPE_MAX_DRAW_BLOB_SHADOWS;
        if (slot == WPE_MAX_DRAW_BLOB_SHADOWS) {
            uint32_t farthest = 0;
            for (uint32_t k = 1; k < WPE_MAX_DRAW_BLOB_SHADOWS; ++k)
                farthest = distances[k] > distances[farthest] ? k : farthest;
            if (!(distance < distances[farthest])) continue;
            slot = farthest;
        }
        out[slot] = *b;
        distances[slot] = distance;
    }
    return chosen;
}

/* ---- Shadows -------------------------------------------------------------------------------------- */

/*
 * Fits an orthographic light projection around a bounding sphere of the camera's view slice. The
 * sphere's size does not change as the camera rotates, and its center is snapped to whole shadow
 * texels, so the shadow map does not shimmer when the camera moves.
 */
static bool wpe__fit_shadow(const WPE_Ecs* ecs, WPE_Entity camera, float aspect, WPE_Vec3 sun_direction,
                            const WPE_ShadowSettings* shadows, WPE_Mat4* out_light_view_projection) {
    const WPE_Transform* ct = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    const WPE_Camera* cam = wpe_ecs_get_component(ecs, camera, WPE_COMP_CAMERA);
    WPE_Mat4 camera_world;
    if (!wpe__camera_rigid_world(ct, &camera_world)) return false;

    const float near_z = cam->near_z;
    const float far_z = fminf(cam->far_z, fmaxf(shadows->distance, near_z * 2.0f));
    WPE_Vec3 corners[8];
    for (int i = 0; i < 8; ++i) {
        const float z = (i & 4) ? far_z : near_z;
        const float half_h = cam->orthographic ? cam->ortho_height * 0.5f : z * tanf(cam->fov_y * 0.5f);
        const float half_w = half_h * aspect;
        const WPE_Vec3 view_point = wpe_vec3((i & 1) ? half_w : -half_w, (i & 2) ? half_h : -half_h, -z);
        corners[i] = wpe_mat4_transform_point(&camera_world, view_point);
    }
    WPE_Vec3 center = wpe_vec3(0, 0, 0);
    for (int i = 0; i < 8; ++i)
        center = wpe_vec3_add(center, corners[i]);
    center = wpe_vec3_scale(center, 1.0f / 8.0f);
    float radius = 0.0f;
    for (int i = 0; i < 8; ++i)
        radius = fmaxf(radius, wpe_vec3_length(wpe_vec3_sub(corners[i], center)));
    radius = ceilf(radius * 16.0f) / 16.0f; /* Quantize so tiny camera changes keep the same extent. */
    if (!(radius > 0.0f)) return false;

    /* Light view looking along the sun direction from the origin. */
    const WPE_Vec3 dir = wpe_vec3_normalize(sun_direction);
    const WPE_Vec3 up = fabsf(dir.y) > 0.99f ? wpe_vec3(0, 0, 1) : wpe_vec3(0, 1, 0);
    const WPE_Mat4 light_view = wpe_mat4_look_at(wpe_vec3(0, 0, 0), dir, up);

    WPE_Vec3 c = wpe_mat4_transform_point(&light_view, center);
    const float texel = 2.0f * radius / (float)shadows->map_size;
    c.x = floorf(c.x / texel) * texel;
    c.y = floorf(c.y / texel) * texel;
    /* View-space z is negative in front of the light; casters may lie up to caster_extension closer to it. */
    const float near_plane = -(c.z + radius + shadows->caster_extension);
    const float far_plane = -(c.z - radius);
    const WPE_Mat4 projection =
        wpe_mat4_orthographic(c.x - radius, c.x + radius, c.y - radius, c.y + radius, near_plane, far_plane);
    *out_light_view_projection = wpe_mat4_mul(&projection, &light_view);
    return true;
}

static WPE_Result wpe__render_shadow_map(WPE_SceneRenderer* sr, WPE_JobSystem* jobs,
                                         const wpe__MeshInstance* instances, uint32_t instance_count,
                                         const WPE_Mat4* light_view_projection,
                                         const WPE_SceneRenderSettings* settings,
                                         WPE_SceneRenderStats* stats) {
    const uint32_t size = settings->shadows.map_size;
    if (!sr->shadow_pass) {
        const WPE_Result created = wpe_renderer_create(
            &(WPE_RendererDesc){.width = size, .height = size, .jobs = jobs}, &sr->shadow_pass);
        if (created != WPE_RESULT_OK) return created;
    } else {
        const WPE_Result resized = wpe_renderer_resize(sr->shadow_pass, size, size);
        if (resized != WPE_RESULT_OK) return resized;
    }

    WPE_Result result =
        wpe_renderer_begin_frame(sr->shadow_pass, &(WPE_ClearDesc){.clear_depth = true, .depth = 1.0f});
    for (uint32_t i = 0; i < instance_count && result == WPE_RESULT_OK; ++i) {
        const wpe__MeshInstance* inst = &instances[i];
        if (!inst->mesh->cast_shadows || inst->mesh->transparency > 0.0f || inst->mesh->hologram > 0.0f)
            continue;
        const WPE_Model* model = inst->mesh->model;
        const WPE_Mesh* mesh = &model->meshes[inst->mesh->mesh];
        const WPE_Mat4 mvp = wpe_mat4_mul(light_view_projection, &inst->world);
        const wpe__Frustum frustum = wpe__frustum_from_matrix(&mvp);
        const bool mirrored = inst->mirrored;

        for (uint32_t p = 0; p < mesh->primitive_count && result == WPE_RESULT_OK; ++p) {
            const WPE_MeshPrimitive* prim = &model->primitives[mesh->first_primitive + p];
            const WPE_Material* material = wpe__primitive_material(model, prim);
            /* Smoothly blended surfaces do not cast; dithered ones behave like cut-outs and do. */
            if (material->alpha_mode == WPE_ALPHA_BLEND &&
                (!settings->dither_transparency || settings->smooth_materials))
                continue;
            const WPE_Aabb bounds = wpe__padded(&prim->bounds, inst->cull_margin);
            if (!inst->palette && !wpe__aabb_visible(&frustum, &bounds)) continue;

            /* Front faces are culled for casters, which moves acne-prone depth to back faces. */
            WPE_RenderState state = wpe_render_state_default();
            state.depth_only = true;
            state.cull = material->double_sided || inst->mesh->double_sided ? WPE_CULL_NONE
                         : mirrored                                         ? WPE_CULL_BACK
                                                                            : WPE_CULL_FRONT;
            const bool masked = material->alpha_mode != WPE_ALPHA_OPAQUE || inst->clip_count > 0 ||
                                inst->mesh->dissolve > 0.0f;
            if (inst->capped) state.cull = WPE_CULL_NONE; /* The cap's inside casts as well. */
            WPE_MaterialUniforms uniforms = {.mvp = mvp,
                                             .world = inst->world,
                                             .clip_plane_count = inst->clip_count,
                                             .model = model,
                                             .material = material,
                                             .texture_filtering = settings->texture_filtering,
                                             .joint_palette = inst->palette,
                                             .joint_count = inst->palette ? inst->mesh->joint_count : 0};
            memcpy(uniforms.clip_planes, inst->clip_planes, sizeof uniforms.clip_planes);
            wpe__dissolve_uniforms(inst, &uniforms);
            wpe__surface_uniforms(inst, light_view_projection, &uniforms);
            result =
                wpe_renderer_submit(sr->shadow_pass, &(WPE_DrawDesc){
                                                         .program = wpe_shader_material_depth(masked),
                                                         .uniforms = &uniforms,
                                                         .uniforms_size = sizeof uniforms,
                                                         .vertices = &model->vertices[prim->vertex_offset],
                                                         .vertex_stride = sizeof(WPE_MeshVertex),
                                                         .vertex_count = prim->vertex_count,
                                                         .indices = &model->indices[prim->index_offset],
                                                         .index_count = prim->index_count,
                                                         .state = state,
                                                     });
            if (result == WPE_RESULT_OK) ++stats->shadow_casters;
        }
    }
    const WPE_Result end = wpe_renderer_end_frame(sr->shadow_pass);
    if (result != WPE_RESULT_OK) return result;
    if (end != WPE_RESULT_OK) return end;

    const WPE_Framebuffer* fb = wpe_renderer_framebuffer(sr->shadow_pass);
    sr->shadow = (WPE_ShadowSampler){.depth = fb->depth, .size = fb->width, .bias = settings->shadows.bias};
    sr->has_shadow = true;
    return WPE_RESULT_OK;
}

/* ---- Billboards ----------------------------------------------------------------------------------- */

/* What every billboard of the main pass shares. */
typedef struct wpe__BillboardPass {
    const WPE_Mat4* view;
    const WPE_Mat4* view_projection;
    WPE_Mat4 camera_world; /* Rigid. */
    WPE_Vec3 camera_position;
    const WPE_SceneRenderSettings* settings;
    const WPE_FogParams* fog; /* With the camera's height. */
    const wpe__Sun* sun;
    const WPE_ShaderLight* lights;
    uint32_t light_count;
    const WPE_Mat4* shadow_matrix;
} wpe__BillboardPass;

/* The texture coordinates of one frame of a sprite sheet: (u0, v0) top-left, (u1, v1) bottom-right. The
 * sheet is a columns x rows grid over `source` (zero size = the whole texture). */
static void wpe__sheet_uvs(const WPE_Texture* texture, WPE_Rect source, uint32_t columns, uint32_t rows,
                           uint32_t frame_count, uint32_t frame, float* u0, float* v0, float* u1, float* v1) {
    const float tw = texture ? (float)texture->levels[0].width : 1.0f;
    const float th = texture ? (float)texture->levels[0].height : 1.0f;
    if (!(source.width > 0.0f) || !(source.height > 0.0f)) source = (WPE_Rect){0.0f, 0.0f, tw, th};
    columns = columns ? columns : 1;
    rows = rows ? rows : 1;
    const uint32_t grid = columns * rows;
    const uint32_t count = frame_count && frame_count < grid ? frame_count : grid;
    frame = frame < count ? frame : count - 1;
    const float cw = source.width / (float)columns, ch = source.height / (float)rows;
    const uint32_t column = frame % columns, row = frame / columns; /* Whole cells. */
    *u0 = (source.x + (float)column * cw) / tw;
    *v0 = (source.y + (float)row * ch) / th;
    *u1 = *u0 + cw / tw;
    *v1 = *v0 + ch / th;
}

static void wpe__grow_box(WPE_Aabb* box, WPE_Vec3 p) {
    box->min = wpe_vec3(fminf(box->min.x, p.x), fminf(box->min.y, p.y), fminf(box->min.z, p.z));
    box->max = wpe_vec3(fmaxf(box->max.x, p.x), fmaxf(box->max.y, p.y), fmaxf(box->max.z, p.z));
}

/* An effect's render state for its blend mode; returns its sort key (`farthest`: before all other
 * transparent draws). */
static uint64_t wpe__effect_state(const wpe__BillboardPass* pass, WPE_BillboardBlend blend, WPE_Vec3 center,
                                  bool farthest, float depth_bias, WPE_RenderState* out_state) {
    WPE_RenderState state = wpe_render_state_default();
    state.cull = WPE_CULL_NONE;
    state.depth_bias = depth_bias;
    bool transparent = false;
    if (blend == WPE_BILLBOARD_ADDITIVE) {
        state.blend = WPE_BLEND_ADDITIVE;
        state.depth_write = false;
        transparent = true;
    } else if (blend == WPE_BILLBOARD_ALPHA) {
        if (pass->settings->dither_transparency) {
            state.blend = WPE_BLEND_ALPHA_DITHER;
        } else {
            state.blend = WPE_BLEND_ALPHA;
            state.depth_write = false;
            transparent = true;
        }
    }
    *out_state = state;
    const uint32_t depth_key =
        wpe__depth_key(farthest ? FLT_MAX : -wpe_mat4_transform_point(pass->view, center).z);
    return transparent ? (UINT64_C(1) << 63) | ((uint64_t)(UINT32_MAX - depth_key) << 30)
                       : (uint64_t)depth_key << 30;
}

/* Submits quads (4 vertices and 6 indices each, living in the frame arena) through the billboard shader:
 * cut-outs with the opaque geometry, blended ones back to front with the other transparent geometry. */
/* `farthest`: sorted as if behind everything (marks on the ground, drawn before what is seen through above
 * them), not by the box's center. */
static WPE_Result wpe__submit_quads_wrapped(WPE_SceneRenderer* sr, WPE_Renderer* renderer,
                                            const wpe__BillboardPass* pass, const WPE_Texture* texture,
                                            WPE_BillboardBlend blend, bool lit, WPE_Aabb box,
                                            const wpe__BillboardVertex* vertices, const uint32_t* indices,
                                            uint32_t quads, bool farthest, float depth_bias, float glow,
                                            uint32_t post_layer, bool wrap) {
    const WPE_Vec3 center = wpe_vec3_scale(wpe_vec3_add(box.min, box.max), 0.5f);
    wpe__BillboardUniforms uniforms = {
        .view_projection = *pass->view_projection,
        .camera_position = pass->camera_position,
        .texture = texture,
        .fog = *pass->fog,
        .cutout = blend == WPE_BILLBOARD_CUTOUT,
        .additive = blend == WPE_BILLBOARD_ADDITIVE,
        .lit = lit,
        .wrap = wrap,
        .glow = glow,
    };
    if (lit) {
        uniforms.ambient = pass->settings->ambient;
        uniforms.has_sun = pass->sun->present;
        uniforms.sun_direction = pass->sun->direction;
        uniforms.sun_color = pass->sun->present ? pass->sun->color : wpe_vec3(0, 0, 0);
        uniforms.sun_shadow = sr->has_shadow ? &sr->shadow : NULL;
        uniforms.shadow_matrix = *pass->shadow_matrix;
        uniforms.light_count =
            wpe__select_lights(pass->lights, pass->light_count, center,
                               wpe_vec3_length(wpe_vec3_sub(box.max, center)), uniforms.lights);
    }
    WPE_RenderState state;
    const uint64_t sort_key = wpe__effect_state(pass, blend, center, farthest, depth_bias, &state);
    return wpe_renderer_submit(renderer, &(WPE_DrawDesc){.program = wpe__shader_billboard(),
                                                         .uniforms = &uniforms,
                                                         .uniforms_size = sizeof uniforms,
                                                         .vertices = vertices,
                                                         .vertex_stride = sizeof *vertices,
                                                         .vertex_count = quads * 4,
                                                         .indices = indices,
                                                         .index_count = quads * 6,
                                                         .state = state,
                                                         .sort_key = sort_key,
                                                         .vertex_snap = pass->settings->vertex_snap,
                                                         .post_layer = post_layer});
}

static WPE_Result wpe__submit_quads_sorted(WPE_SceneRenderer* sr, WPE_Renderer* renderer,
                                           const wpe__BillboardPass* pass, const WPE_Texture* texture,
                                           WPE_BillboardBlend blend, bool lit, WPE_Aabb box,
                                           const wpe__BillboardVertex* vertices, const uint32_t* indices,
                                           uint32_t quads, bool farthest, float depth_bias, float glow,
                                           uint32_t post_layer) {
    return wpe__submit_quads_wrapped(sr, renderer, pass, texture, blend, lit, box, vertices, indices, quads,
                                     farthest, depth_bias, glow, post_layer, false);
}

static WPE_Result wpe__submit_quads(WPE_SceneRenderer* sr, WPE_Renderer* renderer,
                                    const wpe__BillboardPass* pass, const WPE_Texture* texture,
                                    WPE_BillboardBlend blend, bool lit, WPE_Aabb box,
                                    const wpe__BillboardVertex* vertices, const uint32_t* indices,
                                    uint32_t quads, float glow, uint32_t post_layer) {
    return wpe__submit_quads_sorted(sr, renderer, pass, texture, blend, lit, box, vertices, indices, quads,
                                    false, 0.0f, glow, post_layer);
}

static WPE_Result wpe__render_billboards(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                         const wpe__BillboardPass* pass, WPE_SceneRenderStats* stats) {
    static const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_BILLBOARD) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Billboard* b = wpe_ecs_iter_get(&it, WPE_COMP_BILLBOARD);
        const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        WPE_Vec3 corners[4], normal;
        if (!b->visible || !wpe_billboard_corners(b, &t->world, &pass->camera_world, corners, &normal))
            continue;
        WPE_Aabb box = {.min = corners[0], .max = corners[0]};
        for (int c = 1; c < 4; ++c)
            wpe__grow_box(&box, corners[c]);
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) {
            ++stats->billboards_culled;
            continue;
        }
        /* The corners live in the frame arena: the renderer reads them until the frame ends. */
        wpe__BillboardVertex* vertices = wpe_arena_alloc(&sr->frame, 4 * sizeof *vertices, 0);
        if (!vertices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        float u0, v0, u1, v1;
        wpe__sheet_uvs(b->texture, b->source, b->columns, b->rows, b->frame_count, b->frame, &u0, &v0, &u1,
                       &v1);
        const float us[4] = {u0, u1, u1, u0}, vs[4] = {v1, v1, v0, v0};
        for (int c = 0; c < 4; ++c) {
            vertices[c] =
                (wpe__BillboardVertex){.position = corners[c], .normal = normal, .u = us[c], .v = vs[c]};
            for (int i = 0; i < 4; ++i)
                vertices[c].color[i] = b->color.v[i];
        }
        result = wpe__submit_quads_sorted(sr, renderer, pass, b->texture, b->blend, b->lit, box, vertices,
                                          indices, 1, false, b->depth_bias, b->glow, b->post_layer);
        if (result == WPE_RESULT_OK) ++stats->billboards_submitted;
    }
    return result;
}

/* ---- Particles ------------------------------------------------------------------------------------ */

typedef struct wpe__ParticleDepth {
    float depth;
    uint32_t index;
} wpe__ParticleDepth;

static int wpe__compare_far_first(const void* a, const void* b) {
    const float x = ((const wpe__ParticleDepth*)a)->depth, y = ((const wpe__ParticleDepth*)b)->depth;
    if (x != y) return x < y ? 1 : -1;
    const uint32_t i = ((const wpe__ParticleDepth*)a)->index, j = ((const wpe__ParticleDepth*)b)->index;
    return (i > j) - (i < j); /* Equal depths keep emission order, so sorting is deterministic. */
}

/* A streak's quad: centered between the head (`head`) and the tail (head - trail), `half` wide each side
 * across the line as seen from `eye`, and reaching `half` past both ends along it (so a slow particle is
 * still its square). False when the trail is too short, or points at the eye, for a direction across it:
 * the caller draws the plain square. */
static bool wpe__particle_streak(WPE_Vec3 head, WPE_Vec3 trail, WPE_Vec3 eye, float half,
                                 WPE_Vec3* out_center, WPE_Vec3* out_right, WPE_Vec3* out_up) {
    const float length = wpe_vec3_length(trail);
    if (!(length > 1e-6f)) return false;
    const WPE_Vec3 along = wpe_vec3_scale(trail, 1.0f / length); /* Tail to head. */
    const WPE_Vec3 across = wpe_vec3_cross(along, wpe_vec3_sub(eye, head));
    const float across_length = wpe_vec3_length(across);
    if (!(across_length > 1e-6f)) return false;
    *out_center = wpe_vec3_sub(head, wpe_vec3_scale(trail, 0.5f));
    /* up x toward-the-eye is the screen's right with the head up, as a camera's right x up faces it: the
     * corners stay counter-clockwise. */
    *out_right = wpe_vec3_scale(across, half / across_length);
    *out_up = wpe_vec3_scale(along, length * 0.5f + half);
    return true;
}

/* One draw per emitter: every live particle as a screen-facing quad, sized, colored and framed by its age.
 * Alpha-blended emitters sort their particles back to front within the draw. */
static WPE_Result wpe__render_particles(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                        const wpe__BillboardPass* pass, WPE_SceneRenderStats* stats) {
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    const WPE_Vec3 right = wpe_vec3_normalize(
        wpe_vec3(pass->camera_world.m[0][0], pass->camera_world.m[0][1], pass->camera_world.m[0][2]));
    const WPE_Vec3 up = wpe_vec3_normalize(
        wpe_vec3(pass->camera_world.m[1][0], pass->camera_world.m[1][1], pass->camera_world.m[1][2]));
    const WPE_Vec3 normal = wpe_vec3_cross(right, up);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_PARTICLES)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_ParticleEmitter* e = wpe_ecs_iter_get(&it, WPE_COMP_PARTICLES);
        const uint32_t n = e->count;
        if (n == 0) continue;
        const WPE_Transform* t = wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM);
        const WPE_Mat4 world = t ? t->world : wpe_mat4_identity();
        const bool debris = e->land && e->world_space && e->bounce > 0.0f;
        /* World positions, and the bounds they and their largest quad fill. */
        WPE_Vec3* positions = wpe_arena_alloc(&sr->frame, (size_t)n * sizeof *positions, 0);
        if (!positions) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        const float reach = fmaxf(e->size_start, e->size_end) * 0.70710678f;
        WPE_Aabb box = {.min = wpe_vec3(INFINITY, INFINITY, INFINITY),
                        .max = wpe_vec3(-INFINITY, -INFINITY, -INFINITY)};
        /* Streaks: each particle's world-space reach back along its motion (its tail is at
         * position - trails[i]). */
        WPE_Vec3* trails = NULL;
        if (e->stretch > 0.0f) {
            trails = wpe_arena_alloc(&sr->frame, (size_t)n * sizeof *trails, 0);
            if (!trails) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        }
        for (uint32_t i = 0; i < n; ++i) {
            positions[i] = e->world_space ? e->particles[i].position
                                          : wpe_mat4_transform_point(&world, e->particles[i].position);
            /* Debris lies on the ground, not half in it, and flies as high above its point, so that it
             * doesn't jump when it stops. */
            if (debris) {
                const WPE_Particle* p = &e->particles[i];
                const float life = fminf(fmaxf(p->age / p->lifetime, 0.0f), 1.0f);
                positions[i].y += (e->size_start + (e->size_end - e->size_start) * life) * 0.5f * p->scale;
            }
            wpe__grow_box(&box, positions[i]);
            if (trails) {
                const WPE_Vec3 velocity = e->world_space
                                              ? e->particles[i].velocity
                                              : wpe_mat4_transform_dir(&world, e->particles[i].velocity);
                trails[i] = wpe_vec3_scale(velocity, e->stretch);
                wpe__grow_box(&box, wpe_vec3_sub(positions[i], trails[i]));
            }
        }
        box.min = wpe_vec3_sub(box.min, wpe_vec3(reach, reach, reach));
        box.max = wpe_vec3_add(box.max, wpe_vec3(reach, reach, reach));
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) {
            ++stats->particle_emitters_culled;
            continue;
        }
        /* Drawing order: emission order, or farthest first for alpha blending. */
        wpe__ParticleDepth* order = wpe_arena_alloc(&sr->frame, (size_t)n * sizeof *order, 0);
        wpe__BillboardVertex* vertices = wpe_arena_alloc(&sr->frame, (size_t)n * 4 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)n * 6 * sizeof *indices, 0);
        if (!order || !vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < n; ++i)
            order[i] = (wpe__ParticleDepth){.depth = -wpe_mat4_transform_point(pass->view, positions[i]).z,
                                            .index = i};
        if (e->blend == WPE_BILLBOARD_ALPHA && !pass->settings->dither_transparency)
            qsort(order, n, sizeof *order, wpe__compare_far_first);

        const uint32_t grid = (e->columns ? e->columns : 1) * (e->rows ? e->rows : 1);
        const uint32_t frames = e->frame_count && e->frame_count < grid ? e->frame_count : grid;
        for (uint32_t k = 0; k < n; ++k) {
            const WPE_Particle* p = &e->particles[order[k].index];
            const float life = fminf(fmaxf(p->age / p->lifetime, 0.0f), 1.0f);
            const float half = (e->size_start + (e->size_end - e->size_start) * life) * 0.5f * p->scale;
            WPE_Vec3 at = positions[order[k].index];
            WPE_Vec3 r, u;
            if (!trails ||
                !wpe__particle_streak(at, trails[order[k].index], pass->camera_position, half, &at, &r, &u)) {
                /* Landed ones lie low and level, resting on the ground (debris as it came to rest); tumbling
                 * ones narrow to their edge and open again (a negative width shows the back). */
                const bool lying = p->landed && !debris;
                const float angle = lying ? 0.0f : p->rotation;
                const float c = cosf(angle), s = sinf(angle);
                float width = 1.0f, height = 1.0f;
                if (lying) {
                    height = 0.35f;
                    at = wpe_vec3_add(at, wpe_vec3_scale(up, half * height));
                } else if (e->tumble_max > 0.0f) {
                    width = cosf(p->tumble);
                    if (fabsf(width) < 0.08f) width = width < 0.0f ? -0.08f : 0.08f; /* A sliver, not gone. */
                }
                r = wpe_vec3_scale(wpe_vec3_add(wpe_vec3_scale(right, c), wpe_vec3_scale(up, s)),
                                   half * width);
                u = wpe_vec3_scale(wpe_vec3_sub(wpe_vec3_scale(up, c), wpe_vec3_scale(right, s)),
                                   half * height);
            }
            float u0, v0, u1, v1;
            const uint32_t frame = e->random_frame ? p->frame : (uint32_t)(life * (float)frames);
            wpe__sheet_uvs(e->texture, (WPE_Rect){0}, e->columns, e->rows, e->frame_count, frame, &u0, &v0,
                           &u1, &v1);
            const WPE_Vec3 corners[4] = {
                wpe_vec3_sub(wpe_vec3_sub(at, r), u), wpe_vec3_sub(wpe_vec3_add(at, r), u),
                wpe_vec3_add(wpe_vec3_add(at, r), u), wpe_vec3_add(wpe_vec3_sub(at, r), u)};
            const float us[4] = {u0, u1, u1, u0}, vs[4] = {v1, v1, v0, v0};
            wpe__BillboardVertex* quad = &vertices[(size_t)k * 4];
            for (int v = 0; v < 4; ++v) {
                quad[v] =
                    (wpe__BillboardVertex){.position = corners[v], .normal = normal, .u = us[v], .v = vs[v]};
                for (int i = 0; i < 4; ++i)
                    quad[v].color[i] = e->color_start.v[i] + (e->color_end.v[i] - e->color_start.v[i]) * life;
            }
            const uint32_t base = k * 4;
            const uint32_t quad_indices[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
            memcpy(&indices[(size_t)k * 6], quad_indices, sizeof quad_indices);
        }
        result = wpe__submit_quads(sr, renderer, pass, e->texture, e->blend, e->lit, box, vertices, indices,
                                   n, e->glow, e->post_layer);
        if (result == WPE_RESULT_OK) stats->particles_drawn += n;
    }
    return result;
}

/* ---- Trails --------------------------------------------------------------------------------------- */

/* The Catmull-Rom curve through b and c (a and d its neighbors) at t in [0, 1]. */
static WPE_Vec3 wpe__catmull_rom(WPE_Vec3 a, WPE_Vec3 b, WPE_Vec3 c, WPE_Vec3 d, float t) {
    const float t2 = t * t, t3 = t2 * t;
    WPE_Vec3 out;
    for (int k = 0; k < 3; ++k) {
        out.v[k] = 0.5f * (2.0f * b.v[k] + (c.v[k] - a.v[k]) * t +
                           (2.0f * a.v[k] - 5.0f * b.v[k] + 4.0f * c.v[k] - d.v[k]) * t2 +
                           (3.0f * b.v[k] - a.v[k] - 3.0f * c.v[k] + d.v[k]) * t3);
    }
    return out;
}

/* One draw per trail: a ribbon of quads between its two edges through the recorded places, curved between
 * them, colored and narrowed by age. */
static WPE_Result wpe__render_trails(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                     const wpe__BillboardPass* pass, WPE_SceneRenderStats* stats) {
    (void)stats;
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_TRAIL)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Trail* trail = wpe_ecs_iter_get(&it, WPE_COMP_TRAIL);
        const uint32_t n = trail->sample_count;
        if (!trail->visible || n < 2 || !(trail->lifetime > 0.0f)) continue;
        const uint32_t steps = trail->smoothing < 1 ? 1 : (trail->smoothing > 8 ? 8 : trail->smoothing);
        const uint32_t points = (n - 1) * steps + 1;
        WPE_Vec3* base = wpe_arena_alloc(&sr->frame, (size_t)points * 2 * sizeof *base, 0);
        float* ages = wpe_arena_alloc(&sr->frame, (size_t)points * sizeof *ages, 0);
        if (!base || !ages) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        WPE_Vec3* tip = base + points;
        const WPE_TrailSample* s = trail->samples;
        for (uint32_t i = 0; i + 1 < n; ++i) {
            const uint32_t a = i > 0 ? i - 1 : 0, d = i + 2 < n ? i + 2 : n - 1;
            for (uint32_t k = 0; k < steps; ++k) {
                const float t = (float)k / (float)steps;
                base[i * steps + k] = wpe__catmull_rom(s[a].base, s[i].base, s[i + 1].base, s[d].base, t);
                tip[i * steps + k] = wpe__catmull_rom(s[a].tip, s[i].tip, s[i + 1].tip, s[d].tip, t);
                ages[i * steps + k] = s[i].age + (s[i + 1].age - s[i].age) * t;
            }
        }
        base[points - 1] = s[n - 1].base;
        tip[points - 1] = s[n - 1].tip;
        ages[points - 1] = s[n - 1].age;
        /* Older places narrow toward the tip, and fade from the start color to the end color. */
        WPE_Aabb box = {.min = tip[0], .max = tip[0]};
        for (uint32_t p = 0; p < points; ++p) {
            const float life = fminf(ages[p] / trail->lifetime, 1.0f);
            const float keep = 1.0f + (trail->width_end - 1.0f) * life;
            base[p] = wpe_vec3_add(tip[p], wpe_vec3_scale(wpe_vec3_sub(base[p], tip[p]), keep));
            wpe__grow_box(&box, base[p]);
            wpe__grow_box(&box, tip[p]);
        }
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) continue;
        const uint32_t quads = points - 1;
        wpe__BillboardVertex* vertices = wpe_arena_alloc(&sr->frame, (size_t)quads * 4 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)quads * 6 * sizeof *indices, 0);
        if (!vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        for (uint32_t q = 0; q < quads; ++q) {
            const uint32_t p[4] = {q, q, q + 1, q + 1};
            const bool at_tip[4] = {false, true, true, false};
            const WPE_Vec3 normal = wpe_vec3_normalize(
                wpe_vec3_cross(wpe_vec3_sub(tip[q], base[q]), wpe_vec3_sub(base[q + 1], base[q])));
            for (int v = 0; v < 4; ++v) {
                const float life = fminf(ages[p[v]] / trail->lifetime, 1.0f);
                wpe__BillboardVertex* out = &vertices[(size_t)q * 4 + (size_t)v];
                *out = (wpe__BillboardVertex){.position = at_tip[v] ? tip[p[v]] : base[p[v]],
                                              .normal = normal,
                                              .u = life,
                                              .v = at_tip[v] ? 1.0f : 0.0f};
                for (int c = 0; c < 4; ++c)
                    out->color[c] =
                        trail->color_start.v[c] + (trail->color_end.v[c] - trail->color_start.v[c]) * life;
            }
            const uint32_t first = q * 4;
            const uint32_t quad_indices[6] = {first, first + 1, first + 2, first, first + 2, first + 3};
            memcpy(&indices[(size_t)q * 6], quad_indices, sizeof quad_indices);
        }
        result = wpe__submit_quads(sr, renderer, pass, NULL, trail->blend, false, box, vertices, indices,
                                   quads, trail->glow, trail->post_layer);
    }
    return result;
}

/* ---- Marks ---------------------------------------------------------------------------------------- */

/* A mark sample's alpha share: its strength, whole for `lifetime`, then fading out over `fade`. */
static float wpe__mark_alpha(const WPE_Marks* marks, const WPE_MarkSample* s) {
    float keep = 1.0f;
    if (s->age > marks->lifetime)
        keep = marks->fade > 0.0f ? fmaxf(0.0f, 1.0f - (s->age - marks->lifetime) / marks->fade) : 0.0f;
    return s->strength * keep;
}

/* One draw per marks component: a flat quad for every joined pair of samples, each sample's edge across the
 * way the stroke runs there (from the sample before to the one after) and its own up. */
static WPE_Result wpe__render_marks(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                    const wpe__BillboardPass* pass) {
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_MARKS)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Marks* marks = wpe_ecs_iter_get(&it, WPE_COMP_MARKS);
        const uint32_t n = marks->count;
        if (!marks->visible || n < 2 || !marks->samples) continue;
        const WPE_MarkSample* ring = marks->samples;
#define WPE__MARK(k) (&ring[(marks->first + (k)) % marks->allocated])
        uint32_t quads = 0;
        for (uint32_t k = 1; k < n; ++k)
            quads += WPE__MARK(k)->joined ? 1u : 0u;
        if (quads == 0) continue;
        /* Each sample's half-width across the stroke. */
        WPE_Vec3* across = wpe_arena_alloc(&sr->frame, (size_t)n * sizeof *across, 0);
        if (!across) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        const float half = 0.5f * marks->width;
        WPE_Aabb box = {.min = WPE__MARK(0)->point, .max = WPE__MARK(0)->point};
        for (uint32_t k = 0; k < n; ++k) {
            const WPE_MarkSample* s = WPE__MARK(k);
            const WPE_Vec3 from = s->joined ? WPE__MARK(k - 1)->point : s->point;
            const WPE_Vec3 to = k + 1 < n && WPE__MARK(k + 1)->joined ? WPE__MARK(k + 1)->point : s->point;
            const WPE_Vec3 side = wpe_vec3_cross(wpe_vec3_sub(to, from), s->up);
            const float length = wpe_vec3_length(side);
            across[k] = length > 1e-6f ? wpe_vec3_scale(side, half / length) : wpe_vec3(0, 0, 0);
            wpe__grow_box(&box, wpe_vec3_add(s->point, wpe_vec3(half, half, half)));
            wpe__grow_box(&box, wpe_vec3_sub(s->point, wpe_vec3(half, half, half)));
        }
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) continue;
        wpe__BillboardVertex* vertices = wpe_arena_alloc(&sr->frame, (size_t)quads * 4 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)quads * 6 * sizeof *indices, 0);
        if (!vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        uint32_t q = 0;
        for (uint32_t k = 1; k < n; ++k) {
            const WPE_MarkSample* b = WPE__MARK(k);
            if (!b->joined) continue;
            const WPE_MarkSample* a = WPE__MARK(k - 1);
            const WPE_Vec3 corners[4] = {
                wpe_vec3_sub(a->point, across[k - 1]), wpe_vec3_add(a->point, across[k - 1]),
                wpe_vec3_add(b->point, across[k]), wpe_vec3_sub(b->point, across[k])};
            const WPE_MarkSample* owner[4] = {a, a, b, b};
            for (int v = 0; v < 4; ++v) {
                wpe__BillboardVertex* out = &vertices[(size_t)q * 4 + (size_t)v];
                *out = (wpe__BillboardVertex){.position = corners[v],
                                              .normal = owner[v]->up,
                                              .u = (v == 1 || v == 2) ? 1.0f : 0.0f,
                                              .v = v >= 2 ? 1.0f : 0.0f};
                for (int c = 0; c < 3; ++c)
                    out->color[c] = marks->color.v[c];
                out->color[3] = marks->color.v[3] * wpe__mark_alpha(marks, owner[v]);
            }
            const uint32_t first = q * 4;
            const uint32_t quad_indices[6] = {first, first + 1, first + 2, first, first + 2, first + 3};
            memcpy(&indices[(size_t)q * 6], quad_indices, sizeof quad_indices);
            ++q;
        }
#undef WPE__MARK
        result = wpe__submit_quads_sorted(sr, renderer, pass, NULL, marks->blend, false, box, vertices,
                                          indices, quads, true, 0.0f, marks->glow, marks->post_layer);
    }
    return result;
}

/* ---- Lightning ------------------------------------------------------------------------------------ */

/* One draw per visible arc: every bolt a camera-facing ribbon, a soft glow (two quads across, fading to
 * nothing at its edges) under a solid core; forks narrow to nothing at their tips. */
static WPE_Result wpe__render_lightning(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                        const wpe__BillboardPass* pass) {
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_LIGHTNING) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Lightning* l = wpe_ecs_iter_get(&it, WPE_COMP_LIGHTNING);
        WPE_Vec3 start, end;
        if (!l->visible || !(l->thickness > 0.0f) || !wpe_lightning_ends(ecs, it.entity, &start, &end))
            continue;
        WPE_Vec3* points = wpe_arena_alloc(&sr->frame, (size_t)WPE_LIGHTNING_MAX_POINTS * sizeof *points, 0);
        WPE_Vec3* sides = wpe_arena_alloc(&sr->frame, (size_t)WPE_LIGHTNING_MAX_POINTS * sizeof *sides, 0);
        WPE_LightningBolt bolts[1 + WPE_LIGHTNING_MAX_BRANCHES];
        if (!points || !sides) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        const uint32_t bolt_count =
            wpe_lightning_build(l, it.entity & (WPE_ECS_MAX_ENTITIES - 1u), start, end, points, bolts);
        const float voltage = fminf(fmaxf(l->voltage, 0.0f), 1.0f);
        const float glow_scale = 2.5f + 3.5f * voltage;
        /* Each point's half width of the glow, across the bolt and facing the camera (the core is
         * 1/glow_scale of it). */
        uint32_t segments = 0;
        WPE_Aabb box = {.min = start, .max = start};
        for (uint32_t b = 0; b < bolt_count; ++b) {
            const WPE_LightningBolt* bolt = &bolts[b];
            segments += bolt->count - 1;
            for (uint32_t k = 0; k < bolt->count; ++k) {
                const WPE_Vec3* p = &points[bolt->first];
                const WPE_Vec3 tangent =
                    wpe_vec3_sub(p[k + 1 < bolt->count ? k + 1 : k], p[k > 0 ? k - 1 : k]);
                WPE_Vec3 side = wpe_vec3_cross(tangent, wpe_vec3_sub(pass->camera_position, p[k]));
                const float length = wpe_vec3_length(side);
                const float taper = bolt->tapers ? 1.0f - (float)k / (float)(bolt->count - 1) : 1.0f;
                const float half = 0.5f * l->thickness * bolt->width * taper * glow_scale;
                side = length > 1e-9f ? wpe_vec3_scale(side, half / length) : wpe_vec3(0, 0, 0);
                sides[bolt->first + k] = side;
                wpe__grow_box(&box, wpe_vec3_add(p[k], wpe_vec3(half, half, half)));
                wpe__grow_box(&box, wpe_vec3_sub(p[k], wpe_vec3(half, half, half)));
            }
        }
        if (segments == 0) continue;
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) continue;
        const uint32_t quads = segments * 3;
        wpe__BillboardVertex* vertices = wpe_arena_alloc(&sr->frame, (size_t)quads * 4 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)quads * 6 * sizeof *indices, 0);
        if (!vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        uint32_t q = 0;
        /* Glows first, then the cores over them. */
        for (int layer = 0; layer < 2; ++layer) {
            for (uint32_t b = 0; b < bolt_count; ++b) {
                const WPE_LightningBolt* bolt = &bolts[b];
                const WPE_Vec4 color = layer == 0 ? l->color : l->core_color;
                const float alpha = color.w * fminf(bolt->brightness, 1.0f);
                for (uint32_t k = 0; k + 1 < bolt->count; ++k) {
                    const uint32_t at[2] = {bolt->first + k, bolt->first + k + 1};
                    const WPE_Vec3 normal =
                        wpe_vec3_normalize(wpe_vec3_sub(pass->camera_position, points[at[0]]));
                    /* Across the ribbon from -1 to 1: the glow's two halves fade out to their edges; the
                     * core is one solid quad 1/glow_scale as wide. */
                    const int halves = layer == 0 ? 2 : 1;
                    for (int h = 0; h < halves; ++h) {
                        const float inner = layer == 0 ? 0.0f : -1.0f / glow_scale;
                        const float outer = layer == 0 ? (h == 0 ? -1.0f : 1.0f) : 1.0f / glow_scale;
                        const float across[4] = {inner, outer, outer, inner};
                        const uint32_t point[4] = {at[0], at[0], at[1], at[1]};
                        for (int v = 0; v < 4; ++v) {
                            wpe__BillboardVertex* out = &vertices[(size_t)q * 4 + (size_t)v];
                            const WPE_Vec3 p = points[point[v]];
                            *out = (wpe__BillboardVertex){
                                .position = wpe_vec3_add(p, wpe_vec3_scale(sides[point[v]], across[v])),
                                .normal = normal,
                                .u = v >= 2 ? 1.0f : 0.0f,
                                .v = 0.5f + 0.5f * across[v]};
                            for (int c = 0; c < 3; ++c)
                                out->color[c] = color.v[c];
                            const bool edge = layer == 0 && across[v] != 0.0f;
                            out->color[3] = edge ? 0.0f : alpha;
                        }
                        const uint32_t first = q * 4;
                        const uint32_t quad_indices[6] = {first, first + 1, first + 2,
                                                          first, first + 2, first + 3};
                        memcpy(&indices[(size_t)q * 6], quad_indices, sizeof quad_indices);
                        ++q;
                    }
                }
            }
        }
        result = wpe__submit_quads(sr, renderer, pass, NULL, l->blend, false, box, vertices, indices, q,
                                   l->glow, l->post_layer);
    }
    return result;
}

/* ---- Flames --------------------------------------------------------------------------------------- */

/* One draw per flame: a camera-facing ribbon along its middle line, wider than the flame itself; the shader
 * cuts the flame out of it. */
static WPE_Result wpe__render_flames(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                     const wpe__BillboardPass* pass) {
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_FLAME) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Flame* f = wpe_ecs_iter_get(&it, WPE_COMP_FLAME);
        const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        WPE_Vec3 points[WPE_FLAME_POINTS];
        float width = 0.0f;
        if (!f->visible || !wpe_flame_spine(f, &t->world, points, &width)) continue;
        const float half = 0.5f * width * WPE__FLAME_MARGIN;
        const uint32_t segments = WPE_FLAME_POINTS - 1u;
        wpe__FlameVertex* vertices =
            wpe_arena_alloc(&sr->frame, (size_t)WPE_FLAME_POINTS * 2 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)segments * 6 * sizeof *indices, 0);
        if (!vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        const WPE_Vec3 right =
            wpe_vec3(pass->camera_world.m[0][0], pass->camera_world.m[0][1], pass->camera_world.m[0][2]);
        WPE_Aabb box = {.min = points[0], .max = points[0]};
        for (uint32_t k = 0; k < WPE_FLAME_POINTS; ++k) {
            const WPE_Vec3 tangent =
                wpe_vec3_sub(points[k < segments ? k + 1 : k], points[k > 0 ? k - 1 : k]);
            WPE_Vec3 side = wpe_vec3_cross(tangent, wpe_vec3_sub(pass->camera_position, points[k]));
            const float length = wpe_vec3_length(side);
            side = length > 1e-9f ? wpe_vec3_scale(side, half / length) : wpe_vec3_scale(right, half);
            const float up = (float)k / (float)segments;
            vertices[(size_t)k * 2] =
                (wpe__FlameVertex){.position = wpe_vec3_sub(points[k], side), .across = -1.0f, .up = up};
            vertices[(size_t)k * 2 + 1] =
                (wpe__FlameVertex){.position = wpe_vec3_add(points[k], side), .across = 1.0f, .up = up};
            wpe__grow_box(&box, vertices[(size_t)k * 2].position);
            wpe__grow_box(&box, vertices[(size_t)k * 2 + 1].position);
            if (k == segments) break;
            const uint32_t first = k * 2;
            const uint32_t quad[6] = {first, first + 1, first + 3, first, first + 3, first + 2};
            memcpy(&indices[(size_t)k * 6], quad, sizeof quad);
        }
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) continue;
        /* The tongues keep their size as it dies down: height and rise are counted in its full width. */
        const float full = width / fmaxf(sqrtf(fminf(fmaxf(f->strength, 0.0f), 1.0f)), 1e-3f);
        const wpe__FlameUniforms uniforms = {
            .view_projection = *pass->view_projection,
            .camera_position = pass->camera_position,
            .fog = *pass->fog,
            .core_color = f->core_color,
            .color = f->color,
            .edge_color = f->edge_color,
            .turbulence = f->turbulence,
            .tongues = f->tongues,
            .soft = f->soft,
            .glow = f->glow,
            .aspect = wpe_vec3_length(wpe_vec3_sub(points[segments], points[0])) / full,
            .risen = f->rise / full,
            .seed = f->seed * 0x9E3779B1u ^ (it.entity & (WPE_ECS_MAX_ENTITIES - 1u)) * 0x85EBCA77u,
            .cutout = f->blend == WPE_BILLBOARD_CUTOUT,
            .additive = f->blend == WPE_BILLBOARD_ADDITIVE,
        };
        WPE_RenderState state;
        const WPE_Vec3 center = wpe_vec3_scale(wpe_vec3_add(box.min, box.max), 0.5f);
        const uint64_t sort_key = wpe__effect_state(pass, f->blend, center, false, 0.0f, &state);
        result = wpe_renderer_submit(renderer, &(WPE_DrawDesc){.program = wpe__shader_flame(),
                                                               .uniforms = &uniforms,
                                                               .uniforms_size = sizeof uniforms,
                                                               .vertices = vertices,
                                                               .vertex_stride = sizeof *vertices,
                                                               .vertex_count = WPE_FLAME_POINTS * 2u,
                                                               .indices = indices,
                                                               .index_count = segments * 6u,
                                                               .state = state,
                                                               .sort_key = sort_key,
                                                               .vertex_snap = pass->settings->vertex_snap,
                                                               .post_layer = f->post_layer});
    }
    return result;
}

/* ---- Slashes -------------------------------------------------------------------------------------- */

/* One draw per rope: a camera-facing ribbon through its points, Catmull-Rom smoothed (two pieces per
 * segment), three vertices across with normals turning from one side through the camera to the other, so
 * it is lit round like a tube. */
static WPE_Result wpe__render_ropes(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                    const wpe__BillboardPass* pass) {
    enum { SMOOTH = 2 };
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_ROPE)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Rope* rope = wpe_ecs_iter_get(&it, WPE_COMP_ROPE);
        if (!rope->visible || rope->point_count < 2u || !(rope->width > 0.0f)) continue;
        const uint32_t n = rope->point_count;
        const uint32_t count = (n - 1u) * SMOOTH + 1u;
        WPE_Vec3* points = wpe_arena_alloc(&sr->frame, (size_t)count * sizeof *points, 0);
        float* along = wpe_arena_alloc(&sr->frame, (size_t)count * sizeof *along, 0);
        if (!points || !along) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        const WPE_Vec3* p = rope->points;
        for (uint32_t i = 0; i + 1u < n; ++i) {
            const WPE_Vec3 p0 = p[i > 0 ? i - 1u : i], p1 = p[i], p2 = p[i + 1u],
                           p3 = p[i + 2u < n ? i + 2u : i + 1u];
            for (uint32_t s = 0; s < SMOOTH; ++s) {
                const float t = (float)s / SMOOTH, t2 = t * t, t3 = t2 * t;
                WPE_Vec3 q;
                for (int c = 0; c < 3; ++c)
                    q.v[c] = 0.5f * (2.0f * p1.v[c] + (p2.v[c] - p0.v[c]) * t +
                                     (2.0f * p0.v[c] - 5.0f * p1.v[c] + 4.0f * p2.v[c] - p3.v[c]) * t2 +
                                     (3.0f * p1.v[c] - p0.v[c] - 3.0f * p2.v[c] + p3.v[c]) * t3);
                points[i * SMOOTH + s] = q;
            }
        }
        points[count - 1u] = p[n - 1u];
        along[0] = 0.0f;
        for (uint32_t k = 1; k < count; ++k)
            along[k] = along[k - 1u] + wpe_vec3_length(wpe_vec3_sub(points[k], points[k - 1u]));
        const float total = along[count - 1u] > 1e-6f ? along[count - 1u] : 1.0f;
        const float end_share = fminf(fmaxf(rope->width_end, 0.0f), 1.0f);
        WPE_Aabb box = {.min = points[0], .max = points[0]};
        const float half_width = 0.5f * rope->width;
        for (uint32_t k = 0; k < count; ++k) {
            wpe__grow_box(&box, wpe_vec3_add(points[k], wpe_vec3(half_width, half_width, half_width)));
            wpe__grow_box(&box, wpe_vec3_sub(points[k], wpe_vec3(half_width, half_width, half_width)));
        }
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) continue;
        const uint32_t quads = (count - 1u) * 2u;
        wpe__BillboardVertex* vertices = wpe_arena_alloc(&sr->frame, (size_t)quads * 4 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)quads * 6 * sizeof *indices, 0);
        if (!vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        /* Each point's side (half the width across, facing the camera) and its normal toward the camera. */
        WPE_Vec3* sides = wpe_arena_alloc(&sr->frame, (size_t)count * 2 * sizeof *sides, 0);
        if (!sides) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        WPE_Vec3* facing = sides + count;
        for (uint32_t k = 0; k < count; ++k) {
            const WPE_Vec3 tangent =
                wpe_vec3_sub(points[k + 1u < count ? k + 1u : k], points[k > 0 ? k - 1u : k]);
            const WPE_Vec3 view = wpe_vec3_sub(pass->camera_position, points[k]);
            WPE_Vec3 side = wpe_vec3_cross(tangent, view);
            const float length = wpe_vec3_length(side);
            const float width = half_width * (1.0f + (end_share - 1.0f) * along[k] / total);
            side = length > 1e-9f ? wpe_vec3_scale(side, width / length) : wpe_vec3(0, 0, 0);
            sides[k] = side;
            /* Toward the camera, square to the rope. */
            WPE_Vec3 out = wpe_vec3_cross(side, tangent);
            if (wpe_vec3_dot(out, view) < 0.0f) out = wpe_vec3_scale(out, -1.0f);
            facing[k] = wpe_vec3_normalize(out);
        }
        const float tile = rope->tile > 0.0f ? rope->tile : total;
        uint32_t q = 0;
        for (uint32_t k = 0; k + 1u < count; ++k) {
            for (int h = 0; h < 2; ++h) {
                /* Across: -1 (one edge), 0 (the middle), 1 (the other edge). */
                const float outer = h == 0 ? -1.0f : 1.0f;
                const float across[4] = {0.0f, outer, outer, 0.0f};
                const uint32_t point[4] = {k, k, k + 1u, k + 1u};
                for (int v = 0; v < 4; ++v) {
                    const uint32_t at = point[v];
                    const WPE_Vec3 side = sides[at];
                    const float side_length = wpe_vec3_length(side);
                    const WPE_Vec3 side_dir = side_length > 1e-9f
                                                  ? wpe_vec3_scale(side, across[v] / side_length)
                                                  : wpe_vec3(0, 0, 0);
                    WPE_Vec3 normal =
                        across[v] == 0.0f
                            ? facing[at]
                            : wpe_vec3_normalize(wpe_vec3_add(side_dir, wpe_vec3_scale(facing[at], 0.35f)));
                    wpe__BillboardVertex* out = &vertices[(size_t)q * 4 + (size_t)v];
                    *out = (wpe__BillboardVertex){
                        .position = wpe_vec3_add(points[at], wpe_vec3_scale(side, across[v])),
                        .normal = normal,
                        .u = 0.5f + 0.5f * across[v],
                        .v = along[at] / tile};
                    for (int c = 0; c < 4; ++c)
                        out->color[c] = rope->color.v[c];
                }
                const uint32_t first = q * 4;
                const uint32_t quad_indices[6] = {first, first + 1, first + 2, first, first + 2, first + 3};
                memcpy(&indices[(size_t)q * 6], quad_indices, sizeof quad_indices);
                ++q;
            }
        }
        result = wpe__submit_quads_wrapped(sr, renderer, pass, rope->texture, rope->blend, rope->lit, box,
                                           vertices, indices, q, false, 0.0f, rope->glow, rope->post_layer,
                                           rope->tile > 0.0f);
    }
    return result;
}

/* One draw per cloth: a quad per cell of its grid with smooth normals from neighbouring points (the
 * billboard shader turns them toward the camera, so both sides are lit), the image stretched over it. */
static WPE_Result wpe__render_cloths(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                     const wpe__BillboardPass* pass) {
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_CLOTH)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Cloth* cloth = wpe_ecs_iter_get(&it, WPE_COMP_CLOTH);
        const uint32_t columns = cloth->layout & 0xFFu, rows = (cloth->layout >> 8) & 0xFFu;
        if (!cloth->visible || cloth->point_count == 0 || columns * rows != cloth->point_count) continue;
        const WPE_Vec3* p = cloth->points;
        WPE_Aabb box = {.min = p[0], .max = p[0]};
        for (uint32_t i = 1; i < cloth->point_count; ++i)
            wpe__grow_box(&box, p[i]);
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) continue;
        WPE_Vec3* normals = wpe_arena_alloc(&sr->frame, (size_t)cloth->point_count * sizeof *normals, 0);
        const uint32_t quads = (columns - 1u) * (rows - 1u);
        wpe__BillboardVertex* vertices = wpe_arena_alloc(&sr->frame, (size_t)quads * 4 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)quads * 6 * sizeof *indices, 0);
        if (!normals || !vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        for (uint32_t r = 0; r < rows; ++r) {
            for (uint32_t c = 0; c < columns; ++c) {
                const WPE_Vec3 across = wpe_vec3_sub(p[r * columns + (c + 1u < columns ? c + 1u : c)],
                                                     p[r * columns + (c > 0 ? c - 1u : c)]);
                const WPE_Vec3 down = wpe_vec3_sub(p[(r + 1u < rows ? r + 1u : r) * columns + c],
                                                   p[(r > 0 ? r - 1u : r) * columns + c]);
                const WPE_Vec3 n = wpe_vec3_cross(across, down);
                const float length = wpe_vec3_length(n);
                normals[r * columns + c] =
                    length > 1e-12f ? wpe_vec3_scale(n, 1.0f / length) : wpe_vec3(0, 0, 1);
            }
        }
        uint32_t q = 0;
        for (uint32_t r = 0; r + 1u < rows; ++r) {
            for (uint32_t c = 0; c + 1u < columns; ++c) {
                const uint32_t corner[4][2] = {{c, r}, {c, r + 1u}, {c + 1u, r + 1u}, {c + 1u, r}};
                for (int v = 0; v < 4; ++v) {
                    const uint32_t i = corner[v][1] * columns + corner[v][0];
                    wpe__BillboardVertex* out = &vertices[(size_t)q * 4 + (size_t)v];
                    *out = (wpe__BillboardVertex){.position = p[i],
                                                  .normal = normals[i],
                                                  .u = (float)corner[v][0] / (float)(columns - 1u),
                                                  .v = (float)corner[v][1] / (float)(rows - 1u)};
                    for (int k = 0; k < 4; ++k)
                        out->color[k] = cloth->color.v[k];
                }
                const uint32_t first = q * 4;
                const uint32_t quad_indices[6] = {first, first + 1, first + 2, first, first + 2, first + 3};
                memcpy(&indices[(size_t)q * 6], quad_indices, sizeof quad_indices);
                ++q;
            }
        }
        result = wpe__submit_quads(sr, renderer, pass, cloth->texture, cloth->blend, cloth->lit, box,
                                   vertices, indices, q, cloth->glow, cloth->post_layer);
    }
    return result;
}

/* One draw per playing slash: its visible piece of the curve as a camera-facing ribbon, thin at both ends
 * (a sine across its length), colored from tail to head. */
static WPE_Result wpe__render_slashes(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                                      const wpe__BillboardPass* pass) {
    const wpe__Frustum frustum = wpe__frustum_from_matrix(pass->view_projection);
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query((WPE_Ecs*)ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_SLASH) |
                                                                        WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it) && result == WPE_RESULT_OK) {
        const WPE_Slash* slash = wpe_ecs_iter_get(&it, WPE_COMP_SLASH);
        const WPE_Transform* t = wpe_ecs_iter_get(&it, WPE_COMP_TRANSFORM);
        if (!slash->visible || !slash->playing) continue;
        const float duration = slash->duration > 1e-4f ? slash->duration : 1e-4f;
        const float sweep = slash->time / duration * (1.0f + slash->length);
        const float head = fminf(sweep, 1.0f), tail = fmaxf(sweep - slash->length, 0.0f);
        if (!(head > tail)) continue;
        const uint32_t segments = slash->segments < 2 ? 2 : (slash->segments > 64 ? 64 : slash->segments);
        const uint32_t points = segments + 1;
        WPE_Vec3* centers = wpe_arena_alloc(&sr->frame, (size_t)points * sizeof *centers, 0);
        wpe__BillboardVertex* vertices =
            wpe_arena_alloc(&sr->frame, (size_t)segments * 4 * sizeof *vertices, 0);
        uint32_t* indices = wpe_arena_alloc(&sr->frame, (size_t)segments * 6 * sizeof *indices, 0);
        if (!centers || !vertices || !indices) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
        for (uint32_t k = 0; k < points; ++k) {
            const float along = tail + (head - tail) * (float)k / (float)segments;
            centers[k] = wpe_mat4_transform_point(&t->world, wpe_slash_point_along(slash, along));
        }
        /* Each point's half width across the ribbon: across the curve and facing the camera. */
        WPE_Vec3 sides[65];
        WPE_Aabb box = {.min = centers[0], .max = centers[0]};
        for (uint32_t k = 0; k < points; ++k) {
            const WPE_Vec3 ahead = centers[k + 1 < points ? k + 1 : k];
            const WPE_Vec3 behind = centers[k > 0 ? k - 1 : k];
            const WPE_Vec3 tangent = wpe_vec3_sub(ahead, behind);
            const WPE_Vec3 to_camera = wpe_vec3_sub(pass->camera_position, centers[k]);
            WPE_Vec3 side = wpe_vec3_cross(tangent, to_camera);
            const float length = wpe_vec3_length(side);
            const float u = (float)k / (float)segments;
            const float half = slash->width * 0.5f * sinf(u * WPE_PI);
            side = length > 1e-9f ? wpe_vec3_scale(side, half / length) : wpe_vec3(0, 0, 0);
            sides[k] = side;
            wpe__grow_box(&box, wpe_vec3_add(centers[k], side));
            wpe__grow_box(&box, wpe_vec3_sub(centers[k], side));
        }
        if (pass->settings->frustum_culling && !wpe__aabb_visible(&frustum, &box)) continue;
        for (uint32_t q = 0; q < segments; ++q) {
            const uint32_t p[4] = {q, q, q + 1, q + 1};
            const float side_sign[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
            const WPE_Vec3 normal = wpe_vec3_normalize(wpe_vec3_sub(pass->camera_position, centers[q]));
            for (int v = 0; v < 4; ++v) {
                const float u = (float)p[v] / (float)segments; /* 0 at the tail, 1 at the head. */
                wpe__BillboardVertex* out = &vertices[(size_t)q * 4 + (size_t)v];
                *out = (wpe__BillboardVertex){
                    .position = wpe_vec3_add(centers[p[v]], wpe_vec3_scale(sides[p[v]], side_sign[v])),
                    .normal = normal,
                    .u = u,
                    .v = side_sign[v] > 0.0f ? 1.0f : 0.0f};
                for (int c = 0; c < 4; ++c)
                    out->color[c] =
                        slash->color_tail.v[c] + (slash->color_head.v[c] - slash->color_tail.v[c]) * u;
            }
            const uint32_t first = q * 4;
            const uint32_t quad_indices[6] = {first, first + 1, first + 2, first, first + 2, first + 3};
            memcpy(&indices[(size_t)q * 6], quad_indices, sizeof quad_indices);
        }
        result = wpe__submit_quads(sr, renderer, pass, NULL, slash->blend, false, box, vertices, indices,
                                   segments, slash->glow, slash->post_layer);
    }
    return result;
}
/* ---- Main pass ------------------------------------------------------------------------------------ */

/* How far away height fog takes the sky to be: the camera's far plane. */
static float wpe__sky_distance(const WPE_Ecs* ecs, WPE_Entity camera) {
    const WPE_Camera* c = wpe_ecs_get_component(ecs, camera, WPE_COMP_CAMERA);
    return c && c->far_z > 0.0f ? c->far_z : 1000.0f;
}

/* What reflective meshes mirror this frame: the reflection image, or the sky's panorama or gradient, and the
 * sun's glint in the sky's sun color. */
static WPE_ReflectionUniforms wpe__reflection_environment(const WPE_SceneRenderSettings* settings,
                                                          const wpe__Sun* sun) {
    const WPE_SkySettings* sky = &settings->sky;
    WPE_ReflectionUniforms r = {
        .zenith = sky->zenith,
        .horizon = sky->horizon,
        .ground = sky->ground,
        .curve = sky->curve > 0.0f ? sky->curve : 1.0f,
        .sun = sun->present && settings->reflection.glint,
        .to_sun = wpe_vec3_scale(wpe_vec3_normalize(sun->direction), -1.0f),
        .sun_color = sky->sun_color,
    };
    if (settings->reflection.image) {
        r.image = settings->reflection.image;
        r.rotation = settings->reflection.rotation / 360.0f;
    } else if (sky->mode == WPE_SKY_PANORAMA && sky->panorama) {
        r.image = sky->panorama;
        r.rotation = sky->rotation / 360.0f;
    }
    return r;
}

WPE_Result wpe_scene_render(WPE_SceneRenderer* sr, WPE_Renderer* renderer, const WPE_Ecs* ecs,
                            WPE_Entity camera, const WPE_SceneRenderSettings* settings,
                            WPE_SceneRenderStats* out_stats) {
    if (!sr || !renderer || !ecs) return WPE_RESULT_ERROR_NULL_ARG;
    const WPE_SceneRenderSettings defaults = wpe_scene_render_settings_default();
    if (!settings) settings = &defaults;
    WPE_SceneRenderStats stats = {0};
    wpe_arena_reset(&sr->frame);
    sr->has_shadow = false;

    const WPE_Viewport viewport =
        wpe_renderer_viewport(renderer); /* (A split-screen view's, or all of it.) */
    const float aspect = (float)viewport.width / (float)viewport.height;
    WPE_Mat4 view, projection;
    if (!wpe_scene_camera_matrices(ecs, camera, aspect, &view, &projection)) {
        wpe_log_error("entity 0x%08x is not a valid camera (needs Transform and a valid Camera)", camera);
        return WPE_RESULT_ERROR_INVALID_ARG;
    }
    const WPE_Mat4 view_projection = wpe_mat4_mul(&projection, &view);
    const WPE_Transform* camera_transform = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    const WPE_Vec3 camera_position = wpe_vec3(
        camera_transform->world.m[3][0], camera_transform->world.m[3][1], camera_transform->world.m[3][2]);

    wpe__MeshInstance* instances = NULL;
    uint32_t instance_count = 0;
    WPE_Result result = wpe__gather_meshes(sr, ecs, settings, &instances, &instance_count);
    wpe__Sun sun = {0};
    WPE_ShaderLight* lights = NULL;
    uint32_t light_count = 0;
    if (result == WPE_RESULT_OK) result = wpe__gather_lights(sr, ecs, settings, &sun, &lights, &light_count);
    stats.lights = light_count;
    wpe__Blob* blobs = NULL;
    uint32_t blob_count = 0;
    if (result == WPE_RESULT_OK) result = wpe__gather_blobs(sr, ecs, camera_position, &blobs, &blob_count);
    if (settings->sun_tinted)
        sun.color = wpe_vec3(sun.color.x * settings->sun_tint.x, sun.color.y * settings->sun_tint.y,
                             sun.color.z * settings->sun_tint.z);
    WPE_FogParams fog = settings->fog;
    wpe_fog_set_camera(&fog, camera_position.y);
    const WPE_ReflectionUniforms environment = wpe__reflection_environment(settings, &sun);

    /* Sun shadow map. */
    WPE_Mat4 shadow_matrix = wpe_mat4_identity();
    if (result == WPE_RESULT_OK && sun.present && sun.cast_shadows && settings->shadows.enabled &&
        settings->shadows.map_size > 0 && settings->shadows.map_size <= WPE_RENDERER_MAX_DIMENSION) {
        WPE_Mat4 light_view_projection;
        if (wpe__fit_shadow(ecs, camera, aspect, sun.direction, &settings->shadows, &light_view_projection)) {
            result = wpe__render_shadow_map(sr, wpe_renderer_jobs(renderer), instances, instance_count,
                                            &light_view_projection, settings, &stats);
            /* NDC -> shadow-map (u, v, depth): v grows downward like framebuffer rows. */
            const WPE_Mat4 to_texture = {
                .m = {{0.5f, 0, 0, 0}, {0, -0.5f, 0, 0}, {0, 0, 0.5f, 0}, {0.5f, 0.5f, 0.5f, 1}}};
            shadow_matrix = wpe_mat4_mul(&to_texture, &light_view_projection);
        }
    }

    for (uint32_t i = 0; i < instance_count && result == WPE_RESULT_OK; ++i) {
        const wpe__MeshInstance* inst = &instances[i];
        const WPE_Model* model = inst->mesh->model;
        const WPE_Mesh* mesh_data = &model->meshes[inst->mesh->mesh];
        const WPE_Mat4 mvp = wpe_mat4_mul(&view_projection, &inst->world);
        WPE_Mat4 inverse_world, normal_matrix = wpe_mat4_identity();
        if (wpe_mat4_inverse(&inst->world, &inverse_world)) {
            for (int c = 0; c < 4; ++c) {
                for (int r = 0; r < 4; ++r)
                    normal_matrix.m[c][r] = inverse_world.m[r][c];
            }
        }
        /* A mirroring transform flips triangle winding, so the culled face must flip too. */
        const bool mirrored = inst->mirrored;
        const wpe__Frustum frustum = wpe__frustum_from_matrix(&mvp);
        const WPE_Mat4 model_view = wpe_mat4_mul(&view, &inst->world);

        WPE_MaterialUniforms uniforms = {
            .mvp = mvp,
            .world = inst->world,
            .normal_matrix = normal_matrix,
            .camera_position = camera_position,
            .ambient = settings->ambient,
            .has_sun = sun.present,
            .sun_direction = sun.direction,
            .sun_color = sun.color,
            .sun_shadow = sr->has_shadow && inst->mesh->receive_shadows ? &sr->shadow : NULL,
            .shadow_matrix = shadow_matrix,
            .fog = fog,
            .model = model,
            .unlit = inst->mesh->unlit,
            .double_sided = inst->mesh->double_sided,
            .overlay = inst->mesh->overlay,
            .transparency = inst->mesh->transparency,
            .clip_plane_count = inst->clip_count,
            .cap_color = inst->capped ? inst->mesh->cap_color : wpe_vec4(0, 0, 0, 0),
            .mirrored = inst->mirrored,
            .texture_filtering = settings->texture_filtering,
            .joint_palette = inst->palette,
            .joint_count = inst->palette ? inst->mesh->joint_count : 0,
            .reflection = inst->mesh->reflection,
            .environment = environment,
            .snow = inst->mesh->snow,
            .glow = inst->mesh->glow,
        };
        memcpy(uniforms.clip_planes, inst->clip_planes, sizeof uniforms.clip_planes);
        wpe__dissolve_uniforms(inst, &uniforms);
        wpe__coat_uniforms(inst, &uniforms);
        wpe__surface_uniforms(inst, &view_projection, &uniforms);
        wpe__hologram_uniforms(inst, &view, &view_projection, settings->wind.time, &uniforms);
        uniforms.light_count = wpe__select_lights(lights, light_count, inst->sphere_center,
                                                  inst->sphere_radius, uniforms.lights);
        uniforms.blob_shadow_count = wpe__select_blobs(ecs, blobs, blob_count, inst, uniforms.blob_shadows);

        for (uint32_t p = 0; p < mesh_data->primitive_count && result == WPE_RESULT_OK; ++p) {
            const WPE_MeshPrimitive* prim = &model->primitives[mesh_data->first_primitive + p];
            const WPE_Aabb bounds = wpe__padded(&prim->bounds, inst->cull_margin);
            if (settings->frustum_culling && !inst->palette && !wpe__aabb_visible(&frustum, &bounds)) {
                ++stats.primitives_culled;
                continue;
            }
            const WPE_Material* material = wpe__primitive_material(model, prim);

            WPE_RenderState state = wpe_render_state_default();
            state.cull = material->double_sided || inst->mesh->double_sided || inst->capped ? WPE_CULL_NONE
                         : mirrored                                                         ? WPE_CULL_FRONT
                                                                                            : WPE_CULL_BACK;
            state.depth_bias = inst->mesh->depth_bias;
            bool transparent = false;
            /* Made see-through by game code. */
            const bool faded = inst->mesh->transparency > 0.0f || inst->mesh->hologram > 0.0f;
            if (material->alpha_mode == WPE_ALPHA_BLEND || faded) {
                /* (Faded meshes follow the scene's dither; blended materials may opt out: smooth glass.) */
                if (settings->dither_transparency && (faded || !settings->smooth_materials)) {
                    state.blend = WPE_BLEND_ALPHA_DITHER;
                } else {
                    state.blend = WPE_BLEND_ALPHA;
                    /* A faded solid keeps writing depth, so its own far side stays hidden behind it. */
                    state.depth_write = material->alpha_mode != WPE_ALPHA_BLEND;
                    transparent = true;
                }
            }

            const WPE_Vec3 center = wpe_vec3_scale(wpe_vec3_add(prim->bounds.min, prim->bounds.max), 0.5f);
            const uint32_t depth_key = wpe__depth_key(-wpe_mat4_transform_point(&model_view, center).z);
            const uint64_t sort_key = transparent
                                          ? (UINT64_C(1) << 63) | ((uint64_t)(UINT32_MAX - depth_key) << 30)
                                          : (uint64_t)depth_key << 30;

            uniforms.material = material;
            uniforms.shininess = wpe_material_shininess(wpe__material_gloss(material));
            WPE_DrawDesc draw = {
                .program = wpe_shader_material(),
                .uniforms = &uniforms,
                .uniforms_size = sizeof uniforms,
                .vertices = &model->vertices[prim->vertex_offset],
                .vertex_stride = sizeof(WPE_MeshVertex),
                .vertex_count = prim->vertex_count,
                .indices = &model->indices[prim->index_offset],
                .index_count = prim->index_count,
                .state = state,
                .sort_key = sort_key,
                .subdivision_levels = settings->subdivision_levels,
                .subdivision_edge_pixels = settings->subdivision_edge_pixels,
                .vertex_snap = settings->vertex_snap,
                .affine_textures = settings->affine_textures,
                .post_layer = inst->mesh->post_layer,
            };
            if (inst->nearest_only && transparent && state.depth_write) {
                /* Its depth first (equal keys keep their order), a hair farther away, so its nearest surface
                 * passes the LESS test after and its far side and insides don't. With the same program: the
                 * same pixels to the bit. */
                draw.state.depth_only = true;
                draw.state.blend = WPE_BLEND_OPAQUE;
                draw.state.depth_bias = state.depth_bias - 0.5f;
                result = wpe_renderer_submit(renderer, &draw);
                draw.state = state;
            }
            if (result == WPE_RESULT_OK) result = wpe_renderer_submit(renderer, &draw);
            if (result == WPE_RESULT_OK) ++stats.primitives_submitted;
        }
    }
    if (result == WPE_RESULT_OK)
        result = wpe__render_sky(renderer, &settings->sky, &view_projection, sun.present, sun.direction, &fog,
                                 wpe__sky_distance(ecs, camera), camera_position);
    if (result == WPE_RESULT_OK && (wpe_ecs_component_count(ecs, WPE_COMP_BILLBOARD) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_PARTICLES) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_TRAIL) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_MARKS) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_LIGHTNING) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_FLAME) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_ROPE) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_CLOTH) > 0 ||
                                    wpe_ecs_component_count(ecs, WPE_COMP_SLASH) > 0)) {
        wpe__BillboardPass pass = {.view = &view,
                                   .view_projection = &view_projection,
                                   .camera_position = camera_position,
                                   .settings = settings,
                                   .fog = &fog,
                                   .sun = &sun,
                                   .lights = lights,
                                   .light_count = light_count,
                                   .shadow_matrix = &shadow_matrix};
        if (wpe__camera_rigid_world(camera_transform, &pass.camera_world)) {
            result = wpe__render_marks(sr, renderer, ecs, &pass);
            if (result == WPE_RESULT_OK) result = wpe__render_billboards(sr, renderer, ecs, &pass, &stats);
            if (result == WPE_RESULT_OK) result = wpe__render_particles(sr, renderer, ecs, &pass, &stats);
            if (result == WPE_RESULT_OK) result = wpe__render_trails(sr, renderer, ecs, &pass, &stats);
            if (result == WPE_RESULT_OK) result = wpe__render_ropes(sr, renderer, ecs, &pass);
            if (result == WPE_RESULT_OK) result = wpe__render_cloths(sr, renderer, ecs, &pass);
            if (result == WPE_RESULT_OK) result = wpe__render_slashes(sr, renderer, ecs, &pass);
            if (result == WPE_RESULT_OK) result = wpe__render_lightning(sr, renderer, ecs, &pass);
            if (result == WPE_RESULT_OK) result = wpe__render_flames(sr, renderer, ecs, &pass);
        }
    }
    if (out_stats) *out_stats = stats;
    return result;
}
