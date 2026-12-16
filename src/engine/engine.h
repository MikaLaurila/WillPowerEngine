/**
 * @file engine.h
 * @brief The game runtime: owns every subsystem of a running game, loads its project and scenes
 *        and runs the frame loop. The standalone runtime (and later the editor's play mode) is a
 *        thin shell around it.
 *
 * A game is a set of files reached through one VFS: a development directory or a `.pak` archive
 * (possibly embedded in the game executable, see export.h). Its root holds `project.json`
 * (project.h), which names the start scene (scene_file.h).
 *
 * Frame (wpe_engine_frame()):
 *  1. Input: OS events are pumped into the input module and actions evaluated. A multiplayer
 *     session (wpe_engine_net_start()) takes its events: a player follows the host's scene.
 *  2. Simulation: the UI's focus and clicks (scripts' on_blur/on_focus, on_click), fixed steps (scripts'
 *     on_fixed_update, navigation agents, physics, collision callbacks, scripts' on_nav_arrived and
 *     on_nav_failed), then the scripts' on_update, animation,
 *     transforms and audio.
 *  3. Rendering from the scene camera (a scene without one is 2D: only the clear color), the
 *     scene's post-processing, then the UI and the scripts' 2D drawing on top (not
 *     post-processed), and presenting to the window.
 *  4. Requests made by scripts during the frame (wpe.load_scene, wpe.quit) take effect, and the
 *     session's queued messages are sent.
 *
 * Headless engines (no window) still render, so frames can be captured with
 * wpe_engine_screenshot(); audio mixes without a device, in step with the frame time.
 *
 * - Dependencies: every engine module
 * - Thread affinity: main thread only
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_ENGINE_ENGINE_H
#define WPE_ENGINE_ENGINE_H

#include <stdint.h>

#include "assets/asset_manager.h"
#include "audio/audio.h"
#include "core/profile.h"
#include "core/result.h"
#include "ecs/ecs.h"
#include "engine/export.h"
#include "engine/prefab.h"
#include "engine/project.h"
#include "engine/replication.h"
#include "engine/scene_file.h"
#include "input/input.h"
#include "navigation/nav_agents.h"
#include "navigation/navigation.h"
#include "network/network.h"
#include "physics/physics.h"
#include "renderer/renderer.h"
#include "script/script.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

typedef struct WPE_Engine WPE_Engine;

typedef struct WPE_EngineDesc {
    /* The game's files: exactly one of these. */
    const char* project_dir; /* An OS directory (development; scripts can be hot-reloaded). */
    const char* pak_path;    /* An archive, or an executable carrying one. */

    const char* scene; /* Scene to start with instead of the project's start scene (NULL = project's). */
    bool headless;     /* No window: nothing is shown and no audio device is opened. */
    /* No window of its own, for hosts such as the editor: the host shows the framebuffer
     * (wpe_engine_renderer()) and forwards OS events with wpe_engine_handle_event(). Audio still
     * plays through a device. */
    bool embedded;
    bool no_audio_device; /* Mix audio without an output device even with a window (silent). */
    uint32_t workers;     /* Render worker threads (0 = one per core). */
    /* Where wpe.save_data keeps its files. NULL: the user's directory for the game,
     * wpe_platform_save_directory("WillPowerEngine", <project name>). Either is made, if missing, when a
     * script first saves or loads. */
    const char* save_dir;
    /* Open the window with the player's display choices (WPE_DISPLAY_FILE, kept when scripts call
     * wpe.set_display) instead of the project's, so a fullscreen player never sees a window first. */
    bool player_display;
} WPE_EngineDesc;

/**
 * Starts a game: mounts its files, reads project.json, creates every subsystem and loads the start
 * scene.
 *
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_INVALID_ARG (not exactly one
 *         of project_dir and pak_path); project, mount, subsystem or scene errors (all logged).
 *
 * @thread_safety Main thread only
 */
[[nodiscard]] WPE_Result wpe_engine_create(const WPE_EngineDesc* desc, WPE_Engine** out_engine);

/** Shuts everything down in dependency order (scripts get on_destroy); NULL is a no-op. @thread_safety Main
 * thread only */
