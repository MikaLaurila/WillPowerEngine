/*
 * Luau bindings: the read-only global `wpe` library and `print`.
 *
 * Every binding follows the error-safety rule in script_internal.h: validate (may raise) first,
 * then act on the engine, then push results; never hold an owned engine allocation across a call
 * that can raise.
 */
#define WPE_LOG_MODULE "script"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/alloc.h"
#include "core/json.h"
#include "core/log.h"
#include "graphics/anim_states.h"
#include "graphics/animation.h"
#include "graphics/env_zone.h"
#include "graphics/graphics.h"
#include "graphics/scene_render.h"
#include "platform/platform.h"
#include "scene/scene.h"
#include "script/script_internal.h"
#include "vfs/vfs.h"

/* ---- Argument helpers ------------------------------------------------------------------------------- */

static WPE_Entity wpe__check_handle(lua_State* L, int index) {
    const double value = luaL_checknumber(L, index);
    if (!(value >= 0.0 && value <= (double)UINT32_MAX && value == floor(value))) {
        luaL_errorL(L, "argument #%d is not an entity handle", index);
    }
    return (WPE_Entity)value;
}

/* Checks that the argument is a live entity; raises otherwise. */
static WPE_Entity wpe__check_entity(lua_State* L, int index) {
    const WPE_Entity entity = wpe__check_handle(L, index);
    if (!wpe_ecs_is_alive(wpe__script_host_from(L)->ecs, entity)) {
        luaL_errorL(L, "argument #%d: entity 0x%08x is not alive", index, entity);
    }
    return entity;
}

static WPE_Vec3 wpe__check_vec3(lua_State* L, int index) {
    const float* v = luaL_checkvector(L, index);
    return wpe_vec3(v[0], v[1], v[2]);
}

static void wpe__push_vec3(lua_State* L, WPE_Vec3 v) {
    lua_pushvector(L, v.x, v.y, v.z);
}

/* Raises if a structural change is attempted from inside on_destroy. */
static WPE_ScriptHost* wpe__check_unrestricted(lua_State* L, const char* function) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    if (host->restricted_depth > 0 || host->shutting_down)
        luaL_errorL(L, "wpe.%s is not allowed in on_destroy", function);
    return host;
}

/* Transform of an entity, adding an identity transform if missing (structural; checked by caller). */
static WPE_Transform* wpe__transform(lua_State* L, WPE_ScriptHost* host, WPE_Entity entity) {
    WPE_Transform* t = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_TRANSFORM);
    if (!t) luaL_errorL(L, "entity 0x%08x has no Transform", entity);
    return t;
}

static void wpe__raise_result(lua_State* L, const char* function, WPE_Result result) {
    if (result != WPE_RESULT_OK) luaL_errorL(L, "wpe.%s failed: %s", function, wpe_result_to_string(result));
}

/* ---- Logging ---------------------------------------------------------------------------------------- */

static int wpe__api_log(lua_State* L) {
    char message[1024];
    size_t used = 0;
    message[0] = '\0';
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        size_t length = 0;
        const char* text = luaL_tolstring(L, i, &length); /* pushes */
        const int written =
            snprintf(message + used, sizeof message - used, "%s%.*s", i > 1 ? " " : "", (int)length, text);
        lua_pop(L, 1);
        if (written < 0) break;
        used = (size_t)written >= sizeof message - used ? sizeof message - 1 : used + (size_t)written;
    }
    lua_Debug ar;
    const bool located = lua_getinfo(L, 1, "sl", &ar) != 0;
    wpe_log_write(WPE_LOG_LEVEL_INFO, "script", located ? ar.short_src : "?", located ? ar.currentline : 0,
                  "%s", message);
    return 0;
}

/* ---- Entities and hierarchy ------------------------------------------------------------------------ */

static int wpe__api_spawn(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "spawn");
    const char* name = luaL_optstring(L, 1, NULL);
    const WPE_Entity entity = wpe_ecs_spawn(host->ecs);
    if (entity == WPE_ENTITY_NULL) luaL_errorL(L, "wpe.spawn failed: entity limit reached");
    const WPE_Transform t = wpe_transform_identity();
    WPE_Result result = wpe_ecs_add_component(host->ecs, entity, WPE_COMP_TRANSFORM, &t, NULL);
    if (result == WPE_RESULT_OK && name) result = wpe_scene_set_name(host->ecs, entity, name);
    if (result != WPE_RESULT_OK) {
        wpe_ecs_despawn(host->ecs, entity);
        wpe__raise_result(L, "spawn", result);
    }
    lua_pushnumber(L, (double)entity);
    return 1;
}

static int wpe__api_destroy(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Entity entity = wpe__check_handle(L, 1);
    if (wpe_ecs_is_alive(host->ecs, entity))
        wpe__raise_result(L, "destroy", wpe__script_queue_destroy(host, entity));
    return 0;
}

static int wpe__api_is_alive(lua_State* L) {
    const WPE_Entity entity = wpe__check_handle(L, 1);
    lua_pushboolean(L, wpe_ecs_is_alive(wpe__script_host_from(L)->ecs, entity));
    return 1;
}

static int wpe__api_get_name(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const char* name = wpe_scene_get_name(wpe__script_host_from(L)->ecs, entity);
    if (name) {
        lua_pushstring(L, name);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

static int wpe__api_set_name(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const char* name = luaL_checkstring(L, 2);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    if (!wpe_ecs_has_component(host->ecs, entity, WPE_COMP_NAME)) wpe__check_unrestricted(L, "set_name");
    wpe__raise_result(L, "set_name", wpe_scene_set_name(host->ecs, entity, name));
    return 0;
}

/* Name lookup scans every name: meant for on_start (keep the handle), not for every frame. */
static int wpe__api_find(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    WPE_EcsPoolView view;
    if (wpe_ecs_pool_view(wpe__script_host_from(L)->ecs, WPE_COMP_NAME, &view) == WPE_RESULT_OK) {
        for (uint32_t i = 0; i < view.count; ++i) {
            const WPE_Name* n = (const WPE_Name*)((const unsigned char*)view.data + (size_t)i * view.stride);
            if (strcmp(n->value, name) == 0) {
                lua_pushnumber(L, (double)view.entities[i]);
                return 1;
            }
        }
    }
    lua_pushnil(L);
    return 1;
}

static int wpe__api_find_all(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    lua_newtable(L);
    WPE_EcsPoolView view;
    if (wpe_ecs_pool_view(wpe__script_host_from(L)->ecs, WPE_COMP_NAME, &view) == WPE_RESULT_OK) {
        int count = 0;
        for (uint32_t i = 0; i < view.count; ++i) {
            const WPE_Name* n = (const WPE_Name*)((const unsigned char*)view.data + (size_t)i * view.stride);
            if (strcmp(n->value, name) == 0) {
                lua_pushnumber(L, (double)view.entities[i]);
                lua_rawseti(L, -2, ++count);
            }
        }
    }
    return 1;
}

static int wpe__api_get_parent(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Entity parent = wpe_scene_get_parent(wpe__script_host_from(L)->ecs, entity);
    if (parent == WPE_ENTITY_NULL) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, (double)parent);
    }
    return 1;
}

static int wpe__api_set_parent(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "set_parent");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Entity parent = lua_isnoneornil(L, 2) ? WPE_ENTITY_NULL : wpe__check_entity(L, 2);
    const bool keep_world = lua_isnoneornil(L, 3) ? true : luaL_checkboolean(L, 3);
    wpe__raise_result(L, "set_parent", wpe_scene_set_parent(host->ecs, entity, parent, keep_world));
    return 0;
}

/* Places among siblings are 1-based in Luau. */
static int wpe__api_get_sibling_index(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    lua_pushnumber(L, (double)wpe_scene_sibling_index(wpe__script_host_from(L)->ecs, entity) + 1.0);
    return 1;
}

static int wpe__api_set_sibling_index(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "set_sibling_index");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double index = luaL_checknumber(L, 2);
    luaL_argcheck(L, index >= 1.0 && index == floor(index), 2, "a whole number from 1");
    if (wpe_scene_get_parent(host->ecs, entity) == WPE_ENTITY_NULL)
        luaL_error(L, "set_sibling_index: the entity is a root (only children can change places)");
    const uint32_t place = index > (double)UINT32_MAX ? UINT32_MAX : (uint32_t)(index - 1.0);
    wpe__raise_result(L, "set_sibling_index", wpe_scene_set_sibling_index(host->ecs, entity, place));
    return 0;
}

static int wpe__api_children(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Ecs* ecs = wpe__script_host_from(L)->ecs;
    lua_newtable(L);
    const WPE_Hierarchy* node = wpe_ecs_get_component(ecs, entity, WPE_COMP_HIERARCHY);
    int index = 1;
    for (WPE_Entity child = node ? node->first_child : WPE_ENTITY_NULL; child != WPE_ENTITY_NULL;) {
        lua_pushnumber(L, (double)child);
        lua_rawseti(L, -2, index++);
        const WPE_Hierarchy* child_node = wpe_ecs_get_component(ecs, child, WPE_COMP_HIERARCHY);
        child = child_node ? child_node->next_sibling : WPE_ENTITY_NULL;
    }
    return 1;
}

static int wpe__api_instantiate(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "instantiate");
    const char* name = luaL_checkstring(L, 1);
    const bool has_position = !lua_isnoneornil(L, 2);
    const WPE_Vec3 position = has_position ? wpe__check_vec3(L, 2) : wpe_vec3(0, 0, 0);
    WPE_Entity root = WPE_ENTITY_NULL;
    if (host->app.instantiate) {
        /* Prefab files belong to the application; anything else is a model. */
        const WPE_Result result = host->app.instantiate(host->app.user_data, name, &root);
        if (result != WPE_RESULT_ERROR_NOT_FOUND) {
            wpe__raise_result(L, "instantiate", result);
            WPE_Transform* t = wpe_ecs_get_component(host->ecs, root, WPE_COMP_TRANSFORM);
            if (!t) {
                /* A prefab root written without "transform" still gets placed (and moved by scripts). */
                const WPE_Transform identity = wpe_transform_identity();
                wpe__raise_result(
                    L, "instantiate",
                    wpe_ecs_add_component(host->ecs, root, WPE_COMP_TRANSFORM, &identity, NULL));
                t = wpe_ecs_get_component(host->ecs, root, WPE_COMP_TRANSFORM);
            }
            if (has_position && t) t->position = position;
            /* Its bodies exist at once, as with wpe.add_rigidbody: its script's first on_fixed_update may
             * come before the next physics step (a frame without one in between). */
            if (host->physics) wpe__raise_result(L, "instantiate", wpe_physics_create_bodies(host->physics));
            lua_pushnumber(L, (double)root);
            return 1;
        }
    }
    const WPE_AssetHandle model = wpe__script_find_prefab(host, name);
    if (model == WPE_ASSET_NONE) luaL_errorL(L, "wpe.instantiate: unknown prefab '%s'", name);
    const WPE_InstantiateOptions options = {
        .animation = wpe_asset_model(host->assets, model)->animation_count ? 0 : WPE_MODEL_NONE,
        .play = true};
    wpe__raise_result(L, "instantiate",
                      wpe_model_instantiate(host->ecs, host->assets, model, &options, &root));
    WPE_Transform* t = wpe_ecs_get_component(host->ecs, root, WPE_COMP_TRANSFORM);
    if (has_position) t->position = position;
    lua_pushnumber(L, (double)root);
    return 1;
}

static int wpe__api_attach_script(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "attach_script");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const char* path = luaL_checkstring(L, 2);
    lua_pushboolean(L, wpe_script_attach(host, entity, path) == WPE_RESULT_OK);
    return 1;
}

/* ---- Transform ------------------------------------------------------------------------------------- */

static int wpe__api_get_position(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    wpe__push_vec3(L, wpe__transform(L, wpe__script_host_from(L), entity)->position);
    return 1;
}

static int wpe__api_set_position(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Vec3 position = wpe__check_vec3(L, 2);
    wpe__transform(L, wpe__script_host_from(L), entity)->position = position;
    return 0;
}

static int wpe__api_get_rotation(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    wpe__push_vec3(L, wpe_quat_to_euler_xyz(wpe__transform(L, wpe__script_host_from(L), entity)->rotation));
    return 1;
}

static int wpe__api_set_rotation(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Vec3 euler = wpe__check_vec3(L, 2);
    wpe__transform(L, wpe__script_host_from(L), entity)->rotation = wpe_quat_from_euler_xyz(euler);
    return 0;
}

static int wpe__api_rotate(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Vec3 axis = wpe__check_vec3(L, 2);
    const float angle = (float)luaL_checknumber(L, 3);
    WPE_Transform* t = wpe__transform(L, wpe__script_host_from(L), entity);
    t->rotation = wpe_quat_normalize(wpe_quat_mul(wpe_quat_from_axis_angle(axis, angle), t->rotation));
    return 0;
}

static int wpe__api_get_scale(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    wpe__push_vec3(L, wpe__transform(L, wpe__script_host_from(L), entity)->scale);
    return 1;
}

static int wpe__api_set_scale(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Vec3 scale;
    if (lua_isnumber(L, 2)) {
        const float s = (float)lua_tonumber(L, 2);
        scale = wpe_vec3(s, s, s);
    } else {
        scale = wpe__check_vec3(L, 2);
    }
    wpe__transform(L, wpe__script_host_from(L), entity)->scale = scale;
    return 0;
}

static int wpe__api_get_world_position(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Mat4 world;
    wpe_scene_compute_world_matrix(wpe__script_host_from(L)->ecs, entity, &world);
    wpe__push_vec3(L, wpe_vec3(world.m[3][0], world.m[3][1], world.m[3][2]));
    return 1;
}

static int wpe__api_forward(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Mat4 world;
    wpe_scene_compute_world_matrix(wpe__script_host_from(L)->ecs, entity, &world);
    wpe__push_vec3(L, wpe_vec3_normalize(wpe_mat4_transform_dir(&world, wpe_vec3(0, 0, -1))));
    return 1;
}

static int wpe__api_look_at(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Vec3 target = wpe__check_vec3(L, 2);
    const WPE_Vec3 up = lua_isnoneornil(L, 3) ? wpe_vec3(0, 1, 0) : wpe__check_vec3(L, 3);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    WPE_Transform* t = wpe__transform(L, host, entity);

    WPE_Mat4 world;
    wpe_scene_compute_world_matrix(host->ecs, entity, &world);
    const WPE_Vec3 eye = wpe_vec3(world.m[3][0], world.m[3][1], world.m[3][2]);
    if (wpe_vec3_length_sq(wpe_vec3_sub(target, eye)) < 1e-12f)
        return 0; /* Already there: keep the rotation. */
    const WPE_Mat4 view = wpe_mat4_look_at(eye, target, up);
    WPE_Mat4 desired;
    WPE_Vec3 p, s;
    WPE_Quat world_rotation;
    if (!wpe_mat4_inverse(&view, &desired) || !wpe_mat4_decompose(&desired, &p, &world_rotation, &s))
        return 0;

    /* Express the world rotation relative to the parent's world rotation. */
    WPE_Quat parent_rotation = wpe_quat_identity();
    const WPE_Entity parent = wpe_scene_get_parent(host->ecs, entity);
    WPE_Mat4 parent_world;
    if (parent != WPE_ENTITY_NULL && wpe_scene_compute_world_matrix(host->ecs, parent, &parent_world)) {
        WPE_Vec3 pp, ps;
        if (!wpe_mat4_decompose(&parent_world, &pp, &parent_rotation, &ps))
            parent_rotation = wpe_quat_identity();
    }
    const WPE_Quat inverse_parent = {
        .x = -parent_rotation.x, .y = -parent_rotation.y, .z = -parent_rotation.z, .w = parent_rotation.w};
    t->rotation = wpe_quat_normalize(wpe_quat_mul(inverse_parent, world_rotation));
    return 0;
}

/* ---- Lights ---------------------------------------------------------------------------------------- */

static float wpe__field_number(lua_State* L, int table, const char* key, float fallback) {
    lua_getfield(L, table, key);
    const float value = lua_isnil(L, -1) ? fallback : (float)luaL_checknumber(L, -1);
    lua_pop(L, 1);
    return value;
}

/* Reads a light description table (missing fields keep `base` values). Raises on bad field types. */
static WPE_Light wpe__check_light(lua_State* L, int table, WPE_Light base) {
    luaL_checktype(L, table, LUA_TTABLE);
    const float type = wpe__field_number(L, table, "type", (float)base.type);
    if (!(type == WPE_LIGHT_DIRECTIONAL || type == WPE_LIGHT_POINT || type == WPE_LIGHT_SPOT)) {
        luaL_errorL(L, "light type must be wpe.LIGHT_DIRECTIONAL, wpe.LIGHT_POINT or wpe.LIGHT_SPOT");
    }
    base.type = (WPE_LightType)type;
    lua_getfield(L, table, "color");
    if (!lua_isnil(L, -1)) base.color = wpe__check_vec3(L, -1);
    lua_pop(L, 1);
    base.intensity = wpe__field_number(L, table, "intensity", base.intensity);
    base.range = wpe__field_number(L, table, "range", base.range);
    base.inner_cone = wpe__field_number(L, table, "inner_cone", base.inner_cone);
    base.outer_cone = wpe__field_number(L, table, "outer_cone", base.outer_cone);
    lua_getfield(L, table, "shadows");
    if (!lua_isnil(L, -1)) base.cast_shadows = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return base;
}

static int wpe__api_set_light(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    WPE_Light* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_LIGHT);
    const WPE_Light light = wpe__check_light(L, 2, existing ? *existing : wpe_light_default(WPE_LIGHT_POINT));
    existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_LIGHT); /* Re-fetch after raising calls. */
    if (existing) {
        *existing = light;
    } else {
        wpe__check_unrestricted(L, "set_light");
        wpe__raise_result(L, "set_light",
                          wpe_ecs_add_component(host->ecs, entity, WPE_COMP_LIGHT, &light, NULL));
    }
    return 0;
}

static int wpe__api_get_light(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Light* found = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_LIGHT);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Light light = *found; /* Copy before pushing: pushes may run the GC but not move ECS data. */
    lua_createtable(L, 0, 7);
    lua_pushnumber(L, light.type);
    lua_setfield(L, -2, "type");
    wpe__push_vec3(L, light.color);
    lua_setfield(L, -2, "color");
    lua_pushnumber(L, light.intensity);
    lua_setfield(L, -2, "intensity");
    lua_pushnumber(L, light.range);
    lua_setfield(L, -2, "range");
    lua_pushnumber(L, light.inner_cone);
    lua_setfield(L, -2, "inner_cone");
    lua_pushnumber(L, light.outer_cone);
    lua_setfield(L, -2, "outer_cone");
    lua_pushboolean(L, light.cast_shadows);
    lua_setfield(L, -2, "shadows");
    return 1;
}

static int wpe__api_remove_light(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_light");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_LIGHT)) {
        wpe__raise_result(L, "remove_light", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_LIGHT));
    }
    return 0;
}

/* ---- Rendering and animation ----------------------------------------------------------------------- */

#define WPE__TREE_MESHES 256

/* The mesh renderers of an entity and all entities below it (instantiated models are trees), the entity's own
 * first; at most WPE__TREE_MESHES. Valid until the world's structure changes. */
static uint32_t wpe__tree_meshes(WPE_Ecs* ecs, WPE_Entity entity, WPE_MeshRenderer* out[WPE__TREE_MESHES]) {
    WPE_Entity stack[WPE__TREE_MESHES];
    uint32_t top = 0, count = 0;
    stack[top++] = entity;
    while (top > 0 && count < WPE__TREE_MESHES) {
        const WPE_Entity e = stack[--top];
        WPE_MeshRenderer* mesh = wpe_ecs_get_component(ecs, e, WPE_COMP_MESH);
        if (mesh) out[count++] = mesh;
        const WPE_Hierarchy* node = wpe_ecs_get_component(ecs, e, WPE_COMP_HIERARCHY);
        for (WPE_Entity c = node ? node->first_child : WPE_ENTITY_NULL;
             c != WPE_ENTITY_NULL && top < WPE__TREE_MESHES;) {
            stack[top++] = c;
            const WPE_Hierarchy* child = wpe_ecs_get_component(ecs, c, WPE_COMP_HIERARCHY);
            c = child ? child->next_sibling : WPE_ENTITY_NULL;
        }
    }
    return count;
}

static int wpe__api_set_visible(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const bool visible = luaL_checkboolean(L, 2);
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->visible = visible;
    return 0;
}

static int wpe__api_set_unlit(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const bool unlit = luaL_checkboolean(L, 2);
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->unlit = unlit;
    return 0;
}

/* An optional boolean field of the table at `index`: -1 when absent, else 0 or 1. */
static int wpe__opt_bool_field(lua_State* L, int index, const char* function, const char* name) {
    lua_getfield(L, index, name);
    int value = -1;
    if (!lua_isnil(L, -1)) {
        if (!lua_isboolean(L, -1)) luaL_errorL(L, "wpe.%s: `%s` must be a boolean", function, name);
        value = lua_toboolean(L, -1) ? 1 : 0;
    }
    lua_pop(L, 1);
    return value;
}

/* wpe.set_shadows(entity, {cast, receive}): every mesh in the subtree; fields left out stay as they are. */
static int wpe__api_set_shadows(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const int cast = wpe__opt_bool_field(L, 2, "set_shadows", "cast");
    const int receive = wpe__opt_bool_field(L, 2, "set_shadows", "receive");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i) {
        if (cast >= 0) meshes[i]->cast_shadows = cast == 1;
        if (receive >= 0) meshes[i]->receive_shadows = receive == 1;
    }
    return 0;
}

static WPE_Color wpe__opt_color(lua_State* L, int index); /* With the 2D drawing, below. */

/* wpe.set_overlay(entity, [color]): every mesh in the subtree; the color's alpha is the amount, nil clears.
 */
static int wpe__api_set_overlay(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Vec4 overlay =
        lua_isnoneornil(L, 2) ? wpe_vec4(0, 0, 0, 0) : wpe_color_to_vec4(wpe__opt_color(L, 2));
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->overlay = overlay;
    return 0;
}

/* Applies up to WPE_MAX_CLIP_PLANES planes (world-space points and normals, the first `count`) and a cap to
 * every mesh in the entity's subtree, kept in the entity's space so they move with it. */
static void wpe__apply_clip_planes(lua_State* L, const char* name, WPE_Entity entity, const WPE_Vec3* points,
                                   const WPE_Vec3* normals, uint32_t count, WPE_Vec4 cap) {
    WPE_Ecs* ecs = wpe__script_host_from(L)->ecs;
    WPE_Vec3 local_points[WPE_MAX_CLIP_PLANES] = {0}, local_normals[WPE_MAX_CLIP_PLANES] = {0};
    if (count > 0) {
        /* Into the entity's space: points by the inverse, normals by the transpose (n . Mx = M^T n . x). */
        WPE_Mat4 world, inverse;
        wpe_scene_compute_world_matrix(ecs, entity, &world);
        if (!wpe_mat4_inverse(&world, &inverse)) luaL_errorL(L, "wpe.%s: the entity has a zero scale", name);
        for (uint32_t p = 0; p < count; ++p) {
            local_points[p] = wpe_mat4_transform_point(&inverse, points[p]);
            const WPE_Vec3 n = normals[p];
            for (int i = 0; i < 3; ++i)
                local_normals[p].v[i] = world.m[i][0] * n.x + world.m[i][1] * n.y + world.m[i][2] * n.z;
        }
    }
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t mesh_count = wpe__tree_meshes(ecs, entity, meshes);
    for (uint32_t i = 0; i < mesh_count; ++i) {
        meshes[i]->clip_space = entity;
        memcpy(meshes[i]->clip_point, local_points, sizeof local_points);
        memcpy(meshes[i]->clip_normal, local_normals, sizeof local_normals);
        meshes[i]->cap_color = count > 0 ? cap : wpe_vec4(0, 0, 0, 0);
    }
}

/* wpe.set_clip_plane(entity, [point, normal, [cap_color]]): every mesh in the subtree is drawn only on the
 * side `normal` points to of the plane through `point` (both in world space now), kept in the entity's space
 * so it moves with the entity. nil (or no point) clears it (and any other planes). */
static int wpe__api_set_clip_plane(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Vec3 point = wpe_vec3(0, 0, 0), normal = wpe_vec3(0, 0, 0);
    WPE_Vec4 cap = wpe_vec4(0, 0, 0, 0);
    uint32_t count = 0;
    if (!lua_isnoneornil(L, 2)) {
        point = wpe__check_vec3(L, 2);
        normal = wpe__check_vec3(L, 3);
        if (!(wpe_vec3_length_sq(normal) > 1e-12f))
            luaL_errorL(L, "wpe.set_clip_plane: the normal must not be zero");
        if (!lua_isnoneornil(L, 4)) cap = wpe_color_to_vec4(wpe__opt_color(L, 4));
        count = 1;
    }
    wpe__apply_clip_planes(L, "set_clip_plane", entity, &point, &normal, count, cap);
    return 0;
}

/* wpe.set_clip_planes(entity, {{point, normal}, ...}, [cap_color]): up to WPE_MAX_CLIP_PLANES planes at once;
 * only what is in front of all of them is drawn (a wedge, a chunk). An empty list (or nil) clears them. */
static int wpe__api_set_clip_planes(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Vec3 points[WPE_MAX_CLIP_PLANES] = {0}, normals[WPE_MAX_CLIP_PLANES] = {0};
    uint32_t count = 0;
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        const int n = lua_objlen(L, 2);
        if (n > (int)WPE_MAX_CLIP_PLANES)
            luaL_errorL(L, "wpe.set_clip_planes: at most %u planes", WPE_MAX_CLIP_PLANES);
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            if (!lua_istable(L, -1))
                luaL_errorL(L, "wpe.set_clip_planes: plane %d must be {point, normal}", i);
            lua_rawgeti(L, -1, 1);
            lua_rawgeti(L, -2, 2);
            if (!lua_isvector(L, -2) || !lua_isvector(L, -1))
                luaL_errorL(L, "wpe.set_clip_planes: plane %d must be {point, normal}", i);
            points[count] = wpe__check_vec3(L, -2);
            normals[count] = wpe__check_vec3(L, -1);
            if (!(wpe_vec3_length_sq(normals[count]) > 1e-12f))
                luaL_errorL(L, "wpe.set_clip_planes: plane %d's normal must not be zero", i);
            ++count;
            lua_pop(L, 3);
        }
    }
    const WPE_Vec4 cap =
        lua_isnoneornil(L, 3) ? wpe_vec4(0, 0, 0, 0) : wpe_color_to_vec4(wpe__opt_color(L, 3));
    wpe__apply_clip_planes(L, "set_clip_planes", entity, points, normals, count, cap);
    return 0;
}

/* wpe.set_transparency(entity, amount): 0 opaque .. 1 invisible, for every mesh in the subtree. */
static int wpe__api_set_transparency(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_transparency: the amount must be in 0..1");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->transparency = (float)amount;
    return 0;
}

/* wpe.set_snow(entity, amount): snow settles on every mesh in the subtree by `amount`. */
static int wpe__api_set_snow(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_snow: the amount must be in 0..1");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->snow = (float)amount;
    return 0;
}

/* wpe.set_bend(entity, amount): bulges in the ground move every mesh in the subtree by `amount`. */
static int wpe__api_set_bend(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_bend: the amount must be in 0..1");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->bend = (float)amount;
    return 0;
}

/* wpe.set_dissolve(entity, amount [, {edge, color, scale}]): every mesh in the subtree dissolves by `amount`
 * (0..1) in one pattern, kept in the entity's space; the options change the edge and the pattern. */
static int wpe__api_set_dissolve(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_dissolve: the amount must be in 0..1");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    if (count == 0) luaL_errorL(L, "entity 0x%08x has no mesh (nor any below it)", entity);
    /* Options are checked against the first mesh's settings before any mesh changes. */
    float edge = meshes[0]->dissolve_edge, scale = meshes[0]->dissolve_scale;
    WPE_Vec4 color = meshes[0]->dissolve_color;
    bool has_edge = false, has_color = false, has_scale = false;
    if (!lua_isnoneornil(L, 3)) {
        luaL_checktype(L, 3, LUA_TTABLE);
        lua_getfield(L, 3, "edge");
        has_edge = !lua_isnil(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "scale");
        has_scale = !lua_isnil(L, -1);
        lua_pop(L, 1);
        edge = wpe__field_number(L, 3, "edge", edge);
        scale = wpe__field_number(L, 3, "scale", scale);
        if (!(edge >= 0.0f && edge <= 1.0f)) luaL_errorL(L, "wpe.set_dissolve: edge must be in 0..1");
        if (!(scale >= 0.001f && scale <= 1000.0f))
            luaL_errorL(L, "wpe.set_dissolve: scale must be 0.001..1000 meters");
        lua_getfield(L, 3, "color");
        has_color = !lua_isnil(L, -1);
        if (has_color) color = wpe_color_to_vec4(wpe__opt_color(L, -1));
        lua_pop(L, 1);
    }
    for (uint32_t i = 0; i < count; ++i) {
        meshes[i]->dissolve = (float)amount;
        meshes[i]->dissolve_space = entity;
        if (has_edge) meshes[i]->dissolve_edge = edge;
        if (has_color) meshes[i]->dissolve_color = color;
        if (has_scale) meshes[i]->dissolve_scale = scale;
    }
    return 0;
}

/* wpe.get_dissolve(entity) -> amount, {edge, color, scale}: the first mesh's in the subtree, or nil. */
static int wpe__api_get_dissolve(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    if (wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes) == 0) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_MeshRenderer mesh = *meshes[0]; /* Copy before pushing. */
    lua_pushnumber(L, mesh.dissolve);
    lua_createtable(L, 0, 3);
    lua_pushnumber(L, mesh.dissolve_edge);
    lua_setfield(L, -2, "edge");
    lua_pushnumber(L, (double)wpe_color_from_vec4(mesh.dissolve_color));
    lua_setfield(L, -2, "color");
    lua_pushnumber(L, mesh.dissolve_scale);
    lua_setfield(L, -2, "scale");
    return 2;
}

/* The coat options wpe.set_coat reads, each with whether it was given. */
typedef struct wpe__CoatOptions {
    WPE_Vec4 color, edge_color;
    float mottle, shine, edge, scale, spread;
    WPE_Vec3 from;
    bool inward;
    bool has_color, has_edge_color, has_mottle, has_shine, has_edge, has_scale, has_spread, has_from,
        has_inward;
} wpe__CoatOptions;

/* A number field in lo..hi, or `*has` false when absent. Raises on a bad value. */
static float wpe__coat_number(lua_State* L, int table, const char* key, float lo, float hi, bool* has) {
    lua_getfield(L, table, key);
    *has = !lua_isnil(L, -1);
    const double value = *has ? luaL_checknumber(L, -1) : 0.0;
    lua_pop(L, 1);
    if (*has && !(value >= lo && value <= hi))
        luaL_errorL(L, "wpe.set_coat: %s must be in %g..%g", key, lo, hi);
    return (float)value;
}

static wpe__CoatOptions wpe__check_coat_options(lua_State* L, int table) {
    wpe__CoatOptions o = {0};
    if (lua_isnoneornil(L, table)) return o;
    luaL_checktype(L, table, LUA_TTABLE);
    o.mottle = wpe__coat_number(L, table, "mottle", 0.0f, 1.0f, &o.has_mottle);
    o.shine = wpe__coat_number(L, table, "shine", 0.0f, 1.0f, &o.has_shine);
    o.edge = wpe__coat_number(L, table, "edge", 0.0f, 1.0f, &o.has_edge);
    o.scale = wpe__coat_number(L, table, "scale", 0.001f, 1000.0f, &o.has_scale);
    o.spread = wpe__coat_number(L, table, "spread", 0.0f, 10000.0f, &o.has_spread);
    lua_getfield(L, table, "color");
    o.has_color = !lua_isnil(L, -1);
    if (o.has_color) o.color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, table, "edge_color");
    o.has_edge_color = !lua_isnil(L, -1);
    if (o.has_edge_color) o.edge_color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, table, "from");
    o.has_from = !lua_isnil(L, -1);
    if (o.has_from) {
        if (!lua_isvector(L, -1)) luaL_errorL(L, "wpe.set_coat: from must be a vector");
        o.from = wpe__check_vec3(L, -1);
        if (!isfinite(o.from.x) || !isfinite(o.from.y) || !isfinite(o.from.z))
            luaL_errorL(L, "wpe.set_coat: from must be finite");
    }
    lua_pop(L, 1);
    lua_getfield(L, table, "inward");
    o.has_inward = !lua_isnil(L, -1);
    if (o.has_inward) {
        luaL_checktype(L, -1, LUA_TBOOLEAN);
        o.inward = lua_toboolean(L, -1);
    }
    lua_pop(L, 1);
    return o;
}

/* wpe.set_coat(entity, amount [, {color, mottle, shine, edge, edge_color, scale, from, spread, inward}]):
 * every mesh in the subtree is covered by `amount` (0..1) in one pattern, kept in the entity's space; the
 * options (kept until changed) set the coat's look and how it grows. */
static int wpe__api_set_coat(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_coat: the amount must be in 0..1");
    const wpe__CoatOptions o = wpe__check_coat_options(L, 3);
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    if (count == 0) luaL_errorL(L, "entity 0x%08x has no mesh (nor any below it)", entity);
    for (uint32_t i = 0; i < count; ++i) {
        WPE_MeshRenderer* m = meshes[i];
        m->coat = (float)amount;
        m->coat_space = entity;
        if (o.has_color) m->coat_color = o.color;
        if (o.has_edge_color) m->coat_edge_color = o.edge_color;
        if (o.has_mottle) m->coat_mottle = o.mottle;
        if (o.has_shine) m->coat_shine = o.shine;
        if (o.has_edge) m->coat_edge = o.edge;
        if (o.has_scale) m->coat_scale = o.scale;
        if (o.has_spread) m->coat_spread = o.spread;
        if (o.has_from) m->coat_from = o.from;
        if (o.has_inward) m->coat_inward = o.inward;
    }
    return 0;
}

/* wpe.get_coat(entity) -> amount, {color, mottle, shine, edge, edge_color, scale, from, spread, inward}: the
 * first mesh's in the subtree, or nil. */
static int wpe__api_get_coat(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    if (wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes) == 0) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_MeshRenderer mesh = *meshes[0]; /* Copy before pushing. */
    lua_pushnumber(L, mesh.coat);
    lua_createtable(L, 0, 9);
    lua_pushnumber(L, (double)wpe_color_from_vec4(mesh.coat_color));
    lua_setfield(L, -2, "color");
    lua_pushnumber(L, mesh.coat_mottle);
    lua_setfield(L, -2, "mottle");
    lua_pushnumber(L, mesh.coat_shine);
    lua_setfield(L, -2, "shine");
    lua_pushnumber(L, mesh.coat_edge);
    lua_setfield(L, -2, "edge");
    lua_pushnumber(L, (double)wpe_color_from_vec4(mesh.coat_edge_color));
    lua_setfield(L, -2, "edge_color");
    lua_pushnumber(L, mesh.coat_scale);
    lua_setfield(L, -2, "scale");
    wpe__push_vec3(L, mesh.coat_from);
    lua_setfield(L, -2, "from");
    lua_pushnumber(L, mesh.coat_spread);
    lua_setfield(L, -2, "spread");
    lua_pushboolean(L, mesh.coat_inward);
    lua_setfield(L, -2, "inward");
    return 2;
}

/* wpe.set_hologram(entity, amount [, {color, lines, flicker, glitch}]): every mesh in the subtree becomes a
 * projection by `amount` (0..1); the options are kept until changed. */
static int wpe__api_set_hologram(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_hologram: the amount must be in 0..1");
    const struct {
        const char* key;
        float max;
    } options[3] = {{"lines", 64.0f}, {"flicker", 1.0f}, {"glitch", 100.0f}};
    float values[3] = {0};
    bool has[3] = {false}, has_color = false;
    WPE_Vec4 color = {0};
    if (!lua_isnoneornil(L, 3)) {
        luaL_checktype(L, 3, LUA_TTABLE);
        for (int i = 0; i < 3; ++i) {
            lua_getfield(L, 3, options[i].key);
            has[i] = !lua_isnil(L, -1);
            if (has[i]) values[i] = (float)luaL_checknumber(L, -1);
            lua_pop(L, 1);
            if (!(values[i] >= 0.0f && values[i] <= options[i].max))
                luaL_errorL(L, "wpe.set_hologram: %s must be in 0..%g", options[i].key,
                            (double)options[i].max);
        }
        lua_getfield(L, 3, "color");
        has_color = !lua_isnil(L, -1);
        if (has_color) color = wpe_color_to_vec4(wpe__opt_color(L, -1));
        lua_pop(L, 1);
    }
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    if (count == 0) luaL_errorL(L, "entity 0x%08x has no mesh (nor any below it)", entity);
    for (uint32_t i = 0; i < count; ++i) {
        WPE_MeshRenderer* m = meshes[i];
        m->hologram = (float)amount;
        if (has_color) m->hologram_color = color;
        if (has[0]) m->hologram_lines = values[0];
        if (has[1]) m->hologram_flicker = values[1];
        if (has[2]) m->hologram_glitch = values[2];
    }
    return 0;
}

/* wpe.get_hologram(entity) -> amount, {color, lines, flicker, glitch}: the first mesh's in the subtree, or
 * nil. */
static int wpe__api_get_hologram(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    if (wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes) == 0) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_MeshRenderer mesh = *meshes[0]; /* Copy before pushing. */
    lua_pushnumber(L, mesh.hologram);
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, (double)wpe_color_from_vec4(mesh.hologram_color));
    lua_setfield(L, -2, "color");
    lua_pushnumber(L, mesh.hologram_lines);
    lua_setfield(L, -2, "lines");
    lua_pushnumber(L, mesh.hologram_flicker);
    lua_setfield(L, -2, "flicker");
    lua_pushnumber(L, mesh.hologram_glitch);
    lua_setfield(L, -2, "glitch");
    return 2;
}

