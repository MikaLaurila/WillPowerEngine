#include "wpe_test.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "core/alloc.h"
#include "editor/api_docs.h"
#include "editor/editor.h"
#include "editor/editor_internal.h"
#include "editor/editor_ui.h"
#include "engine/engine.h"
#include "graphics/env_zone.h"
#include "platform/platform.h"
#include "scene/scene.h"
#include "script/script.h"

#define ROOT "editor_scratch"

/* Whether `size` bytes of `data` contain `needle`. */
static bool memmem_safe(const void* data, size_t size, const char* needle) {
    const size_t length = strlen(needle);
    for (size_t i = 0; i + length <= size; ++i)
        if (memcmp((const char*)data + i, needle, length) == 0) return true;
    return false;
}

static void write_text(const char* path, const char* text) {
    WPE_File* file = NULL;
    WPE_TEST_ASSERT_OK(wpe_file_open(path, true, &file));
    WPE_TEST_ASSERT_OK(wpe_file_write(file, text, strlen(text)));
    WPE_TEST_ASSERT_OK(wpe_file_close(file));
}

static void write_project(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/project/scenes"));
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/project/meshes"));
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/project/scripts"));
    write_text(ROOT "/project/project.json", "{\"format\": \"wpe.project\", \"version\": 1, \"name\": \"Edit "
                                             "me\", \"start_scene\": \"scenes/start.scene\","
                                             " \"display\": {\"width\": 64, \"height\": 48}}");
    write_text(ROOT "/project/meshes/box.prim", "{\"shape\": \"box\", \"color\": [1, 0, 0]}");
    write_text(ROOT "/project/scripts/mover.luau",
               "local M = {}\nfunction M:on_update(dt) wpe.set_position(self.entity, "
               "wpe.get_position(self.entity) + "
               "vector.create(0, 1, 0)) end\nreturn M\n");
    write_text(
        ROOT "/project/scenes/start.scene",
        "{\"format\": \"wpe.scene\", \"version\": 1, \"camera\": 1, \"entities\": [\n"
        " {\"id\": 1, \"name\": \"camera\", \"transform\": {\"position\": [0, 2, 8]}, \"camera\": {}},\n"
        " {\"id\": 2, \"name\": \"box\", \"mesh\": {\"model\": \"meshes/box.prim\"}, \"transform\": {},\n"
        "  \"script\": {\"path\": \"scripts/mover.luau\"}}]}\n");
}

/* Runs a command; returns the parsed reply (free with wpe_json_free) and asserts "ok" == expect_ok. */
static WPE_JsonDocument* run(WPE_Editor* editor, const char* command, bool expect_ok) {
    WPE_JsonWriter* writer = NULL;
    WPE_TEST_ASSERT_OK(wpe_json_writer_create(&writer));
    const WPE_Result result = wpe_editor_execute(editor, command, strlen(command), writer);
    const char* text = NULL;
    size_t size = 0;
    WPE_TEST_ASSERT_OK(wpe_json_writer_finish(writer, &text, &size));
    WPE_JsonDocument* reply = NULL;
    WPE_TEST_ASSERT_OK(wpe_json_parse(text, size, &reply, NULL));
    const bool ok = wpe_json_bool(wpe_json_get(wpe_json_root(reply), "ok"), false);
    WPE_TEST_ASSERT_MSG(ok == expect_ok && (result == WPE_RESULT_OK) == ok, "%s -> %s", command, text);
    wpe_json_writer_destroy(writer);
    return reply;
}

static const WPE_JsonValue* result_of(const WPE_JsonDocument* reply) {
    return wpe_json_get(wpe_json_root(reply), "result");
}

static void run_ok(WPE_Editor* editor, const char* command) {
    wpe_json_free(run(editor, command, true));
}

static uint32_t entity_count(WPE_Editor* editor) {
    WPE_JsonDocument* reply = run(editor, "{\"cmd\": \"list_entities\"}", true);
    const uint32_t count = wpe_json_count(result_of(reply));
    wpe_json_free(reply);
    return count;
}

static WPE_Editor* open_editor(void) {
    write_project();
    WPE_Editor* editor = NULL;
    WPE_TEST_ASSERT_OK(wpe_editor_create(
        &(WPE_EditorDesc){.project_dir = ROOT "/project", .no_audio_device = true, .workers = 2}, &editor));
    return editor;
}

static void test_editor_opens_project_in_edit_mode(void) {
    WPE_Editor* editor = open_editor();
    WPE_TEST_ASSERT_EQ_INT(WPE_EDITOR_EDIT, wpe_editor_mode(editor));
    WPE_TEST_ASSERT_EQ_STR("scenes/start.scene", wpe_editor_scene_path(editor));
    WPE_TEST_ASSERT_EQ_UINT(2, entity_count(editor)); /* The editor camera is not listed. */
    WPE_JsonDocument* status = run(editor, "{\"cmd\": \"status\"}", true);
    WPE_TEST_ASSERT_EQ_STR("edit", wpe_json_string(wpe_json_get(result_of(status), "mode")));
    wpe_json_free(status);
    WPE_JsonDocument* help = run(editor, "{\"cmd\": \"help\"}", true);
    WPE_TEST_ASSERT(wpe_json_get(result_of(help), "set_component") != NULL);
    wpe_json_free(help);
    /* Edit mode does not run scripts: the box stays put. */
    for (int i = 0; i < 3; ++i)
        WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_JsonDocument* list = run(editor, "{\"cmd\": \"list_entities\"}", true);
    const WPE_JsonValue* box = NULL;
    for (uint32_t i = 0; i < wpe_json_count(result_of(list)); ++i) {
        const WPE_JsonValue* e = wpe_json_at(result_of(list), i);
        if (strcmp(wpe_json_string(wpe_json_get(e, "name")), "box") == 0) box = e;
    }
    WPE_TEST_ASSERT(box != NULL);
    const WPE_Entity id = (WPE_Entity)wpe_json_number(wpe_json_get(box, "id"), 0);
    const WPE_Transform* t =
        wpe_ecs_get_component(wpe_engine_ecs(wpe_editor_engine(editor)), id, WPE_COMP_TRANSFORM);
    WPE_TEST_ASSERT_NEAR(0.0, t->position.y, 0.0);
    wpe_json_free(list);
    wpe_editor_destroy(editor);
}

static void test_editor_edits_with_undo_and_redo(void) {
    WPE_Editor* editor = open_editor();
    WPE_JsonDocument* created =
        run(editor,
            "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"lamp\", \"transform\": "
            "{\"position\": [1, 2, 3]}, \"light\": {\"type\": \"point\"}}}",
            true);
    const WPE_Entity lamp = (WPE_Entity)wpe_json_number(result_of(created), 0);
    wpe_json_free(created);
    WPE_TEST_ASSERT_EQ_UINT(lamp, wpe_editor_selection(editor));
    WPE_TEST_ASSERT_EQ_UINT(3, entity_count(editor));
    WPE_TEST_ASSERT(wpe_editor_dirty(editor));

    char command[512];
    snprintf(
        command, sizeof command,
        "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"light\", \"value\": {\"type\": \"spot\", "
        "\"intensity\": 4}}",
        lamp);
    WPE_JsonDocument* updated = run(editor, command, true);
    WPE_TEST_ASSERT_EQ_STR("spot",
                           wpe_json_string(wpe_json_get(wpe_json_get(result_of(updated), "light"), "type")));
    wpe_json_free(updated);

    /* A bad value fails with the loader's message in the reply's log, and changes nothing. */
    wpe_log_set_stderr_enabled(false);
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"light\", \"value\": {\"type\": "
             "\"laser\"}}",
             lamp);
    WPE_JsonDocument* failed = run(editor, command, false);
    const WPE_JsonValue* log = wpe_json_get(wpe_json_root(failed), "log");
    WPE_TEST_ASSERT(wpe_json_count(log) >= 1 &&
                    strstr(wpe_json_string(wpe_json_at(log, 0)), "laser") != NULL);
    wpe_json_free(failed);
    wpe_json_free(run(editor, "{\"cmd\": \"get_entity\", \"id\": 12345}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"no_such_command\"}", false));
    wpe_json_free(run(editor, "{\"cmd\": ", false));
    wpe_json_free(run(editor, "[1]", false));
    wpe_log_set_stderr_enabled(true);

    /* stats: the last frame's costs and the scene's size. */
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 2}");
    WPE_JsonDocument* stats = run(editor, "{\"cmd\": \"stats\"}", true);
    WPE_JsonDocument* status = run(editor, "{\"cmd\": \"status\"}", true);
    WPE_TEST_ASSERT(wpe_json_number(wpe_json_get(result_of(stats), "frame_ms"), -1) > 0.0);
    WPE_TEST_ASSERT(wpe_json_number(wpe_json_get(result_of(stats), "render_ms"), -1) >= 0.0);
    WPE_TEST_ASSERT(wpe_json_number(wpe_json_get(result_of(stats), "memory_bytes"), 0) > 0.0);
    WPE_TEST_ASSERT_NEAR(wpe_json_number(wpe_json_get(result_of(status), "entities"), -1),
                         wpe_json_number(wpe_json_get(result_of(stats), "entities"), -2), 0);
    wpe_json_free(stats);
    wpe_json_free(status);

    /* clear_log hides what was logged so far; later lines still show. */
    WPE_JsonDocument* lines = run(editor, "{\"cmd\": \"log\"}", true);
    WPE_TEST_ASSERT(wpe_json_count(result_of(lines)) > 0);
    wpe_json_free(lines);
    run_ok(editor, "{\"cmd\": \"clear_log\"}");
    lines = run(editor, "{\"cmd\": \"log\"}", true);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_json_count(result_of(lines)));
    wpe_json_free(lines);
    wpe_log_info("after the clear");
    lines = run(editor, "{\"cmd\": \"log\"}", true);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_json_count(result_of(lines)));
    WPE_TEST_ASSERT(strstr(wpe_json_string(wpe_json_at(result_of(lines), 0)), "after the clear") != NULL);
    wpe_json_free(lines);

    snprintf(command, sizeof command, "{\"cmd\": \"duplicate_entity\", \"id\": %u}", lamp);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(4, entity_count(editor));
    snprintf(command, sizeof command, "{\"cmd\": \"delete_entity\", \"id\": %u}", lamp);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(3, entity_count(editor));
    run_ok(editor, "{\"cmd\": \"run_lua\", \"code\": \"wpe.spawn('from lua')\"}");
    WPE_TEST_ASSERT_EQ_UINT(4, entity_count(editor));

    /* Undo walks back through every change; redo forward again. */
    WPE_TEST_ASSERT_EQ_UINT(5, wpe_editor_undo_count(editor));
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT_EQ_UINT(3, entity_count(editor)); /* Lua's entity is gone. */
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT_EQ_UINT(4, entity_count(editor)); /* The lamp is back. */
    run_ok(editor, "{\"cmd\": \"undo\"}");
    run_ok(editor, "{\"cmd\": \"undo\"}");
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT_EQ_UINT(2, entity_count(editor));
    wpe_json_free(run(editor, "{\"cmd\": \"undo\"}", false)); /* Nothing left. */
    WPE_TEST_ASSERT_EQ_UINT(5, wpe_editor_redo_count(editor));
    run_ok(editor, "{\"cmd\": \"redo\"}");
    WPE_TEST_ASSERT_EQ_UINT(3, entity_count(editor));
    wpe_editor_destroy(editor);
}

/* duplicate_entity copies the children too, as one undo step, and selects the copy. */
static void test_editor_duplicate_copies_children(void) {
    WPE_Editor* editor = open_editor();
    WPE_JsonDocument* created =
        run(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"tree\"}}", true);
    const WPE_Entity tree = (WPE_Entity)wpe_json_number(result_of(created), 0);
    wpe_json_free(created);
    char command[256];
    snprintf(command, sizeof command,
             "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"leaves\", \"parent\": %u}}", tree);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(4, entity_count(editor));
    snprintf(command, sizeof command, "{\"cmd\": \"duplicate_entity\", \"id\": %u}", tree);
    WPE_JsonDocument* reply = run(editor, command, true);
    const WPE_Entity copy = (WPE_Entity)wpe_json_number(result_of(reply), 0);
    wpe_json_free(reply);
    WPE_TEST_ASSERT(copy != tree);
    WPE_TEST_ASSERT_EQ_UINT(copy, wpe_editor_selection(editor));
    WPE_TEST_ASSERT_EQ_UINT(6, entity_count(editor));
    const WPE_Hierarchy* h =
        wpe_ecs_get_component(wpe_engine_ecs(wpe_editor_engine(editor)), copy, WPE_COMP_HIERARCHY);
    WPE_TEST_ASSERT(h && h->child_count == 1);
    WPE_TEST_ASSERT_EQ_STR("leaves",
                           wpe_scene_get_name(wpe_engine_ecs(wpe_editor_engine(editor)), h->first_child));
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT_EQ_UINT(4, entity_count(editor));
    wpe_editor_destroy(editor);
}

static WPE_Entity create_named(WPE_Editor* editor, const char* name, WPE_Entity parent) {
    char command[256];
    if (parent) {
        snprintf(
            command, sizeof command,
            "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"%s\", \"parent\": %u, \"transform\": {}}}",
            name, parent);
    } else {
        snprintf(command, sizeof command,
                 "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"%s\", \"transform\": {}}}", name);
    }
    WPE_JsonDocument* reply = run(editor, command, true);
    const WPE_Entity e = (WPE_Entity)wpe_json_number(result_of(reply), 0);
    wpe_json_free(reply);
    return e;
}

/* The selection in order (primary last), as wpe_editor_selected gives it; returns the count. */
static uint32_t selected_of(WPE_Editor* editor, WPE_Entity out[8]) {
    const uint32_t count = wpe_editor_selected(editor, out, 8);
    WPE_TEST_ASSERT(count <= 8);
    return count;
}

/* select takes several entities: ids replace (or add to) the selection, add and toggle change it one at a
 * time, and the last selected is the primary. */