void wpe_engine_destroy(WPE_Engine* engine);

/**
 * Replaces the world's contents with a scene now (between frames): every entity is destroyed, the
 * scene's entities are created and its environment (render settings, post-processing, gravity,
 * music) applied. On failure the world is left empty.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or a wpe_scene_load_asset() error.
 *
 * @thread_safety Main thread only; not from inside a frame (scripts use wpe.load_scene)
 */
WPE_Result wpe_engine_load_scene(WPE_Engine* engine, const char* path);

/** wpe_engine_load_scene() from a scene document in memory (`name` labels messages). @thread_safety Main
 * thread only */
WPE_Result wpe_engine_load_scene_text(WPE_Engine* engine, const char* text, size_t size, const char* name);

/** @return The VFS the game's files are read from (borrowed). @thread_safety Main thread only */
const WPE_Vfs* wpe_engine_vfs(const WPE_Engine* engine);

/**
 * Puts the project's input bindings back, then applies the player's own (WPE_BINDINGS_FILE, written when a
 * script calls wpe.set_bindings or wpe.reset_bindings) from the save directory, if the game ever made one;
 * the directory is not created. The runtime calls it at startup and the editor when play starts; engines that
 * never call it play with the project's bindings.
 *
 * @return WPE_RESULT_OK (also when the player has no bindings file), WPE_RESULT_ERROR_NULL_ARG, or the file's
 * read or parse error (logged; the project's bindings apply).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_engine_load_bindings(WPE_Engine* engine);

/** @return The display settings in effect: the project's, the player's (WPE_EngineDesc.player_display,
 * wpe_engine_load_display()) or the last set. A window switched with Alt+Enter updates `fullscreen` (and the
 * player's file). @thread_safety Main thread only */
WPE_DisplaySettings wpe_engine_display(const WPE_Engine* engine);

/**
 * Applies display settings to the window: fullscreen or windowed, scaling, vsync, and, when the scale
 * changes, the window's size (framebuffer size times the scale, centered; a fullscreen window gets it when it
 * is windowed again). Engines without a window keep them (wpe_engine_display()) without applying them. It
 * doesn't save them; scripts' wpe.set_display does.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_INVALID_ARG (scale outside 1..16, an
 *         unknown scaling; nothing changes) or a window error (logged; the settings are kept).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_engine_set_display(WPE_Engine* engine, const WPE_DisplaySettings* settings);

/**
 * Puts the project's display back, then applies the player's own (WPE_DISPLAY_FILE) from the save directory,
 * if the game ever made one; the directory is not created. The editor calls it when play starts (without a
 * window of its own, so scripts see the player's choices).
 *
 * @return WPE_RESULT_OK (also when the player has no display file), WPE_RESULT_ERROR_NULL_ARG, or the file's
 *         read or parse error, or a window error (logged).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_engine_load_display(WPE_Engine* engine);

/**
 * Runs one frame (see the file comment).
 *
 * @param dt Seconds since the previous frame (clamped to 0.25 to survive stalls).
 * @return WPE_RESULT_OK or the first error of a subsystem (rendering, a requested scene load...).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_engine_frame(WPE_Engine* engine, double dt);

/** Forwards an OS event to the game's input (embedded engines; others pump their own). @thread_safety Main
 * thread only */
void wpe_engine_handle_event(WPE_Engine* engine, const WPE_PlatformEvent* event);

/**
 * Turns the simulation on or off (on by default). While off, frames still read input, update
 * transforms and render, but scripts, physics, animation and audio do not run: the editor's edit
 * mode. Turning it on starts the scene's music; turning it off stops it.
 *
 * @thread_safety Main thread only
 */
void wpe_engine_set_simulating(WPE_Engine* engine, bool simulating);
bool wpe_engine_simulating(const WPE_Engine* engine);

/** @return false once the window was closed or a quit was requested. @thread_safety Main thread only */
bool wpe_engine_running(const WPE_Engine* engine);

/** Asks the game to stop (wpe_engine_running() turns false). @thread_safety Main thread only */
void wpe_engine_request_quit(WPE_Engine* engine);

