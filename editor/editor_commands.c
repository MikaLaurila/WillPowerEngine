/*
 * The editor's JSON commands (reference: docs/editor.md). Each command writes exactly one JSON
 * value as its result (null when it has nothing to return), also when it fails, so replies stay
 * well-formed.
 */
#define WPE_LOG_MODULE "editor"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core/alloc.h"
#include "editor/editor_internal.h"
#include "graphics/color_grade.h"
#include "graphics/graphics.h"
#include "platform/platform.h"
#include "scene/scene.h"

typedef struct wpe__Call {
    WPE_Editor* editor;
    const WPE_JsonValue* args;
    WPE_JsonWriter* w;
    char error[512];
} wpe__Call;

WPE_PRINTF_LIKE(3, 4)
static WPE_Result wpe__fail(wpe__Call* call, WPE_Result result, const char* format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(call->error, sizeof call->error, format, args);
    va_end(args);
    return result;
}

/* Writes null and returns `result` (with the message, if the command did not set one). */
static WPE_Result wpe__null(wpe__Call* call, WPE_Result result) {
    wpe_json_write_null(call->w);
    if (result != WPE_RESULT_OK && !call->error[0])
        snprintf(call->error, sizeof call->error, "%s", wpe_result_to_string(result));
    return result;
}

static WPE_Ecs* wpe__ecs(const wpe__Call* call) {
    return wpe_engine_ecs(call->editor->engine);
}

/* Reads argument `key` as a live, non-helper entity. */
static WPE_Result wpe__entity_arg(wpe__Call* call, const char* key, WPE_Entity* out) {
    const WPE_JsonValue* v = wpe_json_get(call->args, key);
    const double id = wpe_json_number(v, -1.0);
    if (wpe_json_type(v) != WPE_JSON_NUMBER || id < 1.0 || id > (double)UINT32_MAX || id != floor(id))
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"%s\" must be an entity id", key);
    *out = (WPE_Entity)id;
    if (!wpe_ecs_is_alive(wpe__ecs(call), *out) || wpe_editor_is_helper(call->editor, *out))
        return wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND,
                         "entity %u does not exist (list_entities shows the ids)", *out);
    return WPE_RESULT_OK;
}

static const char* wpe__string_arg(const wpe__Call* call, const char* key) {
    return wpe_json_string(wpe_json_get(call->args, key));
}

/* ---- Queries ---------------------------------------------------------------------------------------- */

static const char* const wpe__component_keys[] = {
    "transform",    "mesh",       "camera",   "light",     "billboard", "particles",
    "animator",     "rigidbody",  "collider", "character", "nav_agent", "nav_obstacle",
    "audio_source", "ui",         "sprite",   "text",      "button",    "toggle",
    "slider",       "text_input", "env_zone", "script"};
static const WPE_ComponentType wpe__component_types[] = {
    WPE_COMP_TRANSFORM,        WPE_COMP_MESH,      WPE_COMP_CAMERA,    WPE_COMP_LIGHT,
    WPE_COMP_BILLBOARD,        WPE_COMP_PARTICLES, WPE_COMP_ANIMATOR,  WPE_COMP_PHYSICS_RIGIDBODY,
    WPE_COMP_PHYSICS_COLLIDER, WPE_COMP_CHARACTER, WPE_COMP_NAV_AGENT, WPE_COMP_NAV_OBSTACLE,
    WPE_COMP_AUDIO_SOURCE,     WPE_COMP_UI,        WPE_COMP_SPRITE,    WPE_COMP_TEXT,
    WPE_COMP_BUTTON,           WPE_COMP_TOGGLE,    WPE_COMP_SLIDER,    WPE_COMP_TEXT_INPUT,
    WPE_COMP_ENV_ZONE,         WPE_COMP_SCRIPT};
static_assert(sizeof wpe__component_keys / sizeof wpe__component_keys[0] ==
                  sizeof wpe__component_types / sizeof wpe__component_types[0],
              "one type per component key");

static WPE_Result wpe__cmd_list_entities(wpe__Call* call) {
    WPE_Ecs* ecs = wpe__ecs(call);
    wpe_json_write_array_begin(call->w, false);
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){0});
    while (wpe_ecs_iter_next(&it)) {
        if (wpe_editor_is_helper(call->editor, it.entity)) continue;
        wpe_json_write_object_begin(call->w);
        wpe_json_write_key(call->w, "id");
        wpe_json_write_integer(call->w, it.entity);
        const char* name = wpe_scene_get_name(ecs, it.entity);
        wpe_json_write_key(call->w, "name");
        if (name) {
            wpe_json_write_string(call->w, name);
        } else {
            wpe_json_write_null(call->w);
        }
        const WPE_Entity parent = wpe_scene_get_parent(ecs, it.entity);
        wpe_json_write_key(call->w, "parent");
        if (parent) {
            wpe_json_write_integer(call->w, parent);
        } else {
            wpe_json_write_null(call->w);
        }
        wpe_json_write_key(call->w, "components");
        wpe_json_write_array_begin(call->w, true);
        for (size_t i = 0; i < sizeof wpe__component_keys / sizeof wpe__component_keys[0]; ++i) {
            if (wpe_ecs_has_component(ecs, it.entity, wpe__component_types[i]))
                wpe_json_write_string(call->w, wpe__component_keys[i]);
        }
        wpe_json_write_array_end(call->w);
        const WPE_Entity root = wpe_prefab_root(ecs, it.entity);
        if (root != WPE_ENTITY_NULL) {
            /* Part of a prefab instance: which prefab, and the instance's root. */
            wpe_json_write_key(call->w, "prefab");
            wpe_json_write_object_begin(call->w);
            wpe_json_write_key(call->w, "path");
            wpe_json_write_string(call->w, wpe_prefab_path(ecs, it.entity));
            wpe_json_write_key(call->w, "root");
            wpe_json_write_integer(call->w, root);
            wpe_json_write_object_end(call->w);
        }
        wpe_json_write_object_end(call->w);
    }
    wpe_json_write_array_end(call->w);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_get_entity(wpe__Call* call) {
    WPE_Entity e = WPE_ENTITY_NULL;
    const WPE_Result result = wpe__entity_arg(call, "id", &e);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    return wpe_scene_save_entity(&context, e, call->w);
}

static WPE_Result wpe__cmd_get_environment(wpe__Call* call) {
    return wpe_scene_write_environment(wpe_engine_environment(call->editor->engine), call->w);
}

static WPE_Result wpe__cmd_project(wpe__Call* call) {
    return wpe_project_write(wpe_engine_project(call->editor->engine), call->w);
}

static void wpe__write_selected(WPE_JsonWriter* w, const WPE_Editor* editor);

static WPE_Result wpe__cmd_status(wpe__Call* call) {
    WPE_Editor* editor = call->editor;
    static const char* const modes[] = {"edit", "play", "paused"};
    WPE_JsonWriter* w = call->w;
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "project");
    wpe_json_write_string(w, editor->project_dir);
    wpe_json_write_key(w, "scene");
    wpe_json_write_string(w, editor->scene_path);
    wpe_json_write_key(w, "mode");
    wpe_json_write_string(w, modes[editor->mode]);
    wpe_json_write_key(w, "dirty");
    wpe_json_write_bool(w, editor->dirty);
    wpe_json_write_key(w, "selection");
    const WPE_Entity selection = wpe_editor_selection(editor);
    if (selection) {
        wpe_json_write_integer(w, selection);
    } else {
        wpe_json_write_null(w);
    }
    wpe_json_write_key(w, "selected");
    wpe__write_selected(w, editor);
    wpe_json_write_key(w, "entities");
    wpe_json_write_integer(w, (int64_t)wpe_ecs_entity_count(wpe__ecs(call)) - (editor->camera ? 1 : 0));
    wpe_json_write_key(w, "undo");
    wpe_json_write_integer(w, editor->undo_count);
    wpe_json_write_key(w, "redo");
    wpe_json_write_integer(w, editor->redo_count);
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}

static void wpe__write_number_field(WPE_JsonWriter* w, const char* key, double value) {
    wpe_json_write_key(w, key);
    wpe_json_write_double(w, value);
}

/* Installs or refreshes the project's Claude skill: {} -> {was: "missing"|"outdated"|"current", skill_id}. */
static WPE_Result wpe__cmd_update_skill(wpe__Call* call) {
    static const char* const states[] = {"missing", "current", "outdated"};
    const char* project = wpe_editor_project_dir(call->editor);
    const WPE_SkillStatus was = wpe_project_skill_status(project);
    const WPE_Result result = wpe_project_install_skill(project);
    if (result != WPE_RESULT_OK) return result; /* Logged. */
    WPE_JsonWriter* w = call->w;
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "was");
    wpe_json_write_string(w, states[was]);
    wpe_json_write_key(w, "skill_id");
    wpe_json_write_string(w, wpe_project_skill_id());
    wpe_json_write_key(w, "path");
    wpe_json_write_string(w, WPE_PROJECT_SKILL_DIR);
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}

/* The last frame's costs (as the Performance panel shows them) and memory use. */
static WPE_Result wpe__cmd_stats(wpe__Call* call) {
    WPE_Engine* engine = wpe_editor_engine(call->editor);
    const WPE_EngineStats s = wpe_engine_stats(engine);
    const WPE_ScriptStats scripts = wpe_script_host_stats(wpe_engine_scripts(engine));
    const WPE_PhysicsStats physics = wpe_physics_stats(wpe_engine_physics(engine));
    WPE_AllocStats memory;
    wpe_alloc_get_stats(&memory);
    WPE_JsonWriter* w = call->w;
    wpe_json_write_object_begin(w);
    wpe__write_number_field(w, "frame_ms", s.frame_ms);
    wpe__write_number_field(w, "simulate_ms", s.simulate_ms);
    wpe__write_number_field(w, "physics_ms", s.physics_ms);
    wpe__write_number_field(w, "render_ms", s.render_ms);
    wpe__write_number_field(w, "postfx_ms", s.postfx_ms);
    wpe__write_number_field(w, "overlay_ms", s.overlay_ms);
    wpe__write_number_field(w, "fixed_steps", s.fixed_steps);
    /* The editor's own camera isn't the scene's. */
    wpe__write_number_field(w, "entities", (double)s.entities - (call->editor->camera ? 1.0 : 0.0));
    wpe__write_number_field(w, "draws", s.scene.draws);
    wpe__write_number_field(w, "triangles", s.scene.triangles_submitted);
    wpe__write_number_field(w, "triangles_rasterized", s.scene.triangles_rasterized);
    wpe__write_number_field(w, "pixels_shaded", (double)s.scene.fragments_shaded);
    wpe__write_number_field(w, "memory_bytes", (double)memory.live_bytes);
    wpe__write_number_field(w, "memory_peak_bytes", (double)memory.peak_live_bytes);
    wpe__write_number_field(w, "allocations", (double)memory.live_allocations);
    wpe__write_number_field(w, "script_bytes", (double)scripts.memory);
    wpe__write_number_field(w, "physics_bytes", (double)physics.memory);
    wpe__write_number_field(w, "bodies", physics.bodies);
    wpe__write_number_field(w, "scripts", scripts.instances);
    wpe__write_number_field(w, "script_errors", (double)scripts.errors);
    /* Where the time goes: profiling starts with the first stats (or the Performance panel), so the list
     * fills from the frames after it. Stages that cost nothing are left out. */
    if (!wpe_engine_profiling(engine)) wpe_engine_set_profiling(engine, true);
    static const char* const kinds[] = {"system", "script", "section"};
    const WPE_ProfileEntry* entries = NULL;
    const uint32_t count = wpe_engine_profile(engine, &entries);
    wpe_json_write_key(w, "profile");
    wpe_json_write_array_begin(w, false);
    for (uint32_t i = 0; i < count; ++i) {
        const WPE_ProfileEntry* e = &entries[i];
        if (e->kind == WPE_PROFILE_SYSTEM && e->average_ms < 0.01 && e->peak_ms < 0.05) continue;
        wpe_json_write_object_begin(w);
        wpe_json_write_key(w, "name");
        wpe_json_write_string(w, e->name);
        wpe_json_write_key(w, "kind");
        wpe_json_write_string(w, kinds[e->kind <= WPE_PROFILE_SECTION ? e->kind : 0]);
        wpe__write_number_field(w, "ms", e->ms);
        wpe__write_number_field(w, "average_ms", e->average_ms);
        wpe__write_number_field(w, "peak_ms", e->peak_ms);
        wpe__write_number_field(w, "calls", e->calls);
        wpe_json_write_object_end(w);
    }
    wpe_json_write_array_end(w);
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}

typedef struct wpe__AssetList {
    WPE_JsonWriter* w;
    const char* prefix;
} wpe__AssetList;

static bool wpe__list_asset(const char* path, void* user_data) {
    const wpe__AssetList* list = user_data;
    if (strncmp(path, list->prefix, strlen(list->prefix)) == 0) wpe_json_write_string(list->w, path);
    return true;
}

static WPE_Result wpe__cmd_list_assets(wpe__Call* call) {
    const char* prefix = wpe__string_arg(call, "prefix");
    wpe__AssetList list = {.w = call->w, .prefix = prefix ? prefix : ""};
    wpe_json_write_array_begin(call->w, false);
    const WPE_Result result = wpe_vfs_list(wpe_engine_vfs(call->editor->engine), wpe__list_asset, &list);
    wpe_json_write_array_end(call->w);
    return result;
}

/* ---- Files (the script editor) ----------------------------------------------------------------------------
 */

static bool wpe__ends_with(const char* text, const char* suffix) {
    const size_t a = strlen(text), b = strlen(suffix);
    return a >= b && strcmp(text + a - b, suffix) == 0;
}

/* Text assets read_file returns. */
static bool wpe__is_text_asset(const char* path) {
    static const char* const suffixes[] = {".luau", ".json", ".scene", ".prefab", ".prim", ".md", ".txt"};
    for (size_t i = 0; i < sizeof suffixes / sizeof suffixes[0]; ++i)
        if (wpe__ends_with(path, suffixes[i])) return true;
    return false;
}

static WPE_Result wpe__cmd_read_file(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    if (!path || !wpe_vfs_path_is_valid(path) || !wpe__is_text_asset(path))
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                   "\"path\" must be the asset path of a text file (.luau, .json, .scene, "
                                   ".prefab, .prim, .md, .txt)"));
    void* data = NULL;
    size_t size = 0;
    const WPE_Result result = wpe_vfs_read_all(wpe_engine_vfs(call->editor->engine), path, &data, &size);
    if (result != WPE_RESULT_OK) {
        wpe_free(data);
        return wpe__null(call, wpe__fail(call, result, "cannot read '%s'", path));
    }
    if (memchr(data, '\0', size)) {
        wpe_free(data);
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_PARSE, "'%s' is not text", path));
    }
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "text");
    char* text = wpe_alloc(size + 1);
    if (text) {
        memcpy(text, data, size);
        text[size] = '\0';
        wpe_json_write_string(call->w, text);
    } else {
        wpe_json_write_null(call->w);
    }
    wpe_json_write_object_end(call->w);
    wpe_free(text);
    wpe_free(data);
    return text ? WPE_RESULT_OK : WPE_RESULT_ERROR_OUT_OF_MEMORY;
}

static WPE_Result wpe__write_script(wpe__Call* call, const char* path, const char* text);

/* Scripts are written into the project directory (scenes and prefabs have their own commands). Saving a
 * script with hot reload on reloads it right away. */
static WPE_Result wpe__cmd_write_file(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    const char* text = wpe__string_arg(call, "text");
    if (!path || !wpe_vfs_path_is_valid(path) || !wpe__ends_with(path, ".luau"))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"path\" must be the asset path of a script (.luau)"));
    if (!text) return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"text\" is required"));
    return wpe__null(call, wpe__write_script(call, path, text));
}