static void test_editor_multi_selection(void) {
    WPE_Editor* editor = open_editor();
    const WPE_Entity a = create_named(editor, "a", WPE_ENTITY_NULL);
    const WPE_Entity b = create_named(editor, "b", WPE_ENTITY_NULL);
    const WPE_Entity c = create_named(editor, "c", WPE_ENTITY_NULL);
    WPE_Entity got[8];
    char command[160];
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"ids\": [%u, %u, %u]}", a, c, a);
    WPE_JsonDocument* reply = run(editor, command, true);
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_json_count(result_of(reply))); /* Repeats count once. */
    wpe_json_free(reply);
    WPE_TEST_ASSERT_EQ_UINT(2, selected_of(editor, got));
    WPE_TEST_ASSERT(got[0] == a && got[1] == c);
    WPE_TEST_ASSERT_EQ_UINT(c, wpe_editor_selection(editor));
    WPE_TEST_ASSERT(!wpe_editor_is_selected(editor, b));

    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"id\": %u, \"add\": true}", b);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(3, selected_of(editor, got));
    WPE_TEST_ASSERT_EQ_UINT(b, wpe_editor_selection(editor));
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"id\": %u, \"add\": true}", a);
    run_ok(editor, command); /* Already selected: becomes the primary. */
    WPE_TEST_ASSERT_EQ_UINT(3, selected_of(editor, got));
    WPE_TEST_ASSERT(got[0] == c && got[1] == b && got[2] == a);

    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"id\": %u, \"toggle\": true}", a);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(2, selected_of(editor, got));
    WPE_TEST_ASSERT_EQ_UINT(b, wpe_editor_selection(editor));
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(a, wpe_editor_selection(editor));

    WPE_JsonDocument* status = run(editor, "{\"cmd\": \"status\"}", true);
    WPE_TEST_ASSERT_EQ_UINT(3, wpe_json_count(wpe_json_get(result_of(status), "selected")));
    WPE_TEST_ASSERT_EQ_UINT(a, (WPE_Entity)wpe_json_number(wpe_json_get(result_of(status), "selection"), 0));
    wpe_json_free(status);

    /* A plain select replaces it all; null clears it. */
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"id\": %u}", c);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(1, selected_of(editor, got));
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"ids\": [%u], \"add\": true}", b);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(2, selected_of(editor, got));
    run_ok(editor, "{\"cmd\": \"select\", \"id\": null}");
    WPE_TEST_ASSERT_EQ_UINT(0, selected_of(editor, got));
    WPE_TEST_ASSERT_EQ_UINT(WPE_ENTITY_NULL, wpe_editor_selection(editor));

    /* Bad lists change nothing. */
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"ids\": [%u, 99999]}", a);
    wpe_json_free(run(editor, command, false));
    wpe_json_free(run(editor, "{\"cmd\": \"select\", \"ids\": []}", false));
    WPE_TEST_ASSERT_EQ_UINT(0, selected_of(editor, got));

    /* Deleted entities drop out of the selection. */
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"ids\": [%u, %u]}", a, b);
    run_ok(editor, command);
    snprintf(command, sizeof command, "{\"cmd\": \"delete_entity\", \"id\": %u}", b);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(1, selected_of(editor, got));
    WPE_TEST_ASSERT_EQ_UINT(a, wpe_editor_selection(editor));
    wpe_editor_destroy(editor);
}

/* duplicate_entity and delete_entity take several entities as one undo step; a child listed with its parent
 * goes with it instead of being copied or deleted twice. */
static void test_editor_multi_duplicate_and_delete(void) {
    WPE_Editor* editor = open_editor();
    const WPE_Entity a = create_named(editor, "a", WPE_ENTITY_NULL);
    const WPE_Entity child = create_named(editor, "child", a);
    const WPE_Entity c = create_named(editor, "c", WPE_ENTITY_NULL);
    WPE_TEST_ASSERT_EQ_UINT(5, entity_count(editor));
    const uint32_t undo = wpe_editor_undo_count(editor);
    char command[160];
    snprintf(command, sizeof command, "{\"cmd\": \"duplicate_entity\", \"ids\": [%u, %u, %u]}", child, a, c);
    WPE_JsonDocument* reply = run(editor, command, true);
    const WPE_JsonValue* copies = result_of(reply);
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_json_count(copies));
    const WPE_Entity copy_a = (WPE_Entity)wpe_json_number(wpe_json_at(copies, 0), 0);
    const WPE_Entity copy_c = (WPE_Entity)wpe_json_number(wpe_json_at(copies, 1), 0);
    wpe_json_free(reply);
    WPE_TEST_ASSERT_EQ_UINT(8, entity_count(editor)); /* a with its child, and c. */
    WPE_TEST_ASSERT_EQ_UINT(undo + 1, wpe_editor_undo_count(editor));
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    WPE_TEST_ASSERT_EQ_STR("a", wpe_scene_get_name(ecs, copy_a));
    WPE_TEST_ASSERT_EQ_STR("c", wpe_scene_get_name(ecs, copy_c));
    WPE_Entity got[8];
    WPE_TEST_ASSERT_EQ_UINT(2, selected_of(editor, got)); /* The copies are the selection. */
    WPE_TEST_ASSERT(got[0] == copy_a && got[1] == copy_c);

    snprintf(command, sizeof command, "{\"cmd\": \"delete_entity\", \"ids\": [%u, %u, %u]}", child, a, c);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(5, entity_count(editor));
    WPE_TEST_ASSERT_EQ_UINT(undo + 2, wpe_editor_undo_count(editor));
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT_EQ_UINT(8, entity_count(editor));
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT_EQ_UINT(5, entity_count(editor));

    /* A bad id refuses the whole command without an undo step. */
    const uint32_t before = wpe_editor_undo_count(editor);
    wpe_json_free(run(editor, "{\"cmd\": \"delete_entity\", \"ids\": [99999]}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"duplicate_entity\", \"ids\": \"no\"}", false));
    WPE_TEST_ASSERT_EQ_UINT(before, wpe_editor_undo_count(editor));
    wpe_editor_destroy(editor);
}

static WPE_Entity id_of(WPE_Editor* editor, const char* name);

/* The editor UI, headless, driven with SDL mouse events. */
typedef struct UiRig {
    WPE_Editor* editor;
    WPE_EditorUi* ui;
    WPE_Renderer* renderer;
} UiRig;

static void rig_frames(UiRig* rig, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i)
        WPE_TEST_ASSERT_OK(wpe_editor_ui_frame(rig->ui, rig->renderer, 1.0f / 60.0f));
}

static void rig_mouse(UiRig* rig, Uint32 type, float x, float y) {
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    if (type == SDL_EVENT_MOUSE_MOTION) {
        e.motion.x = x;
        e.motion.y = y;
    } else {
        e.button.button = SDL_BUTTON_LEFT;
        e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.x = x;
        e.button.y = y;
    }
    wpe_editor_ui_handle_event(rig->ui, (const WPE_PlatformEvent*)&e);
    rig_frames(rig, 1);
}

static WPE_Vec3 position_of(WPE_Editor* editor, WPE_Entity e) {
    const WPE_Transform* t =
        wpe_ecs_get_component(wpe_engine_ecs(wpe_editor_engine(editor)), e, WPE_COMP_TRANSFORM);
    WPE_TEST_ASSERT(t != NULL);
    return t->position;
}

/* The topmost corner handle of the corner-snap gizmo (the far top corner; its exact color is only at handle
 * centers). */
static void topmost_handle(UiRig* rig, float* out_x, float* out_y) {
    rig_frames(rig, 2);
    const WPE_Framebuffer* fb = wpe_renderer_framebuffer(rig->renderer);
    for (uint32_t y = 0; y < fb->height; ++y)
        for (uint32_t x = 0; x < fb->width; ++x)
            if ((fb->color[y * fb->width + x] & 0xFFFFFFu) == 0xFAC850u) {
                *out_x = (float)x;
                *out_y = (float)y + 2.0f;
                return;
            }
    WPE_TEST_ASSERT_MSG(false, "no corner handle on screen");
}

/* Corner snap in the viewport: a's far top corner dragged onto b's, the same corner of an equal box 3 m to
 * the right, moves a onto b (one undo step). */
static void test_editor_corner_snap_drag(void) {
    UiRig rig = {.editor = open_editor()};
    WPE_TEST_ASSERT_OK(wpe_editor_ui_create(rig.editor, NULL, &rig.ui));
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 1280, .height = 720}, &rig.renderer));
    run_ok(rig.editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"a\", \"transform\": {\"euler\": [0, "
           "30, 0]}, \"mesh\": {\"model\": \"meshes/box.prim\"}}}");
    run_ok(rig.editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"b\", \"transform\": {\"position\": "
           "[3, 0.5, 0], \"euler\": [0, 30, 0]}, \"mesh\": {\"model\": \"meshes/box.prim\"}}}");
    const WPE_Entity a = id_of(rig.editor, "a"), b = id_of(rig.editor, "b");
    run_ok(rig.editor, "{\"cmd\": \"camera\", \"position\": [1.5, 3, 7], \"target\": [1.5, 0, 0]}");
    run_ok(rig.editor, "{\"cmd\": \"set_view\", \"value\": {\"gizmo\": \"corner\"}}");
    rig_frames(&rig, 2);
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, 298.0f, 37.0f); /* The Viewport tab (see the gizmo test). */
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, 298.0f, 37.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, 298.0f, 37.0f);
    char command[64];
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"id\": %u}", b);
    run_ok(rig.editor, command);
    float bx, by, ax, ay;
    topmost_handle(&rig, &bx, &by);
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"id\": %u}", a);
    run_ok(rig.editor, command);
    topmost_handle(&rig, &ax, &ay);
    const uint32_t undo = wpe_editor_undo_count(rig.editor);
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, ax, ay);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, ax, ay);
    for (int step = 1; step <= 4; ++step)
        rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, ax + (bx - ax) * (float)step / 4.0f,
                  ay + (by - ay) * (float)step / 4.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, bx, by);
    const WPE_Vec3 moved = position_of(rig.editor, a);
    WPE_TEST_ASSERT_NEAR(3.0, (double)moved.x, 1e-4);
    WPE_TEST_ASSERT_NEAR(0.5, (double)moved.y, 1e-4);
    WPE_TEST_ASSERT_NEAR(0.0, (double)moved.z, 1e-4);
    WPE_TEST_ASSERT_EQ_UINT(undo + 1, wpe_editor_undo_count(rig.editor));
    wpe_renderer_destroy(rig.renderer);
    wpe_editor_ui_destroy(rig.ui);
    wpe_editor_destroy(rig.editor);
}

/* Dragging the gizmo's X handle moves every selected entity by the same amount, as one undo step; a box
 * dragged over empty space selects what's inside it. */
static void test_editor_gizmo_moves_the_selection(void) {
    UiRig rig = {.editor = open_editor()};
    WPE_TEST_ASSERT_OK(wpe_editor_ui_create(rig.editor, NULL, &rig.ui));
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 1280, .height = 720}, &rig.renderer));
    run_ok(rig.editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"a\", \"transform\": "
                       "{\"position\": [0, 0, 1]}}}");
    run_ok(rig.editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"b\", \"transform\": "
                       "{\"position\": [2, 1, 0]}}}");
    const WPE_Entity a = id_of(rig.editor, "a"), b = id_of(rig.editor, "b");
    run_ok(rig.editor, "{\"cmd\": \"camera\", \"position\": [0, 3, 9], \"target\": [0, 0, 1]}");
    char command[128];
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"ids\": [%u, %u]}", b, a);
    run_ok(rig.editor, command); /* a is the primary: the gizmo sits on it. */
    rig_frames(&rig, 2);
    /* The Viewport tab, in front of the Script panel docked with it (the default layout at 1280x720). */
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, 298.0f, 37.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, 298.0f, 37.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, 298.0f, 37.0f);
    rig_frames(&rig, 2);

    /* The X handle's tip: the rightmost pixel in its red. */
    const WPE_Framebuffer* fb = wpe_renderer_framebuffer(rig.renderer);
    int tip_x = -1, tip_y = -1;
    for (uint32_t y = 0; y < fb->height; ++y)
        for (uint32_t x = 0; x < fb->width; ++x)
            if ((fb->color[y * fb->width + x] & 0xFFFFFFu) == 0xE64646u && (int)x > tip_x) {
                tip_x = (int)x;
                tip_y = (int)y;
            }
    WPE_TEST_ASSERT_MSG(tip_x > 0, "no gizmo handle on screen");
    const float gx = (float)tip_x - 2.0f, gy = (float)tip_y;
    const uint32_t undo = wpe_editor_undo_count(rig.editor);
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, gx, gy);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, gx, gy);
    for (int step = 1; step <= 4; ++step)
        rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, gx + 15.0f * (float)step, gy);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, gx + 60.0f, gy);
    const WPE_Vec3 pa = position_of(rig.editor, a), pb = position_of(rig.editor, b);
    WPE_TEST_ASSERT_MSG(pa.x > 0.2f, "a moved to %f", (double)pa.x);
    WPE_TEST_ASSERT_NEAR(2.0, (double)(pb.x - pa.x), 1e-4);
    WPE_TEST_ASSERT_NEAR(0.0, (double)pa.y, 1e-6);
    WPE_TEST_ASSERT_NEAR(1.0, (double)pa.z, 1e-6);
    WPE_TEST_ASSERT_NEAR(1.0, (double)pb.y, 1e-6);
    WPE_TEST_ASSERT_NEAR(0.0, (double)pb.z, 1e-6);
    WPE_TEST_ASSERT_EQ_UINT(undo + 1, wpe_editor_undo_count(rig.editor));
    run_ok(rig.editor, "{\"cmd\": \"undo\"}");
    const WPE_Entity a2 = id_of(rig.editor, "a"), b2 = id_of(rig.editor, "b");
    WPE_TEST_ASSERT_NEAR(0.0, (double)position_of(rig.editor, a2).x, 1e-6);
    WPE_TEST_ASSERT_NEAR(2.0, (double)position_of(rig.editor, b2).x, 1e-6);

    /* A box around both (the undo cleared the selection): from empty space up-left to down-right. */
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_editor_selected(rig.editor, NULL, 0));
    rig_frames(&rig, 1);
    const float cx = gx - 50.0f, cy = gy; /* About where a is. */
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, cx - 60.0f, cy - 140.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, cx - 60.0f, cy - 140.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, cx + 40.0f, cy - 40.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, cx + 200.0f, cy + 30.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, cx + 200.0f, cy + 30.0f);
    WPE_TEST_ASSERT(wpe_editor_is_selected(rig.editor, a2));
    WPE_TEST_ASSERT(wpe_editor_is_selected(rig.editor, b2));
    /* A click on empty space deselects. */
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, cx - 60.0f, cy - 140.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, cx - 60.0f, cy - 140.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, cx - 60.0f, cy - 140.0f);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_editor_selected(rig.editor, NULL, 0));

    wpe_renderer_destroy(rig.renderer);
    wpe_editor_ui_destroy(rig.ui);
    wpe_editor_destroy(rig.editor);
}

static void children_of(WPE_Editor* editor, WPE_Entity parent, char* out, size_t size);

/* Dragging a selected hierarchy row onto another entity moves the whole selection under it. */
static void test_editor_hierarchy_drag_moves_the_selection(void) {
    UiRig rig = {.editor = open_editor()};
    WPE_TEST_ASSERT_OK(wpe_editor_ui_create(rig.editor, NULL, &rig.ui));
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 1280, .height = 720}, &rig.renderer));
    /* Rows (default layout at 1280x720, 21 pixels apart): camera, box, a, b, target. */
    const WPE_Entity a = create_named(rig.editor, "a", WPE_ENTITY_NULL);
    const WPE_Entity b = create_named(rig.editor, "b", WPE_ENTITY_NULL);
    const WPE_Entity target = create_named(rig.editor, "target", WPE_ENTITY_NULL);
    char command[128];
    snprintf(command, sizeof command, "{\"cmd\": \"select\", \"ids\": [%u, %u]}", a, b);
    run_ok(rig.editor, command);
    rig_frames(&rig, 2);
    /* Pressing on a selected row keeps the selection (for a drag); a release without one selects it alone. */
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, 60.0f, 174.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, 60.0f, 174.0f);
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_editor_selected(rig.editor, NULL, 0));
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, 60.0f, 174.0f);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_editor_selected(rig.editor, NULL, 0));
    WPE_TEST_ASSERT_EQ_UINT(b, wpe_editor_selection(rig.editor));
    run_ok(rig.editor, command);
    rig_frames(&rig, 2);
    const uint32_t undo = wpe_editor_undo_count(rig.editor);
    rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, 60.0f, 153.0f);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_DOWN, 60.0f, 153.0f);
    for (int step = 1; step <= 6; ++step)
        rig_mouse(&rig, SDL_EVENT_MOUSE_MOTION, 60.0f, 153.0f + 7.0f * (float)step);
    rig_mouse(&rig, SDL_EVENT_MOUSE_BUTTON_UP, 60.0f, 195.0f);
    rig_frames(&rig, 1);
    char names[64];
    children_of(rig.editor, target, names, sizeof names);
    WPE_TEST_ASSERT_EQ_STR("a b", names);
    WPE_TEST_ASSERT_EQ_UINT(undo + 1, wpe_editor_undo_count(rig.editor));
    wpe_renderer_destroy(rig.renderer);
    wpe_editor_ui_destroy(rig.ui);
    wpe_editor_destroy(rig.editor);
}