/** Withdraws a quit request (hosts such as the editor end play mode instead). @thread_safety Main thread only
 */
void wpe_engine_cancel_quit(WPE_Engine* engine);

typedef struct WPE_RunOptions {
    uint32_t frames;          /* Stop after this many frames (0 = until quit). */
    double fixed_dt;          /* Frame time to simulate instead of the real clock (0 = real time). */
    const char* screenshot;   /* Save the last frame as PNG at this OS path (NULL = none). */
    bool watch;               /* Hot-reload changed scripts and assets twice a second (directory projects). */
    uint32_t max_fps;         /* Sleep so frames don't come faster than this (0 = no limit; a headless server
                                 would otherwise spin a core at full speed). */
    const char* input;        /* Play this input file (engine/input_replay.h) into the run (NULL = none). */
    const char* record_input; /* Write the run's input as an input file at this OS path (NULL = none). */
} WPE_RunOptions;

/**
 * Runs frames until the game quits (or options->frames have run).
 *
 * @param options Optional (NULL = until quit, real time).
 * @return WPE_RESULT_OK or the error that stopped the game.
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_engine_run(WPE_Engine* engine, const WPE_RunOptions* options);

/** Saves the current framebuffer as PNG. @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or
 * WPE_RESULT_ERROR_IO. @thread_safety Main thread only */
WPE_Result wpe_engine_screenshot(const WPE_Engine* engine, const char* os_path);

/** The asset path of the scene file last loaded ("" after loading from text, or a failed load).
 * @thread_safety Main thread only */
const char* wpe_engine_scene_path(const WPE_Engine* engine);

/**
 * Names the scene file the world came from when it was loaded from text (the editor plays the scene it has
 * open from a snapshot), for scripts' wpe.get_scene(). Loading a file sets the name itself and loading text
 * clears it, so call this after such a load. It doesn't change wpe_engine_scene_path() (what a host shares).
 * @param path asset path, copied; NULL or "" for none.
 * @thread_safety Main thread only
 */
void wpe_engine_set_scene_name(WPE_Engine* engine, const char* path);

/** Saves the world and environment as a scene file. @thread_safety Main thread only */
WPE_Result wpe_engine_save_scene(const WPE_Engine* engine, const char* os_path);

/** The entity rendered from (and listened from); WPE_ENTITY_NULL picks the first camera found.
 * @thread_safety Main thread only */
void wpe_engine_set_camera(WPE_Engine* engine, WPE_Entity camera);
WPE_Entity wpe_engine_camera(const WPE_Engine* engine);

/* Subsystems (borrowed; valid until wpe_engine_destroy()). @thread_safety Main thread only */
WPE_Ecs* wpe_engine_ecs(const WPE_Engine* engine);
WPE_AssetManager* wpe_engine_assets(const WPE_Engine* engine);
WPE_Input* wpe_engine_input(const WPE_Engine* engine);
WPE_Physics* wpe_engine_physics(const WPE_Engine* engine);
/** Navigation agents and obstacles (navigation/nav_agents.h), run in every fixed step before physics. */
WPE_NavSystem* wpe_engine_navigation(const WPE_Engine* engine);
/** Parsed prefab files (for scene contexts that load or instantiate prefabs). */
WPE_PrefabCache* wpe_engine_prefabs(const WPE_Engine* engine);
WPE_Audio* wpe_engine_audio(const WPE_Engine* engine);
WPE_Ui* wpe_engine_ui(const WPE_Engine* engine);
WPE_ScriptHost* wpe_engine_scripts(const WPE_Engine* engine);
WPE_Renderer* wpe_engine_renderer(const WPE_Engine* engine);
WPE_Window* wpe_engine_window(const WPE_Engine* engine); /* NULL when headless or embedded. */
const WPE_ProjectSettings* wpe_engine_project(const WPE_Engine* engine);

/**
 * Hot reload of assets: reloads the models, images, sounds and fonts whose files changed since they were
 * loaded (wpe_asset_manager_reload_changed()) and points the engine's own caches at the new ones (the
 * scripts' prefabs and sounds, the sky image). Entities built from the old ones keep them until they are
 * made again: reload the scene to show the change everywhere (the editor does). Files in archives never
 * change.
 *
 * @return How many assets were reloaded.
 *
 * @thread_safety Main thread
 */