/* ---- New scripts ------------------------------------------------------------------------------------------
 */

const wpe__ScriptTemplate wpe__editor_script_templates[WPE__EDITOR_SCRIPT_TEMPLATES] = {
    {"behavior", "An entity's behavior: properties, on_start and on_update"},
    {"physics", "Collision and trigger callbacks"},
    {"ui", "A button's on_click, on_focus and on_blur, and a toggle's or slider's on_change"},
    {"module", "Shared functions for require()"},
};

/* The templates' text: "$Class" is the script's class name, "$module" its module name, "$path" the require
 * path. */
static const char* const wpe__template_texts[] = {
    /* behavior */
    "-- $Class: what this script does.\n"
    "local $Class = {}\n"
    "-- Declared properties: every entity using the script gets them, and the inspector shows them.\n"
    "$Class.properties = {\n"
    "\tspeed = 1,\n"
    "}\n"
    "\n"
    "-- Once, before the first on_update. self.entity is the entity the script is on.\n"
    "function $Class:on_start()\n"
    "end\n"
    "\n"
    "-- Every frame; dt is the frame's time in seconds.\n"
    "function $Class:on_update(dt: number)\n"
    "end\n"
    "\n"
    "-- More callbacks: on_fixed_update(dt), on_destroy(), on_reload(), on_collision_enter(other),\n"
    "-- on_trigger_enter(other), on_click(), on_change(value), on_focus(), on_blur(),\n"
    "-- on_animation_state(state), on_animation_event(name). See docs/scripting.md.\n"
    "\n"
    "return $Class\n",
    /* physics */
    "-- $Class: reacts to touching other bodies and to trigger volumes. The entity needs a collider\n"
    "-- (a trigger collider for the trigger callbacks).\n"
    "local $Class = {}\n"
    "$Class.properties = {}\n"
    "\n"
    "function $Class:on_collision_enter(other: number)\n"
    "end\n"
    "\n"
    "function $Class:on_collision_exit(other: number)\n"
    "end\n"
    "\n"
    "function $Class:on_trigger_enter(other: number)\n"
    "end\n"
    "\n"
    "function $Class:on_trigger_exit(other: number)\n"
    "end\n"
    "\n"
    "return $Class\n",
    /* ui */
    "-- $Class: a UI element's behavior. Clicks come from a button on the entity; a toggle or a slider\n"
    "-- also reports the player's changes (on_change, before on_click).\n"
    "local $Class = {}\n"
    "$Class.properties = {}\n"
    "\n"
    "function $Class:on_click()\n"
    "end\n"
    "\n"
    "function $Class:on_change(value)\n"
    "end\n"
    "\n"
    "-- The button got the focus (the mouse, navigation or wpe.ui_focus), and lost it.\n"
    "function $Class:on_focus()\n"
    "end\n"
    "\n"
    "function $Class:on_blur()\n"
    "end\n"
    "\n"
    "return $Class\n",
    /* module */
    "-- $module: functions shared between scripts. Load it with\n"
    "--   local $module = require(\"$path\")\n"
    "-- A module runs once; every require returns the same table.\n"
    "local $module = {}\n"
    "\n"
    "function $module.example(value: number): number\n"
    "\treturn value\n"
    "end\n"
    "\n"
    "return $module\n",
};
static_assert(sizeof wpe__template_texts / sizeof wpe__template_texts[0] == WPE__EDITOR_SCRIPT_TEMPLATES,
              "one text per script template");

/* A Luau name from the file's base name: other characters become "_", and a leading digit gets one;
 * `pascal` makes "enemy_spawner" "EnemySpawner". */
static void wpe__script_name(const char* path, bool pascal, char* out, size_t size) {
    const char* base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char* dot = strrchr(base, '.');
    const size_t length = dot ? (size_t)(dot - base) : strlen(base);
    size_t n = 0;
    bool upper = true;
    for (size_t i = 0; i < length && n + 2 < size; ++i) {
        char c = base[i];
        const bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (pascal) {
            if (!word) {
                upper = true;
                continue;
            }
            if (upper && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            upper = false;
        } else if (!word) {
            c = '_';
        }
        if (n == 0 && c >= '0' && c <= '9') out[n++] = '_';
        out[n++] = c;
    }
    if (n == 0) {
        snprintf(out, size, "%s", pascal ? "Script" : "module");
        return;
    }
    out[n] = '\0';
}

/* {path, template = "behavior"} -> {path}: a new script from a template (refused when the file exists),
 * opened in the Script panel. */
static WPE_Result wpe__cmd_new_script(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    const char* name = wpe__string_arg(call, "template");
    if (!path || !wpe_vfs_path_is_valid(path) || !wpe__ends_with(path, ".luau") || strlen(path) <= 5)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"path\" must be the asset path of a script (.luau)"));
    size_t index = 0;
    const size_t template_count = WPE__EDITOR_SCRIPT_TEMPLATES;
    if (name) {
        while (index < template_count && strcmp(wpe__editor_script_templates[index].name, name) != 0)
            ++index;
        if (index == template_count)
            return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                             "unknown template '%s' (behavior, physics, ui, module)", name));
    }
    if (wpe_vfs_exists(wpe_engine_vfs(call->editor->engine), path))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "'%s' already exists", path));
    char class_name[64], module_name[64], require_path[WPE_VFS_PATH_MAX];
    wpe__script_name(path, true, class_name, sizeof class_name);
    wpe__script_name(path, false, module_name, sizeof module_name);
    snprintf(require_path, sizeof require_path, "%.*s", (int)(strlen(path) - 5), path);
    /* Fills in the names. */
    const char* source = wpe__template_texts[index];
    size_t capacity = strlen(source) * 2 + 256, n = 0;
    char* text = wpe_alloc(capacity);
    if (!text) return wpe__null(call, WPE_RESULT_ERROR_OUT_OF_MEMORY);
    static const char* const keys[] = {"$Class", "$module", "$path"};
    const char* values[] = {class_name, module_name, require_path};
    for (const char* at = source; *at;) {
        const char* value = NULL;
        size_t key_length = 0;
        for (size_t k = 0; k < sizeof keys / sizeof keys[0] && !value; ++k) {
            key_length = strlen(keys[k]);
            if (strncmp(at, keys[k], key_length) == 0) value = values[k];
        }
        const size_t add = value ? strlen(value) : 1;
        if (n + add + 1 > capacity) {
            capacity = (n + add + 1) * 2;
            char* grown = wpe_realloc(text, capacity);
            if (!grown) {
                wpe_free(text);
                return wpe__null(call, WPE_RESULT_ERROR_OUT_OF_MEMORY);
            }
            text = grown;
        }
        memcpy(text + n, value ? value : at, add);
        n += add;
        at += value ? key_length : 1;
    }
    text[n] = '\0';
    const WPE_Result result = wpe__write_script(call, path, text);
    wpe_free(text);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    snprintf(call->editor->open_script, sizeof call->editor->open_script, "%s", path);
    call->editor->open_script_line = 0;
    call->editor->open_script_column = 0;
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "path");
    wpe_json_write_string(call->w, path);
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

/* A neutral color grading LUT (graphics/color_grade.h) to grade in an image editor. */
static WPE_Result wpe__cmd_neutral_lut(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    const double size = wpe_json_number(wpe_json_get(call->args, "size"), 32.0);
    if (!path || !wpe_vfs_path_is_valid(path) || !wpe__ends_with(path, ".png"))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"path\" must be the asset path of a .png image"));
    if (!(size >= 2.0 && size <= WPE_COLOR_LUT_MAX_SOURCE) || size != floor(size))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"size\" must be 2..%u",
                                         WPE_COLOR_LUT_MAX_SOURCE));
    if (wpe_vfs_exists(wpe_engine_vfs(call->editor->engine), path))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "'%s' already exists", path));
    char os_path[2048], folder[2048];
    if (snprintf(os_path, sizeof os_path, "%s/%s", call->editor->project_dir, path) >= (int)sizeof os_path)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "the path is too long"));
    memcpy(folder, os_path, sizeof folder);
    char* slash = strrchr(folder, '/');
    if (slash) *slash = '\0';
    const uint32_t n = (uint32_t)size;
    uint32_t* pixels = wpe_alloc((size_t)n * n * n * sizeof *pixels);
    if (!pixels) return wpe__null(call, WPE_RESULT_ERROR_OUT_OF_MEMORY);
    (void)wpe_color_lut_neutral_pixels(n, pixels); /* The size was checked. */
    WPE_Result result = wpe_directory_create(folder);
    if (result == WPE_RESULT_OK) result = wpe_image_save_png(os_path, n * n, n, pixels);
    wpe_free(pixels);
    if (result != WPE_RESULT_OK) return wpe__null(call, wpe__fail(call, result, "cannot write '%s'", path));
    wpe_log_info("saved %s", path);
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "path");
    wpe_json_write_string(call->w, path);
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

/* Writes a script into the project directory (creating its folder); with hot reload on, it is reloaded. */
static WPE_Result wpe__write_script(wpe__Call* call, const char* path, const char* text) {
    char os_path[2048], folder[2048];
    if (snprintf(os_path, sizeof os_path, "%s/%s", call->editor->project_dir, path) >= (int)sizeof os_path)
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "the path is too long");
    memcpy(folder, os_path, sizeof folder);
    char* slash = strrchr(folder, '/');
    if (slash) *slash = '\0';
    WPE_Result result = wpe_directory_create(folder);
    WPE_File* file = NULL;
    if (result == WPE_RESULT_OK) result = wpe_file_open(os_path, true, &file);
    if (result == WPE_RESULT_OK) {
        result = wpe_file_write(file, text, strlen(text));
        const WPE_Result closed = wpe_file_close(file);
        if (result == WPE_RESULT_OK) result = closed;
    }
    if (result != WPE_RESULT_OK) return wpe__fail(call, result, "cannot write '%s'", path);
    wpe_log_info("saved %s", path);
    if (call->editor->view.hot_reload) {
        /* Reloaded now, whatever the file clock says (a quick save can keep the same timestamp). A module
         * (require) isn't a loaded script: the change check drops and reloads the modules. */
        WPE_ScriptHost* scripts = wpe_engine_scripts(call->editor->engine);
        if (wpe_script_host_reload(scripts, path) == WPE_RESULT_ERROR_NOT_FOUND)
            wpe_script_host_reload_changed(scripts);
    }
    return WPE_RESULT_OK;
}

/* ---- Asset files: references, delete, duplicate, rename -------------------------------------------------
 */

/* The project file behind an asset path; false when the path is invalid or too long. */
static bool wpe__os_path(const wpe__Call* call, const char* path, char* out, size_t size) {
    return path && wpe_vfs_path_is_valid(path) &&
           snprintf(out, size, "%s/%s", call->editor->project_dir, path) < (int)size;
}

static bool wpe__file_exists(const char* os_path) {
    int64_t time = 0;
    return wpe_file_modified_time(os_path, &time) == WPE_RESULT_OK;
}

/* The quoted forms other files name an asset by: "path" and 'path', plus a module's require path (without
 * ".luau"). Fills `out` (4 entries of 2 * WPE_VFS_PATH_MAX); returns how many. */
static uint32_t wpe__asset_names(const char* path, char out[4][2 * WPE_VFS_PATH_MAX]) {
    uint32_t n = 0;
    const size_t length = strlen(path);
    const bool module = wpe__ends_with(path, ".luau");
    for (int stem = 0; stem <= (module ? 1 : 0); ++stem)
        for (int quote = 0; quote < 2; ++quote) {
            const char q = quote ? '\'' : '"';
            snprintf(out[n++], sizeof out[0], "%c%.*s%c", q, (int)(stem ? length - 5 : length), path, q);
        }
    return n;
}

/* Replaces every `from` in `text` with `to`; returns the new text (owned) or NULL when there was none (or
 * memory ran out: *out_failed). */
static char* wpe__replace_all(const char* text, const char* from, const char* to, bool* out_failed) {
    const size_t from_length = strlen(from), to_length = strlen(to);
    size_t count = 0;
    for (const char* at = strstr(text, from); at; at = strstr(at + from_length, from))
        ++count;
    if (count == 0) return NULL;
    const size_t length = strlen(text) - count * from_length + count * to_length;
    char* out = wpe_alloc(length + 1);
    if (!out) {
        *out_failed = true;
        return NULL;
    }
    char* w = out;
    const char* r = text;
    for (const char* at = strstr(r, from); at; at = strstr(r, from)) {
        memcpy(w, r, (size_t)(at - r));
        w += at - r;
        memcpy(w, to, to_length + 1); /* With its terminator: whatever follows overwrites it. */
        w += to_length;
        r = at + from_length;
    }
    memcpy(w, r, strlen(r) + 1);
    return out;
}

/* `text` with the asset's names changed from `from` to `to` (owned), or NULL when it names none of them. */
static char* wpe__rename_in(const char* text, const char* from, const char* to, bool* out_failed) {
    char names_from[4][2 * WPE_VFS_PATH_MAX], names_to[4][2 * WPE_VFS_PATH_MAX];
    const uint32_t n = wpe__asset_names(from, names_from);
    wpe__asset_names(to, names_to);
    char* result = NULL;
    for (uint32_t i = 0; i < n && !*out_failed; ++i) {
        char* next = wpe__replace_all(result ? result : text, names_from[i], names_to[i], out_failed);
        if (next) {
            wpe_free(result);
            result = next;
        }
    }
    return result;
}

/* Files that can name other assets. */
static bool wpe__may_reference(const char* path) {
    return wpe__ends_with(path, ".scene") || wpe__ends_with(path, ".prefab") ||
           wpe__ends_with(path, ".luau") || wpe__ends_with(path, ".json");
}

typedef struct wpe__References {
    const wpe__Call* call;
    const char* path;
    char names[4][2 * WPE_VFS_PATH_MAX];
    uint32_t name_count;
    char** found; /* Asset paths (owned). */
    uint32_t count;
    bool failed;
} wpe__References;

static bool wpe__find_reference(const char* path, void* user_data) {
    wpe__References* refs = user_data;
    if (strcmp(path, refs->path) == 0 || !wpe__may_reference(path)) return true;
    void* data = NULL;
    size_t size = 0;
    if (wpe_vfs_read_all(wpe_engine_vfs(refs->call->editor->engine), path, &data, &size) != WPE_RESULT_OK) {
        wpe_free(data);
        return true;
    }
    char* text = wpe_alloc(size + 1);
    bool named = false;
    if (text) {
        memcpy(text, data, size);
        text[size] = '\0';
        for (uint32_t i = 0; i < refs->name_count && !named; ++i)
            named = strstr(text, refs->names[i]) != NULL;
    }
    wpe_free(text);
    wpe_free(data);
    if (!named) return true;
    char** found = wpe_realloc(refs->found, (refs->count + 1) * sizeof *found);
    const size_t length = strlen(path);
    char* copy = wpe_alloc(length + 1);
    if (!found || !copy) {
        if (found) refs->found = found;
        wpe_free(copy);
        refs->failed = true;
        return false;
    }
    memcpy(copy, path, length + 1);
    refs->found = found;
    refs->found[refs->count++] = copy;
    return true;
}

/* The project's text assets that name `path` (scenes, prefabs, scripts, JSON). */
static WPE_Result wpe__references(const wpe__Call* call, const char* path, wpe__References* out) {
    *out = (wpe__References){.call = call, .path = path};
    out->name_count = wpe__asset_names(path, out->names);
    const WPE_Result result = wpe_vfs_list(wpe_engine_vfs(call->editor->engine), wpe__find_reference, out);
    return out->failed ? WPE_RESULT_ERROR_OUT_OF_MEMORY : result;
}

static void wpe__references_free(wpe__References* refs) {
    for (uint32_t i = 0; i < refs->count; ++i)
        wpe_free(refs->found[i]);
    wpe_free(refs->found);
    refs->found = NULL;
    refs->count = 0;
}