/* The children of `parent` in order, by name, joined with spaces. */
static void children_of(WPE_Editor* editor, WPE_Entity parent, char* out, size_t size) {
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    const WPE_Hierarchy* h = wpe_ecs_get_component(ecs, parent, WPE_COMP_HIERARCHY);
    out[0] = '\0';
    for (WPE_Entity c = h ? h->first_child : WPE_ENTITY_NULL; c;) {
        const size_t used = strlen(out);
        snprintf(out + used, size - used, "%s%s", used ? " " : "", wpe_scene_get_name(ecs, c));
        const WPE_Hierarchy* ch = wpe_ecs_get_component(ecs, c, WPE_COMP_HIERARCHY);
        c = ch ? ch->next_sibling : WPE_ENTITY_NULL;
    }
}

/* set_parent moves several entities in one undo step, in the order given from `index` on; a child listed with
 * its parent comes along, and cycles are refused before anything changes. */
static void test_editor_set_parent_many(void) {
    WPE_Editor* editor = open_editor();
    const WPE_Entity a = create_named(editor, "a", WPE_ENTITY_NULL);
    const WPE_Entity b = create_named(editor, "b", WPE_ENTITY_NULL);
    const WPE_Entity c = create_named(editor, "c", a);
    const WPE_Entity q = create_named(editor, "q", WPE_ENTITY_NULL);
    const WPE_Entity x = create_named(editor, "x", q);
    create_named(editor, "y", q);
    char command[192], names[128];
    const uint32_t undo = wpe_editor_undo_count(editor);
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_parent\", \"ids\": [%u, %u, %u], \"parent\": %u, \"index\": 1}", b, c, a, q);
    run_ok(editor, command);
    children_of(editor, q, names, sizeof names);
    WPE_TEST_ASSERT_EQ_STR("x b a y", names);
    children_of(editor, a, names, sizeof names);
    WPE_TEST_ASSERT_EQ_STR("c", names);
    WPE_TEST_ASSERT_EQ_UINT(undo + 1, wpe_editor_undo_count(editor));

    /* Back to roots; then refused: under one of them (or inside one), and an index without a parent. */
    snprintf(command, sizeof command, "{\"cmd\": \"set_parent\", \"ids\": [%u, %u], \"parent\": null}", a, b);
    run_ok(editor, command);
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    WPE_TEST_ASSERT_EQ_UINT(WPE_ENTITY_NULL, wpe_scene_get_parent(ecs, a));
    WPE_TEST_ASSERT_EQ_UINT(WPE_ENTITY_NULL, wpe_scene_get_parent(ecs, b));
    const uint32_t before = wpe_editor_undo_count(editor);
    snprintf(command, sizeof command, "{\"cmd\": \"set_parent\", \"ids\": [%u, %u], \"parent\": %u}", b, q,
             x);
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_parent\", \"ids\": [%u, %u], \"parent\": null, \"index\": 0}", a, b);
    wpe_json_free(run(editor, command, false));
    WPE_TEST_ASSERT_EQ_UINT(before, wpe_editor_undo_count(editor));
    WPE_TEST_ASSERT_EQ_UINT(WPE_ENTITY_NULL, wpe_scene_get_parent(ecs, b));
    children_of(editor, q, names, sizeof names);
    WPE_TEST_ASSERT_EQ_STR("x y", names);
    wpe_editor_destroy(editor);
}

static void test_editor_scenes_environment_and_screenshots(void) {
    WPE_Editor* editor = open_editor();
    run_ok(editor, "{\"cmd\": \"set_environment\", \"value\": {\"fog\": {\"mode\": \"linear\", \"start\": 2, "
                   "\"end\": 20}}}");
    WPE_JsonDocument* env = run(editor, "{\"cmd\": \"get_environment\"}", true);
    WPE_TEST_ASSERT_EQ_STR("linear",
                           wpe_json_string(wpe_json_get(wpe_json_get(result_of(env), "fog"), "mode")));
    wpe_json_free(env);
    /* The Environment panel adds a post effect by its name alone: it gets its default parameters. */
    run_ok(editor, "{\"cmd\": \"set_environment\", \"value\": {\"postfx\": [{\"effect\": \"vignette\"}]}}");
    env = run(editor, "{\"cmd\": \"get_environment\"}", true);
    const WPE_JsonValue* vignette = wpe_json_at(wpe_json_get(result_of(env), "postfx"), 0);
    WPE_TEST_ASSERT_EQ_STR("vignette", wpe_json_string(wpe_json_get(vignette, "effect")));
    WPE_TEST_ASSERT(wpe_json_bool(wpe_json_get(vignette, "enabled"), false));
    WPE_TEST_ASSERT(wpe_json_get(vignette, "strength") != NULL);
    wpe_json_free(env);
    run_ok(editor, "{\"cmd\": \"set_environment\", \"value\": {\"postfx\": []}}");
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"extra\"}}");
    run_ok(editor, "{\"cmd\": \"save_scene\", \"path\": \"scenes/saved.scene\"}");
    WPE_TEST_ASSERT(!wpe_editor_dirty(editor));
    WPE_TEST_ASSERT_EQ_STR("scenes/saved.scene", wpe_editor_scene_path(editor));
    /* The editor camera is not saved. */
    void* data = NULL;
    size_t size = 0;
    WPE_TEST_ASSERT_OK(wpe_file_read_all(ROOT "/project/scenes/saved.scene", &data, &size));
    WPE_TEST_ASSERT(strstr(data, "editor camera") == NULL && strstr(data, "\"extra\"") != NULL);
    WPE_TEST_ASSERT(strstr(data, "gust_size") == NULL); /* The default wind is left out. */
    wpe_free(data);
    run_ok(editor, "{\"cmd\": \"new_scene\"}");
    WPE_TEST_ASSERT_EQ_UINT(0, entity_count(editor));
    wpe_log_set_stderr_enabled(false);
    wpe_json_free(run(editor, "{\"cmd\": \"save_scene\"}", false)); /* A new scene needs a path. */
    wpe_json_free(run(editor, "{\"cmd\": \"load_scene\", \"path\": \"scenes/missing.scene\"}", false));
    wpe_log_set_stderr_enabled(true);
    run_ok(editor, "{\"cmd\": \"load_scene\", \"path\": \"scenes/saved.scene\"}");
    WPE_TEST_ASSERT_EQ_UINT(3, entity_count(editor));
    run_ok(editor, "{\"cmd\": \"camera\", \"position\": [0, 5, 10], \"target\": [0, 0, 0]}");
    run_ok(editor, "{\"cmd\": \"screenshot\", \"path\": \"" ROOT "/game.png\"}");
    WPE_Image image = {0};
    WPE_TEST_ASSERT_OK(wpe_image_load_png(ROOT "/game.png", &image));
    WPE_TEST_ASSERT(image.width == 64 && image.height == 48);
    /* The red box is in view. */
    uint32_t red = 0;
    for (uint32_t i = 0; i < image.width * image.height; ++i)
        red += ((image.pixels[i] >> 16) & 0xFF) > 60 &&
               ((image.pixels[i] >> 16) & 0xFF) > 2 * ((image.pixels[i] >> 8) & 0xFF);
    WPE_TEST_ASSERT(red > 6);
    wpe_image_free(&image);
    wpe_log_set_stderr_enabled(false);
    wpe_json_free(
        run(editor, "{\"cmd\": \"screenshot\", \"path\": \"x.png\", \"target\": \"editor\"}", false));
    wpe_log_set_stderr_enabled(true);
    WPE_JsonDocument* assets = run(editor, "{\"cmd\": \"list_assets\", \"prefix\": \"meshes/\"}", true);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_json_count(result_of(assets)));
    wpe_json_free(assets);
    wpe_editor_destroy(editor);
}

static void test_editor_play_mode_restores_the_scene(void) {
    WPE_Editor* editor = open_editor();
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    run_ok(editor, "{\"cmd\": \"play\"}");
    WPE_TEST_ASSERT_EQ_INT(WPE_EDITOR_PLAY, wpe_editor_mode(editor));
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 5}");
    /* The script moved the box while playing. */
    float moved = 0.0f;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_SCRIPT)});
    while (wpe_ecs_iter_next(&it))
        moved = ((WPE_Transform*)wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM))->position.y;
    WPE_TEST_ASSERT(moved >= 4.0f);
    /* No editing while playing. */
    wpe_log_set_stderr_enabled(false);
    wpe_json_free(run(editor, "{\"cmd\": \"create_entity\", \"entity\": {}}", false));
    wpe_log_set_stderr_enabled(true);
    run_ok(editor, "{\"cmd\": \"pause\"}");
    WPE_TEST_ASSERT_EQ_INT(WPE_EDITOR_PAUSED, wpe_editor_mode(editor));
    run_ok(editor, "{\"cmd\": \"play\"}");
    run_ok(editor, "{\"cmd\": \"stop\"}");
    WPE_TEST_ASSERT_EQ_INT(WPE_EDITOR_EDIT, wpe_editor_mode(editor));
    it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_SCRIPT)});
    while (wpe_ecs_iter_next(&it))
        moved = ((WPE_Transform*)wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM))->position.y;
    WPE_TEST_ASSERT_NEAR(0.0, moved, 0.0); /* Back where it was. */
    WPE_TEST_ASSERT(wpe_editor_camera(editor) != WPE_ENTITY_NULL);
    WPE_TEST_ASSERT(!wpe_editor_dirty(editor));
    wpe_editor_destroy(editor);
}

static void test_editor_coalesces_continuous_edits(void) {
    WPE_Editor* editor = open_editor();
    WPE_JsonDocument* created =
        run(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"slider\"}}", true);
    const WPE_Entity e = (WPE_Entity)wpe_json_number(result_of(created), 0);
    wpe_json_free(created);
    char command[256];
    /* A drag: many edits with one key make one undo step... */
    for (int i = 1; i <= 5; ++i) {
        snprintf(command, sizeof command,
                 "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"transform\", \"value\": "
                 "{\"position\": "
                 "[%d, 0, 0]}, \"coalesce\": \"drag-1\"}",
                 e, i);
        run_ok(editor, command);
    }
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_editor_undo_count(editor));
    /* ...a new drag (another key) starts another step, and so does any uncoalesced edit. */
    snprintf(
        command, sizeof command,
        "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"transform\", \"value\": {}, \"coalesce\": "
        "\"drag-2\"}",
        e);
    run_ok(editor, command);
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {}}");
    WPE_TEST_ASSERT_EQ_UINT(4, wpe_editor_undo_count(editor));
    /* Undoing the first drag returns to before it started. */
    run_ok(editor, "{\"cmd\": \"undo\"}");
    run_ok(editor, "{\"cmd\": \"undo\"}");
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_JsonDocument* list = run(editor, "{\"cmd\": \"list_entities\"}", true);
    WPE_TEST_ASSERT_EQ_UINT(3, wpe_json_count(result_of(list))); /* camera, box, slider */
    wpe_json_free(list);
    wpe_editor_destroy(editor);
}

/* Renders a frame and returns how many pixels differ from `previous` (then holds the new frame). */
static uint32_t frame_changes(WPE_Editor* editor, WPE_Color* previous) {
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    const WPE_Framebuffer* fb = wpe_renderer_framebuffer(wpe_engine_renderer(wpe_editor_engine(editor)));
    uint32_t changed = 0;
    for (uint32_t i = 0; i < fb->width * fb->height; ++i) {
        changed += fb->color[i] != previous[i];
        previous[i] = fb->color[i];
    }
    return changed;
}

static void test_editor_view_settings_and_overlays(void) {
    WPE_Editor* editor = open_editor();
    const WPE_EditorView defaults = wpe_editor_view(editor);
    WPE_TEST_ASSERT(defaults.grid && !defaults.physics && defaults.icons && defaults.hot_reload &&
                    !defaults.gizmo_local);
    WPE_TEST_ASSERT_EQ_INT(WPE_EDITOR_GIZMO_MOVE, defaults.gizmo);
    /* Merged: keys left out keep their values. */
    WPE_JsonDocument* view =
        run(editor,
            "{\"cmd\": \"set_view\", \"value\": {\"gizmo\": \"rotate\", \"gizmo_space\": "
            "\"local\", \"icons\": false}}",
            true);
    WPE_TEST_ASSERT_EQ_STR("local", wpe_json_string(wpe_json_get(result_of(view), "gizmo_space")));
    WPE_TEST_ASSERT(!wpe_json_bool(wpe_json_get(result_of(view), "icons"), true));
    wpe_json_free(view);
    WPE_TEST_ASSERT(wpe_editor_view(editor).grid && wpe_editor_view(editor).gizmo_local &&
                    !wpe_editor_view(editor).icons);
    WPE_TEST_ASSERT_EQ_INT(WPE_EDITOR_GIZMO_ROTATE, wpe_editor_view(editor).gizmo);
    /* All or nothing, and never an undo step or unsaved change. */
    wpe_json_free(
        run(editor, "{\"cmd\": \"set_view\", \"value\": {\"physics\": true, \"grid_spacing\": 0}}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"gizmo\": \"spin\"}}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"grid\": 1}}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"colour\": true}}", false));
    WPE_TEST_ASSERT(!wpe_editor_view(editor).physics);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_editor_undo_count(editor));
    WPE_TEST_ASSERT(!wpe_editor_dirty(editor));

    /* The grid and physics shapes draw over the view; switching them off removes them. */
    run_ok(editor, "{\"cmd\": \"camera\", \"position\": [3, 6, 9], \"target\": [0, 0, 0]}");
    run_ok(editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"wall\", \"transform\": {\"position\": "
           "[2, 1, 0]}, \"collider\": {\"shape\": \"box\"}}}");
    static WPE_Color frame[64 * 48];
    frame_changes(editor, frame);
    WPE_TEST_ASSERT_EQ_UINT(0, frame_changes(editor, frame)); /* A still view renders the same. */
    run_ok(editor, "{\"cmd\": \"set_view\", \"value\": {\"grid\": false}}");
    WPE_TEST_ASSERT(frame_changes(editor, frame) > 20);
    run_ok(editor, "{\"cmd\": \"set_view\", \"value\": {\"physics\": true}}");
    WPE_TEST_ASSERT(frame_changes(editor, frame) > 10);
    wpe_editor_destroy(editor);
}