/* wpe.set_depth_bias(entity, pixels): every mesh in the subtree wins depth ties by `pixels` of its slope. */
static int wpe__api_set_depth_bias(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double pixels = luaL_checknumber(L, 2);
    if (!(pixels >= 0.0 && pixels <= 16.0)) luaL_errorL(L, "wpe.set_depth_bias: the pixels must be in 0..16");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->depth_bias = (float)pixels;
    return 0;
}

static void wpe__set_look(float* glow_field, uint32_t* layer_field, bool glow, float amount, uint32_t layer) {
    if (glow) {
        *glow_field = amount;
    } else {
        *layer_field = layer;
    }
}

/* Entities waiting in wpe__set_tree_look's walk (the deepest level's siblings plus the levels above). */
#define WPE__LOOK_STACK 4096

/* Sets a post-processing look on everything drawn in the subtree: meshes, billboards, particles, trails,
 * marks and slashes (glow when `glow`, else the post layer). */
static void wpe__set_tree_look(WPE_Ecs* ecs, WPE_Entity entity, bool glow, float amount, uint32_t layer) {
    WPE_Entity stack[WPE__LOOK_STACK];
    uint32_t top = 0;
    stack[top++] = entity;
    while (top > 0) {
        const WPE_Entity e = stack[--top];
        WPE_MeshRenderer* mesh = wpe_ecs_get_component(ecs, e, WPE_COMP_MESH);
        if (mesh) wpe__set_look(&mesh->glow, &mesh->post_layer, glow, amount, layer);
        WPE_Billboard* billboard = wpe_ecs_get_component(ecs, e, WPE_COMP_BILLBOARD);
        if (billboard) wpe__set_look(&billboard->glow, &billboard->post_layer, glow, amount, layer);
        WPE_ParticleEmitter* particles = wpe_ecs_get_component(ecs, e, WPE_COMP_PARTICLES);
        if (particles) wpe__set_look(&particles->glow, &particles->post_layer, glow, amount, layer);
        WPE_Trail* trail = wpe_ecs_get_component(ecs, e, WPE_COMP_TRAIL);
        if (trail) wpe__set_look(&trail->glow, &trail->post_layer, glow, amount, layer);
        WPE_Marks* marks = wpe_ecs_get_component(ecs, e, WPE_COMP_MARKS);
        if (marks) wpe__set_look(&marks->glow, &marks->post_layer, glow, amount, layer);
        WPE_Slash* slash = wpe_ecs_get_component(ecs, e, WPE_COMP_SLASH);
        if (slash) wpe__set_look(&slash->glow, &slash->post_layer, glow, amount, layer);
        WPE_Lightning* lightning = wpe_ecs_get_component(ecs, e, WPE_COMP_LIGHTNING);
        if (lightning) wpe__set_look(&lightning->glow, &lightning->post_layer, glow, amount, layer);
        WPE_Flame* flame = wpe_ecs_get_component(ecs, e, WPE_COMP_FLAME);
        if (flame) wpe__set_look(&flame->glow, &flame->post_layer, glow, amount, layer);
        WPE_Rope* rope = wpe_ecs_get_component(ecs, e, WPE_COMP_ROPE);
        if (rope) wpe__set_look(&rope->glow, &rope->post_layer, glow, amount, layer);
        WPE_Cloth* cloth = wpe_ecs_get_component(ecs, e, WPE_COMP_CLOTH);
        if (cloth) wpe__set_look(&cloth->glow, &cloth->post_layer, glow, amount, layer);
        const WPE_Hierarchy* node = wpe_ecs_get_component(ecs, e, WPE_COMP_HIERARCHY);
        for (WPE_Entity c = node ? node->first_child : WPE_ENTITY_NULL;
             c != WPE_ENTITY_NULL && top < WPE__LOOK_STACK;) {
            stack[top++] = c;
            const WPE_Hierarchy* child = wpe_ecs_get_component(ecs, c, WPE_COMP_HIERARCHY);
            c = child ? child->next_sibling : WPE_ENTITY_NULL;
        }
    }
}

/* wpe.set_glow(entity, amount): everything drawn in the subtree shines by `amount` (0..1) for bloom. */
static int wpe__api_set_glow(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_glow: the amount must be in 0..1");
    wpe__set_tree_look(wpe__script_host_from(L)->ecs, entity, true, (float)amount, 0);
    return 0;
}

/* wpe.set_post_layer(entity, layer): everything drawn in the subtree marks its pixels with `layer` (0..7). */
static int wpe__api_set_post_layer(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double layer = luaL_checknumber(L, 2);
    if (!(layer >= 0.0 && layer <= WPE_MAX_POST_LAYER && layer == floor(layer)))
        luaL_errorL(L, "wpe.set_post_layer: the layer must be a whole number in 0..%u", WPE_MAX_POST_LAYER);
    wpe__set_tree_look(wpe__script_host_from(L)->ecs, entity, false, 0.0f, (uint32_t)layer);
    return 0;
}

static int wpe__api_set_reflection(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double amount = luaL_checknumber(L, 2);
    if (!(amount >= 0.0 && amount <= 1.0)) luaL_errorL(L, "wpe.set_reflection: the amount must be in 0..1");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    for (uint32_t i = 0; i < count; ++i)
        meshes[i]->reflection = (float)amount;
    return 0;
}

/* wpe.set_uv_scroll / set_uv_offset: the entity's meshes and those below it; raises when there are none. */
static int wpe__set_uv(lua_State* L, bool scroll) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const float u = (float)luaL_checknumber(L, 2), v = (float)luaL_checknumber(L, 3);
    if (!isfinite(u) || !isfinite(v)) luaL_errorL(L, "texture coordinates must be finite numbers");
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    const uint32_t count = wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes);
    if (count == 0) luaL_errorL(L, "entity 0x%08x has no mesh (nor any below it)", entity);
    for (uint32_t i = 0; i < count; ++i) {
        if (scroll) {
            meshes[i]->uv_scroll = (WPE_Vec2){.x = u, .y = v};
        } else {
            /* Kept in [0, 2) like wpe_surface_update keeps it: the same picture for repeating textures. */
            meshes[i]->uv_offset =
                (WPE_Vec2){.x = u - 2.0f * floorf(u * 0.5f), .y = v - 2.0f * floorf(v * 0.5f)};
        }
    }
    return 0;
}

static int wpe__api_set_uv_scroll(lua_State* L) {
    return wpe__set_uv(L, true);
}

static int wpe__api_set_uv_offset(lua_State* L) {
    return wpe__set_uv(L, false);
}

/* The first mesh's (the entity's own, else the first below it) scroll or offset: u, v; nil without meshes. */
static int wpe__get_uv(lua_State* L, bool scroll) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_MeshRenderer* meshes[WPE__TREE_MESHES];
    if (wpe__tree_meshes(wpe__script_host_from(L)->ecs, entity, meshes) == 0) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Vec2 uv = scroll ? meshes[0]->uv_scroll : meshes[0]->uv_offset;
    lua_pushnumber(L, uv.x);
    lua_pushnumber(L, uv.y);
    return 2;
}

static int wpe__api_get_uv_scroll(lua_State* L) {
    return wpe__get_uv(L, true);
}

static int wpe__api_get_uv_offset(lua_State* L) {
    return wpe__get_uv(L, false);
}

static WPE_Animator* wpe__check_animator(lua_State* L, WPE_Entity entity) {
    WPE_Animator* animator = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_ANIMATOR);
    if (!animator) luaL_errorL(L, "entity 0x%08x has no Animator (instantiate an animated model)", entity);
    return animator;
}

/* The animation at stack slot `arg`: a name or a 1-based index; raises when the model has no such one. */
static uint32_t wpe__check_clip(lua_State* L, const WPE_Animator* animator, int arg, const char* function) {
    if (lua_type(L, arg) == LUA_TSTRING) {
        const uint32_t index = wpe_model_find_animation(animator->model, lua_tostring(L, arg));
        if (index == WPE_MODEL_NONE)
            luaL_errorL(L, "wpe.%s: the model has no animation '%s'", function, lua_tostring(L, arg));
        return index;
    }
    const int number = (int)luaL_checkinteger(L, arg); /* 1-based */
    if (number < 1 || (uint32_t)number > animator->model->animation_count)
        luaL_errorL(L, "animation index %d out of range (model has %u)", number,
                    animator->model->animation_count);
    return (uint32_t)(number - 1);
}

static int wpe__api_play_animation(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const bool loop = lua_isnoneornil(L, 3) ? true : luaL_checkboolean(L, 3);
    const double fade = luaL_optnumber(L, 4, 0.0);
    if (!(fade >= 0.0 && isfinite(fade)))
        luaL_errorL(L, "wpe.play_animation: fade must be 0 or more seconds");
    WPE_Animator* animator = wpe__check_animator(L, entity);
    if (lua_isnoneornil(L, 2)) { /* Resume the current animation. */
        animator->loop = loop;
        animator->playing = true;
        return 0;
    }
    const uint32_t index = wpe__check_clip(L, animator, 2, "play_animation");
    wpe__raise_result(L, "play_animation", wpe_animator_play(animator, index, (float)fade, loop));
    return 0;
}

/* wpe.play_layer(entity, animation, bone, [loop = true], [fade = 0]) */
static int wpe__api_play_layer(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const char* bone = luaL_checkstring(L, 3);
    const bool loop = lua_isnoneornil(L, 4) ? true : luaL_checkboolean(L, 4);
    const double fade = luaL_optnumber(L, 5, 0.0);
    if (!(fade >= 0.0 && isfinite(fade))) luaL_errorL(L, "wpe.play_layer: fade must be 0 or more seconds");
    WPE_Animator* animator = wpe__check_animator(L, entity);
    const uint32_t index = wpe__check_clip(L, animator, 2, "play_layer");
    const uint32_t node = wpe_model_find_node(animator->model, bone);
    if (node == WPE_MODEL_NONE) luaL_errorL(L, "wpe.play_layer: the model has no bone '%s'", bone);
    wpe__raise_result(L, "play_layer", wpe_animator_play_layer(animator, index, node, (float)fade, loop));
    return 0;
}

/* wpe.stop_layer(entity, [fade = 0]) */
static int wpe__api_stop_layer(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double fade = luaL_optnumber(L, 2, 0.0);
    if (!(fade >= 0.0 && isfinite(fade))) luaL_errorL(L, "wpe.stop_layer: fade must be 0 or more seconds");
    wpe__raise_result(L, "stop_layer", wpe_animator_stop_layer(wpe__check_animator(L, entity), (float)fade));
    return 0;
}

/* wpe.get_layer(entity) -> {index, name, bone, time, duration, playing, loop, weight, stopping}? */
static int wpe__api_get_layer(lua_State* L) {
    const WPE_Animator copy = *wpe__check_animator(L, wpe__check_entity(L, 1));
    if (!copy.layer_active || copy.layer_animation >= copy.model->animation_count ||
        copy.layer_node >= copy.model->node_count) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Animation* clip = &copy.model->animations[copy.layer_animation];
    lua_createtable(L, 0, 9);
    lua_pushnumber(L, (double)copy.layer_animation + 1.0);
    lua_setfield(L, -2, "index");
    lua_pushstring(L, clip->name);
    lua_setfield(L, -2, "name");
    lua_pushstring(L, copy.model->nodes[copy.layer_node].name);
    lua_setfield(L, -2, "bone");
    lua_pushnumber(L, copy.layer_time);
    lua_setfield(L, -2, "time");
    lua_pushnumber(L, clip->duration);
    lua_setfield(L, -2, "duration");
    lua_pushboolean(L, copy.layer_playing);
    lua_setfield(L, -2, "playing");
    lua_pushboolean(L, copy.layer_loop);
    lua_setfield(L, -2, "loop");
    lua_pushnumber(L, copy.layer_weight);
    lua_setfield(L, -2, "weight");
    lua_pushboolean(L, copy.layer_stopping);
    lua_setfield(L, -2, "stopping");
    return 1;
}

static int wpe__api_get_animation(lua_State* L) {
    const WPE_Animator* animator = wpe__check_animator(L, wpe__check_entity(L, 1));
    const WPE_Animator copy = *animator;
    const bool valid = copy.animation < copy.model->animation_count;
    lua_createtable(L, 0, 8);
    lua_pushnumber(L, valid ? (double)copy.animation + 1.0 : 0.0);
    lua_setfield(L, -2, "index");
    lua_pushstring(L, valid ? copy.model->animations[copy.animation].name : "");
    lua_setfield(L, -2, "name");
    lua_pushnumber(L, copy.time);
    lua_setfield(L, -2, "time");
    lua_pushnumber(L, valid ? copy.model->animations[copy.animation].duration : 0.0);
    lua_setfield(L, -2, "duration");
    lua_pushnumber(L, copy.speed);
    lua_setfield(L, -2, "speed");
    lua_pushboolean(L, copy.playing);
    lua_setfield(L, -2, "playing");
    lua_pushboolean(L, copy.loop);
    lua_setfield(L, -2, "loop");
    lua_pushboolean(L, copy.fade_duration > 0.0f);
    lua_setfield(L, -2, "fading");
    lua_createtable(L, (int)copy.model->animation_count, 0);
    for (uint32_t i = 0; i < copy.model->animation_count; ++i) {
        lua_pushstring(L, copy.model->animations[i].name);
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_setfield(L, -2, "names");
    return 1;
}

static int wpe__api_animation_speed(lua_State* L) {
    WPE_Animator* animator = wpe__check_animator(L, wpe__check_entity(L, 1));
    if (!lua_isnoneornil(L, 2)) {
        const double speed = luaL_checknumber(L, 2);
        if (!isfinite(speed)) luaL_errorL(L, "wpe.animation_speed: speed must be finite");
        animator->speed = (float)speed;
    }
    lua_pushnumber(L, animator->speed);
    return 1;
}

static int wpe__api_stop_animation(lua_State* L) {
    wpe__check_animator(L, wpe__check_entity(L, 1))->playing = false;
    return 0;
}

static int wpe__api_animation_time(lua_State* L) {
    WPE_Animator* animator = wpe__check_animator(L, wpe__check_entity(L, 1));
    if (!lua_isnoneornil(L, 2)) animator->time = (float)luaL_checknumber(L, 2);
    lua_pushnumber(L, animator->time);
    return 1;
}

/* ---- Physics --------------------------------------------------------------------------------------- */

static WPE_Physics* wpe__physics(lua_State* L) {
    WPE_Physics* physics = wpe__script_host_from(L)->physics;
    if (!physics) luaL_errorL(L, "physics is not enabled for this world");
    return physics;
}

static bool wpe__field_bool(lua_State* L, int table, const char* key, bool fallback) {
    lua_getfield(L, table, key);
    const bool value = lua_isnil(L, -1) ? fallback : luaL_checkboolean(L, -1);
    lua_pop(L, 1);
    return value;
}

/* Raises with a readable message for the body-control error codes. */
static void wpe__raise_body_result(lua_State* L, const char* function, WPE_Entity entity, WPE_Result result) {
    if (result == WPE_RESULT_ERROR_NOT_FOUND)
        luaL_errorL(L, "wpe.%s: entity 0x%08x has no rigid body", function, entity);
    if (result == WPE_RESULT_ERROR_INVALID_STATE) {
        luaL_errorL(L, "wpe.%s: not supported by the body type of entity 0x%08x", function, entity);
    }
    wpe__raise_result(L, function, result);
}

static int wpe__api_add_rigidbody(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "add_rigidbody");
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_RigidBody* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_PHYSICS_RIGIDBODY);
    WPE_RigidBody body = existing ? *existing : wpe_rigidbody_default(WPE_BODY_DYNAMIC);
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        const float type = wpe__field_number(L, 2, "type", (float)body.type);
        if (!(type == WPE_BODY_STATIC || type == WPE_BODY_KINEMATIC || type == WPE_BODY_DYNAMIC)) {
            luaL_errorL(L, "rigid body type must be wpe.BODY_STATIC, wpe.BODY_KINEMATIC or wpe.BODY_DYNAMIC");
        }
        body.type = (WPE_BodyType)type;
        body.linear_damping = wpe__field_number(L, 2, "linear_damping", body.linear_damping);
        body.angular_damping = wpe__field_number(L, 2, "angular_damping", body.angular_damping);
        body.gravity_scale = wpe__field_number(L, 2, "gravity_scale", body.gravity_scale);
        body.lock_rotation = wpe__field_bool(L, 2, "lock_rotation", body.lock_rotation);
        body.continuous = wpe__field_bool(L, 2, "continuous", body.continuous);
        lua_getfield(L, 2, "velocity");
        if (!lua_isnil(L, -1)) body.initial_velocity = wpe__check_vec3(L, -1);
        lua_pop(L, 1);
    }
    /* Re-fetch after raising calls; private fields of an existing body are carried over unchanged. */
    WPE_RigidBody* stored = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_PHYSICS_RIGIDBODY);
    if (stored) {
        *stored = body;
    } else {
        wpe__raise_result(L, "add_rigidbody",
                          wpe_ecs_add_component(host->ecs, entity, WPE_COMP_PHYSICS_RIGIDBODY, &body, NULL));
    }
    /* Create the body now so velocities and forces work immediately. */
    wpe__raise_result(L, "add_rigidbody", wpe_physics_refresh(physics, entity));
    return 0;
}

static int wpe__api_get_rigidbody(lua_State* L) {
    wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_RigidBody* found =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_PHYSICS_RIGIDBODY);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_RigidBody body = *found; /* Copy before pushing: pushes may run the GC but not move ECS data. */
    lua_createtable(L, 0, 6);
    lua_pushnumber(L, body.type);
    lua_setfield(L, -2, "type");
    lua_pushnumber(L, body.linear_damping);
    lua_setfield(L, -2, "linear_damping");
    lua_pushnumber(L, body.angular_damping);
    lua_setfield(L, -2, "angular_damping");
    lua_pushnumber(L, body.gravity_scale);
    lua_setfield(L, -2, "gravity_scale");
    lua_pushboolean(L, body.lock_rotation);
    lua_setfield(L, -2, "lock_rotation");
    lua_pushboolean(L, body.continuous);
    lua_setfield(L, -2, "continuous");
    return 1;
}

/* A collision layer number at `index` (0..WPE_COLLISION_LAYERS-1); raises otherwise. */
static uint32_t wpe__check_layer(lua_State* L, int index) {
    const double layer = luaL_checknumber(L, index);
    if (!(layer >= 0.0 && layer < WPE_COLLISION_LAYERS && layer == floor(layer)))
        luaL_errorL(L, "collision layers are whole numbers 0..%u", WPE_COLLISION_LAYERS - 1);
    return (uint32_t)layer;
}

/* An array of layer numbers at `index` as a bit per layer (nil: none); raises on anything else. */
static uint32_t wpe__check_layers(lua_State* L, int index) {
    if (lua_isnoneornil(L, index)) return 0;
    luaL_checktype(L, index, LUA_TTABLE);
    uint32_t bits = 0;
    const int count = lua_objlen(L, index);
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, index, i);
        bits |= 1u << wpe__check_layer(L, lua_gettop(L));
        lua_pop(L, 1);
    }
    return bits;
}

/* wpe.set_collision_layer(entity, layer, [ignore_layers]) */
static int wpe__api_set_collision_layer(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const uint32_t layer = wpe__check_layer(L, 2);
    const uint32_t ignore = wpe__check_layers(L, 3);
    if (!wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_PHYSICS_COLLIDER))
        luaL_errorL(L, "wpe.set_collision_layer: the entity has no collider");
    wpe__raise_result(L, "set_collision_layer",
                      wpe_physics_set_collision_layer(physics, entity, layer, ignore));
    return 0;
}

/* wpe.get_collision_layer(entity) -> layer, {ignored layers} (nil without a collider) */
static int wpe__api_get_collision_layer(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Collider* collider =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_PHYSICS_COLLIDER);
    if (!collider) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, (int)collider->layer);
    lua_createtable(L, 0, 0);
    int n = 0;
    for (uint32_t layer = 0; layer < WPE_COLLISION_LAYERS; ++layer) {
        if (!(collider->ignore_layers & (1u << layer))) continue;
        lua_pushinteger(L, (int)layer);
        lua_rawseti(L, -2, ++n);
    }
    return 2;
}

static int wpe__api_add_collider(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "add_collider");
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Collider* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_PHYSICS_COLLIDER);
    WPE_Collider collider = existing ? *existing : wpe_collider_default(WPE_COLLIDER_BOX);
    char model_name[WPE__SCRIPT_PATH_MAX] = "";
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        const float shape = wpe__field_number(L, 2, "shape", (float)collider.shape);
        if (!(shape >= WPE_COLLIDER_BOX && shape <= WPE_COLLIDER_MESH && shape == floorf(shape))) {
            luaL_errorL(L, "collider shape must be one of the wpe.COLLIDER_* constants");
        }
        collider.shape = (WPE_ColliderShape)shape;
        lua_getfield(L, 2, "size");
        if (!lua_isnil(L, -1)) collider.size = wpe__check_vec3(L, -1);
        lua_pop(L, 1);
        collider.size.x = wpe__field_number(L, 2, "radius", collider.size.x);
        collider.size.y = wpe__field_number(L, 2, "height", collider.size.y);
        lua_getfield(L, 2, "offset");
        if (!lua_isnil(L, -1)) collider.offset = wpe__check_vec3(L, -1);
        lua_pop(L, 1);
        collider.density = wpe__field_number(L, 2, "density", collider.density);
        collider.friction = wpe__field_number(L, 2, "friction", collider.friction);
        collider.restitution = wpe__field_number(L, 2, "restitution", collider.restitution);
        collider.is_trigger = wpe__field_bool(L, 2, "trigger", collider.is_trigger);
        lua_getfield(L, 2, "layer");
        if (!lua_isnil(L, -1)) collider.layer = wpe__check_layer(L, lua_gettop(L));
        lua_pop(L, 1);
        lua_getfield(L, 2, "ignore_layers");
        if (!lua_isnil(L, -1)) collider.ignore_layers = wpe__check_layers(L, lua_gettop(L));
        lua_pop(L, 1);
        const float mesh = wpe__field_number(L, 2, "mesh", (float)collider.mesh + 1.0f); /* 1-based */
        if (!(mesh >= 1.0f && mesh == floorf(mesh))) luaL_errorL(L, "collider mesh index must be >= 1");
        collider.mesh = (uint32_t)mesh - 1;
        lua_getfield(L, 2, "model");
        if (!lua_isnil(L, -1)) snprintf(model_name, sizeof model_name, "%s", luaL_checkstring(L, -1));
        lua_pop(L, 1);
    }
    if (model_name[0] != '\0') {
        collider.model = wpe__script_find_prefab(host, model_name);
        if (collider.model == WPE_ASSET_NONE)
            luaL_errorL(L, "wpe.add_collider: unknown model '%s'", model_name);
    }
    const bool uses_model = collider.shape == WPE_COLLIDER_CONVEX || collider.shape == WPE_COLLIDER_MESH;
    /* Without a model, the entity's own mesh gives the shape. */
    const WPE_MeshRenderer* renderer = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_MESH);
    if (uses_model && !wpe_asset_model(host->assets, collider.model) && renderer && renderer->model) {
        collider.model = renderer->model_asset;
        collider.mesh = renderer->mesh;
    }
    if (uses_model && !wpe_asset_model(host->assets, collider.model)) {
        luaL_errorL(L, "wpe.add_collider: convex and mesh colliders need a model (or a mesh on the entity)");
    }
    WPE_Collider* stored = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_PHYSICS_COLLIDER);
    if (stored) {
        *stored = collider;
    } else {
        wpe__raise_result(
            L, "add_collider",
            wpe_ecs_add_component(host->ecs, entity, WPE_COMP_PHYSICS_COLLIDER, &collider, NULL));
    }
    wpe__raise_result(L, "add_collider", wpe_physics_refresh(physics, entity));
    return 0;
}

static int wpe__api_remove_physics(lua_State* L, const char* function, WPE_ComponentType type) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, function);
    wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, type))
        wpe__raise_result(L, function, wpe_ecs_remove_component(host->ecs, entity, type));
    return 0;
}

static int wpe__api_remove_rigidbody(lua_State* L) {
    return wpe__api_remove_physics(L, "remove_rigidbody", WPE_COMP_PHYSICS_RIGIDBODY);
}

static int wpe__api_remove_collider(lua_State* L) {
    return wpe__api_remove_physics(L, "remove_collider", WPE_COMP_PHYSICS_COLLIDER);
}

static int wpe__api_apply_force(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    wpe__raise_body_result(L, "apply_force", entity,
                           wpe_physics_apply_force(physics, entity, wpe__check_vec3(L, 2)));
    return 0;
}

static int wpe__api_apply_impulse(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    wpe__raise_body_result(L, "apply_impulse", entity,
                           wpe_physics_apply_impulse(physics, entity, wpe__check_vec3(L, 2)));
    return 0;
}

static int wpe__api_set_velocity(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    wpe__raise_body_result(L, "set_velocity", entity,
                           wpe_physics_set_velocity(physics, entity, wpe__check_vec3(L, 2)));
    return 0;
}

static int wpe__api_get_velocity(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Vec3 velocity;
    wpe__raise_body_result(L, "get_velocity", entity, wpe_physics_get_velocity(physics, entity, &velocity));
    wpe__push_vec3(L, velocity);
    return 1;
}

/* Optional query options {ignore = entity, triggers = bool, ignore_layers = {layer...}} at `index`. */
static WPE_QueryFilter wpe__check_query_filter(lua_State* L, int index) {
    WPE_QueryFilter filter = {.ignore = WPE_ENTITY_NULL};
    if (lua_isnoneornil(L, index)) return filter;
    luaL_checktype(L, index, LUA_TTABLE);
    lua_getfield(L, index, "ignore");
    if (!lua_isnil(L, -1)) filter.ignore = wpe__check_handle(L, -1);
    lua_pop(L, 1);
    filter.include_triggers = wpe__field_bool(L, index, "triggers", false);
    lua_getfield(L, index, "ignore_layers");
    if (!lua_isnil(L, -1)) filter.ignore_layers = wpe__check_layers(L, lua_gettop(L));
    lua_pop(L, 1);
    return filter;
}

/* A query shape {shape = wpe.COLLIDER_BOX|SPHERE|CAPSULE, size, radius, height, rotation (Euler)}. */
static WPE_QueryShape wpe__check_query_shape(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TTABLE);
    WPE_QueryShape shape = {
        .shape = WPE_COLLIDER_SPHERE, .size = wpe_vec3(0.5f, 1.0f, 0.5f), .rotation = wpe_quat_identity()};
    const float type = wpe__field_number(L, index, "shape", (float)shape.shape);
    if (!(type == WPE_COLLIDER_BOX || type == WPE_COLLIDER_SPHERE || type == WPE_COLLIDER_CAPSULE))
        luaL_errorL(L, "query shape must be wpe.COLLIDER_BOX, wpe.COLLIDER_SPHERE or wpe.COLLIDER_CAPSULE");
    shape.shape = (WPE_ColliderShape)type;
    if (shape.shape == WPE_COLLIDER_BOX) shape.size = wpe_vec3(1.0f, 1.0f, 1.0f);
    lua_getfield(L, index, "size");
    if (!lua_isnil(L, -1)) shape.size = wpe__check_vec3(L, -1);
    lua_pop(L, 1);
    shape.size.x = wpe__field_number(L, index, "radius", shape.size.x);
    shape.size.y = wpe__field_number(L, index, "height", shape.size.y);
    lua_getfield(L, index, "rotation");
    if (!lua_isnil(L, -1)) shape.rotation = wpe_quat_from_euler_xyz(wpe__check_vec3(L, -1));
    lua_pop(L, 1);
    const bool positive = shape.shape == WPE_COLLIDER_BOX
                              ? shape.size.x > 0.0f && shape.size.y > 0.0f && shape.size.z > 0.0f
                              : shape.size.x > 0.0f;
    if (!positive || !(isfinite(shape.size.x) && isfinite(shape.size.y) && isfinite(shape.size.z)))
        luaL_errorL(L, "query shape needs a positive size (box) or radius (sphere, capsule)");
    return shape;
}

static void wpe__push_hit(lua_State* L, const WPE_RaycastHit* hit) {
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, (double)hit->entity);
    lua_setfield(L, -2, "entity");
    wpe__push_vec3(L, hit->point);
    lua_setfield(L, -2, "point");
    wpe__push_vec3(L, hit->normal);
    lua_setfield(L, -2, "normal");
    lua_pushnumber(L, hit->distance);
    lua_setfield(L, -2, "distance");
}

static int wpe__api_shape_cast(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_QueryShape shape = wpe__check_query_shape(L, 1);
    const WPE_Vec3 origin = wpe__check_vec3(L, 2);
    const WPE_Vec3 direction = wpe__check_vec3(L, 3);
    const float max_distance = (float)luaL_optnumber(L, 4, 1000.0);
    const WPE_QueryFilter filter = wpe__check_query_filter(L, 5);
    WPE_RaycastHit hit;
    if (!wpe_physics_shape_cast(physics, &shape, origin, direction, max_distance, &filter, &hit)) {
        lua_pushnil(L);
        return 1;
    }
    wpe__push_hit(L, &hit);
    return 1;
}

static int wpe__api_overlap(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_QueryShape shape = wpe__check_query_shape(L, 1);
    const WPE_Vec3 center = wpe__check_vec3(L, 2);
    const WPE_QueryFilter filter = wpe__check_query_filter(L, 3);
    WPE_Entity entities[64];
    uint32_t count = wpe_physics_overlap(physics, &shape, center, &filter, entities, 64);
    if (count > 64) count = 64; /* NOTE(limitation): at most 64 entities are listed. */
    lua_createtable(L, (int)count, 0);
    for (uint32_t i = 0; i < count; ++i) {
        lua_pushnumber(L, (double)entities[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

static int wpe__api_add_character(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "add_character");
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_CharacterController* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_CHARACTER);
    WPE_CharacterController c = existing ? *existing : wpe_character_default();
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        c.radius = wpe__field_number(L, 2, "radius", c.radius);
        c.height = wpe__field_number(L, 2, "height", c.height);
        lua_getfield(L, 2, "offset");
        if (!lua_isnil(L, -1)) c.offset = wpe__check_vec3(L, -1);
        lua_pop(L, 1);
        c.max_slope = wpe__field_number(L, 2, "max_slope", c.max_slope);
        c.step_height = wpe__field_number(L, 2, "step_height", c.step_height);
        c.snap_distance = wpe__field_number(L, 2, "snap_distance", c.snap_distance);
    }
    if (!(c.radius > 0.0f && c.height > 0.0f && c.max_slope >= 0.0f && c.max_slope <= 90.0f &&
          c.step_height >= 0.0f && c.snap_distance >= 0.0f))
        luaL_errorL(L, "wpe.add_character: radius and height must be positive, max_slope 0..90, and "
                       "step_height and snap_distance >= 0");
    if (!wpe_ecs_has_component(host->ecs, entity, WPE_COMP_TRANSFORM))
        luaL_errorL(L, "wpe.add_character: entity 0x%08x has no Transform", entity);
    WPE_CharacterController* stored = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_CHARACTER);
    if (stored) {
        *stored = c;
    } else {
        wpe__raise_result(L, "add_character",
                          wpe_ecs_add_component(host->ecs, entity, WPE_COMP_CHARACTER, &c, NULL));
    }
    wpe__raise_result(L, "add_character", wpe_physics_refresh(physics, entity));
    return 0;
}

static int wpe__api_remove_character(lua_State* L) {
    return wpe__api_remove_physics(L, "remove_character", WPE_COMP_CHARACTER);
}

static const WPE_CharacterController* wpe__check_character(lua_State* L, const char* function,
                                                           WPE_Entity entity) {
    const WPE_CharacterController* c =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_CHARACTER);
    if (!c) luaL_errorL(L, "wpe.%s: entity 0x%08x has no character controller", function, entity);
    return c;
}

static int wpe__api_move_character(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Vec3 velocity = wpe__check_vec3(L, 2);
    const double dt = luaL_checknumber(L, 3);
    wpe__check_character(L, "move_character", entity);
    if (!(dt > 0.0 && dt <= 1.0) || !(isfinite(velocity.x) && isfinite(velocity.y) && isfinite(velocity.z)))
        luaL_errorL(L, "wpe.move_character: velocity must be finite and dt in (0, 1]");
    WPE_Vec3 clipped;
    wpe__raise_result(L, "move_character",
                      wpe_character_move(physics, entity, velocity, (float)dt, &clipped));
    wpe__push_vec3(L, clipped);
    lua_pushboolean(L, wpe__check_character(L, "move_character", entity)->grounded);
    return 2;
}

static int wpe__api_get_character(lua_State* L) {
    wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_CharacterController copy = *wpe__check_character(L, "get_character", entity);
    lua_createtable(L, 0, 8);
    lua_pushboolean(L, copy.grounded);
    lua_setfield(L, -2, "grounded");
    wpe__push_vec3(L, copy.ground_normal);
    lua_setfield(L, -2, "ground_normal");
    if (copy.ground != WPE_ENTITY_NULL) {
        lua_pushnumber(L, (double)copy.ground);
        lua_setfield(L, -2, "ground");
    }
    lua_pushnumber(L, copy.radius);
    lua_setfield(L, -2, "radius");
    lua_pushnumber(L, copy.height);
    lua_setfield(L, -2, "height");
    wpe__push_vec3(L, copy.offset);
    lua_setfield(L, -2, "offset");
    lua_pushnumber(L, copy.max_slope);
    lua_setfield(L, -2, "max_slope");
    lua_pushnumber(L, copy.step_height);
    lua_setfield(L, -2, "step_height");
    lua_pushnumber(L, copy.snap_distance);
    lua_setfield(L, -2, "snap_distance");
    return 1;
}

/* A capsule size from an optional table {radius, height, offset}, each defaulting to the character's. */
typedef struct wpe__CharacterSize {
    float radius;
    float height;
    WPE_Vec3 offset;
} wpe__CharacterSize;

static wpe__CharacterSize wpe__check_character_size(lua_State* L, const char* function, int index,
                                                    const WPE_CharacterController* c) {
    wpe__CharacterSize size = {c->radius, c->height, c->offset};
    if (!lua_isnoneornil(L, index)) {
        luaL_checktype(L, index, LUA_TTABLE);
        size.radius = wpe__field_number(L, index, "radius", size.radius);
        size.height = wpe__field_number(L, index, "height", size.height);
        lua_getfield(L, index, "offset");
        if (!lua_isnil(L, -1)) size.offset = wpe__check_vec3(L, -1);
        lua_pop(L, 1);
    }
    if (!(size.radius > 0.0f && size.height > 0.0f && isfinite(size.radius) && isfinite(size.height) &&
          isfinite(size.offset.x) && isfinite(size.offset.y) && isfinite(size.offset.z)))
        luaL_errorL(L, "wpe.%s: radius and height must be positive and finite", function);
    return size;
}

static int wpe__api_character_fits(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_CharacterController copy = *wpe__check_character(L, "character_fits", entity);
    const wpe__CharacterSize size = wpe__check_character_size(L, "character_fits", 2, &copy);
    lua_pushboolean(L, wpe_character_fits(physics, entity, size.radius, size.height, size.offset));
    return 1;
}

static int wpe__api_resize_character(lua_State* L) {
    wpe__check_unrestricted(L, "resize_character");
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_CharacterController copy = *wpe__check_character(L, "resize_character", entity);
    luaL_checktype(L, 2, LUA_TTABLE);
    const wpe__CharacterSize size = wpe__check_character_size(L, "resize_character", 2, &copy);
    bool resized = false;
    wpe__raise_result(L, "resize_character",
                      wpe_character_resize(physics, entity, size.radius, size.height, size.offset, &resized));
    lua_pushboolean(L, resized);
    return 1;
}

static int wpe__api_raycast(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Vec3 origin = wpe__check_vec3(L, 1);
    const WPE_Vec3 direction = wpe__check_vec3(L, 2);
    const float max_distance = (float)luaL_optnumber(L, 3, 1000.0);
    const WPE_QueryFilter filter = wpe__check_query_filter(L, 4);
    WPE_RaycastHit hit;
    if (!wpe_physics_raycast(physics, origin, direction, max_distance, &filter, &hit)) {
        lua_pushnil(L);
        return 1;
    }
    wpe__push_hit(L, &hit);
    return 1;
}

static int wpe__api_set_gravity(lua_State* L) {
    WPE_Physics* physics = wpe__physics(L);
    const WPE_Vec3 gravity = wpe__check_vec3(L, 1);
    if (!(isfinite(gravity.x) && isfinite(gravity.y) && isfinite(gravity.z)))
        luaL_errorL(L, "gravity must be finite");
    wpe_physics_set_gravity(physics, gravity);
    return 0;
}

static int wpe__api_get_gravity(lua_State* L) {
    wpe__push_vec3(L, wpe_physics_gravity(wpe__physics(L)));
    return 1;
}

/* ---- Timers and messages --------------------------------------------------------------------------- */

static int wpe__add_timer(lua_State* L, const char* function, bool repeat) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const double seconds = luaL_checknumber(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!isfinite(seconds) || seconds < 0.0 || (repeat && !(seconds > 0.0)))
        luaL_errorL(L, "wpe.%s: seconds must be %s", function, repeat ? "positive" : "0 or more");
    lua_pushvalue(L, 2);
    const int fn_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    const uint32_t id = wpe__script_add_timer(host, seconds, repeat ? seconds : 0.0, fn_ref);
    if (id == 0) {
        lua_unref(L, fn_ref);
        luaL_errorL(L, "wpe.%s: out of memory", function);
    }
    lua_pushnumber(L, (double)id);
    return 1;
}

