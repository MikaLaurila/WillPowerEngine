---
paths:
  - "src/ui/**"
  - "src/engine/scene_file_ui.c"
  - "tests/unit/ui/**"
---

# UI

- **ui** (`ui/ui.h`, docs in `docs/scenes.md#ui`, AGENTS.md §4.6.1): retained UI entities: `WPE_UiRect` (`WPE_COMP_UI` 14: anchors + pixel offsets against the parent element or the framebuffer; the default fills the parent), `WPE_Sprite` (15, `WPE_ASSET_IMAGE` images, nine-slice), `WPE_Text` (16; the add hook copies the string, `wpe_ui_set_text` replaces it), `WPE_Button` (17), `WPE_Toggle` (21), `WPE_Slider` (22) and `WPE_TextInput` (30, text fields; the add hook copies `value`/`placeholder`, the remove hook frees them) (all need a button on the entity; changes go through `wpe_ui_changes` to the script's `on_change(value)`, a field's Return through `wpe_ui_submits` to `on_submit(text)`).
  - Text fields: `ui->editing` is the field taking the keyboard (`wpe_ui_edit`); its keys run in `wpe__field_keys` only when it was already editing at the frame's start, so the Return that starts editing types nothing. The engine (`wpe__apply_typing`, before simulating and after the UI update) turns keyboard actions off and the window's text input on while a field edits; actions are computed in `wpe_input_update`, so the change applies from the next frame, and keys still held when actions come back are muted until released (`input->muted`). Text is ASCII only (`wpe__accepts`).
  - The engine owns one `WPE_Ui`: `wpe_ui_update` (only while simulating) runs focus, navigation and clicks before the fixed steps and the engine calls `on_click` through `wpe_script_host_notify`; `wpe_ui_draw` runs in the overlay frame after debug lines and before scripts' immediate 2D. A scene without a camera is a 2D scene.
  - Draw order: parents before children, top-level elements by spawn serial. `wpe_ui_layout` stores `rect`/`shown` in the component (picking, navigation and the editor read them).
  - The editor's ImGui backend functions are `wpe_ui_backend_*` (the `wpe_ui_` prefix belongs to this module).
  - Tests building SDL events must zero them whole (`SDL_zero`): `= {0}` or designated initializers only set the union's first member, and garbage in `key.repeat` makes key presses vanish at random.
