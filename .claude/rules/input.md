---
paths:
  - "src/input/**"
  - "tests/unit/input/**"
---

# Input

- **input** (`input/input.h`, SDL private): keys are physical (HID codes), mouse coordinates are framebuffer pixels, gamepads take player slots 0..3 (hot-plug, dead zones, rumble), and named actions bind across devices. Per frame: `wpe_input_begin_frame` → `wpe_input_handle_event` (fed with opaque `WPE_PlatformEvent`s by `wpe_window_set_event_handler` or `wpe_platform_poll_events`) → `wpe_input_update`. Tests use real SDL events and SDL virtual joysticks (link `wpe_dep_sdl3`). Luau players are 1-based, C slots 0-based.
  - Rebinding (AGENTS.md §4.6): actions keep their defaults (`wpe_input_action_default`); scripts' `wpe.set_bindings`/`reset_bindings` save the player's file at once (`WPE_ScriptApp.save_bindings` → `wpe.bindings.json` beside the saves, `wpe_bindings_write` in project.c); `wpe_engine_load_bindings` applies it (runtime start, editor play start; editor stop resets) without creating the save directory. A listen (`wpe_input_listen`) runs first in `wpe_input_update` and swallows the press it hears (state cleared, repeats dropped, a heard axis direction muted until let go), so nothing downstream, the UI included, sees it.
  - Prompts: the device used last per slot (`wpe_input_last_device`; a connected pad before any use), the pad style from `SDL_GetGamepadType`, `wpe_input_action_prompt` (a direction filter goes by the scale's sign; a stick half reads 0..1 on its side) and `wpe_input_binding_label` (layout-aware key labels, ASCII only). Key labels depend on the keyboard layout, so tests check only keys every layout agrees on (letters are US in headless runs).
