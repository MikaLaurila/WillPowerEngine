---
name: willpowerengine
description: >
  Build games with WillPowerEngine: Luau scripts on ECS entities, JSON scene and prefab files, the
  editor's JSON command interface, and the templates (first_person, third_person, platformer, racing,
  racing_online, stealth, shooter, dialogue). Translates the generic game-dev skills (game-ai, camera-systems, game-feel,
  input-systems, level-design, save-systems, game-ui-ux, audio-design, physics-tuning, genres) into this
  engine's API. Use when making or changing a game in a WillPowerEngine project: a directory with
  project.json ("format": "wpe.project"), scenes/*.scene, scripts/*.luau, or when the user mentions wpe_,
  wpe_editor, wpe_runtime, or a template by name.
license: Apache-2.0
compatibility: WillPowerEngine game projects and the engine's repository, Luau scripting; read docs/scripting.md for the exact API
metadata:
  engine: willpowerengine
  category: engines
  difficulty: intermediate
---

# WillPowerEngine

A C23 engine with a software rasterizer (low resolutions, a retro look), Box3D physics, Luau scripting,
an editor, multiplayer and navigation. Games are data plus Luau: you rarely touch C to make one.

## When to use

- Making a game or a feature in a WillPowerEngine project: scripts, scenes, prefabs, input, UI.
- When a generic game-dev skill applies (enemy AI, a camera, juice, saving...): use the mapping below to
  do it the engine's way instead of inventing a system the engine already has.
- Not for changing the engine itself (src/): follow CLAUDE.md and "WillPowerEngine AGENTS.md" there.

## The source of truth

Read before writing code; these are complete and tested against the engine. In a game project they sit
next to this file (the engine copied them in with the skill, matching its own build); in the engine's
repository they are its documentation folder.

| Topic | Document |
|---|---|
| Every `wpe.*` function, callbacks, rules | `docs/scripting.md` |
| Scene and prefab files, every component key | `docs/scenes.md` |
| Projects, templates, the runtime, export, input actions | `docs/runtime.md` |
| Editor and its JSON commands | `docs/editor.md` |
| Navigation: grid, agents, obstacles, the stealth template | `docs/navigation.md` |
| Multiplayer | `docs/networking.md` |
| Assets, `.prim` primitives, `.pak` | `docs/assets.md` |

The editor's Script panel and `test_editor_every_api_function_is_documented` keep scripting.md complete:
if a function isn't there, it doesn't exist.

## Project anatomy

```
project.json        name, start scene, display (e.g. 320x240, scale 3), fixed rate, input actions
scenes/*.scene      JSON: environment (sky, fog, shadows, gravity, navigation, postfx) + entities
prefabs/*.prefab    reusable entity trees, instanced in scenes or with wpe.instantiate
scripts/*.luau      one class per file (return a table), attached with "script": {"path": ...}
meshes/ (.glb, .prim)  sounds/  music/  fonts/  sprites/  ui/
```

Start from a template, never from nothing: `wpe_editor my_game --init --template stealth`. Each template
is a small complete game, written to be read. Paths below like `templates/stealth/scripts/guard.luau` mean
that template's `scripts/guard.luau`: in the engine's repository it is right there; from a game project,
make a copy to read with `wpe_editor <scratch-dir> --init --template stealth` (`wpe_editor` with no
arguments lists the templates). Copying a template's script into the game (a state machine, a camera) is
fine: they are meant to be reused.

## Scripts in one screen

```lua
local Enemy = {}
Enemy.properties = { speed = 3, target = "player" } -- defaults; scenes and the inspector override

function Enemy:on_start() self.player = wpe.find(self.target) end       -- once, first update
function Enemy:on_update(dt) end                     -- every frame (game time); drawing, timers, input edges
function Enemy:on_fixed_update(dt) end               -- fixed steps: movement with wpe.move_character
function Enemy:on_collision_enter(other) end         -- also _exit, on_trigger_enter/_exit
function Enemy:on_nav_arrived() end                  -- also on_nav_failed
function Enemy:take_damage(n) end                    -- any method: wpe.send(e, "take_damage", 5)

return Enemy
```

- Script properties are instance fields, so they hide methods of the same name: a property `impact` makes `self:impact()` call a number. Name them differently.
- Find entities once (`wpe.find(name)`) and keep the handle; `wpe.get_script(e)` is another script's
  `self`; `wpe.broadcast(method, ...)` calls everyone who has the method.
- Angles: scripts use radians (`wpe.set_rotation(e, vector.create(0, yaw, 0))`), scene files degrees
  (`"euler"`). Entities look down **−Z**: `yaw = math.atan2(-dir.x, -dir.z)`.
- `wpe.destroy` is deferred to the end of the update. Structural changes are refused in `on_destroy`.
- Input: name actions in project.json (`"jump": [{"key": "space"}, {"pad_button": "south"}]`), read them
  with `wpe.action_value/down/pressed`. Keep `pressed` edges in `on_update` and act on them in
  `on_fixed_update` (see the templates' players).
- Gamepad players are numbered from 1 in Luau.

## Mapping the generic skills

| Generic skill | In WillPowerEngine |
|---|---|
| game-ai (pathfinding, steering, state machines, perception) | **Never hand-roll A\* or steering.** Give the entity `nav_agent` (and a `character` to walk with physics), then `wpe.nav_move_to` / `nav_follow` / `nav_stop`; react in `on_nav_arrived` / `on_nav_failed`. Perception: a distance + angle test with `wpe.forward`, then `wpe.raycast(eye, dir, dist, {ignore = self.entity})` for line of sight. Noise: `wpe.broadcast("on_noise", pos, radius)`. Wandering: `wpe.nav_random_point(home, r)`. Moving blockers: `nav_obstacle`. The full pattern is `templates/stealth/scripts/guard.luau`; a minimal one `templates/third_person/scripts/wanderer.luau`. Animation-driven AI: `wpe.set_anim_states`. Firing or waving while running: `wpe.play_layer(model, clip, "chest", loop, fade)` plays a clip over that bone's subtree only (`stop_layer` fades it out). **State machines** (players, enemies, NPCs): copy `templates/dialogue/scripts/lib/states.luau` (states as tables of `enter`/`exit`/`update`/`fixed_update` and event functions; returning a state's name moves there; `machine:send(event)`, `States.extend` for shared behaviour, `push`/`pop` for interruptions like hurt or stun; `machine.state`/`.time` to show while debugging); `templates/dialogue/scripts/talker.luau` uses it for NPCs, and `templates/platformer/scripts/player.luau` for a player's movement (grounded/airborne base states, jump buffer and coyote time as states). |
| camera-systems | Cameras are entities with `"camera"`; `wpe.set_camera(e)`. Orbit with collision: `templates/third_person/scripts/orbit_camera.luau`; chase camera: `templates/racing/scripts/chase_camera.luau`; side-scroller: `templates/platformer/scripts/side_camera.luau`; first person: a `head` child (first_person). Shake: `wpe.shake`. Split screen (local multiplayer): one camera per player and `wpe.set_views({{camera = a, width = 0.5}, {camera = b, x = 0.5, width = 0.5}})`; draw each player's HUD inside `wpe.get_views()[i]`'s `pixel_x/pixel_y/pixel_width/pixel_height`. Controls: read actions per player (`wpe.action_value(name, player)`); with one pad, `wpe.set_keyboard_player(2)` gives the keyboard to player 2. |
| game-feel (juice) | Built in: the `speed_lines` post effect (streaks rushing past for a dash or top speed), the `glitch` post effect (the picture breaking up: a big hit, tween `strength` 1 to 0; a corrupted machine, low `strength` and high `calm`), `wpe.hit_stop`, `wpe.slow_motion`, `wpe.set_time_scale`, `wpe.shake` (with `kick = direction * meters` for a directional jolt), `wpe.set_fov` (zoom punch), `wpe.tween` / `tween_value` with easing, particles (`wpe.set_particles`, `emit_particles`; `stretch` draws them as streaks along their motion: rain, sparks; `shape` `"curve"` with `curve = wpe.get_slash(e).points` spawns them along a slash's arc, `"disk_edge"` makes a ring, with `outward = true` a flat shockwave burst (pair it with the `shockwave` post effect); `attractor` + `attraction` (+ `attractor_radius` to swallow) sucks particles in for a charge-up; `flutter` + `flutter_rate` sway them sideways: snow, ash, leaves; falling leaves also `tumble` (flip over), drift in the scene's `wind`, `land` on the ground at `land_y` and pick a `random_frame` of a leaf sheet: docs/scenes.md#particles has a recipe; debris (stones, bones, shell cases) sets `land`, `bounce`, `friction`, `size_vary` and `land_local`, so it hops, slides and lies still on the floor its emitter stands on: `emit_particles` where the hammer hits), the ground itself swelling in a shockwave (`wpe.set_bulge` on an entity you move along the floor; the floor mesh needs `bend` 1 and a `.prim` with `segments`: docs/scripting.md#bulges-in-the-ground), weather and moods changing while playing (`wpe.set_fog`, `set_height_fog`, `set_color_grade`, `set_ambient`, `set_sky`, `set_wind`: colors are vectors, ease them with `wpe.tween_value`; a storm = streak particles following the camera + thick fog + strong wind), trails, layers lying on other surfaces (snow or puddles on a road, decals: give the layer `wpe.set_depth_bias(e, 2)` or the mesh key `depth_bias`, or it flickers through), marks on the ground (`wpe.set_marks` on an entity at a tire's contact patch: skid marks while it slides, tracks in snow; `strength` per sample, they last and fade), slashes, lightning (`wpe.set_lightning(coil, {target = terminal})`: a branching arc that flickers into a new shape every `flicker` seconds, `voltage` for how wild; `spread` without a target for sparks reaching out at random; chain lightning: one arc per jump with a `duration`, fired with `wpe.strike_lightning`), flames (`wpe.set_flame(torch, {height = 1, width = 0.5})`: a stylized flame that streams back from movement and bends in the wind; tween `strength` to 0 to put it out; `prefabs/soul_fire.prefab` and `flame.prefab` in the engine's sample project have embers and a light), dissolving (`wpe.tween_value(0, 1, 1.2, function(v) wpe.set_dissolve(enemy, v) end)`: noise eats the model away with a glowing edge, shadow included; 1 down to 0 beams something in; `{edge, color, scale}` for the look), coats (`wpe.set_coat(e, amount, {...})`: stone, ice, rust or char grows over a model with a crack or glowing line along its front, shape and shadow kept; `from` + `spread` grow it from a point, `inward = true` from far toward it, so tweening 1 to 0 cracks a statue's stone off from its heart; freezes, petrify, burnt bodies), holograms (`wpe.set_hologram(e, 1, {color = wpe.color(1, 0.8, 0.3, 0.6)})`: a flickering see-through projection with scanlines; tween 0 to 1 to beam in; ghost cars, displays, save terminals), ropes (`wpe.set_rope(hook, {length = 2, carry = lantern, end_weight = 10})`: chains, cables, hair and vines hanging and swinging in gravity and wind; `target = other` ties both ends (slack cables, bunting), `collider = head` keeps hair off a body, `image` + `tile` for chain links; `wpe.reset_rope` after a teleport), cloth (`wpe.set_cloth(e, {pin = "left", width = 1.6, height = 1, image = "textures/flag.png"})`: flags on poles, banners and curtains (`pin = "top"`), washing on a line (`"top_corners"`), capes on a character's back bone with `collider = body`; the wind makes them ripple), spring bones (`wpe.set_spring_bone(bone, {tip = vector.create(0, 0.4, 0), stiffness = 0.25, damping = 0.35, drag = 1})` on a model's coat, hair, ear or tail bones, found by name under `wpe.instantiate`'s entity: they trail, overshoot and settle on top of the animation), post effects (`local fx = wpe.add_postfx({effect = ...})` returns an id that stays valid while others come and go: drive it with `wpe.set_postfx(fx, {...})`, end it with `wpe.remove_postfx(fx)`; at most `wpe.MAX_POSTFX`, check `wpe.postfx_room()`; shockwave (round, or along a straight cut with `length` and `angle`), radial_blur, black_hole, acrylic (frosted menu backdrop), underwater (tint/murk/wobble, ripples, light shafts and caustics below a water line; move `surface_y` with `wpe.world_to_screen` each frame), sun_rays (beams from a screen point, shimmer, silhouettes casting shafts with `occlusion`), cracks, shatter, color_adjust...), scene transitions (`wpe.load_scene(path, {transition = "fade", duration = 0.4})`: fade, wipe, iris, dissolve). Squash and stretch: the platformer's player. Hit flashes: `wpe.set_overlay(model, wpe.color(1, 1, 1, 0.8))`; fading a model: `wpe.set_transparency(model, t)`. Afterimages for dashes, double jumps and drifts: `wpe.set_afterimages(model, {color = wpe.color(0.4, 0.85, 1, 0.65)})` leaves posed copies that fade by themselves (`emitting = false` ends it, `wpe.leave_afterimage(model)` leaves a single one). Cutting a body in half: two copies with `wpe.set_clip_plane(copy, point, normal, wpe.color(0.5, 0, 0))`, opposite normals, then move the halves apart; into more pieces: one copy per piece with `wpe.set_clip_planes(copy, {{point, normal}, ...}, cap)` (up to three planes; what is in front of all of them stays). Glowing blades, spells and lamps: `wpe.set_glow(trail_or_model, 1)` (emissive materials glow anyway) under a `bloom` post effect, placed first in the list. A heat haze, blur or underwater wobble that should leave the hero crisp: `wpe.set_post_layer(hero, 1)` and the effect's `skip_layers = 2`. |
| input-systems | Actions in project.json bound to keys, mouse, pad buttons and axes at once (docs/runtime.md#input-actions); dead zones in `input`; `wpe.rumble`; mouse look with `wpe.set_mouse_captured` and `wpe.mouse_delta`. Rebinding: `wpe.get_bindings` / `set_bindings` / `reset_bindings` (saved for the player automatically, loaded at every start), `wpe.listen_binding(device)` + `wpe.heard_binding()` to catch the key or button to use (the press is swallowed). Device prompts: `wpe.action_prompt(action, player, direction)` gives "Space" / "A" / "Cross" for the device used last, `wpe.input_device()` the device and pad style. A complete controls screen with swapping: `templates/platformer/scripts/controls.luau` (its pause menu). |
| physics-tuning | `rigidbody` (static/kinematic/dynamic, damping, gravity_scale), `collider` (box, sphere, capsule, convex, mesh; friction, restitution, trigger; collision `layer`/`ignore_layers`, `wpe.set_collision_layer`: things that pass through each other but not the walls, like ghost cars), `character` for player-like movement (`wpe.move_character` returns the clipped velocity: keep it; crouch or roll with `wpe.resize_character`, which refuses to grow into a ceiling, and `wpe.character_fits` for the headroom). Queries: `wpe.raycast`, `shape_cast`, `overlap` (options `ignore`, `triggers`, `ignore_layers`). Gravity is the script's to add for characters. |
| level-design | Scenes are JSON entities; build with `.prim` boxes (a `texture` with `tile` repeats it per meter as the box is scaled, seamless across pieces: big boxes, not many small ones; `faces` tints single faces, e.g. a dark gradient down the camera-facing front of side-view ground) or glTF models; box colliders for most ground (one long box per floor run, turned boxes for straight slopes), mesh colliders only for irregular shapes. Prefabs for repeated pieces. Line pieces up exactly with the editor's corner snap (T: drag a corner of one box onto another's; `snap_corner` command), which follows rotations, so flat and sloped tiles meet. Check walkability with the editor's View > Navigation (N) and Test a path; check collisions with View > Physics shapes (P). Give each area its own mood with `env_zone` entities (docs/scenes.md#environment-zones: ambient, fog, `height_fog` ground mist, sky colors, clouds, a sun tint, a color-grade LUT and wind, blended in by distance as the camera enters); the scene's own `height_fog`, `grade` and drifting sky `clouds` (a LUT made from the editor's neutral LUT in an image editor) set the base look. Zones blend by the camera's position; in side-scrollers call `wpe.set_env_zone_focus(player)` so they follow the player instead. A `heat_haze` part (or post effect) makes a hot area shimmer. Scripts fade zones (`wpe.set_env_zone(e, {strength})`) and read `wpe.get_env_zone(e).weight` for an area's ambience. |
| save-systems | `wpe.save_data(name, value)` / `load_data` / `delete_data` (numbers, strings, booleans, vectors and tables of them, written atomically to the player's save directory); `wpe.list_data(prefix)` lists saves, files players put there too (sharing ghosts or levels: validate them whole, they come from anywhere), and `wpe.open_data_folder()` shows the folder. |
| game-ui-ux | Retained UI entities: `ui` (anchors + offsets), `sprite` (nine-slice), `text` (readable over busy backgrounds with a drop shadow and/or outline: `shadow_color`/`shadow_offset`/`outline_color`/`outline_width` keys, `wpe.set_text_style`; opaque colors, alpha 0 = off), `button` (`on_click`; `on_focus`/`on_blur` when the focus moves: highlight only the focused entry with `wpe.set_sprite_color` alpha, since button tints also cover the label; a sliding cursor under the labels must be the parent's first child: `set_sibling_index` command, `wpe.set_sibling_index`), `toggle` / `slider` (`on_change`), display options for a settings screen (`wpe.get_display()` / `wpe.set_display{fullscreen, scaling = "integer"|"fit"|"stretch", scale, vsync}`: applied and saved for the player at once, the next run opens that way; `max_scale` lists window sizes; Alt+Enter is built in and `get_display` follows it, so read it when the screen opens), `text_input` text fields (`on_change(text)`, `on_submit(text)`; keys stop driving actions while typing; ASCII only; `racing_online`'s menu has two), focus navigation with keys and pads built in. Immediate HUD: `wpe.draw_text`, `draw_rect`, `draw_image` (a logo or icon over rects drawn before it; `image_size`), `world_to_screen` (marks over heads). The editor's 2D view edits UI. A logo or icon at its own pixel size: the sprite's Image size / 2x / 3x buttons, `fit_ui_image` command, `wpe.ui_fit_image(e, scale)` (anchors in one point, whole pixels: crisp). |
| audio-design | `wpe.play_sound(path, {volume, pitch, position, bus, duck})`, `audio_source` components (spatial, looping), `wpe.play_music` with crossfades, buses with `wpe.set_volume` (master, effects, music, voice). Dialogue on `wpe.BUS_VOICE` ducks the music automatically (`wpe.set_ducking`, project `duck_*`; `duck = true` for other sounds). Beat sync and resuming: `wpe.music_position`, `music_length`, `seek_music`. Muffled (under water, behind walls): `wpe.set_lowpass(wpe.BUS_MASTER, 600)`, 0 off. Ambience loops fading in and out: `wpe.set_sound_volume(voice, volume, seconds)` (start them at a tiny volume). Engines and other loops that follow a value: `wpe.set_sound_pitch(voice, pitch)` every frame. |
| save/load scenes, menus | `wpe.load_scene`, `wpe.get_scene()` (the current scene file, a key for what a level remembers in `wpe.save_data`), a title scene without a camera is a 2D screen (UI only). |
| multiplayer | `net` component + `wpe.net_*`; host-authoritative ownership; read docs/networking.md, start from `racing_online`. |
| performance-optimization | The target is a CPU rasterizer at low resolution: keep triangle counts modest, use frustum culling (on), `max_texture_size`, fewer lights with shadows. Measure first: `wpe_runtime --profile` (or `wpe.show_profiler(true)`) shows the engine's stages and the costliest scripts as bars; wrap suspect code in `wpe.profile_begin(name)` / `wpe.profile_end()` to see it as its own bar; headless, read `wpe.get_profile()` or take a `--screenshot` with `--profile`. The editor's Performance panel and the `stats` command show the same. |
| shader-programming | No user shaders (software renderer). Use materials (glTF PBR, emissive, vertex colors), `texture_filter`, `vertex_snap` and `affine_textures` (PS1 wobble and texture swim), water, wind (a mesh's `wind` amount and the scene's `wind`: grass and leaves sway), UV scrolling, and the post-effect chain. |
| dialogue-systems, visual-novel | The `dialogue` template: conversations as data (`dialogues/*.luau`: nodes with pages, choices, `when`/`unless` flag conditions, `set`/`clear`/`event` effects; format at the top of `scripts/lib/conversation.luau`), story flags (`scripts/lib/story.luau`, optionally saved), a typing dialogue box with voice blips on `wpe.BUS_VOICE` (the music ducks) and choices, and villagers that notice you and show the device's interact prompt. New characters: a `talker.luau` entity with `conversation = "dialogues/<name>"`. |
| card-game | No built-in system: `text`/`button` UI entities plus a script holding the data (Luau tables in a `require`d module). |
| genres | platformer → `platformer` (with a pause menu and controls screen; give the hero, enemies and pickups a `blob_shadow` so jumps show where they land, bigger and darker in side views); fps-shooter → `shooter` (gun, hitscan, ammo, targets; `first_person` without the gun); action/adventure → `third_person`; RPG / adventure with NPCs and quests → `dialogue`; racing → `racing` / `racing_online` (`wpe.set_reflection(body, 0.5)` makes car paint shine with the sky and the sun's glint; a `lens_flare` post effect with a low sun flares when driving into it; `wpe.set_snow(ground, 1)` covers the land in snow but not its walls, leave the road and cars out); stealth / enemy AI → `stealth`. Copy the closest template. |

## Working as an agent

- **The editor is scriptable.** Every UI action is a JSON command, headless or live:
  `wpe_editor my_game --command '{"cmd": "help"}'`, batches with `--run file.jsonl`, a running editor with
  `--send`. Useful: `list_entities`, `get_entity`, `create_entity`, `set_component`, `set_script_property`,
  `set_environment`, `save_scene`, `play` / `frames` / `stop`, `screenshot` (`"target": "editor"` for the
  whole window), `nav_info` / `nav_path`, `check_script`, `run_lua` (edit mode). Ids change after undo,
  stop and loads: list again.
- **Look at the result.** `wpe_runtime --project my_game --headless --frames 120 --fixed-dt 0.0333
  --screenshot out.png` (add `--debug-nav` or `--debug-physics`), then open the PNG.
- **Play it like a player, headless.** `--input play.json` feeds keys, pad buttons and sticks, text and
  clicks at chosen frames or times (`{"frame": 60, "key": "return"}`, `{"time": 2, "pad_axis": "left_x",
  "value": 1}`; format in [runtime.md](docs/runtime.md#input-replays)), so a test gets past the title screen
  and through menus without changing the game's scripts; `--record-input play.json` records a session to
  replay.
- **Errors are loud and precise.** Scene loads reject unknown keys with the line; script errors name the
  file and line in the log. Fix what the message says.
- **Unsaved scenes are protected:** pass `"discard": true` to `load_scene` / `new_scene` on purpose.

## This skill in a game project

`wpe_editor <dir> --init` installs it into the new project (`.claude/skills/willpowerengine/`, with its
references), stamped with the engine version and a `skill_id` in the front matter. After updating the engine,
refresh it with `wpe_editor <project> --update-skill` (or the editor's File > Update Claude skill, or the
`update_skill` command); the editor warns when a project's copy is from another engine build. Don't edit
the installed files by hand: refreshing replaces them. If the engine and the game disagree, the engine you
run is right: refresh the skill.

## Pitfalls

- `wpe` is read-only and the sandbox has no `io`/`os`: files go through `wpe.save_data` and assets.
- Names starting with a dot (`.git/`, `.claude/`, `.dev/`) are never assets: not listed, packed or loaded. Keep
  source art and tool files there; never put game assets there.
- Don't move a character entity with `wpe.set_position` every frame: that teleports. Use
  `wpe.move_character`, or give it a `nav_agent`.
- A `nav_agent` with a `character` falls with physics gravity; without one it sticks to the nav grid's
  floor. The grid is built from **static** colliders only; crates and doors are obstacles.
- Agents need a reachable destination: a point on a crate's top is usually its own island (they walk as
  near as they can and report `on_nav_failed`).
- Doorways narrower than about 2 x `agent_radius` + `cell_size` (1.05 m by default) close in the nav grid.
- The fixed step runs at the project's `fixed_rate`; movement belongs in `on_fixed_update`. The engine draws
  what the steps move between its last two poses (render interpolation), so it stays smooth at any display
  rate, and `on_update` sees those drawn poses: follow cameras go in `on_update`. After a teleport (a
  respawn, a warp), call `wpe.skip_interpolation(entity)` so it doesn't slide there over a frame.
