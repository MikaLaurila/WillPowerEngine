# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

WillPowerEngine is a C23 multithreaded software-rasterizer 3D game engine (Windows + Linux). Read these before working on a module:

- `WillPowerEngine Spec (Refined).md`: the product spec, which is the source of truth for *what* to build.
- `WillPowerEngine AGENTS.md`: the authoritative coding standards, testing rules, architecture and planned layout. Update it when an architectural decision changes.

Commit and push finished, tested engine features to `origin main` (github.com/MikaLaurila/WillPowerEngine) without asking. For game work, such as game mechanics, wait for the user's go-ahead first. Record notable changes in `CHANGELOG.md`. End every commit message with a Claude co-author trailer; it may name the model (`Co-Authored-By: Claude <noreply@anthropic.com>` or, for example, `Co-Authored-By: Claude Opus 5.6 <noreply@anthropic.com>`).

Milestones 1-12 and v1.0.0 (tag `v1.0.0`; `project(VERSION)` in CMakeLists.txt) are done. The user now builds their own games on the engine (a 2.5D Metroid-style port from the platformer, an online arcade racer from racing_online), and engine work follows what they need. Add new changes under `## [Unreleased]` in CHANGELOG.md.

The folders under `~/Documents/Projektit` are open to you, and so is `~/.local/bin` when installing the engine's binaries. Ask before accessing any other folder. Third-party libraries come in through CMake FetchContent, pinned to release tags or commits. Only use the approved list in AGENTS.md §7 (SDL3, cglm, cgltf, stb_image, miniaudio, Luau, cimgui (with Dear ImGui), Box3D, zstd, ENet); anything else needs the user's approval. Wrap each one so its API is not exposed in public headers, and compile it *without* `wpe_configure_target` so its warnings don't break the build.

## Commands

The user switches between two machines, so check the platform in the environment info first:

- **Linux** (PikaOS, Debian-based, bash): system GCC 16 + Ninja + CMake 4, plus clang-format and clang-tidy, all from apt. SDL3 builds its windowing and audio backends only if its development packages are installed; without them, configure fails or silently falls back to the dummy drivers. The apt list is in the Linux job of `.github/workflows/ci.yml`, plus `pkgconf libwayland-bin libpipewire-0.3-dev`. After installing them, delete the build tree and configure again. Repos clone over HTTPS through `gh auth` (a token). ccache is installed: the top-level CMakeLists.txt compiles through it whenever it is found (`WPE_USE_CCACHE`, on by default), which also turns precompiled headers off because ccache can't cache them (SDL3 uses one).
- **Windows** (PowerShell): MSYS2 UCRT64 GCC 16 + Ninja + CMake 4, plus clang-format and clang-tidy (MSYS2 clang-tools-extra). There's no MSVC.