static int wpe__api_after(lua_State* L) {
    return wpe__add_timer(L, "after", false);
}

static int wpe__api_every(lua_State* L) {
    return wpe__add_timer(L, "every", true);
}

static int wpe__api_cancel(lua_State* L) {
    const double id = luaL_checknumber(L, 1);
    const bool valid = id >= 1.0 && id <= (double)UINT32_MAX && id == floor(id);
    lua_pushboolean(L, valid && wpe__script_cancel_timer(wpe__script_host_from(L), (uint32_t)id));
    return 1;
}

/* ---- Tweens ---------------------------------------------------------------------------------------- */

/* Reads a tween's options (duration, ease, delay, loop, times, relative, real_time) from a table into *tween,
 * and whether it has an on_done function (left on the stack's top when it has: the caller refs it). Raises on
 * bad values; makes no references. */
static bool wpe__check_tween_options(lua_State* L, int table, const char* function, wpe__Tween* tween) {
    tween->duration = wpe__field_number(L, table, "duration", 0.5f);
    tween->delay = wpe__field_number(L, table, "delay", 0.0f);
    if (!(tween->duration >= 0.0f && tween->duration <= 3600.0f))
        luaL_errorL(L, "wpe.%s: duration must be 0..3600 seconds", function);
    if (!(tween->delay >= 0.0f && tween->delay <= 3600.0f))
        luaL_errorL(L, "wpe.%s: delay must be 0..3600 seconds", function);
    tween->ease = WPE_EASE_OUT_QUAD;
    lua_getfield(L, table, "ease");
    if (!lua_isnil(L, -1) && !wpe_ease_from_name(luaL_checkstring(L, -1), &tween->ease))
        luaL_errorL(L, "wpe.%s: unknown ease '%s' (\"linear\", \"smooth\", \"in_quad\", \"out_back\", ...)",
                    function, lua_tostring(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, table, "loop");
    if (!lua_isnil(L, -1)) {
        const char* loop = luaL_checkstring(L, -1);
        if (strcmp(loop, "once") == 0) {
            tween->loop = WPE__TWEEN_ONCE;
        } else if (strcmp(loop, "repeat") == 0) {
            tween->loop = WPE__TWEEN_REPEAT;
        } else if (strcmp(loop, "yoyo") == 0) {
            tween->loop = WPE__TWEEN_YOYO;
        } else {
            luaL_errorL(L, "wpe.%s: loop must be \"once\", \"repeat\" or \"yoyo\"", function);
        }
    }
    lua_pop(L, 1);
    const float times = wpe__field_number(L, table, "times", 0.0f);
    if (!(times >= 0.0f && times <= 1e6f) || times != floorf(times))
        luaL_errorL(L, "wpe.%s: times must be a whole number (0: forever)", function);
    tween->times = (uint32_t)times;
    if (tween->loop != WPE__TWEEN_ONCE && !(tween->duration > 0.0f))
        luaL_errorL(L, "wpe.%s: a looping tween needs a duration", function);
    tween->relative = wpe__field_bool(L, table, "relative", false);
    tween->real_time = wpe__field_bool(L, table, "real_time", false);
    lua_getfield(L, table, "on_done");
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    if (!lua_isfunction(L, -1)) luaL_errorL(L, "wpe.%s: on_done must be a function", function);
    return true;
}

/* Adds a checked tween, referencing on_done (on the stack's top when `has_done`) and `fn_index` (0: none). */
static int wpe__push_new_tween(lua_State* L, wpe__Tween* tween, bool has_done, int fn_index,
                               const char* function) {
    tween->done_ref = has_done ? lua_ref(L, -1) : LUA_NOREF;
    if (has_done) lua_pop(L, 1);
    tween->fn_ref = fn_index ? lua_ref(L, fn_index) : LUA_NOREF;
    const uint32_t id = wpe__script_add_tween(wpe__script_host_from(L), tween);
    if (id == 0) {
        if (tween->done_ref != LUA_NOREF) lua_unref(L, tween->done_ref);
        if (tween->fn_ref != LUA_NOREF) lua_unref(L, tween->fn_ref);
        luaL_errorL(L, "wpe.%s: out of memory", function);
    }
    lua_pushnumber(L, (double)id);
    return 1;
}

static int wpe__api_tween(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    wpe__transform(L, host, entity); /* Raises without one. */
    wpe__Tween tween = {.target = entity};
    lua_getfield(L, 2, "position");
    if (!lua_isnil(L, -1)) {
        tween.to_position = wpe__check_vec3(L, -1);
        tween.props |= WPE__TWEEN_POSITION;
    }
    lua_pop(L, 1);
    lua_getfield(L, 2, "rotation");
    if (!lua_isnil(L, -1)) {
        tween.to_rotation = wpe_quat_from_euler_xyz(wpe__check_vec3(L, -1));
        tween.props |= WPE__TWEEN_ROTATION;
    }
    lua_pop(L, 1);
    lua_getfield(L, 2, "scale");
    if (!lua_isnil(L, -1)) {
        tween.to_scale = wpe__check_vec3(L, -1);
        tween.props |= WPE__TWEEN_SCALE;
    }
    lua_pop(L, 1);
    if (tween.props == 0) luaL_errorL(L, "wpe.tween: give a position, rotation or scale to go to");
    const bool has_done = wpe__check_tween_options(L, 2, "tween", &tween);
    return wpe__push_new_tween(L, &tween, has_done, 0, "tween");
}

static int wpe__api_tween_value(lua_State* L) {
    const double from = luaL_checknumber(L, 1), to = luaL_checknumber(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);
    luaL_checktype(L, 4, LUA_TFUNCTION);
    if (!isfinite(from) || !isfinite(to)) luaL_errorL(L, "wpe.tween_value: from and to must be finite");
    wpe__Tween tween = {
        .target = WPE_ENTITY_NULL, .props = WPE__TWEEN_VALUE, .from_value = from, .to_value = to};
    const bool has_done = wpe__check_tween_options(L, 3, "tween_value", &tween);
    return wpe__push_new_tween(L, &tween, has_done, 4, "tween_value");
}

static int wpe__api_cancel_tween(lua_State* L) {
    const double id = luaL_checknumber(L, 1);
    const bool valid = id >= 1.0 && id <= (double)UINT32_MAX && id == floor(id);
    lua_pushboolean(L, valid && wpe__script_cancel_tween(wpe__script_host_from(L), (uint32_t)id));
    return 1;
}

static int wpe__api_stop_tweens(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    lua_pushnumber(L, wpe__script_stop_tweens(wpe__script_host_from(L), entity));
    return 1;
}

static int wpe__api_is_tweening(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    lua_pushboolean(L, wpe__script_is_tweening(wpe__script_host_from(L), entity));
    return 1;
}

/* The live script component of a handle, or NULL (dead entities and missing scripts are not errors:
 * the receiver of a message may be gone). */
static const WPE_Script* wpe__receiver(lua_State* L, int index) {
    const WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Entity entity = wpe__check_handle(L, index);
    if (!wpe_ecs_is_alive(host->ecs, entity)) return NULL;
    const WPE_Script* s = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SCRIPT);
    return s && !(s->state & WPE__SCRIPT_FAILED) ? s : NULL;
}

static int wpe__api_get_script(lua_State* L) {
    const WPE_Script* s = wpe__receiver(L, 1);
    if (!s) {
        lua_pushnil(L);
        return 1;
    }
    lua_getref(L, s->instance_ref);
    return 1;
}

static int wpe__api_send(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const char* method = luaL_checkstring(L, 2);
    const WPE_Script* s = wpe__receiver(L, 1);
    if (!s) return 0;
    const WPE_Entity entity = (WPE_Entity)lua_tonumber(L, 1);
    const int instance_ref = s->instance_ref;
    const int top = lua_gettop(L); /* Arguments are 3..top. */
    lua_getref(L, instance_ref);
    lua_getfield(L, -1, method);
    if (!lua_isfunction(L, -1)) return 0; /* Receivers that don't handle it ignore it. */
    lua_insert(L, -2);                    /* [fn, instance] */
    for (int a = 3; a <= top; ++a)
        lua_pushvalue(L, a);
    /* Timers the method makes belong to the receiver. An error goes on to the sender (its callback
     * fails), and the callback that called it restores the running instance. */
    const int previous_instance = host->current_instance;
    const WPE_Entity previous_entity = host->current_entity;
    host->current_instance = instance_ref;
    host->current_entity = entity;
    /* Its time is the receiver's (after an error, the calling callback switches back). */
    const uint32_t previous_file = wpe__script_profile_enter(host, s->script);
    lua_call(L, top - 1, LUA_MULTRET);
    wpe__script_profile_switch(host, previous_file);
    host->current_instance = previous_instance;
    host->current_entity = previous_entity;
    return lua_gettop(L) - top;
}

/* ---- Saved data ------------------------------------------------------------------------------------- */

#define WPE__SAVE_NAME_MAX 64u
#define WPE__SAVE_MAX_DEPTH 32

/* Raises unless `name` is a save name: 1-64 letters, digits, '_' or '-'. */
static void wpe__check_save_name(lua_State* L, const char* function, const char* name) {
    const size_t length = strlen(name);
    bool valid = length > 0 && length <= WPE__SAVE_NAME_MAX;
    for (size_t i = 0; valid && i < length; ++i) {
        const char c = name[i];
        valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                c == '-';
    }
    if (!valid)
        luaL_errorL(L, "wpe.%s: '%s' is not a save name (1-64 letters, digits, '_' and '-')", function, name);
}

/* The file of a save: <save directory>/<name>.json. Raises when the application has nowhere to save. */
static void wpe__save_path(lua_State* L, const char* function, const char* name, char* out, size_t capacity) {
    const WPE_ScriptHost* host = wpe__script_host_from(L);
    const char* directory = host->app.save_directory ? host->app.save_directory(host->app.user_data) : NULL;
    if (!directory || !directory[0]) luaL_errorL(L, "wpe.%s: saving isn't available here", function);
    const size_t length = strlen(directory);
    const bool separated = directory[length - 1] == '/' || directory[length - 1] == '\\';
    const int written = snprintf(out, capacity, "%s%s%s.json", directory, separated ? "" : "/", name);
    if (written < 0 || (size_t)written >= capacity)
        luaL_errorL(L, "wpe.%s: the save path is too long", function);
}

/* A table holding exactly the keys 1..n (n > 0) is saved as a list; any other needs string keys. */
static bool wpe__table_is_list(lua_State* L, int table) {
    const int length = lua_objlen(L, table);
    if (length <= 0) return false;
    int keys = 0;
    lua_pushnil(L);
    while (lua_next(L, table)) {
        lua_pop(L, 1);
        ++keys;
    }
    return keys == length;
}

/* Raises unless the value at `index` (absolute) can be saved. */
static void wpe__check_savable(lua_State* L, int index, int depth) {
    switch (lua_type(L, index)) {
    case LUA_TBOOLEAN:
    case LUA_TVECTOR:
        return;
    case LUA_TNUMBER:
        if (!isfinite(lua_tonumber(L, index))) luaL_errorL(L, "wpe.save_data: numbers must be finite");
        return;
    case LUA_TSTRING: {
        size_t length = 0;
        const char* text = lua_tolstring(L, index, &length);
        if (strlen(text) != length) luaL_errorL(L, "wpe.save_data: strings can't hold zero bytes");
        return;
    }
    case LUA_TTABLE:
        break;
    default:
        luaL_errorL(L,
                    "wpe.save_data: a %s can't be saved (numbers, booleans, strings, vectors and tables can)",
                    luaL_typename(L, index));
    }
    if (depth >= WPE__SAVE_MAX_DEPTH)
        luaL_errorL(L, "wpe.save_data: tables nest deeper than %d (or a table contains itself)",
                    WPE__SAVE_MAX_DEPTH);
    luaL_checkstack(L, 4, "wpe.save_data");
    const bool list = wpe__table_is_list(L, index);
    lua_pushnil(L);
    while (lua_next(L, index)) {
        if (!list && lua_type(L, -2) != LUA_TSTRING)
            luaL_errorL(L, "wpe.save_data: table keys must be strings, or 1..n for a list");
        if (!list) {
            size_t length = 0;
            const char* key = lua_tolstring(L, -2, &length);
            if (strlen(key) != length) luaL_errorL(L, "wpe.save_data: keys can't hold zero bytes");
        }
        wpe__check_savable(L, lua_gettop(L), depth + 1);
        lua_pop(L, 1);
    }
}

/* Writes a checked value (raises nothing). Vectors are {"$vector": [x, y, z]}. */
static void wpe__encode(lua_State* L, int index, WPE_JsonWriter* w) {
    switch (lua_type(L, index)) {
    case LUA_TBOOLEAN:
        wpe_json_write_bool(w, lua_toboolean(L, index) != 0);
        return;
    case LUA_TNUMBER:
        wpe_json_write_double(w, lua_tonumber(L, index));
        return;
    case LUA_TSTRING:
        wpe_json_write_string(w, lua_tostring(L, index));
        return;
    case LUA_TVECTOR: {
        const float* v = lua_tovector(L, index);
        wpe_json_write_object_begin(w);
        wpe_json_write_key(w, "$vector");
        wpe_json_write_array_begin(w, true);
        for (int i = 0; i < 3; ++i)
            wpe_json_write_double(w, v[i]);
        wpe_json_write_array_end(w);
        wpe_json_write_object_end(w);
        return;
    }
    default:
        break;
    }
    if (wpe__table_is_list(L, index)) {
        wpe_json_write_array_begin(w, false);
        const int length = lua_objlen(L, index);
        for (int i = 1; i <= length; ++i) {
            lua_rawgeti(L, index, i);
            wpe__encode(L, lua_gettop(L), w);
            lua_pop(L, 1);
        }
        wpe_json_write_array_end(w);
        return;
    }
    wpe_json_write_object_begin(w);
    lua_pushnil(L);
    while (lua_next(L, index)) {
        wpe_json_write_key(w, lua_tostring(L, -2));
        wpe__encode(L, lua_gettop(L), w);
        lua_pop(L, 1);
    }
    wpe_json_write_object_end(w);
}

static int wpe__api_save_data(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    wpe__check_save_name(L, "save_data", name);
    luaL_checkany(L, 2);
    if (lua_isnil(L, 2)) luaL_errorL(L, "wpe.save_data: nothing to save (wpe.delete_data removes a save)");
    wpe__check_savable(L, 2, 0);
    char path[1024];
    wpe__save_path(L, "save_data", name, path, sizeof path);
    char temporary[sizeof path + 4];
    snprintf(temporary, sizeof temporary, "%s.tmp", path);

    /* Nothing below raises until the writer is gone. Written beside the save, then renamed over it, so
     * a crash mid-write never leaves a half-written save. */
    WPE_JsonWriter* w = NULL;
    WPE_Result result = wpe_json_writer_create(&w);
    if (result == WPE_RESULT_OK) {
        wpe__encode(L, 2, w);
        const char* text = NULL;
        size_t size = 0;
        result = wpe_json_writer_finish(w, &text, &size);
        WPE_File* file = NULL;
        if (result == WPE_RESULT_OK) result = wpe_file_open(temporary, true, &file);
        if (result == WPE_RESULT_OK) {
            result = wpe_file_write(file, text, size);
            const WPE_Result closed = wpe_file_close(file);
            if (result == WPE_RESULT_OK) result = closed;
        }
        if (result == WPE_RESULT_OK) result = wpe_path_rename(temporary, path);
    }
    wpe_json_writer_destroy(w);
    if (result != WPE_RESULT_OK)
        luaL_errorL(L, "wpe.save_data: cannot write '%s': %s", path, wpe_result_to_string(result));
    return 0;
}

typedef struct wpe__DecodeOp {
    const WPE_JsonValue* value;
    int ref; /* out */
} wpe__DecodeOp;

/* Pushes a saved JSON value as Lua (may raise: runs protected). */
static void wpe__decode(lua_State* L, const WPE_JsonValue* v, int depth) {
    if (depth > WPE__SAVE_MAX_DEPTH) luaL_errorL(L, "the saved data nests too deep");
    luaL_checkstack(L, 4, "wpe.load_data");
    switch (wpe_json_type(v)) {
    case WPE_JSON_BOOL:
        lua_pushboolean(L, wpe_json_bool(v, false));
        return;
    case WPE_JSON_NUMBER:
        lua_pushnumber(L, wpe_json_number(v, 0.0));
        return;
    case WPE_JSON_STRING:
        lua_pushstring(L, wpe_json_string(v));
        return;
    case WPE_JSON_ARRAY:
        lua_createtable(L, (int)wpe_json_count(v), 0);
        for (uint32_t i = 0; i < wpe_json_count(v); ++i) {
            wpe__decode(L, wpe_json_at(v, i), depth + 1);
            lua_rawseti(L, -2, (int)i + 1);
        }
        return;
    case WPE_JSON_OBJECT: {
        const WPE_JsonValue* vector = wpe_json_get(v, "$vector");
        if (vector && wpe_json_count(v) == 1 && wpe_json_type(vector) == WPE_JSON_ARRAY &&
            wpe_json_count(vector) == 3) {
            lua_pushvector(L, (float)wpe_json_number(wpe_json_at(vector, 0), 0.0),
                           (float)wpe_json_number(wpe_json_at(vector, 1), 0.0),
                           (float)wpe_json_number(wpe_json_at(vector, 2), 0.0));
            return;
        }
        lua_createtable(L, 0, (int)wpe_json_count(v));
        for (uint32_t i = 0; i < wpe_json_count(v); ++i) {
            const char* key = NULL;
            const WPE_JsonValue* member = wpe_json_member(v, i, &key);
            lua_pushstring(L, key);
            wpe__decode(L, member, depth + 1);
            lua_rawset(L, -3);
        }
        return;
    }
    default:
        lua_pushnil(L);
        return;
    }
}

static int wpe__op_decode(lua_State* L) {
    wpe__DecodeOp* op = lua_touserdata(L, 1);
    wpe__decode(L, op->value, 0);
    op->ref = lua_ref(L, -1);
    return 0;
}

static int wpe__api_load_data(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    wpe__check_save_name(L, "load_data", name);
    char path[1024];
    wpe__save_path(L, "load_data", name, path, sizeof path);
    int64_t modified = 0;
    if (wpe_file_modified_time(path, &modified) != WPE_RESULT_OK) {
        lua_pushnil(L); /* Never saved. */
        return 1;
    }
    /* The text and document are freed before anything raises; Lua values are built protected. */
    void* text = NULL;
    size_t size = 0;
    WPE_JsonDocument* doc = NULL;
    WPE_Result result = wpe_file_read_all(path, &text, &size);
    if (result == WPE_RESULT_OK) result = wpe_json_parse(text, size, &doc, NULL);
    char message[256] = "";
    wpe__DecodeOp op = {.ref = LUA_NOREF};
    if (result == WPE_RESULT_OK) {
        op.value = wpe_json_root(doc);
        if (lua_cpcall(L, wpe__op_decode, &op) != 0) {
            snprintf(message, sizeof message, "%s", lua_tostring(L, -1) ? lua_tostring(L, -1) : "VM error");
            lua_pop(L, 1);
            result = WPE_RESULT_ERROR_OUT_OF_MEMORY;
        }
    }
    wpe_json_free(doc);
    wpe_free(text);
    if (result != WPE_RESULT_OK)
        luaL_errorL(L, "wpe.load_data: save '%s' can't be read (%s)", name,
                    message[0] ? message : wpe_result_to_string(result));
    lua_getref(L, op.ref);
    lua_unref(L, op.ref);
    return 1;
}

static int wpe__api_delete_data(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    wpe__check_save_name(L, "delete_data", name);
    char path[1024];
    wpe__save_path(L, "delete_data", name, path, sizeof path);
    int64_t modified = 0;
    const bool exists = wpe_file_modified_time(path, &modified) == WPE_RESULT_OK;
    if (exists && wpe_path_remove(path) != WPE_RESULT_OK)
        luaL_errorL(L, "wpe.delete_data: cannot remove '%s'", path);
    lua_pushboolean(L, exists);
    return 1;
}

/* The saves wpe.list_data walks for: names (with '\0' after each) into `names` while they fit, all counted.
 */
typedef struct wpe__ListOp {
    const char* prefix;
    char* names; /* NULL: count only. */
    size_t capacity, used, count;
} wpe__ListOp;

static bool wpe__list_visit(const char* relative_path, void* user_data) {
    wpe__ListOp* op = user_data;
    const size_t length = strlen(relative_path);
    if (length <= 5 || strcmp(relative_path + length - 5, ".json") != 0) return true;
    const size_t name_length = length - 5;
    if (name_length > WPE__SAVE_NAME_MAX || strncmp(relative_path, op->prefix, strlen(op->prefix)) != 0)
        return true;
    for (size_t i = 0; i < name_length;
         ++i) { /* (save names only: not wpe.bindings.json, nor sub-folders') */
        const char c = relative_path[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
              c == '-'))
            return true;
    }
    if (op->names && op->used + name_length + 1 <= op->capacity) {
        memcpy(op->names + op->used, relative_path, name_length);
        op->names[op->used + name_length] = '\0';
        op->count++;
    } else if (op->names) {
        return false; /* (one more than when counted: a save made meanwhile) */
    } else {
        op->count++;
    }
    op->used += name_length + 1;
    return true;
}

static int wpe__compare_names(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static int wpe__api_list_data(lua_State* L) {
    const char* prefix = luaL_optstring(L, 1, "");
    const WPE_ScriptHost* host = wpe__script_host_from(L);
    const char* directory = host->app.save_directory ? host->app.save_directory(host->app.user_data) : NULL;
    if (!directory || !directory[0]) luaL_errorL(L, "wpe.list_data: saving isn't available here");
    /* Counted first, then gathered into Luau's memory (nothing of the engine's is held when it raises). */
    wpe__ListOp op = {.prefix = prefix};
    if (wpe_directory_walk(directory, wpe__list_visit, &op) != WPE_RESULT_OK)
        luaL_errorL(L, "wpe.list_data: cannot read the save directory");
    const size_t capacity = op.used;
    op = (wpe__ListOp){.prefix = prefix, .capacity = capacity};
    op.names = lua_newuserdata(L, capacity + 1);
    if (capacity > 0 && wpe_directory_walk(directory, wpe__list_visit, &op) != WPE_RESULT_OK)
        luaL_errorL(L, "wpe.list_data: cannot read the save directory");
    const char** sorted = lua_newuserdata(L, (op.count + 1) * sizeof *sorted);
    const char* at = op.names;
    for (size_t i = 0; i < op.count; ++i) {
        sorted[i] = at;
        at += strlen(at) + 1;
    }
    qsort(sorted, op.count, sizeof *sorted, wpe__compare_names);
    lua_createtable(L, (int)op.count, 0);
    for (size_t i = 0; i < op.count; ++i) {
        lua_pushstring(L, sorted[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

static int wpe__api_open_data_folder(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    /* Windows waits here until its file manager has started, easily longer than the script's time budget:
     * that wait isn't the script's. */
    const double before = lua_clock();
    const bool shown = host->app.open_save_folder && host->app.open_save_folder(host->app.user_data);
    if (host->deadline > 0.0) host->deadline += lua_clock() - before;
    lua_pushboolean(L, shown);
    return 1;
}

/* ---- Audio ----------------------------------------------------------------------------------------- */

static WPE_Audio* wpe__audio(lua_State* L) {
    WPE_Audio* audio = wpe__script_host_from(L)->audio;
    if (!audio) luaL_errorL(L, "audio is not enabled for this game");
    return audio;
}

static WPE_AudioBus wpe__check_bus(lua_State* L, float value) {
    if (!(value == WPE_AUDIO_BUS_MASTER || value == WPE_AUDIO_BUS_EFFECTS || value == WPE_AUDIO_BUS_MUSIC ||
          value == WPE_AUDIO_BUS_VOICE || value == WPE_AUDIO_BUS_UI))
        luaL_errorL(
            L, "bus must be wpe.BUS_MASTER, wpe.BUS_EFFECTS, wpe.BUS_MUSIC, wpe.BUS_VOICE or wpe.BUS_UI");
    return (WPE_AudioBus)value;
}

/* Loads a sound by path (cached by the host); raises if it cannot be loaded. */
static WPE_AssetHandle wpe__check_sound(lua_State* L, const char* function, const char* path) {
    const WPE_AssetHandle sound = wpe__script_find_asset(wpe__script_host_from(L), WPE_ASSET_SOUND, path);
    if (sound == WPE_ASSET_NONE) luaL_errorL(L, "wpe.%s: cannot load sound '%s'", function, path);
    return sound;
}

static int wpe__api_play_sound(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const char* path = luaL_checkstring(L, 1);
    WPE_AudioPlayDesc desc = {.volume = 1.0f, .pitch = 1.0f, .bus = WPE_AUDIO_BUS_EFFECTS};
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        desc.volume = wpe__field_number(L, 2, "volume", desc.volume);
        desc.pitch = wpe__field_number(L, 2, "pitch", desc.pitch);
        desc.min_distance = wpe__field_number(L, 2, "min_distance", 0.0f);
        desc.max_distance = wpe__field_number(L, 2, "max_distance", 0.0f);
        desc.bus = wpe__check_bus(L, wpe__field_number(L, 2, "bus", (float)desc.bus));
        desc.loop = wpe__field_bool(L, 2, "loop", false);
        desc.duck = wpe__field_bool(L, 2, "duck", false);
        lua_getfield(L, 2, "position");
        if (!lua_isnil(L, -1)) {
            desc.position = wpe__check_vec3(L, -1);
            desc.spatial = true;
        }
        lua_pop(L, 1);
        if (!(desc.volume >= 0.0f) || !(desc.pitch > 0.0f))
            luaL_errorL(L, "wpe.play_sound: invalid volume or pitch");
    }
    const WPE_AssetHandle sound = wpe__check_sound(L, "play_sound", path);
    lua_pushnumber(L, (double)wpe_audio_play(audio, sound, &desc)); /* 0 when no voice was free. */
    return 1;
}

static int wpe__api_stop_sound(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const double voice = luaL_checknumber(L, 1);
    if (voice >= 1.0 && voice <= (double)UINT32_MAX && voice == floor(voice))
        wpe_audio_stop(audio, (WPE_Voice)voice);
    return 0;
}

static int wpe__api_set_sound_volume(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const double voice = luaL_checknumber(L, 1);
    const double volume = luaL_checknumber(L, 2);
    const double seconds = luaL_optnumber(L, 3, 0.0);
    if (!(volume >= 0.0 && volume <= 1e3) || !(seconds >= 0.0 && seconds <= 3600.0))
        luaL_errorL(L, "wpe.set_sound_volume: volume must be 0..1000 and seconds 0..3600");
    if (voice >= 1.0 && voice <= (double)UINT32_MAX && voice == floor(voice))
        wpe_audio_set_voice_volume(audio, (WPE_Voice)voice, (float)volume, (float)seconds);
    return 0;
}

static int wpe__api_set_sound_pitch(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const double voice = luaL_checknumber(L, 1);
    const double pitch = luaL_checknumber(L, 2);
    if (!(pitch > 0.0 && pitch <= 1e3))
        luaL_errorL(L, "wpe.set_sound_pitch: pitch must be above 0 (at most 1000)");
    if (voice >= 1.0 && voice <= (double)UINT32_MAX && voice == floor(voice))
        wpe_audio_set_voice_pitch(audio, (WPE_Voice)voice, (float)pitch);
    return 0;
}

static int wpe__api_add_audio_source(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "add_audio_source");
    wpe__audio(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    lua_getfield(L, 2, "sound");
    const char* path = luaL_checkstring(L, -1); /* Stays valid: the table keeps the string alive. */
    lua_pop(L, 1);
    WPE_AudioSource source = wpe_audio_source_default(WPE_ASSET_NONE);
    source.volume = wpe__field_number(L, 2, "volume", source.volume);
    source.pitch = wpe__field_number(L, 2, "pitch", source.pitch);
    source.min_distance = wpe__field_number(L, 2, "min_distance", source.min_distance);
    source.max_distance = wpe__field_number(L, 2, "max_distance", source.max_distance);
    source.bus = wpe__check_bus(L, wpe__field_number(L, 2, "bus", (float)source.bus));
    source.loop = wpe__field_bool(L, 2, "loop", source.loop);
    source.spatial = wpe__field_bool(L, 2, "spatial", source.spatial);
    source.duck = wpe__field_bool(L, 2, "duck", source.duck);
    source.playing = wpe__field_bool(L, 2, "play", true);
    if (!(source.volume >= 0.0f) || !(source.pitch > 0.0f) || !(source.min_distance > 0.0f) ||
        !(source.max_distance >= source.min_distance))
        luaL_errorL(L, "wpe.add_audio_source: invalid volume, pitch or distances");
    source.sound = wpe__check_sound(L, "add_audio_source", path);
    /* Replaces an existing source (the component owns a reference to its sound). */
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_AUDIO_SOURCE))
        wpe__raise_result(L, "add_audio_source",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_AUDIO_SOURCE));
    wpe__raise_result(L, "add_audio_source",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_AUDIO_SOURCE, &source, NULL));
    return 0;
}

static int wpe__api_remove_audio_source(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_audio_source");
    wpe__audio(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_AUDIO_SOURCE))
        wpe__raise_result(L, "remove_audio_source",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_AUDIO_SOURCE));
    return 0;
}

static WPE_AudioSource* wpe__check_audio_source(lua_State* L, WPE_Entity entity) {
    wpe__audio(L);
    WPE_AudioSource* source =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_AUDIO_SOURCE);
    if (!source) luaL_errorL(L, "entity 0x%08x has no audio source", entity);
    return source;
}

static int wpe__api_set_audio_playing(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const bool playing = luaL_checkboolean(L, 2);
    wpe__check_audio_source(L, entity)->playing = playing;
    return 0;
}

static int wpe__api_is_audio_playing(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    lua_pushboolean(L, wpe__check_audio_source(L, entity)->playing);
    return 1;
}

static int wpe__api_play_music(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const char* path = luaL_checkstring(L, 1);
    const float fade = (float)luaL_optnumber(L, 2, 0.0);
    const bool loop = lua_isnoneornil(L, 3) ? true : luaL_checkboolean(L, 3);
    wpe__raise_result(L, "play_music", wpe_audio_play_music(audio, path, fade, loop));
    return 0;
}

static int wpe__api_stop_music(lua_State* L) {
    wpe_audio_stop_music(wpe__audio(L), (float)luaL_optnumber(L, 1, 0.0));
    return 0;
}

static int wpe__api_music_position(lua_State* L) {
    const double position = wpe_audio_music_position(wpe__audio(L));
    if (position < 0.0) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, position);
    }
    return 1;
}

static int wpe__api_music_length(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const double length = wpe_audio_music_length(audio);
    if (wpe_audio_music_position(audio) < 0.0 || length <= 0.0) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, length);
    }
    return 1;
}

static int wpe__api_seek_music(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const double seconds = luaL_checknumber(L, 1);
    if (!(seconds >= 0.0) || !isfinite(seconds)) luaL_errorL(L, "wpe.seek_music: seconds must be >= 0");
    lua_pushboolean(L, wpe_audio_seek_music(audio, seconds) == WPE_RESULT_OK); /* False: no music playing. */
    return 1;
}

static int wpe__api_set_ducking(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    WPE_AudioDucking ducking = wpe_audio_ducking(audio);
    ducking.volume = wpe__field_number(L, 1, "volume", ducking.volume);
    ducking.attack = wpe__field_number(L, 1, "attack", ducking.attack);
    ducking.release = wpe__field_number(L, 1, "release", ducking.release);
    if (!(ducking.volume >= 0.0f && ducking.volume <= 1.0f) ||
        !(ducking.attack >= 0.0f && ducking.attack <= 10.0f) ||
        !(ducking.release >= 0.0f && ducking.release <= 10.0f))
        luaL_errorL(L, "wpe.set_ducking: volume is 0..1, attack and release 0..10 seconds");
    wpe__raise_result(L, "set_ducking", wpe_audio_set_ducking(audio, &ducking));
    return 0;
}

static int wpe__api_get_ducking(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const WPE_AudioDucking ducking = wpe_audio_ducking(audio);
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, ducking.volume);
    lua_setfield(L, -2, "volume");
    lua_pushnumber(L, ducking.attack);
    lua_setfield(L, -2, "attack");
    lua_pushnumber(L, ducking.release);
    lua_setfield(L, -2, "release");
    lua_pushboolean(L, wpe_audio_ducked(audio));
    lua_setfield(L, -2, "active");
    return 1;
}

static int wpe__api_set_volume(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const WPE_AudioBus bus = wpe__check_bus(L, (float)luaL_checknumber(L, 1));
    const float volume = (float)luaL_checknumber(L, 2);
    if (!(volume >= 0.0f) || !isfinite(volume)) luaL_errorL(L, "wpe.set_volume: volume must be >= 0");
    wpe_audio_set_volume(audio, bus, volume);
    return 0;
}

static int wpe__api_set_lowpass(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    const WPE_AudioBus bus = wpe__check_bus(L, (float)luaL_checknumber(L, 1));
    const float hz = (float)luaL_checknumber(L, 2);
    if (!(hz >= 0.0f) || !isfinite(hz)) luaL_errorL(L, "wpe.set_lowpass: hz must be >= 0 (0: off)");
    wpe_audio_set_lowpass(audio, bus, hz);
    return 0;
}

static int wpe__api_get_lowpass(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    lua_pushnumber(L, wpe_audio_lowpass(audio, wpe__check_bus(L, (float)luaL_checknumber(L, 1))));
    return 1;
}

static int wpe__api_get_volume(lua_State* L) {
    WPE_Audio* audio = wpe__audio(L);
    lua_pushnumber(L, wpe_audio_volume(audio, wpe__check_bus(L, (float)luaL_checknumber(L, 1))));
    return 1;
}

/* ---- Input ----------------------------------------------------------------------------------------- */

static WPE_Input* wpe__input(lua_State* L) {
    WPE_Input* input = wpe__script_host_from(L)->input;
    if (!input) luaL_errorL(L, "input is not enabled for this game");
    return input;
}

/* Players are numbered 1..WPE_INPUT_MAX_PLAYERS in Luau. */
static uint32_t wpe__check_player(lua_State* L, int index) {
    const double player = luaL_checknumber(L, index);
    if (!(player >= 1.0 && player <= (double)WPE_INPUT_MAX_PLAYERS && player == floor(player)))
        luaL_errorL(L, "argument #%d: player must be a whole number from 1 to %u", index,
                    WPE_INPUT_MAX_PLAYERS);
    return (uint32_t)player - 1u;
}

/* Optional player argument: nil means any player (every device). */
static uint32_t wpe__opt_player(lua_State* L, int index) {
    return lua_isnoneornil(L, index) ? WPE_INPUT_ANY_PLAYER : wpe__check_player(L, index);
}

static WPE_InputAction wpe__check_action(lua_State* L, WPE_Input* input, int index) {
    const char* name = luaL_checkstring(L, index);
    const WPE_InputAction action = wpe_input_find_action(input, name);
    if (action == WPE_INPUT_ACTION_NONE) luaL_errorL(L, "unknown input action '%s'", name);
    return action;
}

static WPE_Key wpe__check_key(lua_State* L, int index) {
    const char* name = luaL_checkstring(L, index);
    WPE_Key key = WPE_KEY_UNKNOWN;
    if (!wpe_input_key_from_name(name, &key)) luaL_errorL(L, "unknown key name '%s'", name);
    return key;
}

static WPE_MouseButton wpe__check_mouse_button(lua_State* L, int index) {
    const char* name = luaL_checkstring(L, index);
    WPE_MouseButton button = WPE_MOUSE_LEFT;
    if (!wpe_input_mouse_button_from_name(name, &button)) luaL_errorL(L, "unknown mouse button '%s'", name);
    return button;
}

static WPE_GamepadButton wpe__check_pad_button(lua_State* L, int index) {
    const char* name = luaL_checkstring(L, index);
    WPE_GamepadButton button = WPE_PAD_SOUTH;
    if (!wpe_input_pad_button_from_name(name, &button)) luaL_errorL(L, "unknown gamepad button '%s'", name);
    return button;
}

static WPE_GamepadAxis wpe__check_pad_axis(lua_State* L, int index) {
    const char* name = luaL_checkstring(L, index);
    WPE_GamepadAxis axis = WPE_PAD_LEFT_X;
    if (!wpe_input_pad_axis_from_name(name, &axis)) luaL_errorL(L, "unknown gamepad axis '%s'", name);
    return axis;
}

static int wpe__api_action_down(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action = wpe__check_action(L, input, 1);
    lua_pushboolean(L, wpe_input_action_down(input, action, wpe__opt_player(L, 2)));
    return 1;
}

static int wpe__api_action_pressed(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action = wpe__check_action(L, input, 1);
    lua_pushboolean(L, wpe_input_action_pressed(input, action, wpe__opt_player(L, 2)));
    return 1;
}

static int wpe__api_action_released(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action = wpe__check_action(L, input, 1);
    lua_pushboolean(L, wpe_input_action_released(input, action, wpe__opt_player(L, 2)));
    return 1;
}

static int wpe__api_action_value(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action = wpe__check_action(L, input, 1);
    lua_pushnumber(L, wpe_input_action_value(input, action, wpe__opt_player(L, 2)));
    return 1;
}

static int wpe__api_key_down(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    lua_pushboolean(L, wpe_input_key_down(input, wpe__check_key(L, 1)));
    return 1;
}

static int wpe__api_key_pressed(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    lua_pushboolean(L, wpe_input_key_pressed(input, wpe__check_key(L, 1)));
    return 1;
}

static int wpe__api_key_released(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    lua_pushboolean(L, wpe_input_key_released(input, wpe__check_key(L, 1)));
    return 1;
}

static int wpe__api_mouse_down(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    lua_pushboolean(L, wpe_input_mouse_down(input, wpe__check_mouse_button(L, 1)));
    return 1;
}