static void wpe__write_paths(wpe__Call* call, const wpe__References* refs) {
    wpe_json_write_array_begin(call->w, false);
    for (uint32_t i = 0; i < refs->count; ++i)
        wpe_json_write_string(call->w, refs->found[i]);
    wpe_json_write_array_end(call->w);
}

/* An asset path of a file in the project directory (`os_path` gets the file). */
static WPE_Result wpe__project_file_arg(wpe__Call* call, const char* key, char* os_path, size_t size) {
    const char* path = wpe__string_arg(call, key);
    if (!wpe__os_path(call, path, os_path, size))
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"%s\" must be an asset path", key);
    if (!wpe__file_exists(os_path))
        return wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND, "'%s' is not a file in the project", path);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__edit_mode_only(wpe__Call* call) {
    if (call->editor->mode == WPE_EDITOR_EDIT) return WPE_RESULT_OK;
    return wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE, "stop play mode first");
}

static WPE_Result wpe__cmd_asset_references(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    if (!path || !wpe_vfs_path_is_valid(path))
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"path\" must be an asset path"));
    wpe__References refs;
    const WPE_Result result = wpe__references(call, path, &refs);
    if (result == WPE_RESULT_OK) {
        wpe__write_paths(call, &refs);
    } else {
        wpe_json_write_null(call->w);
    }
    wpe__references_free(&refs);
    return result;
}

static WPE_Result wpe__cmd_delete_asset(wpe__Call* call) {
    char os_path[2048];
    WPE_Result result = wpe__edit_mode_only(call);
    if (result == WPE_RESULT_OK) result = wpe__project_file_arg(call, "path", os_path, sizeof os_path);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const char* path = wpe__string_arg(call, "path");
    if (strcmp(path, "project.json") == 0)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "the project file can't be deleted"));
    if (strcmp(path, call->editor->scene_path) == 0)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                                         "'%s' is the open scene: open another one first", path));
    result = wpe_path_remove(os_path);
    if (result != WPE_RESULT_OK) return wpe__null(call, wpe__fail(call, result, "cannot delete '%s'", path));
    wpe_log_info("deleted %s", path);
    return wpe__null(call, WPE_RESULT_OK);
}

/* Copies a project file (creating the target's folder). */
static WPE_Result wpe__copy_file(const char* from, const char* to) {
    void* data = NULL;
    size_t size = 0;
    WPE_Result result = wpe_file_read_all(from, &data, &size);
    char folder[2048];
    snprintf(folder, sizeof folder, "%s", to);
    char* slash = strrchr(folder, '/');
    if (slash) *slash = '\0';
    if (result == WPE_RESULT_OK) result = wpe_directory_create(folder);
    WPE_File* file = NULL;
    if (result == WPE_RESULT_OK) result = wpe_file_open(to, true, &file);
    if (result == WPE_RESULT_OK) {
        result = wpe_file_write(file, data, size);
        const WPE_Result closed = wpe_file_close(file);
        if (result == WPE_RESULT_OK) result = closed;
    }
    wpe_free(data);
    return result;
}

/* {path, to?} -> {path}: a copy; without "to", "name_copy.ext" (then _copy2, ...). */
static WPE_Result wpe__cmd_duplicate_asset(wpe__Call* call) {
    char os_path[2048], os_to[2048], to[WPE_VFS_PATH_MAX];
    WPE_Result result = wpe__project_file_arg(call, "path", os_path, sizeof os_path);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const char* path = wpe__string_arg(call, "path");
    const char* wanted = wpe__string_arg(call, "to");
    if (wanted) {
        snprintf(to, sizeof to, "%s", wanted);
    } else {
        const char* slash = strrchr(path, '/');
        const char* dot = strrchr(path, '.');
        const size_t stem = dot && (!slash || dot > slash) ? (size_t)(dot - path) : strlen(path);
        for (int i = 1; i < 100; ++i) {
            char suffix[16] = "_copy";
            if (i > 1) snprintf(suffix, sizeof suffix, "_copy%d", i);
            snprintf(to, sizeof to, "%.*s%s%s", (int)stem, path, suffix, path + stem);
            if (!wpe__os_path(call, to, os_to, sizeof os_to) || !wpe__file_exists(os_to)) break;
        }
    }
    if (!wpe__os_path(call, to, os_to, sizeof os_to))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"to\" must be an asset path"));
    if (wpe__file_exists(os_to))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "'%s' already exists", to));
    result = wpe__copy_file(os_path, os_to);
    if (result != WPE_RESULT_OK) return wpe__null(call, wpe__fail(call, result, "cannot copy '%s'", path));
    wpe_log_info("copied %s to %s", path, to);
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "path");
    wpe_json_write_string(call->w, to);
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

/* Renames the asset in a scene snapshot (the open scene, undo and redo steps); false when out of memory. */
static bool wpe__rename_in_snapshot(wpe__Snapshot* snapshot, const char* from, const char* to,
                                    bool* changed) {
    if (!snapshot->text) return true;
    bool failed = false;
    char* text = wpe__rename_in(snapshot->text, from, to, &failed);
    if (text) {
        wpe_free(snapshot->text);
        snapshot->text = text;
        snapshot->size = strlen(text);
        *changed = true;
    }
    return !failed;
}

/* {path, to, update_references = true} -> {updated: [paths]}: renames (moves) a project file. With
 * update_references, the files naming it (scenes, prefabs, scripts' strings and requires, project.json) and
 * the open scene with its undo steps are changed to the new name. */
static WPE_Result wpe__cmd_rename_asset(wpe__Call* call) {
    WPE_Editor* editor = call->editor;
    char os_path[2048], os_to[2048];
    WPE_Result result = wpe__edit_mode_only(call);
    if (result == WPE_RESULT_OK) result = wpe__project_file_arg(call, "path", os_path, sizeof os_path);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const char* path = wpe__string_arg(call, "path");
    const char* to = wpe__string_arg(call, "to");
    const bool update = wpe_json_bool(wpe_json_get(call->args, "update_references"), true);
    if (!wpe__os_path(call, to, os_to, sizeof os_to))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"to\" must be an asset path"));
    const char* ext_from = strrchr(path, '.');
    const char* ext_to = strrchr(to, '.');
    if (strcmp(path, "project.json") == 0 || !ext_from || !ext_to || strcmp(ext_from, ext_to) != 0)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "keep the file's extension (%s); the project file keeps its name",
                                         ext_from ? ext_from : "none"));
    if (wpe__file_exists(os_to))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "'%s' already exists", to));
    wpe__References refs = {0};
    if (update) {
        result = wpe__references(call, path, &refs);
        if (result != WPE_RESULT_OK) {
            wpe__references_free(&refs);
            return wpe__null(call, result);
        }
    }
    char folder[2048];
    snprintf(folder, sizeof folder, "%s", os_to);
    char* slash = strrchr(folder, '/');
    if (slash) *slash = '\0';
    result = wpe_directory_create(folder);
    if (result == WPE_RESULT_OK) result = wpe_path_rename(os_path, os_to);
    if (result != WPE_RESULT_OK) {
        wpe__references_free(&refs);
        return wpe__null(call, wpe__fail(call, result, "cannot rename '%s'", path));
    }
    wpe_log_info("renamed %s to %s", path, to);
    if (strcmp(editor->scene_path, path) == 0)
        snprintf(editor->scene_path, sizeof editor->scene_path, "%s", to);
    /* The files naming it (a failure is logged and the rest go on). */
    bool failed = false;
    for (uint32_t i = 0; i < refs.count; ++i) {
        bool file_failed = false;
        char os_ref[2048];
        void* data = NULL;
        size_t size = 0;
        const bool read = wpe__os_path(call, refs.found[i], os_ref, sizeof os_ref) &&
                          wpe_file_read_all(os_ref, &data, &size) == WPE_RESULT_OK;
        char* text = read ? wpe_alloc(size + 1) : NULL;
        if (text) {
            memcpy(text, data, size);
            text[size] = '\0';
            char* renamed = wpe__rename_in(text, path, to, &file_failed);
            WPE_File* file = NULL;
            if (renamed && wpe_file_open(os_ref, true, &file) == WPE_RESULT_OK) {
                const WPE_Result written = wpe_file_write(file, renamed, strlen(renamed));
                if (wpe_file_close(file) != WPE_RESULT_OK || written != WPE_RESULT_OK) file_failed = true;
            } else if (renamed) {
                file_failed = true;
            }
            wpe_free(renamed);
        } else {
            file_failed = true;
        }
        wpe_free(text);
        wpe_free(data);
        if (file_failed) wpe_log_error("cannot update the name in '%s'", refs.found[i]);
        failed |= file_failed;
    }
    /* The open scene and its undo steps, so they keep pointing at the file (unsaved changes stay unsaved). */
    if (update) {
        wpe__Snapshot current = {0};
        bool changed = false;
        bool ok = wpe__editor_snapshot(editor, &current) == WPE_RESULT_OK &&
                  wpe__rename_in_snapshot(&current, path, to, &changed);
        if (ok && changed) {
            const bool dirty = editor->dirty;
            ok = wpe__editor_restore(editor, &current, "rename") == WPE_RESULT_OK;
            editor->dirty = dirty;
        }
        wpe_free(current.text);
        bool unused = false;
        for (uint32_t i = 0; ok && i < editor->undo_count; ++i)
            ok = wpe__rename_in_snapshot(&editor->undo[i], path, to, &unused);
        for (uint32_t i = 0; ok && i < editor->redo_count; ++i)
            ok = wpe__rename_in_snapshot(&editor->redo[i], path, to, &unused);
        if (!ok) {
            wpe_log_error("cannot update the open scene to the new name of '%s'", path);
            failed = true;
        }
    }
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "updated");
    wpe__write_paths(call, &refs);
    wpe_json_write_object_end(call->w);
    wpe__references_free(&refs);
    return failed ? wpe__fail(call, WPE_RESULT_ERROR_IO,
                              "renamed, but some references were not updated (see the log)")
                  : WPE_RESULT_OK;
}

/* Shows a script in the script panel (the UI opens it on its next frame). */
static WPE_Result wpe__cmd_open_script(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    const double line = wpe_json_number(wpe_json_get(call->args, "line"), 0.0);
    const double column = wpe_json_number(wpe_json_get(call->args, "column"), 0.0);
    if (!path || !wpe_vfs_path_is_valid(path) || !wpe__ends_with(path, ".luau") ||
        !wpe_vfs_exists(wpe_engine_vfs(call->editor->engine), path))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"path\" must be the asset path of an existing script (.luau)"));
    if (!(line >= 0.0 && line <= (double)UINT32_MAX) || line != floor(line) ||
        !(column >= 0.0 && column <= (double)UINT32_MAX) || column != floor(column))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"line\" and \"column\" must be whole numbers from 1"));
    snprintf(call->editor->open_script, sizeof call->editor->open_script, "%s", path);
    call->editor->open_script_line = (uint32_t)line;
    call->editor->open_script_column = (uint32_t)column;
    return wpe__null(call, WPE_RESULT_OK);
}

/* {text} -> {ok, line, message}: whether Luau compiles, without running it. */
static WPE_Result wpe__cmd_reload_assets(wpe__Call* call) {
    uint32_t reloaded = 0;
    const WPE_Result result = wpe__editor_reload_assets(call->editor, &reloaded);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "reloaded");
    wpe_json_write_integer(call->w, reloaded);
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_check_script(wpe__Call* call) {
    const char* text = wpe__string_arg(call, "text");
    if (!text) return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"text\" is required"));
    uint32_t line = 0;
    char message[512];
    const bool ok = wpe_script_check_syntax(text, strlen(text), &line, message, sizeof message);
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "ok");
    wpe_json_write_bool(call->w, ok);
    if (!ok) {
        wpe_json_write_key(call->w, "line");
        wpe_json_write_integer(call->w, line);
        wpe_json_write_key(call->w, "message");
        wpe_json_write_string(call->w, message);
    }
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

/* ---- Edits ------------------------------------------------------------------------------------------ */

static WPE_Result wpe__cmd_create_entity(wpe__Call* call) {
    const WPE_JsonValue* description = wpe_json_get(call->args, "entity");
    if (!description)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"entity\" (a scene entity object) is required"));
    WPE_Result result = wpe__editor_begin_change(call->editor);
    WPE_Entity e = WPE_ENTITY_NULL;
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    if (result == WPE_RESULT_OK) result = wpe_scene_create_entity(&context, description, &e);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    wpe__editor_select_only(call->editor, e);
    wpe_json_write_integer(call->w, e);
    return WPE_RESULT_OK;
}

/* "ids": a non-empty array of distinct entity ids, into *out (owned; free with wpe_free). */
static WPE_Result wpe__ids_arg(wpe__Call* call, WPE_Entity** out, uint32_t* out_count) {
    *out = NULL;
    *out_count = 0;
    const WPE_JsonValue* ids = wpe_json_get(call->args, "ids");
    const uint32_t count = wpe_json_count(ids);
    if (wpe_json_type(ids) != WPE_JSON_ARRAY || count == 0)
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"ids\" must be an array of entity ids");
    WPE_Entity* entities = wpe_alloc(count * sizeof *entities);
    if (!entities) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const WPE_JsonValue* v = wpe_json_at(ids, i);
        const double id = wpe_json_number(v, -1.0);
        const WPE_Entity e = (WPE_Entity)(id >= 1.0 && id <= (double)UINT32_MAX ? id : 0.0);
        if (wpe_json_type(v) != WPE_JSON_NUMBER || id < 1.0 || id > (double)UINT32_MAX || id != floor(id) ||
            !wpe_ecs_is_alive(wpe__ecs(call), e) || wpe_editor_is_helper(call->editor, e)) {
            wpe_free(entities);
            return wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND,
                             "\"ids\"[%u] is not an entity (list_entities shows the ids)", i);
        }
        bool repeated = false;
        for (uint32_t j = 0; j < kept && !repeated; ++j)
            repeated = entities[j] == e;
        if (!repeated) entities[kept++] = e;
    }
    *out = entities;
    *out_count = kept;
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_duplicate_entity(wpe__Call* call) {
    if (wpe_json_get(call->args, "ids")) {
        /* Several at once: one undo step, the copies selected; a child of another listed one comes along
         * with it rather than being copied twice. */
        WPE_Entity* sources = NULL;
        uint32_t count = 0;
        WPE_Result result = wpe__ids_arg(call, &sources, &count);
        if (result == WPE_RESULT_OK) count = wpe__editor_topmost(call->editor, sources, count);
        if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
        if (result != WPE_RESULT_OK) {
            wpe_free(sources);
            return wpe__null(call, result);
        }
        const WPE_SceneContext context = wpe__editor_context(call->editor);
        for (uint32_t i = 0; i < count && result == WPE_RESULT_OK; ++i)
            result = wpe_scene_duplicate(&context, sources[i], &sources[i]); /* Each replaced by its copy. */
        if (result != WPE_RESULT_OK) {
            wpe_free(sources);
            (void)wpe__editor_abort_change(call->editor, true);
            return wpe__null(call, result);
        }
        wpe__editor_select_clear(call->editor);
        wpe_json_write_array_begin(call->w, true);
        for (uint32_t i = 0; i < count; ++i) {
            (void)wpe__editor_select_add(call->editor, sources[i]);
            wpe_json_write_integer(call->w, sources[i]);
        }
        wpe_json_write_array_end(call->w);
        wpe_free(sources);
        return WPE_RESULT_OK;
    }
    WPE_Entity source = WPE_ENTITY_NULL;
    WPE_Result result = wpe__entity_arg(call, "id", &source);
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    /* With its children: the subtree as a save and load would bring it back (wpe_scene_duplicate). */
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    WPE_Entity e = WPE_ENTITY_NULL;
    if (result == WPE_RESULT_OK) result = wpe_scene_duplicate(&context, source, &e);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    wpe__editor_select_only(call->editor, e);
    wpe_json_write_integer(call->w, e);
    return WPE_RESULT_OK;
}
static WPE_Result wpe__cmd_delete_entity(wpe__Call* call) {
    if (wpe_json_get(call->args, "ids")) {
        WPE_Entity* entities = NULL;
        uint32_t count = 0;
        WPE_Result result = wpe__ids_arg(call, &entities, &count);
        /* A child of another listed one goes with it (its id would be dead by its turn). */
        if (result == WPE_RESULT_OK) count = wpe__editor_topmost(call->editor, entities, count);
        if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
        for (uint32_t i = 0; i < count && result == WPE_RESULT_OK; ++i)
            result = wpe_scene_destroy_recursive(wpe__ecs(call), entities[i]);
        wpe_free(entities);
        return wpe__null(call, result);
    }
    WPE_Entity e = WPE_ENTITY_NULL;
    WPE_Result result = wpe__entity_arg(call, "id", &e);
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result == WPE_RESULT_OK) result = wpe_scene_destroy_recursive(wpe__ecs(call), e);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_set_component(wpe__Call* call) {
    WPE_Entity e = WPE_ENTITY_NULL;
    WPE_Result result = wpe__entity_arg(call, "id", &e);
    const char* component = wpe__string_arg(call, "component");
    const WPE_JsonValue* value = wpe_json_get(call->args, "value");
    if (result == WPE_RESULT_OK && (!component || !value))
        result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"component\" and \"value\" are required");
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    if (result == WPE_RESULT_OK) result = wpe_scene_set_component(&context, e, component, value);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    return wpe_scene_save_entity(&context, e, call->w); /* The entity as it is now. */
}