The commands below work in both shells: on Windows, executables end in `.exe`.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug   # Release: use a separate build-release/ dir
cmake --build build
cmake --build build --target test_all                   # build all tests and run ctest
ctest --test-dir build -R "^core_" --output-on-failure  # one module (tests are named <module>_<area>)
./build/tests/unit/test_core_log --filter <substring>   # individual cases; --list lists them
ctest --test-dir build -L stress                        # stress suite (randomized model check, 10k perf budget)
cmake --build build --target format                     # clang-format; run before committing
cmake --build build --target lint                       # clang-tidy over src/ (warnings are errors)
WPE_UPDATE_GOLDEN=1 ctest --test-dir build -R golden    # regenerate golden PNGs; open and review them before committing
./build/samples/spinning_cubes --frames 30 --screenshot out.png   # render headless-ish and inspect the PNG
./build/samples/model_viewer assets/meshes/RiggedFigure.glb --frames 2 --yaw 30 --time 0.6 --screenshot out.png
./build/samples/model_viewer hero.glb --attach right_hand=sword.glb --frames 2 --yaw 30 --screenshot out.png   # another model on a bone or socket
./build/samples/lighting_demo --frames 2 --time 3 --screenshot out.png --shadow-map shadow.png   # + --ssao --fog --ps1 ...
./build/samples/script_demo --watch                               # edit assets/scripts/*.luau while it runs
./build/samples/script_demo --frames 150 --debug-physics --screenshot out.png   # collider wireframes (headless: no audio device)
./build/bin/wpe_pak create out.pak assets && ./build/samples/script_demo --pak out.pak     # run from an archive (also list/verify/extract)
./build/bin/wpe_runtime --project assets                          # play the demo game (assets/ is a project; --watch hot-reloads)
./build/bin/wpe_runtime --project assets --scene scenes/test_full.scene --headless --frames 300 --fixed-dt 0.0333 --screenshot out.png
./build/bin/wpe_runtime --project templates/third_person --headless --frames 30 --debug-nav --screenshot out.png   # the nav grid (also --debug-physics)
./build/bin/wpe_runtime --project my_game --headless --frames 600 --fixed-dt 0.0333 --input play.json   # scripted input (--record-input to record one)
./build/bin/wpe_export assets out/demo.exe                        # standalone game: the runtime with the project appended as a .pak
./build/bin/wpe_runtime --project templates/racing_online --host --net-stats              # multiplayer: host (--headless: dedicated server)
./build/bin/wpe_runtime --project templates/racing_online --connect 127.0.0.1 --name Alice --net-sim latency=120,loss=5
ctest --test-dir build -L integration                             # the master test scene for 60 simulated seconds (every scripting API)
./build/bin/wpe_editor assets                                     # the editor (window + command server on 127.0.0.1:47800)
./build/bin/wpe_editor my_game --init                         # a new project (wpe_project_create), then the editor
./build/bin/wpe_editor my_fps --init --template first_person  # from a template (templates/<name>/; no args lists them)
./build/bin/wpe_editor assets --command '{"cmd": "help"}'         # editor commands headless (--run file.jsonl for batches)
./build/bin/wpe_editor assets --command '{"cmd": "screenshot", "target": "editor", "path": "out.png"}'   # see the whole editor
./build/bin/wpe_editor --send '{"cmd": "status"}'                 # a command to a running editor
```

miniaudio is compiled from its `miniaudio.c` in `src/audio` (`-O2 -w`) with `MA_NO_RESOURCE_MANAGER MA_NO_ENCODING MA_NO_GENERATION` as *interface* definitions on `wpe_dep_miniaudio`: they change struct layouts, so every includer must see them.

Luau is the only C++ dependency. It's compiled without the engine's warning flags (with `-Wno-attributes` on MinGW), and its API gets C linkage through *private* compile definitions on `Luau.VM` and `Luau.Compiler`.

The test models live in `assets/meshes/`:
- `damaged_helmet.glb`: JPEG textures
- `car_concept.glb`: 213k triangles, many material extensions
- `commercial_refrigerator.glb`: requires `KHR_materials_transmission`
- `RiggedFigure.glb`: skinned and animated (one clip)
- `Beowulf.glb`: the user's own character, skinned with 24 named clips (`Run`, `Idle`, `Slash0`…); `Idle`, `HyperJump`, `IdleFire` and `JumpFire` are single-key poses (duration 0)

The font is `assets/fonts/small.png`; it is also compiled into the engine (`wpe_font_create_builtin`, a CMake-generated byte array) as the font of projects that name none or whose font file is missing.

The first configure downloads and builds SDL3 (about 70 s). To check rendering output yourself, use `--screenshot` or golden test images and open the PNG; when a golden test fails, its output is saved as `build/tests/golden/<name>_actual.png`.

When mutation-testing (deliberately breaking code to prove a test catches it), make sure the mutated code still compiles: with `-Werror`, a failed build silently leaves the old test binary in place.

Run the Release build in a separate tree (`build-release/`). Some checks only happen there; for example, the 10k-transform perf budget is asserted only when `WPE_DEBUG` is off.

CI (`.github/workflows/ci.yml`) builds Debug and Release on Linux GCC 14 (with ASan/UBSan in Debug) and on Windows MSYS2. Keep code portable to both platforms.

## Architecture

Each module's detailed notes are in `.claude/rules/<name>.md` and load when a matching file is read: `renderer`, `graphics`, `assets` (with the asset manager and VFS), `script`, `physics`, `navigation`, `network`, `audio`, `input`, `engine` (runtime, templates, prefabs, the shipped skill), `ui`, `editor`. Before designing a change to a module, read its file if it has not loaded. Put new module notes there; keep this section for what applies everywhere.

- Each `src/<module>/` is a static library `wpe_<module>` (alias `wpe::<module>`) with an umbrella header `<module>/<module>.h`. The include root is `src/`, so includes look like `"core/log.h"`; never add a module directory itself to the include path. Every first-party target must call `wpe_configure_target()` (from `cmake/WpeCompilerOptions.cmake`), which applies `-Wall -Wextra -Werror -Wpedantic` and related flags, plus `WPE_DEBUG` in Debug/RelWithDebInfo builds.
- **core** (`src/core/`) is the dependency root and uses only the C standard library:
  - `WPE_Result` codes.
  - Logging: each `.c` file does `#define WPE_LOG_MODULE "name"` before including `core/log.h`, then calls `wpe_log_error(...)` etc. Logging can add sinks (`wpe_log_add_sink`) and is thread-safe.
  - `wpe_assert`: debug-only; a failure means a bug.
  - `wpe_check`: always evaluated; returns a bool for runtime validation.
  - `wpe_alloc`/`wpe_free`: tracked allocation that counts live allocations.
