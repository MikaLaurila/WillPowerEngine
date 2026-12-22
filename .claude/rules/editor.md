---
paths:
  - "editor/**"
  - "tests/unit/editor/**"
  - "tests/tools/editor_cli.cmake"
  - "docs/editor.md"
---

# Editor

- **editor** (`editor/`, docs in `docs/editor.md`, AGENTS.md §4.8):
  - The model (`editor.c`) holds an embedded `WPE_Engine` with the simulation off in edit mode, plus a never-saved editor camera.
  - A selected entity's environment zone is outlined in edit mode (its shape and, dimmer, its blend distance) through `WPE_EngineDebugDraw.extra_lines` (`wpe__editor_draw_extras`, with the navigation test path).
  - The selection is a list (`editor->selected`, in selection order; the last is the primary: the gizmo's pivot and the inspector's entity). It may hold dead entities, which readers skip (`wpe_editor_selected`/`_is_selected`); change it only through `wpe__editor_select_*`. Commands acting on several entities (`ids`: select, duplicate_entity, delete_entity, set_parent; the gizmo) first drop entities whose ancestor is also listed (`wpe__editor_topmost`). Hierarchy clicks and drops are resolved after every row is drawn (`tree_rows`, `drop_pending`), and a plain press on a row of a several-entity selection selects it alone only on a release without a drag (`tree_press`).
  - Undo/redo and play/stop use whole-scene snapshots. Failed commands drop their undo step; a `coalesce` key merges drags.
  - Every change, the UI's included, is a JSON command (`editor_commands.c`, scene-file schema with live ids), so a new UI feature needs a command.
  - The 2D view (`view_2d`, `set_view {"mode": "2d"}`) renders edit mode from the game's camera with the UI, and the viewport picks, moves and resizes UI elements; the 3D view uses the editor camera and hides the UI (`wpe__editor_apply_view` sets the engine's camera, `draw_ui` and `draw_scene` each edit-mode frame).
  - View settings (`WPE_EditorView`: grid, physics shapes, icons, 2D view, gizmo mode and world/local space, hot reload) live in the model behind `get_view`/`set_view`. They are not part of the scene, so they are never saved or undone; the UI reads them and changes them by command.
  - Each edit-mode frame of `wpe_editor_frame` syncs physics and applies the debug drawing. With hot reload on, it also checks scripts for changes.
  - `new_scene`, `load_scene` and `quit` refuse while the scene has unsaved changes, unless they carry `"discard": true` (tests and agent scripts must pass it). The UI routes these actions through `wpe__ui_guard` and its prompt, and the window's close button calls `wpe_editor_ui_request_quit`.
  - The UI is cimgui with two renderers in `ui_backend.c`:
    - The window draws it on the GPU through `wpe_window_renderer` (SDL_Renderer, in C after `imgui_impl_sdlrenderer3`), and the live `screenshot` command reads back the shown frame.
    - Headless runs rasterize it in software (scissor), so `screenshot` with target `"editor"` works without a window.
    - The `editor_ui_backend` test compares the two paths, running the GPU path on SDL's software renderer.
    - Keep GPU vertices interleaved: SDL's software renderer steps through UVs with the color stride.
  - Corner snap (`WPE_EDITOR_GIZMO_CORNER`, T): `wpe__editor_box_corners` (editor_commands.c, shared with the UI) gives an entity's box in its own space, through `wpe__subtree_bounds` (as `fit_collider`). The UI gathers every other box's corners when a drag starts (`corner_points`) and applies the snap with the `snap_corner` command on release.
  - Asset files (`asset_references`/`rename_asset`/`duplicate_asset`/`delete_asset`, the Assets panel's right-click menu): a rename rewrites the quoted names (`"path"`, `'path'`, a module's path without `.luau`) in the project's text files and in the open scene's snapshot and its undo/redo snapshots, so editor state never points at the old name.
  - `wpe_editor` is a console program, so PowerShell waits for it and captures its output.
  - The `tools_editor_cli` test drives it like an agent would.
  - The Script panel (`editor/script_panel.c`) is a custom widget over `editor/code_text.c` (a UI-free text model with its own tests): ImGui draw lists, monospace font, `ImGuiWindowFlags_NoNavInputs` so Tab and arrows edit. Files go through `read_file`/`write_file`/`check_script`; `new_script` writes a template (`wpe__editor_script_templates`, the UI's dialog lists them); `open_script` sets `editor->open_script`, which the panel picks up. While it has the keyboard, `wpe__ui_shortcuts` stays quiet. Completion lists the VM's `wpe` table (`wpe_script_host_list_api`) after `wpe.`, and otherwise the script's own names from `editor/code_symbols.c` (UI-free, tested: a token scan with block-keyword scopes, members of `self`/tables/required modules/libraries); help comes from docs/scripting.md (embedded by editor/CMakeLists.txt, parsed by `editor/api_docs.c`). `test_editor_every_api_function_is_documented` fails when a new `wpe` function has no `` | `wpe.name(...)` | `` row in scripting.md.
  - cimgui/Dear ImGui come from two pinned archives copied into `build/cimgui/` (`wpe_dep_cimgui`, which needs `imgui_demo.cpp`).