static uint32_t nav_number(WPE_Editor* editor, const char* key) {
    WPE_JsonDocument* info = run(editor, "{\"cmd\": \"nav_info\"}", true);
    const uint32_t value = (uint32_t)wpe_json_number(wpe_json_get(result_of(info), key), 0);
    wpe_json_free(info);
    return value;
}

static uint32_t shown_cells(WPE_Editor* editor) {
    return wpe_nav_grid_info(wpe_engine_nav_grid(wpe_editor_engine(editor))).cell_count;
}

/* Navigation in the editor: the grid follows edits, commands ask it, the view draws it. */
static void test_editor_navigation(void) {
    WPE_Editor* editor = open_editor();
    /* The start scene has no colliders: no grid yet. */
    wpe_json_free(run(editor, "{\"cmd\": \"nav_info\"}", false));
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"floor\", \"transform\": "
                   "{\"position\": [0, -0.5, "
                   "0]}, \"collider\": {\"shape\": \"box\", \"size\": [10, 1, 10]}}}");
    WPE_TEST_ASSERT_EQ_UINT(36u * 36u, nav_number(editor, "cells"));
    WPE_TEST_ASSERT_EQ_UINT(1, nav_number(editor, "islands"));
    WPE_JsonDocument* path =
        run(editor, "{\"cmd\": \"nav_path\", \"from\": [-3, 0, 0], \"to\": [3, 0, 0], \"show\": true}", true);
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_json_count(wpe_json_get(result_of(path), "points")));
    WPE_TEST_ASSERT_NEAR(6.0, wpe_json_number(wpe_json_get(result_of(path), "length"), 0), 1e-3);
    wpe_json_free(path);
    WPE_TEST_ASSERT_EQ_UINT(2, editor->nav_probe_count); /* Kept to draw. */

    /* A wall across: two islands, no path; a partial one goes as near as it can. */
    WPE_JsonDocument* created = run(editor,
                                    "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"wall\", "
                                    "\"transform\": {\"position\": [0, 1, 0]}, "
                                    "\"collider\": {\"shape\": \"box\", \"size\": [0.5, 2, 10]}}}",
                                    true);
    const WPE_Entity wall = (WPE_Entity)wpe_json_number(result_of(created), 0);
    wpe_json_free(created);
    WPE_TEST_ASSERT(nav_number(editor, "islands") >= 2);
    wpe_json_free(run(editor, "{\"cmd\": \"nav_path\", \"from\": [-3, 0, 0], \"to\": [3, 0, 0]}", false));
    WPE_TEST_ASSERT_EQ_UINT(0, editor->nav_probe_count); /* A failed test clears the old path. */
    path = run(editor, "{\"cmd\": \"nav_path\", \"from\": [-3, 0, 0], \"to\": [3, 0, 0], \"partial\": true}",
               true);
    WPE_TEST_ASSERT(wpe_json_bool(wpe_json_get(result_of(path), "partial"), false));
    wpe_json_free(path);
    wpe_json_free(run(editor, "{\"cmd\": \"nav_path\", \"from\": [1, 2]}", false));
    run_ok(editor, "{\"cmd\": \"nav_path\", \"clear\": true}");
    WPE_TEST_ASSERT_EQ_UINT(0, editor->nav_probe_count);

    /* The view: drawn over the scene; the shown grid follows an edit once the edits rest a moment. */
    run_ok(editor, "{\"cmd\": \"camera\", \"position\": [0, 8, 8], \"target\": [0, 0, 0]}");
    run_ok(editor, "{\"cmd\": \"set_view\", \"value\": {\"grid\": false}}");
    static WPE_Color frame[64 * 48];
    frame_changes(editor, frame);
    WPE_JsonDocument* view = run(editor, "{\"cmd\": \"set_view\", \"value\": {\"navigation\": true}}", true);
    WPE_TEST_ASSERT(wpe_json_bool(wpe_json_get(result_of(view), "navigation"), false));
    wpe_json_free(view);
    WPE_TEST_ASSERT(frame_changes(editor, frame) > 20);
    const uint32_t walled = shown_cells(editor);
    char command[160];
    snprintf(command, sizeof command, "{\"cmd\": \"delete_entity\", \"id\": %u}", wall);
    run_ok(editor, command);
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 0.1));
    WPE_TEST_ASSERT_EQ_UINT(walled, shown_cells(editor)); /* Not yet. */
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 0.2));
    WPE_TEST_ASSERT_EQ_UINT(36u * 36u, shown_cells(editor));

    /* Obstacles carve in edit mode too; agents and obstacles are components like the others. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"cart\", \"transform\": "
                   "{\"position\": [0, 0.5, "
                   "0]}, \"nav_obstacle\": {\"size\": [2, 1, 1]}}}");
    created = run(
        editor,
        "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"guard\", \"transform\": {\"position\": [-3, "
        "0, 3]}, \"nav_agent\": {\"speed\": 2}}}",
        true);
    const WPE_Entity guard = (WPE_Entity)wpe_json_number(result_of(created), 0);
    wpe_json_free(created);
    for (int i = 0; i < 20; ++i)
        WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 30.0));
    WPE_TEST_ASSERT(wpe_nav_blockers_count(
                        wpe_nav_system_blockers(wpe_engine_navigation(wpe_editor_engine(editor)))) > 0);
    snprintf(command, sizeof command, "{\"cmd\": \"get_entity\", \"id\": %u}", guard);
    WPE_JsonDocument* entity = run(editor, command, true);
    WPE_TEST_ASSERT_NEAR(
        2.0, wpe_json_number(wpe_json_get(wpe_json_get(result_of(entity), "nav_agent"), "speed"), 0), 1e-6);
    wpe_json_free(entity);
    /* Edit mode doesn't move agents. */
    const WPE_Transform* t =
        wpe_ecs_get_component(wpe_engine_ecs(wpe_editor_engine(editor)), guard, WPE_COMP_TRANSFORM);
    WPE_TEST_ASSERT_NEAR(-3.0, t->position.x, 1e-6);

    /* The environment's navigation settings (all of them listed, defaults too) change the grid. */
    WPE_JsonDocument* environment = run(editor, "{\"cmd\": \"get_environment\"}", true);
    const WPE_JsonValue* navigation = wpe_json_get(result_of(environment), "navigation");
    WPE_TEST_ASSERT_NEAR(0.4, wpe_json_number(wpe_json_get(navigation, "agent_radius"), 0), 1e-6);
    wpe_json_free(environment);
    run_ok(editor, "{\"cmd\": \"set_environment\", \"value\": {\"navigation\": {\"agent_radius\": 0.1}}}");
    WPE_JsonDocument* rebuilt = run(editor, "{\"cmd\": \"nav_rebuild\"}", true);
    WPE_TEST_ASSERT(wpe_json_number(wpe_json_get(result_of(rebuilt), "build_ms"), -1) >= 0.0);
    WPE_TEST_ASSERT(wpe_json_number(wpe_json_get(result_of(rebuilt), "cells"), 0) > 36.0 * 36.0);
    wpe_json_free(rebuilt);
    /* Play mode keeps the game's grid. */
    run_ok(editor, "{\"cmd\": \"play\"}");
    wpe_json_free(run(editor, "{\"cmd\": \"nav_rebuild\"}", false));
    run_ok(editor, "{\"cmd\": \"stop\"}");
    wpe_editor_destroy(editor);
}

static bool raycast_down(WPE_Editor* editor, float x, WPE_RaycastHit* hit) {
    return wpe_physics_raycast(wpe_engine_physics(wpe_editor_engine(editor)), wpe_vec3(x, 10, 0),
                               wpe_vec3(0, -1, 0), 20.0f, NULL, hit);
}

/* Edit mode doesn't simulate, but physics follows edits: moves, rescales and new colliders. */
static void test_editor_physics_follows_edits(void) {
    WPE_Editor* editor = open_editor();
    WPE_JsonDocument* created =
        run(editor,
            "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"wall\", \"transform\": "
            "{\"position\": [5, 0, 0]}, \"collider\": {\"shape\": \"box\"}}}",
            true);
    const WPE_Entity wall = (WPE_Entity)wpe_json_number(result_of(created), 0);
    wpe_json_free(created);
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_RaycastHit hit;
    WPE_TEST_ASSERT(raycast_down(editor, 5.0f, &hit));
    WPE_TEST_ASSERT_NEAR(0.5, hit.point.y, 1e-3);

    char command[256];
    snprintf(
        command, sizeof command,
        "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"transform\", \"value\": {\"position\": "
        "[-5, 0, 0], \"scale\": [1, 4, 1]}}",
        wall);
    run_ok(editor, command);
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(!raycast_down(editor, 5.0f, &hit));
    WPE_TEST_ASSERT(raycast_down(editor, -5.0f, &hit));
    WPE_TEST_ASSERT_NEAR(2.0, hit.point.y, 1e-3); /* The shape was rebuilt for the new scale. */
    wpe_editor_destroy(editor);
}

static float box_height(WPE_Editor* editor) {
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_SCRIPT)});
    WPE_TEST_ASSERT(wpe_ecs_iter_next(&it));
    return ((const WPE_Transform*)wpe_ecs_get_component(ecs, it.entity, WPE_COMP_TRANSFORM))->position.y;
}

/* Rewrites a file until its modification time changes (coarse file system clocks). */
static void rewrite(const char* path, const char* text) {
    int64_t before = 0;
    WPE_TEST_ASSERT_OK(wpe_file_modified_time(path, &before));
    int64_t after = before;
    for (int attempt = 0; attempt < 400 && after == before; ++attempt) {
        const double start = wpe_platform_time_seconds();
        while (attempt > 0 && wpe_platform_time_seconds() - start < 0.01)
            continue; /* Let the file system clock advance before writing again. */
        write_text(path, text);
        WPE_TEST_ASSERT_OK(wpe_file_modified_time(path, &after));
    }
    WPE_TEST_ASSERT(after != before);
}

static void test_editor_hot_reloads_scripts(void) {
    WPE_Editor* editor = open_editor();
    run_ok(editor, "{\"cmd\": \"play\"}");
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 2}");
    const float start = box_height(editor);
    run_ok(editor, "{\"cmd\": \"frames\"}");
    WPE_TEST_ASSERT_NEAR(1.0, box_height(editor) - start, 1e-4); /* mover.luau: +1 per frame. */

    /* Edited while playing: picked up within half a second, and the game keeps running. */
    rewrite(ROOT "/project/scripts/mover.luau",
            "local M = {}\nfunction M:on_update(dt) wpe.set_position(self.entity, "
            "wpe.get_position(self.entity) + vector.create(0, 100, 0)) end\n"
            "return M\n");
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 31}");
    const float before = box_height(editor);
    run_ok(editor, "{\"cmd\": \"frames\"}");
    WPE_TEST_ASSERT_NEAR(100.0, box_height(editor) - before, 1e-3);

    /* Switched off, edits wait. */
    run_ok(editor, "{\"cmd\": \"set_view\", \"value\": {\"hot_reload\": false}}");
    rewrite(ROOT "/project/scripts/mover.luau", "local M = {}\nfunction M:on_update(dt) end\nreturn M\n");
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 40}");
    const float still_moving = box_height(editor);
    run_ok(editor, "{\"cmd\": \"frames\"}");
    WPE_TEST_ASSERT_NEAR(100.0, box_height(editor) - still_moving, 1e-3);
    run_ok(editor, "{\"cmd\": \"stop\"}");
    wpe_editor_destroy(editor);
}

/* The script editor's commands: read a script, check text, save it (reloaded at once while playing). */
static void test_editor_script_files(void) {
    WPE_Editor* editor = open_editor();
    WPE_JsonDocument* reply = run(editor, "{\"cmd\": \"read_file\", \"path\": \"scripts/mover.luau\"}", true);
    const char* text = wpe_json_string(wpe_json_get(result_of(reply), "text"));
    WPE_TEST_ASSERT(text && strstr(text, "vector.create(0, 1, 0)"));
    wpe_json_free(reply);
    wpe_json_free(run(editor, "{\"cmd\": \"read_file\", \"path\": \"scripts/missing.luau\"}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"read_file\", \"path\": \"meshes/../project.json\"}", false));

    /* Checking: where a mistake is, without running anything. */
    reply = run(editor, "{\"cmd\": \"check_script\", \"text\": \"local x = 1\\nif x then\\n  print(x)\\n\"}",
                true);
    WPE_TEST_ASSERT(!wpe_json_bool(wpe_json_get(result_of(reply), "ok"), true));
    WPE_TEST_ASSERT_NEAR(4.0, wpe_json_number(wpe_json_get(result_of(reply), "line"), 0),
                         0); /* "end" missing. */
    WPE_TEST_ASSERT(strstr(wpe_json_string(wpe_json_get(result_of(reply), "message")), "end") != NULL);
    wpe_json_free(reply);
    reply = run(editor, "{\"cmd\": \"check_script\", \"text\": \"return {}\"}", true);
    WPE_TEST_ASSERT(wpe_json_bool(wpe_json_get(result_of(reply), "ok"), false));
    wpe_json_free(reply);

    /* Saving while playing: the new code runs from the next frame. */
    run_ok(editor, "{\"cmd\": \"play\"}");
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 2}");
    run_ok(editor, "{\"cmd\": \"write_file\", \"path\": \"scripts/mover.luau\", \"text\": \"local M = {}\\n"
                   "function M:on_update(dt) wpe.set_position(self.entity, wpe.get_position(self.entity) + "
                   "vector.create(0, 7, 0)) end\\nreturn M\\n\"}");
    const float before = box_height(editor);
    run_ok(editor, "{\"cmd\": \"frames\"}");
    WPE_TEST_ASSERT_NEAR(7.0, box_height(editor) - before, 1e-3);
    run_ok(editor, "{\"cmd\": \"stop\"}");
    void* data = NULL;
    size_t size = 0;
    WPE_TEST_ASSERT_OK(wpe_file_read_all(ROOT "/project/scripts/mover.luau", &data, &size));
    WPE_TEST_ASSERT(size > 0 && memmem_safe(data, size, "(0, 7, 0)"));
    wpe_free(data);
    /* Only scripts are written; scenes and others have their own commands. */
    wpe_json_free(
        run(editor, "{\"cmd\": \"write_file\", \"path\": \"scenes/start.scene\", \"text\": \"{}\"}", false));
    wpe_json_free(
        run(editor, "{\"cmd\": \"write_file\", \"path\": \"/etc/passwd.luau\", \"text\": \"\"}", false));
    /* open_script asks the UI to show a file (here: just checked). */
    run_ok(editor, "{\"cmd\": \"open_script\", \"path\": \"scripts/mover.luau\", \"line\": 2}");
    wpe_json_free(run(editor, "{\"cmd\": \"open_script\", \"path\": \"scripts/none.luau\"}", false));
    wpe_editor_destroy(editor);
}