- **math** (`math/wpe_math.h`): `WPE_Vec3`/`WPE_Quat`/`WPE_Mat4` unions. Matrices are column-major (`m[col][row]`), and `wpe_mat4_mul(a, b)` applies `b` first. Euler angles apply X, then Y, then Z. cglm is used only inside `wpe_math.c`, and anything handed to cglm must be non-const.
- **ecs** (`ecs/ecs.h`, depends only on core): sparse-set pools with generational entities (20-bit index, 12-bit generation).
  - Component IDs are a plain `uint32_t`; built-ins are `WPE_COMP_*` with stable values, and games use IDs from `WPE_COMP_USER_FIRST` (48).
  - Every component type must be registered before use.
  - Never remove components or despawn during a query; use the deferred despawn functions. Adding components and spawning are allowed.
  - Re-fetch component pointers after any structural change.
  - `on_remove` hooks are where resource cleanup goes; hooks must not make structural changes.
- **scene** (`scene/scene.h`): Transform (local TRS plus a cached `world`), Hierarchy (parent/child links) and Name.
  - Only change parenting through `wpe_scene_set_parent`.
  - `wpe_scene_update_transforms` recomputes all world matrices; it uses an explicit stack, not recursion.
  - Despawning a parent turns its children into roots (a hook does this); `wpe_scene_destroy_recursive` deletes a whole subtree.
- **jobs** (`jobs/jobs.h`): `wpe_jobs_parallel_for(jobs, count, grain, fn, ctx)` blocks until done, and the calling thread takes part as thread index 0. `jobs == NULL` runs inline. Keep outputs per-chunk (fixed `grain`) so results don't depend on the thread count. Don't call it from inside a callback.
- **platform** (`platform/platform.h`): the SDL3 window, presenting (nearest-neighbour, letterboxed), event pumping, time (and `wpe_platform_sleep_ms`), PNG load/save, file streams, UTF-8-safe `wpe_file_read_all`, and child processes (`wpe_process_start`; destroying one kills it if it still runs). Only `jobs`, `platform`, `input` and the editor may include SDL.
- **ECS hook order:** on despawn, `on_remove` hooks run in descending type-id order: Bulge (40) and Flame (39) have none, Afterimages (38, frees its images and releases their models), SpringBone (37) has none, Cloth (36) and Rope (35) release their images, Lightning (34) has none, Marks (33, frees its samples), BlobShadow (32) has none, EnvZone (31, releases its LUT image), TextInput (30, frees its strings), NavObstacle (29, marks the carving stale), NavAgent (28, frees its path), NetIdentity (27) has none, AnimStates (26, frees its graph), Water (25), Slash (24) and Trail (23) have none, Slider (22), Toggle (21), Character (20), Particles (19), Billboard (18), Button (17) to UiRect (14) and PrefabLink (13) first, then AudioSource (11), Collider (10) and RigidBody (9) before Script (8), which runs before Hierarchy (2). So the physics body is already gone when `on_destroy` runs.
- **Tests:** `tests/framework/wpe_test.h` is a custom runner. Every case automatically fails if it changes the live `wpe_alloc` count (a leak) or triggers an engine `wpe_assert`; use `WPE_TEST_EXPECT_ASSERT` when an assert is expected. Register test executables with `wpe_add_test(...)` in `tests/<category>/CMakeLists.txt`. `tests/framework/wpe_test_assets.h` creates a VFS plus asset manager, adds/loads models with assertions and synthesizes WAV files; tests that write scratch files set `WORKING_DIRECTORY` to the build tree. Categories are `unit/`, `scene/` (the master scene, label `integration`), `stress/` (label `stress`), `tools/` (CMake scripts that drive the executables) and `golden/` (reference PNGs in `tests/golden/references/`, compared with a small tolerance).

## Conventions that are easy to get wrong

- **Naming:**
  - Types: `WPE_PascalCase`
  - Public functions: `wpe_module_verb()`
  - Macros: `WPE_UPPER_SNAKE`
  - Private or static symbols, including file-local types: `wpe__` prefix (double underscore)
- **Public headers** need:
  - An include guard `WPE_<MODULE>_<FILE>_H`
  - A `@file` doc block listing dependencies and thread affinity
  - A doc comment on every public function, with ownership and `@thread_safety`
- **Errors:** log before returning an error code; never ignore failures. Mark functions whose result must be used with `[[nodiscard]]`.
- **printf-style functions:** use `WPE_PRINTF_LIKE` (it selects `gnu_printf` on MinGW so `%zu` and similar are accepted).
- **`setjmp`:** may only appear as a controlling expression (see `wpe_test.c`).
- **No undefined behaviour, even in tests:** for example, don't test double-free detection by reading freed memory.
- **Comments:** `// TODO(agent): reason` and `// NOTE(limitation): explanation`.
