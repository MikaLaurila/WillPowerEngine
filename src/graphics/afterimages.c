#define WPE_LOG_MODULE "graphics"
#include <math.h>
#include <string.h>

#include "core/alloc.h"
#include "core/log.h"
#include "graphics/graphics.h"
#include "graphics/mesh_internal.h"
#include "scene/scene.h"

WPE_Afterimages wpe_afterimages_default(void) {
    return (WPE_Afterimages){.emitting = true,
                             .interval = 0.05f,
                             .spacing = 0.1f,
                             .lifetime = 0.3f,
                             .color = wpe_vec4(0.4f, 0.85f, 1.0f, 0.65f),
                             .transparency = 0.35f,
                             .max_images = 16,
                             .visible = true};
}

/* ---- Images ----------------------------------------------------------------------------------------- */

static void wpe__free_image(WPE_AssetManager* assets, WPE_Afterimage* image) {
    for (uint32_t i = 0; i < image->mesh_count; ++i)
        wpe_asset_release(assets, image->meshes[i].look.model_asset);
    wpe_free(image->meshes);
    *image = (WPE_Afterimage){0};
}

/* Drops the `n` oldest images. */
static void wpe__drop_images(WPE_Afterimages* a, uint32_t n) {
    n = n < a->count ? n : a->count;
    if (n == 0) return;
    for (uint32_t i = 0; i < n; ++i)
        wpe__free_image(a->assets, &a->images[i]);
    a->count -= n;
    memmove(a->images, &a->images[n], a->count * sizeof a->images[0]);
}

/* The entity after `entity` in the subtree of `root`, parents first; WPE_ENTITY_NULL after the last. */
static WPE_Entity wpe__next_in_subtree(const WPE_Ecs* ecs, WPE_Entity root, WPE_Entity entity) {
    const WPE_Hierarchy* node = wpe_ecs_get_component(ecs, entity, WPE_COMP_HIERARCHY);
    if (node && node->first_child != WPE_ENTITY_NULL) return node->first_child;
    while (node && entity != root) {
        if (node->next_sibling != WPE_ENTITY_NULL) return node->next_sibling;
        entity = node->parent;
        node = wpe_ecs_get_component(ecs, entity, WPE_COMP_HIERARCHY);
    }
    return WPE_ENTITY_NULL;
}

/* The mesh renderer of `entity` if an image shows it, else NULL. */
static const WPE_MeshRenderer* wpe__imaged_mesh(const WPE_Ecs* ecs, WPE_Entity entity) {
    const WPE_MeshRenderer* mesh = wpe_ecs_get_component(ecs, entity, WPE_COMP_MESH);
    const bool drawn = mesh && mesh->visible && mesh->model && mesh->mesh < mesh->model->mesh_count &&
                       mesh->transparency < 1.0f && mesh->dissolve < 1.0f;
    return drawn ? mesh : NULL;
}

static void wpe__shift(WPE_Mat4* m, WPE_Vec3 offset) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 3; ++r)
            m->m[c][r] += offset.v[r] * m->m[c][3];
    }
}

/* Leaves an image of everything drawn under `root` as it is posed now. One block holds the meshes and, behind
 * them, their palettes. */