/* new_script: each template compiles, names come from the file name, and existing files are kept. */
static void test_editor_new_script(void) {
    remove(ROOT "/project/scripts/enemy_spawner.luau");
    remove(ROOT "/project/scripts/door_trigger.luau");
    remove(ROOT "/project/scripts/menu_button.luau");
    remove(ROOT "/project/scripts/lib/my_tools.luau");
    WPE_Editor* editor = open_editor();
    static const char* const made[][3] = {
        {"scripts/enemy_spawner.luau", "behavior", "EnemySpawner:on_update(dt"},
        {"scripts/door_trigger.luau", "physics", "DoorTrigger:on_trigger_enter("},
        {"scripts/menu_button.luau", "ui", "MenuButton:on_click()"},
        {"scripts/lib/my_tools.luau", "module", "require(\"scripts/lib/my_tools\")"},
    };
    for (size_t i = 0; i < sizeof made / sizeof made[0]; ++i) {
        char command[256];
        snprintf(command, sizeof command, "{\"cmd\": \"new_script\", \"path\": \"%s\", \"template\": \"%s\"}",
                 made[i][0], made[i][1]);
        WPE_JsonDocument* reply = run(editor, command, true);
        WPE_TEST_ASSERT_EQ_STR(made[i][0], wpe_json_string(wpe_json_get(result_of(reply), "path")));
        wpe_json_free(reply);
        WPE_TEST_ASSERT_EQ_STR(made[i][0], editor->open_script); /* The Script panel shows it. */
        snprintf(command, sizeof command, "{\"cmd\": \"read_file\", \"path\": \"%s\"}", made[i][0]);
        reply = run(editor, command, true);
        const char* text = wpe_json_string(wpe_json_get(result_of(reply), "text"));
        WPE_TEST_ASSERT(text && strstr(text, made[i][2]));
        uint32_t line = 0;
        char message[256];
        WPE_TEST_ASSERT(wpe_script_check_syntax(text, strlen(text), &line, message, sizeof message));
        wpe_json_free(reply);
        /* Asking again keeps the file. */
        snprintf(command, sizeof command, "{\"cmd\": \"new_script\", \"path\": \"%s\"}", made[i][0]);
        wpe_json_free(run(editor, command, false));
    }
    /* The module works as written. */
    run_ok(editor,
           "{\"cmd\": \"run_lua\", \"code\": \"assert(require('scripts/lib/my_tools').example(3) == 3)\"}");
    /* The behavior runs on an entity. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"spawner\", \"script\": {\"path\": "
                   "\"scripts/enemy_spawner.luau\"}}}");
    run_ok(editor, "{\"cmd\": \"play\"}");
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 3}");
    run_ok(editor, "{\"cmd\": \"stop\"}");
    wpe_json_free(run(
        editor, "{\"cmd\": \"new_script\", \"path\": \"scripts/x.luau\", \"template\": \"nope\"}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"new_script\", \"path\": \"scripts/x.txt\"}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"new_script\", \"path\": \"../x.luau\"}", false));
    wpe_editor_destroy(editor);
}

/* neutral_lut writes a LUT image that grades nothing; zones and the environment's grade take it. */
static void test_editor_neutral_lut_and_zones(void) {
    remove(ROOT "/project/luts/neutral.png");
    WPE_Editor* editor = open_editor();
    WPE_JsonDocument* reply =
        run(editor, "{\"cmd\": \"neutral_lut\", \"path\": \"luts/neutral.png\", \"size\": 8}", true);
    WPE_TEST_ASSERT_EQ_STR("luts/neutral.png", wpe_json_string(wpe_json_get(result_of(reply), "path")));
    wpe_json_free(reply);
    WPE_Image image = {0};
    WPE_TEST_ASSERT_OK(wpe_image_load_png(ROOT "/project/luts/neutral.png", &image));
    WPE_TEST_ASSERT(image.width == 64 && image.height == 8);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu,
                            image.pixels[7 * 64 + 63]); /* The last square's bottom right: white. */
    wpe_image_free(&image);
    wpe_json_free(
        run(editor, "{\"cmd\": \"neutral_lut\", \"path\": \"luts/neutral.png\"}", false)); /* Kept. */
    wpe_json_free(run(editor, "{\"cmd\": \"neutral_lut\", \"path\": \"luts/x.png\", \"size\": 65}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"neutral_lut\", \"path\": \"luts/x.jpg\"}", false));

    /* A zone from "Add component" starts with every part off; parts switch on by editing them, and the LUT
     * is an image asset. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"cave\", \"transform\": {}}}");
    const WPE_Entity cave = wpe_editor_selection(editor);
    char command[512];
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"env_zone\", \"value\": {}}", cave);
    run_ok(editor, command);
    const WPE_EnvZone* zone = wpe_ecs_get_component(wpe_engine_ecs(editor->engine), cave, WPE_COMP_ENV_ZONE);
    WPE_TEST_ASSERT(zone && !zone->ambient_enabled && !zone->grade_enabled && zone->strength == 1.0f);
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"env_zone\", \"value\": "
             "{\"grade\": {\"enabled\": true, \"lut\": \"luts/neutral.png\", \"strength\": 0.5}}}",
             cave);
    run_ok(editor, command);
    zone = wpe_ecs_get_component(wpe_engine_ecs(editor->engine), cave, WPE_COMP_ENV_ZONE);
    WPE_TEST_ASSERT(zone->grade_enabled && zone->grade_lut != WPE_ASSET_NONE && zone->grade_strength == 0.5f);
    snprintf(command, sizeof command, "{\"cmd\": \"get_entity\", \"id\": %u}", cave);
    reply = run(editor, command, true);
    const WPE_JsonValue* saved = wpe_json_get(result_of(reply), "env_zone");
    WPE_TEST_ASSERT(saved && wpe_json_get(saved, "ambient") && wpe_json_get(saved, "wind")); /* Every part. */
    WPE_TEST_ASSERT_EQ_STR("luts/neutral.png",
                           wpe_json_string(wpe_json_get(wpe_json_get(saved, "grade"), "lut")));
    wpe_json_free(reply);
    run_ok(editor, "{\"cmd\": \"set_environment\", \"value\": {\"grade\": {\"lut\": \"luts/neutral.png\"}, "
                   "\"height_fog\": {\"density\": 0.1}}}");
    WPE_TEST_ASSERT_EQ_STR("luts/neutral.png", wpe_engine_environment(editor->engine)->grade_lut);
    WPE_TEST_ASSERT_NEAR(0.1, wpe_engine_environment(editor->engine)->render.fog.height.density, 1e-6);
    run_ok(editor, "{\"cmd\": \"frames\", \"count\": 2}");
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT_EQ_STR("", wpe_engine_environment(editor->engine)->grade_lut);
    wpe_editor_destroy(editor);
}

static bool has_string(const WPE_JsonValue* list, const char* text) {
    for (uint32_t i = 0; i < wpe_json_count(list); ++i)
        if (strcmp(wpe_json_string(wpe_json_at(list, i)), text) == 0) return true;
    return false;
}

static bool file_exists(const char* path) {
    int64_t time = 0;
    return wpe_file_modified_time(path, &time) == WPE_RESULT_OK;
}

static bool file_contains(const char* path, const char* text) {
    void* data = NULL;
    size_t size = 0;
    const bool found =
        wpe_file_read_all(path, &data, &size) == WPE_RESULT_OK && memmem_safe(data, size, text);
    wpe_free(data);
    return found;
}

/* Asset files from the Assets panel: references, rename (the names follow, also in the open scene and its
 * undo steps), duplicate and delete. */
static void test_editor_asset_files(void) {
    static const char* const leftovers[] = {"scripts/movement.luau",   "scripts/lib/ext.luau",
                                            "scripts/lib/extras.luau", "scripts/user.luau",
                                            "meshes/box_copy.prim",    "meshes/box_copy2.prim"};
    for (size_t i = 0; i < sizeof leftovers / sizeof leftovers[0]; ++i) {
        char path[256];
        snprintf(path, sizeof path, ROOT "/project/%s", leftovers[i]);
        remove(path);
    }
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/project/scripts/lib"));
    write_text(ROOT "/project/scripts/lib/ext.luau", "local ext = {}\nreturn ext\n");
    write_text(ROOT "/project/scripts/user.luau", "local ext = require(\"scripts/lib/ext\")\nreturn {}\n");
    WPE_Editor* editor = open_editor();
    /* An unsaved change, so the scene is dirty and has an undo step. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"extra\"}}");

    /* (Scenes other tests saved name the script too.) */
    WPE_JsonDocument* reply =
        run(editor, "{\"cmd\": \"asset_references\", \"path\": \"scripts/mover.luau\"}", true);
    WPE_TEST_ASSERT(has_string(result_of(reply), "scenes/start.scene"));
    WPE_TEST_ASSERT(!has_string(result_of(reply), "scripts/mover.luau"));
    wpe_json_free(reply);
    reply = run(editor, "{\"cmd\": \"asset_references\", \"path\": \"scripts/lib/ext.luau\"}", true);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_json_count(result_of(reply))); /* require without ".luau". */
    WPE_TEST_ASSERT_EQ_STR("scripts/user.luau", wpe_json_string(wpe_json_at(result_of(reply), 0)));
    wpe_json_free(reply);

    /* Rename: the scene file, the open scene (still unsaved) and its undo step follow. */
    reply = run(
        editor,
        "{\"cmd\": \"rename_asset\", \"path\": \"scripts/mover.luau\", \"to\": \"scripts/movement.luau\"}",
        true);
    WPE_TEST_ASSERT(has_string(wpe_json_get(result_of(reply), "updated"), "scenes/start.scene"));
    wpe_json_free(reply);
    WPE_TEST_ASSERT(!file_exists(ROOT "/project/scripts/mover.luau") &&
                    file_exists(ROOT "/project/scripts/movement.luau"));
    WPE_TEST_ASSERT(file_contains(ROOT "/project/scenes/start.scene", "\"scripts/movement.luau\""));
    WPE_TEST_ASSERT(wpe_editor_dirty(editor));
    for (int pass = 0; pass < 2; ++pass) { /* Now, and after undoing the change before the rename. */
        WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
        WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_SCRIPT)});
        WPE_TEST_ASSERT(wpe_ecs_iter_next(&it));
        char command[128];
        snprintf(command, sizeof command, "{\"cmd\": \"get_entity\", \"id\": %u}", it.entity);
        reply = run(editor, command, true);
        WPE_TEST_ASSERT_EQ_STR(
            "scripts/movement.luau",
            wpe_json_string(wpe_json_get(wpe_json_get(result_of(reply), "script"), "path")));
        wpe_json_free(reply);
        run_ok(editor, "{\"cmd\": \"play\"}");
        run_ok(editor, "{\"cmd\": \"frames\"}");
        const float before = box_height(editor);
        run_ok(editor, "{\"cmd\": \"frames\"}");
        WPE_TEST_ASSERT_NEAR(1.0, box_height(editor) - before, 1e-3); /* The script still runs. */
        run_ok(editor, "{\"cmd\": \"stop\"}");
        if (pass == 0) run_ok(editor, "{\"cmd\": \"undo\"}");
    }
    run_ok(editor, "{\"cmd\": \"rename_asset\", \"path\": \"scripts/lib/ext.luau\", \"to\": "
                   "\"scripts/lib/extras.luau\"}");
    WPE_TEST_ASSERT(file_contains(ROOT "/project/scripts/user.luau", "require(\"scripts/lib/extras\")"));
    wpe_json_free(
        run(editor, "{\"cmd\": \"rename_asset\", \"path\": \"scripts/user.luau\", \"to\": \"scripts/u.txt\"}",
            false)); /* The extension stays. */
    wpe_json_free(run(editor,
                      "{\"cmd\": \"rename_asset\", \"path\": \"scripts/user.luau\", \"to\": "
                      "\"scripts/movement.luau\"}",
                      false)); /* Taken. */
    wpe_json_free(
        run(editor, "{\"cmd\": \"rename_asset\", \"path\": \"project.json\", \"to\": \"p.json\"}", false));

    /* Duplicate, then delete. */
    reply = run(editor, "{\"cmd\": \"duplicate_asset\", \"path\": \"meshes/box.prim\"}", true);
    WPE_TEST_ASSERT_EQ_STR("meshes/box_copy.prim", wpe_json_string(wpe_json_get(result_of(reply), "path")));
    wpe_json_free(reply);
    reply = run(editor, "{\"cmd\": \"duplicate_asset\", \"path\": \"meshes/box.prim\"}", true);
    WPE_TEST_ASSERT_EQ_STR("meshes/box_copy2.prim", wpe_json_string(wpe_json_get(result_of(reply), "path")));
    wpe_json_free(reply);
    WPE_TEST_ASSERT(file_contains(ROOT "/project/meshes/box_copy2.prim", "\"box\""));
    run_ok(editor, "{\"cmd\": \"delete_asset\", \"path\": \"meshes/box_copy.prim\"}");
    WPE_TEST_ASSERT(!file_exists(ROOT "/project/meshes/box_copy.prim"));
    wpe_json_free(run(editor, "{\"cmd\": \"delete_asset\", \"path\": \"meshes/box_copy.prim\"}", false));
    wpe_json_free(
        run(editor, "{\"cmd\": \"delete_asset\", \"path\": \"scenes/start.scene\"}", false)); /* Open. */
    wpe_json_free(run(editor, "{\"cmd\": \"delete_asset\", \"path\": \"project.json\"}", false));
    run_ok(editor, "{\"cmd\": \"play\"}");
    wpe_json_free(run(editor, "{\"cmd\": \"delete_asset\", \"path\": \"meshes/box_copy2.prim\"}", false));
    run_ok(editor, "{\"cmd\": \"stop\"}");
    run_ok(editor, "{\"cmd\": \"delete_asset\", \"path\": \"meshes/box_copy2.prim\"}");
    /* Back to the name the other tests' scenes use. */
    run_ok(
        editor,
        "{\"cmd\": \"rename_asset\", \"path\": \"scripts/movement.luau\", \"to\": \"scripts/mover.luau\"}");
    WPE_TEST_ASSERT(file_contains(ROOT "/project/scenes/start.scene", "\"scripts/mover.luau\""));
    wpe_editor_destroy(editor);
}

typedef struct ApiCheck {
    const WPE_ApiDocs* docs;
    uint32_t functions, missing;
    char missing_names[2048];
} ApiCheck;

static void check_documented(const char* name, bool function, void* user_data) {
    ApiCheck* check = user_data;
    if (!function) return;
    ++check->functions;
    if (wpe_api_docs_find(check->docs, name, strlen(name))) return;
    ++check->missing;
    const size_t used = strlen(check->missing_names);
    snprintf(check->missing_names + used, sizeof check->missing_names - used, " %s", name);
}

/* The Script panel's help comes from docs/scripting.md: every function scripts can call is documented there,
 * with a signature (so completion shows it). */
static void test_editor_every_api_function_is_documented(void) {
    WPE_Editor* editor = open_editor();
    WPE_ApiDocs docs;
    WPE_TEST_ASSERT(wpe_api_docs_parse_builtin(&docs));
    WPE_TEST_ASSERT(docs.count > 100);
    const WPE_ApiDoc* tween = wpe_api_docs_find(&docs, "tween", 5);
    WPE_TEST_ASSERT(tween && strncmp(tween->signature, "wpe.tween(", 10) == 0 &&
                    strstr(tween->summary, "Eases"));
    WPE_TEST_ASSERT_EQ_STR("Tweens", tween->section);
    WPE_TEST_ASSERT(wpe_api_docs_find(&docs, "twee", 4) == NULL); /* Whole names only. */
    ApiCheck check = {.docs = &docs};
    const uint32_t listed =
        wpe_script_host_list_api(wpe_engine_scripts(wpe_editor_engine(editor)), check_documented, &check);
    WPE_TEST_ASSERT(listed > check.functions && check.functions > 100); /* Constants too. */
    WPE_TEST_ASSERT_MSG(check.missing == 0, "%u undocumented wpe functions:%s", check.missing,
                        check.missing_names);
    wpe_api_docs_free(&docs);
    wpe_editor_destroy(editor);
}