static WPE_Result wpe__cmd_remove_component(wpe__Call* call) {
    WPE_Entity e = WPE_ENTITY_NULL;
    WPE_Result result = wpe__entity_arg(call, "id", &e);
    const char* component = wpe__string_arg(call, "component");
    if (result == WPE_RESULT_OK && !component)
        result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"component\" is required");
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    if (result == WPE_RESULT_OK) result = wpe_scene_remove_component(&context, e, component);
    return wpe__null(call, result);
}

static void wpe__write_script_value(WPE_JsonWriter* w, const WPE_ScriptValue* value) {
    switch (value->type) {
    case WPE_SCRIPT_VALUE_NUMBER:
        wpe_json_write_double(w, value->number);
        break;
    case WPE_SCRIPT_VALUE_BOOL:
        wpe_json_write_bool(w, value->boolean);
        break;
    case WPE_SCRIPT_VALUE_STRING:
        wpe_json_write_string(w, value->string);
        break;
    case WPE_SCRIPT_VALUE_VECTOR:
        wpe_json_write_array_begin(w, true);
        for (int i = 0; i < 3; ++i)
            wpe_json_write_number(w, value->vector.v[i]);
        wpe_json_write_array_end(w);
        break;
    case WPE_SCRIPT_VALUE_NIL:
        wpe_json_write_null(w);
        break;
    }
}

typedef struct wpe__PropertyList {
    WPE_JsonWriter* w;
    char declared[64][64]; /* Names already listed, so set properties appear once. */
    uint32_t declared_count;
} wpe__PropertyList;

static void wpe__list_declared(const char* name, const WPE_ScriptValue* value,
                               const WPE_ScriptValue* fallback, void* user_data) {
    wpe__PropertyList* list = user_data;
    if (list->declared_count < 64) snprintf(list->declared[list->declared_count++], 64, "%s", name);
    wpe_json_write_object_begin(list->w);
    wpe_json_write_key(list->w, "name");
    wpe_json_write_string(list->w, name);
    wpe_json_write_key(list->w, "value");
    wpe__write_script_value(list->w, value);
    wpe_json_write_key(list->w, "default");
    wpe__write_script_value(list->w, fallback);
    wpe_json_write_object_end(list->w);
}

static void wpe__list_set(const char* name, const WPE_ScriptValue* value, void* user_data) {
    wpe__PropertyList* list = user_data;
    for (uint32_t i = 0; i < list->declared_count; ++i)
        if (strcmp(list->declared[i], name) == 0) return;
    wpe_json_write_object_begin(list->w);
    wpe_json_write_key(list->w, "name");
    wpe_json_write_string(list->w, name);
    wpe_json_write_key(list->w, "value");
    wpe__write_script_value(list->w, value);
    wpe_json_write_object_end(list->w);
}

static WPE_Result wpe__cmd_get_script_properties(wpe__Call* call) {
    WPE_Entity e = WPE_ENTITY_NULL;
    WPE_Result result = wpe__entity_arg(call, "id", &e);
    if (result == WPE_RESULT_OK && !wpe_ecs_has_component(wpe__ecs(call), e, WPE_COMP_SCRIPT))
        result = wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND, "entity %u has no script", e);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const WPE_ScriptHost* scripts = wpe_engine_scripts(call->editor->engine);
    wpe__PropertyList list = {.w = call->w};
    wpe_json_write_array_begin(call->w, false);
    result = wpe_script_visit_declared(scripts, e, wpe__list_declared, &list);
    if (result == WPE_RESULT_OK) result = wpe_script_visit_properties(scripts, e, wpe__list_set, &list);
    wpe_json_write_array_end(call->w);
    return result;
}

static WPE_Result wpe__cmd_set_script_property(wpe__Call* call) {
    WPE_Entity e = WPE_ENTITY_NULL;
    WPE_Result result = wpe__entity_arg(call, "id", &e);
    const char* name = wpe__string_arg(call, "name");
    const WPE_JsonValue* v = wpe_json_get(call->args, "value");
    WPE_ScriptHost* scripts = wpe_engine_scripts(call->editor->engine);
    if (result == WPE_RESULT_OK && (!name || !v))
        result =
            wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                      "\"name\" and \"value\" (a number, boolean, string, [x, y, z] or null) are required");
    if (result == WPE_RESULT_OK && !wpe_ecs_has_component(wpe__ecs(call), e, WPE_COMP_SCRIPT))
        result = wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND, "entity %u has no script", e);
    WPE_ScriptValue value = {.type = WPE_SCRIPT_VALUE_NIL};
    if (result == WPE_RESULT_OK) {
        switch (wpe_json_type(v)) {
        case WPE_JSON_NULL: /* Removes the property (a declared one goes back to its default). */
            break;
        case WPE_JSON_NUMBER:
            value = (WPE_ScriptValue){.type = WPE_SCRIPT_VALUE_NUMBER, .number = wpe_json_number(v, 0.0)};
            break;
        case WPE_JSON_BOOL:
            value = (WPE_ScriptValue){.type = WPE_SCRIPT_VALUE_BOOL, .boolean = wpe_json_bool(v, false)};
            break;
        case WPE_JSON_STRING:
            value = (WPE_ScriptValue){.type = WPE_SCRIPT_VALUE_STRING, .string = wpe_json_string(v)};
            break;
        default: {
            value.type = WPE_SCRIPT_VALUE_VECTOR;
            bool ok = wpe_json_type(v) == WPE_JSON_ARRAY && wpe_json_count(v) == 3;
            for (uint32_t i = 0; ok && i < 3; ++i) {
                const WPE_JsonValue* c = wpe_json_at(v, i);
                ok = wpe_json_type(c) == WPE_JSON_NUMBER;
                value.vector.v[i] = (float)wpe_json_number(c, 0.0);
            }
            if (!ok)
                result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                   "\"value\" must be a number, boolean, string, [x, y, z] or null");
            break;
        }
        }
    }
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result == WPE_RESULT_OK) {
        result = wpe_script_set_property(scripts, e, name, &value);
        if (result == WPE_RESULT_ERROR_INVALID_ARG)
            wpe__fail(call, result, "\"%s\" is not a valid property name (letters, digits and _)", name);
    }
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    return wpe_scene_save_entity(&context, e, call->w); /* The entity as it is now. */
}

/* A prefab instance's members keep the prefab's structure (its root may move). */
static WPE_Result wpe__check_restructure(wpe__Call* call, WPE_Entity e) {
    const WPE_Entity root = wpe_prefab_root(wpe__ecs(call), e);
    if (root == WPE_ENTITY_NULL || root == e) return WPE_RESULT_OK;
    return wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                     "entity %u is part of a '%s' instance, whose structure comes from the prefab: "
                     "unpack_prefab it to restructure it",
                     e, wpe_prefab_path(wpe__ecs(call), e));
}

/* "index": a place among siblings (0 = first; past the end = last). Optional unless `required`
 * (absent: UINT32_MAX). */
static WPE_Result wpe__sibling_index_arg(wpe__Call* call, bool required, uint32_t* out_index) {
    const WPE_JsonValue* v = wpe_json_get(call->args, "index");
    *out_index = UINT32_MAX;
    if (!v && !required) return WPE_RESULT_OK;
    const double number = wpe_json_number(v, -1.0);
    if (wpe_json_type(v) != WPE_JSON_NUMBER || number < 0.0 || number != floor(number))
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"index\" must be a whole number >= 0");
    *out_index = number >= (double)UINT32_MAX ? UINT32_MAX - 1u : (uint32_t)number;
    return WPE_RESULT_OK;
}

/* set_parent with "ids": every listed entity (but those with a listed ancestor, which come along) goes under
 * the parent in the order given, at `index` and after (default: last). One undo step; all or nothing. */
static WPE_Result wpe__set_parent_many(wpe__Call* call) {
    WPE_Entity* entities = NULL;
    uint32_t count = 0;
    WPE_Entity parent = WPE_ENTITY_NULL;
    WPE_Result result = wpe__ids_arg(call, &entities, &count);
    const WPE_JsonValue* parent_value = wpe_json_get(call->args, "parent");
    if (result == WPE_RESULT_OK && wpe_json_type(parent_value) != WPE_JSON_NULL && parent_value)
        result = wpe__entity_arg(call, "parent", &parent);
    const bool keep_world = wpe_json_bool(wpe_json_get(call->args, "keep_world"), true);
    uint32_t index = UINT32_MAX;
    if (result == WPE_RESULT_OK) result = wpe__sibling_index_arg(call, false, &index);
    if (result == WPE_RESULT_OK && parent == WPE_ENTITY_NULL && index != UINT32_MAX)
        result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                           "\"index\" needs a parent: roots keep the order they were created in");
    if (result == WPE_RESULT_OK) count = wpe__editor_topmost(call->editor, entities, count);
    for (uint32_t i = 0; i < count && result == WPE_RESULT_OK; ++i)
        result = wpe__check_restructure(call, entities[i]);
    /* A cycle is refused before anything changes: the parent may be none of them nor inside one. */
    for (WPE_Entity up = parent; up && result == WPE_RESULT_OK; up = wpe_scene_get_parent(wpe__ecs(call), up))
        for (uint32_t i = 0; i < count && result == WPE_RESULT_OK; ++i)
            if (entities[i] == up)
                result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                   "entity %u can't go under itself or its own descendant %u", up, parent);
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result != WPE_RESULT_OK) {
        wpe_free(entities);
        return wpe__null(call, result);
    }
    for (uint32_t i = 0; i < count && result == WPE_RESULT_OK; ++i) {
        result = wpe_scene_set_parent(wpe__ecs(call), entities[i], parent, keep_world);
        if (result == WPE_RESULT_OK && index != UINT32_MAX)
            result = wpe_scene_set_sibling_index(wpe__ecs(call), entities[i],
                                                 index > UINT32_MAX - 1u - i ? UINT32_MAX - 1u : index + i);
    }
    wpe_free(entities);
    if (result != WPE_RESULT_OK) (void)wpe__editor_abort_change(call->editor, true);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_set_parent(wpe__Call* call) {
    if (wpe_json_get(call->args, "ids")) return wpe__set_parent_many(call);
    WPE_Entity e = WPE_ENTITY_NULL, parent = WPE_ENTITY_NULL;
    WPE_Result result = wpe__entity_arg(call, "id", &e);
    const WPE_JsonValue* parent_value = wpe_json_get(call->args, "parent");
    if (result == WPE_RESULT_OK && wpe_json_type(parent_value) != WPE_JSON_NULL && parent_value)
        result = wpe__entity_arg(call, "parent", &parent);
    const bool keep_world = wpe_json_bool(wpe_json_get(call->args, "keep_world"), true);
    uint32_t index = UINT32_MAX;
    if (result == WPE_RESULT_OK) result = wpe__sibling_index_arg(call, false, &index);
    if (result == WPE_RESULT_OK) result = wpe__check_restructure(call, e);
    if (result == WPE_RESULT_OK && parent == WPE_ENTITY_NULL && index != UINT32_MAX)
        result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                           "\"index\" needs a parent: roots keep the order they were created in");
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result == WPE_RESULT_OK) {
        result = wpe_scene_set_parent(wpe__ecs(call), e, parent, keep_world);
        if (result == WPE_RESULT_ERROR_INVALID_ARG)
            wpe__fail(call, result, "that parent would make the hierarchy a cycle");
    }
    if (result == WPE_RESULT_OK && index != UINT32_MAX)
        result = wpe_scene_set_sibling_index(wpe__ecs(call), e, index);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_set_sibling_index(wpe__Call* call) {
    WPE_Entity e = WPE_ENTITY_NULL;
    uint32_t index = 0;
    WPE_Result result = wpe__entity_arg(call, "id", &e);
    if (result == WPE_RESULT_OK) result = wpe__sibling_index_arg(call, true, &index);
    if (result == WPE_RESULT_OK) result = wpe__check_restructure(call, e);
    if (result == WPE_RESULT_OK && wpe_scene_get_parent(wpe__ecs(call), e) == WPE_ENTITY_NULL)
        result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                           "entity %u is a root: roots keep the order they were created in (put them under a "
                           "common parent to order them)",
                           e);
    if (result == WPE_RESULT_OK && wpe_scene_sibling_index(wpe__ecs(call), e) == index)
        return wpe__null(call, WPE_RESULT_OK); /* Already there: no undo step. */
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result == WPE_RESULT_OK) result = wpe_scene_set_sibling_index(wpe__ecs(call), e, index);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_set_environment(wpe__Call* call) {
    const WPE_JsonValue* value = wpe_json_get(call->args, "value");
    if (!value)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"value\" is required"));
    WPE_SceneEnvironment environment = *wpe_engine_environment(call->editor->engine);
    WPE_Result result = wpe_scene_read_environment(value, "set_environment", &environment);
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    *wpe_engine_environment(call->editor->engine) = environment;
    wpe_physics_set_gravity(wpe_engine_physics(call->editor->engine), environment.gravity);
    return wpe_scene_write_environment(&environment, call->w);
}

static const char* const wpe__gizmo_names[] = {"move", "rotate", "scale", "corner"};
static_assert(sizeof wpe__gizmo_names / sizeof *wpe__gizmo_names == WPE_EDITOR_GIZMO_CORNER + 1,
              "a name for every gizmo mode");

static WPE_Result wpe__write_view(WPE_JsonWriter* w, const WPE_EditorView* view) {
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "grid");
    wpe_json_write_bool(w, view->grid);
    wpe_json_write_key(w, "grid_spacing");
    wpe_json_write_number(w, view->grid_spacing);
    wpe_json_write_key(w, "physics");
    wpe_json_write_bool(w, view->physics);
    wpe_json_write_key(w, "icons");
    wpe_json_write_bool(w, view->icons);
    wpe_json_write_key(w, "gizmo");
    wpe_json_write_string(w, wpe__gizmo_names[view->gizmo]);
    wpe_json_write_key(w, "gizmo_space");
    wpe_json_write_string(w, view->gizmo_local ? "local" : "world");
    wpe_json_write_key(w, "hot_reload");
    wpe_json_write_bool(w, view->hot_reload);
    wpe_json_write_key(w, "network");
    wpe_json_write_bool(w, view->network);
    wpe_json_write_key(w, "snap");
    wpe_json_write_bool(w, view->snap);
    wpe_json_write_key(w, "snap_move");
    wpe_json_write_number(w, view->snap_move);
    wpe_json_write_key(w, "snap_rotate");
    wpe_json_write_number(w, view->snap_rotate);
    wpe_json_write_key(w, "snap_scale");
    wpe_json_write_number(w, view->snap_scale);
    wpe_json_write_key(w, "mode");
    wpe_json_write_string(w, view->view_2d ? "2d" : "3d");
    wpe_json_write_key(w, "snap_ui");
    wpe_json_write_number(w, view->snap_ui);
    wpe_json_write_key(w, "navigation");
    wpe_json_write_bool(w, view->navigation);
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_get_view(wpe__Call* call) {
    return wpe__write_view(call->w, &call->editor->view);
}

