/**
 * @file project.h
 * @brief Project settings: the "project.json" file at the root of a game's assets, read by the
 *        runtime at startup (display, simulation rate, audio levels, input actions, start scene).
 *
 * Format (documented in docs/scenes.md):
 *
 * @code
 * {
 *   "format": "wpe.project", "version": 1,
 *   "name": "My Game", "start_scene": "scenes/level1.scene", "font": "fonts/small.png",
 *   "display": {"width": 320, "height": 240, "scale": 3, "vsync": true, "resizable": true,
 *               "fullscreen": false, "scaling": "integer", "alt_enter": true},
 *   "simulation": {"fixed_rate": 60, "max_steps": 8, "interpolate": true}, "assets": {"max_texture_size":
 * 256}, "audio": {"master": 1, "effects": 1, "music": 0.8, "voice": 1, "ui": 1, "duck_volume": 0.35,
 *             "duck_attack": 0.15, "duck_release": 0.6},
 *   "scripting": {"memory_limit_mb": 64, "time_limit_ms": 250},
 *   "prefabs": {"crate": "meshes/crate.prim", "figure": "meshes/RiggedFigure.glb"},
 *   "network": {"port": 47810, "discovery_port": 47809, "max_players": 4, "timeout_ms": 5000,
 *               "tick_rate": 30, "interpolation_ms": 100},
 *   "input": {
 *     "keyboard_player": 1, "stick_deadzone": 0.2, "stick_outer": 0.95, "trigger_deadzone": 0.1,
 *     "press_threshold": 0.5,
 *     "actions": {
 *       "move_x": [{"key": "d"}, {"key": "a", "scale": -1}, {"pad_axis": "left_x"}],
 *       "jump": [{"key": "space"}, {"pad_button": "south"}],
 *       "menu_up": [{"pad_axis": "left_y", "range": "negative"}, {"key": "up"}]
 *     }
 *   }
 * }
 * @endcode
 *
 * Every key is optional except "format" and "version"; reading is strict (unknown keys are errors).
 *
 * The player's changed bindings live beside their saved data (WPE_BINDINGS_FILE, wpe_bindings_parse), and so
 * do their display choices (WPE_DISPLAY_FILE, wpe_display_parse).
 *
 * - Dependencies: core (JSON), vfs, input, audio, platform (WPE_WindowScaling)
 * - Thread affinity: any thread
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_ENGINE_PROJECT_H
#define WPE_ENGINE_PROJECT_H

#include <stdint.h>

#include "audio/audio.h"
#include "core/json.h"
#include "core/result.h"
#include "input/input.h"
#include "network/network.h"
#include "platform/platform.h"
#include "vfs/vfs.h"

#define WPE_PROJECT_FORMAT_VERSION 1u
/** Asset path of the project file inside a game's VFS. */
#define WPE_PROJECT_FILE "project.json"
#define WPE_PROJECT_NAME_MAX 64u
#define WPE_PROJECT_MAX_PREFABS 64u

/** Multiplayer settings ("network" in project.json; see docs/networking.md). */
typedef struct WPE_ProjectNetwork {
    uint16_t port;           /* UDP port a host listens on (1..65535; default 47810). */
    uint16_t discovery_port; /* UDP port of LAN discovery (1..65535; default 47809). */
    uint32_t max_players;    /* Players in a game, the host included (2..8; default 4). */
    uint32_t timeout_ms;     /* A silent player is dropped after this (1000..60000; default 5000). */
    double tick_rate;        /* Entity states sent per second (1..120; default 30). */
    double interpolation_ms; /* Remote entities are shown this far in the past (0..1000; default 100). */
} WPE_ProjectNetwork;

/** A named prefab: scripts call wpe.instantiate(name) for the model at `path`. */
typedef struct WPE_ProjectPrefab {
    char name[WPE_PROJECT_NAME_MAX];
    char path[WPE_VFS_PATH_MAX];
} WPE_ProjectPrefab;