static int wpe__api_mouse_pressed(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    lua_pushboolean(L, wpe_input_mouse_pressed(input, wpe__check_mouse_button(L, 1)));
    return 1;
}

static int wpe__api_mouse_released(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    lua_pushboolean(L, wpe_input_mouse_released(input, wpe__check_mouse_button(L, 1)));
    return 1;
}

static int wpe__api_mouse_position(lua_State* L) {
    float x = 0.0f, y = 0.0f;
    wpe_input_mouse_position(wpe__input(L), &x, &y);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    return 2;
}

static int wpe__api_mouse_delta(lua_State* L) {
    float x = 0.0f, y = 0.0f;
    wpe_input_mouse_delta(wpe__input(L), &x, &y);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    return 2;
}

static int wpe__api_mouse_wheel(lua_State* L) {
    float x = 0.0f, y = 0.0f;
    wpe_input_mouse_wheel(wpe__input(L), &x, &y);
    lua_pushnumber(L, y);
    return 1;
}

static int wpe__api_set_mouse_captured(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    wpe_input_set_mouse_captured(input, luaL_checkboolean(L, 1));
    return 0;
}

static int wpe__api_is_mouse_captured(lua_State* L) {
    lua_pushboolean(L, wpe_input_mouse_captured(wpe__input(L)));
    return 1;
}

static int wpe__api_gamepad_count(lua_State* L) {
    lua_pushnumber(L, wpe_input_gamepad_count(wpe__input(L)));
    return 1;
}

static int wpe__api_gamepad_connected(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    lua_pushboolean(L, wpe_input_gamepad_connected(input, wpe__check_player(L, 1)));
    return 1;
}

static int wpe__api_gamepad_name(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const char* name = wpe_input_gamepad_name(input, wpe__check_player(L, 1));
    if (name) {
        lua_pushstring(L, name);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

static int wpe__api_gamepad_down(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_GamepadButton button = wpe__check_pad_button(L, 1);
    lua_pushboolean(L, wpe_input_gamepad_down(input, wpe__opt_player(L, 2), button));
    return 1;
}

static int wpe__api_gamepad_pressed(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_GamepadButton button = wpe__check_pad_button(L, 1);
    lua_pushboolean(L, wpe_input_gamepad_pressed(input, wpe__opt_player(L, 2), button));
    return 1;
}

static int wpe__api_gamepad_released(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_GamepadButton button = wpe__check_pad_button(L, 1);
    lua_pushboolean(L, wpe_input_gamepad_released(input, wpe__opt_player(L, 2), button));
    return 1;
}

static int wpe__api_gamepad_axis(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_GamepadAxis axis = wpe__check_pad_axis(L, 1);
    lua_pushnumber(L, wpe_input_gamepad_axis(input, wpe__opt_player(L, 2), axis));
    return 1;
}

static int wpe__api_rumble(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const float low = (float)luaL_checknumber(L, 1);
    const float high = (float)luaL_checknumber(L, 2);
    const float seconds = (float)luaL_checknumber(L, 3);
    const uint32_t player = wpe__opt_player(L, 4);
    bool any = false;
    for (uint32_t p = 0; p < WPE_INPUT_MAX_PLAYERS; ++p) {
        if (player == WPE_INPUT_ANY_PLAYER || player == p)
            any |= wpe_input_rumble(input, p, low, high, seconds) == WPE_RESULT_OK;
    }
    lua_pushboolean(L, any);
    return 1;
}

/* ---- Input: rebinding and prompts --------------------------------------------------------------------- */

static const char* const wpe__binding_sources[] = {"key", "mouse_button", "pad_button", "pad_axis"};
static const char* const wpe__binding_ranges[] = {"full", "positive", "negative"};

/* Pushes a binding as the project file writes it: {key = "space"}, plus scale (when not 1) and range (axes,
 * when not full). */
static void wpe__push_binding(lua_State* L, const WPE_InputBinding* b) {
    const char* name = NULL;
    switch (b->source) {
    case WPE_INPUT_SOURCE_KEY:
        name = wpe_input_key_name(b->code);
        break;
    case WPE_INPUT_SOURCE_MOUSE_BUTTON:
        name = wpe_input_mouse_button_name((WPE_MouseButton)b->code);
        break;
    case WPE_INPUT_SOURCE_PAD_BUTTON:
        name = wpe_input_pad_button_name((WPE_GamepadButton)b->code);
        break;
    case WPE_INPUT_SOURCE_PAD_AXIS:
        name = wpe_input_pad_axis_name((WPE_GamepadAxis)b->code);
        break;
    }
    lua_createtable(L, 0, 3);
    lua_pushstring(L, name ? name : "?");
    lua_setfield(L, -2, wpe__binding_sources[b->source]);
    const float scale = b->scale != 0.0f ? b->scale : 1.0f;
    if (scale != 1.0f) {
        lua_pushnumber(L, scale);
        lua_setfield(L, -2, "scale");
    }
    if (b->source == WPE_INPUT_SOURCE_PAD_AXIS && b->range != WPE_AXIS_FULL) {
        lua_pushstring(L, wpe__binding_ranges[b->range]);
        lua_setfield(L, -2, "range");
    }
}

/* Reads a binding table (the project file's schema); raises on anything else. */
static WPE_InputBinding wpe__check_binding(lua_State* L, int index, const char* function) {
    if (lua_type(L, index) != LUA_TTABLE)
        luaL_errorL(L, "wpe.%s: a binding is a table such as {key = \"space\"} or {pad_button = \"south\"}",
                    function);
    index = lua_absindex(L, index);
    WPE_InputBinding b = {.scale = 1.0f, .range = WPE_AXIS_FULL};
    int sources = 0;
    lua_pushnil(L);
    while (lua_next(L, index)) {
        const char* key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : NULL;
        bool known = false;
        for (uint32_t s = 0; key && s < 4; ++s) {
            if (strcmp(key, wpe__binding_sources[s]) != 0) continue;
            known = true;
            ++sources;
            b.source = (WPE_InputSource)s;
            const char* name = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
            bool valid = false;
            switch (b.source) {
            case WPE_INPUT_SOURCE_KEY:
                valid = wpe_input_key_from_name(name, &b.code);
                break;
            case WPE_INPUT_SOURCE_MOUSE_BUTTON: {
                WPE_MouseButton button = WPE_MOUSE_LEFT;
                valid = wpe_input_mouse_button_from_name(name, &button);
                b.code = (uint32_t)button;
                break;
            }
            case WPE_INPUT_SOURCE_PAD_BUTTON: {
                WPE_GamepadButton button = WPE_PAD_SOUTH;
                valid = wpe_input_pad_button_from_name(name, &button);
                b.code = (uint32_t)button;
                break;
            }
            case WPE_INPUT_SOURCE_PAD_AXIS: {
                WPE_GamepadAxis axis = WPE_PAD_LEFT_X;
                valid = wpe_input_pad_axis_from_name(name, &axis);
                b.code = (uint32_t)axis;
                break;
            }
            }
            if (!valid)
                luaL_errorL(L, "wpe.%s: unknown %s name '%s'", function, key,
                            name ? name : luaL_typename(L, -1));
        }
        if (key && strcmp(key, "scale") == 0) {
            known = true;
            const double scale = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : 0.0;
            if (!(scale != 0.0 && isfinite(scale) && fabs(scale) <= 100.0))
                luaL_errorL(L, "wpe.%s: a binding's scale is a number from -100 to 100, not 0", function);
            b.scale = (float)scale;
        } else if (key && strcmp(key, "range") == 0) {
            known = true;
            const char* range = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            uint32_t r = 0;
            while (r < 3 && strcmp(range, wpe__binding_ranges[r]) != 0)
                ++r;
            if (r == 3) luaL_errorL(L, "wpe.%s: range is \"full\", \"positive\" or \"negative\"", function);
            b.range = (WPE_AxisRange)r;
        }
        if (!known)
            luaL_errorL(
                L,
                "wpe.%s: a binding has no field '%s' (key, mouse_button, pad_button, pad_axis, scale, range)",
                function, key ? key : luaL_typename(L, -2));
        lua_pop(L, 1);
    }
    if (sources != 1)
        luaL_errorL(L, "wpe.%s: a binding names exactly one of key, mouse_button, pad_button and pad_axis",
                    function);
    if (b.range != WPE_AXIS_FULL && b.source != WPE_INPUT_SOURCE_PAD_AXIS)
        luaL_errorL(L, "wpe.%s: range applies to pad axes only", function);
    return b;
}

static int wpe__api_input_actions(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const uint32_t count = wpe_input_action_count(input);
    lua_createtable(L, (int)count, 0);
    for (uint32_t a = 0; a < count; ++a) {
        lua_pushstring(L, wpe_input_action_desc(input, a)->name);
        lua_rawseti(L, -2, (int)a + 1);
    }
    return 1;
}

static int wpe__api_get_bindings(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action = wpe__check_action(L, input, 1);
    const bool defaults = lua_isnoneornil(L, 2) ? false : luaL_checkboolean(L, 2);
    const WPE_InputActionDesc* desc =
        defaults ? wpe_input_action_default(input, action - 1) : wpe_input_action_desc(input, action - 1);
    lua_createtable(L, (int)desc->binding_count, 0);
    for (uint32_t b = 0; b < desc->binding_count; ++b) {
        wpe__push_binding(L, &desc->bindings[b]);
        lua_rawseti(L, -2, (int)b + 1);
    }
    return 1;
}

/* Keeps the player's bindings for the next run, when the application can. */
static void wpe__save_bindings(lua_State* L) {
    const WPE_ScriptHost* host = wpe__script_host_from(L);
    if (host->app.save_bindings) (void)host->app.save_bindings(host->app.user_data); /* Logged. */
}

static int wpe__api_set_bindings(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action = wpe__check_action(L, input, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const int count = lua_objlen(L, 2);
    if (count > (int)WPE_INPUT_MAX_BINDINGS)
        luaL_errorL(L, "wpe.set_bindings: at most %u bindings", WPE_INPUT_MAX_BINDINGS);
    WPE_InputBinding bindings[WPE_INPUT_MAX_BINDINGS];
    for (int i = 0; i < count; ++i) {
        lua_rawgeti(L, 2, i + 1);
        bindings[i] = wpe__check_binding(L, -1, "set_bindings");
        lua_pop(L, 1);
    }
    wpe__raise_result(L, "set_bindings", wpe_input_set_bindings(input, action, bindings, (uint32_t)count));
    wpe__save_bindings(L);
    return 0;
}

static int wpe__api_reset_bindings(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action =
        lua_isnoneornil(L, 1) ? WPE_INPUT_ACTION_NONE : wpe__check_action(L, input, 1);
    wpe_input_reset_bindings(input, action);
    wpe__save_bindings(L);
    return 0;
}

static int wpe__api_listen_binding(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const char* device = luaL_optstring(L, 1, "any");
    uint32_t devices = 0;
    if (strcmp(device, "keyboard") == 0) {
        devices = WPE_INPUT_LISTEN_KEYBOARD;
    } else if (strcmp(device, "gamepad") == 0) {
        devices = WPE_INPUT_LISTEN_GAMEPAD;
    } else if (strcmp(device, "any") != 0) {
        luaL_errorL(L, "wpe.listen_binding: device is \"keyboard\", \"gamepad\" or \"any\" (not '%s')",
                    device);
    }
    wpe_input_listen(input, devices, wpe__opt_player(L, 2));
    return 0;
}

static int wpe__api_heard_binding(lua_State* L) {
    WPE_InputBinding binding;
    if (wpe_input_take_heard(wpe__input(L), &binding)) {
        wpe__push_binding(L, &binding);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

static int wpe__api_stop_listening(lua_State* L) {
    wpe_input_stop_listening(wpe__input(L));
    return 0;
}

static int wpe__api_is_listening(lua_State* L) {
    lua_pushboolean(L, wpe_input_listening(wpe__input(L)));
    return 1;
}

static int wpe__api_input_device(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const uint32_t player = wpe__opt_player(L, 1);
    if (wpe_input_last_device(input, player) == WPE_INPUT_DEVICE_KEYBOARD) {
        lua_pushstring(L, "keyboard");
        return 1;
    }
    lua_pushstring(L, "gamepad");
    lua_pushstring(L, wpe_input_gamepad_style_name(wpe_input_gamepad_style(input, player)));
    return 2;
}

/* Who the keyboard and mouse belong to (split screen with one pad: the keyboard for player 2). */
static int wpe__api_set_keyboard_player(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const uint32_t player = wpe__check_player(L, 1);
    WPE_InputSettings settings = wpe_input_settings(input);
    settings.keyboard_player = player;
    if (wpe_input_set_settings(input, &settings) != WPE_RESULT_OK)
        luaL_errorL(L, "wpe.set_keyboard_player: the input settings refused player %u", player + 1);
    return 0;
}

static int wpe__api_get_keyboard_player(lua_State* L) {
    lua_pushnumber(L, (double)wpe_input_settings(wpe__input(L)).keyboard_player + 1.0);
    return 1;
}

static int wpe__api_action_prompt(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputAction action = wpe__check_action(L, input, 1);
    const uint32_t player = wpe__opt_player(L, 2);
    const double direction = luaL_optnumber(L, 3, 0.0);
    if (!(direction == 0.0 || direction == 1.0 || direction == -1.0))
        luaL_errorL(L, "wpe.action_prompt: direction is 1, -1 or nil");
    const WPE_InputBinding* binding = wpe_input_action_prompt(input, action, player, (int)direction);
    if (!binding) {
        lua_pushnil(L);
        return 1;
    }
    char label[64];
    wpe_input_binding_label(binding, wpe_input_gamepad_style(input, player), label, sizeof label);
    lua_pushstring(L, label);
    wpe__push_binding(L, binding);
    return 2;
}

static int wpe__api_binding_label(lua_State* L) {
    WPE_Input* input = wpe__input(L);
    const WPE_InputBinding binding = wpe__check_binding(L, 1, "binding_label");
    WPE_GamepadStyle style = wpe_input_gamepad_style(input, WPE_INPUT_ANY_PLAYER);
    if (!lua_isnoneornil(L, 2) && !wpe_input_gamepad_style_from_name(luaL_checkstring(L, 2), &style))
        luaL_errorL(L, "wpe.binding_label: style is \"xbox\", \"playstation\", \"nintendo\" or \"generic\"");
    char label[64];
    wpe_input_binding_label(&binding, style, label, sizeof label);
    lua_pushstring(L, label);
    return 1;
}

/* ---- Profiling --------------------------------------------------------------------------------------- */

static const WPE_ScriptApp* wpe__app(lua_State* L, bool available, const char* function); /* Below. */

static int wpe__api_profile_begin(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    size_t length = 0;
    const char* name = luaL_checklstring(L, 1, &length);
    if (length == 0 || length >= WPE__PROFILE_NAME_MAX || strlen(name) != length)
        luaL_errorL(L, "wpe.profile_begin: a section's name is 1 to %u characters",
                    WPE__PROFILE_NAME_MAX - 1);
    if (!host->profiling) return 0; /* Costs next to nothing when nobody looks. */
    if (host->section_depth >= WPE__PROFILE_DEPTH)
        luaL_errorL(L, "wpe.profile_begin: sections nest at most %u deep (a profile_end missing?)",
                    WPE__PROFILE_DEPTH);
    uint32_t index = 0;
    while (index < host->section_count && strcmp(host->sections[index].name, name) != 0)
        ++index;
    if (index == host->section_count) {
        if (host->section_count == WPE__PROFILE_SECTIONS)
            luaL_errorL(L, "wpe.profile_begin: at most %u different sections", WPE__PROFILE_SECTIONS);
        wpe__ProfileSection* section = &host->sections[host->section_count++];
        *section = (wpe__ProfileSection){0};
        memcpy(section->name, name, length + 1);
    }
    ++host->sections[index].calls;
    host->section_stack[host->section_depth].section = index;
    host->section_stack[host->section_depth].start = lua_clock();
    ++host->section_depth;
    return 0;
}

static int wpe__api_profile_end(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    /* Nothing open is not an error: the profiler may have been turned on after the section began (that
     * profile_begin was ignored), and showing the profiler must never break a game. */
    if (host->profiling && host->section_depth > 0)
        wpe__script_profile_close_sections(host, host->section_depth - 1);
    return 0;
}

static int wpe__api_show_profiler(lua_State* L) {
    const bool shown = luaL_checkboolean(L, 1);
    const WPE_ScriptApp* app =
        wpe__app(L, wpe__script_host_from(L)->app.show_profiler != NULL, "show_profiler");
    app->show_profiler(app->user_data, shown);
    return 0;
}

static int wpe__api_set_interpolation(lua_State* L) {
    const bool on = luaL_checkboolean(L, 1);
    const WPE_ScriptApp* app =
        wpe__app(L, wpe__script_host_from(L)->app.set_interpolation != NULL, "set_interpolation");
    app->set_interpolation(app->user_data, on);
    return 0;
}

static int wpe__api_get_interpolation(lua_State* L) {
    const WPE_ScriptApp* app =
        wpe__app(L, wpe__script_host_from(L)->app.get_interpolation != NULL, "get_interpolation");
    lua_pushboolean(L, app->get_interpolation(app->user_data));
    return 1;
}

static int wpe__api_skip_interpolation(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_ScriptApp* app =
        wpe__app(L, wpe__script_host_from(L)->app.skip_interpolation != NULL, "skip_interpolation");
    app->skip_interpolation(app->user_data, entity);
    return 0;
}

static int wpe__api_get_profile(lua_State* L) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.profile != NULL, "get_profile");
    const WPE_ProfileEntry* entries = NULL;
    const uint32_t count = app->profile(app->user_data, &entries);
    static const char* const kinds[] = {"system", "script", "section"};
    lua_createtable(L, (int)count, 0);
    for (uint32_t i = 0; i < count; ++i) {
        const WPE_ProfileEntry* e = &entries[i];
        lua_createtable(L, 0, 6);
        lua_pushstring(L, e->name);
        lua_setfield(L, -2, "name");
        lua_pushstring(L, kinds[e->kind <= WPE_PROFILE_SECTION ? e->kind : 0]);
        lua_setfield(L, -2, "kind");
        lua_pushnumber(L, e->ms);
        lua_setfield(L, -2, "ms");
        lua_pushnumber(L, e->average_ms);
        lua_setfield(L, -2, "average");
        lua_pushnumber(L, e->peak_ms);
        lua_setfield(L, -2, "peak");
        lua_pushnumber(L, e->calls);
        lua_setfield(L, -2, "calls");
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

/* ---- Application: scenes, camera, exit ------------------------------------------------------------- */

static const WPE_ScriptApp* wpe__app(lua_State* L, bool available, const char* function) {
    if (!available) luaL_errorL(L, "wpe.%s is not available in this application", function);
    return &wpe__script_host_from(L)->app;
}

static int wpe__api_load_scene(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_ScriptApp* app = wpe__app(L, host->app.load_scene != NULL, "load_scene");
    const char* path = luaL_checkstring(L, 1);
    if (!wpe_vfs_path_is_valid(path) || !wpe_vfs_exists(wpe_asset_manager_vfs(host->assets), path))
        luaL_errorL(L, "wpe.load_scene: scene '%s' not found", path);
    WPE_Transition transition = wpe_transition_default(WPE_TRANSITION_NONE);
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        lua_getfield(L, 2, "transition");
        if (!wpe_transition_from_name(luaL_checkstring(L, -1), &transition.kind))
            luaL_errorL(
                L,
                "wpe.load_scene: transition must be \"fade\", \"wipe\", \"iris\", \"dissolve\" or \"none\"");
        lua_pop(L, 1);
        transition.duration = wpe__field_number(L, 2, "duration", transition.duration);
        transition.center_x = wpe__field_number(L, 2, "center_x", transition.center_x);
        transition.center_y = wpe__field_number(L, 2, "center_y", transition.center_y);
        if (!(transition.duration > 0.0f && transition.duration <= 60.0f))
            luaL_errorL(L, "wpe.load_scene: duration must be 0..60 seconds (each way)");
        if (!isfinite(transition.center_x) || !isfinite(transition.center_y))
            luaL_errorL(L, "wpe.load_scene: center_x and center_y must be finite");
        lua_getfield(L, 2, "color");
        if (!lua_isnil(L, -1)) {
            const WPE_Vec4 color = wpe_color_to_vec4(wpe__opt_color(L, -1));
            transition.color = wpe_vec3(color.x, color.y, color.z);
        }
        lua_pop(L, 1);
    }
    app->load_scene(app->user_data, path, transition.kind == WPE_TRANSITION_NONE ? NULL : &transition);
    return 0;
}

static int wpe__api_quit(lua_State* L) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.quit != NULL, "quit");
    app->quit(app->user_data);
    return 0;
}

static int wpe__api_set_camera(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_ScriptApp* app = wpe__app(L, host->app.set_camera != NULL, "set_camera");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (!wpe_ecs_has_component(host->ecs, entity, WPE_COMP_CAMERA))
        luaL_errorL(L, "entity 0x%08x has no camera", entity);
    app->set_camera(app->user_data, entity);
    return 0;
}

static int wpe__api_get_camera(lua_State* L) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.get_camera != NULL, "get_camera");
    const WPE_Entity camera = app->get_camera(app->user_data);
    if (camera != WPE_ENTITY_NULL) {
        lua_pushnumber(L, (double)camera);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

static int wpe__api_get_scene(lua_State* L) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.scene_name != NULL, "get_scene");
    const char* name = app->scene_name(app->user_data);
    lua_pushstring(L, name ? name : "");
    return 1;
}

static int wpe__api_screen_size(lua_State* L) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.screen_size != NULL, "screen_size");
    uint32_t width = 0, height = 0;
    app->screen_size(app->user_data, &width, &height);
    lua_pushnumber(L, width);
    lua_pushnumber(L, height);
    return 2;
}

/* wpe.capture_screen([slot = 1]) -> image path: this frame as the scene renders it (before post effects and
 * 2D), kept in a slot until captured again. */
static int wpe__api_capture_screen(lua_State* L) {
    const WPE_ScriptApp* app =
        wpe__app(L, wpe__script_host_from(L)->app.capture_screen != NULL, "capture_screen");
    const double slot = luaL_optnumber(L, 1, 1.0);
    if (!(slot >= 1.0 && slot <= 8.0 && slot == floor(slot)))
        luaL_errorL(L, "wpe.capture_screen: slots are 1 to 8");
    const char* path = app->capture_screen(app->user_data, (uint32_t)slot);
    if (!path) luaL_errorL(L, "wpe.capture_screen: the frame can't be captured (see the log)");
    lua_pushstring(L, path);
    return 1;
}

/* wpe.world_to_screen(position) -> x, y, in_front: where a world point shows on screen, in pixels (from the
 * top-left), through the current camera. */
static int wpe__api_world_to_screen(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_ScriptApp* app =
        wpe__app(L, host->app.get_camera != NULL && host->app.screen_size != NULL, "world_to_screen");
    const WPE_Vec3 p = wpe__check_vec3(L, 1);
    uint32_t width = 0, height = 0;
    app->screen_size(app->user_data, &width, &height);
    /* The view from the camera's current placement: its cached world matrix is only refreshed once a frame,
     * after scripts may have moved it. */
    const WPE_Entity camera = app->get_camera(app->user_data);
    WPE_Mat4 view, projection, world, rigid;
    WPE_Vec3 position, scale;
    WPE_Quat rotation;
    if (!wpe_scene_camera_matrices(host->ecs, camera, height ? (float)width / (float)height : 1.0f, &view,
                                   &projection) ||
        !wpe_scene_compute_world_matrix(host->ecs, camera, &world) ||
        !wpe_mat4_decompose(&world, &position, &rotation, &scale))
        luaL_errorL(L, "wpe.world_to_screen: there is no camera");
    rigid = wpe_mat4_from_trs(position, wpe_quat_normalize(rotation), wpe_vec3(1.0f, 1.0f, 1.0f));
    if (!wpe_mat4_inverse(&rigid, &view))
        luaL_errorL(L, "wpe.world_to_screen: the camera's placement is degenerate");
    const WPE_Mat4 view_projection = wpe_mat4_mul(&projection, &view);
    const WPE_Vec4 clip = wpe_mat4_mul_vec4(&view_projection, wpe_vec4(p.x, p.y, p.z, 1.0f));
    const bool in_front = clip.w > 1e-6f;
    const float w = in_front ? clip.w : 1e-6f;
    lua_pushnumber(L, (clip.x / w * 0.5 + 0.5) * width);
    lua_pushnumber(L, (0.5 - clip.y / w * 0.5) * height);
    lua_pushboolean(L, in_front);
    return 3;
}

/* ---- Post-processing ------------------------------------------------------------------------------- */

/* Effects' ids are numbers from here up, so they can't be taken for positions (1..WPE_POSTFX_MAX_EFFECTS). */
#define WPE__POSTFX_FIRST_ID 1001u
static_assert(WPE__POSTFX_FIRST_ID > WPE_POSTFX_MAX_EFFECTS, "post effect ids must not look like positions");

static uint32_t wpe__new_postfx_id(WPE_ScriptHost* host) {
    if (host->next_postfx_id < WPE__POSTFX_FIRST_ID) host->next_postfx_id = WPE__POSTFX_FIRST_ID;
    return host->next_postfx_id++;
}

/* The scene's effects, each with an id: a scene's own effects get theirs when scripts first see them, and a
 * copy (one id twice) gets a new one. */
static WPE_PostFxConfig* wpe__postfx_list(lua_State* L, const char* function, uint32_t** out_count) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_ScriptApp* app = wpe__app(L, host->app.postfx != NULL, function);
    WPE_PostFxConfig* list = app->postfx(app->user_data, out_count);
    for (uint32_t i = 0; i < **out_count; ++i) {
        bool fresh = list[i].script_id < WPE__POSTFX_FIRST_ID;
        for (uint32_t j = 0; j < i && !fresh; ++j)
            fresh = list[j].script_id == list[i].script_id;
        if (fresh) list[i].script_id = wpe__new_postfx_id(host);
    }
    return list;
}

static void wpe__push_postfx(lua_State* L, const WPE_PostFxConfig* c) {
    uint32_t count = 0;
    const WPE_PostFxParam* params = wpe_postfx_params(c->kind, &count);
    lua_createtable(L, 0, (int)count + 3);
    lua_pushstring(L, wpe_postfx_kind_name(c->kind));
    lua_setfield(L, -2, "effect");
    lua_pushnumber(L, c->script_id);
    lua_setfield(L, -2, "id");
    lua_pushboolean(L, c->enabled);
    lua_setfield(L, -2, "enabled");
    for (uint32_t p = 0; p < count; ++p) {
        lua_pushnumber(L, wpe_postfx_param_get(c, &params[p]));
        lua_setfield(L, -2, params[p].name);
    }
    const WPE_PostFxParam* common = wpe_postfx_common_params(&count);
    for (uint32_t p = 0; p < count; ++p) {
        lua_pushnumber(L, wpe_postfx_param_get(c, &common[p]));
        lua_setfield(L, -2, common[p].name);
    }
}

/* An effect by its id (from wpe.add_postfx or get_postfx), 1-based position, or the first of a kind's name;
 * raises when there's none. Returns the 0-based index. */
static uint32_t wpe__check_postfx(lua_State* L, int arg, const WPE_PostFxConfig* list, uint32_t count,
                                  const char* function) {
    if (lua_type(L, arg) == LUA_TSTRING) {
        const char* name = lua_tostring(L, arg);
        for (uint32_t i = 0; i < count; ++i)
            if (strcmp(wpe_postfx_kind_name(list[i].kind), name) == 0) return i;
        luaL_errorL(L, "wpe.%s: the scene has no '%s' effect", function, name);
    }
    const double which = luaL_checknumber(L, arg);
    if (which >= (double)WPE__POSTFX_FIRST_ID) {
        for (uint32_t i = 0; i < count; ++i)
            if ((double)list[i].script_id == which) return i;
        luaL_errorL(L, "wpe.%s: effect %g is gone (removed, or from an earlier scene)", function, which);
    }
    if (!(which >= 1.0 && which <= (double)count && which == floor(which)))
        luaL_errorL(L, "wpe.%s: no effect %g (the scene has %u; ids from wpe.add_postfx are over %u)",
                    function, which, count, WPE__POSTFX_FIRST_ID - 1u);
    return (uint32_t)which - 1;
}

/* Sets `enabled` and parameters from a table onto *c (a copy: it may raise halfway). "effect" is the
 * caller's. */
static void wpe__read_postfx(lua_State* L, int table, WPE_PostFxConfig* c, const char* function) {
    luaL_checktype(L, table, LUA_TTABLE);
    uint32_t count = 0;
    const WPE_PostFxParam* params = wpe_postfx_params(c->kind, &count);
    lua_pushnil(L);
    while (lua_next(L, table)) {
        if (lua_type(L, -2) != LUA_TSTRING) luaL_errorL(L, "wpe.%s: effect fields are named", function);
        const char* key = lua_tostring(L, -2);
        if (strcmp(key, "effect") == 0 || strcmp(key, "id") == 0) { /* (A get_postfx entry may come back.) */
            lua_pop(L, 1);
            continue;
        }
        if (strcmp(key, "enabled") == 0) {
            c->enabled = luaL_checkboolean(L, -1);
            lua_pop(L, 1);
            continue;
        }
        const WPE_PostFxParam* param = NULL;
        for (uint32_t p = 0; p < count && !param; ++p)
            if (strcmp(params[p].name, key) == 0) param = &params[p];
        uint32_t common_count = 0;
        const WPE_PostFxParam* common = wpe_postfx_common_params(&common_count);
        for (uint32_t p = 0; p < common_count && !param; ++p)
            if (strcmp(common[p].name, key) == 0) param = &common[p];
        if (!param)
            luaL_errorL(L, "wpe.%s: '%s' has no parameter '%s'", function, wpe_postfx_kind_name(c->kind),
                        key);
        if (lua_type(L, -1) != LUA_TNUMBER) luaL_errorL(L, "wpe.%s: '%s' must be a number", function, key);
        wpe_postfx_param_set(c, param, lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
}

static int wpe__api_get_postfx(lua_State* L) {
    uint32_t* count = NULL;
    const WPE_PostFxConfig* list = wpe__postfx_list(L, "get_postfx", &count);
    lua_createtable(L, (int)*count, 0);
    for (uint32_t i = 0; i < *count; ++i) {
        wpe__push_postfx(L, &list[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

static int wpe__api_set_postfx(lua_State* L) {
    uint32_t* count = NULL;
    WPE_PostFxConfig* list = wpe__postfx_list(L, "set_postfx", &count);
    const uint32_t index = wpe__check_postfx(L, 1, list, *count, "set_postfx");
    WPE_PostFxConfig c = list[index];
    wpe__read_postfx(L, 2, &c, "set_postfx");
    list[index] = c;
    return 0;
}

static int wpe__api_add_postfx(lua_State* L) {
    uint32_t* count = NULL;
    WPE_PostFxConfig* list = wpe__postfx_list(L, "add_postfx", &count);
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "effect");
    WPE_PostFxKind kind;
    if (lua_type(L, -1) != LUA_TSTRING || !wpe_postfx_kind_from_name(lua_tostring(L, -1), &kind))
        luaL_errorL(
            L, "wpe.add_postfx: \"effect\" must name an effect (\"shockwave\", \"depth_of_field\", ...)");
    lua_pop(L, 1);
    if (*count >= WPE_POSTFX_MAX_EFFECTS)
        luaL_errorL(L, "wpe.add_postfx: the scene already has %u effects", WPE_POSTFX_MAX_EFFECTS);
    WPE_PostFxConfig c = wpe_postfx_config_default(kind);
    wpe__read_postfx(L, 1, &c, "add_postfx");
    c.script_id = wpe__new_postfx_id(wpe__script_host_from(L));
    list[(*count)++] = c;
    lua_pushnumber(L, c.script_id);
    return 1;
}

static int wpe__api_postfx_room(lua_State* L) {
    uint32_t* count = NULL;
    (void)wpe__postfx_list(L, "postfx_room", &count);
    lua_pushnumber(L, WPE_POSTFX_MAX_EFFECTS - *count);
    return 1;
}

static int wpe__api_remove_postfx(lua_State* L) {
    uint32_t* count = NULL;
    WPE_PostFxConfig* list = wpe__postfx_list(L, "remove_postfx", &count);
    const uint32_t index = wpe__check_postfx(L, 1, list, *count, "remove_postfx");
    memmove(&list[index], &list[index + 1], (size_t)(*count - index - 1) * sizeof *list);
    --*count;
    return 0;
}

/* ---- Render settings ------------------------------------------------------------------------------- */

static WPE_SceneRenderSettings* wpe__render_settings(lua_State* L, const char* function) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.render_settings != NULL, function);
    return app->render_settings(app->user_data);
}

static int wpe__api_set_texture_filter(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_texture_filter");
    WPE_TextureFiltering filtering;
    if (!wpe_texture_filtering_from_name(luaL_checkstring(L, 1), &filtering))
        luaL_errorL(L,
                    "wpe.set_texture_filter: '%s' is not \"material\", \"nearest\", \"bilinear\" or "
                    "\"three_point\"",
                    lua_tostring(L, 1));
    settings->texture_filtering = filtering;
    return 0;
}

static int wpe__api_get_texture_filter(lua_State* L) {
    const WPE_SceneRenderSettings* settings = wpe__render_settings(L, "get_texture_filter");
    lua_pushstring(L, wpe_texture_filtering_name(settings->texture_filtering));
    return 1;
}

static int wpe__api_set_vertex_snap(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_vertex_snap");
    const double pixels = luaL_checknumber(L, 1);
    if (!(pixels >= 0.0 && pixels <= WPE_VERTEX_SNAP_MAX))
        luaL_errorL(L, "wpe.set_vertex_snap: %g is not between 0 and %d pixels", pixels, WPE_VERTEX_SNAP_MAX);
    settings->vertex_snap = (float)pixels;
    return 0;
}

static int wpe__api_get_vertex_snap(lua_State* L) {
    lua_pushnumber(L, wpe__render_settings(L, "get_vertex_snap")->vertex_snap);
    return 1;
}

static int wpe__api_set_affine_textures(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_affine_textures");
    luaL_checktype(L, 1, LUA_TBOOLEAN);
    settings->affine_textures = lua_toboolean(L, 1);
    return 0;
}

static int wpe__api_get_affine_textures(lua_State* L) {
    lua_pushboolean(L, wpe__render_settings(L, "get_affine_textures")->affine_textures);
    return 1;
}

/* ---- Environment: fog, ambient light, sky and wind ----------------------------------------------------- */

/* A vector field of a settings table (nil keeps `fallback`). */
static WPE_Vec3 wpe__field_vec3(lua_State* L, int table, const char* key, WPE_Vec3 fallback) {
    lua_getfield(L, table, key);
    const WPE_Vec3 value = lua_isnil(L, -1) ? fallback : wpe__check_vec3(L, -1);
    lua_pop(L, 1);
    return value;
}

/* A number field (nil keeps `fallback`) that must lie in [low, high], as in scene files. */
static float wpe__field_ranged(lua_State* L, int table, const char* function, const char* key, float low,
                               float high, float fallback) {
    const float value = wpe__field_number(L, table, key, fallback);
    if (!(value >= low && value <= high))
        luaL_errorL(L, "wpe.%s: %s (%g) must be %g..%g", function, key, (double)value, (double)low,
                    (double)high);
    return value;
}

/* Colors are vectors of 0..1 channels, like scene files' arrays (and so ease with wpe.tween_value). Each
 * setter checks the whole table into a copy before changing anything. */
static int wpe__api_set_fog(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_fog");
    luaL_checktype(L, 1, LUA_TTABLE);
    WPE_FogParams fog = settings->fog;
    lua_getfield(L, 1, "mode");
    if (!lua_isnil(L, -1)) {
        static const char* const modes[] = {"none", "linear", "exponential", NULL};
        fog.mode = (WPE_FogMode)luaL_checkoption(L, -1, NULL, modes);
    }
    lua_pop(L, 1);
    fog.color = wpe__field_vec3(L, 1, "color", fog.color);
    fog.start = wpe__field_ranged(L, 1, "set_fog", "start", 0.0f, 1e9f, fog.start);
    fog.end = wpe__field_ranged(L, 1, "set_fog", "end", 0.0f, 1e9f, fog.end);
    fog.density = wpe__field_ranged(L, 1, "set_fog", "density", 0.0f, 1e3f, fog.density);
    settings->fog = fog;
    return 0;
}

static int wpe__api_get_fog(lua_State* L) {
    const WPE_FogParams fog = wpe__render_settings(L, "get_fog")->fog;
    static const char* const modes[] = {"none", "linear", "exponential"};
    lua_createtable(L, 0, 5);
    lua_pushstring(L, modes[fog.mode]);
    lua_setfield(L, -2, "mode");
    wpe__push_vec3(L, fog.color);
    lua_setfield(L, -2, "color");
    lua_pushnumber(L, fog.start);
    lua_setfield(L, -2, "start");
    lua_pushnumber(L, fog.end);
    lua_setfield(L, -2, "end");
    lua_pushnumber(L, fog.density);
    lua_setfield(L, -2, "density");
    return 1;
}

static int wpe__api_set_ambient(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_ambient");
    settings->ambient = wpe__check_vec3(L, 1);
    return 0;
}

static int wpe__api_get_ambient(lua_State* L) {
    wpe__push_vec3(L, wpe__render_settings(L, "get_ambient")->ambient);
    return 1;
}

static int wpe__api_set_sky(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_sky");
    luaL_checktype(L, 1, LUA_TTABLE);
    WPE_SkySettings sky = settings->sky;
    sky.zenith = wpe__field_vec3(L, 1, "zenith", sky.zenith);
    sky.horizon = wpe__field_vec3(L, 1, "horizon", sky.horizon);
    sky.ground = wpe__field_vec3(L, 1, "ground", sky.ground);
    sky.curve = wpe__field_ranged(L, 1, "set_sky", "curve", 0.01f, 100.0f, sky.curve);
    sky.sun_size = wpe__field_ranged(L, 1, "set_sky", "sun_size", 0.0f, 45.0f, sky.sun_size);
    sky.sun_color = wpe__field_vec3(L, 1, "sun_color", sky.sun_color);
    sky.sun_glow = wpe__field_ranged(L, 1, "set_sky", "sun_glow", 0.0f, 1.0f, sky.sun_glow);
    lua_getfield(L, 1, "clouds");
    if (!lua_isnil(L, -1)) {
        luaL_argcheck(L, lua_istable(L, -1), 1, "set_sky: 'clouds' must be a table");
        const int at = lua_gettop(L);
        WPE_SkyClouds* c = &sky.clouds;
        c->coverage = wpe__field_ranged(L, at, "set_sky", "coverage", 0.0f, 1.0f, c->coverage);
        c->height = wpe__field_ranged(L, at, "set_sky", "height", 1.0f, 1e5f, c->height);
        c->scale = wpe__field_ranged(L, at, "set_sky", "scale", 1.0f, 1e5f, c->scale);
        c->softness = wpe__field_ranged(L, at, "set_sky", "softness", 0.0f, 1.0f, c->softness);
        c->opacity = wpe__field_ranged(L, at, "set_sky", "opacity", 0.0f, 1.0f, c->opacity);
        c->speed = wpe__field_ranged(L, at, "set_sky", "speed", -1000.0f, 1000.0f, c->speed);
        c->fade = wpe__field_ranged(L, at, "set_sky", "fade", 1.0f, 1e6f, c->fade);
        c->color = wpe__field_vec3(L, at, "color", c->color);
        c->shade = wpe__field_vec3(L, at, "shade", c->shade);
    }
    lua_pop(L, 1);
    settings->sky = sky;
    return 0;
}

static int wpe__api_get_sky(lua_State* L) {
    const WPE_SkySettings sky = wpe__render_settings(L, "get_sky")->sky;
    static const char* const modes[] = {"color", "gradient", "panorama"};
    lua_createtable(L, 0, 8);
    lua_pushstring(L, modes[sky.mode]);
    lua_setfield(L, -2, "mode");
    const struct {
        const char* key;
        WPE_Vec3 value;
    } colors[] = {{"zenith", sky.zenith},
                  {"horizon", sky.horizon},
                  {"ground", sky.ground},
                  {"sun_color", sky.sun_color}};
    for (size_t i = 0; i < sizeof colors / sizeof colors[0]; ++i) {
        wpe__push_vec3(L, colors[i].value);
        lua_setfield(L, -2, colors[i].key);
    }
    lua_pushnumber(L, sky.curve);
    lua_setfield(L, -2, "curve");
    lua_pushnumber(L, sky.sun_size);
    lua_setfield(L, -2, "sun_size");
    lua_pushnumber(L, sky.sun_glow);
    lua_setfield(L, -2, "sun_glow");
    const WPE_SkyClouds* c = &sky.clouds;
    lua_createtable(L, 0, 9);
    const struct {
        const char* key;
        float value;
    } numbers[] = {{"coverage", c->coverage}, {"height", c->height},   {"scale", c->scale},
                   {"softness", c->softness}, {"opacity", c->opacity}, {"speed", c->speed},
                   {"fade", c->fade}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    wpe__push_vec3(L, c->color);
    lua_setfield(L, -2, "color");
    wpe__push_vec3(L, c->shade);
    lua_setfield(L, -2, "shade");
    lua_setfield(L, -2, "clouds");
    return 1;
}

static int wpe__api_set_wind(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_wind");
    luaL_checktype(L, 1, LUA_TTABLE);
    WPE_WindSettings wind = settings->wind;
    const WPE_Vec3 direction =
        wpe__field_vec3(L, 1, "direction", wpe_vec3(wind.direction.x, 0.0f, wind.direction.y));
    wind.direction = (WPE_Vec2){.x = direction.x, .y = direction.z};
    wind.strength = wpe__field_ranged(L, 1, "set_wind", "strength", 0.0f, 100.0f, wind.strength);
    wind.gust_speed = wpe__field_ranged(L, 1, "set_wind", "gust_speed", -1000.0f, 1000.0f, wind.gust_speed);
    wind.gust_size = wpe__field_ranged(L, 1, "set_wind", "gust_size", 0.01f, 1e6f, wind.gust_size);
    wind.flutter = wpe__field_ranged(L, 1, "set_wind", "flutter", 0.0f, 1.0f, wind.flutter);
    settings->wind = wind; /* Its clock (time) goes on. */
    return 0;
}

static int wpe__api_get_wind(lua_State* L) {
    const WPE_WindSettings wind = wpe__render_settings(L, "get_wind")->wind;
    lua_createtable(L, 0, 5);
    wpe__push_vec3(L, wpe_vec3(wind.direction.x, 0.0f, wind.direction.y));
    lua_setfield(L, -2, "direction");
    const struct {
        const char* key;
        float value;
    } numbers[] = {{"strength", wind.strength},
                   {"gust_speed", wind.gust_speed},
                   {"gust_size", wind.gust_size},
                   {"flutter", wind.flutter}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    return 1;
}

static int wpe__api_set_height_fog(lua_State* L) {
    WPE_SceneRenderSettings* settings = wpe__render_settings(L, "set_height_fog");
    luaL_checktype(L, 1, LUA_TTABLE);
    WPE_HeightFog h = settings->fog.height;
    h.density = wpe__field_ranged(L, 1, "set_height_fog", "density", 0.0f, 100.0f, h.density);
    h.height = wpe__field_ranged(L, 1, "set_height_fog", "height", -1e6f, 1e6f, h.height);
    h.falloff = wpe__field_ranged(L, 1, "set_height_fog", "falloff", 0.01f, 1e4f, h.falloff);
    h.color = wpe__field_vec3(L, 1, "color", h.color);
    settings->fog.height = h;
    return 0;
}

static int wpe__api_get_height_fog(lua_State* L) {
    const WPE_HeightFog h = wpe__render_settings(L, "get_height_fog")->fog.height;
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, h.density);
    lua_setfield(L, -2, "density");
    lua_pushnumber(L, h.height);
    lua_setfield(L, -2, "height");
    lua_pushnumber(L, h.falloff);
    lua_setfield(L, -2, "falloff");
    wpe__push_vec3(L, h.color);
    lua_setfield(L, -2, "color");
    return 1;
}

static char* wpe__color_grade(lua_State* L, const char* function, float** out_strength) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.color_grade != NULL, function);
    return app->color_grade(app->user_data, out_strength);
}

/* The grade's LUT (nil: none) and strength (nil: 1). The engine loads the image when it next renders. */
static int wpe__api_set_color_grade(lua_State* L) {
    float* strength_out = NULL;
    char* lut = wpe__color_grade(L, "set_color_grade", &strength_out);
    const char* path = lua_isnoneornil(L, 1) ? NULL : luaL_checkstring(L, 1);
    const double strength = lua_isnoneornil(L, 2) ? 1.0 : luaL_checknumber(L, 2);
    if (!(strength >= 0.0 && strength <= 1.0))
        luaL_errorL(L, "wpe.set_color_grade: the strength must be 0..1");
    if (path && (!wpe_vfs_path_is_valid(path) || strlen(path) >= WPE_VFS_PATH_MAX))
        luaL_errorL(L, "wpe.set_color_grade: '%s' is not an asset path", path);
    snprintf(lut, WPE_VFS_PATH_MAX, "%s", path ? path : "");
    *strength_out = (float)strength;
    return 0;
}

static int wpe__api_get_color_grade(lua_State* L) {
    float* strength = NULL;
    const char* lut = wpe__color_grade(L, "get_color_grade", &strength);
    if (lut[0]) {
        lua_pushstring(L, lut);
    } else {
        lua_pushnil(L);
    }
    lua_pushnumber(L, *strength);
    return 2;
}

/* ---- Game feel: time scale, slow motion, hit-stop, shakes ---------------------------------------------- */

static WPE_GameFeel* wpe__game_feel(lua_State* L, const char* function) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.game_feel != NULL, function);
    return app->game_feel(app->user_data);
}