/* Reads one set_view key into `view`. */
static WPE_Result wpe__read_view_key(wpe__Call* call, const char* key, const WPE_JsonValue* v,
                                     WPE_EditorView* view) {
    bool* flag = strcmp(key, "grid") == 0         ? &view->grid
                 : strcmp(key, "physics") == 0    ? &view->physics
                 : strcmp(key, "icons") == 0      ? &view->icons
                 : strcmp(key, "hot_reload") == 0 ? &view->hot_reload
                 : strcmp(key, "network") == 0    ? &view->network
                 : strcmp(key, "snap") == 0       ? &view->snap
                 : strcmp(key, "navigation") == 0 ? &view->navigation
                                                  : NULL;
    if (flag) {
        if (wpe_json_type(v) != WPE_JSON_BOOL)
            return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"%s\" must be true or false", key);
        *flag = wpe_json_bool(v, false);
        return WPE_RESULT_OK;
    }
    /* Positive steps and sizes, with their ranges. */
    const struct {
        const char* key;
        float* value;
        double min, max;
    } numbers[] = {{"grid_spacing", &view->grid_spacing, 0.01, 1000.0},
                   {"snap_move", &view->snap_move, 0.001, 1000.0},
                   {"snap_rotate", &view->snap_rotate, 0.1, 180.0},
                   {"snap_scale", &view->snap_scale, 0.001, 100.0},
                   {"snap_ui", &view->snap_ui, 1.0, 256.0}};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        if (strcmp(key, numbers[i].key) != 0) continue;
        const double number = wpe_json_number(v, 0.0);
        if (wpe_json_type(v) != WPE_JSON_NUMBER || !(number >= numbers[i].min && number <= numbers[i].max))
            return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"%s\" must be %g..%g", key, numbers[i].min,
                             numbers[i].max);
        *numbers[i].value = (float)number;
        return WPE_RESULT_OK;
    }
    const char* text = wpe_json_string(v);
    if (strcmp(key, "gizmo") == 0) {
        for (int i = 0; text && i <= (int)WPE_EDITOR_GIZMO_CORNER; ++i) {
            if (strcmp(text, wpe__gizmo_names[i]) != 0) continue;
            view->gizmo = (WPE_EditorGizmo)i;
            return WPE_RESULT_OK;
        }
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                         "\"gizmo\" is \"move\", \"rotate\", \"scale\" or \"corner\"");
    }
    if (strcmp(key, "gizmo_space") == 0) {
        if (text && (strcmp(text, "world") == 0 || strcmp(text, "local") == 0)) {
            view->gizmo_local = strcmp(text, "local") == 0;
            return WPE_RESULT_OK;
        }
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"gizmo_space\" is \"world\" or \"local\"");
    }
    if (strcmp(key, "mode") == 0) {
        if (text && (strcmp(text, "2d") == 0 || strcmp(text, "3d") == 0)) {
            view->view_2d = strcmp(text, "2d") == 0;
            return WPE_RESULT_OK;
        }
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"mode\" is \"2d\" or \"3d\"");
    }
    return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                     "unknown view setting \"%s\" (grid, grid_spacing, physics, icons, gizmo, gizmo_space, "
                     "hot_reload, snap, snap_move, snap_rotate, snap_scale, mode, snap_ui, navigation)",
                     key);
}

static WPE_Result wpe__cmd_set_view(wpe__Call* call) {
    const WPE_JsonValue* value = wpe_json_get(call->args, "value");
    if (wpe_json_type(value) != WPE_JSON_OBJECT)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"value\" must be an object"));
    /* All or nothing: a bad key leaves the view unchanged. */
    WPE_EditorView view = call->editor->view;
    for (uint32_t i = 0; i < wpe_json_count(value); ++i) {
        const char* key = NULL;
        const WPE_JsonValue* member = wpe_json_member(value, i, &key);
        const WPE_Result result = wpe__read_view_key(call, key, member, &view);
        if (result != WPE_RESULT_OK) return wpe__null(call, result);
    }
    call->editor->view = view;
    return wpe__write_view(call->w, &view);
}

/* Writes the selection (primary last). */
static void wpe__write_selected(WPE_JsonWriter* w, const WPE_Editor* editor) {
    wpe_json_write_array_begin(w, true);
    for (uint32_t i = 0; i < editor->selected_count; ++i)
        if (wpe_editor_is_selected(editor, editor->selected[i]))
            wpe_json_write_integer(w, editor->selected[i]);
    wpe_json_write_array_end(w);
}

/* {id|null, add, toggle} or {ids, add}: replaces the selection, adds to it (the added one becomes the
 * primary), or toggles one entity. */
static WPE_Result wpe__cmd_select(wpe__Call* call) {
    WPE_Editor* editor = call->editor;
    const bool add = wpe_json_bool(wpe_json_get(call->args, "add"), false);
    const bool toggle = wpe_json_bool(wpe_json_get(call->args, "toggle"), false);
    WPE_Result result = WPE_RESULT_OK;
    if (wpe_json_get(call->args, "ids")) {
        WPE_Entity* entities = NULL;
        uint32_t count = 0;
        result = wpe__ids_arg(call, &entities, &count);
        if (result == WPE_RESULT_OK && !add) wpe__editor_select_clear(editor);
        for (uint32_t i = 0; i < count && result == WPE_RESULT_OK; ++i)
            result = wpe__editor_select_add(editor, entities[i]);
        wpe_free(entities);
    } else {
        const WPE_JsonValue* id = wpe_json_get(call->args, "id");
        WPE_Entity e = WPE_ENTITY_NULL;
        if (id && wpe_json_type(id) != WPE_JSON_NULL) result = wpe__entity_arg(call, "id", &e);
        if (result == WPE_RESULT_OK) {
            if (toggle && e && wpe_editor_is_selected(editor, e)) {
                wpe__editor_select_remove(editor, e);
            } else if (add || toggle) {
                result = wpe__editor_select_add(editor, e);
            } else {
                wpe__editor_select_only(editor, e);
            }
        }
    }
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    wpe__write_selected(call->w, editor);
    return WPE_RESULT_OK;
}

/* ---- Scenes, history, modes ------------------------------------------------------------------------ */

/* Unsaved changes are only ever lost on purpose: commands that replace the scene need "discard": true. */
static WPE_Result wpe__guard_unsaved(wpe__Call* call, const char* command) {
    if (!wpe_editor_dirty(call->editor) || wpe_json_bool(wpe_json_get(call->args, "discard"), false))
        return WPE_RESULT_OK;
    return wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                     "the scene has unsaved changes: save_scene first, or %s with \"discard\": true",
                     command);
}

static WPE_Result wpe__cmd_new_scene(wpe__Call* call) {
    WPE_Result result = wpe__guard_unsaved(call, "new_scene");
    if (result == WPE_RESULT_OK) result = wpe__editor_new_scene(call->editor);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_load_scene(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    if (!path) return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"path\" is required"));
    WPE_Result result = wpe__guard_unsaved(call, "load_scene");
    if (result == WPE_RESULT_OK) result = wpe__editor_load_scene(call->editor, path);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_save_scene(wpe__Call* call) {
    return wpe__null(call, wpe__editor_save_scene(call->editor, wpe__string_arg(call, "path")));
}

static WPE_Result wpe__cmd_undo(wpe__Call* call) {
    const WPE_Result result = wpe__editor_undo(call->editor);
    if (result == WPE_RESULT_ERROR_NOT_FOUND)
        return wpe__null(call, wpe__fail(call, result, "nothing to undo"));
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_redo(wpe__Call* call) {
    const WPE_Result result = wpe__editor_redo(call->editor);
    if (result == WPE_RESULT_ERROR_NOT_FOUND)
        return wpe__null(call, wpe__fail(call, result, "nothing to redo"));
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_play(wpe__Call* call) {
    return wpe__null(call, wpe__editor_play(call->editor));
}

static WPE_Result wpe__cmd_pause(wpe__Call* call) {
    const WPE_Result result = wpe__editor_pause(call->editor);
    if (result == WPE_RESULT_ERROR_INVALID_STATE)
        return wpe__null(call, wpe__fail(call, result, "not playing"));
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_stop(wpe__Call* call) {
    return wpe__null(call, wpe__editor_stop(call->editor));
}

/* Optional number argument within [min, max]; false (with the failure written) when it is not. */
static bool wpe__optional_number(wpe__Call* call, const char* key, double min, double max, double fallback,
                                 double* out) {
    const WPE_JsonValue* v = wpe_json_get(call->args, key);
    *out = wpe_json_number(v, fallback);
    if (v && (wpe_json_type(v) != WPE_JSON_NUMBER || !(*out >= min && *out <= max))) {
        (void)wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"%s\" must be %g..%g", key, min, max);
        return false;
    }
    return true;
}

static WPE_Result wpe__cmd_play_network(wpe__Call* call) {
    double clients = 1, latency = 0, jitter = 0, loss = 0;
    if (!wpe__optional_number(call, "clients", 1, WPE__EDITOR_MAX_CLIENTS, 1, &clients) ||
        !wpe__optional_number(call, "latency_ms", 0, 5000, 0, &latency) ||
        !wpe__optional_number(call, "jitter_ms", 0, 5000, 0, &jitter) ||
        !wpe__optional_number(call, "loss", 0, 0.9, 0, &loss))
        return wpe__null(call, WPE_RESULT_ERROR_INVALID_ARG);
    const WPE_JsonValue* headless = wpe_json_get(call->args, "headless");
    if (headless && wpe_json_type(headless) != WPE_JSON_BOOL)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"headless\" must be true or false"));
    const wpe__NetPlay play = {
        .clients = (uint32_t)clients,
        .headless = wpe_json_bool(headless, false),
        .conditions = {.latency_ms = (uint32_t)latency, .jitter_ms = (uint32_t)jitter, .loss = (float)loss}};
    uint16_t port = 0;
    const WPE_Result result = wpe__editor_play_network(call->editor, &play, &port);
    if (result == WPE_RESULT_ERROR_INVALID_STATE)
        return wpe__null(call,
                         wpe__fail(call, result, "save the scene first: the other players load its file"));
    if (result != WPE_RESULT_OK)
        return wpe__null(call, wpe__fail(call, result, "the networked game didn't start"));
    WPE_JsonWriter* w = call->w;
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "port");
    wpe_json_write_integer(w, port);
    wpe_json_write_key(w, "clients");
    wpe_json_write_integer(w, play.clients);
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}

/* The multiplayer game the editor plays, as the network overlay shows it. */
static WPE_Result wpe__cmd_net_status(wpe__Call* call) {
    const WPE_Session* s = wpe_engine_session(wpe_editor_engine(call->editor));
    WPE_JsonWriter* w = call->w;
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "session");
    const WPE_PlayerId me = s ? wpe_session_local_player(s) : WPE_SESSION_NO_PLAYER;
    wpe_json_write_string(w, !s                               ? "offline"
                             : wpe_session_is_host(s)         ? "hosting"
                             : me != WPE_SESSION_NO_PLAYER    ? "joined"
                             : wpe_session_end_reason(s) != 0 ? "ended"
                                                              : "connecting");
    wpe_json_write_key(w, "players");
    wpe_json_write_array_begin(w, false);
    for (WPE_PlayerId p = 0; s && p < WPE_SESSION_MAX_PLAYERS; ++p) {
        WPE_SessionPlayer player;
        if (!wpe_session_player(s, p, &player)) continue;
        wpe_json_write_object_begin(w);
        wpe_json_write_key(w, "id");
        wpe_json_write_integer(w, p);
        wpe_json_write_key(w, "name");
        wpe_json_write_string(w, player.name);
        wpe_json_write_key(w, "ping_ms");
        wpe_json_write_integer(w, player.rtt_ms);
        wpe_json_write_object_end(w);
    }
    wpe_json_write_array_end(w);
    wpe_json_write_key(w, "clients_running");
    wpe_json_write_integer(w, wpe__editor_clients_running(call->editor));
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}

/* Runs frames in real time until the game has `players` players (the clients take a moment to start). */
static WPE_Result wpe__cmd_net_wait(wpe__Call* call) {
    double players = 2, timeout = 10;
    if (!wpe__optional_number(call, "players", 1, WPE_SESSION_MAX_PLAYERS, 2, &players) ||
        !wpe__optional_number(call, "timeout", 0.1, 120, 10, &timeout))
        return wpe__null(call, WPE_RESULT_ERROR_INVALID_ARG);
    WPE_Engine* engine = wpe_editor_engine(call->editor);
    const double start = wpe_platform_time_seconds();
    double previous = start;
    WPE_Result result = WPE_RESULT_OK;
    for (;;) {
        const WPE_Session* s = wpe_engine_session(engine);
        if (!s)
            return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE, "no multiplayer game"));
        if (wpe_session_player_count(s) >= (uint32_t)players) break;
        const double now = wpe_platform_time_seconds();
        if (now - start > timeout)
            return wpe__null(call,
                             wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND, "%u of %u players after %g s",
                                       (unsigned)wpe_session_player_count(s), (unsigned)players, timeout));
        result = wpe_editor_frame(call->editor, fmin(now - previous, 0.1));
        previous = now;
        if (result != WPE_RESULT_OK) return wpe__null(call, result);
        wpe_platform_sleep_ms(5);
    }
    return wpe__cmd_net_status(call);
}

/* Frees the mouse a playing game captured (mouse look), so the editor's panels can be used again. */
static WPE_Result wpe__cmd_release_mouse(wpe__Call* call) {
    wpe_input_set_mouse_captured(wpe_engine_input(wpe_editor_engine(call->editor)), false);
    return wpe__null(call, WPE_RESULT_OK);
}