typedef struct WPE_ProjectSettings {
    char name[WPE_PROJECT_NAME_MAX];    /* Window title. */
    char start_scene[WPE_VFS_PATH_MAX]; /* Loaded at startup ("" = start empty). */
    char font[WPE_VFS_PATH_MAX];        /* Font sheet for text ("" = the built-in font). */
    uint32_t width, height;             /* Framebuffer resolution (16..4096). */
    uint32_t scale;                     /* Initial window size multiplier (1..16). */
    bool vsync, resizable, fullscreen;
    bool alt_enter;                     /* Alt+Enter switches fullscreen (default true). */
    WPE_WindowScaling scaling;          /* "integer" (default), "fit" or "stretch" (WPE_WindowScaling). */
    double fixed_rate;                  /* Simulation steps per second (1..1000). */
    uint32_t max_steps;                 /* Fixed steps per frame before the clock drops time (1..64). */
    bool interpolate;                   /* Draw what the fixed steps move between its last two poses (default
                                           true; "interpolate" in "simulation"). */
    uint32_t max_texture_size;          /* Model texture cap (0 = original size). */
    float volumes[WPE_AUDIO_BUS_COUNT]; /* Bus gains (master, effects, music, voice). */
    WPE_AudioDucking ducking;           /* "duck_volume", "duck_attack", "duck_release" in "audio". */
    uint32_t script_memory_mb;          /* Luau heap limit (1..4096). */
    double script_time_limit_ms;        /* Per-callback budget (1..60000). */
    WPE_InputSettings input;            /* keyboard_player is 0-based here, 1-based in the file. */
    WPE_InputActionDesc actions[WPE_INPUT_MAX_ACTIONS];
    uint32_t action_count;
    WPE_ProjectPrefab prefabs[WPE_PROJECT_MAX_PREFABS];
    uint32_t prefab_count;
    WPE_ProjectNetwork network;
} WPE_ProjectSettings;

/** Fills `out` with the defaults: 320x240 at scale 3, 60 Hz, unit volumes, no actions. @thread_safety Any
 * thread */
void wpe_project_settings_default(WPE_ProjectSettings* out);

/**
 * Parses a project document. `out` is reset to the defaults first; on failure it holds defaults.
 *
 * @param name Used in error messages.
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_PARSE (logged with the line);
 *         WPE_RESULT_ERROR_UNSUPPORTED (newer format version); WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_project_parse(const char* text, size_t size, const char* name, WPE_ProjectSettings* out);

/** Reads and parses WPE_PROJECT_FILE from a VFS; also returns WPE_RESULT_ERROR_NOT_FOUND (logged).
 * @thread_safety Any thread */
WPE_Result wpe_project_load(const WPE_Vfs* vfs, WPE_ProjectSettings* out);

/**
 * Writes a project document (every setting, so the file documents itself).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_INVALID_ARG (a binding that
 *         has no name, i.e. a key code outside the named set; logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_project_write(const WPE_ProjectSettings* settings, WPE_JsonWriter* writer);

/* ---- The player's bindings ------------------------------------------------------------------------- */

/** The file of the player's own bindings in the game's save directory (wpe.save_data names can't hold a dot,
 * so no save collides with it). */
#define WPE_BINDINGS_FILE "wpe.bindings.json"
#define WPE_BINDINGS_FORMAT_VERSION 1u

/**
 * Applies a player's bindings document to the input's actions:
 *
 * @code
 * {"format": "wpe.bindings", "version": 1, "actions": {"jump": [{"key": "k"}, {"pad_button": "south"}]}}
 * @endcode
 *
 * Each action listed gets the bindings listed (the project file's binding schema). Actions the project no
 * longer has are skipped with a warning. All or nothing: a malformed document changes no action.
 *
 * @param name Used in messages.
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_PARSE (logged with the line);
 *         WPE_RESULT_ERROR_UNSUPPORTED (a newer version; logged); WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Main thread only (the input's)
 */
WPE_Result wpe_bindings_parse(const char* text, size_t size, const char* name, WPE_Input* input);

/**
 * Writes the bindings document of every action whose bindings differ from its defaults (an empty "actions"
 * object when none do).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_INVALID_ARG (a binding without a name;
 *         logged).
 *
 * @thread_safety Main thread only (the input's)
 */
WPE_Result wpe_bindings_write(const WPE_Input* input, WPE_JsonWriter* writer);

/* ---- The player's display choices ---------------------------------------------------------------- */