uint32_t wpe_engine_reload_changed_assets(WPE_Engine* engine);

/**
 * Splits the screen: each of the `count` views (at most WPE_MAX_SCREEN_VIEWS) is drawn from its own camera
 * into its part of the screen (2 players side by side: x 0 and 0.5, each 0.5 wide and 1 high). 0 goes back to
 * the one camera filling the screen. Views whose camera is gone are skipped (none left: the one camera). Each
 * view has its own shadows and the environment zones round its camera; the color grade, heat haze and the
 * environment's post effects come from the first view's and cover the whole screen, slashes' distortions are
 * off, and the UI, the 2D drawing and the audio listener stay whole-screen and the main camera's. Scene loads
 * reset it (wpe.set_views sets it from scripts).
 *
 * @return false (logged) for more than WPE_MAX_SCREEN_VIEWS views, nothing changed.
 * @thread_safety Owning thread
 */
bool wpe_engine_set_views(WPE_Engine* engine, const WPE_ScreenView* views, uint32_t count);

/** @return How many split-screen views there are (0: none), and through out_views (optional) the engine's
 *          array of them (borrowed, until the next change). @thread_safety Owning thread */
uint32_t wpe_engine_views(const WPE_Engine* engine, const WPE_ScreenView** out_views);

/** Makes environment zones (graphics/env_zone.h) blend by `entity`'s position instead of the camera's (a
 * side-scroller's player, whom the camera watches from afar); WPE_ENTITY_NULL, or an entity that is gone or
 * has no Transform, goes back to the camera. Scene loads reset it (wpe.set_env_zone_focus sets it from
 * scripts). @thread_safety Owning thread */
void wpe_engine_set_env_zone_focus(WPE_Engine* engine, WPE_Entity entity);

/** @return The zone focus (WPE_ENTITY_NULL: the camera). @thread_safety Owning thread */
WPE_Entity wpe_engine_env_zone_focus(const WPE_Engine* engine);

/** The current scene's environment; changes apply from the next frame. */
WPE_SceneEnvironment* wpe_engine_environment(WPE_Engine* engine);
/** The game clock's speed (slow motion, hit-stops) and shakes; reset by every scene load. */
WPE_GameFeel* wpe_engine_game_feel(WPE_Engine* engine);

/** A debug line (world space, 0xRRGGBB). */
typedef void (*WPE_EngineLineFn)(WPE_Vec3 a, WPE_Vec3 b, uint32_t color, void* line_data);

/** Debug overlays drawn over the scene (depth tested, not post-processed, under the scripts' 2D). */
typedef struct WPE_EngineDebugDraw {
    bool physics;       /* Collider wireframes, colored by body type (see wpe_physics_debug_draw()). */
    bool grid;          /* A grid on the ground plane (y = 0) around the camera, X axis red, Z axis blue. */
    float grid_spacing; /* World units between grid lines (0 = 1); every 10th line is brighter. */
    bool network;       /* The multiplayer session in the top-left corner: players, pings, traffic. */
    /* The profiler in the top-right corner: the engine's stages and the costliest scripts and sections as
     * bars (smoothed averages, with a tick at the recent peak). Turning it on turns profiling on. */
    bool profiler;
    /* The walkable area of wpe_engine_nav_grid() (built when needed), colored by island, with the agents'
     * ways ahead (yellow) and the cells obstacles close (red). */
    bool navigation;
    /* Optional: a tool's own lines (the editor's path test), added through `line` every frame with the
     * other overlays. */
    void (*extra_lines)(WPE_EngineLineFn line, void* line_data, void* user_data);
    void* extra_lines_user_data;
} WPE_EngineDebugDraw;

/** Sets the debug overlays (all off by default). @thread_safety Main thread only */
void wpe_engine_set_debug_draw(WPE_Engine* engine, const WPE_EngineDebugDraw* debug_draw);

/** @return The debug overlays. @thread_safety Main thread only */
WPE_EngineDebugDraw wpe_engine_debug_draw(const WPE_Engine* engine);