static WPE_Result wpe__cmd_frames(wpe__Call* call) {
    const double count = wpe_json_number(wpe_json_get(call->args, "count"), 1.0);
    const double dt = wpe_json_number(wpe_json_get(call->args, "dt"), 1.0 / 60.0);
    if (!(count >= 1.0 && count <= 100000.0 && count == floor(count)) || !(dt > 0.0 && dt <= 0.25))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"count\" must be 1..100000 and \"dt\" in (0, 0.25]"));
    WPE_Result result = WPE_RESULT_OK;
    for (uint32_t i = 0; i < (uint32_t)count && result == WPE_RESULT_OK; ++i)
        result = wpe_editor_frame(call->editor, dt);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_screenshot(wpe__Call* call) {
    const char* path = wpe__string_arg(call, "path");
    const char* target = wpe__string_arg(call, "target");
    if (!path)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"path\" (an OS path) is required"));
    if (target && strcmp(target, "editor") == 0) {
        if (!call->editor->screenshot)
            return wpe__null(call,
                             wpe__fail(call, WPE_RESULT_ERROR_UNSUPPORTED, "no editor window in this mode"));
        return wpe__null(call, call->editor->screenshot(call->editor->screenshot_user_data, path));
    }
    if (target && strcmp(target, "game") != 0)
        return wpe__null(
            call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"target\" is \"game\" or \"editor\""));
    /* Render the current state first so the image matches the world. */
    WPE_Result result = wpe_editor_frame(call->editor, 0.0);
    if (result == WPE_RESULT_OK) result = wpe_engine_screenshot(call->editor->engine, path);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_camera(wpe__Call* call) {
    WPE_Editor* editor = call->editor;
    WPE_Transform* t = wpe_ecs_get_component(wpe__ecs(call), editor->camera, WPE_COMP_TRANSFORM);
    if (!t)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                                         "the editor camera exists in edit mode only"));
    float position[3], target[3];
    const WPE_JsonValue* p = wpe_json_get(call->args, "position");
    const WPE_JsonValue* g = wpe_json_get(call->args, "target");
    bool ok = wpe_json_count(p) == 3 && wpe_json_count(g) == 3;
    for (uint32_t i = 0; ok && i < 3; ++i) {
        ok = wpe_json_type(wpe_json_at(p, i)) == WPE_JSON_NUMBER &&
             wpe_json_type(wpe_json_at(g, i)) == WPE_JSON_NUMBER;
        position[i] = (float)wpe_json_number(wpe_json_at(p, i), 0.0);
        target[i] = (float)wpe_json_number(wpe_json_at(g, i), 0.0);
    }
    if (!ok)
        return wpe__null(
            call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"position\" and \"target\" are [x, y, z]"));
    const WPE_Vec3 eye = wpe_vec3(position[0], position[1], position[2]);
    const WPE_Vec3 at = wpe_vec3(target[0], target[1], target[2]);
    const WPE_Vec3 forward = wpe_vec3_sub(at, eye);
    const WPE_Vec3 up =
        fabsf(forward.y) > 0.999f * wpe_vec3_length(forward) ? wpe_vec3(0, 0, -1) : wpe_vec3(0, 1, 0);
    const WPE_Mat4 view = wpe_mat4_look_at(eye, at, up);
    WPE_Mat4 world;
    WPE_Vec3 scale;
    if (wpe_vec3_length(forward) < 1e-6f || !wpe_mat4_inverse(&view, &world))
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "position and target must differ"));
    wpe_mat4_decompose(&world, &t->position, &t->rotation, &scale);
    return wpe__null(call, WPE_RESULT_OK);
}

/* ---- Prefabs ---------------------------------------------------------------------------------------- */

/* Whether another instance of the prefab `path` exists (besides the one rooted at `except`). */
static bool wpe__other_instances(WPE_Ecs* ecs, WPE_Entity except, const char* path) {
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_PREFAB)});
    while (wpe_ecs_iter_next(&it)) {
        if (it.entity != except && wpe_prefab_root(ecs, it.entity) == it.entity &&
            strcmp(wpe_prefab_path(ecs, it.entity), path) == 0)
            return true;
    }
    return false;
}

/* Writes `root`'s tree as the prefab `path` (and links it); other instances of the prefab are rebuilt
 * from the new file by reloading the scene, which changes entity ids. */
static WPE_Result wpe__write_prefab(wpe__Call* call, WPE_Entity root, const char* path) {
    WPE_Editor* editor = call->editor;
    char os_path[2048], folder[2048];
    if (!wpe_vfs_path_is_valid(path) || !wpe_prefab_is_path(path) ||
        snprintf(os_path, sizeof os_path, "%s/%s", editor->project_dir, path) >= (int)sizeof os_path)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"path\" must be an asset path ending in \".prefab\""));
    memcpy(folder, os_path, sizeof folder);
    char* slash = strrchr(folder, '/');
    if (slash) *slash = '\0';
    WPE_Result result = wpe__editor_begin_change(editor);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    result = wpe_directory_create(folder);
    const WPE_SceneContext context = wpe__editor_context(editor);
    if (result == WPE_RESULT_OK) result = wpe_prefab_save_file(&context, root, path, os_path);
    if (result != WPE_RESULT_OK) {
        wpe__editor_abort_change(editor, true);
        return wpe__null(call, result);
    }
    const bool reload = wpe__other_instances(wpe__ecs(call), root, path);
    if (reload) {
        wpe__Snapshot snapshot;
        result = wpe__editor_snapshot(editor, &snapshot);
        if (result == WPE_RESULT_OK) result = wpe__editor_restore(editor, &snapshot, "prefab update");
        wpe_free(snapshot.text);
        if (result != WPE_RESULT_OK) return wpe__null(call, result);
    } else {
        wpe__editor_select_only(editor, root);
    }
    wpe_log_info("saved prefab %s", path);
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "path");
    wpe_json_write_string(call->w, path);
    wpe_json_write_key(call->w, "reloaded"); /* Other instances were rebuilt: entity ids changed. */
    wpe_json_write_bool(call->w, reload);
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_save_prefab(wpe__Call* call) {
    WPE_Entity e = WPE_ENTITY_NULL;
    const WPE_Result result = wpe__entity_arg(call, "id", &e);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const char* path = wpe__string_arg(call, "path");
    if (!path)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                         "\"path\" (e.g. prefabs/crate.prefab) is required"));
    return wpe__write_prefab(call, e, path);
}

/* The instance root of the "id" argument's entity. */
static WPE_Result wpe__instance_arg(wpe__Call* call, WPE_Entity* out_member, WPE_Entity* out_root) {
    WPE_Result result = wpe__entity_arg(call, "id", out_member);
    if (result != WPE_RESULT_OK) return result;
    *out_root = wpe_prefab_root(wpe__ecs(call), *out_member);
    if (*out_root == WPE_ENTITY_NULL)
        return wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND, "entity %u is not part of a prefab instance",
                         *out_member);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_apply_prefab(wpe__Call* call) {
    WPE_Entity member = WPE_ENTITY_NULL, root = WPE_ENTITY_NULL;
    const WPE_Result result = wpe__instance_arg(call, &member, &root);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    char path[WPE_VFS_PATH_MAX];
    snprintf(path, sizeof path, "%s", wpe_prefab_path(wpe__ecs(call), root));
    return wpe__write_prefab(call, root, path);
}

static WPE_Result wpe__cmd_revert_prefab(wpe__Call* call) {
    WPE_Entity member = WPE_ENTITY_NULL, root = WPE_ENTITY_NULL;
    WPE_Result result = wpe__instance_arg(call, &member, &root);
    const char* component = wpe__string_arg(call, "component");
    if (result == WPE_RESULT_OK && wpe_json_get(call->args, "component") && !component)
        result = wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"component\" must be a component key");
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    result = wpe_prefab_revert(&context, member, component, &root);
    if (result != WPE_RESULT_OK) {
        wpe__editor_abort_change(call->editor, true);
        return wpe__null(call, result);
    }
    if (!component) wpe__editor_select_only(call->editor, root); /* The instance was rebuilt: a new root. */
    wpe_json_write_integer(call->w, root);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_unpack_prefab(wpe__Call* call) {
    WPE_Entity member = WPE_ENTITY_NULL, root = WPE_ENTITY_NULL;
    WPE_Result result = wpe__instance_arg(call, &member, &root);
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result == WPE_RESULT_OK) result = wpe_prefab_unpack(wpe__ecs(call), member);
    return wpe__null(call, result);
}

/* ---- Camera ---------------------------------------------------------------------------------------- */

static void wpe__grow(WPE_Vec3* lo, WPE_Vec3* hi, WPE_Vec3 p) {
    for (int i = 0; i < 3; ++i) {
        lo->v[i] = p.v[i] < lo->v[i] ? p.v[i] : lo->v[i];
        hi->v[i] = p.v[i] > hi->v[i] ? p.v[i] : hi->v[i];
    }
}

/* Bounds of the meshes of an entity and its descendants, in world space transformed by `space` (NULL: world
 * space); false when there are none. */
static bool wpe__subtree_bounds(WPE_Ecs* ecs, WPE_Entity root, const WPE_Mat4* space, WPE_Vec3* out_lo,
                                WPE_Vec3* out_hi) {
    WPE_Entity* stack = wpe_alloc((size_t)wpe_ecs_entity_count(ecs) * sizeof *stack);
    if (!stack) return false;
    WPE_Vec3 lo = wpe_vec3(1e30f, 1e30f, 1e30f), hi = wpe_vec3(-1e30f, -1e30f, -1e30f);
    bool found = false;
    uint32_t depth = 0;
    stack[depth++] = root;
    while (depth > 0) {
        const WPE_Entity e = stack[--depth];
        const WPE_MeshRenderer* mesh = wpe_ecs_get_component(ecs, e, WPE_COMP_MESH);
        WPE_Mat4 world;
        if (mesh && mesh->model && mesh->mesh < mesh->model->mesh_count &&
            wpe_scene_compute_world_matrix(ecs, e, &world)) {
            if (space) world = wpe_mat4_mul(space, &world);
            const WPE_Aabb* b = &mesh->model->meshes[mesh->mesh].bounds;
            for (int corner = 0; corner < 8; ++corner) {
                const WPE_Vec3 p =
                    wpe_vec3(corner & 1 ? b->max.x : b->min.x, corner & 2 ? b->max.y : b->min.y,
                             corner & 4 ? b->max.z : b->min.z);
                wpe__grow(&lo, &hi, wpe_mat4_transform_point(&world, p));
            }
            found = true;
        }
        const WPE_Hierarchy* h = wpe_ecs_get_component(ecs, e, WPE_COMP_HIERARCHY);
        for (WPE_Entity c = h ? h->first_child : WPE_ENTITY_NULL; c != WPE_ENTITY_NULL;) {
            const WPE_Hierarchy* ch = wpe_ecs_get_component(ecs, c, WPE_COMP_HIERARCHY);
            if (depth < wpe_ecs_entity_count(ecs)) stack[depth++] = c;
            c = ch ? ch->next_sibling : WPE_ENTITY_NULL;
        }
    }
    wpe_free(stack);
    *out_lo = lo;
    *out_hi = hi;
    return found;
}

bool wpe__editor_box_corners(WPE_Ecs* ecs, WPE_Entity entity, WPE_Vec3 out[8]) {
    WPE_Mat4 world, to_local;
    WPE_Vec3 lo, hi;
    if (!wpe_scene_compute_world_matrix(ecs, entity, &world) || !wpe_mat4_inverse(&world, &to_local) ||
        !wpe__subtree_bounds(ecs, entity, &to_local, &lo, &hi))
        return false;
    for (int corner = 0; corner < 8; ++corner)
        out[corner] = wpe_mat4_transform_point(
            &world, wpe_vec3(corner & 1 ? hi.x : lo.x, corner & 2 ? hi.y : lo.y, corner & 4 ? hi.z : lo.z));
    return true;
}

/* Fits the entity's collider (a new box when it has none) around its meshes and its descendants' meshes. The
 * bounds are measured in the entity's own space, since colliders are sized there and scaled with the entity.
 */
static WPE_Result wpe__cmd_fit_collider(wpe__Call* call) {
    WPE_Ecs* ecs = wpe__ecs(call);
    WPE_Entity e = wpe_editor_selection(call->editor);
    if (wpe_json_get(call->args, "id")) {
        const WPE_Result result = wpe__entity_arg(call, "id", &e);
        if (result != WPE_RESULT_OK) return wpe__null(call, result);
    }
    if (e == WPE_ENTITY_NULL)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "select an entity or give \"id\""));
    WPE_Mat4 world, to_local;
    if (!wpe_scene_compute_world_matrix(ecs, e, &world) || !wpe_mat4_inverse(&world, &to_local))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                                         "entity %u has no usable transform (a zero scale?)", e));
    WPE_Vec3 lo, hi;
    if (!wpe__subtree_bounds(ecs, e, &to_local, &lo, &hi))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND,
                                         "entity %u has no mesh, and neither have its children", e));
    const WPE_Collider* existing = wpe_ecs_get_component(ecs, e, WPE_COMP_PHYSICS_COLLIDER);
    const WPE_ColliderShape shape = existing ? existing->shape : WPE_COLLIDER_BOX;
    if (shape == WPE_COLLIDER_CONVEX || shape == WPE_COLLIDER_MESH)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                   "convex and mesh colliders take their shape from the model already"));
    /* Flat meshes (a ground plane) still get a sliver of thickness. */
    WPE_Vec3 extent = wpe_vec3_sub(hi, lo);
    for (int i = 0; i < 3; ++i)
        extent.v[i] = extent.v[i] > 0.01f ? extent.v[i] : 0.01f;
    const WPE_Vec3 center = wpe_vec3_scale(wpe_vec3_add(lo, hi), 0.5f);
    WPE_Vec3 size = extent; /* Box: full extents. */
    if (shape == WPE_COLLIDER_SPHERE) {
        const float r = fmaxf(extent.x, fmaxf(extent.y, extent.z)) * 0.5f;
        size = wpe_vec3(r, r, r);
    } else if (shape == WPE_COLLIDER_CAPSULE) {
        /* Upright: the radius covers X and Z, the height Y (at least the two end caps). */
        const float r = fmaxf(extent.x, extent.z) * 0.5f;
        size = wpe_vec3(r, fmaxf(extent.y, 2.0f * r), r);
    }

    /* The collider as it is (or a new box), with the fitted size and offset. */
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    WPE_JsonWriter* current = NULL;
    WPE_JsonWriter* fitted = NULL;
    WPE_JsonDocument* entity = NULL;
    WPE_JsonDocument* value = NULL;
    const char* text = NULL;
    size_t size_bytes = 0;
    WPE_Result result = wpe_json_writer_create(&current);
    if (result == WPE_RESULT_OK) result = wpe_scene_save_entity(&context, e, current);
    if (result == WPE_RESULT_OK) result = wpe_json_writer_finish(current, &text, &size_bytes);
    if (result == WPE_RESULT_OK) result = wpe_json_parse(text, size_bytes, &entity, NULL);
    if (result == WPE_RESULT_OK) result = wpe_json_writer_create(&fitted);
    if (result == WPE_RESULT_OK) {
        const WPE_JsonValue* collider = wpe_json_get(wpe_json_root(entity), "collider");
        wpe_json_write_object_begin(fitted);
        if (!collider) {
            wpe_json_write_key(fitted, "shape");
            wpe_json_write_string(fitted, "box");
        }
        for (uint32_t i = 0; i < wpe_json_count(collider); ++i) {
            const char* key = NULL;
            const WPE_JsonValue* member = wpe_json_member(collider, i, &key);
            if (strcmp(key, "size") == 0 || strcmp(key, "offset") == 0) continue;
            wpe_json_write_key(fitted, key);
            wpe_json_write_value(fitted, member);
        }
        const struct {
            const char* key;
            WPE_Vec3 v;
        } parts[] = {{"size", size}, {"offset", center}};
        for (size_t p = 0; p < 2; ++p) {
            wpe_json_write_key(fitted, parts[p].key);
            wpe_json_write_array_begin(fitted, true);
            for (int i = 0; i < 3; ++i)
                wpe_json_write_number(fitted, parts[p].v.v[i]);
            wpe_json_write_array_end(fitted);
        }
        wpe_json_write_object_end(fitted);
        result = wpe_json_writer_finish(fitted, &text, &size_bytes);
    }
    if (result == WPE_RESULT_OK) result = wpe_json_parse(text, size_bytes, &value, NULL);
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    if (result == WPE_RESULT_OK)
        result = wpe_scene_set_component(&context, e, "collider", wpe_json_root(value));
    wpe_json_free(value);
    wpe_json_free(entity);
    wpe_json_writer_destroy(fitted);
    wpe_json_writer_destroy(current);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    return wpe_scene_save_entity(&context, e, call->w);
}