/** The file of the player's display choices in the game's save directory (beside WPE_BINDINGS_FILE). */
#define WPE_DISPLAY_FILE "wpe.display.json"
#define WPE_DISPLAY_FORMAT_VERSION 1u

/** @return The display the project starts with ("display" in project.json). @thread_safety Any thread */
WPE_DisplaySettings wpe_project_display(const WPE_ProjectSettings* settings);

/**
 * Reads a player's display document over `io` (keys left out keep their values):
 *
 * @code
 * {"format": "wpe.display", "version": 1, "fullscreen": true, "scaling": "integer", "scale": 3, "vsync":
 * true}
 * @endcode
 *
 * All or nothing: on failure `io` is unchanged.
 *
 * @param name Used in messages.
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_PARSE (logged with the line);
 *         WPE_RESULT_ERROR_UNSUPPORTED (a newer version; logged); WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_display_parse(const char* text, size_t size, const char* name, WPE_DisplaySettings* io);

/** Writes a display document (every key). @return WPE_RESULT_OK or WPE_RESULT_ERROR_NULL_ARG. @thread_safety
 * Any thread */
WPE_Result wpe_display_write(const WPE_DisplaySettings* settings, WPE_JsonWriter* writer);

/** The template new projects start from when none is named: a camera, a sun, a ground and a spinning cube. */
#define WPE_PROJECT_DEFAULT_TEMPLATE "empty"

/** @return How many project templates are built in. @thread_safety Any thread */
uint32_t wpe_project_template_count(void);

/** @return The name of template `index` (static storage), or NULL past the end. Templates are the
 *          directories of templates/ in the engine's source tree, embedded at build time. @thread_safety Any
 *          thread */
const char* wpe_project_template_name(uint32_t index);

/**
 * Creates a new project in an OS directory (made if missing) from a built-in template: the template's
 * files, with the project's name set in project.json, and the `willpowerengine` Claude skill
 * (wpe_project_install_skill()).
 *
 * @param template_name A template's name; NULL means WPE_PROJECT_DEFAULT_TEMPLATE.
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_INVALID_ARG (an empty or too long
 *         name, or a too long path); WPE_RESULT_ERROR_NOT_FOUND (no such template);
 *         WPE_RESULT_ERROR_ALREADY_EXISTS (the directory has files: nothing is overwritten);
 *         WPE_RESULT_ERROR_IO. Errors are logged.
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_project_create(const char* os_directory, const char* name, const char* template_name);

/* ---- The Claude skill in a project ---------------------------------------------------------------- */

/** Where a project keeps its copy of the `willpowerengine` skill, relative to the project's directory. */
#define WPE_PROJECT_SKILL_DIR ".claude/skills/willpowerengine"

typedef enum WPE_SkillStatus {
    WPE_SKILL_MISSING = 0, /* The project has no copy (made before projects got one, or deleted). */
    WPE_SKILL_CURRENT,     /* The copy this engine build installs. */
    WPE_SKILL_OUTDATED,    /* Another engine build's copy (or edited by hand): --update-skill replaces it. */
} WPE_SkillStatus;

/**
 * Installs (or replaces) the `willpowerengine` Claude skill in a project, so Claude can help with the game
 * outside the engine's repository: WPE_PROJECT_SKILL_DIR/SKILL.md, and references/ with the docs it points to
 * (scripting, scenes, runtime, editor, navigation, networking, assets), all as this engine build has them.
 * The skill's front matter records the engine version and a `skill_id` of its content. Files of an older copy
 * that this one doesn't have are removed; nothing else in the project is touched. wpe_project_create() calls
 * it.
 *
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_NOT_FOUND (no such directory);
 *         WPE_RESULT_ERROR_INVALID_ARG (too long a path); WPE_RESULT_ERROR_IO. Errors are logged.
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_project_install_skill(const char* os_directory);

/** @return Whether a project's skill is missing, this build's, or another's (by its `skill_id`).
 * @thread_safety Any thread */
WPE_SkillStatus wpe_project_skill_status(const char* os_directory);

/** @return This build's skill id (16 hex digits): a hash of the engine version, the skill and its docs.
 * @thread_safety Any thread */
const char* wpe_project_skill_id(void);

#endif /* WPE_ENGINE_PROJECT_H */