/* A number argument in [min, max]; raises naming the function and the argument otherwise. */
static float wpe__check_range(lua_State* L, int arg, double min, double max, const char* function,
                              const char* what) {
    const double value = luaL_checknumber(L, arg);
    if (!(value >= min && value <= max))
        luaL_errorL(L, "wpe.%s: %s must be %g..%g", function, what, min, max);
    return (float)value;
}

static int wpe__api_set_time_scale(lua_State* L) {
    WPE_GameFeel* feel = wpe__game_feel(L, "set_time_scale");
    feel->base_scale = wpe__check_range(L, 1, 0.0, 100.0, "set_time_scale", "the scale");
    return 0;
}

static int wpe__api_get_time_scale(lua_State* L) {
    lua_pushnumber(L, wpe_game_feel_time_scale(wpe__game_feel(L, "get_time_scale")));
    return 1;
}

static int wpe__api_slow_motion(lua_State* L) {
    WPE_GameFeel* feel = wpe__game_feel(L, "slow_motion");
    const float scale = wpe__check_range(L, 1, 0.0, 100.0, "slow_motion", "the scale");
    const float duration = wpe__check_range(L, 2, 0.001, 3600.0, "slow_motion", "the duration");
    const float fade =
        lua_isnoneornil(L, 3) ? 0.0f : wpe__check_range(L, 3, 0.0, 3600.0, "slow_motion", "the fade");
    wpe_game_feel_slow_motion(feel, scale, duration, fade);
    return 0;
}

static int wpe__api_hit_stop(lua_State* L) {
    WPE_GameFeel* feel = wpe__game_feel(L, "hit_stop");
    wpe_game_feel_hit_stop(feel, wpe__check_range(L, 1, 0.001, 60.0, "hit_stop", "the duration"));
    return 0;
}

static int wpe__api_real_delta(lua_State* L) {
    lua_pushnumber(L, wpe__game_feel(L, "real_delta")->real_dt);
    return 1;
}

static int wpe__api_shake(lua_State* L) {
    WPE_GameFeel* feel = wpe__game_feel(L, "shake");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ShakeParams params = {.amplitude = 0.1f, .rotation = 0.0f, .duration = 0.3f, .frequency = 20.0f};
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        params.amplitude = wpe__field_number(L, 2, "amplitude", params.amplitude);
        params.rotation = wpe__field_number(L, 2, "rotation", params.rotation);
        params.duration = wpe__field_number(L, 2, "duration", params.duration);
        params.frequency = wpe__field_number(L, 2, "frequency", params.frequency);
        lua_getfield(L, 2, "kick");
        if (!lua_isnil(L, -1)) params.kick = wpe__check_vec3(L, -1);
        lua_pop(L, 1);
    }
    if (!(wpe_vec3_length(params.kick) <= 1e3f)) luaL_errorL(L, "wpe.shake: kick must be at most 1000 m");
    if (!(params.amplitude >= 0.0f && params.amplitude <= 1e3f))
        luaL_errorL(L, "wpe.shake: amplitude must be 0..1000");
    if (!(params.rotation >= 0.0f && params.rotation <= 180.0f))
        luaL_errorL(L, "wpe.shake: rotation must be 0..180");
    if (!(params.duration > 0.0f && params.duration <= 60.0f))
        luaL_errorL(L, "wpe.shake: duration must be 0..60");
    if (!(params.frequency >= 0.0f && params.frequency <= 1e3f))
        luaL_errorL(L, "wpe.shake: frequency must be 0..1000");
    if (!wpe_ecs_has_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_TRANSFORM))
        luaL_errorL(L, "wpe.shake: entity 0x%08x has no transform", entity);
    wpe_game_feel_shake(feel, entity, &params);
    return 0;
}

/* A camera component of `entity`, or a raise naming `function`. */
static WPE_Camera* wpe__check_camera(lua_State* L, int index, const char* function) {
    const WPE_Entity entity = wpe__check_entity(L, index);
    WPE_Camera* camera = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_CAMERA);
    if (!camera) luaL_errorL(L, "wpe.%s: entity 0x%08x has no camera", function, entity);
    return camera;
}

static int wpe__api_set_fov(lua_State* L) {
    const double degrees = luaL_checknumber(L, 2);
    if (!(degrees >= 1.0 && degrees <= 170.0))
        luaL_errorL(L, "wpe.set_fov: %g is not 1..170 degrees", degrees);
    WPE_Camera* camera = wpe__check_camera(L, 1, "set_fov");
    camera->fov_y = (float)(degrees * (WPE_PI / 180.0));
    return 0;
}

static int wpe__api_get_fov(lua_State* L) {
    lua_pushnumber(L, (double)wpe__check_camera(L, 1, "get_fov")->fov_y * (180.0 / WPE_PI));
    return 1;
}

static int wpe__api_stop_shake(lua_State* L) {
    WPE_GameFeel* feel = wpe__game_feel(L, "stop_shake");
    wpe_game_feel_stop_shake(feel, wpe__check_entity(L, 1));
    return 0;
}

static int wpe__api_is_shaking(lua_State* L) {
    WPE_GameFeel* feel = wpe__game_feel(L, "is_shaking");
    lua_pushboolean(L, wpe_game_feel_is_shaking(feel, wpe__check_entity(L, 1)));
    return 1;
}

/* ---- 2D drawing ------------------------------------------------------------------------------------ */

static WPE_Draw2D* wpe__draw2d(lua_State* L) {
    WPE_Draw2D* draw2d = wpe__script_host_from(L)->draw2d;
    if (!draw2d) luaL_errorL(L, "2D drawing is not enabled for this game");
    return draw2d;
}

/* The font at argument `index` (an asset path; nil: the game's own font). */
static const WPE_BitmapFont* wpe__font(lua_State* L, int index) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    if (!lua_isnoneornil(L, index)) {
        const char* path = luaL_checkstring(L, index);
        const WPE_BitmapFont* font =
            wpe_asset_font(host->assets, wpe__script_find_asset(host, WPE_ASSET_FONT, path));
        if (!font) luaL_errorL(L, "argument #%d: '%s' is not a font (see the log)", index, path);
        return font;
    }
    const WPE_BitmapFont* font = wpe_asset_font(host->assets, host->font);
    if (!font) luaL_errorL(L, "text drawing needs a font (none configured for this game)");
    return font;
}

/* Colors are numbers 0xAARRGGBB (see wpe.color); nil = opaque white. */
static WPE_Color wpe__opt_color(lua_State* L, int index) {
    if (lua_isnoneornil(L, index)) return 0xFFFFFFFFu;
    const double value = luaL_checknumber(L, index);
    if (!(value >= 0.0 && value <= (double)UINT32_MAX && value == floor(value)))
        luaL_errorL(L, "argument #%d is not a color (use wpe.color(r, g, b, a))", index);
    return (WPE_Color)value;
}

static float wpe__opt_scale(lua_State* L, int index) {
    const float scale = (float)luaL_optnumber(L, index, 1.0);
    if (!(scale > 0.0f && scale <= 64.0f)) luaL_errorL(L, "argument #%d: scale must be in (0, 64]", index);
    return scale;
}

static int wpe__api_color(lua_State* L) {
    double channels[4] = {luaL_checknumber(L, 1), luaL_checknumber(L, 2), luaL_checknumber(L, 3),
                          luaL_optnumber(L, 4, 1.0)};
    uint32_t bytes[4];
    for (int i = 0; i < 4; ++i) {
        const double c = channels[i] < 0.0 ? 0.0 : channels[i] > 1.0 ? 1.0 : channels[i];
        bytes[i] = (uint32_t)(c * 255.0 + 0.5);
    }
    lua_pushnumber(L, (double)((bytes[3] << 24) | (bytes[0] << 16) | (bytes[1] << 8) | bytes[2]));
    return 1;
}

static int wpe__api_draw_text(lua_State* L) {
    WPE_Draw2D* draw2d = wpe__draw2d(L);
    const float x = (float)luaL_checknumber(L, 1);
    const float y = (float)luaL_checknumber(L, 2);
    const char* text = luaL_checkstring(L, 3);
    const WPE_Color color = wpe__opt_color(L, 4);
    const float scale = wpe__opt_scale(L, 5);
    wpe_draw2d_text(draw2d, wpe__font(L, 6), x, y, text, color, scale);
    return 0;
}

static int wpe__api_draw_rect(lua_State* L) {
    WPE_Draw2D* draw2d = wpe__draw2d(L);
    const WPE_Rect rect = {(float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2),
                           (float)luaL_checknumber(L, 3), (float)luaL_checknumber(L, 4)};
    wpe_draw2d_rect(draw2d, rect, wpe__opt_color(L, 5));
    return 0;
}

/* The image at argument `index` (an asset path, loaded once and kept like a font). */
static const WPE_Texture* wpe__check_image(lua_State* L, int index) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const char* path = luaL_checkstring(L, index);
    const WPE_Texture* texture =
        wpe_asset_image(host->assets, wpe__script_find_asset(host, WPE_ASSET_IMAGE, path));
    if (!texture || texture->level_count == 0)
        luaL_errorL(L, "argument #%d: '%s' is not an image (see the log)", index, path);
    return texture;
}

static int wpe__api_draw_image(lua_State* L) {
    WPE_Draw2D* draw2d = wpe__draw2d(L);
    const float x = (float)luaL_checknumber(L, 1);
    const float y = (float)luaL_checknumber(L, 2);
    const WPE_Texture* texture = wpe__check_image(L, 3);
    const WPE_Color color = wpe__opt_color(L, 4);
    const float scale = wpe__opt_scale(L, 5);
    const float width = (float)texture->levels[0].width;
    const float height = (float)texture->levels[0].height;
    const WPE_Rect source = {0.0f, 0.0f, width, height};
    const WPE_Rect dest = {x, y, width * scale, height * scale};
    wpe_draw2d_image(draw2d, texture, source, dest, color);
    return 0;
}

static int wpe__api_image_size(lua_State* L) {
    const WPE_Texture* texture = wpe__check_image(L, 1);
    const float scale = wpe__opt_scale(L, 2);
    lua_pushnumber(L, (double)texture->levels[0].width * scale);
    lua_pushnumber(L, (double)texture->levels[0].height * scale);
    return 2;
}

static int wpe__api_text_size(lua_State* L) {
    const char* text = luaL_checkstring(L, 1);
    const float scale = wpe__opt_scale(L, 2);
    uint32_t width = 0, height = 0;
    wpe_font_measure(wpe__font(L, 3), text, &width, &height);
    lua_pushnumber(L, (double)width * scale);
    lua_pushnumber(L, (double)height * scale);
    return 2;
}

/* ---- Billboards ------------------------------------------------------------------------------------ */

static const char* const wpe__billboard_modes[] = {"fixed", "axis_aligned", "axis_aligned_y",
                                                   "screen_aligned"};
static const char* const wpe__billboard_blends[] = {"cutout", "alpha", "additive"};
static_assert(sizeof wpe__billboard_modes / sizeof wpe__billboard_modes[0] ==
                  WPE_BILLBOARD_SCREEN_ALIGNED + 1,
              "billboard mode names");
static_assert(sizeof wpe__billboard_blends / sizeof wpe__billboard_blends[0] == WPE_BILLBOARD_ADDITIVE + 1,
              "billboard blend names");

/* A field naming one of `names` (nil keeps `fallback`); raises on anything else. */
static uint32_t wpe__field_choice(lua_State* L, int table, const char* key, const char* const* names,
                                  uint32_t count, uint32_t fallback) {
    lua_getfield(L, table, key);
    uint32_t value = fallback;
    if (!lua_isnil(L, -1)) {
        const char* name = luaL_checkstring(L, -1);
        value = count;
        for (uint32_t i = 0; i < count; ++i) {
            if (strcmp(name, names[i]) == 0) value = i;
        }
        if (value == count)
            luaL_errorL(L, "%s \"%s\" is not one of the choices (see docs/scripting.md)", key, name);
    }
    lua_pop(L, 1);
    return value;
}

/* A whole-number field in [min, max]. */
static uint32_t wpe__field_count(lua_State* L, int table, const char* key, uint32_t min, uint32_t max,
                                 uint32_t fallback) {
    const float value = wpe__field_number(L, table, key, (float)fallback);
    if (!(value >= (float)min && value <= (float)max) || value != floorf(value))
        luaL_errorL(L, "%s must be a whole number from %u to %u", key, min, max);
    return (uint32_t)value;
}

/* Reads a billboard description table over `base` (missing fields keep their values). An "image" path is
 * returned through *out_image (NULL when the table has none). Raises on bad fields. */
static WPE_Billboard wpe__check_billboard(lua_State* L, int table, WPE_Billboard base,
                                          const char** out_image) {
    luaL_checktype(L, table, LUA_TTABLE);
    lua_getfield(L, table, "image");
    *out_image = lua_isnil(L, -1) ? NULL : luaL_checkstring(L, -1);
    lua_pop(L, 1); /* The string stays valid: the table holds it. */
    lua_getfield(L, table, "size");
    if (!lua_isnil(L, -1)) {
        const WPE_Vec3 size = wpe__check_vec3(L, -1);
        if (!(size.x >= 0.0f && size.y >= 0.0f)) luaL_errorL(L, "size must not be negative");
        base.size = (WPE_Vec2){.x = size.x, .y = size.y};
    }
    lua_pop(L, 1);
    lua_getfield(L, table, "pivot");
    if (!lua_isnil(L, -1)) {
        const WPE_Vec3 pivot = wpe__check_vec3(L, -1);
        base.pivot = (WPE_Vec2){.x = pivot.x, .y = pivot.y};
    }
    lua_pop(L, 1);
    base.rotation = wpe__field_number(L, table, "rotation", base.rotation);
    lua_getfield(L, table, "color");
    if (!lua_isnil(L, -1)) base.color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    base.columns = wpe__field_count(L, table, "columns", 1, 256, base.columns);
    base.rows = wpe__field_count(L, table, "rows", 1, 256, base.rows);
    base.frame_count =
        wpe__field_count(L, table, "frame_count", 0, base.columns * base.rows, base.frame_count);
    const uint32_t count = base.frame_count ? base.frame_count : base.columns * base.rows;
    base.frame =
        wpe__field_count(L, table, "frame", 1, count, (base.frame < count ? base.frame : count - 1) + 1) - 1;
    base.fps = wpe__field_number(L, table, "fps", base.fps);
    if (!(base.fps >= 0.0f && base.fps <= 1000.0f)) luaL_errorL(L, "fps must be 0..1000");
    base.loop = wpe__field_bool(L, table, "loop", base.loop);
    base.mode = (WPE_BillboardMode)wpe__field_choice(L, table, "mode", wpe__billboard_modes,
                                                     WPE_BILLBOARD_SCREEN_ALIGNED + 1, base.mode);
    base.blend = (WPE_BillboardBlend)wpe__field_choice(L, table, "blend", wpe__billboard_blends,
                                                       WPE_BILLBOARD_ADDITIVE + 1, base.blend);
    base.lit = wpe__field_bool(L, table, "lit", base.lit);
    base.visible = wpe__field_bool(L, table, "visible", base.visible);
    base.depth_bias = wpe__field_number(L, table, "depth_bias", base.depth_bias);
    if (!(base.depth_bias >= 0.0f && base.depth_bias <= 16.0f)) luaL_errorL(L, "depth_bias must be 0..16");
    return base;
}

/* Changes (or adds) an entity's billboard; a new image replaces the component, so its hooks take the
 * new reference. */
static int wpe__api_set_billboard(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Billboard* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_BILLBOARD);
    const char* image = NULL;
    WPE_Billboard billboard =
        wpe__check_billboard(L, 2, existing ? *existing : wpe_billboard_default(), &image);
    existing =
        wpe_ecs_get_component(host->ecs, entity, WPE_COMP_BILLBOARD); /* Re-fetch after raising calls. */
    const bool replace = !existing || image;
    if (!replace) {
        *(WPE_Billboard*)existing = billboard;
        return 0;
    }
    wpe__check_unrestricted(L, "set_billboard");
    WPE_AssetHandle loaded = WPE_ASSET_NONE;
    if (image) {
        if (!wpe_vfs_path_is_valid(image))
            luaL_errorL(L, "wpe.set_billboard: '%s' is not an asset path", image);
        wpe__raise_result(L, "set_billboard", wpe_asset_load(host->assets, WPE_ASSET_IMAGE, image, &loaded));
        billboard.image = loaded;
    }
    /* Raising is unsafe while `loaded` is held: collect the result, release, then raise. */
    WPE_Result result = WPE_RESULT_OK;
    if (existing) result = wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_BILLBOARD);
    if (result == WPE_RESULT_OK)
        result = wpe_ecs_add_component(host->ecs, entity, WPE_COMP_BILLBOARD, &billboard, NULL);
    wpe_asset_release(host->assets, loaded);
    wpe__raise_result(L, "set_billboard", result);
    return 0;
}

static int wpe__api_get_billboard(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Billboard* found = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_BILLBOARD);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Billboard b = *found; /* Copy before pushing: pushes may run the GC but not move ECS data. */
    const char* image = wpe_asset_path(host->assets, b.image);
    lua_createtable(L, 0, 16);
    if (image) {
        lua_pushstring(L, image);
        lua_setfield(L, -2, "image");
    }
    wpe__push_vec3(L, wpe_vec3(b.size.x, b.size.y, 0));
    lua_setfield(L, -2, "size");
    wpe__push_vec3(L, wpe_vec3(b.pivot.x, b.pivot.y, 0));
    lua_setfield(L, -2, "pivot");
    lua_pushnumber(L, b.rotation);
    lua_setfield(L, -2, "rotation");
    lua_pushnumber(L, (double)wpe_color_from_vec4(b.color));
    lua_setfield(L, -2, "color");
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"columns", b.columns},
                   {"rows", b.rows},
                   {"frame_count", b.frame_count},
                   {"frame", (double)b.frame + 1.0},
                   {"fps", b.fps}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    lua_pushboolean(L, b.loop);
    lua_setfield(L, -2, "loop");
    lua_pushstring(L, wpe__billboard_modes[b.mode]);
    lua_setfield(L, -2, "mode");
    lua_pushstring(L, wpe__billboard_blends[b.blend]);
    lua_setfield(L, -2, "blend");
    lua_pushboolean(L, b.lit);
    lua_setfield(L, -2, "lit");
    lua_pushboolean(L, b.visible);
    lua_setfield(L, -2, "visible");
    lua_pushnumber(L, b.depth_bias);
    lua_setfield(L, -2, "depth_bias");
    return 1;
}

static int wpe__api_remove_billboard(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_billboard");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_BILLBOARD))
        wpe__raise_result(L, "remove_billboard",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_BILLBOARD));
    return 0;
}

/* ---- Particles ------------------------------------------------------------------------------------- */

/* A {low, high} field (nil keeps the values); raises unless both are numbers with low <= high. */
static void wpe__field_range(lua_State* L, int table, const char* key, float* io_low, float* io_high) {
    lua_getfield(L, table, key);
    if (!lua_isnil(L, -1)) {
        luaL_checktype(L, -1, LUA_TTABLE);
        lua_rawgeti(L, -1, 1);
        lua_rawgeti(L, -2, 2);
        if (!lua_isnumber(L, -2) || !lua_isnumber(L, -1)) luaL_errorL(L, "%s must be {low, high}", key);
        const float low = (float)lua_tonumber(L, -2), high = (float)lua_tonumber(L, -1);
        if (!(low <= high)) luaL_errorL(L, "%s must be {low, high} with low <= high", key);
        *io_low = low;
        *io_high = high;
        lua_pop(L, 2);
    }
    lua_pop(L, 1);
}

static const char* const wpe__particle_shape_names[] = {"point",     "sphere", "box",   "hemisphere",  "disk",
                                                        "disk_edge", "line",   "curve", "sphere_edge", NULL};
static_assert(sizeof wpe__particle_shape_names / sizeof wpe__particle_shape_names[0] ==
                  WPE_PARTICLES_SPHERE_EDGE + 2,
              "particle shape names");

static WPE_ParticleEmitter wpe__check_particles(lua_State* L, int table, WPE_ParticleEmitter base) {
    luaL_checktype(L, table, LUA_TTABLE);
    base.playing = wpe__field_bool(L, table, "playing", base.playing);
    base.loop = wpe__field_bool(L, table, "loop", base.loop);
    base.world_space = wpe__field_bool(L, table, "world_space", base.world_space);
    base.random_rotation = wpe__field_bool(L, table, "random_rotation", base.random_rotation);
    base.outward = wpe__field_bool(L, table, "outward", base.outward);
    base.attractor = wpe__field_vec3(L, table, "attractor", base.attractor);
    base.attraction = wpe__field_number(L, table, "attraction", base.attraction);
    base.attractor_radius = wpe__field_number(L, table, "attractor_radius", base.attractor_radius);
    if (!(isfinite(base.attraction) && base.attractor_radius >= 0.0f && isfinite(base.attractor_radius)))
        luaL_errorL(L, "attraction must be a number and attractor_radius not negative");
    base.rate = wpe__field_number(L, table, "rate", base.rate);
    base.duration = wpe__field_number(L, table, "duration", base.duration);
    base.drag = wpe__field_number(L, table, "drag", base.drag);
    base.flutter = wpe__field_number(L, table, "flutter", base.flutter);
    base.flutter_rate = wpe__field_number(L, table, "flutter_rate", base.flutter_rate);
    if (!(base.flutter >= 0.0f && base.flutter <= 1e4f && base.flutter_rate >= 0.0f &&
          base.flutter_rate <= 100.0f))
        luaL_errorL(L, "flutter must be 0..10000 and flutter_rate 0..100");
    base.stretch = wpe__field_number(L, table, "stretch", base.stretch);
    base.spread = wpe__field_number(L, table, "spread", base.spread);
    if (!(base.rate >= 0.0f && base.duration >= 0.0f && base.drag >= 0.0f && base.stretch >= 0.0f))
        luaL_errorL(L, "rate, duration, drag and stretch must not be negative");
    if (!(base.spread >= 0.0f && base.spread <= WPE_PI)) luaL_errorL(L, "spread must be 0..pi radians");
    base.burst = wpe__field_count(L, table, "burst", 0, 100000, base.burst);
    base.max_particles = wpe__field_count(L, table, "max_particles", 1, 100000, base.max_particles);
    wpe__field_range(L, table, "lifetime", &base.lifetime_min, &base.lifetime_max);
    if (!(base.lifetime_min > 0.0f)) luaL_errorL(L, "lifetime must be positive");
    wpe__field_range(L, table, "speed", &base.speed_min, &base.speed_max);
    wpe__field_range(L, table, "spin", &base.spin_min, &base.spin_max);
    wpe__field_range(L, table, "tumble", &base.tumble_min, &base.tumble_max);
    if (!(base.tumble_min >= 0.0f && base.tumble_max <= 100.0f))
        luaL_errorL(L, "tumble must be within 0..100");
    base.wind = wpe__field_number(L, table, "wind", base.wind);
    if (!(base.wind >= -100.0f && base.wind <= 100.0f)) luaL_errorL(L, "wind must be -100..100");
    base.land = wpe__field_bool(L, table, "land", base.land);
    base.random_frame = wpe__field_bool(L, table, "random_frame", base.random_frame);
    base.land_y = wpe__field_number(L, table, "land_y", base.land_y);
    if (!isfinite(base.land_y)) luaL_errorL(L, "land_y must be a number");
    base.land_local = wpe__field_bool(L, table, "land_local", base.land_local);
    base.bounce = wpe__field_number(L, table, "bounce", base.bounce);
    base.friction = wpe__field_number(L, table, "friction", base.friction);
    base.size_vary = wpe__field_number(L, table, "size_vary", base.size_vary);
    if (!(base.bounce >= 0.0f && base.bounce <= 1.0f && base.size_vary >= 0.0f && base.size_vary <= 1.0f))
        luaL_errorL(L, "bounce and size_vary must be 0..1");
    if (!(base.friction >= 0.0f && base.friction <= 100.0f)) luaL_errorL(L, "friction must be 0..100");
    float size_low = base.size_start, size_high = base.size_end;
    lua_getfield(L, table, "size"); /* {start, end}: a size may shrink, so not a low-high range. */
    if (!lua_isnil(L, -1)) {
        luaL_checktype(L, -1, LUA_TTABLE);
        lua_rawgeti(L, -1, 1);
        lua_rawgeti(L, -2, 2);
        size_low = (float)luaL_checknumber(L, -2);
        size_high = (float)luaL_checknumber(L, -1);
        if (!(size_low >= 0.0f && size_high >= 0.0f)) luaL_errorL(L, "size must not be negative");
        lua_pop(L, 2);
    }
    lua_pop(L, 1);
    base.size_start = size_low;
    base.size_end = size_high;
    lua_getfield(L, table, "shape");
    if (!lua_isnil(L, -1))
        base.shape = (WPE_ParticleShape)luaL_checkoption(L, -1, NULL, wpe__particle_shape_names);
    lua_pop(L, 1);
    base.shape_size = wpe__field_vec3(L, table, "shape_size", base.shape_size);
    if (!(base.shape_size.x >= 0.0f && base.shape_size.y >= 0.0f && base.shape_size.z >= 0.0f))
        luaL_errorL(L, "shape_size must not be negative");
    lua_getfield(L, table, "curve");
    if (!lua_isnil(L, -1)) {
        luaL_checktype(L, -1, LUA_TTABLE);
        if (lua_objlen(L, -1) != 4) luaL_errorL(L, "curve must be four vectors");
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, -1, i + 1);
            base.curve[i] = wpe__check_vec3(L, lua_gettop(L));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    const char* vectors[] = {"direction", "gravity"};
    WPE_Vec3* targets[] = {&base.direction, &base.gravity};
    for (int i = 0; i < 2; ++i) {
        lua_getfield(L, table, vectors[i]);
        if (!lua_isnil(L, -1)) *targets[i] = wpe__check_vec3(L, -1);
        lua_pop(L, 1);
    }
    const char* colors[] = {"color_start", "color_end"};
    WPE_Vec4* color_targets[] = {&base.color_start, &base.color_end};
    for (int i = 0; i < 2; ++i) {
        lua_getfield(L, table, colors[i]);
        if (!lua_isnil(L, -1)) *color_targets[i] = wpe_color_to_vec4(wpe__opt_color(L, -1));
        lua_pop(L, 1);
    }
    return base;
}

static WPE_ParticleEmitter* wpe__check_emitter(lua_State* L, WPE_Entity entity) {
    WPE_ParticleEmitter* e = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_PARTICLES);
    if (!e) luaL_errorL(L, "entity 0x%08x has no particle emitter", entity);
    return e;
}

/* Changes (or adds) an entity's emitter; live particles stay. */
static int wpe__api_set_particles(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_ParticleEmitter* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_PARTICLES);
    const WPE_ParticleEmitter settings =
        wpe__check_particles(L, 2, existing ? *existing : wpe_particle_emitter_default());
    WPE_ParticleEmitter* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_PARTICLES); /* Re-fetch. */
    if (live) {
        *live = settings; /* The runtime fields were copied from `live` itself, so they stay valid. */
        return 0;
    }
    wpe__check_unrestricted(L, "set_particles");
    wpe__raise_result(L, "set_particles",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_PARTICLES, &settings, NULL));
    return 0;
}

static int wpe__api_get_particles(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_ParticleEmitter* found =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_PARTICLES);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_ParticleEmitter e = *found; /* Copy before pushing. */
    lua_createtable(L, 0, 20);
    const struct {
        const char* key;
        bool value;
    } flags[] = {{"playing", e.playing},           {"loop", e.loop},
                 {"world_space", e.world_space},   {"random_rotation", e.random_rotation},
                 {"outward", e.outward},           {"land", e.land},
                 {"random_frame", e.random_frame}, {"land_local", e.land_local}};
    for (size_t i = 0; i < sizeof flags / sizeof flags[0]; ++i) {
        lua_pushboolean(L, flags[i].value);
        lua_setfield(L, -2, flags[i].key);
    }
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"rate", e.rate},
                   {"duration", e.duration},
                   {"drag", e.drag},
                   {"flutter", e.flutter},
                   {"flutter_rate", e.flutter_rate},
                   {"spread", e.spread},
                   {"burst", e.burst},
                   {"max_particles", e.max_particles},
                   {"count", e.count},
                   {"stretch", e.stretch},
                   {"attraction", e.attraction},
                   {"attractor_radius", e.attractor_radius},
                   {"wind", e.wind},
                   {"land_y", e.land_y},
                   {"bounce", e.bounce},
                   {"friction", e.friction},
                   {"size_vary", e.size_vary}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    const struct {
        const char* key;
        float low, high;
    } ranges[] = {{"lifetime", e.lifetime_min, e.lifetime_max},
                  {"speed", e.speed_min, e.speed_max},
                  {"spin", e.spin_min, e.spin_max},
                  {"tumble", e.tumble_min, e.tumble_max},
                  {"size", e.size_start, e.size_end}};
    for (size_t i = 0; i < sizeof ranges / sizeof ranges[0]; ++i) {
        lua_createtable(L, 2, 0);
        lua_pushnumber(L, ranges[i].low);
        lua_rawseti(L, -2, 1);
        lua_pushnumber(L, ranges[i].high);
        lua_rawseti(L, -2, 2);
        lua_setfield(L, -2, ranges[i].key);
    }
    wpe__push_vec3(L, e.direction);
    lua_setfield(L, -2, "direction");
    wpe__push_vec3(L, e.gravity);
    lua_setfield(L, -2, "gravity");
    wpe__push_vec3(L, e.attractor);
    lua_setfield(L, -2, "attractor");
    lua_pushstring(L, wpe__particle_shape_names[e.shape]);
    lua_setfield(L, -2, "shape");
    wpe__push_vec3(L, e.shape_size);
    lua_setfield(L, -2, "shape_size");
    lua_createtable(L, 4, 0);
    for (int i = 0; i < 4; ++i) {
        wpe__push_vec3(L, e.curve[i]);
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, "curve");
    lua_pushnumber(L, (double)wpe_color_from_vec4(e.color_start));
    lua_setfield(L, -2, "color_start");
    lua_pushnumber(L, (double)wpe_color_from_vec4(e.color_end));
    lua_setfield(L, -2, "color_end");
    return 1;
}