/* The entity named `name` (ids change with undo). */
static WPE_Entity entity_named(WPE_Editor* editor, const char* name) {
    WPE_JsonDocument* list = run(editor, "{\"cmd\": \"list_entities\"}", true);
    WPE_Entity id = WPE_ENTITY_NULL;
    for (uint32_t i = 0; i < wpe_json_count(result_of(list)); ++i) {
        const WPE_JsonValue* e = wpe_json_at(result_of(list), i);
        if (strcmp(wpe_json_string(wpe_json_get(e, "name")), name) == 0)
            id = (WPE_Entity)wpe_json_number(wpe_json_get(e, "id"), 0);
    }
    wpe_json_free(list);
    return id;
}

/* The script properties of the entity named `name`, as get_script_properties lists them. */
static WPE_JsonDocument* script_properties(WPE_Editor* editor, const char* name) {
    char command[128];
    snprintf(command, sizeof command, "{\"cmd\": \"get_script_properties\", \"id\": %u}",
             entity_named(editor, name));
    return run(editor, command, true);
}

static void test_editor_script_properties(void) {
    WPE_Editor* editor = open_editor();
    write_text(ROOT "/project/scripts/props.luau",
               "local P = {}\nP.properties = { speed = 2, tag = 'a' }\nreturn P\n");
    WPE_JsonDocument* created = run(editor,
                                    "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"p\", \"script\": "
                                    "{\"path\": \"scripts/props.luau\"}}}",
                                    true);
    const WPE_Entity p = (WPE_Entity)wpe_json_number(result_of(created), 0);
    wpe_json_free(created);

    /* Declared properties are listed with their defaults, sorted by name. */
    WPE_JsonDocument* props = script_properties(editor, "p");
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_json_count(result_of(props)));
    const WPE_JsonValue* speed = wpe_json_at(result_of(props), 0);
    WPE_TEST_ASSERT_EQ_STR("speed", wpe_json_string(wpe_json_get(speed, "name")));
    WPE_TEST_ASSERT_NEAR(2.0, wpe_json_number(wpe_json_get(speed, "default"), 0), 0);
    wpe_json_free(props);

    char command[256];
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_script_property\", \"id\": %u, \"name\": \"speed\", \"value\": 5}", p);
    WPE_JsonDocument* updated = run(editor, command, true);
    const WPE_JsonValue* saved = wpe_json_get(wpe_json_get(result_of(updated), "script"), "properties");
    WPE_TEST_ASSERT_NEAR(5.0, wpe_json_number(wpe_json_get(saved, "speed"), 0), 0);
    wpe_json_free(updated);
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_script_property\", \"id\": %u, \"name\": \"extra\", \"value\": [1, 2, 3]}", p);
    run_ok(editor, command);
    props = script_properties(editor, "p");
    WPE_TEST_ASSERT_EQ_UINT(3, wpe_json_count(result_of(props)));
    const WPE_JsonValue* extra = wpe_json_at(result_of(props), 2); /* Undeclared ones come last. */
    WPE_TEST_ASSERT_EQ_STR("extra", wpe_json_string(wpe_json_get(extra, "name")));
    WPE_TEST_ASSERT(wpe_json_get(extra, "default") == NULL);
    WPE_TEST_ASSERT_NEAR(3.0, wpe_json_number(wpe_json_at(wpe_json_get(extra, "value"), 2), 0), 0);
    wpe_json_free(props);

    /* null resets a declared property and removes another; neither is saved then. */
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_script_property\", \"id\": %u, \"name\": \"speed\", \"value\": null}", p);
    run_ok(editor, command);
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_script_property\", \"id\": %u, \"name\": \"extra\", \"value\": null}", p);
    updated = run(editor, command, true);
    saved = wpe_json_get(wpe_json_get(result_of(updated), "script"), "properties");
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_json_count(saved));
    wpe_json_free(updated);
    props = script_properties(editor, "p");
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_json_count(result_of(props)));
    WPE_TEST_ASSERT_NEAR(2.0, wpe_json_number(wpe_json_get(wpe_json_at(result_of(props), 0), "value"), 0), 0);
    wpe_json_free(props);

    /* Each change is an undo step. */
    run_ok(editor, "{\"cmd\": \"undo\"}");
    run_ok(editor, "{\"cmd\": \"undo\"}");
    props = script_properties(editor, "p");
    WPE_TEST_ASSERT_EQ_UINT(3, wpe_json_count(result_of(props)));
    WPE_TEST_ASSERT_NEAR(5.0, wpe_json_number(wpe_json_get(wpe_json_at(result_of(props), 0), "value"), 0), 0);
    wpe_json_free(props);

    /* Bad arguments fail without a change. */
    wpe_log_set_stderr_enabled(false);
    const uint32_t undo_count = wpe_editor_undo_count(editor);
    const char* const bad[] = {"\"name\": \"speed\", \"value\": {}", "\"name\": \"speed\", \"value\": [1, 2]",
                               "\"name\": \"2x\", \"value\": 1", "\"name\": \"speed\""};
    const WPE_Entity restored = entity_named(editor, "p");
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        snprintf(command, sizeof command, "{\"cmd\": \"set_script_property\", \"id\": %u, %s}", restored,
                 bad[i]);
        wpe_json_free(run(editor, command, false));
    }
    WPE_TEST_ASSERT_EQ_UINT(undo_count, wpe_editor_undo_count(editor));
    snprintf(command, sizeof command, "{\"cmd\": \"get_script_properties\", \"id\": %u}",
             entity_named(editor, "camera")); /* No script. */
    wpe_json_free(run(editor, command, false));
    wpe_log_set_stderr_enabled(true);
    wpe_editor_destroy(editor);
}

/* Commands that replace the scene never drop unsaved changes by accident. */
static void test_editor_guards_unsaved_changes(void) {
    WPE_Editor* editor = open_editor();
    run_ok(editor, "{\"cmd\": \"new_scene\"}"); /* Nothing unsaved yet. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"precious\"}}");
    WPE_TEST_ASSERT(wpe_editor_dirty(editor));
    WPE_JsonDocument* refused =
        run(editor, "{\"cmd\": \"load_scene\", \"path\": \"scenes/start.scene\"}", false);
    WPE_TEST_ASSERT(strstr(wpe_json_string(wpe_json_get(wpe_json_root(refused), "error")), "discard") !=
                    NULL);
    wpe_json_free(refused);
    wpe_json_free(run(editor, "{\"cmd\": \"new_scene\"}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"quit\"}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"quit\", \"discard\": false}", false));
    WPE_TEST_ASSERT(!wpe_editor_quit_requested(editor));
    WPE_TEST_ASSERT_EQ_UINT(1, entity_count(editor)); /* Still there. */

    /* Saving makes them safe to leave; "discard" drops them on purpose. */
    run_ok(editor, "{\"cmd\": \"save_scene\", \"path\": \"scenes/precious.scene\"}");
    run_ok(editor, "{\"cmd\": \"load_scene\", \"path\": \"scenes/start.scene\"}");
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {}}");
    run_ok(editor, "{\"cmd\": \"load_scene\", \"path\": \"scenes/precious.scene\", \"discard\": true}");
    WPE_TEST_ASSERT_EQ_UINT(1, entity_count(editor));
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {}}");
    run_ok(editor, "{\"cmd\": \"quit\", \"discard\": true}");
    WPE_TEST_ASSERT(wpe_editor_quit_requested(editor));
    wpe_editor_destroy(editor);
}

static void test_editor_focus_frames_the_selection(void) {
    WPE_Editor* editor = open_editor();
    wpe_log_set_stderr_enabled(false);
    wpe_json_free(run(editor, "{\"cmd\": \"focus\"}", false)); /* Nothing selected. */
    wpe_log_set_stderr_enabled(true);
    run_ok(editor, "{\"cmd\": \"camera\", \"position\": [0, 4, 0], \"target\": [-6, 0, -8]}");
    /* A 1x1x1 box scaled to 4 wide, at x = 20: framed whole, from the direction the camera faces. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"far\", \"mesh\": {\"model\": "
                   "\"meshes/box.prim\"}, \"transform\": {\"position\": [20, 1, 5], \"scale\": [4, 1, 1]}}}");
    WPE_JsonDocument* reply = run(editor, "{\"cmd\": \"focus\"}", true);
    const WPE_JsonValue* position = wpe_json_get(result_of(reply), "position");
    const WPE_JsonValue* target = wpe_json_get(result_of(reply), "target");
    WPE_TEST_ASSERT_NEAR(20.0, wpe_json_number(wpe_json_at(target, 0), 0), 1e-4);
    WPE_TEST_ASSERT_NEAR(1.0, wpe_json_number(wpe_json_at(target, 1), 0), 1e-4);
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    const WPE_Transform* t = wpe_ecs_get_component(ecs, wpe_editor_camera(editor), WPE_COMP_TRANSFORM);
    WPE_TEST_ASSERT_NEAR(wpe_json_number(wpe_json_at(position, 0), 0), t->position.x, 1e-4);
    /* The target is straight ahead, far enough that the bounding sphere (radius ~2.1) fits. */
    const WPE_Vec3 forward = wpe_quat_rotate_vec3(t->rotation, wpe_vec3(0, 0, -1));
    const WPE_Vec3 to_target = wpe_vec3_sub(wpe_vec3(20, 1, 5), t->position);
    const float distance = wpe_vec3_length(to_target);
    WPE_TEST_ASSERT_NEAR(1.0, wpe_vec3_dot(forward, to_target) / distance, 1e-4);
    const WPE_Camera* camera = wpe_ecs_get_component(ecs, wpe_editor_camera(editor), WPE_COMP_CAMERA);
    WPE_TEST_ASSERT(distance * sinf(camera->fov_y * 0.5f) >= 2.1f);
    WPE_TEST_ASSERT(distance < 12.0f);
    wpe_json_free(reply);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_editor_undo_count(editor)); /* Only the creation; focusing is no edit. */
    wpe_editor_destroy(editor);
}

static void test_editor_snap_settings(void) {
    WPE_Editor* editor = open_editor();
    const WPE_EditorView defaults = wpe_editor_view(editor);
    WPE_TEST_ASSERT(!defaults.snap);
    WPE_TEST_ASSERT_NEAR(0.5, defaults.snap_move, 0);
    WPE_TEST_ASSERT_NEAR(15.0, defaults.snap_rotate, 0);
    WPE_TEST_ASSERT_NEAR(0.1, defaults.snap_scale, 1e-7);
    run_ok(editor,
           "{\"cmd\": \"set_view\", \"value\": {\"snap\": true, \"snap_move\": 0.25, \"snap_rotate\": 45, "
           "\"snap_scale\": 0.5}}");
    const WPE_EditorView view = wpe_editor_view(editor);
    WPE_TEST_ASSERT(view.snap);
    WPE_TEST_ASSERT_NEAR(0.25, view.snap_move, 0);
    WPE_TEST_ASSERT_NEAR(45.0, view.snap_rotate, 0);
    WPE_TEST_ASSERT_NEAR(0.5, view.snap_scale, 0);
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"snap_rotate\": 0}}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"snap_move\": -1}}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"snap\": \"yes\"}}", false));
    WPE_TEST_ASSERT_NEAR(45.0, wpe_editor_view(editor).snap_rotate, 0);
    wpe_editor_destroy(editor);
}

static WPE_Entity id_of(WPE_Editor* editor, const char* name);

/* An entity's collider, read back through get_entity: size, offset and shape; returns its density. */
static double collider_of(WPE_Editor* editor, WPE_Entity e, float size[3], float offset[3],
                          const char** shape) {
    char command[64];
    snprintf(command, sizeof command, "{\"cmd\": \"get_entity\", \"id\": %u}", e);
    WPE_JsonDocument* reply = run(editor, command, true);
    const WPE_JsonValue* collider = wpe_json_get(result_of(reply), "collider");
    WPE_TEST_ASSERT(collider != NULL);
    for (uint32_t i = 0; i < 3; ++i) {
        size[i] = (float)wpe_json_number(wpe_json_at(wpe_json_get(collider, "size"), i), -1);
        offset[i] = (float)wpe_json_number(wpe_json_at(wpe_json_get(collider, "offset"), i), -1);
    }
    static char shape_name[16];
    snprintf(shape_name, sizeof shape_name, "%s", wpe_json_string(wpe_json_get(collider, "shape")));
    *shape = shape_name;
    const double density = wpe_json_number(wpe_json_get(collider, "density"), -1);
    wpe_json_free(reply);
    return density;
}