/* Sizes a sprite element to its image (times `scale`), centered where it is: {id = selection, scale = 1}. */
static WPE_Result wpe__cmd_fit_ui_image(wpe__Call* call) {
    WPE_Entity e = wpe_editor_selection(call->editor);
    if (wpe_json_get(call->args, "id")) {
        const WPE_Result result = wpe__entity_arg(call, "id", &e);
        if (result != WPE_RESULT_OK) return wpe__null(call, result);
    }
    if (e == WPE_ENTITY_NULL)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "select an entity or give \"id\""));
    const WPE_JsonValue* scale_value = wpe_json_get(call->args, "scale");
    const double scale = scale_value ? wpe_json_number(scale_value, 0.0) : 1.0;
    if (!(scale > 0.0 && scale <= 64.0))
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"scale\" is a number from 0 to 64"));
    WPE_Engine* engine = wpe_editor_engine(call->editor);
    const WPE_ProjectSettings* project = wpe_engine_project(engine);
    WPE_UiRect fitted;
    WPE_Result result = wpe_ui_fit_image_rect(wpe_engine_ui(engine), e, (float)scale, project->width,
                                              project->height, &fitted);
    if (result == WPE_RESULT_ERROR_NOT_FOUND)
        return wpe__null(call,
                         wpe__fail(call, result, "entity %u is not a UI element with a sprite image", e));
    if (result != WPE_RESULT_OK) return wpe__null(call, result);

    /* As a "ui" component in the scene schema, applied like any edit (undoable). */
    WPE_JsonWriter* w = NULL;
    WPE_JsonDocument* value = NULL;
    const char* text = NULL;
    size_t size = 0;
    result = wpe_json_writer_create(&w);
    if (result == WPE_RESULT_OK) {
        const struct {
            const char* key;
            WPE_Vec2 v;
        } parts[] = {{"anchor_min", fitted.anchor_min},
                     {"anchor_max", fitted.anchor_max},
                     {"offset_min", fitted.offset_min},
                     {"offset_max", fitted.offset_max}};
        wpe_json_write_object_begin(w);
        for (size_t p = 0; p < sizeof parts / sizeof parts[0]; ++p) {
            wpe_json_write_key(w, parts[p].key);
            wpe_json_write_array_begin(w, true);
            wpe_json_write_number(w, parts[p].v.x);
            wpe_json_write_number(w, parts[p].v.y);
            wpe_json_write_array_end(w);
        }
        wpe_json_write_key(w, "visible");
        wpe_json_write_bool(w, fitted.visible);
        wpe_json_write_object_end(w);
        result = wpe_json_writer_finish(w, &text, &size);
    }
    if (result == WPE_RESULT_OK) result = wpe_json_parse(text, size, &value, NULL);
    if (result == WPE_RESULT_OK) result = wpe__editor_begin_change(call->editor);
    const WPE_SceneContext context = wpe__editor_context(call->editor);
    if (result == WPE_RESULT_OK) result = wpe_scene_set_component(&context, e, "ui", wpe_json_root(value));
    wpe_json_free(value);
    wpe_json_writer_destroy(w);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    return wpe_scene_save_entity(&context, e, call->w);
}

static WPE_Result wpe__cmd_focus(wpe__Call* call) {
    WPE_Editor* editor = call->editor;
    WPE_Ecs* ecs = wpe__ecs(call);
    WPE_Entity e = wpe_editor_selection(editor);
    if (wpe_json_get(call->args, "id")) {
        const WPE_Result result = wpe__entity_arg(call, "id", &e);
        if (result != WPE_RESULT_OK) return wpe__null(call, result);
    }
    if (e == WPE_ENTITY_NULL)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "select an entity or give \"id\""));
    WPE_Transform* t = wpe_ecs_get_component(ecs, editor->camera, WPE_COMP_TRANSFORM);
    if (!t)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                                         "the editor camera exists in edit mode only"));
    /* A sphere around the entity's meshes (or a unit sphere at its origin), seen whole. */
    WPE_Vec3 lo, hi, center;
    float radius = 1.0f;
    if (wpe__subtree_bounds(ecs, e, NULL, &lo, &hi)) {
        center = wpe_vec3_scale(wpe_vec3_add(lo, hi), 0.5f);
        radius = wpe_vec3_length(wpe_vec3_sub(hi, lo)) * 0.5f;
        radius = radius > 0.25f ? radius : 0.25f;
    } else {
        WPE_Mat4 world;
        center = wpe_scene_compute_world_matrix(ecs, e, &world)
                     ? wpe_mat4_transform_point(&world, wpe_vec3(0, 0, 0))
                     : wpe_vec3(0, 0, 0);
    }
    const WPE_Camera* camera = wpe_ecs_get_component(ecs, editor->camera, WPE_COMP_CAMERA);
    const float fov = camera && camera->fov_y > 0.0f ? camera->fov_y : 1.0f;
    const float distance = radius / sinf(fov * 0.5f) * 1.1f;
    const WPE_Vec3 forward = wpe_quat_rotate_vec3(t->rotation, wpe_vec3(0, 0, -1));
    t->position = wpe_vec3_sub(center, wpe_vec3_scale(forward, distance));
    wpe_json_write_object_begin(call->w);
    const struct {
        const char* key;
        WPE_Vec3 v;
    } parts[] = {{"position", t->position}, {"target", center}};
    for (size_t p = 0; p < 2; ++p) {
        wpe_json_write_key(call->w, parts[p].key);
        wpe_json_write_array_begin(call->w, true);
        for (int i = 0; i < 3; ++i)
            wpe_json_write_number(call->w, parts[p].v.v[i]);
        wpe_json_write_array_end(call->w);
    }
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_run_lua(wpe__Call* call) {
    const char* code = wpe__string_arg(call, "code");
    if (!code) return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"code\" is required"));
    WPE_Result result = wpe__editor_begin_change(call->editor); /* Scripts may change the world. */
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    result = wpe_script_host_run(wpe_engine_scripts(call->editor->engine), "run_lua", code);
    /* A failing chunk may have changed part of the world: put all of it back. */
    if (result != WPE_RESULT_OK) wpe__editor_abort_change(call->editor, true);
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_export(wpe__Call* call) {
    const char* output = wpe__string_arg(call, "output");
    const char* runtime = wpe__string_arg(call, "runtime");
    if (!output)
        return wpe__null(
            call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"output\" (an OS path) is required"));
    char default_runtime[4096];
    if (!runtime) {
        /* The runtime installed next to the editor. */
        if (wpe_platform_executable_path(default_runtime, sizeof default_runtime) != WPE_RESULT_OK)
            return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND, "give \"runtime\""));
        char* slash = strrchr(default_runtime, '/');
        char* backslash = strrchr(default_runtime, '\\');
        if (backslash && (!slash || backslash > slash)) slash = backslash;
        const size_t directory = slash ? (size_t)(slash - default_runtime) + 1 : 0;
        snprintf(default_runtime + directory, sizeof default_runtime - directory, "wpe_runtime%s",
                 WPE_EXE_SUFFIX);
        runtime = default_runtime;
    }
    WPE_ExportStats stats;
    const WPE_Result result = wpe_export_game(&(WPE_ExportDesc){.project_dir = call->editor->project_dir,
                                                                .runtime_path = runtime,
                                                                .output_path = output},
                                              &stats);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "files");
    wpe_json_write_integer(call->w, stats.files);
    wpe_json_write_key(call->w, "bytes");
    wpe_json_write_integer(call->w, (int64_t)stats.output_bytes);
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

static void wpe__write_log_line(const wpe__LogLine* line, void* user_data) {
    wpe_json_write_string(user_data, line->text);
}

static void wpe__write_warning(const wpe__LogLine* line, void* user_data) {
    if (line->level >= WPE_LOG_LEVEL_WARN) wpe_json_write_string(user_data, line->text);
}

static WPE_Result wpe__cmd_log(wpe__Call* call) {
    const double count = wpe_json_number(wpe_json_get(call->args, "count"), 50.0);
    wpe_json_write_array_begin(call->w, false);
    wpe__editor_log_since(call->editor, 0,
                          count >= 1.0 && count <= WPE__EDITOR_LOG_LINES ? (uint32_t)count : 50,
                          wpe__write_log_line, call->w);
    wpe_json_write_array_end(call->w);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_clear_log(wpe__Call* call) {
    wpe__editor_log_clear(call->editor);
    return wpe__null(call, WPE_RESULT_OK);
}

static WPE_Result wpe__cmd_quit(wpe__Call* call) {
    const WPE_Result result = wpe__guard_unsaved(call, "quit");
    if (result == WPE_RESULT_OK) call->editor->quit_requested = true;
    return wpe__null(call, result);
}

static WPE_Result wpe__cmd_help(wpe__Call* call);

/* ---- Dispatch --------------------------------------------------------------------------------------- */

/* ---- Navigation ------------------------------------------------------------------------------------- */

static bool wpe__vec3_value(const WPE_JsonValue* v, WPE_Vec3* out) {
    if (wpe_json_count(v) != 3 || wpe_json_type(v) != WPE_JSON_ARRAY) return false;
    for (uint32_t i = 0; i < 3; ++i) {
        const WPE_JsonValue* n = wpe_json_at(v, i);
        if (wpe_json_type(n) != WPE_JSON_NUMBER || !isfinite(wpe_json_number(n, 0.0))) return false;
        out->v[i] = (float)wpe_json_number(n, 0.0);
    }
    return true;
}

static void wpe__write_vec3_value(WPE_JsonWriter* w, WPE_Vec3 v);

/* A corner index argument: 0..7 (bits: +X, +Y, +Z of the entity's own box). */
static WPE_Result wpe__corner_arg(wpe__Call* call, const char* key, int* out) {
    const WPE_JsonValue* v = wpe_json_get(call->args, key);
    const double corner = wpe_json_number(v, -1.0);
    if (wpe_json_type(v) != WPE_JSON_NUMBER || !(corner >= 0.0 && corner <= 7.0) || corner != floor(corner))
        return wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                         "\"%s\" is a corner from 0 to 7 (bit 1: +X, 2: +Y, 4: +Z of the box)", key);
    *out = (int)corner;
    return WPE_RESULT_OK;
}

/* Moves an entity (translation only) so that a corner of its box lands on a corner of another entity's box.
 * Boxes are the entities' mesh bounds (with their children's) in their own space, so they turn and scale with
 * them: a flat tile's corner meets a sloped tile's exactly. */
static WPE_Result wpe__cmd_snap_corner(wpe__Call* call) {
    WPE_Ecs* ecs = wpe__ecs(call);
    WPE_Entity e = wpe_editor_selection(call->editor), target = WPE_ENTITY_NULL;
    WPE_Result result = WPE_RESULT_OK;
    if (wpe_json_get(call->args, "id")) result = wpe__entity_arg(call, "id", &e);
    if (result == WPE_RESULT_OK) result = wpe__entity_arg(call, "target", &target);
    int corner = 0, target_corner = 0;
    if (result == WPE_RESULT_OK) result = wpe__corner_arg(call, "corner", &corner);
    if (result == WPE_RESULT_OK) result = wpe__corner_arg(call, "target_corner", &target_corner);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    if (e == WPE_ENTITY_NULL)
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "select an entity or give \"id\""));
    if (e == target || wpe_scene_is_ancestor(ecs, e, target))
        return wpe__null(call,
                         wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG,
                                   "the target is the entity itself or one of its children (it would move "
                                   "along)"));
    WPE_Transform* t = wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM);
    WPE_Vec3 from[8], to[8];
    if (!t || !wpe__editor_box_corners(ecs, e, from))
        return wpe__null(
            call, wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND,
                            "entity %u has no box (no transform, or no mesh in it or its children)", e));
    if (!wpe__editor_box_corners(ecs, target, to))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND,
                                         "target %u has no box (no mesh in it or its children)", target));
    /* The world move, in the parent's space (the transform is the parent's). */
    const WPE_Vec3 delta = wpe_vec3_sub(to[target_corner], from[corner]);
    WPE_Mat4 to_parent = wpe_mat4_identity();
    const WPE_Entity parent = wpe_scene_get_parent(ecs, e);
    WPE_Mat4 parent_world;
    if (parent && (!wpe_scene_compute_world_matrix(ecs, parent, &parent_world) ||
                   !wpe_mat4_inverse(&parent_world, &to_parent)))
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE,
                                         "entity %u's parent has no usable transform (a zero scale?)", e));
    result = wpe__editor_begin_change(call->editor);
    if (result != WPE_RESULT_OK) return wpe__null(call, result);
    t = wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM); /* (Re-fetched after the snapshot.) */
    t->position = wpe_vec3_add(t->position, wpe_mat4_transform_dir(&to_parent, delta));
    wpe_json_write_object_begin(call->w);
    wpe_json_write_key(call->w, "position");
    wpe__write_vec3_value(call->w, t->position);
    wpe_json_write_key(call->w, "moved");
    wpe__write_vec3_value(call->w, delta);
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

static void wpe__write_vec3_value(WPE_JsonWriter* w, WPE_Vec3 v) {
    wpe_json_write_array_begin(w, true);
    for (int i = 0; i < 3; ++i)
        wpe_json_write_number(w, v.v[i]);
    wpe_json_write_array_end(w);
}

/* The scene's grid, current with the edits (built if needed); NULL (and an error) when there is none. */
static const WPE_NavGrid* wpe__nav_grid(wpe__Call* call) {
    wpe__editor_nav_current(call->editor);
    const WPE_NavGrid* grid = wpe_engine_nav_grid(call->editor->engine);
    if (!grid)
        wpe__fail(call, WPE_RESULT_ERROR_NOT_FOUND,
                  "the scene has no navigation grid: it needs static colliders to walk on (see the log)");
    return grid;
}

static WPE_Result wpe__write_nav_info(wpe__Call* call, const WPE_NavGrid* grid, double build_ms) {
    const WPE_NavGridInfo info = wpe_nav_grid_info(grid);
    WPE_JsonWriter* w = call->w;
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "width");
    wpe_json_write_integer(w, info.width);
    wpe_json_write_key(w, "depth");
    wpe_json_write_integer(w, info.depth);
    wpe_json_write_key(w, "cells");
    wpe_json_write_integer(w, info.cell_count);
    wpe_json_write_key(w, "islands");
    wpe_json_write_integer(w, info.island_count);
    wpe_json_write_key(w, "max_layers");
    wpe_json_write_integer(w, info.max_layers);
    wpe_json_write_key(w, "memory");
    wpe_json_write_integer(w, (int64_t)info.memory);
    wpe_json_write_key(w, "origin");
    wpe__write_vec3_value(w, info.origin);
    wpe_json_write_key(w, "bounds_max");
    wpe__write_vec3_value(w, info.settings.bounds_max);
    if (build_ms >= 0.0) {
        wpe_json_write_key(w, "build_ms");
        wpe_json_write_number(w, build_ms);
    }
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}

static WPE_Result wpe__cmd_nav_info(wpe__Call* call) {
    const WPE_NavGrid* grid = wpe__nav_grid(call);
    return grid ? wpe__write_nav_info(call, grid, -1.0) : wpe__null(call, WPE_RESULT_ERROR_NOT_FOUND);
}

static WPE_Result wpe__cmd_nav_rebuild(wpe__Call* call) {
    WPE_Editor* editor = call->editor;
    if (editor->mode != WPE_EDITOR_EDIT)
        return wpe__null(call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_STATE, "stop play mode first"));
    wpe_engine_invalidate_nav_grid(editor->engine);
    editor->nav_changes = editor->changes;
    const double start = wpe_platform_time_seconds();
    const WPE_NavGrid* grid = wpe__nav_grid(call);
    const double build_ms = (wpe_platform_time_seconds() - start) * 1000.0;
    return grid ? wpe__write_nav_info(call, grid, build_ms) : wpe__null(call, WPE_RESULT_ERROR_NOT_FOUND);
}