static int wpe__api_emit_particles(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double count = luaL_checknumber(L, 2);
    if (!(count >= 0.0 && count <= 100000.0) || count != floor(count))
        luaL_errorL(L, "argument #2: a whole number of particles from 0 to 100000");
    wpe__check_emitter(L, entity);
    lua_pushnumber(L, wpe_particles_emit(wpe__script_host_from(L)->ecs, entity, (uint32_t)count));
    return 1;
}

static int wpe__api_play_particles(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    wpe__check_emitter(L, entity);
    wpe_particles_restart(wpe__script_host_from(L)->ecs, entity);
    return 0;
}

static int wpe__api_stop_particles(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const bool clear = lua_isnoneornil(L, 2) ? false : luaL_checkboolean(L, 2);
    WPE_ParticleEmitter* e = wpe__check_emitter(L, entity);
    e->playing = false;
    e->started = false;
    if (clear) wpe_particles_clear(wpe__script_host_from(L)->ecs, entity);
    return 0;
}

static int wpe__api_particle_count(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    lua_pushnumber(L, wpe__check_emitter(L, entity)->count);
    return 1;
}

static int wpe__api_remove_particles(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_particles");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_PARTICLES))
        wpe__raise_result(L, "remove_particles",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_PARTICLES));
    return 0;
}

/* ---- Trails ---------------------------------------------------------------------------------------- */

static const char* const wpe__trail_blends[] = {"cutout", "alpha", "additive"};

/* The fields of a trail table over `base` (missing ones keep their values); raises on bad values. */
static WPE_Trail wpe__check_trail(lua_State* L, int table, WPE_Trail base) {
    luaL_checktype(L, table, LUA_TTABLE);
    const char* edges[] = {"base", "tip"};
    WPE_Entity* targets[] = {&base.base, &base.tip};
    for (int i = 0; i < 2; ++i) {
        lua_getfield(L, table, edges[i]);
        if (!lua_isnil(L, -1)) *targets[i] = wpe__check_entity(L, lua_gettop(L));
        lua_pop(L, 1);
    }
    base.emitting = wpe__field_bool(L, table, "emitting", base.emitting);
    base.visible = wpe__field_bool(L, table, "visible", base.visible);
    base.lifetime = wpe__field_number(L, table, "lifetime", base.lifetime);
    if (!(base.lifetime > 0.0f && base.lifetime <= 60.0f)) luaL_errorL(L, "lifetime must be 0..60 seconds");
    base.width_end = wpe__field_number(L, table, "width_end", base.width_end);
    if (!(base.width_end >= 0.0f && base.width_end <= 1.0f)) luaL_errorL(L, "width_end must be 0..1");
    base.smoothing = wpe__field_count(L, table, "smoothing", 1, 8, base.smoothing);
    const char* colors[] = {"color_start", "color_end"};
    WPE_Vec4* color_targets[] = {&base.color_start, &base.color_end};
    for (int i = 0; i < 2; ++i) {
        lua_getfield(L, table, colors[i]);
        if (!lua_isnil(L, -1)) *color_targets[i] = wpe_color_to_vec4(wpe__opt_color(L, -1));
        lua_pop(L, 1);
    }
    lua_getfield(L, table, "blend");
    if (!lua_isnil(L, -1)) {
        const char* blend = luaL_checkstring(L, -1);
        uint32_t found = UINT32_MAX;
        for (uint32_t i = 0; i < 3; ++i) {
            if (strcmp(blend, wpe__trail_blends[i]) == 0) found = i;
        }
        if (found == UINT32_MAX) luaL_errorL(L, "blend must be \"additive\", \"alpha\" or \"cutout\"");
        base.blend = (WPE_BillboardBlend)found;
    }
    lua_pop(L, 1);
    return base;
}

/* Changes (or adds) an entity's trail; recorded places stay. */
static int wpe__api_set_trail(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Trail* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_TRAIL);
    const WPE_Trail settings = wpe__check_trail(L, 2, existing ? *existing : wpe_trail_default());
    WPE_Trail* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_TRAIL); /* Re-fetch. */
    if (live) {
        *live = settings; /* Its samples were copied from `live` itself. */
        return 0;
    }
    wpe__check_unrestricted(L, "set_trail");
    wpe__raise_result(L, "set_trail",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_TRAIL, &settings, NULL));
    return 0;
}

static int wpe__api_get_trail(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Trail* found = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_TRAIL);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Trail t = *found; /* Copy before pushing. */
    lua_createtable(L, 0, 11);
    const struct {
        const char* key;
        WPE_Entity value;
    } edges[] = {{"base", t.base}, {"tip", t.tip}};
    for (size_t i = 0; i < 2; ++i) {
        if (edges[i].value == WPE_ENTITY_NULL) {
            lua_pushnil(L);
        } else {
            lua_pushnumber(L, edges[i].value);
        }
        lua_setfield(L, -2, edges[i].key);
    }
    lua_pushboolean(L, t.emitting);
    lua_setfield(L, -2, "emitting");
    lua_pushboolean(L, t.visible);
    lua_setfield(L, -2, "visible");
    lua_pushnumber(L, t.lifetime);
    lua_setfield(L, -2, "lifetime");
    lua_pushnumber(L, t.width_end);
    lua_setfield(L, -2, "width_end");
    lua_pushnumber(L, t.smoothing);
    lua_setfield(L, -2, "smoothing");
    lua_pushnumber(L, (double)wpe_color_from_vec4(t.color_start));
    lua_setfield(L, -2, "color_start");
    lua_pushnumber(L, (double)wpe_color_from_vec4(t.color_end));
    lua_setfield(L, -2, "color_end");
    lua_pushstring(L, wpe__trail_blends[t.blend]);
    lua_setfield(L, -2, "blend");
    lua_pushnumber(L, t.sample_count);
    lua_setfield(L, -2, "samples");
    return 1;
}

static int wpe__api_clear_trail(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (!wpe_ecs_has_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_TRAIL))
        luaL_errorL(L, "entity 0x%08x has no trail", entity);
    wpe_trail_clear(wpe__script_host_from(L)->ecs, entity);
    return 0;
}

static int wpe__api_remove_trail(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_trail");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_TRAIL))
        wpe__raise_result(L, "remove_trail", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_TRAIL));
    return 0;
}

/* ---- Marks ----------------------------------------------------------------------------------------- */

/* The fields of a marks table over `base` (missing ones keep their values); raises on bad values. */
static WPE_Marks wpe__check_marks(lua_State* L, int table, WPE_Marks base) {
    luaL_checktype(L, table, LUA_TTABLE);
    base.emitting = wpe__field_bool(L, table, "emitting", base.emitting);
    base.visible = wpe__field_bool(L, table, "visible", base.visible);
    const struct {
        const char* key;
        float* value;
        float min, max;
    } numbers[] = {{"strength", &base.strength, 0.0f, 1.0f},    {"width", &base.width, 0.001f, 100.0f},
                   {"lifetime", &base.lifetime, 0.0f, 3600.0f}, {"fade", &base.fade, 0.0f, 3600.0f},
                   {"spacing", &base.spacing, 0.01f, 100.0f},   {"lift", &base.lift, -10.0f, 10.0f}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        *numbers[i].value = wpe__field_number(L, table, numbers[i].key, *numbers[i].value);
        if (!(*numbers[i].value >= numbers[i].min && *numbers[i].value <= numbers[i].max))
            luaL_errorL(L, "%s must be %g..%g", numbers[i].key, (double)numbers[i].min,
                        (double)numbers[i].max);
    }
    base.capacity = wpe__field_count(L, table, "capacity", 1, WPE_MARKS_MAX_CAPACITY, base.capacity);
    lua_getfield(L, table, "color");
    if (!lua_isnil(L, -1)) base.color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, table, "blend");
    if (!lua_isnil(L, -1)) {
        const char* blend = luaL_checkstring(L, -1);
        uint32_t found = UINT32_MAX;
        for (uint32_t i = 0; i < 3; ++i) {
            if (strcmp(blend, wpe__trail_blends[i]) == 0) found = i;
        }
        if (found == UINT32_MAX) luaL_errorL(L, "blend must be \"additive\", \"alpha\" or \"cutout\"");
        base.blend = (WPE_BillboardBlend)found;
    }
    lua_pop(L, 1);
    return base;
}

/* Changes (or adds) an entity's marks; those laid stay (unless the capacity changes). */
static int wpe__api_set_marks(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Marks* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_MARKS);
    const WPE_Marks settings = wpe__check_marks(L, 2, existing ? *existing : wpe_marks_default());
    WPE_Marks* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_MARKS); /* Re-fetch. */
    if (live) {
        *live = settings; /* Its samples were copied from `live` itself. */
        return 0;
    }
    wpe__check_unrestricted(L, "set_marks");
    wpe__raise_result(L, "set_marks",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_MARKS, &settings, NULL));
    return 0;
}

static int wpe__api_get_marks(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Marks* found = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_MARKS);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Marks m = *found; /* Copy before pushing. */
    lua_createtable(L, 0, 13);
    lua_pushboolean(L, m.emitting);
    lua_setfield(L, -2, "emitting");
    lua_pushboolean(L, m.visible);
    lua_setfield(L, -2, "visible");
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"strength", m.strength}, {"width", m.width},     {"lifetime", m.lifetime},
                   {"fade", m.fade},         {"spacing", m.spacing}, {"lift", m.lift},
                   {"capacity", m.capacity}, {"samples", m.count},   {"color", wpe_color_from_vec4(m.color)}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    lua_pushstring(L, wpe__trail_blends[m.blend]);
    lua_setfield(L, -2, "blend");
    return 1;
}

static int wpe__api_clear_marks(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (!wpe_ecs_has_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_MARKS))
        luaL_errorL(L, "entity 0x%08x has no marks", entity);
    wpe_marks_clear(wpe__script_host_from(L)->ecs, entity);
    return 0;
}

static int wpe__api_remove_marks(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_marks");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_MARKS))
        wpe__raise_result(L, "remove_marks", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_MARKS));
    return 0;
}

/* ---- Lightning ------------------------------------------------------------------------------------- */

/* The fields of a lightning table over `base` (missing ones keep their values); raises on bad values. */
static WPE_Lightning wpe__check_lightning(lua_State* L, int table, WPE_Lightning base) {
    luaL_checktype(L, table, LUA_TTABLE);
    base.visible = wpe__field_bool(L, table, "visible", base.visible);
    const struct {
        const char* key;
        float* value;
        float min, max;
    } numbers[] = {{"thickness", &base.thickness, 0.0f, 100.0f},
                   {"voltage", &base.voltage, 0.0f, 1.0f},
                   {"flicker", &base.flicker, 0.0f, 60.0f},
                   {"spread", &base.spread, 0.0f, 1000.0f},
                   {"duration", &base.duration, 0.0f, 3600.0f}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        *numbers[i].value = wpe__field_number(L, table, numbers[i].key, *numbers[i].value);
        if (!(*numbers[i].value >= numbers[i].min && *numbers[i].value <= numbers[i].max))
            luaL_errorL(L, "%s must be %g..%g", numbers[i].key, (double)numbers[i].min,
                        (double)numbers[i].max);
    }
    base.branches = wpe__field_count(L, table, "branches", 0, WPE_LIGHTNING_MAX_BRANCHES, base.branches);
    base.detail = wpe__field_count(L, table, "detail", 1, WPE_LIGHTNING_MAX_DETAIL, base.detail);
    base.seed = wpe__field_count(L, table, "seed", 0, WPE_LIGHTNING_MAX_SEED, base.seed);
    base.tip = wpe__field_vec3(L, table, "tip", base.tip);
    if (!isfinite(base.tip.x) || !isfinite(base.tip.y) || !isfinite(base.tip.z))
        luaL_errorL(L, "tip must be a finite vector");
    const char* colors[] = {"color", "core_color"};
    WPE_Vec4* color_targets[] = {&base.color, &base.core_color};
    for (int i = 0; i < 2; ++i) {
        lua_getfield(L, table, colors[i]);
        if (!lua_isnil(L, -1)) *color_targets[i] = wpe_color_to_vec4(wpe__opt_color(L, -1));
        lua_pop(L, 1);
    }
    lua_getfield(L, table, "target");
    if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) {
        base.target = WPE_ENTITY_NULL; /* target = false: back to `tip`. */
    } else if (!lua_isnil(L, -1)) {
        base.target = wpe__check_entity(L, lua_gettop(L));
    }
    lua_pop(L, 1);
    lua_getfield(L, table, "blend");
    if (!lua_isnil(L, -1)) {
        const char* blend = luaL_checkstring(L, -1);
        uint32_t found = UINT32_MAX;
        for (uint32_t i = 0; i < 3; ++i) {
            if (strcmp(blend, wpe__trail_blends[i]) == 0) found = i;
        }
        if (found == UINT32_MAX) luaL_errorL(L, "blend must be \"additive\", \"alpha\" or \"cutout\"");
        base.blend = (WPE_BillboardBlend)found;
    }
    lua_pop(L, 1);
    return base;
}

/* Changes (or adds) an entity's lightning arc; its shape goes on flickering. */
static int wpe__api_set_lightning(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Lightning* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_LIGHTNING);
    const WPE_Lightning settings = wpe__check_lightning(L, 2, existing ? *existing : wpe_lightning_default());
    WPE_Lightning* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_LIGHTNING); /* Re-fetch. */
    if (live) {
        *live = settings;
        return 0;
    }
    wpe__check_unrestricted(L, "set_lightning");
    wpe__raise_result(L, "set_lightning",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_LIGHTNING, &settings, NULL));
    return 0;
}

static int wpe__api_get_lightning(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Ecs* ecs = wpe__script_host_from(L)->ecs;
    const WPE_Lightning* found = wpe_ecs_get_component(ecs, entity, WPE_COMP_LIGHTNING);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Lightning l = *found; /* Copy before pushing. */
    WPE_Vec3 start = wpe_vec3(0, 0, 0), end = wpe_vec3(0, 0, 0);
    const bool placed = wpe_lightning_ends(ecs, entity, &start, &end);
    lua_createtable(L, 0, 20);
    lua_pushboolean(L, l.visible);
    lua_setfield(L, -2, "visible");
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"thickness", l.thickness},
                   {"branches", l.branches},
                   {"voltage", l.voltage},
                   {"flicker", l.flicker},
                   {"spread", l.spread},
                   {"detail", l.detail},
                   {"seed", l.seed},
                   {"duration", l.duration},
                   {"remaining", l.remaining},
                   {"shape", l.shape},
                   {"glow", l.glow},
                   {"post_layer", l.post_layer},
                   {"color", wpe_color_from_vec4(l.color)},
                   {"core_color", wpe_color_from_vec4(l.core_color)}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    wpe__push_vec3(L, l.tip);
    lua_setfield(L, -2, "tip");
    if (placed) {
        wpe__push_vec3(L, start);
        lua_setfield(L, -2, "start_point");
        wpe__push_vec3(L, end);
        lua_setfield(L, -2, "end_point");
    }
    if (l.target == WPE_ENTITY_NULL) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, l.target);
    }
    lua_setfield(L, -2, "target");
    lua_pushstring(L, wpe__trail_blends[l.blend]);
    lua_setfield(L, -2, "blend");
    return 1;
}

static int wpe__api_strike_lightning(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Ecs* ecs = wpe__script_host_from(L)->ecs;
    if (!wpe_ecs_has_component(ecs, entity, WPE_COMP_LIGHTNING))
        luaL_errorL(L, "entity 0x%08x has no lightning", entity);
    wpe_lightning_strike(ecs, entity);
    return 0;
}

static int wpe__api_remove_lightning(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_lightning");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_LIGHTNING))
        wpe__raise_result(L, "remove_lightning",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_LIGHTNING));
    return 0;
}

/* ---- Flames ---------------------------------------------------------------------------------------- */

/* Changes (or adds) an entity's flame; it burns on from where it is. */
static int wpe__api_set_flame(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const int table = 2;
    luaL_checktype(L, table, LUA_TTABLE);
    const WPE_Flame* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_FLAME);
    WPE_Flame f = existing ? *existing : wpe_flame_default();
    f.visible = wpe__field_bool(L, table, "visible", f.visible);
    const struct {
        const char* key;
        float* value;
        float min, max;
    } numbers[] = {{"height", &f.height, 0.0f, 1000.0f},
                   {"width", &f.width, 0.0f, 1000.0f},
                   {"strength", &f.strength, 0.0f, 1.0f},
                   {"speed", &f.speed, 0.0f, 100.0f},
                   {"trail", &f.trail, 0.0f, 2.0f},
                   {"wind", &f.wind, 0.0f, 100.0f},
                   {"turbulence", &f.turbulence, 0.0f, 1.0f},
                   {"tongues", &f.tongues, 1.0f, 16.0f},
                   {"soft", &f.soft, 0.0f, 1.0f},
                   {"glow", &f.glow, 0.0f, 1.0f}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        *numbers[i].value = wpe__field_number(L, table, numbers[i].key, *numbers[i].value);
        if (!(*numbers[i].value >= numbers[i].min && *numbers[i].value <= numbers[i].max))
            luaL_errorL(L, "%s must be %g..%g", numbers[i].key, (double)numbers[i].min,
                        (double)numbers[i].max);
    }
    f.seed = wpe__field_count(L, table, "seed", 0, WPE_FLAME_MAX_SEED, f.seed);
    const char* colors[] = {"core_color", "color", "edge_color"};
    WPE_Vec4* color_targets[] = {&f.core_color, &f.color, &f.edge_color};
    for (int i = 0; i < 3; ++i) {
        lua_getfield(L, table, colors[i]);
        if (!lua_isnil(L, -1)) *color_targets[i] = wpe_color_to_vec4(wpe__opt_color(L, -1));
        lua_pop(L, 1);
    }
    lua_getfield(L, table, "blend");
    if (!lua_isnil(L, -1)) {
        const char* blend = luaL_checkstring(L, -1);
        uint32_t found = UINT32_MAX;
        for (uint32_t i = 0; i < 3; ++i) {
            if (strcmp(blend, wpe__trail_blends[i]) == 0) found = i;
        }
        if (found == UINT32_MAX) luaL_errorL(L, "blend must be \"additive\", \"alpha\" or \"cutout\"");
        f.blend = (WPE_BillboardBlend)found;
    }
    lua_pop(L, 1);
    WPE_Flame* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_FLAME); /* Re-fetch. */
    if (live) {
        *live = f; /* Its past was copied from `live` itself. */
        return 0;
    }
    wpe__check_unrestricted(L, "set_flame");
    wpe__raise_result(L, "set_flame", wpe_ecs_add_component(host->ecs, entity, WPE_COMP_FLAME, &f, NULL));
    return 0;
}

static int wpe__api_get_flame(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Flame* found = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_FLAME);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Flame f = *found; /* Copy before pushing. */
    lua_createtable(L, 0, 17);
    lua_pushboolean(L, f.visible);
    lua_setfield(L, -2, "visible");
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"height", f.height},
                   {"width", f.width},
                   {"strength", f.strength},
                   {"speed", f.speed},
                   {"trail", f.trail},
                   {"wind", f.wind},
                   {"turbulence", f.turbulence},
                   {"tongues", f.tongues},
                   {"soft", f.soft},
                   {"glow", f.glow},
                   {"seed", f.seed},
                   {"post_layer", f.post_layer},
                   {"core_color", wpe_color_from_vec4(f.core_color)},
                   {"color", wpe_color_from_vec4(f.color)},
                   {"edge_color", wpe_color_from_vec4(f.edge_color)}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    lua_pushstring(L, wpe__trail_blends[f.blend]);
    lua_setfield(L, -2, "blend");
    return 1;
}

static int wpe__api_remove_flame(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_flame");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_FLAME))
        wpe__raise_result(L, "remove_flame", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_FLAME));
    return 0;
}

/* ---- Bulges in the ground -------------------------------------------------------------------------- */

static const char* const wpe__bulge_shapes[] = {"ridge", "ring"};

/* Changes (or adds) an entity's bulge. */
static int wpe__api_set_bulge(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const int table = 2;
    luaL_checktype(L, table, LUA_TTABLE);
    const WPE_Bulge* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_BULGE);
    WPE_Bulge b = existing ? *existing : wpe_bulge_default();
    b.visible = wpe__field_bool(L, table, "visible", b.visible);
    b.height = wpe__field_ranged(L, table, "set_bulge", "height", -1e3f, 1e3f, b.height);
    b.width = wpe__field_ranged(L, table, "set_bulge", "width", 0.01f, 1e4f, b.width);
    b.length = wpe__field_ranged(L, table, "set_bulge", "length", 0.01f, 1e4f, b.length);
    b.radius = wpe__field_ranged(L, table, "set_bulge", "radius", 0.0f, 1e4f, b.radius);
    b.depth = wpe__field_ranged(L, table, "set_bulge", "depth", 0.01f, 1e4f, b.depth);
    b.lean = wpe__field_ranged(L, table, "set_bulge", "lean", -4.0f, 4.0f, b.lean);
    b.rough = wpe__field_ranged(L, table, "set_bulge", "rough", 0.0f, 1.0f, b.rough);
    lua_getfield(L, table, "shape");
    if (!lua_isnil(L, -1)) {
        const char* shape = luaL_checkstring(L, -1);
        if (strcmp(shape, wpe__bulge_shapes[WPE_BULGE_RIDGE]) == 0)
            b.shape = WPE_BULGE_RIDGE;
        else if (strcmp(shape, wpe__bulge_shapes[WPE_BULGE_RING]) == 0)
            b.shape = WPE_BULGE_RING;
        else
            luaL_errorL(L, "shape must be \"ridge\" or \"ring\"");
    }
    lua_pop(L, 1);
    WPE_Bulge* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_BULGE); /* Re-fetch. */
    if (live) {
        *live = b;
        return 0;
    }
    wpe__check_unrestricted(L, "set_bulge");
    wpe__raise_result(L, "set_bulge", wpe_ecs_add_component(host->ecs, entity, WPE_COMP_BULGE, &b, NULL));
    return 0;
}

static int wpe__api_get_bulge(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Bulge* found = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_BULGE);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Bulge b = *found; /* Copy before pushing. */
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"height", b.height}, {"width", b.width}, {"length", b.length}, {"radius", b.radius},
                   {"depth", b.depth},   {"lean", b.lean},   {"rough", b.rough}};
    lua_createtable(L, 0, 9);
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    lua_pushstring(L, wpe__bulge_shapes[b.shape]);
    lua_setfield(L, -2, "shape");
    lua_pushboolean(L, b.visible);
    lua_setfield(L, -2, "visible");
    return 1;
}

static int wpe__api_remove_bulge(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_bulge");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_BULGE))
        wpe__raise_result(L, "remove_bulge", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_BULGE));
    return 0;
}

/* wpe.get_bulge_lift(point): how many meters bulges lift the ground there. */
static int wpe__api_get_bulge_lift(lua_State* L) {
    lua_pushnumber(L, wpe_bulge_lift(wpe__script_host_from(L)->ecs, wpe__check_vec3(L, 1)));
    return 1;
}

/* ---- Ropes ---------------------------------------------------------------------------------------- */

/* An entity field of a rope table: nil keeps it, false clears it. */
static WPE_Entity wpe__rope_entity(lua_State* L, int table, const char* key, WPE_Entity fallback) {
    lua_getfield(L, table, key);
    WPE_Entity value = fallback;
    if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) {
        value = WPE_ENTITY_NULL;
    } else if (!lua_isnil(L, -1)) {
        value = wpe__check_entity(L, lua_gettop(L));
    }
    lua_pop(L, 1);
    return value;
}

static float wpe__rope_number(lua_State* L, int table, const char* key, float fallback, float min,
                              float max) {
    const float value = wpe__field_number(L, table, key, fallback);
    if (!(value >= min && value <= max)) luaL_errorL(L, "%s must be %g..%g", key, (double)min, (double)max);
    return value;
}

/* The fields of a rope table over `base` (missing ones keep theirs); an "image" path (or false: none) is
 * returned through *out_image / *out_clear_image. Raises on bad values. */
static WPE_Rope wpe__check_rope(lua_State* L, int table, WPE_Rope base, const char** out_image,
                                bool* out_clear_image) {
    luaL_checktype(L, table, LUA_TTABLE);
    lua_getfield(L, table, "image");
    *out_clear_image = lua_isboolean(L, -1) && !lua_toboolean(L, -1);
    *out_image = lua_isnil(L, -1) || *out_clear_image ? NULL : luaL_checkstring(L, -1);
    lua_pop(L, 1); /* The string stays valid: the table holds it. */
    base.target = wpe__rope_entity(L, table, "target", base.target);
    base.carry = wpe__rope_entity(L, table, "carry", base.carry);
    base.collider = wpe__rope_entity(L, table, "collider", base.collider);
    base.end_weight = wpe__rope_number(L, table, "end_weight", base.end_weight, 1.0f, 1000.0f);
    base.length = wpe__rope_number(L, table, "length", base.length, 0.0f, 1000.0f);
    base.segments = wpe__field_count(L, table, "segments", 1, WPE_ROPE_MAX_SEGMENTS, base.segments);
    base.width = wpe__rope_number(L, table, "width", base.width, 0.0f, 100.0f);
    base.width_end = wpe__rope_number(L, table, "width_end", base.width_end, 0.0f, 1.0f);
    lua_getfield(L, table, "color");
    if (!lua_isnil(L, -1)) base.color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    base.tile = wpe__rope_number(L, table, "tile", base.tile, 0.0f, 1000.0f);
    base.gravity = wpe__rope_number(L, table, "gravity", base.gravity, -100.0f, 100.0f);
    base.wind = wpe__rope_number(L, table, "wind", base.wind, -100.0f, 100.0f);
    base.damping = wpe__rope_number(L, table, "damping", base.damping, 0.0f, 1.0f);
    base.stiffness = wpe__rope_number(L, table, "stiffness", base.stiffness, 0.0f, 1.0f);
    base.collider_radius = wpe__rope_number(L, table, "collider_radius", base.collider_radius, 0.0f, 1000.0f);
    base.blend = (WPE_BillboardBlend)wpe__field_choice(L, table, "blend", wpe__trail_blends, 3, base.blend);
    base.lit = wpe__field_bool(L, table, "lit", base.lit);
    base.visible = wpe__field_bool(L, table, "visible", base.visible);
    return base;
}

/* Changes (or adds) an entity's rope; a change of image replaces the component (its hooks take the new
 * reference), which lays the rope out again. */
static int wpe__api_set_rope(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Rope* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_ROPE);
    const char* image = NULL;
    bool clear_image = false;
    WPE_Rope rope = wpe__check_rope(L, 2, existing ? *existing : wpe_rope_default(), &image, &clear_image);
    if (image && !wpe_vfs_path_is_valid(image))
        luaL_errorL(L, "wpe.set_rope: '%s' is not an asset path", image);
    WPE_Rope* live =
        wpe_ecs_get_component(host->ecs, entity, WPE_COMP_ROPE); /* Re-fetch after raising calls. */
    if (live && !image && !clear_image) {
        *live = rope;
        return 0;
    }
    /* A new component: a new rope (no image unless given), or a changed image. */
    wpe__check_unrestricted(L, "set_rope");
    WPE_AssetHandle loaded = WPE_ASSET_NONE;
    if (image)
        wpe__raise_result(L, "set_rope", wpe_asset_load(host->assets, WPE_ASSET_IMAGE, image, &loaded));
    rope.image = loaded;
    rope.texture = NULL;
    /* Raising is unsafe while `loaded` is held: collect the result, release, then raise. */
    WPE_Result result = WPE_RESULT_OK;
    if (live) result = wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_ROPE);
    if (result == WPE_RESULT_OK)
        result = wpe_ecs_add_component(host->ecs, entity, WPE_COMP_ROPE, &rope, NULL);
    wpe_asset_release(host->assets, loaded); /* The component holds its own reference. */
    wpe__raise_result(L, "set_rope", result);
    return 0;
}

static int wpe__api_get_rope(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Rope* found = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_ROPE);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Rope r = *found; /* Copy before pushing. */
    const char* image = wpe_asset_path(host->assets, r.image);
    lua_createtable(L, 0, 24);
    if (image) {
        lua_pushstring(L, image);
        lua_setfield(L, -2, "image");
    }
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"end_weight", r.end_weight},
                   {"length", r.length},
                   {"segments", r.segments},
                   {"width", r.width},
                   {"width_end", r.width_end},
                   {"tile", r.tile},
                   {"gravity", r.gravity},
                   {"wind", r.wind},
                   {"damping", r.damping},
                   {"stiffness", r.stiffness},
                   {"collider_radius", r.collider_radius},
                   {"glow", r.glow},
                   {"post_layer", r.post_layer},
                   {"color", wpe_color_from_vec4(r.color)}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    const struct {
        const char* key;
        WPE_Entity value;
    } entities[] = {{"target", r.target}, {"carry", r.carry}, {"collider", r.collider}};
    for (size_t i = 0; i < sizeof entities / sizeof entities[0]; ++i) {
        if (entities[i].value == WPE_ENTITY_NULL) continue;
        lua_pushnumber(L, entities[i].value);
        lua_setfield(L, -2, entities[i].key);
    }
    lua_pushstring(L, wpe__trail_blends[r.blend]);
    lua_setfield(L, -2, "blend");
    lua_pushboolean(L, r.lit);
    lua_setfield(L, -2, "lit");
    lua_pushboolean(L, r.visible);
    lua_setfield(L, -2, "visible");
    /* Where it hangs now, from the entity to its end (none before its first update). */
    lua_createtable(L, (int)r.point_count, 0);
    for (uint32_t i = 0; i < r.point_count; ++i) {
        wpe__push_vec3(L, r.points[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_setfield(L, -2, "points");
    if (r.point_count > 0) {
        wpe__push_vec3(L, r.points[r.point_count - 1u]);
        lua_setfield(L, -2, "end_point");
    }
    return 1;
}

static int wpe__api_reset_rope(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Ecs* ecs = wpe__script_host_from(L)->ecs;
    if (!wpe_ecs_has_component(ecs, entity, WPE_COMP_ROPE))
        luaL_errorL(L, "entity 0x%08x has no rope", entity);
    wpe_rope_reset(ecs, entity);
    return 0;
}

static int wpe__api_remove_rope(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_rope");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_ROPE))
        wpe__raise_result(L, "remove_rope", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_ROPE));
    return 0;
}

/* ---- Cloth ---------------------------------------------------------------------------------------- */

static const char* const wpe__cloth_pins[] = {"top", "top_corners", "left"};

/* The fields of a cloth table over `base`, like a rope's. */
static WPE_Cloth wpe__check_cloth(lua_State* L, int table, WPE_Cloth base, const char** out_image,
                                  bool* out_clear_image) {
    luaL_checktype(L, table, LUA_TTABLE);
    lua_getfield(L, table, "image");
    *out_clear_image = lua_isboolean(L, -1) && !lua_toboolean(L, -1);
    *out_image = lua_isnil(L, -1) || *out_clear_image ? NULL : luaL_checkstring(L, -1);
    lua_pop(L, 1); /* The string stays valid: the table holds it. */
    base.collider = wpe__rope_entity(L, table, "collider", base.collider);
    base.width = wpe__rope_number(L, table, "width", base.width, 0.001f, 1000.0f);
    base.height = wpe__rope_number(L, table, "height", base.height, 0.001f, 1000.0f);
    base.columns = wpe__field_count(L, table, "columns", 2, WPE_CLOTH_MAX_SIDE, base.columns);
    base.rows = wpe__field_count(L, table, "rows", 2, WPE_CLOTH_MAX_SIDE, base.rows);
    base.pin = (WPE_ClothPin)wpe__field_choice(L, table, "pin", wpe__cloth_pins, 3, base.pin);
    lua_getfield(L, table, "color");
    if (!lua_isnil(L, -1)) base.color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    base.gravity = wpe__rope_number(L, table, "gravity", base.gravity, -100.0f, 100.0f);
    base.wind = wpe__rope_number(L, table, "wind", base.wind, -100.0f, 100.0f);
    base.damping = wpe__rope_number(L, table, "damping", base.damping, 0.0f, 1.0f);
    base.stiffness = wpe__rope_number(L, table, "stiffness", base.stiffness, 0.0f, 1.0f);
    base.collider_radius = wpe__rope_number(L, table, "collider_radius", base.collider_radius, 0.0f, 1000.0f);
    base.blend = (WPE_BillboardBlend)wpe__field_choice(L, table, "blend", wpe__trail_blends, 3, base.blend);
    base.lit = wpe__field_bool(L, table, "lit", base.lit);
    base.visible = wpe__field_bool(L, table, "visible", base.visible);
    return base;
}

static int wpe__api_set_cloth(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Cloth* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_CLOTH);
    const char* image = NULL;
    bool clear_image = false;
    WPE_Cloth cloth =
        wpe__check_cloth(L, 2, existing ? *existing : wpe_cloth_default(), &image, &clear_image);
    if (image && !wpe_vfs_path_is_valid(image))
        luaL_errorL(L, "wpe.set_cloth: '%s' is not an asset path", image);
    WPE_Cloth* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_CLOTH); /* Re-fetch after raising. */
    if (live && !image && !clear_image) {
        *live = cloth;
        return 0;
    }
    /* A new component: a new cloth (no image unless given), or a changed image. */
    wpe__check_unrestricted(L, "set_cloth");
    WPE_AssetHandle loaded = WPE_ASSET_NONE;
    if (image)
        wpe__raise_result(L, "set_cloth", wpe_asset_load(host->assets, WPE_ASSET_IMAGE, image, &loaded));
    cloth.image = loaded;
    cloth.texture = NULL;
    /* Raising is unsafe while `loaded` is held: collect the result, release, then raise. */
    WPE_Result result = WPE_RESULT_OK;
    if (live) result = wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_CLOTH);
    if (result == WPE_RESULT_OK)
        result = wpe_ecs_add_component(host->ecs, entity, WPE_COMP_CLOTH, &cloth, NULL);
    wpe_asset_release(host->assets, loaded); /* The component holds its own reference. */
    wpe__raise_result(L, "set_cloth", result);
    return 0;
}

static int wpe__api_get_cloth(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Cloth* found = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_CLOTH);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    /* (Only what is pushed is copied: the component is large.) */
    const char* image = wpe_asset_path(host->assets, found->image);
    const WPE_Cloth c = *found;
    lua_createtable(L, 0, 20);
    if (image) {
        lua_pushstring(L, image);
        lua_setfield(L, -2, "image");
    }
    const struct {
        const char* key;
        double value;
    } numbers[] = {
        {"width", c.width},     {"height", c.height},         {"columns", c.columns},
        {"rows", c.rows},       {"gravity", c.gravity},       {"wind", c.wind},
        {"damping", c.damping}, {"stiffness", c.stiffness},   {"collider_radius", c.collider_radius},
        {"glow", c.glow},       {"post_layer", c.post_layer}, {"color", wpe_color_from_vec4(c.color)}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    if (c.collider != WPE_ENTITY_NULL) {
        lua_pushnumber(L, c.collider);
        lua_setfield(L, -2, "collider");
    }
    lua_pushstring(L, wpe__cloth_pins[c.pin]);
    lua_setfield(L, -2, "pin");
    lua_pushstring(L, wpe__trail_blends[c.blend]);
    lua_setfield(L, -2, "blend");
    lua_pushboolean(L, c.lit);
    lua_setfield(L, -2, "lit");
    lua_pushboolean(L, c.visible);
    lua_setfield(L, -2, "visible");
    /* Where its points are now, row by row from the top-left (none before its first update). */
    lua_createtable(L, (int)c.point_count, 0);
    for (uint32_t i = 0; i < c.point_count; ++i) {
        wpe__push_vec3(L, c.points[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_setfield(L, -2, "points");
    return 1;
}

static int wpe__api_reset_cloth(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Ecs* ecs = wpe__script_host_from(L)->ecs;
    if (!wpe_ecs_has_component(ecs, entity, WPE_COMP_CLOTH))
        luaL_errorL(L, "entity 0x%08x has no cloth", entity);
    wpe_cloth_reset(ecs, entity);
    return 0;
}

static int wpe__api_remove_cloth(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_cloth");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_CLOTH))
        wpe__raise_result(L, "remove_cloth", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_CLOTH));
    return 0;
}

/* ---- Spring bones --------------------------------------------------------------------------------- */

/* Changes (or adds) an entity's spring: a bone that swings around its pose. Its swing goes on. */
static int wpe__api_set_spring_bone(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const int table = 2;
    luaL_checktype(L, table, LUA_TTABLE);
    const WPE_SpringBone* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SPRING_BONE);
    WPE_SpringBone b = existing ? *existing : wpe_spring_bone_default();
    lua_getfield(L, table, "tip");
    if (!lua_isnil(L, -1)) b.tip = wpe__check_vec3(L, -1);
    lua_pop(L, 1);
    b.stiffness = wpe__rope_number(L, table, "stiffness", b.stiffness, 0.0f, 1.0f);
    b.damping = wpe__rope_number(L, table, "damping", b.damping, 0.0f, 1.0f);
    b.drag = wpe__rope_number(L, table, "drag", b.drag, 0.0f, 100.0f);
    b.gravity = wpe__rope_number(L, table, "gravity", b.gravity, -100.0f, 100.0f);
    b.wind = wpe__rope_number(L, table, "wind", b.wind, -100.0f, 100.0f);
    b.max_angle = wpe__rope_number(L, table, "max_angle", b.max_angle, 0.0f, 3.1415927f);
    if (!(wpe_vec3_length(b.tip) > 1e-6f)) luaL_errorL(L, "tip must not be zero");
    if (!wpe_ecs_has_component(host->ecs, entity, WPE_COMP_TRANSFORM))
        luaL_errorL(L, "entity 0x%08x has no transform", entity);
    WPE_SpringBone* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SPRING_BONE); /* Re-fetch. */
    if (live) {
        *live = b;
        return 0;
    }
    wpe__check_unrestricted(L, "set_spring_bone");
    wpe__raise_result(L, "set_spring_bone",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_SPRING_BONE, &b, NULL));
    return 0;
}