static WPE_Result wpe__leave_image(const WPE_Ecs* ecs, WPE_Entity root, WPE_Afterimages* a) {
    uint32_t meshes = 0;
    size_t matrices = 0;
    for (WPE_Entity e = root; e != WPE_ENTITY_NULL; e = wpe__next_in_subtree(ecs, root, e)) {
        const WPE_MeshRenderer* mesh = wpe__imaged_mesh(ecs, e);
        if (!mesh) continue;
        ++meshes;
        if (wpe__mesh_skinned(mesh)) matrices += wpe__palette_size(mesh);
    }
    if (meshes == 0) return WPE_RESULT_OK;

    static_assert(alignof(WPE_AfterimageMesh) >= alignof(WPE_Mat4), "the palettes lie behind the meshes");
    WPE_AfterimageMesh* block = wpe_alloc(meshes * sizeof *block + matrices * sizeof(WPE_Mat4));
    if (!block) {
        wpe_log_error("out of memory for an afterimage of entity 0x%08x", root);
        return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    }
    WPE_Mat4* palettes = (WPE_Mat4*)(void*)(block + meshes);
    uint32_t n = 0;
    for (WPE_Entity e = root; e != WPE_ENTITY_NULL; e = wpe__next_in_subtree(ecs, root, e)) {
        const WPE_MeshRenderer* mesh = wpe__imaged_mesh(ecs, e);
        if (!mesh) continue;
        WPE_AfterimageMesh* copy = &block[n++];
        *copy = (WPE_AfterimageMesh){.look = *mesh, .world = wpe_mat4_identity()};
        wpe_asset_retain(a->assets, mesh->model_asset);
        /* The shape and texture only: a flat, tinted ghost.
         * NOTE(limitation): cuts, dissolves, coats, holograms, wind and waves are not in the image. */
        WPE_MeshRenderer* look = &copy->look;
        look->joints = NULL;
        look->joint_count = 0;
        look->unlit = true;
        look->cast_shadows = look->receive_shadows = false;
        look->dissolve = look->coat = look->hologram = look->wind = look->bend = look->snow =
            look->reflection = 0.0f;
        look->cap_color = wpe_vec4(0, 0, 0, 0);
        memset(look->clip_normal, 0, sizeof look->clip_normal);
        if (wpe__mesh_skinned(mesh)) {
            const uint32_t joints = wpe__palette_size(mesh);
            wpe__fill_palette(ecs, mesh, palettes);
            for (uint32_t j = 0; j < joints; ++j)
                wpe__shift(&palettes[j], a->offset);
            copy->palette = palettes;
            look->joint_count = joints;
            palettes += joints;
        } else {
            const WPE_Transform* t = wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM);
            if (t) copy->world = t->world;
            wpe__shift(&copy->world, a->offset);
        }
    }
    a->images[a->count++] = (WPE_Afterimage){.meshes = block, .mesh_count = meshes};
    return WPE_RESULT_OK;
}

/* ---- Hooks (registered in components.c) ------------------------------------------------------------- */

void wpe__afterimages_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    (void)entity;
    WPE_Afterimages* a = component;
    a->assets = user_data;
    a->count = 0; /* A copy of another component shares nothing. */
    a->wait = 0.0f;
    a->started = a->leave = false;
}

void wpe__afterimages_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    (void)entity;
    (void)user_data;
    WPE_Afterimages* a = component;
    wpe__drop_images(a, a->count);
}

/* ---- Update ----------------------------------------------------------------------------------------- */

WPE_Result wpe_afterimages_update(WPE_Ecs* ecs, float dt) {
    if (!ecs || !(dt >= 0.0f)) return WPE_RESULT_OK;
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_AFTERIMAGES)});
    while (wpe_ecs_iter_next(&it)) {
        WPE_Afterimages* a = wpe_ecs_iter_get(&it, WPE_COMP_AFTERIMAGES);
        uint32_t gone = 0;
        for (uint32_t i = 0; i < a->count; ++i) {
            a->images[i].age += dt;
            if (a->images[i].age >= a->lifetime) gone = i + 1; /* (The oldest are first.) */
        }
        wpe__drop_images(a, gone);

        const WPE_Transform* t = wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM);
        const WPE_Vec3 at =
            t ? wpe_vec3(t->world.m[3][0], t->world.m[3][1], t->world.m[3][2]) : wpe_vec3(0, 0, 0);
        bool leave = a->leave;
        a->leave = false;
        if (a->emitting) {
            a->wait -= dt;
            if (!a->started || (a->wait <= 1e-5f && wpe_vec3_length(wpe_vec3_sub(at, a->last)) >= a->spacing))
                leave = true;
        } else {
            a->started = false; /* The next run leaves one at once. */
        }
        if (!leave) continue;
        const uint32_t most = a->max_images < 1                     ? 1
                              : a->max_images > WPE_AFTERIMAGES_MAX ? WPE_AFTERIMAGES_MAX
                                                                    : a->max_images;
        if (a->count >= most) wpe__drop_images(a, a->count - most + 1);
        const WPE_Result left = wpe__leave_image(ecs, it.entity, a);
        if (left != WPE_RESULT_OK) result = left;
        /* On the beat while frames keep up with it; never a burst to catch up. */
        a->wait = a->started && a->wait > -a->interval ? a->wait + a->interval : a->interval;
        a->last = at;
        a->started = a->emitting;
    }
    return result;
}

void wpe_afterimages_leave(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_Afterimages* a = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_AFTERIMAGES) : NULL;
    if (a) a->leave = true;
}

void wpe_afterimages_clear(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_Afterimages* a = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_AFTERIMAGES) : NULL;
    if (!a) return;
    wpe__drop_images(a, a->count);
    a->leave = false;
}
