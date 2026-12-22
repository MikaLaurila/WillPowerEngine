---
paths:
  - "src/script/**"
  - "tests/unit/script/**"
  - "docs/scripting.md"
  - "assets/scripts/**"
---

# Scripting

- **script** (`script/script.h`, Luau; API reference in `docs/scripting.md`):
  - There is one `WPE_ScriptHost` per world. It registers `WPE_COMP_SCRIPT` and must be destroyed *before* the world.
  - `require` (`wpe__script_require` in script_host.c) caches modules in `host->modules`. A module that's been dropped or failed stays listed as stale, so hot reload keeps watching it. Any module change drops them all and reloads every script file.
  - Tweens (`host->tweens`, `wpe__Tween` in `script_internal.h`) work like timers: owned by `host->current_instance`, killed with their script, run after the timers each update (`wpe__run_tweens`), callbacks protected; state is stored before any callback runs. Scene transitions are engine state (`wpe__advance_transition` after simulate, `wpe_transition_cover` before present); a load not made by the transition cuts it.
  - Timers live in `host->timers`. Each records the running instance (`host->current_instance`, set around every call into a script), and the script's remove hook cancels its timers. `wpe.broadcast` copies its receivers into a userdata, because the update's snapshot is in use.
  - Saved data goes through `WPE_ScriptApp.save_directory`, which the engine resolves lazily, so tests and the editor don't create user directories until a script saves. Tests pass `WPE_EngineDesc.save_dir`.
  - Scripts declare properties as `Class.properties = {name = default}`: instances get the defaults at creation (and on hot reload), only values that differ from them are recorded and saved, and the editor lists them through `wpe_script_visit_declared`. Scripts, prefabs and sounds are asset paths read through `desc.assets`' VFS; the host keeps prefab models and used sounds referenced until it is destroyed.
  - Game time (`scene/game_feel.h`, owned by the engine): `wpe__simulate` first restores shakes and turns the frame's real time into game time (`wpe_game_feel_advance`: hit-stop, slow motion, base scale); every simulated system gets game time, the UI and audio real time, and shakes go on (`wpe_game_feel_apply_shakes`, real time) right before `wpe_scene_update_transforms`. Scene loads reset it. The master scene counts fixed steps exactly, so `api_tour.luau` must not start hit-stops or slow motion (the engine tests play them).
  - The game loop is `wpe_fixed_step_advance` → for each step: `wpe_script_host_fixed_update` → `wpe_physics_step` → `wpe_script_host_dispatch_physics` → then `wpe_script_host_update` → animation → transforms → `wpe_audio_update` → render. Destroy order: script host, audio, physics, world, asset manager, VFS.
  - Render interpolation (`engine/interpolation.{h,c}`, AGENTS.md §4.7; project `simulation.interpolate`, `wpe_engine_set_interpolation`, `wpe.set/get/skip_interpolation`, `wpe_runtime --no-interpolation`): `wpe__interp_snapshot` before the frame's *last* fixed step records every local TRS; after the steps `wpe__interp_collect` lists the entities that step moved (not jumps, see `WPE__INTERP_JUMP_*`, nor skipped ones) and `wpe__interp_apply` sets their locals to the blend (frames without a step only blend further). They stay blended through `on_update`, animation, effects and render; `wpe_engine_frame` restores them right after `wpe__render` (taking shakes off and putting them back on with 0 dt around it, as shakes remember the pose under them) and updates transforms. A part a script wrote meanwhile is kept and the entity leaves the list. So between frames every pose is the simulated one; tests that check fixed-step state need nothing special, but replication sends the blended poses (it sends at the end of simulate).
  - Luau is built with `LUA_USE_LONGJMP=1`, so script errors unwind with `longjmp` rather than C++ exceptions. API bindings in `script_api.c` must therefore validate all arguments (which may raise) *before* touching engine state, and must never hold engine allocations across calls that can raise.
  - Host-side Luau operations run inside `lua_cpcall`.
  - Never call `lua_settop` in host code that may run nested inside a binding.
  - The `wpe` table is read-only once sandboxed. To add an API function, add it to `wpe__api[]`, `docs/scripting.md` and `assets/scripts/api_tour.luau`, which runs inside the master test scene (`assets/scenes/test_full.scene`, 60-second `integration_full_scene` test). Functions that end the scene (`wpe.load_scene`, `wpe.quit`) are covered by the engine tests instead.