static void test_editor_fits_colliders_to_meshes(void) {
    WPE_Editor* editor = open_editor();
    float size[3], offset[3];
    const char* shape = NULL;
    /* Its own mesh (a unit box), measured in its own space: the entity's scale applies on top. */
    run_ok(editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"long\", \"transform\": {\"scale\": [2, 1, "
           "1], \"position\": [5, 0, 0]}, \"mesh\": {\"model\": \"meshes/box.prim\"}}}");
    const WPE_Entity box = id_of(editor, "long");
    const uint32_t steps = wpe_editor_undo_count(editor);
    run_ok(editor, "{\"cmd\": \"fit_collider\"}"); /* The selection: the entity just created. */
    WPE_TEST_ASSERT_EQ_UINT(steps + 1, wpe_editor_undo_count(editor));
    collider_of(editor, box, size, offset, &shape);
    WPE_TEST_ASSERT_EQ_STR("box", shape);
    for (int i = 0; i < 3; ++i) {
        WPE_TEST_ASSERT_NEAR(1.0, size[i], 1e-5);
        WPE_TEST_ASSERT_NEAR(0.0, offset[i], 1e-5);
    }
    /* An empty parent around a child moved up and stretched. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"holder\", \"transform\": {}}}");
    const WPE_Entity holder = id_of(editor, "holder");
    char command[256];
    snprintf(command, sizeof command,
             "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"part\", \"parent\": %u, \"transform\": "
             "{\"position\": [0, 1, 0], \"scale\": [1, 2, 1]}, \"mesh\": {\"model\": \"meshes/box.prim\"}}}",
             holder);
    run_ok(editor, command);
    /* A sphere keeps its shape and its other settings. */
    snprintf(command, sizeof command,
             "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"collider\", \"value\": {\"shape\": "
             "\"sphere\", \"density\": 3}}",
             holder);
    run_ok(editor, command);
    snprintf(command, sizeof command, "{\"cmd\": \"fit_collider\", \"id\": %u}", holder);
    run_ok(editor, command);
    WPE_TEST_ASSERT_NEAR(3.0, collider_of(editor, holder, size, offset, &shape), 0);
    WPE_TEST_ASSERT_EQ_STR("sphere", shape);
    WPE_TEST_ASSERT_NEAR(1.0, size[0], 1e-5); /* Half the tallest extent (2). */
    WPE_TEST_ASSERT_NEAR(1.0, offset[1], 1e-5);
    WPE_TEST_ASSERT_NEAR(0.0, offset[0], 1e-5);
    /* Nothing to fit to: refused, and no undo step is left. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"empty\", \"transform\": {}}}");
    const uint32_t before = wpe_editor_undo_count(editor);
    wpe_json_free(run(editor, "{\"cmd\": \"fit_collider\"}", false));
    WPE_TEST_ASSERT_EQ_UINT(before, wpe_editor_undo_count(editor));
    wpe_editor_destroy(editor);
}

/* Corner snap: a flat tile (under a moved, scaled parent) put against a tilted one, corner to corner. */
static void test_editor_snaps_box_corners(void) {
    WPE_Editor* editor = open_editor();
    run_ok(
        editor,
        "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"slope\", \"transform\": {\"position\": [10, "
        "2, "
        "0], \"euler\": [0, 0, 20], \"scale\": [4, 0.2, 4]}, \"mesh\": {\"model\": \"meshes/box.prim\"}}}");
    run_ok(editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"group\", \"transform\": {\"position\": "
           "[1, 1, 1], \"scale\": [2, 2, 2]}}}");
    const WPE_Entity slope = id_of(editor, "slope"), group = id_of(editor, "group");
    char command[320];
    snprintf(command, sizeof command,
             "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"flat\", \"parent\": %u, \"transform\": "
             "{\"scale\": [4, 0.2, 4]}, \"mesh\": {\"model\": \"meshes/box.prim\"}}}",
             group);
    run_ok(editor, command);
    const WPE_Entity flat = id_of(editor, "flat");
    /* The flat tile's +X top corner (1 + 2) onto the slope's -X top corner (2), which the slope's turn
     * lifts and pulls in: (-2, 0.1, -2) turned 20 degrees about Z, at (10, 2, 0). */
    const double c = cos(20.0 * 3.14159265358979 / 180.0), s = sin(20.0 * 3.14159265358979 / 180.0);
    const double target[3] = {10.0 - 2.0 * c - 0.1 * s, 2.0 - 2.0 * s + 0.1 * c, -2.0};
    /* The flat corner is at group + 2 * (position + (2, 0.1, -2)). */
    const double expected[3] = {(target[0] - 1.0) / 2.0 - 2.0, (target[1] - 1.0) / 2.0 - 0.1,
                                (target[2] - 1.0) / 2.0 + 2.0};
    const uint32_t steps = wpe_editor_undo_count(editor);
    snprintf(command, sizeof command,
             "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 3, \"target\": %u, \"target_corner\": 2}",
             flat, slope);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(steps + 1, wpe_editor_undo_count(editor));
    WPE_Vec3 at = position_of(editor, flat);
    for (int i = 0; i < 3; ++i)
        WPE_TEST_ASSERT_NEAR(expected[i], (double)at.v[i], 1e-4);
    /* The slope turned the other way round its own Y: its boxes follow (corner 0 is now at +X+Z). */
    snprintf(
        command, sizeof command,
        "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"transform\", \"value\": {\"position\": "
        "[0, 0, 0], \"euler\": [0, 180, 0], \"scale\": [4, 0.2, 4]}}",
        slope);
    run_ok(editor, command);
    snprintf(command, sizeof command,
             "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 0, \"target\": %u, \"target_corner\": 0}",
             flat, slope);
    run_ok(editor, command);
    at = position_of(editor, flat); /* The flat's (-2, -0.1, -2) corner onto (2, -0.1, 2). */
    const double turned[3] = {(2.0 - 1.0) / 2.0 + 2.0, (-0.1 - 1.0) / 2.0 + 0.1, (2.0 - 1.0) / 2.0 + 2.0};
    for (int i = 0; i < 3; ++i)
        WPE_TEST_ASSERT_NEAR(turned[i], (double)at.v[i], 1e-4);
    /* Undo puts it back. */
    run_ok(editor, "{\"cmd\": \"undo\"}");
    at = position_of(editor, id_of(editor, "flat"));
    for (int i = 0; i < 3; ++i)
        WPE_TEST_ASSERT_NEAR(expected[i], (double)at.v[i], 1e-4);
    /* Refused, with no undo step: a corner out of range, a target inside the entity (or itself), no box. */
    const WPE_Entity flat_now = id_of(editor, "flat"), slope_now = id_of(editor, "slope"),
                     group_now = id_of(editor, "group");
    const uint32_t before = wpe_editor_undo_count(editor);
    snprintf(command, sizeof command,
             "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 8, \"target\": %u, \"target_corner\": 0}",
             flat_now, slope_now);
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command,
             "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 1.5, \"target\": %u, \"target_corner\": 0}",
             flat_now, slope_now);
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command, "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 0, \"target\": %u}",
             flat_now, slope_now);
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command,
             "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 0, \"target\": %u, \"target_corner\": 0}",
             flat_now, flat_now);
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command,
             "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 0, \"target\": %u, \"target_corner\": 0}",
             group_now, flat_now);
    wpe_json_free(run(editor, command, false));
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"empty\", \"transform\": {}}}");
    const uint32_t with_empty = wpe_editor_undo_count(editor);
    WPE_TEST_ASSERT_EQ_UINT(before + 1, with_empty);
    snprintf(command, sizeof command,
             "{\"cmd\": \"snap_corner\", \"id\": %u, \"corner\": 0, \"target\": %u, \"target_corner\": 0}",
             id_of(editor, "empty"), slope_now);
    wpe_json_free(run(editor, command, false));
    WPE_TEST_ASSERT_EQ_UINT(with_empty, wpe_editor_undo_count(editor));
    wpe_editor_destroy(editor);
}

/* A key held when a play test stops must not still be held when the next one starts. */
static void test_editor_play_does_not_keep_keys_held(void) {
    WPE_Editor* editor = open_editor();
    WPE_Input* input = wpe_engine_input(wpe_editor_engine(editor));
    const WPE_Key w = WPE_KEY_A + ('w' - 'a');
    run_ok(editor, "{\"cmd\": \"play\"}");
    SDL_Event key;
    SDL_zero(key);
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.scancode = SDL_SCANCODE_W;
    key.key.down = true;
    wpe_engine_handle_event(wpe_editor_engine(editor), (const WPE_PlatformEvent*)&key);
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(wpe_input_key_down(input, w));
    run_ok(editor, "{\"cmd\": \"stop\"}"); /* W is still held down on the keyboard... */
    run_ok(editor, "{\"cmd\": \"play\"}");
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(!wpe_input_key_down(input, w)); /* ...but the game no longer sees it. */
    run_ok(editor, "{\"cmd\": \"stop\"}");
    wpe_editor_destroy(editor);
}

/* Playing, scripts are in the scene the editor has open, even after undo and redo rebuilt it from text. */
static void test_editor_play_knows_the_scene(void) {
    WPE_Editor* editor = open_editor();
    write_text(
        ROOT "/project/scripts/where.luau",
        "local W = {}\nfunction W:on_start() wpe.set_name(self.entity, wpe.get_scene()) end\nreturn W\n");
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"where\", \"script\": {\"path\": "
                   "\"scripts/where.luau\"}}}");
    run_ok(editor, "{\"cmd\": \"undo\"}");
    run_ok(editor, "{\"cmd\": \"redo\"}");
    run_ok(editor, "{\"cmd\": \"play\"}");
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    bool found = false;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_SCRIPT)});
    while (wpe_ecs_iter_next(&it))
        found = found || strcmp(wpe_scene_get_name(ecs, it.entity), "scenes/start.scene") == 0;
    WPE_TEST_ASSERT(found);
    run_ok(editor, "{\"cmd\": \"stop\"}");
    remove(ROOT "/project/scripts/where.luau");
    wpe_editor_destroy(editor);
}

/* A game holding the mouse (mouse look) gives it back on release_mouse and when paused, and can take it
 * again. */
static void test_editor_takes_the_mouse_back_from_the_game(void) {
    WPE_Editor* editor = open_editor();
    WPE_Input* input = wpe_engine_input(wpe_editor_engine(editor));
    run_ok(editor, "{\"cmd\": \"play\"}");
    wpe_input_set_mouse_captured(input, true); /* What wpe.set_mouse_captured(true) does. */
    WPE_TEST_ASSERT(wpe_input_mouse_captured(input));
    run_ok(editor, "{\"cmd\": \"release_mouse\"}");
    WPE_TEST_ASSERT(!wpe_input_mouse_captured(input));
    wpe_input_set_mouse_captured(input, true);
    run_ok(editor, "{\"cmd\": \"pause\"}");
    WPE_TEST_ASSERT(!wpe_input_mouse_captured(input));
    run_ok(editor, "{\"cmd\": \"stop\"}");
    wpe_editor_destroy(editor);
}

static WPE_Color pixel(WPE_Editor* editor, uint32_t x, uint32_t y) {
    const WPE_Framebuffer* fb = wpe_renderer_framebuffer(wpe_engine_renderer(wpe_editor_engine(editor)));
    return fb->color[y * fb->width + x];
}

static void test_editor_2d_view_shows_the_game_and_its_ui(void) {
    WPE_Editor* editor = open_editor();
    WPE_Engine* engine = wpe_editor_engine(editor);
    WPE_TEST_ASSERT(!wpe_editor_view(editor).view_2d);
    WPE_TEST_ASSERT_NEAR(8.0, wpe_editor_view(editor).snap_ui, 0);
    /* An 8x8 green square in the top-left corner. */
    run_ok(editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"hud\", \"ui\": {\"anchor_max\": [0, 0], "
           "\"offset_max\": [8, 8]}, \"sprite\": {\"color\": [0, 1, 0, 1]}}}");
    WPE_JsonDocument* list = run(editor, "{\"cmd\": \"list_entities\"}", true);
    bool listed = false;
    for (uint32_t i = 0; i < wpe_json_count(result_of(list)); ++i) {
        const WPE_JsonValue* components = wpe_json_get(wpe_json_at(result_of(list), i), "components");
        for (uint32_t c = 0; c < wpe_json_count(components); ++c)
            listed = listed || strcmp(wpe_json_string(wpe_json_at(components, c)), "sprite") == 0;
    }
    wpe_json_free(list);
    WPE_TEST_ASSERT(listed);

    /* The 3D view: the editor camera, without the UI. */
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(!wpe_engine_draws_ui(engine));
    WPE_TEST_ASSERT_EQ_UINT(wpe_editor_camera(editor), wpe_engine_camera(engine));
    WPE_TEST_ASSERT(pixel(editor, 2, 2) != 0xFF00FF00u);

    /* The 2D view: the scene's camera and the UI over it; never saved or undone. */
    WPE_JsonDocument* view =
        run(editor, "{\"cmd\": \"set_view\", \"value\": {\"mode\": \"2d\", \"snap_ui\": 4}}", true);
    WPE_TEST_ASSERT_EQ_STR("2d", wpe_json_string(wpe_json_get(result_of(view), "mode")));
    wpe_json_free(view);
    WPE_TEST_ASSERT(wpe_editor_view(editor).view_2d);
    WPE_TEST_ASSERT_NEAR(4.0, wpe_editor_view(editor).snap_ui, 0);
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(wpe_engine_draws_ui(engine) && wpe_engine_draws_scene(engine));
    WPE_TEST_ASSERT_EQ_UINT(id_of(editor, "camera"), wpe_engine_camera(engine));
    WPE_TEST_ASSERT_EQ_UINT(0xFF00FF00u, pixel(editor, 2, 2));
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"mode\": \"4d\"}}", false));
    wpe_json_free(run(editor, "{\"cmd\": \"set_view\", \"value\": {\"snap_ui\": 0}}", false));

    /* A scene without a camera is a 2D scene: the clear color under the UI. */
    char command[96];
    snprintf(command, sizeof command, "{\"cmd\": \"delete_entity\", \"id\": %u}", id_of(editor, "camera"));
    run_ok(editor, command);
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(!wpe_engine_draws_scene(engine));
    WPE_TEST_ASSERT_EQ_UINT(0xFF00FF00u, pixel(editor, 2, 2));
    WPE_TEST_ASSERT_EQ_UINT(pixel(editor, 32, 24), pixel(editor, 60, 44)); /* The box isn't drawn. */

    /* Play mode shows the game, UI included, whichever view is chosen. */
    run_ok(editor, "{\"cmd\": \"set_view\", \"value\": {\"mode\": \"3d\"}}");
    run_ok(editor, "{\"cmd\": \"play\"}");
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(wpe_engine_draws_ui(engine) && wpe_engine_draws_scene(engine));
    WPE_TEST_ASSERT_EQ_UINT(0xFF00FF00u, pixel(editor, 2, 2));
    run_ok(editor, "{\"cmd\": \"stop\"}");
    WPE_TEST_ASSERT_OK(wpe_editor_frame(editor, 1.0 / 60.0));
    WPE_TEST_ASSERT(!wpe_engine_draws_ui(engine));
    wpe_editor_destroy(editor);
}

/* The id of the first listed entity named `name`. */
static WPE_Entity id_of(WPE_Editor* editor, const char* name) {
    WPE_JsonDocument* list = run(editor, "{\"cmd\": \"list_entities\"}", true);
    WPE_Entity id = WPE_ENTITY_NULL;
    for (uint32_t i = 0; i < wpe_json_count(result_of(list)) && !id; ++i) {
        const WPE_JsonValue* e = wpe_json_at(result_of(list), i);
        const char* n = wpe_json_string(wpe_json_get(e, "name"));
        if (n && strcmp(n, name) == 0) id = (WPE_Entity)wpe_json_number(wpe_json_get(e, "id"), 0);
    }
    wpe_json_free(list);
    return id;
}

static float light_intensity(WPE_Editor* editor, WPE_Entity e) {
    const WPE_Light* light =
        wpe_ecs_get_component(wpe_engine_ecs(wpe_editor_engine(editor)), e, WPE_COMP_LIGHT);
    WPE_TEST_ASSERT(light != NULL);
    return light->intensity;
}