/** Whether the UI (ui/ui.h) is drawn over the scene (default true; the editor's 3D view turns it off).
 * @thread_safety Main thread only */
void wpe_engine_set_draw_ui(WPE_Engine* engine, bool draw_ui);
bool wpe_engine_draws_ui(const WPE_Engine* engine);

/** Whether the 3D scene is rendered from the camera (default true). Off, frames show the clear color with the
 * UI and 2D drawing on top, as a scene without a camera does (the editor's 2D view of such a scene).
 * @thread_safety Main thread only */
void wpe_engine_set_draw_scene(WPE_Engine* engine, bool draw_scene);
bool wpe_engine_draws_scene(const WPE_Engine* engine);

/* ---- Navigation (navigation/navigation.h) -------------------------------------------------------- */

/**
 * The current scene's navigation grid: where a character can walk, built from the scene's static
 * colliders with the environment's navigation settings. It is built the first time it is asked for
 * after a scene load or wpe_engine_invalidate_nav_grid() (scenes that never use navigation never pay
 * for it), from the colliders' current transforms.
 *
 * @return The grid, borrowed until the next scene load or invalidation; NULL when the scene has no
 *         static colliders or the build failed (logged once, until the next load or invalidation).
 *
 * @thread_safety Main thread only
 */
const WPE_NavGrid* wpe_engine_nav_grid(WPE_Engine* engine);

/** Drops the navigation grid, so the next wpe_engine_nav_grid() builds it again: after moving level
 * geometry, or changing wpe_engine_environment()->navigation. @thread_safety Main thread only */
void wpe_engine_invalidate_nav_grid(WPE_Engine* engine);

/* ---- Multiplayer (docs/networking.md) ------------------------------------------------------------ */

/** How to start a multiplayer session. Ports, player limits and timeouts come from the project. */
typedef struct WPE_EngineNetDesc {
    const char* join; /* NULL: host a game; otherwise the host's address ("a.b.c.d[:port]", or a name). */
    const char* player_name; /* NULL: "Host" or "Player". */
    bool hidden;             /* Host: do not answer LAN discovery. */
    bool local_only;         /* This machine only (127.0.0.1): tests, and no firewall prompt. */
    uint16_t port;           /* Host: 0 means the project's port. */
    bool any_port; /* Host: listen on any free port instead (wpe_network_local_port() says which). */
    WPE_NetConditions conditions; /* A simulated bad network (see transport.h). */
    WPE_NetHub* hub;              /* Tests: play on this in-memory network instead of UDP. Borrowed. */
    const char* scene; /* Host: the scene file to share when the world was loaded from text but matches that
                          file (the editor plays its saved scene); NULL: wpe_engine_scene_path(). */
} WPE_EngineNetDesc;

/**
 * Hosts or joins a game (ending any session already running).
 *
 * A host shares its scene: every scene it loads from a file is loaded by every player too, and a
 * player joining loads the host's current one. Only the same game (wpe_engine_game_id()) can join.
 *
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; address, transport and discovery errors (logged).
 *
 * @thread_safety Main thread only
 */
[[nodiscard]] WPE_Result wpe_engine_net_start(WPE_Engine* engine, const WPE_EngineNetDesc* desc);

/** Leaves or closes the session (the others see this side leave); no-op without one. @thread_safety Main
 * thread only */
void wpe_engine_net_stop(WPE_Engine* engine);

/**
 * What scripts' wpe.net_host and wpe.net_join use besides their own arguments: the hub, local_only,
 * conditions, port and hidden (join and player_name are ignored). The runtime sets them from its
 * command line; tests point them at a hub. NULL resets them.
 *
 * @thread_safety Main thread only
 */
void wpe_engine_set_net_defaults(WPE_Engine* engine, const WPE_EngineNetDesc* defaults);

/** The running session (also after it ENDED, until stopped), or NULL. @thread_safety Main thread only */
WPE_Session* wpe_engine_session(const WPE_Engine* engine);