static int wpe__api_get_spring_bone(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_SpringBone* found =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_SPRING_BONE);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_SpringBone b = *found;
    lua_createtable(L, 0, 8);
    wpe__push_vec3(L, b.tip);
    lua_setfield(L, -2, "tip");
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"stiffness", b.stiffness}, {"damping", b.damping}, {"drag", b.drag},
                   {"gravity", b.gravity},     {"wind", b.wind},       {"max_angle", b.max_angle}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    if (b.started) {
        wpe__push_vec3(L, b.point);
        lua_setfield(L, -2, "tip_point");
        lua_pushnumber(L, b.swing);
        lua_setfield(L, -2, "swing");
    }
    return 1;
}

static int wpe__api_reset_spring_bone(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_Ecs* ecs = wpe__script_host_from(L)->ecs;
    if (!wpe_ecs_has_component(ecs, entity, WPE_COMP_SPRING_BONE))
        luaL_errorL(L, "entity 0x%08x has no spring bone", entity);
    wpe_spring_bone_reset(ecs, entity);
    return 0;
}

static int wpe__api_remove_spring_bone(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_spring_bone");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_SpringBone* spring = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SPRING_BONE);
    if (!spring) return 0;
    /* Back to its pose (the animation would put it there next frame anyway). */
    WPE_Transform* t = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_TRANSFORM);
    if (t && spring->started) t->rotation = spring->base;
    wpe__raise_result(L, "remove_spring_bone",
                      wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_SPRING_BONE));
    return 0;
}

/* ---- Afterimages ------------------------------------------------------------------------------------ */

/* Changes (or adds) an entity's afterimages; those already left stay. */
static int wpe__api_set_afterimages(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const int table = 2;
    luaL_checktype(L, table, LUA_TTABLE);
    const WPE_Afterimages* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_AFTERIMAGES);
    WPE_Afterimages a = existing ? *existing : wpe_afterimages_default();
    a.emitting = wpe__field_bool(L, table, "emitting", a.emitting);
    a.visible = wpe__field_bool(L, table, "visible", a.visible);
    const struct {
        const char* key;
        float* value;
        float max;
    } numbers[] = {{"interval", &a.interval, 60.0f},
                   {"spacing", &a.spacing, 1000.0f},
                   {"lifetime", &a.lifetime, 60.0f},
                   {"transparency", &a.transparency, 1.0f},
                   {"glow", &a.glow, 1.0f}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        *numbers[i].value = wpe__field_number(L, table, numbers[i].key, *numbers[i].value);
        if (!(*numbers[i].value >= 0.0f && *numbers[i].value <= numbers[i].max))
            luaL_errorL(L, "%s must be 0..%g", numbers[i].key, (double)numbers[i].max);
    }
    a.max_images = wpe__field_count(L, table, "max_images", 1, WPE_AFTERIMAGES_MAX, a.max_images);
    a.offset = wpe__field_vec3(L, table, "offset", a.offset);
    if (!isfinite(a.offset.x) || !isfinite(a.offset.y) || !isfinite(a.offset.z))
        luaL_errorL(L, "offset must be a finite vector");
    lua_getfield(L, table, "color");
    if (!lua_isnil(L, -1)) a.color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    WPE_Afterimages* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_AFTERIMAGES); /* Re-fetch. */
    if (live) {
        *live = a; /* Its images were copied from `live` itself. */
        return 0;
    }
    wpe__check_unrestricted(L, "set_afterimages");
    wpe__raise_result(L, "set_afterimages",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_AFTERIMAGES, &a, NULL));
    return 0;
}

static int wpe__api_get_afterimages(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Afterimages* found =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_AFTERIMAGES);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Afterimages a = *found; /* Copy before pushing. */
    lua_createtable(L, 0, 11);
    lua_pushboolean(L, a.emitting);
    lua_setfield(L, -2, "emitting");
    lua_pushboolean(L, a.visible);
    lua_setfield(L, -2, "visible");
    wpe__push_vec3(L, a.offset);
    lua_setfield(L, -2, "offset");
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"interval", a.interval}, {"spacing", a.spacing},
                   {"lifetime", a.lifetime}, {"transparency", a.transparency},
                   {"glow", a.glow},         {"max_images", a.max_images},
                   {"images", a.count},      {"color", wpe_color_from_vec4(a.color)}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    return 1;
}

/* Raises unless the entity has afterimages. */
static WPE_Entity wpe__check_afterimages(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (!wpe_ecs_has_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_AFTERIMAGES))
        luaL_errorL(L, "entity 0x%08x has no afterimages", entity);
    return entity;
}

static int wpe__api_leave_afterimage(lua_State* L) {
    wpe_afterimages_leave(wpe__script_host_from(L)->ecs, wpe__check_afterimages(L));
    return 0;
}

static int wpe__api_clear_afterimages(lua_State* L) {
    wpe_afterimages_clear(wpe__script_host_from(L)->ecs, wpe__check_afterimages(L));
    return 0;
}

static int wpe__api_remove_afterimages(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_afterimages");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_AFTERIMAGES))
        wpe__raise_result(L, "remove_afterimages",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_AFTERIMAGES));
    return 0;
}

/* ---- Slashes --------------------------------------------------------------------------------------- */

static WPE_Slash wpe__check_slash(lua_State* L, int table, WPE_Slash base) {
    luaL_checktype(L, table, LUA_TTABLE);
    lua_getfield(L, table, "points");
    if (!lua_isnil(L, -1)) {
        luaL_checktype(L, -1, LUA_TTABLE);
        if (lua_objlen(L, -1) != 4) luaL_errorL(L, "points must be four vectors");
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, -1, i + 1);
            base.points[i] = wpe__check_vec3(L, lua_gettop(L));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    base.width = wpe__field_number(L, table, "width", base.width);
    base.length = wpe__field_number(L, table, "length", base.length);
    base.duration = wpe__field_number(L, table, "duration", base.duration);
    if (!(base.width >= 0.0f)) luaL_errorL(L, "width must not be negative");
    if (!(base.length > 0.0f && base.length <= 16.0f)) luaL_errorL(L, "length must be 0..16 (above 0)");
    if (!(base.duration > 0.0f && base.duration <= 60.0f)) luaL_errorL(L, "duration must be 0..60 seconds");
    base.segments = wpe__field_count(L, table, "segments", 2, 64, base.segments);
    base.visible = wpe__field_bool(L, table, "visible", base.visible);
    base.even = wpe__field_bool(L, table, "even", base.even);
    base.distortion = wpe__field_number(L, table, "distortion", base.distortion);
    base.distortion_width = wpe__field_number(L, table, "distortion_width", base.distortion_width);
    if (!(fabsf(base.distortion) <= 1e3f)) luaL_errorL(L, "distortion must be -1000..1000 pixels");
    if (!(base.distortion_width >= 0.5f && base.distortion_width <= 1e3f))
        luaL_errorL(L, "distortion_width must be 0.5..1000 pixels");
    const char* colors[] = {"color_head", "color_tail", "distortion_tint"};
    WPE_Vec4* color_targets[] = {&base.color_head, &base.color_tail, &base.distortion_tint};
    for (int i = 0; i < 3; ++i) {
        lua_getfield(L, table, colors[i]);
        if (!lua_isnil(L, -1)) *color_targets[i] = wpe_color_to_vec4(wpe__opt_color(L, -1));
        lua_pop(L, 1);
    }
    lua_getfield(L, table, "head");
    if (!lua_isnil(L, -1)) base.head = wpe__check_entity(L, lua_gettop(L));
    lua_pop(L, 1);
    lua_getfield(L, table, "blend");
    if (!lua_isnil(L, -1)) {
        const char* blend = luaL_checkstring(L, -1);
        uint32_t found = UINT32_MAX;
        for (uint32_t i = 0; i < 3; ++i) {
            if (strcmp(blend, wpe__trail_blends[i]) == 0) found = i;
        }
        if (found == UINT32_MAX) luaL_errorL(L, "blend must be \"additive\", \"alpha\" or \"cutout\"");
        base.blend = (WPE_BillboardBlend)found;
    }
    lua_pop(L, 1);
    return base;
}

/* Changes (or adds) an entity's slash; a sweep in progress goes on. */
static int wpe__api_set_slash(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Slash* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SLASH);
    const WPE_Slash settings = wpe__check_slash(L, 2, existing ? *existing : wpe_slash_default());
    WPE_Slash* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SLASH); /* Re-fetch. */
    if (live) {
        *live = settings;
        return 0;
    }
    wpe__check_unrestricted(L, "set_slash");
    wpe__raise_result(L, "set_slash",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_SLASH, &settings, NULL));
    return 0;
}

static int wpe__api_get_slash(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Slash* found = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_SLASH);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Slash s = *found; /* Copy before pushing. */
    lua_createtable(L, 0, 15);
    lua_createtable(L, 4, 0);
    for (int i = 0; i < 4; ++i) {
        wpe__push_vec3(L, s.points[i]);
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, "points");
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"width", s.width},
                   {"length", s.length},
                   {"duration", s.duration},
                   {"segments", s.segments},
                   {"time", s.time},
                   {"distortion", s.distortion},
                   {"distortion_width", s.distortion_width}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    lua_pushboolean(L, s.playing);
    lua_setfield(L, -2, "playing");
    lua_pushboolean(L, s.visible);
    lua_setfield(L, -2, "visible");
    lua_pushboolean(L, s.even);
    lua_setfield(L, -2, "even");
    lua_pushnumber(L, (double)wpe_color_from_vec4(s.color_head));
    lua_setfield(L, -2, "color_head");
    lua_pushnumber(L, (double)wpe_color_from_vec4(s.color_tail));
    lua_setfield(L, -2, "color_tail");
    lua_pushnumber(L, (double)wpe_color_from_vec4(s.distortion_tint));
    lua_setfield(L, -2, "distortion_tint");
    lua_pushstring(L, wpe__trail_blends[s.blend]);
    lua_setfield(L, -2, "blend");
    if (s.head == WPE_ENTITY_NULL) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, s.head);
    }
    lua_setfield(L, -2, "head");
    return 1;
}

static int wpe__api_play_slash(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (!wpe_ecs_has_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_SLASH))
        luaL_errorL(L, "entity 0x%08x has no slash", entity);
    wpe_slash_play(wpe__script_host_from(L)->ecs, entity);
    return 0;
}

static int wpe__api_remove_slash(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_slash");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_SLASH))
        wpe__raise_result(L, "remove_slash", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_SLASH));
    return 0;
}

/* ---- Animation state machines ----------------------------------------------------------------------- */

#define WPE__ANIM_MAX_STATES 64u
#define WPE__ANIM_MAX_TRANSITIONS 128u
#define WPE__ANIM_MAX_CONDITIONS 512u
#define WPE__ANIM_MAX_EVENTS 256u

/* The entity at or below `entity` (depth first) that has component `type`, or WPE_ENTITY_NULL. */
static WPE_Entity wpe__find_below(WPE_Ecs* ecs, WPE_Entity entity, WPE_ComponentType type) {
    WPE_Entity stack[WPE__TREE_MESHES];
    uint32_t top = 0;
    stack[top++] = entity;
    while (top > 0) {
        const WPE_Entity e = stack[--top];
        if (wpe_ecs_has_component(ecs, e, type)) return e;
        const WPE_Hierarchy* node = wpe_ecs_get_component(ecs, e, WPE_COMP_HIERARCHY);
        for (WPE_Entity c = node ? node->first_child : WPE_ENTITY_NULL;
             c != WPE_ENTITY_NULL && top < WPE__TREE_MESHES;) {
            stack[top++] = c;
            const WPE_Hierarchy* child = wpe_ecs_get_component(ecs, c, WPE_COMP_HIERARCHY);
            c = child ? child->next_sibling : WPE_ENTITY_NULL;
        }
    }
    return WPE_ENTITY_NULL;
}

/* The state machine at or below an entity; raises when there is none. */
static WPE_AnimStates* wpe__check_anim(lua_State* L, int index, const char* function,
                                       WPE_Entity* out_entity) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Entity entity = wpe__find_below(host->ecs, wpe__check_entity(L, index), WPE_COMP_ANIM_STATES);
    WPE_AnimStates* st = entity ? wpe_ecs_get_component(host->ecs, entity, WPE_COMP_ANIM_STATES) : NULL;
    if (!st || !st->graph)
        luaL_errorL(L, "wpe.%s: no animation states there (wpe.set_anim_states)", function);
    if (out_entity) *out_entity = entity;
    return st;
}

/* Copies a name into a fixed field, raising when it doesn't fit or is empty. */
static void wpe__anim_name(lua_State* L, char out[WPE_ANIM_NAME_MAX], const char* name, const char* what) {
    const size_t length = strlen(name);
    if (length == 0 || length >= WPE_ANIM_NAME_MAX)
        luaL_errorL(L, "wpe.set_anim_states: %s '%s' must be 1..%u characters", what, name,
                    WPE_ANIM_NAME_MAX - 1);
    memcpy(out, name, length + 1);
}

/* The string keys of the table at `index`, sorted (so states and parameters get the same order every time).
 * Leaves a Luau table of them on the stack; returns how many. */
static uint32_t wpe__sorted_keys(lua_State* L, int index, uint32_t max, const char* what) {
    lua_newtable(L);
    const int keys = lua_gettop(L);
    uint32_t count = 0;
    lua_pushnil(L);
    while (lua_next(L, index)) {
        lua_pop(L, 1);
        if (lua_type(L, -1) != LUA_TSTRING) luaL_errorL(L, "wpe.set_anim_states: %s are named", what);
        if (++count > max) luaL_errorL(L, "wpe.set_anim_states: more than %u %s", max, what);
        lua_pushvalue(L, -1);
        lua_rawseti(L, keys, (int)count);
    }
    /* Insertion sort by name (counts are small). */
    for (uint32_t i = 2; i <= count; ++i) {
        for (uint32_t k = i; k > 1; --k) {
            lua_rawgeti(L, keys, (int)k - 1);
            lua_rawgeti(L, keys, (int)k);
            const bool swap = strcmp(lua_tostring(L, -2), lua_tostring(L, -1)) > 0;
            if (swap) {
                lua_rawseti(L, keys, (int)k - 1);
                lua_rawseti(L, keys, (int)k);
            } else {
                lua_pop(L, 2);
                break;
            }
        }
    }
    return count;
}

/* Reads one condition of a transition's `when` list (the item on the stack's top). */
static WPE_AnimCondition wpe__anim_condition(lua_State* L, const WPE_AnimParam* params,
                                             uint32_t param_count) {
    const char* name = NULL;
    WPE_AnimCondition c = {.compare = WPE_ANIM_IS_SET};
    const int item = lua_gettop(L);
    if (lua_type(L, item) == LUA_TSTRING) {
        name = lua_tostring(L, item);
        if (name[0] == '!') {
            c.compare = WPE_ANIM_IS_NOT_SET;
            ++name;
        }
    } else {
        luaL_checktype(L, item, LUA_TTABLE);
        lua_rawgeti(L, item, 1);
        lua_rawgeti(L, item, 2);
        lua_rawgeti(L, item, 3);
        name = luaL_checkstring(L, -3);
        static const struct {
            const char* op;
            WPE_AnimCompare compare;
        } ops[] = {{">", WPE_ANIM_GREATER},     {"<", WPE_ANIM_LESS},   {">=", WPE_ANIM_GREATER_EQUAL},
                   {"<=", WPE_ANIM_LESS_EQUAL}, {"==", WPE_ANIM_EQUAL}, {"~=", WPE_ANIM_NOT_EQUAL}};
        const char* op = luaL_checkstring(L, -2);
        bool found = false;
        for (size_t i = 0; i < sizeof ops / sizeof ops[0] && !found; ++i) {
            if (strcmp(ops[i].op, op) == 0) {
                c.compare = ops[i].compare;
                found = true;
            }
        }
        if (!found) luaL_errorL(L, "wpe.set_anim_states: unknown comparison '%s' (> < >= <= == ~=)", op);
        if (lua_isboolean(L, -1)) {
            c.value = lua_toboolean(L, -1) ? 1.0f : 0.0f;
        } else {
            const double value = luaL_checknumber(L, -1);
            if (!isfinite(value)) luaL_errorL(L, "wpe.set_anim_states: a condition's value must be finite");
            c.value = (float)value;
        }
    }
    c.param = WPE_ANIM_ANY;
    for (uint32_t p = 0; p < param_count; ++p)
        if (strcmp(params[p].name, name) == 0) c.param = p;
    if (c.param == WPE_ANIM_ANY)
        luaL_errorL(L, "wpe.set_anim_states: a condition names '%s', not a parameter", name);
    lua_settop(L, item);
    return c;
}

static uint32_t wpe__anim_state_index(lua_State* L, const WPE_AnimState* states, uint32_t count,
                                      const char* name, bool any_allowed) {
    if (any_allowed && strcmp(name, "any") == 0) return WPE_ANIM_ANY;
    for (uint32_t i = 0; i < count; ++i)
        if (strcmp(states[i].name, name) == 0) return i;
    luaL_errorL(L, "wpe.set_anim_states: no state called '%s'", name);
    return 0;
}

/* wpe.set_anim_states(entity, {params, states, start, transitions, buffer, listener}) */
static int wpe__api_set_anim_states(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "set_anim_states");
    const WPE_Entity root = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const WPE_Entity target = wpe__find_below(host->ecs, root, WPE_COMP_ANIMATOR);
    const WPE_Animator* animator =
        target ? wpe_ecs_get_component(host->ecs, target, WPE_COMP_ANIMATOR) : NULL;
    if (!animator || !animator->model)
        luaL_errorL(L, "wpe.set_anim_states: entity 0x%08x has no animated model at or below it", root);
    const WPE_Model* model = animator->model;
    /* Scratch arrays live in userdata, so an error part-way leaves nothing behind. */
    WPE_AnimParam* params = lua_newuserdata(L, WPE_ANIM_MAX_PARAMS * sizeof *params);
    WPE_AnimState* states = lua_newuserdata(L, WPE__ANIM_MAX_STATES * sizeof *states);
    WPE_AnimTransition* transitions = lua_newuserdata(L, WPE__ANIM_MAX_TRANSITIONS * sizeof *transitions);
    WPE_AnimCondition* conditions = lua_newuserdata(L, WPE__ANIM_MAX_CONDITIONS * sizeof *conditions);
    WPE_AnimEvent* events = lua_newuserdata(L, WPE__ANIM_MAX_EVENTS * sizeof *events);
    uint32_t param_count = 0, state_count = 0, transition_count = 0, condition_count = 0, event_count = 0;

    /* params = {name = default number | default bool | "trigger"} */
    lua_getfield(L, 2, "params");
    if (!lua_isnil(L, -1)) {
        luaL_checktype(L, -1, LUA_TTABLE);
        const int table = lua_gettop(L);
        param_count = wpe__sorted_keys(L, table, WPE_ANIM_MAX_PARAMS, "parameters");
        for (uint32_t i = 0; i < param_count; ++i) {
            lua_rawgeti(L, -1, (int)i + 1);
            WPE_AnimParam* p = &params[i];
            *p = (WPE_AnimParam){0};
            wpe__anim_name(L, p->name, lua_tostring(L, -1), "parameter");
            lua_gettable(L, table);
            if (lua_isboolean(L, -1)) {
                p->type = WPE_ANIM_PARAM_BOOL;
                p->value = lua_toboolean(L, -1) ? 1.0f : 0.0f;
            } else if (lua_type(L, -1) == LUA_TSTRING && strcmp(lua_tostring(L, -1), "trigger") == 0) {
                p->type = WPE_ANIM_PARAM_TRIGGER;
            } else if (lua_type(L, -1) == LUA_TNUMBER && isfinite(lua_tonumber(L, -1))) {
                p->type = WPE_ANIM_PARAM_NUMBER;
                p->value = (float)lua_tonumber(L, -1);
            } else {
                luaL_errorL(L, "wpe.set_anim_states: parameter '%s' must be a number, a bool or \"trigger\"",
                            p->name);
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1); /* The keys. */
    }
    lua_pop(L, 1);

    /* states = {name = {clip, loop, speed, speed_param, events = {name = time | {times}}}} */
    lua_getfield(L, 2, "states");
    luaL_checktype(L, -1, LUA_TTABLE);
    const int state_table = lua_gettop(L);
    state_count = wpe__sorted_keys(L, state_table, WPE__ANIM_MAX_STATES, "states");
    if (state_count == 0) luaL_errorL(L, "wpe.set_anim_states: give at least one state");
    for (uint32_t i = 0; i < state_count; ++i) {
        lua_rawgeti(L, -1, (int)i + 1);
        WPE_AnimState* s = &states[i];
        *s = (WPE_AnimState){.speed = 1.0f, .speed_param = WPE_ANIM_ANY, .first_event = event_count};
        wpe__anim_name(L, s->name, lua_tostring(L, -1), "state");
        lua_gettable(L, state_table);
        luaL_checktype(L, -1, LUA_TTABLE);
        const int state = lua_gettop(L);
        lua_getfield(L, state, "clip");
        if (lua_type(L, -1) == LUA_TNUMBER) {
            const double index = lua_tonumber(L, -1);
            if (!(index >= 1.0 && index <= (double)model->animation_count && index == floor(index)))
                luaL_errorL(L, "wpe.set_anim_states: state '%s' plays animation %g, which isn't there",
                            s->name, index);
            s->animation = (uint32_t)index - 1;
        } else {
            const char* clip = luaL_checkstring(L, -1);
            s->animation = wpe_model_find_animation(model, clip);
            if (s->animation == WPE_MODEL_NONE)
                luaL_errorL(L, "wpe.set_anim_states: the model has no animation '%s' (state '%s')", clip,
                            s->name);
        }
        lua_pop(L, 1);
        s->loop = wpe__field_bool(L, state, "loop", false);
        s->speed = wpe__field_number(L, state, "speed", 1.0f);
        if (!isfinite(s->speed)) luaL_errorL(L, "wpe.set_anim_states: state '%s' has a bad speed", s->name);
        lua_getfield(L, state, "speed_param");
        if (!lua_isnil(L, -1)) {
            const char* name = luaL_checkstring(L, -1);
            for (uint32_t p = 0; p < param_count; ++p)
                if (strcmp(params[p].name, name) == 0) s->speed_param = p;
            if (s->speed_param == WPE_ANIM_ANY || params[s->speed_param].type != WPE_ANIM_PARAM_NUMBER)
                luaL_errorL(L, "wpe.set_anim_states: state '%s' speed_param '%s' is not a number parameter",
                            s->name, name);
        }
        lua_pop(L, 1);
        lua_getfield(L, state, "events");
        if (!lua_isnil(L, -1)) {
            luaL_checktype(L, -1, LUA_TTABLE);
            const int event_table = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, event_table)) {
                if (lua_type(L, -2) != LUA_TSTRING) luaL_errorL(L, "wpe.set_anim_states: events are named");
                const char* name = lua_tostring(L, -2);
                /* One time, or a list of them (footsteps). */
                const bool list = lua_type(L, -1) == LUA_TTABLE;
                const int times = list ? (int)lua_objlen(L, -1) : 1;
                for (int k = 1; k <= times; ++k) {
                    if (list) lua_rawgeti(L, -1, k);
                    const double time = luaL_checknumber(L, -1);
                    if (list) lua_pop(L, 1);
                    if (!(time >= 0.0) || !isfinite(time))
                        luaL_errorL(L, "wpe.set_anim_states: event '%s' needs a time of 0 or more", name);
                    if (event_count >= WPE__ANIM_MAX_EVENTS)
                        luaL_errorL(L, "wpe.set_anim_states: more than %u events", WPE__ANIM_MAX_EVENTS);
                    events[event_count] = (WPE_AnimEvent){.time = (float)time};
                    wpe__anim_name(L, events[event_count].name, name, "event");
                    ++event_count;
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        s->event_count = event_count - s->first_event;
        lua_pop(L, 1); /* The state's table. */
    }
    lua_pop(L, 2); /* The keys and the states. */

    uint32_t start = 0;
    lua_getfield(L, 2, "start");
    if (!lua_isnil(L, -1))
        start = wpe__anim_state_index(L, states, state_count, luaL_checkstring(L, -1), false);
    lua_pop(L, 1);

    /* transitions = {{from, to, when = {...}, fade, exit, window = {start, end}, restart}, ...} in priority
     * order */
    lua_getfield(L, 2, "transitions");
    if (!lua_isnil(L, -1)) {
        luaL_checktype(L, -1, LUA_TTABLE);
        const int list = lua_gettop(L);
        const int count = (int)lua_objlen(L, list);
        if (count > (int)WPE__ANIM_MAX_TRANSITIONS)
            luaL_errorL(L, "wpe.set_anim_states: more than %u transitions", WPE__ANIM_MAX_TRANSITIONS);
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, list, i);
            luaL_checktype(L, -1, LUA_TTABLE);
            const int tt = lua_gettop(L);
            WPE_AnimTransition* t = &transitions[transition_count++];
            *t = (WPE_AnimTransition){.exit = -1.0f, .window_end = 1.0f, .first_condition = condition_count};
            lua_getfield(L, tt, "from");
            t->from = wpe__anim_state_index(L, states, state_count, luaL_checkstring(L, -1), true);
            lua_getfield(L, tt, "to");
            t->to = wpe__anim_state_index(L, states, state_count, luaL_checkstring(L, -1), false);
            lua_pop(L, 2);
            t->fade = wpe__field_number(L, tt, "fade", 0.15f);
            t->exit = wpe__field_number(L, tt, "exit", -1.0f);
            t->restart = wpe__field_bool(L, tt, "restart", false);
            if (!(t->fade >= 0.0f && t->fade <= 60.0f) || !isfinite(t->exit))
                luaL_errorL(L, "wpe.set_anim_states: transition %d has a bad fade or exit", i);
            lua_getfield(L, tt, "window");
            if (!lua_isnil(L, -1)) {
                luaL_checktype(L, -1, LUA_TTABLE);
                lua_rawgeti(L, -1, 1);
                lua_rawgeti(L, -2, 2);
                t->window_start = (float)luaL_checknumber(L, -2);
                t->window_end = (float)luaL_checknumber(L, -1);
                if (!(t->window_start <= t->window_end) || !isfinite(t->window_start) ||
                    !isfinite(t->window_end))
                    luaL_errorL(L, "wpe.set_anim_states: transition %d's window must be {start, end}", i);
                lua_pop(L, 2);
            }
            lua_pop(L, 1);
            lua_getfield(L, tt, "when");
            if (!lua_isnil(L, -1)) {
                luaL_checktype(L, -1, LUA_TTABLE);
                const int when = lua_gettop(L);
                const int n = (int)lua_objlen(L, when);
                for (int k = 1; k <= n; ++k) {
                    if (condition_count >= WPE__ANIM_MAX_CONDITIONS)
                        luaL_errorL(L, "wpe.set_anim_states: more than %u conditions",
                                    WPE__ANIM_MAX_CONDITIONS);
                    lua_rawgeti(L, when, k);
                    conditions[condition_count++] = wpe__anim_condition(L, params, param_count);
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);
            t->condition_count = condition_count - t->first_condition;
            lua_pop(L, 1); /* The transition. */
        }
    }
    lua_pop(L, 1);

    const float buffer = wpe__field_number(L, 2, "buffer", 0.2f);
    if (!(buffer >= 0.0f && buffer <= 10.0f))
        luaL_errorL(L, "wpe.set_anim_states: buffer must be 0..10 seconds");
    WPE_Entity listener = host->current_entity;
    lua_getfield(L, 2, "listener");
    if (!lua_isnil(L, -1)) listener = wpe__check_entity(L, lua_gettop(L));
    lua_pop(L, 1);

    /* Everything is checked: no errors are raised while the graph is held. */
    WPE_AnimGraph* graph = NULL;
    const WPE_Result made = wpe_anim_graph_create(&(WPE_AnimGraphDesc){.params = params,
                                                                       .param_count = param_count,
                                                                       .states = states,
                                                                       .state_count = state_count,
                                                                       .transitions = transitions,
                                                                       .transition_count = transition_count,
                                                                       .conditions = conditions,
                                                                       .condition_count = condition_count,
                                                                       .events = events,
                                                                       .event_count = event_count,
                                                                       .start = start,
                                                                       .trigger_buffer = buffer},
                                                  &graph);
    WPE_Result result = made;
    if (result == WPE_RESULT_OK && wpe_ecs_has_component(host->ecs, target, WPE_COMP_ANIM_STATES))
        result = wpe_ecs_remove_component(host->ecs, target, WPE_COMP_ANIM_STATES);
    if (result == WPE_RESULT_OK)
        result = wpe_ecs_add_component(host->ecs, target, WPE_COMP_ANIM_STATES,
                                       &(WPE_AnimStates){.graph = graph, .listener = listener}, NULL);
    wpe_anim_graph_destroy(graph); /* The component made its own copy. */
    wpe__raise_result(L, "set_anim_states", result);
    return 0;
}

static int wpe__api_remove_anim_states(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_anim_states");
    const WPE_Entity entity = wpe__find_below(host->ecs, wpe__check_entity(L, 1), WPE_COMP_ANIM_STATES);
    if (entity)
        wpe__raise_result(L, "remove_anim_states",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_ANIM_STATES));
    return 0;
}

/* wpe.anim_set(entity, name, number | bool) */
static int wpe__api_anim_set(lua_State* L) {
    WPE_AnimStates* st = wpe__check_anim(L, 1, "anim_set", NULL);
    const char* name = luaL_checkstring(L, 2);
    const double value = lua_isboolean(L, 3) ? (lua_toboolean(L, 3) ? 1.0 : 0.0) : luaL_checknumber(L, 3);
    if (!wpe_anim_states_set(st, name, (float)value))
        luaL_errorL(L, "wpe.anim_set: '%s' is not a number or bool parameter (or the value isn't finite)",
                    name);
    return 0;
}

static int wpe__api_anim_trigger(lua_State* L) {
    WPE_AnimStates* st = wpe__check_anim(L, 1, "anim_trigger", NULL);
    const char* name = luaL_checkstring(L, 2);
    if (!wpe_anim_states_trigger(st, name)) luaL_errorL(L, "wpe.anim_trigger: '%s' is not a trigger", name);
    return 0;
}

/* wpe.anim_get(entity, name) -> number (bools: true/false, triggers: whether set) */
static int wpe__api_anim_get(lua_State* L) {
    const WPE_AnimStates* st = wpe__check_anim(L, 1, "anim_get", NULL);
    const char* name = luaL_checkstring(L, 2);
    const uint32_t p = wpe_anim_graph_find_param(st->graph, name);
    if (p == WPE_ANIM_ANY) luaL_errorL(L, "wpe.anim_get: no parameter '%s'", name);
    switch (st->graph->params[p].type) {
    case WPE_ANIM_PARAM_BOOL:
        lua_pushboolean(L, st->values[p] != 0.0f);
        break;
    case WPE_ANIM_PARAM_TRIGGER:
        lua_pushboolean(L, st->values[p] > 0.0f);
        break;
    case WPE_ANIM_PARAM_NUMBER:
    default:
        lua_pushnumber(L, st->values[p]);
        break;
    }
    return 1;
}

/* wpe.anim_state(entity) -> state name (nil before its first update), seconds in it */
static int wpe__api_anim_state(lua_State* L) {
    const WPE_AnimStates* st = wpe__check_anim(L, 1, "anim_state", NULL);
    if (st->state >= st->graph->state_count) {
        lua_pushnil(L);
        lua_pushnumber(L, 0);
    } else {
        lua_pushstring(L, st->graph->states[st->state].name);
        lua_pushnumber(L, st->state_time);
    }
    return 2;
}

/* wpe.anim_play(entity, state, fade = 0.15) */
static int wpe__api_anim_play(lua_State* L) {
    WPE_Entity entity = WPE_ENTITY_NULL;
    wpe__check_anim(L, 1, "anim_play", &entity);
    const char* state = luaL_checkstring(L, 2);
    const double fade = luaL_optnumber(L, 3, 0.15);
    if (!(fade >= 0.0 && fade <= 60.0)) luaL_errorL(L, "wpe.anim_play: fade must be 0..60 seconds");
    if (!wpe_anim_states_enter(wpe__script_host_from(L)->ecs, entity, state, (float)fade))
        luaL_errorL(L, "wpe.anim_play: no state '%s'", state);
    return 0;
}

/* ---- Water ----------------------------------------------------------------------------------------- */

/* Changes (or adds) an entity's water; its waves go on from where they are. */
static int wpe__api_set_water(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Water* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_WATER);
    WPE_Water water = existing ? *existing : wpe_water_default();
    water.amplitude = wpe__field_number(L, 2, "amplitude", water.amplitude);
    water.wavelength = wpe__field_number(L, 2, "wavelength", water.wavelength);
    water.speed = wpe__field_number(L, 2, "speed", water.speed);
    water.shimmer = wpe__field_number(L, 2, "shimmer", water.shimmer);
    if (!(water.amplitude >= 0.0f && water.amplitude <= 1e3f)) luaL_errorL(L, "amplitude must be 0..1000");
    if (!(water.wavelength >= 0.01f && water.wavelength <= 1e4f))
        luaL_errorL(L, "wavelength must be 0.01..10000");
    if (!(fabsf(water.speed) <= 1e3f)) luaL_errorL(L, "speed must be -1000..1000");
    if (!(water.shimmer >= 0.0f && water.shimmer <= 1.0f)) luaL_errorL(L, "shimmer must be 0..1");
    WPE_Water* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_WATER); /* Re-fetch. */
    if (live) {
        *live = water;
        return 0;
    }
    wpe__check_unrestricted(L, "set_water");
    wpe__raise_result(L, "set_water", wpe_ecs_add_component(host->ecs, entity, WPE_COMP_WATER, &water, NULL));
    return 0;
}

static int wpe__api_get_water(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Water* found = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_WATER);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_Water w = *found; /* Copy before pushing. */
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"amplitude", w.amplitude},
                   {"wavelength", w.wavelength},
                   {"speed", w.speed},
                   {"shimmer", w.shimmer},
                   {"time", w.wpe__time}};
    lua_createtable(L, 0, (int)(sizeof numbers / sizeof numbers[0]));
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    return 1;
}

static int wpe__api_remove_water(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_water");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_WATER))
        wpe__raise_result(L, "remove_water", wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_WATER));
    return 0;
}

/* ---- Blob shadows ---------------------------------------------------------------------------------- */

/* Changes (or adds) an entity's blob shadow. */
static int wpe__api_set_blob_shadow(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_BlobShadow* existing = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_BLOB_SHADOW);
    WPE_BlobShadow blob = existing ? *existing : wpe_blob_shadow_default();
    blob.radius = wpe__field_number(L, 2, "radius", blob.radius);
    blob.opacity = wpe__field_number(L, 2, "opacity", blob.opacity);
    blob.reach = wpe__field_number(L, 2, "reach", blob.reach);
    blob.softness = wpe__field_number(L, 2, "softness", blob.softness);
    blob.shrink = wpe__field_number(L, 2, "shrink", blob.shrink);
    blob.offset = wpe__field_vec3(L, 2, "offset", blob.offset);
    if (!(blob.radius >= 0.0f && blob.radius <= 1e3f)) luaL_errorL(L, "radius must be 0..1000");
    if (!(blob.opacity >= 0.0f && blob.opacity <= 1.0f)) luaL_errorL(L, "opacity must be 0..1");
    if (!(blob.reach >= 0.01f && blob.reach <= 1e4f)) luaL_errorL(L, "reach must be 0.01..10000");
    if (!(blob.softness >= 0.0f && blob.softness <= 1.0f)) luaL_errorL(L, "softness must be 0..1");
    if (!(blob.shrink >= 0.0f && blob.shrink <= 1.0f)) luaL_errorL(L, "shrink must be 0..1");
    if (!(isfinite(blob.offset.x) && isfinite(blob.offset.y) && isfinite(blob.offset.z)))
        luaL_errorL(L, "offset must be finite");
    WPE_BlobShadow* live = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_BLOB_SHADOW); /* Re-fetch. */
    if (live) {
        *live = blob;
        return 0;
    }
    wpe__check_unrestricted(L, "set_blob_shadow");
    wpe__raise_result(L, "set_blob_shadow",
                      wpe_ecs_add_component(host->ecs, entity, WPE_COMP_BLOB_SHADOW, &blob, NULL));
    return 0;
}

static int wpe__api_get_blob_shadow(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_BlobShadow* found =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_BLOB_SHADOW);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_BlobShadow b = *found; /* Copy before pushing. */
    lua_createtable(L, 0, 6);
    const struct {
        const char* key;
        double value;
    } numbers[] = {{"radius", b.radius},
                   {"opacity", b.opacity},
                   {"reach", b.reach},
                   {"softness", b.softness},
                   {"shrink", b.shrink}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    wpe__push_vec3(L, b.offset);
    lua_setfield(L, -2, "offset");
    return 1;
}

static int wpe__api_remove_blob_shadow(lua_State* L) {
    WPE_ScriptHost* host = wpe__check_unrestricted(L, "remove_blob_shadow");
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_BLOB_SHADOW))
        wpe__raise_result(L, "remove_blob_shadow",
                          wpe_ecs_remove_component(host->ecs, entity, WPE_COMP_BLOB_SHADOW));
    return 0;
}