static void test_editor_prefab_commands(void) {
    WPE_Editor* editor = open_editor();
    char command[512];
    /* A lamp with a bulb child, saved as a prefab: it becomes an instance in place. */
    run_ok(editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"lamp\", \"light\": {\"type\": \"point\", "
           "\"intensity\": 2}}}");
    const WPE_Entity lamp = id_of(editor, "lamp");
    snprintf(
        command, sizeof command,
        "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"bulb\", \"parent\": %u, \"mesh\": {\"model\": "
        "\"meshes/box.prim\"}}}",
        lamp);
    run_ok(editor, command);
    snprintf(command, sizeof command,
             "{\"cmd\": \"save_prefab\", \"id\": %u, \"path\": \"prefabs/lamp.prefab\"}", lamp);
    WPE_JsonDocument* saved = run(editor, command, true);
    WPE_TEST_ASSERT(!wpe_json_bool(wpe_json_get(result_of(saved), "reloaded"), true));
    wpe_json_free(saved);
    int64_t written = 0;
    WPE_TEST_ASSERT_OK(wpe_file_modified_time(ROOT "/project/prefabs/lamp.prefab", &written));
    WPE_JsonDocument* list = run(editor, "{\"cmd\": \"list_entities\"}", true);
    uint32_t members = 0;
    for (uint32_t i = 0; i < wpe_json_count(result_of(list)); ++i)
        members += wpe_json_get(wpe_json_at(result_of(list), i), "prefab") != NULL;
    WPE_TEST_ASSERT_EQ_UINT(2, members);
    wpe_json_free(list);

    /* A second instance, as an agent places one; members can't be moved out of an instance. */
    run_ok(editor,
           "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"lamp 2\", \"transform\": {\"position\": "
           "[5, 0, 0]}, \"prefab\": {\"path\": \"prefabs/lamp.prefab\"}}}");
    WPE_TEST_ASSERT(id_of(editor, "lamp 2") != WPE_ENTITY_NULL);
    wpe_log_set_stderr_enabled(false);
    snprintf(command, sizeof command, "{\"cmd\": \"set_parent\", \"id\": %u, \"parent\": null}",
             id_of(editor, "bulb"));
    wpe_json_free(run(editor, command, false));
    wpe_log_set_stderr_enabled(true);

    /* Applying a change to one instance reloads the scene so the other one gets it too. */
    snprintf(
        command, sizeof command,
        "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"light\", \"value\": {\"type\": \"point\", "
        "\"intensity\": 7}}",
        lamp);
    run_ok(editor, command);
    snprintf(command, sizeof command, "{\"cmd\": \"apply_prefab\", \"id\": %u}", lamp);
    WPE_JsonDocument* applied = run(editor, command, true);
    WPE_TEST_ASSERT(wpe_json_bool(wpe_json_get(result_of(applied), "reloaded"), false));
    wpe_json_free(applied);
    WPE_TEST_ASSERT_NEAR(7.0, light_intensity(editor, id_of(editor, "lamp 2")), 1e-6);

    /* An override can be reverted alone, or the whole instance rebuilt. */
    const WPE_Entity second = id_of(editor, "lamp 2");
    snprintf(
        command, sizeof command,
        "{\"cmd\": \"set_component\", \"id\": %u, \"component\": \"light\", \"value\": {\"type\": \"spot\"}}",
        second);
    run_ok(editor, command);
    snprintf(command, sizeof command, "{\"cmd\": \"revert_prefab\", \"id\": %u, \"component\": \"light\"}",
             second);
    run_ok(editor, command);
    WPE_TEST_ASSERT_NEAR(7.0, light_intensity(editor, second), 1e-6);
    snprintf(command, sizeof command, "{\"cmd\": \"revert_prefab\", \"id\": %u}", second);
    WPE_JsonDocument* rebuilt = run(editor, command, true);
    const WPE_Entity fresh = (WPE_Entity)wpe_json_number(result_of(rebuilt), 0);
    wpe_json_free(rebuilt);
    WPE_TEST_ASSERT(fresh != second && fresh == id_of(editor, "lamp 2"));

    /* Saved scenes refer to the prefab; unpacking makes plain entities; undo brings the link back. */
    run_ok(editor, "{\"cmd\": \"save_scene\", \"path\": \"scenes/lamps.scene\"}");
    char* text = NULL;
    size_t size = 0;
    WPE_TEST_ASSERT_OK(wpe_file_read_all(ROOT "/project/scenes/lamps.scene", (void**)&text, &size));
    WPE_TEST_ASSERT(strstr(text, "\"path\": \"prefabs/lamp.prefab\"") != NULL &&
                    strstr(text, "\"bulb\"") == NULL);
    wpe_free(text);
    snprintf(command, sizeof command, "{\"cmd\": \"unpack_prefab\", \"id\": %u}", fresh);
    run_ok(editor, command);
    WPE_TEST_ASSERT_EQ_UINT(
        WPE_ENTITY_NULL, wpe_prefab_root(wpe_engine_ecs(wpe_editor_engine(editor)), id_of(editor, "lamp 2")));
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT(wpe_prefab_root(wpe_engine_ecs(wpe_editor_engine(editor)), id_of(editor, "lamp 2")) !=
                    WPE_ENTITY_NULL);
    wpe_log_set_stderr_enabled(false);
    snprintf(command, sizeof command, "{\"cmd\": \"apply_prefab\", \"id\": %u}", id_of(editor, "box"));
    wpe_json_free(run(editor, command, false)); /* Not an instance. */
    snprintf(command, sizeof command, "{\"cmd\": \"save_prefab\", \"id\": %u, \"path\": \"prefabs/x.scene\"}",
             id_of(editor, "box"));
    wpe_json_free(run(editor, command, false)); /* Not a prefab path. */
    wpe_log_set_stderr_enabled(true);
    wpe_editor_destroy(editor);
}

/* The places of `names` (children of one parent) among their siblings, as a string of digits. */
static void sibling_places(WPE_Editor* editor, const char* const* names, uint32_t count, char* out) {
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    for (uint32_t i = 0; i < count; ++i)
        out[i] = (char)('0' + wpe_scene_sibling_index(ecs, id_of(editor, names[i])));
    out[count] = '\0';
}

static void test_editor_orders_siblings(void) {
    WPE_Editor* editor = open_editor();
    char command[256], places[8];
    static const char* const names[] = {"order_a", "order_b", "order_c"};
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"order_menu\", \"ui\": {}}}");
    const WPE_Entity menu = id_of(editor, "order_menu");
    for (uint32_t i = 0; i < 3; ++i) {
        snprintf(command, sizeof command,
                 "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"%s\", \"parent\": %u, \"ui\": {}}}",
                 names[i], menu);
        run_ok(editor, command);
    }
    /* The last one first (drawn under the others), one undo step. */
    const uint32_t undo_steps = wpe_editor_undo_count(editor);
    snprintf(command, sizeof command, "{\"cmd\": \"set_sibling_index\", \"id\": %u, \"index\": 0}",
             id_of(editor, "order_c"));
    run_ok(editor, command);
    sibling_places(editor, names, 3, places);
    WPE_TEST_ASSERT_EQ_STR("120", places);
    WPE_TEST_ASSERT_EQ_UINT(undo_steps + 1, wpe_editor_undo_count(editor));
    run_ok(editor, command); /* Already there: no new step. */
    WPE_TEST_ASSERT_EQ_UINT(undo_steps + 1, wpe_editor_undo_count(editor));

    /* The order survives saving and loading (scenes write children in order). */
    run_ok(editor, "{\"cmd\": \"save_scene\", \"path\": \"scenes/order.scene\"}");
    run_ok(editor, "{\"cmd\": \"load_scene\", \"path\": \"scenes/order.scene\"}");
    sibling_places(editor, names, 3, places);
    WPE_TEST_ASSERT_EQ_STR("120", places);

    /* set_parent with an index: out to a new parent and back in at a place, each in one step. */
    run_ok(editor, "{\"cmd\": \"create_entity\", \"entity\": {\"name\": \"order_other\", \"ui\": {}}}");
    snprintf(command, sizeof command, "{\"cmd\": \"set_parent\", \"id\": %u, \"parent\": %u}",
             id_of(editor, "order_a"), id_of(editor, "order_other"));
    run_ok(editor, command);
    snprintf(command, sizeof command, "{\"cmd\": \"set_parent\", \"id\": %u, \"parent\": %u, \"index\": 1}",
             id_of(editor, "order_a"), id_of(editor, "order_menu"));
    run_ok(editor, command);
    sibling_places(editor, names, 3, places);
    WPE_TEST_ASSERT_EQ_STR("120", places); /* c, a, b. */
    run_ok(editor, "{\"cmd\": \"undo\"}");
    WPE_TEST_ASSERT(wpe_scene_get_parent(wpe_engine_ecs(wpe_editor_engine(editor)),
                                         id_of(editor, "order_a")) == id_of(editor, "order_other"));

    /* Roots keep creation order; prefab members and bad indices are refused. */
    wpe_log_set_stderr_enabled(false);
    snprintf(command, sizeof command, "{\"cmd\": \"set_sibling_index\", \"id\": %u, \"index\": 0}",
             id_of(editor, "order_menu"));
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command, "{\"cmd\": \"set_sibling_index\", \"id\": %u, \"index\": -1}",
             id_of(editor, "order_b"));
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command, "{\"cmd\": \"set_sibling_index\", \"id\": %u}",
             id_of(editor, "order_b"));
    wpe_json_free(run(editor, command, false));
    snprintf(command, sizeof command, "{\"cmd\": \"set_parent\", \"id\": %u, \"parent\": null, \"index\": 0}",
             id_of(editor, "order_b"));
    wpe_json_free(run(editor, command, false));
    wpe_log_set_stderr_enabled(true);
    sibling_places(editor, names + 1, 2, places);
    WPE_TEST_ASSERT_EQ_STR("10", places); /* c, b: unchanged by the refusals. */
    wpe_editor_destroy(editor);
}

/* The model behind the mesh of the entity named `name` (or of its first child: an instantiated model). */
static const WPE_Model* model_of(WPE_Editor* editor, const char* name) {
    WPE_Ecs* ecs = wpe_engine_ecs(wpe_editor_engine(editor));
    const WPE_Entity e = entity_named(editor, name);
    const WPE_MeshRenderer* mesh = wpe_ecs_get_component(ecs, e, WPE_COMP_MESH);
    const WPE_Hierarchy* h = wpe_ecs_get_component(ecs, e, WPE_COMP_HIERARCHY);
    if (!mesh && h) mesh = wpe_ecs_get_component(ecs, h->first_child, WPE_COMP_MESH);
    WPE_TEST_ASSERT(mesh != NULL);
    return mesh->model;
}

static void test_editor_reloads_changed_assets(void) {
    WPE_Editor* editor = open_editor();
    WPE_AssetManager* assets = wpe_engine_assets(wpe_editor_engine(editor));
    run_ok(editor, "{\"cmd\": \"set_view\", \"value\": {\"hot_reload\": false}}"); /* Only by command here. */
    /* A script instantiates the model too (the scripts keep it cached). */
    run_ok(editor, "{\"cmd\": \"run_lua\", \"code\": \"wpe.set_name(wpe.instantiate('meshes/box.prim'), "
                   "'copy')\"}");
    run_ok(editor, "{\"cmd\": \"camera\", \"position\": [20, 3, 4], \"target\": [0, 0, 0]}");
    const uint32_t undo_steps = wpe_editor_undo_count(editor);
    const uint32_t box_vertices = model_of(editor, "box")->vertex_count;
    WPE_JsonDocument* none = run(editor, "{\"cmd\": \"reload_assets\"}", true);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_json_number(wpe_json_get(result_of(none), "reloaded"), -1), 0);
    wpe_json_free(none);

    /* The file changes (a new export). */
    const char* path = ROOT "/project/meshes/box.prim";
    rewrite(path, "{\"shape\": \"sphere\", \"radius\": 0.5, \"rings\": 10, \"segments\": 10}");
    WPE_JsonDocument* reply = run(editor, "{\"cmd\": \"reload_assets\"}", true);
    WPE_TEST_ASSERT_NEAR(1.0, wpe_json_number(wpe_json_get(result_of(reply), "reloaded"), 0), 0);
    wpe_json_free(reply);

    /* The scene shows it (both entities), and it was no edit; the editor camera stayed. */
    WPE_TEST_ASSERT(model_of(editor, "box")->vertex_count != box_vertices);
    WPE_TEST_ASSERT_EQ_UINT(model_of(editor, "box")->vertex_count, model_of(editor, "copy")->vertex_count);
    WPE_TEST_ASSERT_EQ_UINT(undo_steps, wpe_editor_undo_count(editor));
    WPE_TEST_ASSERT(wpe_editor_dirty(editor));
    const WPE_Transform* camera = wpe_ecs_get_component(wpe_engine_ecs(wpe_editor_engine(editor)),
                                                        wpe_editor_camera(editor), WPE_COMP_TRANSFORM);
    WPE_TEST_ASSERT_NEAR(20.0, camera->position.x, 1e-4);
    /* The scripts' cache moved to the new model, and the old one is gone. */
    run_ok(editor, "{\"cmd\": \"run_lua\", \"code\": \"wpe.set_name(wpe.instantiate('meshes/box.prim'), "
                   "'copy2')\"}");
    WPE_TEST_ASSERT_EQ_UINT(model_of(editor, "box")->vertex_count, model_of(editor, "copy2")->vertex_count);
    const WPE_AssetHandle current = wpe_asset_find(assets, WPE_ASSET_MODEL, "meshes/box.prim");
    WPE_TEST_ASSERT(!wpe_asset_is_outdated(assets, current));
    WPE_TEST_ASSERT_EQ_UINT(4, wpe_asset_ref_count(assets, current)); /* 3 entities + the scripts' cache. */

    /* Play picks up a change by itself (hot reload off, as here, or not yet run). */
    const uint32_t sphere_vertices = model_of(editor, "box")->vertex_count;
    rewrite(path, "{\"shape\": \"box\"}");
    run_ok(editor, "{\"cmd\": \"play\"}");
    WPE_TEST_ASSERT(model_of(editor, "box")->vertex_count != sphere_vertices);
    run_ok(editor, "{\"cmd\": \"stop\"}");
    WPE_TEST_ASSERT(model_of(editor, "box")->vertex_count != sphere_vertices);
    wpe_editor_destroy(editor);
}

WPE_TEST_MAIN(
    WPE_TEST_CASE(test_editor_coalesces_continuous_edits), WPE_TEST_CASE(test_editor_prefab_commands),
    WPE_TEST_CASE(test_editor_orders_siblings), WPE_TEST_CASE(test_editor_2d_view_shows_the_game_and_its_ui),
    WPE_TEST_CASE(test_editor_play_does_not_keep_keys_held), WPE_TEST_CASE(test_editor_play_knows_the_scene),
    WPE_TEST_CASE(test_editor_takes_the_mouse_back_from_the_game),
    WPE_TEST_CASE(test_editor_fits_colliders_to_meshes), WPE_TEST_CASE(test_editor_snaps_box_corners),
    WPE_TEST_CASE(test_editor_guards_unsaved_changes), WPE_TEST_CASE(test_editor_focus_frames_the_selection),
    WPE_TEST_CASE(test_editor_snap_settings), WPE_TEST_CASE(test_editor_view_settings_and_overlays),
    WPE_TEST_CASE(test_editor_physics_follows_edits), WPE_TEST_CASE(test_editor_navigation),
    WPE_TEST_CASE(test_editor_hot_reloads_scripts), WPE_TEST_CASE(test_editor_script_files),
    WPE_TEST_CASE(test_editor_new_script), WPE_TEST_CASE(test_editor_neutral_lut_and_zones),
    WPE_TEST_CASE(test_editor_asset_files), WPE_TEST_CASE(test_editor_every_api_function_is_documented),
    WPE_TEST_CASE(test_editor_script_properties), WPE_TEST_CASE(test_editor_opens_project_in_edit_mode),
    WPE_TEST_CASE(test_editor_edits_with_undo_and_redo), WPE_TEST_CASE(test_editor_duplicate_copies_children),
    WPE_TEST_CASE(test_editor_multi_selection), WPE_TEST_CASE(test_editor_multi_duplicate_and_delete),
    WPE_TEST_CASE(test_editor_gizmo_moves_the_selection), WPE_TEST_CASE(test_editor_corner_snap_drag),
    WPE_TEST_CASE(test_editor_set_parent_many), WPE_TEST_CASE(test_editor_hierarchy_drag_moves_the_selection),
    WPE_TEST_CASE(test_editor_scenes_environment_and_screenshots),
    WPE_TEST_CASE(test_editor_play_mode_restores_the_scene),
    WPE_TEST_CASE(test_editor_reloads_changed_assets))