/**
 * Host: gives a networked entity (one with a WPE_NetIdentity, see replication.h) to a player, who
 * simulates it from then on; everyone else shows it as that player sends it.
 *
 * @return As wpe_replication_set_owner().
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_engine_net_set_owner(WPE_Engine* engine, WPE_Entity entity, WPE_PlayerId player);

/** Whether this side simulates the entity (always true outside a multiplayer game). @thread_safety Main
 * thread only */
bool wpe_engine_net_is_local(const WPE_Engine* engine, WPE_Entity entity);

/**
 * The game's network identity: a hash of its project file, scenes, prefabs and scripts (line endings
 * ignored), so only the same game and build can play together. Computed at first use and again at each
 * wpe_engine_net_start() (files edited since, in the editor, change it).
 *
 * @thread_safety Main thread only
 */
uint64_t wpe_engine_game_id(WPE_Engine* engine);

/** Per-frame statistics of the last frame. Times are wall-clock milliseconds. */
typedef struct WPE_EngineStats {
    uint64_t frames;
    uint32_t fixed_steps;  /* Fixed steps run by the last frame. */
    double frame_ms;       /* Wall time spent in the last wpe_engine_frame(). */
    double simulate_ms;    /* Scripts, physics, animation, transforms and particles (0 in edit mode). */
    double physics_ms;     /* The physics steps, part of simulate_ms. */
    double render_ms;      /* The scene pass: culling, shadows, the sky and rasterizing. */
    double postfx_ms;      /* Post-processing. */
    double overlay_ms;     /* Debug lines, the UI and scripts' 2D drawing, and presenting. */
    WPE_RenderStats scene; /* The scene pass's draws, triangles and shaded pixels. */
    uint32_t entities;     /* Live entities after the frame. */
} WPE_EngineStats;

/** @return Statistics of the last frame. @thread_safety Main thread only */
WPE_EngineStats wpe_engine_stats(const WPE_Engine* engine);

/* ---- Profiler ------------------------------------------------------------------------------------- */

/**
 * Turns render interpolation on or off (the project's simulation.interpolate at start). While on, entities
 * the fixed steps move (scripts' on_fixed_update, physics, characters, navigation agents) are drawn between
 * their poses before and after the frame's last step, by how far the clock is into the next one, so motion
 * stays smooth whatever the display's rate. They are seen there from the end of the steps to the end of the
 * frame (on_update, animation, effects, the render); between frames every pose is the simulated one. Moves
 * that are jumps (see engine/interpolation.h) and entities given to wpe_engine_skip_interpolation show at
 * once.
 *
 * @thread_safety Main thread only
 */
void wpe_engine_set_interpolation(WPE_Engine* engine, bool interpolate);
bool wpe_engine_interpolation(const WPE_Engine* engine);

/**
 * The entity's moves in the coming fixed steps show at once instead of blended: call it when teleporting
 * something (a respawn, a door to another place). Moves further than 100 m/s or turns over 90 degrees in a
 * step count as teleports anyway.
 *
 * @thread_safety Main thread only
 */
void wpe_engine_skip_interpolation(WPE_Engine* engine, WPE_Entity entity);

/**
 * Turns the profiler on or off (off by default). While on, every frame adds up the time of the engine's
 * stages (input, network, ui, scripts (fixed), navigation, physics, scripts (update), animation, effects,
 * transforms, audio, render, post effects, overlay, present, scene loads and other: the rest of the frame),
 * each script file's own time and the scripts' sections (WPE_ProfileEntry). Stages include the scripts they
 * call. Turning it on starts over.
 *
 * @thread_safety Main thread only
 */
void wpe_engine_set_profiling(WPE_Engine* engine, bool profiling);
bool wpe_engine_profiling(const WPE_Engine* engine);

/**
 * The profiler's entries after the last frame: the stages always, in the order above, then the scripts and
 * sections seen lately (an entry goes once its average has decayed to nothing). Empty while profiling is off.
 *
 * @param out_entries Receives the array (borrowed until the next frame).
 * @return The entry count.
 *
 * @thread_safety Main thread only
 */
uint32_t wpe_engine_profile(const WPE_Engine* engine, const WPE_ProfileEntry** out_entries);

#endif /* WPE_ENGINE_ENGINE_H */