/* ---- Environment zones -------------------------------------------------------------------------------- */

/* A zone's strength, priority and blend distance (the rest is set in the editor or the scene file). */
static int wpe__api_set_env_zone(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_EnvZone* found = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_ENV_ZONE);
    if (!found) luaL_errorL(L, "wpe.set_env_zone: the entity has no environment zone");
    const float strength = wpe__field_ranged(L, 2, "set_env_zone", "strength", 0.0f, 1.0f, found->strength);
    const float blend = wpe__field_ranged(L, 2, "set_env_zone", "blend", 0.0f, 1e6f, found->blend);
    const float priority =
        wpe__field_ranged(L, 2, "set_env_zone", "priority", -1e6f, 1e6f, (float)found->priority);
    if (priority != floorf(priority)) luaL_errorL(L, "wpe.set_env_zone: priority must be a whole number");
    WPE_EnvZone* zone = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_ENV_ZONE); /* Re-fetch. */
    zone->strength = strength;
    zone->blend = blend;
    zone->priority = (int32_t)priority;
    return 0;
}

static WPE_Entity* wpe__zone_focus(lua_State* L, const char* function) {
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.env_zone_focus != NULL, function);
    return app->env_zone_focus(app->user_data);
}

/* Zones blend by this entity's position (nil: the camera's). */
static int wpe__api_set_env_zone_focus(lua_State* L) {
    WPE_Entity* focus = wpe__zone_focus(L, "set_env_zone_focus");
    *focus = lua_isnoneornil(L, 1) ? WPE_ENTITY_NULL : wpe__check_entity(L, 1);
    return 0;
}

/* Split screen: {{camera = entity, x, y, width, height}, ...} (fractions of the screen), nil or {}: one
 * camera. Every view is checked before any changes. */
static int wpe__api_set_views(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_ScriptApp* app = wpe__app(L, host->app.screen_views != NULL, "set_views");
    WPE_ScreenView views[WPE_MAX_SCREEN_VIEWS];
    uint32_t count = 0;
    if (!lua_isnoneornil(L, 1)) {
        luaL_checktype(L, 1, LUA_TTABLE);
        const int length = lua_objlen(L, 1);
        if (length > (int)WPE_MAX_SCREEN_VIEWS)
            luaL_errorL(L, "wpe.set_views: %d views; at most %u", length, WPE_MAX_SCREEN_VIEWS);
        for (int i = 1; i <= length; ++i) {
            lua_rawgeti(L, 1, i);
            if (!lua_istable(L, -1)) luaL_errorL(L, "wpe.set_views: view %d is not a table", i);
            const int view = lua_gettop(L);
            lua_getfield(L, view, "camera");
            const WPE_Entity camera = wpe__check_entity(L, -1);
            lua_pop(L, 1);
            if (!wpe_ecs_has_component(host->ecs, camera, WPE_COMP_CAMERA))
                luaL_errorL(L, "wpe.set_views: view %d's entity 0x%08x has no camera", i, camera);
            const float x = wpe__field_ranged(L, view, "set_views", "x", 0.0f, 1.0f, 0.0f);
            const float y = wpe__field_ranged(L, view, "set_views", "y", 0.0f, 1.0f, 0.0f);
            const float width = wpe__field_ranged(L, view, "set_views", "width", 0.0f, 1.0f, 1.0f);
            const float height = wpe__field_ranged(L, view, "set_views", "height", 0.0f, 1.0f, 1.0f);
            if (!(width > 0.0f && height > 0.0f) || x + width > 1.0001f || y + height > 1.0001f)
                luaL_errorL(L, "wpe.set_views: view %d must have a size and fit on the screen", i);
            views[count++] =
                (WPE_ScreenView){.camera = camera, .x = x, .y = y, .width = width, .height = height};
            lua_pop(L, 1);
        }
    }
    uint32_t* out_count = NULL;
    WPE_ScreenView* target = app->screen_views(app->user_data, &out_count);
    if (count > 0) memcpy(target, views, count * sizeof *views);
    *out_count = count;
    return 0;
}

/* The split-screen views, with each one's rectangle in pixels too (for drawing its HUD); {} when one camera
 * fills the screen. */
static int wpe__api_get_views(lua_State* L) {
    WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_ScriptApp* app =
        wpe__app(L, host->app.screen_views != NULL && host->app.screen_size != NULL, "get_views");
    uint32_t* count = NULL;
    const WPE_ScreenView* views = app->screen_views(app->user_data, &count);
    uint32_t width = 0, height = 0;
    app->screen_size(app->user_data, &width, &height);
    lua_createtable(L, (int)*count, 0);
    for (uint32_t i = 0; i < *count; ++i) {
        const WPE_Viewport pixels = wpe_screen_view_pixels(&views[i], width, height);
        lua_createtable(L, 0, 9);
        lua_pushnumber(L, (double)views[i].camera);
        lua_setfield(L, -2, "camera");
        lua_pushnumber(L, (double)views[i].x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, (double)views[i].y);
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, (double)views[i].width);
        lua_setfield(L, -2, "width");
        lua_pushnumber(L, (double)views[i].height);
        lua_setfield(L, -2, "height");
        lua_pushnumber(L, (double)pixels.x);
        lua_setfield(L, -2, "pixel_x");
        lua_pushnumber(L, (double)pixels.y);
        lua_setfield(L, -2, "pixel_y");
        lua_pushnumber(L, (double)pixels.width);
        lua_setfield(L, -2, "pixel_width");
        lua_pushnumber(L, (double)pixels.height);
        lua_setfield(L, -2, "pixel_height");
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

static int wpe__api_get_env_zone_focus(lua_State* L) {
    const WPE_Entity focus = *wpe__zone_focus(L, "get_env_zone_focus");
    if (focus == WPE_ENTITY_NULL) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, (double)focus);
    }
    return 1;
}

static int wpe__api_get_env_zone(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_EnvZone* found =
        wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, WPE_COMP_ENV_ZONE);
    if (!found) {
        lua_pushnil(L);
        return 1;
    }
    const WPE_EnvZone z = *found; /* Copy before pushing. */
    const struct {
        const char* key;
        double value;
    } numbers[] = {
        {"strength", z.strength}, {"blend", z.blend}, {"priority", z.priority}, {"weight", z.weight}};
    lua_createtable(L, 0, (int)(sizeof numbers / sizeof numbers[0]));
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        lua_pushnumber(L, numbers[i].value);
        lua_setfield(L, -2, numbers[i].key);
    }
    return 1;
}

/* ---- UI -------------------------------------------------------------------------------------------- */

/* The entity's UI component of `type`; raises when it has none. */
static void* wpe__check_ui_part(lua_State* L, WPE_Entity entity, WPE_ComponentType type, const char* what) {
    void* component = wpe_ecs_get_component(wpe__script_host_from(L)->ecs, entity, type);
    if (!component) luaL_errorL(L, "entity 0x%08x has no %s", entity, what);
    return component;
}

static WPE_Ui* wpe__check_ui(lua_State* L) {
    WPE_Ui* ui = wpe__script_host_from(L)->ui;
    if (!ui) luaL_errorL(L, "the UI is not enabled for this game");
    return ui;
}

static int wpe__api_get_text(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Text* text = wpe__check_ui_part(L, entity, WPE_COMP_TEXT, "Text");
    lua_pushstring(L, text->text ? text->text : "");
    return 1;
}

static int wpe__api_set_text(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const char* string = luaL_checkstring(L, 2);
    wpe__check_ui_part(L, entity, WPE_COMP_TEXT, "Text");
    wpe__raise_result(L, "set_text", wpe_ui_set_text(wpe__script_host_from(L)->ecs, entity, string));
    return 0;
}

static int wpe__api_set_text_color(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checkany(L, 2);
    const WPE_Color color = wpe__opt_color(L, 2);
    WPE_Text* text = wpe__check_ui_part(L, entity, WPE_COMP_TEXT, "Text");
    text->color = wpe_color_to_vec4(color);
    return 0;
}

/* wpe.set_text_style(entity, {shadow_color, shadow_offset, outline_color, outline_width}): missing fields
 * keep their values. */
static int wpe__api_set_text_style(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    WPE_Text style = *(const WPE_Text*)wpe__check_ui_part(L, entity, WPE_COMP_TEXT, "Text");
    lua_getfield(L, 2, "shadow_color");
    if (!lua_isnil(L, -1)) style.shadow_color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, 2, "shadow_offset");
    if (!lua_isnil(L, -1)) {
        const WPE_Vec3 offset = wpe__check_vec3(L, -1);
        if (!(fabsf(offset.x) <= 64.0f && fabsf(offset.y) <= 64.0f))
            luaL_errorL(L, "wpe.set_text_style: shadow_offset must be within -64..64 font pixels");
        style.shadow_offset = (WPE_Vec2){.x = offset.x, .y = offset.y};
    }
    lua_pop(L, 1);
    lua_getfield(L, 2, "outline_color");
    if (!lua_isnil(L, -1)) style.outline_color = wpe_color_to_vec4(wpe__opt_color(L, -1));
    lua_pop(L, 1);
    style.outline_width =
        wpe__field_count(L, 2, "outline_width", 0, WPE_TEXT_MAX_OUTLINE, style.outline_width);
    WPE_Text* text = wpe__check_ui_part(L, entity, WPE_COMP_TEXT, "Text"); /* Re-fetch. */
    text->shadow_color = style.shadow_color;
    text->shadow_offset = style.shadow_offset;
    text->outline_color = style.outline_color;
    text->outline_width = style.outline_width;
    return 0;
}

static int wpe__api_get_text_style(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Text text = *(const WPE_Text*)wpe__check_ui_part(L, entity, WPE_COMP_TEXT, "Text");
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, (double)wpe_color_from_vec4(text.shadow_color));
    lua_setfield(L, -2, "shadow_color");
    wpe__push_vec3(L, wpe_vec3(text.shadow_offset.x, text.shadow_offset.y, 0.0f));
    lua_setfield(L, -2, "shadow_offset");
    lua_pushnumber(L, (double)wpe_color_from_vec4(text.outline_color));
    lua_setfield(L, -2, "outline_color");
    lua_pushnumber(L, text.outline_width);
    lua_setfield(L, -2, "outline_width");
    return 1;
}

/* ---- Display --------------------------------------------------------------------------------------- */

static const char* const wpe__scalings[] = {"fit", "integer", "stretch"}; /* In WPE_WindowScaling order. */
static_assert(sizeof wpe__scalings / sizeof wpe__scalings[0] == WPE_WINDOW_SCALING_STRETCH + 1,
              "scaling names");

static const WPE_ScriptApp* wpe__display_app(lua_State* L, const char* function) {
    const WPE_ScriptApp* app = &wpe__script_host_from(L)->app;
    if (!app->get_display || !app->set_display) luaL_errorL(L, "wpe.%s: this game has no display", function);
    return app;
}

/* wpe.get_display() -> {fullscreen, scaling, scale, vsync, max_scale, window} */
static int wpe__api_get_display(lua_State* L) {
    const WPE_ScriptApp* app = wpe__display_app(L, "get_display");
    WPE_DisplaySettings d = {0};
    uint32_t max_scale = 1;
    const bool window = app->get_display(app->user_data, &d, &max_scale);
    lua_createtable(L, 0, 6);
    lua_pushboolean(L, d.fullscreen);
    lua_setfield(L, -2, "fullscreen");
    lua_pushstring(L, wpe__scalings[d.scaling <= WPE_WINDOW_SCALING_STRETCH ? d.scaling : 0]);
    lua_setfield(L, -2, "scaling");
    lua_pushnumber(L, d.scale);
    lua_setfield(L, -2, "scale");
    lua_pushboolean(L, d.vsync);
    lua_setfield(L, -2, "vsync");
    lua_pushnumber(L, max_scale);
    lua_setfield(L, -2, "max_scale");
    lua_pushboolean(L, window);
    lua_setfield(L, -2, "window");
    return 1;
}

/* wpe.set_display({fullscreen, scaling, scale, vsync}): fields left out keep their values. */
static int wpe__api_set_display(lua_State* L) {
    const WPE_ScriptApp* app = wpe__display_app(L, "set_display");
    luaL_checktype(L, 1, LUA_TTABLE);
    WPE_DisplaySettings d = {0};
    uint32_t max_scale = 1;
    (void)app->get_display(app->user_data, &d, &max_scale);
    d.fullscreen = wpe__field_bool(L, 1, "fullscreen", d.fullscreen);
    d.scaling = (WPE_WindowScaling)wpe__field_choice(L, 1, "scaling", wpe__scalings, 3, (uint32_t)d.scaling);
    d.scale = wpe__field_count(L, 1, "scale", 1, 16, d.scale);
    d.vsync = wpe__field_bool(L, 1, "vsync", d.vsync);
    (void)app->set_display(app->user_data, &d); /* Valid by now; window errors are logged. */
    return 0;
}

static int wpe__api_set_sprite_color(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    luaL_checkany(L, 2);
    const WPE_Color color = wpe__opt_color(L, 2);
    WPE_Sprite* sprite = wpe__check_ui_part(L, entity, WPE_COMP_SPRITE, "Sprite");
    sprite->color = wpe_color_to_vec4(color);
    return 0;
}

static int wpe__api_set_ui_visible(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const bool visible = luaL_checkboolean(L, 2);
    WPE_UiRect* element = wpe__check_ui_part(L, entity, WPE_COMP_UI, "UI rectangle");
    element->visible = visible;
    return 0;
}

static int wpe__api_is_ui_visible(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_UiRect* element = wpe__check_ui_part(L, entity, WPE_COMP_UI, "UI rectangle");
    lua_pushboolean(L, element->visible);
    return 1;
}

static int wpe__api_get_ui_offsets(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_UiRect element = *(const WPE_UiRect*)wpe__check_ui_part(L, entity, WPE_COMP_UI, "UI rectangle");
    lua_pushnumber(L, element.offset_min.x);
    lua_pushnumber(L, element.offset_min.y);
    lua_pushnumber(L, element.offset_max.x);
    lua_pushnumber(L, element.offset_max.y);
    return 4;
}

static int wpe__api_set_ui_offsets(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    float values[4];
    for (int i = 0; i < 4; ++i) {
        values[i] = (float)luaL_checknumber(L, 2 + i);
        if (!(fabsf(values[i]) <= 1e6f)) luaL_errorL(L, "argument #%d: offsets are -1e6..1e6 pixels", 2 + i);
    }
    WPE_UiRect* element = wpe__check_ui_part(L, entity, WPE_COMP_UI, "UI rectangle");
    element->offset_min = (WPE_Vec2){.x = values[0], .y = values[1]};
    element->offset_max = (WPE_Vec2){.x = values[2], .y = values[3]};
    return 0;
}

/* Sizes a sprite element to its image (times scale), centered where it is (wpe_ui_fit_image). */
static int wpe__api_ui_fit_image(lua_State* L) {
    WPE_Ui* ui = wpe__check_ui(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const double scale = luaL_optnumber(L, 2, 1.0);
    if (!(scale > 0.0 && scale <= 64.0)) luaL_errorL(L, "wpe.ui_fit_image: scale is a number from 0 to 64");
    wpe__check_ui_part(L, entity, WPE_COMP_UI, "UI rectangle");
    const WPE_ScriptApp* app = wpe__app(L, wpe__script_host_from(L)->app.screen_size != NULL, "ui_fit_image");
    uint32_t width = 0, height = 0;
    app->screen_size(app->user_data, &width, &height);
    const WPE_Result result = wpe_ui_fit_image(ui, entity, (float)scale, width, height);
    if (result == WPE_RESULT_ERROR_NOT_FOUND)
        luaL_errorL(L, "wpe.ui_fit_image: entity 0x%08x has no sprite image", entity);
    wpe__raise_result(L, "ui_fit_image", result);
    return 0;
}

/* The rectangle from the last layout (the frame before, during updates). */
static int wpe__api_ui_rect(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const WPE_Rect r = ((const WPE_UiRect*)wpe__check_ui_part(L, entity, WPE_COMP_UI, "UI rectangle"))->rect;
    lua_pushnumber(L, r.x);
    lua_pushnumber(L, r.y);
    lua_pushnumber(L, r.width);
    lua_pushnumber(L, r.height);
    return 4;
}

static int wpe__api_set_interactable(lua_State* L) {
    const WPE_Entity entity = wpe__check_entity(L, 1);
    const bool interactable = luaL_checkboolean(L, 2);
    WPE_Button* button = wpe__check_ui_part(L, entity, WPE_COMP_BUTTON, "Button");
    button->interactable = interactable;
    return 0;
}

static int wpe__api_ui_focus(lua_State* L) {
    WPE_Ui* ui = wpe__check_ui(L);
    const WPE_Entity entity = lua_isnoneornil(L, 1) ? WPE_ENTITY_NULL : wpe__check_entity(L, 1);
    lua_pushboolean(L, wpe_ui_focus(ui, entity));
    return 1;
}

static int wpe__api_ui_focused(lua_State* L) {
    const WPE_Entity focused = wpe_ui_focused(wpe__check_ui(L));
    if (focused == WPE_ENTITY_NULL) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, (double)focused);
    }
    return 1;
}

/* wpe.ui_value(entity, [value]): a toggle's on (boolean), a slider's value (number) or a text field's
 * text (string); setting it doesn't call on_change, which reports the player's changes. */
static int wpe__api_ui_value(lua_State* L) {
    const WPE_ScriptHost* host = wpe__script_host_from(L);
    const WPE_Entity entity = wpe__check_entity(L, 1);
    if (wpe_ecs_has_component(host->ecs, entity, WPE_COMP_TEXT_INPUT)) {
        if (!lua_isnoneornil(L, 2)) {
            const char* text = luaL_checkstring(L, 2);
            for (const char* c = text; *c; ++c) {
                if (*c < 32 || *c > 126)
                    luaL_errorL(L, "wpe.ui_value: text fields hold printable ASCII only");
            }
            wpe__raise_result(L, "ui_value", wpe_ui_set_input_text(host->ecs, entity, text));
        }
        lua_pushstring(L, wpe_ui_input_text(host->ecs, entity));
        return 1;
    }
    WPE_Toggle* toggle = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_TOGGLE);
    WPE_Slider* slider = wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SLIDER);
    if (!toggle && !slider)
        luaL_errorL(L, "wpe.ui_value: entity 0x%08x has no toggle, slider or text field", entity);
    if (toggle) {
        if (!lua_isnoneornil(L, 2)) toggle->on = luaL_checkboolean(L, 2);
        lua_pushboolean(L, toggle->on);
        return 1;
    }
    if (!lua_isnoneornil(L, 2)) {
        const float value = wpe_slider_constrain(slider, (float)luaL_checknumber(L, 2));
        slider =
            wpe_ecs_get_component(host->ecs, entity, WPE_COMP_SLIDER); /* After the check, which may raise. */
        slider->value = value;
    }
    lua_pushnumber(L, slider->value);
    return 1;
}

/* wpe.ui_edit(field | nil): starts editing a text field (focusing it), or stops editing with nil. */
static int wpe__api_ui_edit(lua_State* L) {
    WPE_Ui* ui = wpe__check_ui(L);
    const WPE_Entity entity = lua_isnoneornil(L, 1) ? WPE_ENTITY_NULL : wpe__check_entity(L, 1);
    lua_pushboolean(L, wpe_ui_edit(ui, entity));
    return 1;
}

static int wpe__api_ui_editing(lua_State* L) {
    const WPE_Entity editing = wpe_ui_editing(wpe__check_ui(L));
    if (editing == WPE_ENTITY_NULL) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, (double)editing);
    }
    return 1;
}

/* ---- Time ------------------------------------------------------------------------------------------ */

static int wpe__api_time(lua_State* L) {
    lua_pushnumber(L, wpe__script_host_from(L)->time);
    return 1;
}

static int wpe__api_frame(lua_State* L) {
    lua_pushnumber(L, (double)wpe__script_host_from(L)->frame);
    return 1;
}

/* ---- Registration ---------------------------------------------------------------------------------- */

static const luaL_Reg wpe__api[] = {
    {"log", wpe__api_log},
    {"spawn", wpe__api_spawn},
    {"destroy", wpe__api_destroy},
    {"is_alive", wpe__api_is_alive},
    {"get_name", wpe__api_get_name},
    {"set_name", wpe__api_set_name},
    {"find", wpe__api_find},
    {"find_all", wpe__api_find_all},
    {"get_parent", wpe__api_get_parent},
    {"set_parent", wpe__api_set_parent},
    {"get_sibling_index", wpe__api_get_sibling_index},
    {"set_sibling_index", wpe__api_set_sibling_index},
    {"children", wpe__api_children},
    {"instantiate", wpe__api_instantiate},
    {"attach_script", wpe__api_attach_script},
    {"get_position", wpe__api_get_position},
    {"set_position", wpe__api_set_position},
    {"get_rotation", wpe__api_get_rotation},
    {"set_rotation", wpe__api_set_rotation},
    {"rotate", wpe__api_rotate},
    {"get_scale", wpe__api_get_scale},
    {"set_scale", wpe__api_set_scale},
    {"get_world_position", wpe__api_get_world_position},
    {"forward", wpe__api_forward},
    {"look_at", wpe__api_look_at},
    {"set_light", wpe__api_set_light},
    {"get_light", wpe__api_get_light},
    {"remove_light", wpe__api_remove_light},
    {"set_visible", wpe__api_set_visible},
    {"set_unlit", wpe__api_set_unlit},
    {"set_reflection", wpe__api_set_reflection},
    {"set_snow", wpe__api_set_snow},
    {"set_bend", wpe__api_set_bend},
    {"set_dissolve", wpe__api_set_dissolve},
    {"get_dissolve", wpe__api_get_dissolve},
    {"set_coat", wpe__api_set_coat},
    {"get_coat", wpe__api_get_coat},
    {"set_hologram", wpe__api_set_hologram},
    {"get_hologram", wpe__api_get_hologram},
    {"set_depth_bias", wpe__api_set_depth_bias},
    {"set_glow", wpe__api_set_glow},
    {"set_post_layer", wpe__api_set_post_layer},
    {"set_shadows", wpe__api_set_shadows},
    {"set_overlay", wpe__api_set_overlay},
    {"set_transparency", wpe__api_set_transparency},
    {"set_clip_plane", wpe__api_set_clip_plane},
    {"set_clip_planes", wpe__api_set_clip_planes},
    {"set_uv_scroll", wpe__api_set_uv_scroll},
    {"get_uv_scroll", wpe__api_get_uv_scroll},
    {"set_uv_offset", wpe__api_set_uv_offset},
    {"get_uv_offset", wpe__api_get_uv_offset},
    {"set_anim_states", wpe__api_set_anim_states},
    {"remove_anim_states", wpe__api_remove_anim_states},
    {"anim_set", wpe__api_anim_set},
    {"anim_trigger", wpe__api_anim_trigger},
    {"anim_get", wpe__api_anim_get},
    {"anim_state", wpe__api_anim_state},
    {"anim_play", wpe__api_anim_play},
    {"set_water", wpe__api_set_water},
    {"get_water", wpe__api_get_water},
    {"set_env_zone", wpe__api_set_env_zone},
    {"get_env_zone", wpe__api_get_env_zone},
    {"set_env_zone_focus", wpe__api_set_env_zone_focus},
    {"get_env_zone_focus", wpe__api_get_env_zone_focus},
    {"set_views", wpe__api_set_views},
    {"get_views", wpe__api_get_views},
    {"remove_water", wpe__api_remove_water},
    {"set_blob_shadow", wpe__api_set_blob_shadow},
    {"get_blob_shadow", wpe__api_get_blob_shadow},
    {"remove_blob_shadow", wpe__api_remove_blob_shadow},
    {"play_animation", wpe__api_play_animation},
    {"stop_animation", wpe__api_stop_animation},
    {"animation_time", wpe__api_animation_time},
    {"get_animation", wpe__api_get_animation},
    {"animation_speed", wpe__api_animation_speed},
    {"play_layer", wpe__api_play_layer},
    {"stop_layer", wpe__api_stop_layer},
    {"get_layer", wpe__api_get_layer},
    {"add_rigidbody", wpe__api_add_rigidbody},
    {"add_collider", wpe__api_add_collider},
    {"set_collision_layer", wpe__api_set_collision_layer},
    {"get_collision_layer", wpe__api_get_collision_layer},
    {"remove_rigidbody", wpe__api_remove_rigidbody},
    {"remove_collider", wpe__api_remove_collider},
    {"apply_force", wpe__api_apply_force},
    {"apply_impulse", wpe__api_apply_impulse},
    {"get_rigidbody", wpe__api_get_rigidbody},
    {"set_velocity", wpe__api_set_velocity},
    {"get_velocity", wpe__api_get_velocity},
    {"raycast", wpe__api_raycast},
    {"shape_cast", wpe__api_shape_cast},
    {"overlap", wpe__api_overlap},
    {"add_character", wpe__api_add_character},
    {"remove_character", wpe__api_remove_character},
    {"move_character", wpe__api_move_character},
    {"get_character", wpe__api_get_character},
    {"character_fits", wpe__api_character_fits},
    {"resize_character", wpe__api_resize_character},
    {"after", wpe__api_after},
    {"every", wpe__api_every},
    {"cancel", wpe__api_cancel},
    {"tween", wpe__api_tween},
    {"tween_value", wpe__api_tween_value},
    {"cancel_tween", wpe__api_cancel_tween},
    {"stop_tweens", wpe__api_stop_tweens},
    {"is_tweening", wpe__api_is_tweening},
    {"get_script", wpe__api_get_script},
    {"send", wpe__api_send},
    {"broadcast", wpe__script_broadcast},
    {"save_data", wpe__api_save_data},
    {"load_data", wpe__api_load_data},
    {"delete_data", wpe__api_delete_data},
    {"list_data", wpe__api_list_data},
    {"open_data_folder", wpe__api_open_data_folder},
    {"set_gravity", wpe__api_set_gravity},
    {"get_gravity", wpe__api_get_gravity},
    {"play_sound", wpe__api_play_sound},
    {"stop_sound", wpe__api_stop_sound},
    {"set_sound_volume", wpe__api_set_sound_volume},
    {"set_sound_pitch", wpe__api_set_sound_pitch},
    {"add_audio_source", wpe__api_add_audio_source},
    {"remove_audio_source", wpe__api_remove_audio_source},
    {"set_audio_playing", wpe__api_set_audio_playing},
    {"is_audio_playing", wpe__api_is_audio_playing},
    {"play_music", wpe__api_play_music},
    {"stop_music", wpe__api_stop_music},
    {"music_position", wpe__api_music_position},
    {"music_length", wpe__api_music_length},
    {"seek_music", wpe__api_seek_music},
    {"set_ducking", wpe__api_set_ducking},
    {"get_ducking", wpe__api_get_ducking},
    {"set_volume", wpe__api_set_volume},
    {"set_lowpass", wpe__api_set_lowpass},
    {"get_lowpass", wpe__api_get_lowpass},
    {"get_volume", wpe__api_get_volume},
    {"action_down", wpe__api_action_down},
    {"action_pressed", wpe__api_action_pressed},
    {"action_released", wpe__api_action_released},
    {"action_value", wpe__api_action_value},
    {"key_down", wpe__api_key_down},
    {"key_pressed", wpe__api_key_pressed},
    {"key_released", wpe__api_key_released},
    {"mouse_down", wpe__api_mouse_down},
    {"mouse_pressed", wpe__api_mouse_pressed},
    {"mouse_released", wpe__api_mouse_released},
    {"mouse_position", wpe__api_mouse_position},
    {"mouse_delta", wpe__api_mouse_delta},
    {"mouse_wheel", wpe__api_mouse_wheel},
    {"set_mouse_captured", wpe__api_set_mouse_captured},
    {"is_mouse_captured", wpe__api_is_mouse_captured},
    {"gamepad_count", wpe__api_gamepad_count},
    {"gamepad_connected", wpe__api_gamepad_connected},
    {"gamepad_name", wpe__api_gamepad_name},
    {"gamepad_down", wpe__api_gamepad_down},
    {"gamepad_pressed", wpe__api_gamepad_pressed},
    {"gamepad_released", wpe__api_gamepad_released},
    {"gamepad_axis", wpe__api_gamepad_axis},
    {"rumble", wpe__api_rumble},
    {"profile_begin", wpe__api_profile_begin},
    {"profile_end", wpe__api_profile_end},
    {"show_profiler", wpe__api_show_profiler},
    {"set_interpolation", wpe__api_set_interpolation},
    {"get_interpolation", wpe__api_get_interpolation},
    {"skip_interpolation", wpe__api_skip_interpolation},
    {"get_profile", wpe__api_get_profile},
    {"input_actions", wpe__api_input_actions},
    {"get_bindings", wpe__api_get_bindings},
    {"set_bindings", wpe__api_set_bindings},
    {"reset_bindings", wpe__api_reset_bindings},
    {"listen_binding", wpe__api_listen_binding},
    {"heard_binding", wpe__api_heard_binding},
    {"stop_listening", wpe__api_stop_listening},
    {"is_listening", wpe__api_is_listening},
    {"input_device", wpe__api_input_device},
    {"set_keyboard_player", wpe__api_set_keyboard_player},
    {"get_keyboard_player", wpe__api_get_keyboard_player},
    {"action_prompt", wpe__api_action_prompt},
    {"binding_label", wpe__api_binding_label},
    {"load_scene", wpe__api_load_scene},
    {"quit", wpe__api_quit},
    {"set_camera", wpe__api_set_camera},
    {"get_camera", wpe__api_get_camera},
    {"get_scene", wpe__api_get_scene},
    {"screen_size", wpe__api_screen_size},
    {"capture_screen", wpe__api_capture_screen},
    {"world_to_screen", wpe__api_world_to_screen},
    {"get_postfx", wpe__api_get_postfx},
    {"set_postfx", wpe__api_set_postfx},
    {"add_postfx", wpe__api_add_postfx},
    {"remove_postfx", wpe__api_remove_postfx},
    {"postfx_room", wpe__api_postfx_room},
    {"set_time_scale", wpe__api_set_time_scale},
    {"get_time_scale", wpe__api_get_time_scale},
    {"slow_motion", wpe__api_slow_motion},
    {"hit_stop", wpe__api_hit_stop},
    {"real_delta", wpe__api_real_delta},
    {"shake", wpe__api_shake},
    {"stop_shake", wpe__api_stop_shake},
    {"is_shaking", wpe__api_is_shaking},
    {"set_texture_filter", wpe__api_set_texture_filter},
    {"get_texture_filter", wpe__api_get_texture_filter},
    {"set_vertex_snap", wpe__api_set_vertex_snap},
    {"get_vertex_snap", wpe__api_get_vertex_snap},
    {"set_fov", wpe__api_set_fov},
    {"get_fov", wpe__api_get_fov},
    {"set_fog", wpe__api_set_fog},
    {"get_fog", wpe__api_get_fog},
    {"set_ambient", wpe__api_set_ambient},
    {"get_ambient", wpe__api_get_ambient},
    {"set_sky", wpe__api_set_sky},
    {"get_sky", wpe__api_get_sky},
    {"set_wind", wpe__api_set_wind},
    {"get_wind", wpe__api_get_wind},
    {"set_height_fog", wpe__api_set_height_fog},
    {"get_height_fog", wpe__api_get_height_fog},
    {"set_color_grade", wpe__api_set_color_grade},
    {"get_color_grade", wpe__api_get_color_grade},
    {"set_affine_textures", wpe__api_set_affine_textures},
    {"get_affine_textures", wpe__api_get_affine_textures},
    {"color", wpe__api_color},
    {"draw_text", wpe__api_draw_text},
    {"draw_rect", wpe__api_draw_rect},
    {"draw_image", wpe__api_draw_image},
    {"image_size", wpe__api_image_size},
    {"text_size", wpe__api_text_size},
    {"set_billboard", wpe__api_set_billboard},
    {"get_billboard", wpe__api_get_billboard},
    {"remove_billboard", wpe__api_remove_billboard},
    {"set_particles", wpe__api_set_particles},
    {"get_particles", wpe__api_get_particles},
    {"emit_particles", wpe__api_emit_particles},
    {"play_particles", wpe__api_play_particles},
    {"stop_particles", wpe__api_stop_particles},
    {"particle_count", wpe__api_particle_count},
    {"remove_particles", wpe__api_remove_particles},
    {"set_trail", wpe__api_set_trail},
    {"get_trail", wpe__api_get_trail},
    {"clear_trail", wpe__api_clear_trail},
    {"remove_trail", wpe__api_remove_trail},
    {"set_marks", wpe__api_set_marks},
    {"get_marks", wpe__api_get_marks},
    {"clear_marks", wpe__api_clear_marks},
    {"remove_marks", wpe__api_remove_marks},
    {"set_lightning", wpe__api_set_lightning},
    {"get_lightning", wpe__api_get_lightning},
    {"strike_lightning", wpe__api_strike_lightning},
    {"remove_lightning", wpe__api_remove_lightning},
    {"set_flame", wpe__api_set_flame},
    {"get_flame", wpe__api_get_flame},
    {"remove_flame", wpe__api_remove_flame},
    {"set_bulge", wpe__api_set_bulge},
    {"get_bulge", wpe__api_get_bulge},
    {"remove_bulge", wpe__api_remove_bulge},
    {"get_bulge_lift", wpe__api_get_bulge_lift},
    {"set_rope", wpe__api_set_rope},
    {"get_rope", wpe__api_get_rope},
    {"reset_rope", wpe__api_reset_rope},
    {"remove_rope", wpe__api_remove_rope},
    {"set_cloth", wpe__api_set_cloth},
    {"get_cloth", wpe__api_get_cloth},
    {"reset_cloth", wpe__api_reset_cloth},
    {"remove_cloth", wpe__api_remove_cloth},
    {"set_spring_bone", wpe__api_set_spring_bone},
    {"get_spring_bone", wpe__api_get_spring_bone},
    {"reset_spring_bone", wpe__api_reset_spring_bone},
    {"remove_spring_bone", wpe__api_remove_spring_bone},
    {"set_afterimages", wpe__api_set_afterimages},
    {"get_afterimages", wpe__api_get_afterimages},
    {"leave_afterimage", wpe__api_leave_afterimage},
    {"clear_afterimages", wpe__api_clear_afterimages},
    {"remove_afterimages", wpe__api_remove_afterimages},
    {"set_slash", wpe__api_set_slash},
    {"get_slash", wpe__api_get_slash},
    {"play_slash", wpe__api_play_slash},
    {"remove_slash", wpe__api_remove_slash},
    {"get_text", wpe__api_get_text},
    {"set_text", wpe__api_set_text},
    {"set_text_color", wpe__api_set_text_color},
    {"set_text_style", wpe__api_set_text_style},
    {"get_text_style", wpe__api_get_text_style},
    {"get_display", wpe__api_get_display},
    {"set_display", wpe__api_set_display},
    {"set_sprite_color", wpe__api_set_sprite_color},
    {"set_ui_visible", wpe__api_set_ui_visible},
    {"is_ui_visible", wpe__api_is_ui_visible},
    {"get_ui_offsets", wpe__api_get_ui_offsets},
    {"set_ui_offsets", wpe__api_set_ui_offsets},
    {"ui_fit_image", wpe__api_ui_fit_image},
    {"ui_rect", wpe__api_ui_rect},
    {"set_interactable", wpe__api_set_interactable},
    {"ui_focus", wpe__api_ui_focus},
    {"ui_focused", wpe__api_ui_focused},
    {"ui_value", wpe__api_ui_value},
    {"ui_edit", wpe__api_ui_edit},
    {"ui_editing", wpe__api_ui_editing},
    {"time", wpe__api_time},
    {"frame", wpe__api_frame},
    {NULL, NULL},
};

void wpe__script_api_register(lua_State* L) {
    lua_newtable(L);
    luaL_register(L, NULL, wpe__api);
    wpe__script_net_register(L);
    wpe__script_nav_register(L);
    lua_pushnumber(L, WPE_LIGHT_DIRECTIONAL);
    lua_setfield(L, -2, "LIGHT_DIRECTIONAL");
    lua_pushnumber(L, WPE_POSTFX_MAX_EFFECTS);
    lua_setfield(L, -2, "MAX_POSTFX");
    lua_pushnumber(L, WPE_LIGHT_POINT);
    lua_setfield(L, -2, "LIGHT_POINT");
    lua_pushnumber(L, WPE_LIGHT_SPOT);
    lua_setfield(L, -2, "LIGHT_SPOT");
    static const struct {
        const char* name;
        int value;
    } constants[] = {
        {"BODY_STATIC", WPE_BODY_STATIC},
        {"BODY_KINEMATIC", WPE_BODY_KINEMATIC},
        {"BODY_DYNAMIC", WPE_BODY_DYNAMIC},
        {"COLLIDER_BOX", WPE_COLLIDER_BOX},
        {"COLLIDER_SPHERE", WPE_COLLIDER_SPHERE},
        {"COLLIDER_CAPSULE", WPE_COLLIDER_CAPSULE},
        {"COLLIDER_CONVEX", WPE_COLLIDER_CONVEX},
        {"COLLIDER_MESH", WPE_COLLIDER_MESH},
        {"BUS_MASTER", WPE_AUDIO_BUS_MASTER},
        {"BUS_EFFECTS", WPE_AUDIO_BUS_EFFECTS},
        {"BUS_MUSIC", WPE_AUDIO_BUS_MUSIC},
        {"BUS_VOICE", WPE_AUDIO_BUS_VOICE},
        {"BUS_UI", WPE_AUDIO_BUS_UI},
    };
    for (size_t i = 0; i < sizeof constants / sizeof constants[0]; ++i) {
        lua_pushnumber(L, constants[i].value);
        lua_setfield(L, -2, constants[i].name);
    }
    lua_setglobal(L, "wpe");

    lua_pushcfunction(L, wpe__api_log, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, wpe__script_require, "require");
    lua_setglobal(L, "require");
}