static WPE_Result wpe__cmd_nav_path(wpe__Call* call) {
    WPE_Editor* editor = call->editor;
    if (wpe_json_bool(wpe_json_get(call->args, "clear"), false))
        return wpe__null(call, wpe__editor_set_nav_probe(editor, NULL, 0));
    WPE_Vec3 from, to;
    if (!wpe__vec3_value(wpe_json_get(call->args, "from"), &from) ||
        !wpe__vec3_value(wpe_json_get(call->args, "to"), &to))
        return wpe__null(
            call, wpe__fail(call, WPE_RESULT_ERROR_INVALID_ARG, "\"from\" and \"to\" are [x, y, z] points"));
    if (!wpe__nav_grid(call)) return wpe__null(call, WPE_RESULT_ERROR_NOT_FOUND);
    WPE_NavSystem* nav = wpe_engine_navigation(editor->engine);
    WPE_NavPathOptions options = wpe_nav_path_options_default();
    options.allow_partial = wpe_json_bool(wpe_json_get(call->args, "partial"), false);
    options.raw = wpe_json_bool(wpe_json_get(call->args, "raw"), false);
    options.search_radius = (float)wpe_json_number(wpe_json_get(call->args, "radius"), options.search_radius);
    if (wpe_json_bool(wpe_json_get(call->args, "obstacles"), true))
        options.blockers = wpe_nav_system_blockers(nav);
    WPE_NavPath path;
    const WPE_Result result = wpe_nav_find_path(wpe_nav_system_query(nav), from, to, &options, &path);
    if (result != WPE_RESULT_OK) {
        (void)wpe__editor_set_nav_probe(editor, NULL, 0);
        return wpe__null(call,
                         wpe__fail(call, result,
                                   result == WPE_RESULT_ERROR_NOT_FOUND
                                       ? "no path: an end is off the walkable area, or nothing connects them "
                                         "(try \"partial\": true)"
                                       : "the path search failed"));
    }
    if (wpe_json_bool(wpe_json_get(call->args, "show"), true)) {
        const WPE_Result shown = wpe__editor_set_nav_probe(editor, path.points, path.count);
        if (shown != WPE_RESULT_OK) return wpe__null(call, shown);
    }
    WPE_JsonWriter* w = call->w;
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "points");
    wpe_json_write_array_begin(w, false);
    for (uint32_t i = 0; i < path.count; ++i)
        wpe__write_vec3_value(w, path.points[i]);
    wpe_json_write_array_end(w);
    wpe_json_write_key(w, "length");
    wpe_json_write_number(w, path.length);
    wpe_json_write_key(w, "partial");
    wpe_json_write_bool(w, path.partial);
    wpe_json_write_key(w, "visited");
    wpe_json_write_integer(w, path.visited);
    wpe_json_write_object_end(w);
    return WPE_RESULT_OK;
}
static const struct {
    const char* name;
    WPE_Result (*fn)(wpe__Call* call);
    const char* usage;
} wpe__commands[] = {
    {"help", wpe__cmd_help, "{} -> the command list"},
    {"status", wpe__cmd_status,
     "{} -> project, scene, mode, dirty, selection (the primary), selected (all, primary last), counts"},
    {"update_skill", wpe__cmd_update_skill,
     "{} -> {was: \"missing\"|\"outdated\"|\"current\", skill_id, path}: install or refresh the project's "
     "willpowerengine Claude skill (.claude/skills/willpowerengine, with its docs) to this engine's"},
    {"stats", wpe__cmd_stats,
     "{} -> the last frame's times (ms), draws, triangles, entities, memory, and profile: [{name, kind, ms, "
     "average_ms, peak_ms, calls}] (the engine's stages, scripts and sections; from the frames after the "
     "first "
     "stats)"},
    {"project", wpe__cmd_project, "{} -> project.json settings"},
    {"list_entities", wpe__cmd_list_entities, "{} -> [{id, name, parent, components}]"},
    {"get_entity", wpe__cmd_get_entity, "{id} -> the entity in the scene-file schema (ids are handles)"},
    {"create_entity", wpe__cmd_create_entity, "{entity: {name, parent, transform, mesh, ...}} -> id"},
    {"duplicate_entity", wpe__cmd_duplicate_entity,
     "{id} -> id of the copy (with its children); {ids} -> the copies' ids (one undo step; they become the "
     "selection)"},
    {"delete_entity", wpe__cmd_delete_entity, "{id} or {ids} (with their children; one undo step)"},
    {"set_component", wpe__cmd_set_component,
     "{id, component, value} -> the entity (replaces the component)"},
    {"remove_component", wpe__cmd_remove_component, "{id, component}"},
    {"set_parent", wpe__cmd_set_parent,
     "{id, parent: id|null, keep_world = true, index?}: index places it among the parent's children (0 = "
     "first; default last). {ids, ...} moves several (in the order given, from index on; one undo step)"},
    {"set_sibling_index", wpe__cmd_set_sibling_index,
     "{id, index}: moves a child among its siblings (0 = first, past the end = last); child order is the "
     "UI's "
     "draw order (later on top). Roots can't move"},
    {"get_script_properties", wpe__cmd_get_script_properties,
     "{id} -> [{name, value, default?}]: the declared properties (with defaults), then the other set ones"},
    {"set_script_property", wpe__cmd_set_script_property,
     "{id, name, value: number|bool|string|[x,y,z]|null} -> the entity (null removes, or resets a declared "
     "one)"},
    {"save_prefab", wpe__cmd_save_prefab,
     "{id, path}: save the entity and its descendants as a prefab file; they become an instance of it"},
    {"apply_prefab", wpe__cmd_apply_prefab,
     "{id}: write the instance (any member's id) into its prefab -> {path, reloaded}"},
    {"revert_prefab", wpe__cmd_revert_prefab,
     "{id, component?}: revert one component of a member, or (no component) rebuild the instance -> root id"},
    {"unpack_prefab", wpe__cmd_unpack_prefab, "{id}: make the instance plain entities"},
    {"select", wpe__cmd_select,
     "{id|null, add = false, toggle = false} or {ids, add = false} -> the selected ids (the last is the "
     "primary: the gizmo's pivot and the inspector's entity)"},
    {"get_environment", wpe__cmd_get_environment, "{} -> the scene environment"},
    {"set_environment", wpe__cmd_set_environment, "{value: {...}} (merged) -> the environment"},
    {"get_view", wpe__cmd_get_view,
     "{} -> {grid, grid_spacing, physics, icons, gizmo, gizmo_space, hot_reload, snap, snap_move, "
     "snap_rotate, snap_scale, mode: \"2d\"|\"3d\", snap_ui, navigation}"},
    {"set_view", wpe__cmd_set_view, "{value: {...}} (merged; not saved or undone) -> the view"},
    {"new_scene", wpe__cmd_new_scene, "{discard = false} (refused with unsaved changes unless discard)"},
    {"load_scene", wpe__cmd_load_scene,
     "{path, discard = false} (refused with unsaved changes unless discard)"},
    {"save_scene", wpe__cmd_save_scene, "{path?} (asset path; default: the open scene)"},
    {"undo", wpe__cmd_undo, "{} (entity ids change)"},
    {"redo", wpe__cmd_redo, "{} (entity ids change)"},
    {"play", wpe__cmd_play, "{} (also resumes)"},
    {"pause", wpe__cmd_pause, "{}"},
    {"stop", wpe__cmd_stop, "{} (restores the scene as it was before play)"},
    {"play_network", wpe__cmd_play_network,
     "{\"clients\": 1..3, \"headless\"?, \"latency_ms\"?, \"jitter_ms\"?, \"loss\"?: 0..0.9} (plays the "
     "saved "
     "scene as the host; each client is a wpe_runtime that joins; stop ends them)"},
    {"net_status", wpe__cmd_net_status, "{} (the multiplayer game: session, players with pings, clients)"},
    {"net_wait", wpe__cmd_net_wait, "{\"players\": n, \"timeout\"?: seconds} (runs frames until n players)"},
    {"release_mouse", wpe__cmd_release_mouse,
     "{}: free the mouse the game captured (the game can capture it again)"},
    {"frames", wpe__cmd_frames, "{count = 1, dt = 1/60}: run frames"},
    {"screenshot", wpe__cmd_screenshot, "{path, target = \"game\"|\"editor\"}"},
    {"camera", wpe__cmd_camera, "{position: [x,y,z], target: [x,y,z]}: place the editor camera"},
    {"focus", wpe__cmd_focus, "{id = selection}: frame the entity and its children -> {position, target}"},
    {"nav_info", wpe__cmd_nav_info,
     "{} -> {width, depth, cells, islands, max_layers, memory, origin, bounds_max}: the scene's navigation "
     "grid, "
     "rebuilt if the scene changed"},
    {"nav_rebuild", wpe__cmd_nav_rebuild,
     "{} -> nav_info's result and build_ms: build the navigation grid now"},
    {"nav_path", wpe__cmd_nav_path,
     "{from: [x,y,z], to: [x,y,z], partial = false, raw = false, radius = 1, obstacles = true, show = true} "
     "-> {points, length, partial, visited}: a path on the grid (shown in the viewport until {clear: true})"},
    {"fit_ui_image", wpe__cmd_fit_ui_image,
     "{id = selection, scale = 1}: size a sprite UI element to its image (or source region) times scale, "
     "centered where it is, anchors at one point, on whole pixels -> the entity"},
    {"snap_corner", wpe__cmd_snap_corner,
     "{id = selection, corner, target, target_corner}: move the entity so a corner of its box (0..7; bit 1 "
     "+X, 2 +Y, 4 +Z, in its own space: boxes turn with entities) lands on one of the target's -> {position, "
     "moved}"},
    {"fit_collider", wpe__cmd_fit_collider,
     "{id = selection}: size the collider (a new box if none) to the meshes of the entity and its children "
     "-> "
     "the entity"},
    {"run_lua", wpe__cmd_run_lua, "{code}: run Luau with the wpe API (undoable)"},
    {"list_assets", wpe__cmd_list_assets, "{prefix?} -> asset paths"},
    {"asset_references", wpe__cmd_asset_references,
     "{path} -> [paths]: the scenes, prefabs, scripts and JSON files that name the asset"},
    {"delete_asset", wpe__cmd_delete_asset,
     "{path}: delete a project file (not the open scene or project.json)"},
    {"duplicate_asset", wpe__cmd_duplicate_asset,
     "{path, to?} -> {path}: copy a file (default: name_copy.ext)"},
    {"rename_asset", wpe__cmd_rename_asset,
     "{path, to, update_references = true} -> {updated}: rename or move a file; the files naming it and the "
     "open scene (with its undo steps) follow"},
    {"read_file", wpe__cmd_read_file,
     "{path} -> {text}: a text asset (.luau, .json, .scene, .prefab, .prim, ...)"},
    {"write_file", wpe__cmd_write_file,
     "{path, text}: save a script (.luau) into the project (reloaded at once with hot reload on)"},
    {"new_script", wpe__cmd_new_script,
     "{path, template = \"behavior\"|\"physics\"|\"ui\"|\"module\"} -> {path}: a script from a template, "
     "opened in the Script panel (refused when the file exists)"},
    {"neutral_lut", wpe__cmd_neutral_lut,
     "{path, size = 32} -> {path}: write a neutral color grading LUT (size*size by size pixels) to grade in "
     "an image editor (refused when the file exists)"},
    {"reload_assets", wpe__cmd_reload_assets,
     "{} -> {reloaded}: load again the models, images and sounds whose files changed (in edit mode the scene "
     "is rebuilt to show them; ids change). Hot reload does it twice a second, and play always does"},
    {"check_script", wpe__cmd_check_script,
     "{text} -> {ok, line?, message?}: compile Luau without running it"},
    {"open_script", wpe__cmd_open_script,
     "{path, line = 0, column = 0}: show a script in the editor's Script panel (the cursor at line:column)"},
    {"export", wpe__cmd_export, "{output, runtime?} -> {files, bytes}"},
    {"log", wpe__cmd_log, "{count = 50} -> recent log lines"},
    {"clear_log", wpe__cmd_clear_log, "{}: hide the lines logged so far (the console's clear, cls, clr)"},
    {"quit", wpe__cmd_quit,
     "{discard = false} close the editor window (refused with unsaved changes unless discard)"},
};

static WPE_Result wpe__cmd_help(wpe__Call* call) {
    wpe_json_write_object_begin(call->w);
    for (size_t i = 0; i < sizeof wpe__commands / sizeof wpe__commands[0]; ++i) {
        wpe_json_write_key(call->w, wpe__commands[i].name);
        wpe_json_write_string(call->w, wpe__commands[i].usage);
    }
    wpe_json_write_object_end(call->w);
    return WPE_RESULT_OK;
}

WPE_Result wpe_editor_execute_value(WPE_Editor* editor, const WPE_JsonValue* command, WPE_JsonWriter* reply) {
    if (!editor || !command || !reply) return WPE_RESULT_ERROR_NULL_ARG;
    const uint64_t log_start = wpe__editor_log_position(editor);
    wpe__Call call = {.editor = editor, .args = command, .w = reply};
    const char* name = wpe_json_string(wpe_json_get(command, "cmd"));
    wpe_json_write_object_begin(reply);
    wpe_json_write_key(reply, "result");
    WPE_Result result = WPE_RESULT_ERROR_INVALID_ARG;
    bool found = false;
    const uint64_t changes_before = editor->changes;
    /* {"coalesce": key}: edits with the same key in a row form one undo step (e.g. a slider drag). */
    editor->coalesce_next = wpe_json_string(wpe_json_get(command, "coalesce"));
    if (!editor->coalesce_next) editor->last_coalesce[0] = '\0';
    for (size_t i = 0; name && i < sizeof wpe__commands / sizeof wpe__commands[0] && !found; ++i) {
        if (strcmp(wpe__commands[i].name, name) != 0) continue;
        found = true;
        result = wpe__commands[i].fn(&call);
    }
    /* Failed edits leave no undo step: they changed nothing (run_lua restores what it changed itself). */
    if (found && result != WPE_RESULT_OK && editor->changes != changes_before && strcmp(name, "run_lua") != 0)
        wpe__editor_abort_change(editor, false);
    editor->coalesce_next = NULL;
    if (!found) {
        wpe_json_write_null(reply);
        wpe__fail(&call, WPE_RESULT_ERROR_INVALID_ARG,
                  wpe_json_type(command) != WPE_JSON_OBJECT ? "a command is a JSON object"
                  : name                                    ? "unknown command (\"help\" lists them)"
                                                            : "\"cmd\" is required");
    }
    wpe_json_write_key(reply, "ok");
    wpe_json_write_bool(reply, result == WPE_RESULT_OK);
    if (result != WPE_RESULT_OK) {
        wpe_json_write_key(reply, "error");
        wpe_json_write_string(reply, call.error[0] ? call.error : wpe_result_to_string(result));
    }
    wpe_json_write_key(reply, "log");
    wpe_json_write_array_begin(reply, false);
    wpe__editor_log_since(editor, log_start, 64, wpe__write_warning, reply);
    wpe_json_write_array_end(reply);
    wpe_json_write_object_end(reply);
    return result;
}

WPE_Result wpe_editor_execute(WPE_Editor* editor, const char* command, size_t size, WPE_JsonWriter* reply) {
    if (!editor || !command || !reply) return WPE_RESULT_ERROR_NULL_ARG;
    WPE_JsonDocument* doc = NULL;
    WPE_JsonError error;
    const WPE_Result parsed = wpe_json_parse(command, size, &doc, &error);
    if (parsed != WPE_RESULT_OK) {
        wpe_json_write_object_begin(reply);
        wpe_json_write_key(reply, "result");
        wpe_json_write_null(reply);
        wpe_json_write_key(reply, "ok");
        wpe_json_write_bool(reply, false);
        wpe_json_write_key(reply, "error");
        char message[192];
        snprintf(message, sizeof message, "invalid JSON at %u:%u: %s", error.line, error.column,
                 error.message);
        wpe_json_write_string(reply, message);
        wpe_json_write_object_end(reply);
        return parsed;
    }
    const WPE_Result result = wpe_editor_execute_value(editor, wpe_json_root(doc), reply);
    wpe_json_free(doc);
    return result;
}
