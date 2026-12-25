# Scripting with Luau

WillPowerEngine runs entity behavior in [Luau](https://luau.org) scripts. Each script file returns a table of callbacks (its "class"). Every entity that has the script attached gets its own instance table, `self`.

```lua
local Spinner = {}

function Spinner:on_start()             -- once, before the first on_update
	self.speed = 1.5                    -- instance state lives on self
end

function Spinner:on_update(dt)          -- every frame (variable dt)
	wpe.rotate(self.entity, vector.create(0, 1, 0), self.speed * dt)
end

function Spinner:on_fixed_update(dt)    -- every fixed simulation step (physics-aligned)
end

function Spinner:on_destroy()           -- component removed, entity destroyed, or host shut down
end

function Spinner:on_reload()            -- after hot reload; self keeps all its fields
	self.speed = 1.5                    -- re-apply constants that on_start set
end

function Spinner:on_collision_enter(other)  -- physics: started touching `other` (also on_collision_exit)
end

function Spinner:on_trigger_enter(other)    -- physics: a trigger overlap began (also on_trigger_exit)
end

function Spinner:on_click()                 -- UI: this entity's button was clicked
end

function Spinner:on_focus()                 -- UI: this entity's button got the focus (also on_blur: lost it)
end

function Spinner:on_nav_arrived()           -- navigation: this agent reached its destination (also on_nav_failed)
end

return Spinner
```

`self.entity` holds the entity handle. All callbacks are optional.

## Script properties

A scene file can configure each script instance through `properties` (see [scenes.md](scenes.md)):

```json
"script": {"path": "scripts/spinner.luau", "properties": {"speed": 0.8, "label": "slow", "axis": [0, 1, 0]}}
```

Properties are plain fields of `self`, set before `on_start`. Numbers, booleans, strings and `[x, y, z]` vectors are allowed.

A script declares the properties it takes, with their defaults, in a `properties` table on its class:

```lua
local Spinner = {}
Spinner.properties = { speed = 1.2, label = "", axis = vector.create(0, 1, 0) }

function Spinner:on_start()
	wpe.log(self.speed) -- 1.2 unless the scene sets another value
end
```

Every instance starts with the declared defaults, and the scene's values are then set over them. The editor's inspector lists the declared properties, with a Reset button on those that differ from their default. Entries that aren't numbers, booleans, strings or vectors are ignored, and so are names that can't be properties (such as `entity`). When hot reload declares a new property, the running instances receive its default, and properties they already hold keep their values.

When a scene is saved, each property is written with its current value, so a script that changes `self.speed` saves the new value. A property equal to its declared default is not written, and neither is one that now holds something else (a table, a function or nil). Scripts that declare nothing still accept any property from the scene; read those with a fallback (`self.speed or 1`). From C, `wpe_script_set_property()` (NIL removes a property, or resets a declared one), `wpe_script_visit_properties()` and `wpe_script_visit_declared()` do the same.

## Lifecycle and rules

- **Callback order:**
  - `on_start` runs during the first update after the script is attached.
  - `on_fixed_update` only begins after `on_start` has run.
  - `on_destroy` runs only for instances that started.
  - Collision and trigger callbacks run after each physics step, for both entities involved (each gets the other as `other`). A trigger's own script and the visiting entity's script both get `on_trigger_enter`/`on_trigger_exit`. Triangle-mesh colliders (`mesh`) never enter triggers: the ground a checkpoint lies on stays quiet.
  - `on_nav_arrived` and `on_nav_failed` run on an agent's own script after the fixed step in which it got there (or got as near as it could).
  - `on_click` runs at the start of the frame, before the fixed steps and `on_update`, for each button clicked by that frame's input (on the button entity's own script).
  - `on_blur` and `on_focus` run just before that, when the focus moved since the last frame: `on_blur` on the button that lost it, then `on_focus` on the one that has it now (a click on another button focuses it before clicking it). Whatever moved it counts: the mouse, navigation, `wpe.ui_focus` (reported at the start of the next frame) or the focused button being hidden, disabled or destroyed (only `on_blur` then). Use them for highlights, sounds or a description of the focused entry.
- **Changing the world:** scripts may spawn, modify and destroy entities freely during `on_start`, `on_update` and `on_fixed_update`. `wpe.destroy` is deferred: the entity and its children are destroyed at the end of the current update.
- **Inside `on_destroy`:** you may read and modify components and call `wpe.destroy`. Spawning, attaching scripts, adding/removing lights or physics components and reparenting raise errors there. When the entity is being despawned, its physics body is already gone.
- **Errors:** an error in a callback is logged with a stack trace, and that instance is disabled until its script is reloaded. Other scripts keep running.
- **Budgets:** each callback has a time budget (infinite loops are interrupted), and the VM has a memory limit. Hitting either counts as an error.
- **Hot reload:** keeps every instance's state and swaps in the new code. A file that fails to compile leaves the previous version running. When a module changes, every script reloads, so each one gets the new module.

## Modules

`require(path)` loads a module: a Luau file that returns a value, usually a table of functions. The path is an asset path, and `.luau` may be left out:

```lua
-- scripts/lib/util.luau
local util = {}
function util.approach(value, target, step) ... end
return util

-- scripts/hero.luau
local util = require("scripts/lib/util")
```

A module runs once, and every `require` of it returns the same value, so modules can also hold state shared between scripts. Modules can require other modules; a module that ends up requiring itself raises an error. A module has its own globals, like a script file. When a module changes, hot reload drops every module and reloads every script, so each one requires the new version. If the module is broken, the scripts keep running as they were until it's fixed. `scripts/lib/util.luau` holds the demo scripts' shared helpers.

## Sandbox

- **Available:** the Luau standard libraries `math`, `string`, `table`, `coroutine`, `bit32`, `utf8`, `buffer`, `vector`, and `os.time/clock/date/difftime`. `require` loads modules from the game's own files.
- **Not available:** `io`, `loadstring`/`load`, `dofile`, `getfenv`/`setfenv`, and any other `os` functions.
- **Read-only:** globals and libraries can't be modified.
- **Separate globals per file:** each script file has its own global environment, so globals never leak between files.
- **Paths:** script, prefab, sound and music paths are asset paths in the game's virtual file system (a directory during development, `.pak` archives in a shipped game), with forward slashes. They can't be absolute or climb above the root with `..`, so scripts can only read what the game ships.

## API reference (`wpe`)

Entity handles are numbers. Passing a handle that isn't alive raises an error. Vectors use Luau's built-in `vector` type (`vector.create(x, y, z)`; arithmetic and `vector.magnitude`, `vector.normalize`, `vector.dot` and `vector.cross` work as usual).

| Function | Description |
|---|---|
| `wpe.log(...)` / `print(...)` | Log the arguments (separated by spaces) at INFO level, tagged with the script location. |
| `wpe.spawn([name]) -> entity` | Create an entity with an identity Transform and an optional name. |
| `wpe.destroy(entity)` | Destroy an entity and its children at the end of the current update. Dead handles are ignored. |
| `wpe.is_alive(entity) -> bool` | Whether the handle refers to a live entity. |
| `wpe.get_name(entity) -> string?` / `wpe.set_name(entity, name)` | Display name. |
| `wpe.find(name) -> entity?` | An entity with this name, or nil. It scans every name, so look entities up once (in `on_start`) and keep the handle. |
| `wpe.find_all(name) -> {entity}` | Every entity with this name, in no particular order (an empty list for none): the lamps along a tunnel, all the coins in a level. It scans every name, like `find`. |
| `wpe.get_parent(entity) -> entity?` | Parent, or nil. |
| `wpe.set_parent(entity, parent?, keep_world = true)` | Reparent (nil detaches). With `keep_world`, the world placement is preserved. |
| `wpe.get_sibling_index(entity) -> number` / `wpe.set_sibling_index(entity, index)` | A child's place among its parent's children (1 = first; past the end = last). Child order is the UI's draw order, later children on top, so moving a popup last brings it to the front. Roots raise: they keep creation order (put them under a common parent to order them). |
| `wpe.children(entity) -> {entity}` | Direct children in order. |
| `wpe.instantiate(prefab, [position]) -> entity` | Instantiate a prefab file (`.prefab`, see [scenes.md](scenes.md#prefabs)), a model asset path (glTF or `.prim`), or a name from the project's `prefabs` (or registered in C) that maps to either. Prefab files are parsed once and read again when they change; models are loaded once. Returns the root entity, which always has a transform (a prefab root written without one gets it), so `position` and the transform functions work on it. A prefab's physics bodies are made at once, at `position`, so `wpe.get_velocity` and the other body functions work on them right away. An animated model starts playing its first animation. |
| `wpe.attach_script(entity, path) -> bool` | Attach (or replace) a script. |
| `wpe.get_position(entity)` / `wpe.set_position(entity, v)` | Local position. |
| `wpe.get_rotation(entity)` / `wpe.set_rotation(entity, euler)` | Local rotation as XYZ Euler angles in radians (applied X, then Y, then Z). |
| `wpe.rotate(entity, axis, radians)` | Rotate around an axis given in parent space. |
| `wpe.get_scale(entity)` / `wpe.set_scale(entity, v or number)` | Local scale. |
| `wpe.get_world_position(entity)` | World-space position, computed from the current transforms. |
| `wpe.forward(entity)` | World-space forward direction (local −Z). |
| `wpe.look_at(entity, target, [up])` | Turn so that forward points at a world-space target. |
| `wpe.set_light(entity, {type, color, intensity, range, inner_cone, outer_cone, shadows})` | Add or update a light. Missing fields keep their current values (or the defaults). |
| `wpe.get_light(entity) -> table?` / `wpe.remove_light(entity)` | Read or remove a light. |
| `wpe.LIGHT_DIRECTIONAL`, `wpe.LIGHT_POINT`, `wpe.LIGHT_SPOT` | Light type constants. |
| `wpe.set_visible(entity, bool)` | Show or hide every mesh in the entity's subtree. An instantiated model has an entity per glTF node, named as in the file, so its parts (a sword drawn or sheathed) can be shown and hidden one by one: find them under the instance with `util.find_child(root, name)` from `scripts/lib/util.luau`, which unlike `wpe.find` stays within that copy of the model. |
| `wpe.set_unlit(entity, bool)` | Draw every mesh in the entity's subtree unlit (its own colors: texture times material, no lights; the sun's shadow can still darken it), or lit again. It is the mesh's `unlit` setting from scene files and the editor, for models made in code: call it after attaching parts (a hat on a socket) to cover them too. |
| `wpe.set_shadows(entity, {cast = bool, receive = bool})` | Whether every mesh in the entity's subtree casts the sun's shadow and is darkened by it (the mesh's `cast_shadows`/`receive_shadows` from scene files; both on by default). Fields left out stay as they are. Effects such as glows and flames usually want neither. |
| `wpe.set_overlay(entity, [color])` | Lay a color over every mesh in the entity's subtree, by the color's alpha: `wpe.color(1, 1, 1, 0.8)` flashes a hit white, `wpe.color(0.4, 0.9, 1, 0.6)` tints an afterimage. It covers the shaded result (lighting, shadow and fog), so a full alpha shows the color alone. nil takes it off. Not saved in scene files. |
| `wpe.set_reflection(entity, amount)` | Make every mesh in the entity's subtree mirror the environment: 0 none (the default) .. 1 fully. The sky (or the scene's `reflection` image, [scenes.md](scenes.md#environment)) is looked up in the direction a view ray bounces off the surface and screen-blended over the lit color, so its bright parts and the sun's glint shine on the mesh and slide over it as it turns, like the paint of a PlayStation-era racing car; dark parts change nothing. Car paint 0.4..0.7, chrome 1. It is the mesh's `reflection` setting from scene files and the editor. Lit materials only (unlit and normal-mapped ones ignore it). |
| `wpe.set_depth_bias(entity, pixels)` | Every mesh in the entity's subtree wins depth ties by `pixels` (0..16) of its own depth slope (a polygon offset): a thin layer on another surface (snow on a road, puddles, a decal) stops flickering through it, even with vertex snapping. 1..2 is usually enough; 0 is none (the default; scene key `depth_bias`). |
| `wpe.set_glow(entity, amount)` | Everything drawn in the entity's subtree (meshes, billboards, particles, trails, marks, slashes, lightning, flames) shines by `amount` (0..1) for a `bloom` post effect: a blade, a furnace seam, a spell. 0 is none (the default; scene key `glow`). Emissive light glows by its brightness without it. |
| `wpe.set_post_layer(entity, layer)` | Everything drawn in the entity's subtree marks its pixels with post layer `layer` (a whole number 0..7; 0 the default; scene key `post_layer`). Post effects whose `skip_layers` mask has the layer's bit (`1 << layer`) leave those pixels as they were: the hero on layer 1 and a heat haze with `skip_layers = 2` keep the hero crisp while the scenery shimmers. |
| `wpe.set_snow(entity, amount)` | Let snow settle on every mesh in the entity's subtree: 0 none (the default) .. 1. Faces turned up (more than about 45 degrees) take a slightly blue white in place of their vertex colors, fully on flat ground, while steep rock and walls stay bare; the light, shadows and fog still fall on it, so a snowy landscape keeps its shading and goes dark at night. Leave the road and the cars out. Per vertex, as it's done in the vertex shader. |
| `wpe.set_dissolve(entity, amount, [{edge, color, scale}])` | Dissolve every mesh in the entity's subtree: 0 whole (the default) .. 1 gone. A noise pattern eats the meshes away, their shadows too, with a glowing edge along the cut: `edge` (0..1 of the pattern, default 0.08) how wide, `color` (`wpe.color`, default orange; its alpha is how much the edge glows for a `bloom` effect, 0 a bare cut), `scale` (0.001..1000 meters a cell of the pattern, default 0.25; smaller is finer). The pattern is kept in the entity's space, so the whole model dissolves as one and the holes stay put as it moves and turns. Options left out stay as they are. Tween the amount: `wpe.tween_value(0, 1, 1.2, function(v) wpe.set_dissolve(enemy, v) end)` for a death, 1 down to 0 to beam something in. It is the mesh's `dissolve` keys in scene files and the editor. |
| `wpe.get_dissolve(entity) -> amount, {edge, color, scale}` | The first mesh's dissolve in the entity's subtree, or nil when it has no mesh. |
| `wpe.set_coat(entity, amount, [{color, mottle, shine, edge, edge_color, scale, from, spread, inward}])` | Coat every mesh in the entity's subtree: 0 bare (the default) .. 1 covered. A second surface (stone by default; ice, rust, char) grows over the meshes in a noise pattern, lit like the rest; their shape and shadow stay. `color` (`wpe.color`, stone grey; its alpha is how fully it hides what is under it), `mottle` (0..1, default 0.35: color variation from a finer noise), `shine` (0..1, default 0: glossy highlights, for ice), `edge` (0..1 of the pattern, default 0.06) and `edge_color` (`wpe.color`, a dark grey; alpha 0 is a lit crack, above 0 the edge is unlit and glows that much for `bloom`) for the line along its front, `scale` (0.001..1000 meters a cell, default 0.25). `spread` (meters, default 0 = everywhere at once) grows it from the point `from` (a vector in the entity's space, scale left out, default its origin), reaching `spread` from it when complete; `inward = true` grows it from far away toward `from` instead. The pattern is kept in the entity's space, so the model is coated as one and the pattern moves with it. Options left out stay as they are. A statue coming to life, cracking off from its heart: `wpe.set_coat(gargoyle, 1, {from = vector.create(0, 1.2, 0), spread = 1.5, inward = true, edge_color = wpe.color(1, 0.45, 0.1, 1)})`, then `wpe.tween_value(1, 0, 2, function(v) wpe.set_coat(gargoyle, v) end)`. Ice: `{color = wpe.color(0.7, 0.88, 1, 0.85), shine = 0.9, edge_color = wpe.color(0.85, 0.95, 1, 0.6)}`; char: `{color = wpe.color(0.08, 0.06, 0.05), mottle = 0.6, edge_color = wpe.color(1, 0.35, 0.05, 1)}`. It is the mesh's `coat` keys in scene files and the editor. |
| `wpe.get_coat(entity) -> amount, {color, mottle, shine, edge, edge_color, scale, from, spread, inward}` | The first mesh's coat in the entity's subtree, or nil when it has no mesh. |
| `wpe.set_hologram(entity, amount, [{color, lines, flicker, glitch}])` | Turn every mesh in the entity's subtree into a projection: 0 solid (the default) .. 1 a hologram, see-through in the tones of one color, its outline brightest, with scanlines, a band of light drifting up, a flicker and slices that jump sideways now and then. Tween the amount to beam something in or let a solid thing turn out to be a projection. `color` (`wpe.color`, default light blue; its alpha is how much it glows for a `bloom` effect; brass gold suits old machines), `lines` (0..64 pixels a scanline, default 3; under 1 none), `flicker` (0..1, default 0.15), `glitch` (0..100 meters the slices jump, default 0.15, per vertex, so big faces bend rather than cut; 0 never). The options are kept until changed. It casts and takes no shadow while above 0. |
| `wpe.get_hologram(entity) -> amount, {color, lines, flicker, glitch}` | The first mesh's hologram in the entity's subtree, or nil when it has no mesh. |
| `wpe.set_transparency(entity, amount)` | Make every mesh in the entity's subtree see-through: 0 opaque (the default) .. 1 invisible, on top of the material's own alpha. With the scene's `dither_transparency` it fades in the PlayStation's screen-door pattern; otherwise it blends smoothly, still hiding its own far side. Faded meshes cast no shadow. For fading out afterimages and ghosts, or blinking while invulnerable. Not saved in scene files. |
| `wpe.set_clip_plane(entity, [point, normal, [cap_color]])` | Cut every mesh in the entity's subtree along a plane: only the side `normal` points to is drawn (its shadow too), as if sliced there. `point` and `normal` are in world space when called; the plane is then kept in the entity's own space, so it moves with the entity. A `cap_color` (`wpe.color`, its alpha the amount) draws the inside: the back faces seen through the cut, flat in that color, so the body looks solid (dark red for flesh). Cut a model in two by instantiating it twice and clipping the copies with opposite normals; then move the halves apart. nil clears it (and any planes `set_clip_planes` set). Not saved in scene files. |
| `wpe.set_clip_planes(entity, [{{point, normal}, ...}], [cap_color])` | Cut along up to three planes at once: only what is in front of all of them is drawn, a wedge or a chunk, with the same world-space points and normals, entity space and `cap_color` as `set_clip_plane`. Dice a body into pieces with one copy per piece, each clipped by the planes around it (for a cross cut, four copies with `{{o, x}, {o, y}}`, `{{o, -x}, {o, y}}`, `{{o, x}, {o, -y}}`, `{{o, -x}, {o, -y}}`), then fling the pieces apart. nil or an empty list clears them. |
| `wpe.play_animation(entity, [animation], [loop = true], [fade = 0])` | Play an instantiated model's animation from its start: a 1-based index or the animation's name. nil resumes the current one where it is. With `fade` seconds it crossfades: the previous animation carries on underneath while the new one blends in, so a walk turns into a run without a jump. Bones an animation has no keys for stay at the model's rest pose (exporters often key only the bones a clip moves), so nothing is left where an earlier animation put it. |
| `wpe.stop_animation(entity)` | Pause playback. |
| `wpe.animation_time(entity, [seconds]) -> seconds` | Get or set the playback position. |
| `wpe.animation_speed(entity, [speed]) -> speed` | Get or set the playback rate (1 normal, 2 twice as fast, negative backwards). |
| `wpe.get_animation(entity) -> {index, name, time, duration, speed, playing, loop, fading, names}` | What's playing. `playing` turns false when a non-looping animation ends; `names` lists the model's animations. |
| `wpe.play_layer(entity, animation, bone, [loop = true], [fade = 0])` | Play a second animation over the bones from `bone` down (its subtree), on top of the one `play_animation` plays: firing with the upper body (`bone` = the chest) while the legs keep running, jumping or crouching. The layer starts from its beginning and its weight rises from 0 to 1 over `fade` seconds; playing it again while one is on (a re-fire, or the crouching version of the pose) restarts it at the weight it has. Bones of the subtree the layer has no keys for keep the base animation, and the bones outside it are never touched, so a fire clip can be a copy of idle with only the arms changed: its legs are ignored. A non-looping layer holds its last pose until `stop_layer`. The layer plays at speed 1, on game time. |
| `wpe.stop_layer(entity, [fade = 0])` | Fade the layer out over `fade` seconds (the arm lowering back into the run), after which its bones follow the base animation again. Nothing happens without a layer. |
| `wpe.get_layer(entity) -> {index, name, bone, time, duration, playing, loop, weight, stopping}?` | The layer, or nil when none is on. `playing` turns false when a non-looping layer ends; `weight` is how much of it shows (0..1); `stopping` is true while it fades out. |
| `wpe.time() -> seconds` | Accumulated game time from updates (it runs slower in slow motion, see [Game feel](#game-feel-slow-motion-hit-stop-shake)). |
| `wpe.frame() -> number` | Number of completed updates. |

### Animation state machines

Rather than starting animations by hand and polling for their ends, describe a character's animation once: its **states** (each plays one of the model's animations), the **parameters** game code sets (numbers, bools, triggers) and the **transitions** between states. Each update, after `on_update`, the first transition whose conditions hold crossfades into its state; the script hears about it and about the events its clips pass. The machine sits on the model's animator (found at or below the entity given), belongs to nothing else and is not saved in scene files: build it in `on_start`.

| Function | Description |
|---|---|
| `wpe.set_anim_states(entity, graph)` | Builds a state machine (replacing one already there) from the table below. Raises on anything wrong in it (an animation the model doesn't have, a transition to a state that isn't there). |
| `wpe.anim_set(entity, name, value)` | Sets a number or bool parameter. |
| `wpe.anim_trigger(entity, name)` | Sets a trigger: it stays set for the graph's `buffer` seconds (0.2), or until a transition fires on it. Press an attack a little early and it still counts. |
| `wpe.anim_get(entity, name) -> value` | A parameter: a number, or true/false for bools and triggers (set or not). |
| `wpe.anim_state(entity) -> name, seconds` | The current state and how long it has run (nil before its first update). |
| `wpe.anim_play(entity, state, [fade = 0.15])` | Enters a state now, whatever the transitions say (a hit reaction from a damage message). |
| `wpe.remove_anim_states(entity)` | Removes the machine; the animator keeps playing what it played. |

The graph:

- `params = {name = value}`: a number (its starting value), a bool, or `"trigger"`.
- `states = {Name = {clip, loop = false, speed = 1, speed_param, events}}`: `clip` is an animation's name or 1-based index; `speed` the playback rate (below 1 slows a clip down without re-exporting it); `speed_param` a number parameter the rate is multiplied by (a run cycle keeping pace with the character); `events = {name = seconds}` or `{name = {seconds, ...}}` (footsteps), times into the clip, when playing forwards.
- `start`: the first state (the first by name if left out).
- `transitions = {{from, to, when, exit, window, fade = 0.15, restart = false}, ...}`, tried in order (earlier ones win). `from` is a state or `"any"`. `when` is a list of conditions, all of which must hold: `"name"` (a bool true, a trigger set), `"!name"` (not), or `{"name", op, value}` with `>`, `<`, `>=`, `<=`, `==`, `~=`. `exit` waits until the clip is that far through (a fraction: 1 at its end). `window = {from, to}` allows it only while the clip is between those fractions (a combo's next attack is taken late in the swing). A transition from `"any"` skips the state it leads to unless `restart` (a hit reaction playing again on another hit).
- `buffer`: seconds a trigger stays set (0.2). `listener`: whose script hears the callbacks (the script that built it).

The listener's script gets `on_animation_state(state)` when a state is entered and `on_animation_event(name)` when a clip passes an event, both right after the animation update.

```lua
-- Beowulf's sword combo (scenes/sword.scene, scripts/sword_trail.luau, shortened).
wpe.set_anim_states(self.figure, {
	params = { attack = "trigger", speed = 0 },
	states = {
		Idle = { clip = "Idle", loop = true },
		Run = { clip = "Run", loop = true, speed_param = "speed", speed = 0.25 },
		Slash0 = { clip = "Slash0", events = { hit = 0.2 } },
		Slash1 = { clip = "Slash1" },
	},
	start = "Idle",
	transitions = {
		{ from = "Idle", to = "Run", when = { { "speed", ">", 0.3 } } },
		{ from = "Run", to = "Idle", when = { { "speed", "<=", 0.3 } } },
		{ from = "Idle", to = "Slash0", when = { "attack" }, fade = 0.1 },
		{ from = "Slash0", to = "Slash1", when = { "attack" }, window = { 0.45, 1 } }, -- the combo
		{ from = "Slash0", to = "Idle", exit = 1 },
		{ from = "Slash1", to = "Idle", exit = 1 },
	},
})
-- Each frame: wpe.anim_set(self.figure, "speed", speed); on a press: wpe.anim_trigger(self.figure, "attack")
function Hero:on_animation_event(name)
	if name == "hit" then self:deal_damage() end
end
```

### Timers

| Function | Description |
|---|---|
| `wpe.after(seconds, fn) -> id` | Calls `fn()` once, `seconds` of game time from now (0: at the end of this update). |
| `wpe.every(seconds, fn) -> id` | Calls `fn()` every `seconds` (more than 0) until cancelled. After a long frame it fires once and keeps its rhythm from then, rather than catching up. |
| `wpe.cancel(id) -> bool` | Stops a timer; false when it had already finished or was cancelled. |

Timers run at the end of each update, after `on_update`, on game time, so they stop while the game is paused. A timer belongs to the script that made it and goes away with it. An error in a timer is logged and cancels that timer; the script keeps running.

```lua
function Door:open()
	wpe.play_sound("sounds/creak.wav")
	wpe.after(2, function()
		self:close()
	end)
end
```

### Tweens

A tween eases an entity's transform to a target, or a number through a function, over time: doors swinging, pickups bobbing, UI sliding in, a light dimming. Tweens run after `on_update` and the timers, on game time (slow motion slows them) unless `real_time` is set. Like timers, they belong to the script that starts them and end with it; a tween of an entity that's gone just ends.

| Function | Description |
|---|---|
| `wpe.tween(entity, {position, rotation, scale, ...options}) -> id` | Eases the given properties (vectors; `rotation` in radians like `wpe.set_rotation`, turned the shorter way) from where they are when it starts. A newer tween of a property takes it over from older ones of the entity. |
| `wpe.tween_value(from, to, options, fn) -> id` | Calls `fn(value)` every update with a number eased from `from` to `to`: anything else (UI offsets, colors, light intensity, post-effect parameters, volume). |
| `wpe.cancel_tween(id) -> bool` | Stops it where it is (no `on_done`); false when it had already ended. |
| `wpe.stop_tweens(entity) -> count` | Stops all of an entity's tweens. |
| `wpe.is_tweening(entity) -> bool` | Whether one runs (or waits for its delay). |

Options: `duration` (0.5 s), `ease` (`"out_quad"`; also `"linear"`, `"smooth"` and `in_`/`out_`/`in_out_` with `quad`, `cubic`, `sine`, `expo`, `back` (overshoots), `elastic` (springs) and `bounce`), `delay` (seconds before it starts, taking its starting values then: chain tweens with delays), `loop` (`"once"`, `"repeat"` from the start, `"yoyo"` back and forth), `times` (plays in all for loops; 0, the default, forever), `relative` (targets are offsets: `{position = vector.create(0, 1, 0), relative = true}` rises a meter), `real_time`, `on_done` (called when it finishes, not when cancelled).

```lua
-- A coin bobbing forever, and a door that swings open, then says so.
wpe.tween(coin, { position = vector.create(0, 0.3, 0), relative = true, duration = 0.8, ease = "in_out_sine", loop = "yoyo" })
wpe.tween(door, { rotation = vector.create(0, math.rad(100), 0), duration = 0.6, ease = "out_back",
	on_done = function() wpe.play_sound("sounds/creak.wav") end })
-- A UI panel sliding in from the left.
local min_x, min_y, max_x, max_y = wpe.get_ui_offsets(panel)
wpe.tween_value(-320, 0, { duration = 0.4, ease = "out_cubic" }, function(shift)
	wpe.set_ui_offsets(panel, min_x + shift, min_y, max_x + shift, max_y)
end)
```

Tweens move transforms like `wpe.set_position` does: a physics body follows a moved entity as a teleport, so tween kinematic platforms by their velocity (`wpe.set_velocity`) when riders must be carried.

### Game feel: slow motion, hit-stop, shake

The game clock can run slower or stop. Everything simulated follows it: `dt` in `on_update` and `on_fixed_update`, the number of fixed steps (so physics too), timers, `wpe.time()`, animation, particles, trails and slashes. The UI keeps real time. Sound effects (the `"effects"` bus: one-shots and audio sources) slow down and drop in pitch with slow motion and pause while the speed set by `wpe.set_time_scale` is 0, but play on through hit-stops, so a hit's own sound isn't choked; the `"music"` bus keeps its speed (play a sound on it to keep it at full speed too). Slow motion, hit-stops and shakes count real seconds, so they end on time at any speed; a scene load ends them all and puts the speed back to 1.

| Function | Description |
|---|---|
| `wpe.slow_motion(scale, seconds, fade = 0)` | Runs the game at `scale` (0..100; below 1 is slower) for `seconds` of real time, easing back to normal speed over the last `fade` seconds. Replaces slow motion already running. |
| `wpe.hit_stop(seconds)` | Freezes the game for `seconds` of real time (up to 60): `dt` is 0, physics and animation hold. Lends weight to a hit (0.05..0.1 s). The longer of two hit-stops wins, and a hit-stop wins over slow motion, which carries on after it. |
| `wpe.set_time_scale(scale)` | The speed outside slow motion and hit-stops (1; 0..100), e.g. 0 for a pause that still runs the UI. |
| `wpe.get_time_scale() -> scale` | The speed now: 0 during a hit-stop, slow motion's while it runs, else the one set. |
| `wpe.real_delta() -> seconds` | This frame's real time, unscaled: for HUD animation that should keep moving during slow motion. |
| `wpe.shake(entity, {amplitude, rotation, duration, frequency, kick}?)` | Shakes an entity (it needs a transform): it moves up to `amplitude` meters (0.1) and turns up to `rotation` degrees (0) on each axis, changing direction about `frequency` times a second (20), fading out over `duration` real seconds (0.3). Shaking it again starts over, unless what's left of the running shake is still at least as strong (amplitude and rotation): then the weaker new one is ignored, so a hit's small shake can't cut a kill's big one short. Shake the camera (`wpe.get_camera()`) for impacts. `kick` (a vector, meters in the parent's space) adds a jolt: the entity is thrown that far at once and springs back with a small overshoot over the duration, so a hit can knock the camera away from it (`kick = direction * 0.3`); a kick counts as strength when a new shake meets a running one. |
| `wpe.stop_shake(entity)` | Ends its shake. |
| `wpe.is_shaking(entity) -> bool` | Whether it is shaking. |

A shake is put on just before the frame is drawn and taken off when the next one starts, so scripts (`wpe.get_position`), physics and a camera that follows the player never see it, and the entity ends exactly where it would have been. Shakes keep going through a hit-stop. In `scenes/character.scene`, the shockwave (F) hits with a short hit-stop and a camera jolt, and the Judgement Cut (Q) runs in slow motion:

```lua
wpe.hit_stop(0.07)
wpe.shake(wpe.get_camera(), { amplitude = 0.06, rotation = 0.8, duration = 0.3, frequency = 28 })
wpe.slow_motion(0.35, 1.2, 0.4) -- 35% speed for 1.2 s, the last 0.4 s easing back
```

### Smooth motion: render interpolation

The simulation runs in fixed steps (`fixed_rate` in project.json, 60 a second by default), but frames come at the display's pace: a 144 Hz monitor gets one step every two or three frames, and even at 60 Hz some frames run no step and the next two. Drawn where the steps leave it, anything moved in `on_fixed_update` (or by physics, a character controller, a navigation agent) would stutter. So the engine draws each of those things between where it was before the frame's last step and where that step put it, by how far the clock is into the next step. Motion is then as smooth as the display allows, at the cost of being shown up to one step (1/60 s) late.

- **What you see where:** from the end of the frame's fixed steps until the frame is drawn, moved entities stand at their drawn (blended) poses. So `on_update`, animation and effects see what the player sees: a camera following the hero in `on_update` (`wpe.get_world_position(hero)`) moves smoothly with it. `on_fixed_update`, physics and anything between frames always see the simulated poses.
- **Writing in `on_update`:** a position, rotation or scale a script sets in `on_update` on such an entity is kept as written (the entity simply isn't blended until its next fixed move).
- **Teleports** show at once: moves faster than 100 m/s or turns over 90 degrees in one step, a new parent, a mirrored scale, and entities passed to `wpe.skip_interpolation` in the step that moved them (a respawn near the checkpoint, a short warp).
- Turn it off for a whole project with `"simulation": {"interpolate": false}`, from a script with `wpe.set_interpolation(false)`, or for one run with `wpe_runtime --no-interpolation` (to compare).

| Function | Description |
|---|---|
| `wpe.skip_interpolation(entity)` | Its moves in the coming fixed steps show at once instead of blended: call it when teleporting it (a respawn, a door to another place). |
| `wpe.set_interpolation(on)` | Turns render interpolation on or off (the project's `interpolate`, on by default). |
| `wpe.get_interpolation() -> bool` | Whether it is on. |

```lua
function Player:respawn()
	wpe.set_position(self.entity, self.checkpoint)
	wpe.skip_interpolation(self.entity) -- at the checkpoint at once, however near it was
end
```

### Messages between scripts

| Function | Description |
|---|---|
| `wpe.get_script(entity) -> self?` | Another entity's script instance, its `self`: read its fields and call its methods directly (`wpe.get_script(e):take_damage(5)`). nil for entities that are gone, have no script, or whose script failed. |
| `wpe.send(entity, method, ...) -> ...` | Calls `method` on the entity's script with the arguments and returns what it returns. A script without the method, or a missing entity, ignores it (returns nothing). An error inside is the caller's error. |
| `wpe.broadcast(method, ...) -> count` | Calls `method` on every started script that has it; returns how many did. An error in one receiver disables that receiver only. |

### Saved data

Games keep progress, settings and high scores with these. Data is stored per user, outside the game's files: `%APPDATA%\WillPowerEngine\<project name>\` on Windows and `~/.local/share/WillPowerEngine/<project name>/` on Linux, one `<name>.json` file per save.

| Function | Description |
|---|---|
| `wpe.save_data(name, value)` | Saves a number, string, boolean, vector, or a table of those (tables nest up to 32 deep). A table is either a list (keys 1..n) or has string keys. The file is replaced whole, so a crash mid-save never leaves half a file. |
| `wpe.load_data(name) -> value?` | What was saved under the name, or nil if nothing was. A damaged file raises an error. |
| `wpe.delete_data(name) -> bool` | Removes a save; false if there was none. |
| `wpe.list_data(prefix?) -> {name}` | The names of the saves there are (those starting with `prefix`, if given), sorted. A file someone put in the save directory counts too, if its name is a save name with `.json` after it: that is how players can swap saves (a ghost lap, a level they made). |
| `wpe.open_data_folder() -> bool` | Shows the save directory in the system's file manager, so the player can take files from it or put files into it. The time it takes to open doesn't count towards the script's time budget. false when there's no window (a headless run) or it couldn't be shown. |

Names are 1 to 64 letters, digits, `_` and `-`. Functions, cyclic tables and non-finite numbers can't be saved (that raises an error). Vectors are stored as `{"$vector": [x, y, z]}`, so don't use a table with a single `"$vector"` key for anything else.

```lua
local best = wpe.load_data("best") or { score = 0 }
if score > best.score then
	wpe.save_data("best", { score = score, when = os.time() })
end
```

### Physics

Available when the host was created with a physics world (otherwise these raise errors). Units are meters, kilograms and seconds; the default density of 1 makes a 1 m cube weigh 1 kg.

| Function | Description |
|---|---|
| `wpe.add_rigidbody(entity, [{type, linear_damping, angular_damping, gravity_scale, lock_rotation, continuous, velocity}])` | Add or update a rigid body (default: dynamic). The body is created immediately from the entity's current world transform, moving at `velocity` (e.g. a projectile). `lock_rotation` keeps it upright (characters); `continuous` prevents fast bodies tunneling through other moving bodies. |
| `wpe.get_rigidbody(entity) -> {type, linear_damping, angular_damping, gravity_scale, lock_rotation, continuous}?` | The entity's rigid body settings, or nil without one (for example, to push only dynamic bodies). |
| `wpe.BODY_STATIC`, `wpe.BODY_KINEMATIC`, `wpe.BODY_DYNAMIC` | Body types. Dynamic bodies are simulated and write their pose back into the Transform. Kinematic bodies follow their Transform (moving it pushes dynamic bodies) or a velocity set with `wpe.set_velocity`. |
| `wpe.add_collider(entity, [{shape, size, radius, height, offset, density, friction, restitution, trigger, model, mesh}])` | Add or update the entity's collider (one per entity; default: a 1×1×1 box). The entity's world scale is applied when the shape is built. Without a rigid body it is static level geometry. `trigger = true` reports overlaps instead of colliding. `layer` (0..31, default 0) and `ignore_layers` (a list of layers it passes through) are its collision layers, as `wpe.set_collision_layer` sets them. |
| `wpe.set_collision_layer(entity, layer, [ignore_layers])` | Put the entity's collider on collision layer `layer` (0..31; everything starts on 0), passing through colliders on the layers listed in `ignore_layers` (none by default), from the next physics step. Two colliders touch unless either ignores the other's layer, so racing cars on layer 1 ignoring `{1}` drive through each other but not through the walls on layer 0: ghost cars, qualifying laps, a crowd that shouldn't block the player. Triggers follow the same rule; raycasts and other queries see every layer unless told to skip some (their `ignore_layers` option). Raises without a collider. |
| `wpe.get_collision_layer(entity) -> layer, ignore_layers` | The collider's layer and the list of layers it ignores (nil without a collider). |
| `wpe.COLLIDER_BOX` (`size`), `wpe.COLLIDER_SPHERE` (`radius`), `wpe.COLLIDER_CAPSULE` (`radius`, `height` along local Y) | Primitive shapes. |
| `wpe.COLLIDER_CONVEX`, `wpe.COLLIDER_MESH` (`model`, `mesh = 1`) | The convex hull or exact triangles of a prefab's mesh (`model` is a prefab name or glTF path). Without `model`, the entity's own mesh is used. Triangle meshes can't be dynamic. |
| `wpe.remove_rigidbody(entity)` / `wpe.remove_collider(entity)` | Remove the component (a collider left without a body becomes static). |
| `wpe.apply_force(entity, v)` | Apply a force (newtons) for the next step. Dynamic bodies only. |
| `wpe.apply_impulse(entity, v)` | Change the momentum immediately (velocity change = impulse / mass). Dynamic bodies only. |
| `wpe.get_velocity(entity)` / `wpe.set_velocity(entity, v)` | Linear velocity (m/s). Setting it works for dynamic and kinematic bodies. |
| `wpe.raycast(origin, direction, [max_distance = 1000], [options]) -> {entity, point, normal, distance}?` | Closest hit, or nil. Options: `{ignore = entity, triggers = false, ignore_layers = {}}`: skip an entity's collider and character capsule (such as your own), see trigger colliders too, or skip colliders on the listed collision layers (`wpe.set_collision_layer`: a ghost car's ground check passing through other ghosts). |
| `wpe.shape_cast(shape, origin, direction, [max_distance = 1000], [options]) -> hit?` | Sweeps a shape and reports the first collider it touches, like `raycast`. `distance` is how far the shape's center travelled; a shape that starts inside something hits it at distance 0. |
| `wpe.overlap(shape, center, [options]) -> {entity, ...}` | The entities whose colliders (or character capsules) overlap the shape, each once (at most 64). |
| `wpe.get_gravity()` / `wpe.set_gravity(v)` | World gravity (m/s²). |

Query shapes are tables: `{shape = wpe.COLLIDER_SPHERE, radius}`, `{shape = wpe.COLLIDER_CAPSULE, radius, height}` (standing along local Y) or `{shape = wpe.COLLIDER_BOX, size}`, with an optional `rotation` (Euler angles in radians).

Moving a dynamic body's entity with `wpe.set_position`/`wpe.set_rotation` teleports it. Changing a collider or rigid body after creation means calling `wpe.add_collider`/`wpe.add_rigidbody` again; changing the entity's scale needs the same.

#### Character controllers

A character controller is an upright capsule moved by your script rather than by forces: it slides along walls, walks up slopes and stairs, stays on the ground walking down them, stops at ceilings and pushes crates. Its kinematic body lets triggers and dynamic bodies see it. The capsule stands along world Y whatever the entity's rotation, so turning the entity to face its way is free. The entity shouldn't also have a rigid body or collider.

| Function | Description |
|---|---|
| `wpe.add_character(entity, [{radius = 0.4, height = 1.8, offset = (0, 0.9, 0), max_slope = 45, step_height = 0.3, snap_distance = 0.3}])` | Add or update the controller. `offset` is the capsule's center from the entity's origin (the default puts the origin at the feet); `max_slope` is the steepest walkable ground in degrees; `step_height` the tallest step walked up onto; `snap_distance` how far it follows the ground down slopes and steps. |
| `wpe.move_character(entity, velocity, dt) -> velocity, grounded` | Moves for `dt` seconds at `velocity` and returns what is left of it: the parts that ran into something are gone (landing zeroes the fall, a wall the speed into it, a ceiling the rise). Keep the returned velocity for the next frame. |
| `wpe.get_character(entity) -> {grounded, ground_normal, ground?, radius, height, offset, max_slope, step_height, snap_distance}` | The settings, and what the latest move found under it (`ground` is the entity it stands on). |
| `wpe.character_fits(entity, [{radius, height, offset}]) -> bool` | Whether the capsule would fit where the character stands now with this size (fields left out keep the current ones): headroom before standing up from a crouch or unrolling from a ball. Resting on the ground or against a wall still fits. Static and kinematic colliders and other characters block; triggers and dynamic bodies don't. |
| `wpe.resize_character(entity, {radius, height, offset}) -> bool` | Changes the capsule's size if it fits (shrinking inside the current capsule always works) and returns whether it did; when blocked nothing changes, so try again later. The other settings and `grounded` are kept. |
| `wpe.remove_character(entity)` | Remove the controller. |

To keep the feet where they are, keep `offset.y` at half the height. A crouch that stands up only where there is room:

```lua
local STAND = {height = 3.2, offset = vector.create(0, 1.6, 0)}
local CROUCH = {height = 1.8, offset = vector.create(0, 0.9, 0)}

if crouch_held then
	wpe.resize_character(self.entity, CROUCH)
elseif not wpe.resize_character(self.entity, STAND) then
	-- Blocked overhead: stay crouched.
end
```

Gravity is the script's to apply: add it to the velocity each frame. A velocity pointing up (a jump) leaves the ground; one pointing down on walkable ground doesn't slide it downhill. Call `move_character` from `on_fixed_update` for frame-rate-independent movement:

```lua
function Hero:on_fixed_update(dt)
	local v = vector.create(wish.x * self.speed, self.velocity.y - 18 * dt, wish.z * self.speed)
	if jump and wpe.get_character(self.entity).grounded then
		v = vector.create(v.x, 6.5, v.z)
	end
	self.velocity = wpe.move_character(self.entity, v, dt)
end
```

`scripts/hero.luau` with `scenes/character.scene` is a complete example.

### Navigation

Agents walk to places by themselves, around walls and obstacles, along paths on the scene's navigation grid (built from its static colliders; [navigation.md](navigation.md) explains it all). An agent with a character controller walks through it, with gravity; one without moves its transform along the floor. Agents move in the fixed steps, before physics.

| Function | Description |
|---|---|
| `wpe.add_nav_agent(entity, [{speed = 3.5, acceleration = 20, arrive_distance = 0.2, slow_distance = 1, turn_speed = 720, repath_interval = 0.5, avoid_others = true}])` | Make the entity an agent, or change an agent's settings (it keeps going where it was going). `turn_speed` (degrees per second, 0 for never) turns it to face the way it walks; `repath_interval` is how often a following agent plans again. |
| `wpe.remove_nav_agent(entity)` | Stop being an agent. |
| `wpe.nav_move_to(entity, point)` | Walk to a point. A point it can't reach is walked to as near as possible, then `on_nav_failed`. |
| `wpe.nav_follow(entity, target)` | Walk after another entity, again and again as it moves (`on_nav_arrived` each time it catches up). |
| `wpe.nav_stop(entity)` | Stop where it is. |
| `wpe.nav_state(entity) -> state, remaining` | `"idle"`, `"moving"`, `"arrived"` or `"unreachable"`, and the walking distance left. |
| `wpe.nav_path(entity) -> {points}` | The corners still ahead of it (empty when it isn't moving). |
| `wpe.get_nav_agent(entity) -> {speed, acceleration, arrive_distance, slow_distance, turn_speed, repath_interval, avoid_others, state, remaining, velocity, destination?, following?}` | Its settings and state. |
| `wpe.add_nav_obstacle(entity, [{size = (1, 1, 1), offset = (0, 0, 0), carve = true}])` | A box (in the entity's space, scaled with it) that paths go around, wherever it moves: a door, a cart. With `carve = false`, agents only sidestep it. |
| `wpe.remove_nav_obstacle(entity)` | Remove the obstacle. |
| `wpe.nav_find_path(from, to, [{partial = false, raw = false, radius = 1, obstacles = true}]) -> points, length, partial` | The way from one point to another as a list of corners, or nil when there is none. `partial` returns the way to the nearest reachable point instead of nil; `radius` is how far off the walkable area the points may be. |
| `wpe.nav_nearest(point, [radius = 1]) -> point?` | The nearest point a character can stand on. |
| `wpe.nav_can_walk(from, to) -> bool` | Whether a straight walk between two points is clear (no wall, drop or obstacle in between). |
| `wpe.nav_reachable(from, to) -> bool` | Whether any path connects the two points. |
| `wpe.nav_random_point([center, radius = 10]) -> point?` | A random walkable point (around `center`, and reachable from it, when given): patrols, wandering. The same sequence every run. |

```lua
local Guard = {}
Guard.properties = { a = vector.create(-5, 0, 0), b = vector.create(5, 0, 0) }

function Guard:on_start()
	wpe.add_nav_agent(self.entity, { speed = 2 })
	self.going_to_b = true
	wpe.nav_move_to(self.entity, self.b)
end

function Guard:on_nav_arrived()
	self.going_to_b = not self.going_to_b
	wpe.nav_move_to(self.entity, if self.going_to_b then self.b else self.a)
end

return Guard
```

### Audio

Available when the host was created with audio (otherwise these raise errors). Sounds are WAV, FLAC or MP3 asset paths; the host keeps each sound it has used loaded, so replaying is cheap. Positions are world space, and the listener is set by the host (usually the camera).

| Function | Description |
|---|---|
| `wpe.play_sound(path, [{volume, pitch, position, min_distance, max_distance, bus, loop, duck}]) -> voice` | Play a sound once (or looping). With `position` it is 3D: attenuated with distance (full volume within `min_distance`) and panned. `duck = true` lowers the music while it plays (sounds on `wpe.BUS_VOICE` always do). Returns a voice id, or 0 if all 64 voices are busy (the oldest one-shot is reused first). |
| `wpe.stop_sound(voice)` | Stop a voice. Ids of finished voices are ignored. |
| `wpe.set_sound_volume(voice, volume, [seconds])` | Fade a playing voice to `volume` (as in `play_sound`, 0..1000) over `seconds` (0: at once), from wherever it is now: an ambience fading in when the player dives and out when they surface. Start a voice quietly with a tiny volume (`play_sound`'s 0 means the default, 1). Ids of finished voices are ignored. |
| `wpe.set_sound_pitch(voice, pitch)` | Change a playing voice's pitch (playback rate, above 0) at once: an engine loop following the revs, call it every frame. Effects still slow down with the time scale. Ids of finished voices are ignored. |
| `wpe.add_audio_source(entity, {sound, volume, pitch, loop, spatial, min_distance, max_distance, bus, duck, play = true})` | Give the entity a sound that plays at its position (`spatial`, the default) or unpositioned. Replaces an existing source. |
| `wpe.remove_audio_source(entity)` | Remove the entity's sound source. |
| `wpe.set_audio_playing(entity, bool)` / `wpe.is_audio_playing(entity)` | Start or stop the source. A non-looping source reports false once its sound has ended. |
| `wpe.play_music(path, [fade_seconds = 0], [loop = true])` | Stream a music track, crossfading from the current one. |
| `wpe.stop_music([fade_seconds = 0])` | Fade out and stop the music. |
| `wpe.music_position() -> seconds?` | Where the current track is, in seconds from its start (a looping track starts over at 0); nil without music. A seek counts at once. |
| `wpe.music_length() -> seconds?` | The current track's length; nil without music or when the file doesn't say (some MP3s). |
| `wpe.seek_music(seconds) -> boolean` | Jumps the current track to `seconds` (past the end: to the end). False without music. |
| `wpe.set_ducking({volume, attack, release})` / `wpe.get_ducking() -> {volume, attack, release, active}` | How the music makes room for ducking sounds: its volume while ducked (0..1, 0.35), the seconds it takes to go down (0.15) and to come back after the last one ends (0.6). Fields left out keep their value; `active` tells whether it is ducked now. The project file sets the starting values. |
| `wpe.set_volume(bus, volume)` / `wpe.get_volume(bus)` | Linear volume (1 = unchanged) of `wpe.BUS_MASTER`, `wpe.BUS_EFFECTS` (sounds and sources), `wpe.BUS_MUSIC`, `wpe.BUS_VOICE` (dialogue: it ducks the music, and keeps its speed in slow motion) or `wpe.BUS_UI` (menus: keeps its speed, so its sounds play while the game is paused with `wpe.set_time_scale(0)`; sounds on the effects bus would wait for the game to run again). |
| `wpe.set_lowpass(bus, hz)` / `wpe.get_lowpass(bus)` | Muffles a bus: a low-pass filter (steep, 24 dB per octave) cuts what's above `hz`; 0 turns it off (the default). `wpe.BUS_MASTER` sets every bus. Under water try about 600 Hz; ease it each frame (with `wpe.tween_value`, or a step toward the goal in `on_update`) for a smooth change. A scene load turns it off. |

Music to the beat: `music_position` is the track's own time, so a beat at 120 BPM is `math.floor(wpe.music_position() * 2)`. A line of dialogue over the music:

```lua
wpe.play_sound("voices/guard_halt.wav", { bus = wpe.BUS_VOICE }) -- the music dips under it, then returns
```

### Input

Available when the host has input (the engine runtime always has). Players are numbered 1 to 4. In functions with an optional `player`, nil means any device. The keyboard and mouse belong to the project's `keyboard_player` (player 1 by default); each gamepad belongs to the player slot it was assigned when it connected.

Prefer **actions** to raw devices. They are named in the project file and bound to keys, mouse buttons and gamepad buttons or axes at once, so one script supports every device (see [runtime.md](runtime.md#input-actions)).

| Function | Description |
|---|---|
| `wpe.action_value(name, [player]) -> number` | The action's value in [-1, 1]: the sum of its bindings (a held key gives its `scale`, a stick its dead-zoned deflection). |
| `wpe.action_down(name, [player]) -> bool` | Whether \|value\| reaches the project's press threshold. |
| `wpe.action_pressed(name, [player])` / `wpe.action_released(name, [player])` | Whether the action went down / up during this frame. A tap shorter than a frame reports both. |
| `wpe.key_down(key)`, `wpe.key_pressed(key)`, `wpe.key_released(key)` | A physical key by name: `"a"`–`"z"`, `"0"`–`"9"`, `"f1"`–`"f12"`, `"space"`, `"return"`, `"escape"`, `"tab"`, `"backspace"`, `"up"`, `"down"`, `"left"`, `"right"`, `"lshift"`, `"rshift"`, `"lctrl"`, `"rctrl"`, `"lalt"`, `"ralt"`, `"kp_0"`–`"kp_9"`, ... (positions on a US layout). |
| `wpe.mouse_down(button)`, `wpe.mouse_pressed(button)`, `wpe.mouse_released(button)` | `"left"`, `"middle"`, `"right"`, `"x1"`, `"x2"`. |
| `wpe.mouse_position() -> x, y` | Cursor position in screen (framebuffer) pixels. |
| `wpe.mouse_delta() -> dx, dy` | Mouse movement during this frame, in screen pixels. |
| `wpe.mouse_wheel() -> number` | Vertical wheel movement during this frame (up is positive). |
| `wpe.set_mouse_captured(bool)` / `wpe.is_mouse_captured()` | Capture hides the cursor and keeps reporting `mouse_delta` at the window edge (mouse look). |
| `wpe.gamepad_count() -> number` | Connected gamepads (up to 4). |
| `wpe.gamepad_connected(player) -> bool` / `wpe.gamepad_name(player) -> string?` | Whether the player has a pad, and its product name. |
| `wpe.gamepad_down(button, [player])`, `wpe.gamepad_pressed(...)`, `wpe.gamepad_released(...)` | Buttons by position: `"south"`, `"east"`, `"west"`, `"north"` (aliases `"a"`, `"b"`, `"x"`, `"y"`: A/B/X/Y on Xbox, Cross/Circle/Square/Triangle on PlayStation), `"back"`, `"guide"`, `"start"`, `"left_stick"`, `"right_stick"`, `"left_shoulder"`, `"right_shoulder"`, `"dpad_up"`, `"dpad_down"`, `"dpad_left"`, `"dpad_right"`, `"misc1"`, `"touchpad"`, paddles. |
| `wpe.gamepad_axis(axis, [player]) -> number` | `"left_x"`, `"left_y"`, `"right_x"`, `"right_y"` (-1..1, Y positive **down**, radial dead zone applied) and `"left_trigger"`, `"right_trigger"` (0..1). With no player: the most deflected pad. |
| `wpe.set_keyboard_player(player)` / `wpe.get_keyboard_player() -> player` | Gives the keyboard and mouse to another player (the project's `keyboard_player` to start with). Split screen with one pad: the pad is player 1, so give the keyboard to player 2. Loading a scene gives it back to the project's player. |
| `wpe.rumble(low, high, seconds, [player]) -> bool` | Rumble the low- and high-frequency motors (0..1) for up to 10 s (0 stops). Returns whether any pad accepted it. |

Edges (`pressed`, `released`) belong to frames, so read them in `on_update`. A fixed step may run zero or several times per frame. To act on a press in `on_fixed_update`, remember it in `on_update` (see `scripts/player.luau`).

#### Rebinding and prompts

Players can choose their own keys and buttons, and the game can show the right one for the device in their hands. Bindings are tables in the project file's schema (see [runtime.md](runtime.md#input-actions)): `{key = "space"}`, `{pad_button = "south"}`, `{mouse_button = "left"}`, `{pad_axis = "left_x", range = "negative"}`, with an optional `scale` (−1 pushes the action the other way).

| Function | Description |
|---|---|
| `wpe.input_actions() -> {string}` | The project's action names, in the project file's order. |
| `wpe.get_bindings(action, [defaults = false]) -> {binding}` | The action's bindings now, or with `true` the project's. |
| `wpe.set_bindings(action, {binding})` | Replaces the action's bindings (at most 8; none is allowed). The change is saved for the player at once, beside their saved data, and the runtime applies it at every start. |
| `wpe.reset_bindings([action])` | Puts back the project's bindings of one action, or of all of them; saved too. |
| `wpe.listen_binding([device = "any"], [player])` | Waits for the player to press what they want: the first key, mouse button, pad button, trigger or stick direction pushed past halfway, from the next frame on (anything already held must be let go first). `device` is `"keyboard"` (keys and mouse buttons), `"gamepad"` or `"any"`. The input heard is swallowed: neither its press nor its release reaches actions, the UI or the key functions, so picking Return doesn't also click the menu. Listening again replaces the previous listen; loading a scene ends it. |
| `wpe.heard_binding() -> binding?` | What the listen heard, once (the listen is then over); nil while it is still waiting. A trigger is `{pad_axis = "right_trigger"}`, a stick direction `{pad_axis = "left_y", range = "negative"}`. |
| `wpe.stop_listening()` / `wpe.is_listening() -> boolean` | Gives up listening; whether a listen is still waiting. |
| `wpe.input_device([player]) -> "keyboard" or "gamepad", style?` | The device the player (nil: anyone) used last: key presses, the mouse and its buttons count for the keyboard; pad buttons and sticks or triggers pushed past halfway for the gamepad. Before either is used, the gamepad if one is connected. For a gamepad, its `style`: `"xbox"`, `"playstation"`, `"nintendo"` or `"generic"`. |
| `wpe.action_prompt(action, [player], [direction]) -> label?, binding?` | What to show for an action: the label of its first binding on the device the player used last (`"Space"`, `"A"`, `"Cross"`, `"L Stick"`), and that binding. `direction` 1 or −1 picks a binding that pushes the action that way (`"A"` and `"D"` for the two sides of `move_x`; a stick read whole counts for both). Nil when the action has nothing on that device. |
| `wpe.binding_label(binding, [style]) -> string` | A binding's label: keys as the player's keyboard layout prints them (`"W"`, `"Left Shift"`; labels that aren't ASCII fall back to the US one), `"Left Mouse"`, pad buttons as `style` labels them (the last-used pad's by default): `"A"`/`"Cross"`/`"B"` for south, `"RB"`/`"R1"`/`"R"`, `"RT"`/`"R2"`/`"ZR"`, `"L Stick Up"`. |

A controls screen: show each action's binding, and on a click listen for a new one.

```lua
function Controls:rebind(action: string)
	self.waiting = action
	wpe.listen_binding("keyboard")
end

function Controls:on_update(dt)
	local heard = wpe.heard_binding()
	if heard and self.waiting then
		if heard.key ~= "escape" then -- Escape cancels
			local bindings = wpe.get_bindings(self.waiting)
			-- ...replace the keyboard binding in `bindings` with `heard`...
			wpe.set_bindings(self.waiting, bindings)
		end
		self.waiting = nil
	end
end
```

Prompts that follow the device, and a hint line with every action in braces replaced:

```lua
local hint = ("{jump} jump  {restart} restart"):gsub("{(%w+)}", function(action)
	return wpe.action_prompt(action) or "?"
end)
wpe.draw_text(6, 228, hint)
```

The platformer template's pause menu (`scripts/controls.luau`) is a complete controls screen: a keyboard and a gamepad column, swapping with the action that had the key, and resetting to the defaults. Its hero (`scripts/player.luau`) draws its hints with `wpe.action_prompt`.

### Game: scenes, camera, screen

Provided by the application running the scripts (the engine runtime). Elsewhere they raise errors.

| Function | Description |
|---|---|
| `wpe.load_scene(path, {transition, duration, color, center_x, center_y}?)` | Switch to another scene after the current frame: every entity is destroyed (scripts get `on_destroy`) and the new scene's entities and environment are loaded. Raises if the file doesn't exist. With a `transition` the screen closes first (the game runs on), the scene loads when it's covered, and the new one opens: `"fade"`, `"wipe"` (left to right), `"iris"` (a circle closing on `center_x`, `center_y`, fractions of the screen, the middle by default) or `"dissolve"` (pixels turning over in a dither pattern), `duration` seconds each way (0.4, real time), `color` (`wpe.color`, black). It covers everything, the UI and 2D drawing too. Asking again while it closes only changes the scene; a scene loaded otherwise (the editor stopping play) cuts. |
| `wpe.quit()` | Exit the game after the current frame. |
| `wpe.get_scene() -> path` | The asset path of the scene file the world was loaded from (`"scenes/main.scene"`), also while the editor plays the scene it has open; `""` when it came from elsewhere (a new, unsaved scene in the editor). Handy as a key for what a level remembers, such as a lever pulled. |
| `wpe.set_camera(entity)` / `wpe.get_camera() -> entity?` | The camera the scene is rendered from and heard from. Without one, the scene file's `camera`, then the first camera found, is used. |
| `wpe.set_views(views?)` / `wpe.get_views() -> views` | Split screen: up to 4 views, each `{camera = entity, x, y, width, height}`, the part of the screen it fills in fractions from the top-left (`x`, `y` 0 and `width`, `height` 1 by default; two players side by side: `{{camera = one, width = 0.5}, {camera = two, x = 0.5, width = 0.5}}`). Each is drawn from its own camera with its own shadows and the environment zones round that camera. The color grade, heat haze and the environment's post effects come from the first view's and cover the whole screen; slashes' screen distortions are off; the UI, 2D drawing, `world_to_screen` and the listener stay whole-screen and `get_camera`'s. A view whose camera is gone is skipped. `nil` or `{}`: one camera again; loading a scene does that too. `get_views` returns them with each one's rectangle in pixels too (`pixel_x`, `pixel_y`, `pixel_width`, `pixel_height`), for drawing each player's HUD in their half; `{}` without split screen. Raises for more than 4, a view without a camera, or one that has no size or doesn't fit on the screen. |
| `wpe.set_fov(camera, degrees)` / `wpe.get_fov(camera) -> degrees` | A camera's vertical field of view (the scene file's `fov`, 1..170; orthographic cameras ignore it). Narrowing it for an instant and easing back (`wpe.tween_value`) is a zoom punch for big hits. Raises for an entity without a camera. |
| `wpe.screen_size() -> width, height` | The framebuffer (canvas) size in pixels. |
| `wpe.world_to_screen(position) -> x, y, in_front` | Where a world point shows on screen, in pixels from the top-left, through the current camera (as it is now, even after a script moved it this frame). `in_front` is false for points behind the camera. |

#### Display

For an options screen: fullscreen, scaling, window size and vsync. Each change is applied at once and saved for the player in `wpe.display.json`, and the next run opens as they left it ([runtime.md](runtime.md#display-options)). Alt+Enter switches fullscreen too, and `get_display` follows it.

| Function | Description |
|---|---|
| `wpe.get_display() -> {fullscreen, scaling, scale, vsync, max_scale, window}` | The settings in effect. `scaling` is `"integer"`, `"fit"` or `"stretch"`. `scale` is the window's size in framebuffer multiples while windowed. `max_scale` is the largest scale that fits the desktop (for a list of sizes). `window` is false where there is no game window to apply them to (the editor's play mode, headless runs). |
| `wpe.set_display({fullscreen, scaling, scale, vsync})` | Changes the settings given (the others keep their values). `scale` is a whole number from 1 to 16. Raises on bad values before anything changes. |

```lua
-- An options row: Enter switches fullscreen.
function Fullscreen:on_click()
	local d = wpe.get_display()
	wpe.set_display({ fullscreen = not d.fullscreen })
end
```

### Multiplayer

Hosting, joining and talking to other players (the whole picture is in [networking.md](networking.md#scripting-multiplayer-games)). Players are numbered from 0, the host, as in scene files. Provided by the engine runtime; elsewhere they raise errors.

| Function | Description |
|---|---|
| `wpe.net_host({name, hidden}?) -> ok` | Host a game on the project's port, as player 0 named `name` ("Host"); `hidden` keeps it out of LAN discovery. Ends any game this side was in. The current scene is shared: every scene the host loads, the players load too. False (logged) when the port can't be opened. |
| `wpe.net_join(address, {name}?) -> ok` | Join the game at `address` (`"192.168.1.20"`, `"name.example.com:47811"`; the project's port when none), as `name` ("Player"). Joining takes a moment: `on_net_joined` follows, or `on_net_ended` with the reason. False for a malformed address. |
| `wpe.net_leave()` | Leave (or, hosting, close) the game. The others see this player leave. |
| `wpe.net_status() -> status, reason?` | `"offline"`, `"connecting"`, `"hosting"`, `"joined"` or `"ended"`, with the reason after an end: `"game full"`, `"different game or build"`, `"no answer"`, `"timed out"`, `"closed"` (the host left), `"kicked"`... |
| `wpe.net_is_host() -> bool` | Whether this side hosts. |
| `wpe.net_player() -> id?` | This side's player id (0 when hosting), or nil when not in a game. |
| `wpe.net_players() -> {{id, name, ping}, ...}` | Everyone in the game, this side included. `ping` is the round trip in milliseconds as the host measures it (0 for yourself). |
| `wpe.net_send(to, name, value?, reliable?) -> sent` | Sends a message `name` (1..31 bytes) with a value (nil, booleans, numbers, strings, vectors and tables of them, nested at most 16 deep) to a player id, `"host"` or `"all"` (everyone else). `reliable` (default true) messages always arrive, in order; unreliable ones may be lost, the newest wins (positions, aim). Players' messages travel through the host. False when not in a game, the player isn't there, or the encoded value is over 64 KB; raises for values that can't be sent (functions, entities as userdata, cycles). |
| `wpe.net_is_local(entity) -> bool` | Whether this side simulates the entity: true for everything not networked and outside a game, and for networked entities this player owns. Scripts of networked entities check it before driving them (reading the controls, setting velocities). |
| `wpe.net_owner(entity) -> id?` | The owner of a networked entity (scene key `net`), or nil for one that isn't. |
| `wpe.net_set_owner(entity, player)` | Host: gives a networked entity to a player in the game, who simulates it from then on (raises for a non-networked entity, on a player, or for a player who isn't there). |
| `wpe.net_kick(player) -> kicked` | Host: removes a player, whose game ends with `"kicked"`. |
| `wpe.net_set_accepting(on) -> set` | Host: whether new players may join (they may until this says otherwise): turn it off when a race starts and on again in the lobby. Players already in the game stay; one refused gets `"not accepting players"`, and the LAN list shows the game with `accepting` false. False when not hosting. |
| `wpe.net_find_games() -> {{address, name, host, players, max_players, accepting}, ...}` | Games of this project hosted on the local network. The first call starts looking; the list fills within a second and keeps itself up to date while you call it each frame. Pass `address` to `wpe.net_join`. |
| `wpe.net_stop_finding()` | Stops looking for LAN games. |

Callbacks of every script (all optional). They run each frame right after `on_update`, so the scripts of a scene that has just loaded (a player following the host) have started and hear them too:

```lua
function Game:on_net_joined(player)               -- this side is in the game (the host: right after hosting)
function Game:on_player_joined(player, name)      -- someone joined (a joiner hears of everyone already there)
function Game:on_player_left(player, name, reason)
function Game:on_net_ended(reason)                -- this player's game is over
function Game:on_net_message(from, name, value)   -- a message from player `from`
```

### Post-processing

The scene's post effects (its file's `postfx` list, see [scenes.md](scenes.md)) can be changed while the game runs, and new ones added for a moment: flash a shockwave on a hit, blur the screen on a dash, refocus the depth of field on the player. Changes last until the scene is loaded again. An effect is a table `{effect = "shockwave", enabled = true, ...}` with its parameters by their scene-file names; missing ones keep their values (or the defaults, when adding), and values are clamped to each parameter's range.

Keep the id `wpe.add_postfx` returns to drive an effect later: it stays the effect's handle while others are added and removed around it, whereas positions shift. Ids are numbers over 1000, so they can't be mistaken for positions, and they are never reused: an effect's id stops working once it is removed or the scene is loaded again (using it raises), so a stale handle can't change another effect. The scene file's own effects have ids too (`id` in `wpe.get_postfx()`).

| Function | Description |
|---|---|
| `wpe.get_postfx() -> {{effect, id, enabled, ...}, ...}` | The scene's effects, in the order they apply, each with its `id`. |
| `wpe.set_postfx(which, {...})` | Changes an effect's `enabled` and parameters. `which` is the effect's id, its 1-based position in the list, or an effect name (the first effect of that kind). |
| `wpe.add_postfx({effect = name, ...}) -> id` | Appends an effect (at most `wpe.MAX_POSTFX`, 8, in all; raises when full) and returns its id. |
| `wpe.remove_postfx(which)` | Removes an effect (by id, position or name); later ones move up a place, keeping their ids. |
| `wpe.postfx_room() -> count` | How many more effects fit: check it before adding something that may go without (a photo-finish look over effects the scene already has). |
| `wpe.set_texture_filter(name)` | Filters every material texture one way: `"material"` (as each model says), `"nearest"`, `"bilinear"` or `"three_point"` (Nintendo 64 style); the scene file's `texture_filter`. Like the effects, it lasts until the scene is loaded again. |
| `wpe.get_texture_filter() -> name` | The current texture filter. |
| `wpe.set_vertex_snap(pixels)` | PlayStation-style vertex snapping: every vertex of the scene's meshes and billboards lands on a grid of `pixels` screen pixels, so geometry wobbles as it or the camera moves. 0 turns it off (the default), 1 is the PS1's whole pixels, more exaggerates it (up to 64). The scene file's `vertex_snap`; lasts until the scene is loaded again. |
| `wpe.get_vertex_snap() -> pixels` | The current vertex snapping (0 = off). |
| `wpe.set_affine_textures(on)` | PlayStation-style affine texture mapping: mesh textures are spread across each triangle in screen space instead of with perspective, so they bend and swim on large triangles seen at an angle. Subdivision (the scene's `subdivision`) splits near triangles and so reduces it; set its `levels` to 0 for the full effect. The scene file's `affine_textures`; lasts until the scene is loaded again. |
| `wpe.set_fog({mode, color, start, end, density})` / `wpe.get_fog() -> table` | The scene's fog (the scene file's `fog`): fields given change, others keep their values. `mode` is `"none"`, `"linear"` (from `start` to `end` meters) or `"exponential"` (`density`); `color` is a vector of 0..1 channels. `end` is a Luau keyword, so write `["end"] = 40` or `fog["end"]`. Lasts until the scene is loaded again. |
| `wpe.set_ambient(color)` / `wpe.get_ambient() -> vector` | The scene's ambient light (a vector of 0..1 channels). |
| `wpe.set_sky({zenith, horizon, ground, curve, sun_size, sun_color, sun_glow, clouds})` / `wpe.get_sky() -> table` | The sky's colors, sun disc and clouds (the scene file's `sky`; `get_sky` also reports its `mode`). `clouds` is a table of the scene file's cloud fields (`coverage`, `height`, `scale`, `softness`, `opacity`, `speed`, `fade`, `color`, `shade`); fields left out keep their values, so `wpe.set_sky({clouds = {coverage = 0.9}})` gathers a storm (tween it with `wpe.tween_value`). The mode and panorama image stay as the scene set them; a `"color"` sky shows the scene's `clear_color`, so use a gradient for skies that change. |
| `wpe.set_wind({direction, strength, gust_speed, gust_size, flutter})` / `wpe.get_wind() -> table` | The scene's wind, which sways meshes with a `wind` amount: `direction` is a vector (its X and Z; Y is ignored). Its gusts carry on where they were, so a storm can rise smoothly. |
| `wpe.set_height_fog({density, height, falloff, color})` / `wpe.get_height_fog() -> table` | The scene's height fog, mist lying low (the scene file's `height_fog`): `density` per meter below `height` (0 turns it off), thinning by a factor e every `falloff` meters above it. Fields given change, others keep their values; lasts until the scene is loaded again. |
| `wpe.set_color_grade(lut?, [strength = 1])` / `wpe.get_color_grade() -> lut?, strength` | The scene's color grade (the scene file's `grade`): a LUT image's asset path (nil: none) mixed in by `strength` (0..1). Tween the strength for a flashback or a curse coming over the player. |
| `wpe.get_affine_textures() -> on` | Whether affine texture mapping is on. |
| `wpe.capture_screen([slot = 1]) -> path` | Keeps this frame, as the scene renders it (before post effects, the UI and 2D drawing), in a slot 1..8, and returns its image asset path (`"capture/1"`). Use it as any image (billboards, sprites) or break it with a `shatter` effect (`capture = 1`). Capturing a slot again replaces its picture. |

For water the player can dive into, add an `underwater` effect and move its line with the camera: each frame, put the water's surface on screen with `wpe.world_to_screen` (a point at the surface's height, in the plane the game is played in) and set `surface_y` to its y divided by the screen's height (and `left`/`right`/`bottom` from the water's ends and floor, if it doesn't fill the view). With the surface above the screen everything is under water; below it, nothing is.

For a menu over the game, `acrylic` frosts the scene behind it (blurred, tinted, a fine grain): add it once and raise its `strength` from 0 to 1 as the menu opens (with `wpe.real_delta()`, since a paused game's tweens stand still). Your 2D drawing and the UI come after the post effects, so the menu itself stays sharp.

A `black_hole` (`center_x`, `center_y`, `radius`, `reach`, `pull_pixels`, `swirl`, `darkness`, a ring: [scenes.md](scenes.md)) bends the image in around a point and swirls it, with a black event horizon and a glowing ring at its edge: grow its `radius` and `pull_pixels` to open one, shrink them to close it.

`bloom` ([scenes.md](scenes.md)) makes glowing things bleed light: give a katana's trail, stained glass or a furnace seam `glow` (`wpe.set_glow`, or emissive materials, which glow anyway) and add `wpe.add_postfx({effect = "bloom", radius_pixels = 2})`; raise `intensity` for a moment's flare. Keep `threshold` at 1 so only what glows blooms (bright hair and pale stone keep their detail); lower it to let every bright pixel bloom too. Every effect takes `skip_layers` too, a mask of post layers (`wpe.set_post_layer`) it leaves alone: `wpe.add_postfx({effect = "heat_haze", skip_layers = 2})` shimmers everything but what is on layer 1.

`lens_flare` ([scenes.md](scenes.md)) needs nothing from scripts: it follows the scene's sun by itself; fade its `strength` for a cutscene, or set `follow_sun` to 0 and move `center_x`, `center_y` for another bright light. `sun_rays` ([scenes.md](scenes.md): beams fanning out from `center_x`, `center_y`, their `strength`, color, `length`, `beams`, `angle`, `shimmer`, `glow`, `occlusion`) is for a sunrise, a holy light or a divine strike: put its point where the light comes from (`wpe.world_to_screen`, divided by the screen's size; it may lie off the screen), raise `strength` over a moment and turn `angle` slowly so the beams sweep. With `occlusion` (and `occlusion_distance` a bit beyond the player), the player stands as a silhouette casting shafts.

`speed_lines` ([scenes.md](scenes.md)) draws anime streaks rushing out from `center_x`, `center_y` round the screen's edges: add it once with `strength = 0` and raise the strength with the speed, in a slipstream or for the length of a dash (`speed` may change at any time, the lines never jump). Aim the center where the motion goes (`wpe.world_to_screen`, divided by the screen's size), put the hero on a post layer in `skip_layers` to keep them in front of the lines, and in split screen add one per view, kept to it with `top` and `bottom`.

`glitch` breaks the picture up like a bad video signal: strips slide, blocks jump, colors come apart. For a hard hit, add it at full strength and let it die down: `local fx = wpe.add_postfx({effect = "glitch", calm = 0})`, then `wpe.tween_value(1, 0, 0.35, function(v) wpe.set_postfx(fx, {strength = v}) end)` and `wpe.remove_postfx(fx)` when done. For a corrupted machine nearby, keep it on at `strength` 0.3 with `calm` 0.7, so it only twitches now and then. It runs on game time: a hit-stop freezes one broken picture.

Two effects are made for scripts to animate: `shockwave` (a ring warping the image outward from `center_x`, `center_y` (fractions of the screen), at `radius` (fractions of its height), `width` thick, pushing `strength_pixels`) and `radial_blur` (smearing toward `center_x`, `center_y` by `strength`, 0..1). A hit that ripples out from the player:

```lua
function Hero:on_start()
	wpe.add_postfx({ effect = "shockwave", enabled = false })
end

function Hero:hit_wave(t) -- t from 0 to 1 over a few tenths of a second
	local x, y = wpe.world_to_screen(wpe.get_world_position(self.entity))
	local width, height = wpe.screen_size()
	wpe.set_postfx("shockwave", { enabled = t < 1, center_x = x / width, center_y = y / height,
		radius = 0.05 + 0.5 * t, strength_pixels = 8 * (1 - t) })
end
```

A `length` (a fraction of the screen height, 0 by default) stretches the center into a straight line through `center_x`, `center_y`, turned `angle` radians clockwise from pointing right: the wave then spreads out from both sides of the line, rounded at its ends. That's the shock of a cut, such as the moment a blade clicks back into its sheath after an Iai strike and the cuts it left burst. Each cut is its own effect (up to 8 effects in all), driven by its id:

```lua
-- cuts: {{x, y, angle, length}, ...} in screen fractions and radians; t from 0 to 1 over about 0.3 s.
function Hero:start_cut_waves(cuts)
	self.waves = {}
	for _, cut in cuts do
		table.insert(self.waves, wpe.add_postfx({ effect = "shockwave", center_x = cut[1], center_y = cut[2],
			angle = cut[3], length = cut[4], radius = 0, width = 0.04, strength_pixels = 0 }))
	end
end

function Hero:cut_waves(t)
	local ease = 1 - (1 - t) ^ 3 -- fast out, slowing down
	for _, wave in self.waves do -- (ids: removing one leaves the others' as they are)
		if t >= 1 then
			wpe.remove_postfx(wave)
		else
			wpe.set_postfx(wave, { radius = 0.15 * ease, strength_pixels = 10 * (1 - t) })
		end
	end
end
```

**Judgement Cut.** `cracks` draws straight cuts across the screen that cross near a point, like broken glass: near each cut the image is pulled across it and streaked along it, with a tinted rim on one side (a `core` color adds a line along the cut, white for cuts of light); raising its `count` over time draws them in one by one. `shatter` breaks the screen along the same lines (same `count`, `seed`, `center_x`, `center_y`, `spread`) and lets the pieces fly and fall as its `time` runs, showing a captured frame. `scripts/lib/judgement_cut.luau` runs the whole move: `local cut = JudgementCut.start(x, y, {lines = 10, ending = "shatter"})`, then `cut:update(dt)` each frame until it returns false. Its endings are `"shatter"`, `"fade"` and `"stay"` (until `cut:stop()`), and it takes colors, timings and a dimming of the scene. The hero in `scenes/character.scene` uses it on Q (or the right shoulder button).

`scripts/hero.luau` in `scenes/character.scene` does this on the fire button, with a radial blur. For a flashback, fade in `grayscale` by raising its `strength` from 0 to 1 (a tint such as `tint_g = 0.9, tint_b = 0.7` makes it sepia), perhaps with a `vignette`. Effects run in C over every pixel; scripts choose and drive them, but can't run their own per-pixel code (Luau would be far too slow for that).

### 2D drawing

Drawn on top of the 3D scene after post-processing (HUDs, menus), in call order, during the frame in which it is called. Coordinates are screen pixels with the origin at the top left. Colors are numbers `0xAARRGGBB`, conveniently built with `wpe.color`.

| Function | Description |
|---|---|
| `wpe.color(r, g, b, [a = 1]) -> color` | Pack components in 0..1. |
| `wpe.draw_rect(x, y, width, height, [color = white])` | A filled rectangle (alpha-blended). |
| `wpe.draw_text(x, y, text, [color = white], [scale = 1], [font])` | Bitmap text in the project's font, or in `font`, the asset path of another font's glyph sheet (`"fonts/big.png"`: loaded once, kept while the game runs) (`"\n"` starts a line). A colored font keeps its colors under the default white. |
| `wpe.text_size(text, [scale = 1], [font]) -> width, height` | The size `draw_text` would cover (in `font`, as there). |
| `wpe.draw_image(x, y, image, [color = white], [scale = 1])` | An image (asset path, `"textures/logo.png"`: loaded once, kept while the game runs) with its top-left corner at (x, y), `scale` times its pixel size, nearest-sampled and alpha-blended; `color` tints it (its alpha fades it). Drawn in order with the rects and text, so streaks drawn before a logo go behind it. |
| `wpe.image_size(image, [scale = 1]) -> width, height` | The size `draw_image` would cover. |

### Billboards

3D sprites ([scenes.md](scenes.md#billboards)). A billboard table has the scene-file fields: `image` (asset path), `size` and `pivot` (vectors, x and y used), `rotation` (radians), `color` (`wpe.color`), `columns`, `rows`, `frame_count`, `frame` (**1-based** here, like animations), `fps`, `loop`, `mode` and `blend` (the scene-file names as strings), `lit`, `visible`, `depth_bias`.

| Function | Description |
|---|---|
| `wpe.set_billboard(entity, table)` | Changes the fields given (others keep their values), adding a billboard if the entity has none. A new `image` is loaded and replaces the old one. |
| `wpe.get_billboard(entity) -> table?` | Every field (`image` is nil for a plain quad), or nil without a billboard. |
| `wpe.remove_billboard(entity)` | Removes it (a no-op without one). |

### Particles

Particle emitters ([scenes.md](scenes.md#particles)). A settings table uses the scene-file names: `playing`, `loop`, `world_space`, `random_rotation`, `outward`, `rate`, `duration`, `drag`, `flutter`, `flutter_rate`, `attraction`, `attractor_radius`, `spread` (**radians** here), `burst`, `max_particles`, `wind`, `land`, `land_y`, `land_local`, `bounce`, `friction`, `size_vary`, `random_frame`, the pairs `lifetime`, `speed`, `spin` (radians per second), `tumble` (flips per second) and `size` as `{a, b}`, the vectors `direction`, `gravity` and `attractor`, the colors `color_start`, `color_end` (`wpe.color`), the `shape` (a name: `"point"`, `"sphere"`, `"sphere_edge"`, `"hemisphere"`, `"box"`, `"disk"`, `"disk_edge"`, `"line"`, `"curve"`), `shape_size` (a vector) and `curve` (four vectors, like a slash's `points`: `wpe.set_particles(e, {shape = "curve", curve = wpe.get_slash(e).points})` spawns along the slash's arc). The image, sheet, blending and lighting are set in the scene or the editor.

| Function | Description |
|---|---|
| `wpe.set_particles(entity, table)` | Changes the fields given, adding an emitter (with the defaults) if the entity has none. Live particles stay. |
| `wpe.get_particles(entity) -> table?` | The settings above plus `count` (live particles), or nil. |
| `wpe.emit_particles(entity, count) -> number` | Emits now, playing or not; returns how many fit under `max_particles`. |
| `wpe.play_particles(entity)` | Starts over: no particles, a new cycle with its burst, playing. |
| `wpe.stop_particles(entity, [clear = false])` | Stops emitting; `clear` also removes the live particles. |
| `wpe.particle_count(entity) -> number` | Live particles. |
| `wpe.remove_particles(entity)` | Removes the emitter. |

### Trails

Weapon trails ([scenes.md](scenes.md): `trail`): a ribbon between two entities, `base` and `tip`, through the places they passed in the last `lifetime` seconds, smoothed into curves, fading from `color_start` to `color_end`. Put the two entities on what moves, such as points on a blade under the hand bone that carries it (for a skinned weapon, its own node doesn't move), and turn `emitting` on for a swing.

| Function | Description |
|---|---|
| `wpe.set_trail(entity, table)` | Changes the fields given, adding a trail (with the defaults) if the entity has none: `base`, `tip` (entities), `emitting`, `visible`, `lifetime`, `width_end`, `smoothing`, `color_start`, `color_end` (`wpe.color`), `blend` (`"additive"`, `"alpha"`, `"cutout"`). Recorded places stay. |
| `wpe.get_trail(entity) -> table?` | The settings above plus `samples` (places recorded), or nil. |
| `wpe.clear_trail(entity)` | Forgets the recorded places, so a new swing doesn't join the last. |
| `wpe.remove_trail(entity)` | Removes the trail. |

`scripts/sword_trail.luau` in `scenes/sword.scene` adds the two points to Beowulf's katana and records each slash.

### Marks

Marks on the ground ([scenes.md](scenes.md): `marks`): skid marks, tracks in snow or mud, a trail of footprints' worth of path. While `emitting`, the entity lays a sample every `spacing` meters it moves, and a flat strip `width` wide runs through them, across the way it went and facing the entity's up (+Y). A mark stays `lifetime` seconds, then fades out over `fade`; past `capacity` samples the oldest go first. Put the entity where the mark should lie, such as a child of a car's body at each rear tire's contact patch (not the wheel itself, which spins), and drive `emitting` and `strength` from the game: on while the tire slides, stronger the harder it slides. Pausing `emitting`, or a jump of over 10 m (a respawn), starts a new stroke.

| Function | Description |
|---|---|
| `wpe.set_marks(entity, table)` | Changes the fields given, adding marks (with the defaults) if the entity has none: `emitting`, `visible`, `strength` (0..1, for marks laid from now on), `width`, `color` (`wpe.color`, its alpha the marks' darkest), `lifetime`, `fade` (seconds), `spacing`, `lift` (meters), `capacity` (samples, 1..16384; changing it drops the laid marks), `blend` (`"alpha"`, `"additive"`, `"cutout"`). Laid marks stay. |
| `wpe.get_marks(entity) -> table?` | The settings above plus `samples` (laid now), or nil. |
| `wpe.clear_marks(entity)` | Removes every mark the entity laid. |
| `wpe.remove_marks(entity)` | Removes the marks component (and its marks). |

### Lightning

A lightning arc ([scenes.md](scenes.md): `lightning`) is a jagged bolt from the entity to a `target` entity (or to `tip`, a point in the entity's own space), with forks splitting off it, a new shape every `flicker` seconds: a white-hot core inside a soft glow, facing the camera, additive and glowing for a `bloom` effect. `voltage` (0..1) makes it more jagged, brighter and its glow wider. Tesla coils: an arc between two brass terminals (and `spread` on a second, target-less arc so sparks reach out at random around the tip). Chain lightning: one arc per jump, each given a `duration` and struck (`wpe.strike_lightning`) as the chain reaches its target. Sparking machines: short arcs with a high voltage and a small spread. A point light at the arc's middle, flickered from a script, lights up its surroundings.

| Function | Description |
|---|---|
| `wpe.set_lightning(entity, table)` | Changes the fields given, adding an arc (with the defaults) if the entity has none: `target` (an entity; `false` goes back to `tip`), `tip` (vector, entity space; default 2 m up), `thickness` (meters across the core, 0.04), `branches` (forks, 0..16, 3), `voltage` (0..1, 0.5), `flicker` (seconds per shape, 0.05; 0 keeps one shape until struck), `spread` (meters the end wanders, a new place every shape, 0), `detail` (1..7: 2^detail pieces along the bolt, 5), `color` (the glow, `wpe.color`, its alpha how strong), `core_color`, `seed` (0..16777215: arcs with the same seed and settings replay the same shapes), `duration` (seconds a strike shows it, 0: until hidden), `blend` (`"additive"`, `"alpha"`, `"cutout"`), `visible`. Glow and post layer: `wpe.set_glow`, `wpe.set_post_layer`. |
| `wpe.get_lightning(entity) -> table?` | The settings above plus `shape` (the current shape's number), `remaining` (seconds a strike still shows it), `glow`, `post_layer`, and `start_point`/`end_point` (where it runs in the world now, before the spread), or nil. |
| `wpe.strike_lightning(entity)` | A new shape now, shown (for `duration` seconds, if set, then hidden again). |
| `wpe.remove_lightning(entity)` | Removes the arc. |

### Flames

A flame ([scenes.md](scenes.md): `flame`) burns up from an entity in three flat bands of color, licking and throwing off loose pieces: torches, braziers, a burning enemy, soul fire from a ghost's collar. It remembers where its entity was: what burns at the tip left it `height / speed` seconds ago, so it streams back from a run, whips round in a turn, flattens in a jump and stretches in a fall by itself. Hang it on a bone or a child entity that moves with the body. It faces the camera, so straight from above it shows little. It lights nothing by itself: put a point light in it, as `prefabs/soul_fire.prefab` does.

```lua
function Ghost:on_start()
	self.fire = wpe.instantiate("prefabs/soul_fire.prefab")
	wpe.set_parent(self.fire, self.neck, false)
end

function Ghost:die() -- It burns down and goes out. (The embers and the light: stop_particles, set_light.)
	wpe.tween_value(1, 0, { duration = 1.2 }, function(v)
		wpe.set_flame(self.fire, { strength = v })
	end)
end
```

| Function | Description |
|---|---|
| `wpe.set_flame(entity, table)` | Changes the fields given, adding a flame (with the defaults) if the entity has none: `height` (meters, 1), `width` (0.5), `strength` (0..1, 1; 0 is out), `speed` (m/s it rises, 2.5), `trail` (0..2, 0.5: how much movement leaves it behind), `wind` (1), `turbulence` (0..1, 0.6), `tongues` (1..16, 3), `soft` (0..1, 0.15), `core_color`, `color`, `edge_color` (`wpe.color`, from the inside out), `seed` (0..16777215), `blend` (`"alpha"`, `"additive"`, `"cutout"`), `visible`, `glow` (0..1, 1). It burns on from where it is. |
| `wpe.get_flame(entity) -> table?` | The settings above plus `post_layer`, or nil. |
| `wpe.remove_flame(entity)` | Removes the flame at once. |

### Ropes

A rope ([scenes.md](scenes.md): `rope`) hangs from the entity's origin and swings: a chain of points under gravity and the scene's wind that keeps its length, so it sways, whips when its anchor moves and settles again. Tie its other end to a `target` entity and it hangs slack between the two (a rope bridge's sides, cables between poles, bunting); leave it free and it can `carry` an entity on its end, which it places there each frame and turns with its +Y up the rope (a lantern on a chain, a hanging sign, a bucket on a well rope; hang the model below the carried entity's origin in a child, and give the end an `end_weight` so it pulls the rope straight like a real weight). A `collider` sphere pushes it away, so a lock of hair or a pony tail tied to a head falls over the shoulders instead of through them. It is drawn as a ribbon facing the camera, lit round like a tube, `width` wide narrowing to `width_end` of it at its end, in `color` times its `image` (tiled every `tile` meters along it: a chain's links, a braid). Hair: a few short ropes, `width_end` 0.2, `gravity` lower and `damping` higher. Vines and seaweed: `gravity` low or negative (it floats up) and a lot of `wind`. A rope is simulated in steps of 1/120 s (at most 8 a frame) on game time, so it slows with slow motion and stops with a pause; a far jump of its entity lays it out straight again rather than dragging it there.

| Function | Description |
|---|---|
| `wpe.set_rope(entity, table)` | Changes the fields given, adding a rope (with the defaults) if the entity has none: `target` (an entity the other end is tied to; `false` unties it), `carry` (an entity hung on the free end; `false`: none), `end_weight` (1..1000: how many times as heavy the free end is as each piece, 1), `length` (meters, 2), `segments` (1..32, 12), `width` (meters, 0.04), `width_end` (0..1, 1), `color` (`wpe.color`, a rope's brown), `image` (an image asset path, `false`: none), `tile` (meters along it per repeat of the image; 0, the default, stretches it once along the rope), `gravity` (m/s^2 down, 9.81; -100..100), `wind` (how much the scene's wind pushes it, 1; 0 not at all), `damping` (0..1, how much of its swing it loses each second, 0.3), `stiffness` (0..1: 1 keeps its length firmly, lower stretches and bounces, 1), `collider` (an entity whose origin pushes it away; `false`: none), `collider_radius` (meters, 0.5), `blend` (`"cutout"`, the default, `"alpha"`, `"additive"`), `lit` (true), `visible`. A new image replaces the rope, which hangs itself out again; other changes keep its swing. Glow and post layer: `wpe.set_glow`, `wpe.set_post_layer`. |
| `wpe.get_rope(entity) -> table?` | The settings above plus `glow`, `post_layer`, `points` (world positions from the entity to the end, empty before its first frame) and `end_point`; `nil` without a rope. |
| `wpe.reset_rope(entity)` | Lays the rope out straight again (down, or to its target) on its next frame, dropping its swing: after a teleport or a respawn. |
| `wpe.remove_rope(entity)` | Removes the rope (what it carried stays where it was). |

### Cloth

A cloth ([scenes.md](scenes.md): `cloth`) is a sheet `width` by `height` meters pinned to the entity, moving under gravity and the scene's wind: a grid of points kept at their spacing, with bending links as firm as its `stiffness`. At rest it hangs in the entity's X-Y plane. `pin` says where it is held: `"top"` (its whole top edge, spread across the entity's X either side of its origin: a banner, a curtain, a cape on a character's back bone), `"top_corners"` (just its two top corners, so the top sags between them: a sheet on a washing line, a torn sail) or `"left"` (its left edge, running from the origin down -Y, with the sheet along +X: a flag on a pole). Pinned points follow the entity every frame, turning with it, so a cape on a bone swings as the character runs and turns. The wind pushes it by how squarely it meets it (edge-on it only drags), so a flag ripples and streams out while a banner across the wind billows. A `collider` sphere keeps it off a body (a cape off its wearer's back). It is drawn on both sides, lit, in `color` times its `image`, stretched over the sheet with the image's top-left at the sheet's top-left corner (as seen from the entity's +Z side). It steps in 1/120 s steps on game time like ropes, and a far jump of its entity lays it out flat again.

| Function | Description |
|---|---|
| `wpe.set_cloth(entity, table)` | Changes the fields given, adding a cloth (with the defaults) if the entity has none: `width`, `height` (meters, 1 and 1.4), `columns`, `rows` (points along each side, 2..16, 10 and 12), `pin` (`"top"`, `"top_corners"`, `"left"`), `color` (`wpe.color`, off-white), `image` (an image asset path, `false`: none), `gravity` (m/s^2 down, 9.81), `wind` (how much the scene's wind pushes it, 1), `damping` (0..1, 0.4), `stiffness` (0..1: how firmly it resists bending, 0.3; 0 silk, 1 canvas), `collider` (an entity whose origin keeps it off; `false`: none), `collider_radius` (meters, 0.5), `blend` (`"cutout"`, the default, `"alpha"`, `"additive"`), `lit` (true), `visible`. A new image, grid or pin lays it out again; other changes keep its motion. Glow and post layer: `wpe.set_glow`, `wpe.set_post_layer`. |
| `wpe.get_cloth(entity) -> table?` | The settings above plus `glow`, `post_layer` and `points` (world positions row by row from the top-left, empty before its first frame); `nil` without a cloth. |
| `wpe.reset_cloth(entity)` | Lays the cloth out flat at rest again on its next frame: after a teleport or a respawn. |
| `wpe.remove_cloth(entity)` | Removes the cloth. |

### Spring bones

A spring bone ([scenes.md](scenes.md): `spring_bone`) makes an entity, usually a bone of a skinned model (found with `wpe.children` by its name), swing around the pose it has each frame, as if its `tip` were a weight on a spring: when the character runs, turns, jumps or lands, coat tails, a cape made of bones, hair, ears or a tail trail behind, overshoot and settle back into what the animation says, and the wind ruffles them. The animation stays the target, so a keyed pose (a sword stance) still shows as keyed; the spring only adds the follow-through on top. Only the bone's rotation changes, and never more than `max_angle` from its pose, which keeps a flap out of the legs. A bone left unanimated swings around the last pose it was given. Each bone swings on its own: in a chain of spring bones the children follow their parent a frame late. It steps on game time in 1/120 s steps like ropes, and a far jump of the entity starts it again from its pose.

`tip` is where the swinging end is in the bone's own space: glTF bones (Blender's, Blockbench's) point along +Y, so a flap 0.4 m long is `vector.create(0, 0.4, 0)`; only its direction matters for how it hangs, but a longer one swings more slowly. Coat tails: `stiffness` 0.2..0.3, `damping` 0.3..0.4, `drag` 1. Hair: stiffer and better damped. A dog's ears: `stiffness` 0.5, `damping` 0.2 for a bouncy flop.

| Function | Description |
|---|---|
| `wpe.set_spring_bone(entity, table)` | Changes the fields given, adding a spring (with the defaults) if the entity has none: `tip` (vector in the entity's space, `(0, 0.5, 0)`), `stiffness` (0..1: how quickly it springs back to its pose, 0.4; 0 floppy, 1 nearly rigid), `damping` (0..1: 0 wobbles on and on, 1 settles without overshooting, 0.3), `drag` (how much moving through the air pushes the tip back, 0.5), `gravity` (m/s^2 pulling the tip down past its pose, 0: the pose already hangs), `wind` (how much the scene's wind pushes it, 0.5), `max_angle` (radians from its pose, 0..pi, 70 degrees). Its swing goes on. The entity needs a transform. |
| `wpe.get_spring_bone(entity) -> table?` | The settings above plus, once it has swung, `tip_point` (the tip's world position) and `swing` (radians it is turned from its pose now); `nil` without a spring. |
| `wpe.reset_spring_bone(entity)` | Drops its swing: it starts from its pose on its next frame (after a teleport or a respawn). |
| `wpe.remove_spring_bone(entity)` | Removes the spring and puts the bone back in its pose. |

### Afterimages

Afterimages ([scenes.md](scenes.md): `afterimages`) leave fading, tinted copies of a model behind it: a dash, a double jump, a finisher's lunge, a drifting car. Put them on the model's top entity: a copy shows every visible mesh under it (the body, a hat, the sword in its hand) in the exact pose it had, stays where it was left and fades out by itself. Copies are pictures, not entities: nothing to pose, tween or destroy.

```lua
function Player:start_dash()
	wpe.set_afterimages(self.model, { emitting = true, color = wpe.color(0.4, 0.85, 1, 0.65), offset = vector.create(0, 0, -0.25) })
end
function Player:end_dash()
	wpe.set_afterimages(self.model, { emitting = false }) -- Those left fade out.
end
```

Images run on game time, so a hit-stop holds them. They show the shape and texture, unlit: cuts, dissolves, coats, holograms, wind and waves are not copied. They go at once when their entity is destroyed or the component removed.

| Function | Description |
|---|---|
| `wpe.set_afterimages(entity, table)` | Changes the fields given, adding afterimages (with the defaults) if the entity has none: `emitting` (true; turned on, the first is left at once), `interval` (seconds between images, 0.05; at most one a frame), `spacing` (meters it must move between them, 0.1; 0 leaves them on the spot too: a flip in place), `lifetime` (seconds to fade out, 0.3), `color` (the tint: its alpha is how much it covers the texture, cyan at 0.65), `transparency` (0..1: how see-through they start, 0.35), `offset` (a world-space shift, `(0, 0, 0)`: a little away from the camera keeps them behind the model), `max_images` (1..32, 16: past it the oldest goes), `visible`, `glow` (0..1, 0: shine for a `bloom` effect). Images already left stay. |
| `wpe.get_afterimages(entity) -> table?` | The settings above plus `images` (left now), or `nil`. |
| `wpe.leave_afterimage(entity)` | Leaves one image this frame, emitting or not (a teleport: set `emitting = false`, call it, then move next frame). |
| `wpe.clear_afterimages(entity)` | Removes every image left. |
| `wpe.remove_afterimages(entity)` | Removes the component and its images. |

### Slashes

A slash ([scenes.md](scenes.md): `slash`) is a cubic Bezier curve along which a glowing ribbon sweeps when played: thin at both ends, full in the middle, facing the camera. Use it for sword waves, magic cuts and claw marks; move its entity while it plays to make it fly. A `head` entity (a child of the slash's entity) is moved to the sweep's head, so a particle emitter there leaves sparks along the curve. Its `distortion` warps the screen around the visible piece (a heat-haze wake with a color fringe); whole-screen effects come from post effects (`radial_blur`, `shockwave`, `grayscale` with a tint) driven alongside.

| Function | Description |
|---|---|
| `wpe.set_slash(entity, table)` | Changes the fields given, adding a slash if the entity has none: `points` (four vectors), `width`, `length`, `duration`, `segments`, `color_head`, `color_tail` (`wpe.color`), `blend`, `head` (entity), `even`, `visible`, `distortion` (pixels), `distortion_width` (pixels), `distortion_tint` (`wpe.color`, its alpha the amount). |
| `wpe.play_slash(entity)` | Plays it from the start. |
| `wpe.get_slash(entity) -> table?` | The settings above plus `playing` and `time`, or nil. |
| `wpe.remove_slash(entity)` | Removes the slash. |

A `length` above 1 (up to 16) keeps the whole curve showing for most of the duration (drawn in over the first 1/(1 + length) of it, let go over the last), for a crescent that flies whole: play it with the flight's duration and move its entity.

In `scenes/sword.scene`, Q (or the right shoulder button) sends a wave: a standing crescent slash flying off to the right with sparks, a radial blur and a blue tint. E (or the left shoulder button) casts a curve spell: a slash used as a faint line (thin, see-through, `length = 1` so the whole curve shows) from his hand over to the ground, with red blobs left along it by an emitter on its head, which travels the curve at an even speed (`scripts/sword_trail.luau`). Both slashes distort the screen around them.

### Animated textures and water

Every mesh can scroll its textures (`uv_scroll` in [scenes.md](scenes.md), in texture repeats per second), and a `water` component makes a mesh a retro water surface that bobs and shimmers. The UV functions apply to the entity's mesh and every mesh below it, so they work on instantiated models; they raise when there is none.

| Function | Description |
|---|---|
| `wpe.set_uv_scroll(entity, u, v)` | How fast the textures move. |
| `wpe.get_uv_scroll(entity) -> u, v` | The first mesh's (the entity's own, else the first below it), or nil without meshes. |
| `wpe.set_uv_offset(entity, u, v)` | Moves the textures to an offset (kept in [0, 2), the same picture for repeating textures). With a zero scroll, step it yourself: flipbook frames laid out side by side, a lava flow that pulses. |
| `wpe.get_uv_offset(entity) -> u, v` | The first mesh's current offset, or nil. |
| `wpe.set_water(entity, table)` | Changes the fields given, adding water (with the defaults) if the entity has none: `amplitude`, `wavelength`, `speed`, `shimmer`. The waves go on from where they are. |
| `wpe.get_water(entity) -> table?` | The settings plus `time` (seconds into the wave cycle), or nil. |
| `wpe.remove_water(entity)` | Removes the water: the mesh lies flat again. |
| `wpe.set_blob_shadow(entity, table)` | Changes the fields given, adding a blob shadow (with the defaults) if the entity has none: `radius`, `opacity`, `reach`, `softness`, `shrink`, `offset` (a vector). See [scenes.md](scenes.md#entities) (`blob_shadow`). Fade one out with `opacity` (a dying enemy's). |
| `wpe.get_blob_shadow(entity) -> table?` | The settings, or nil. |
| `wpe.remove_blob_shadow(entity)` | Removes the blob shadow. |

`scenes/water.scene` is a shallow lagoon to wade through: `meshes/water.glb` with waves and a slow scroll. Calm the water as a storm passes:

```lua
wpe.set_water(lagoon, { amplitude = 0.3 * storm + 0.05, speed = 1 + 2 * storm })
```

### Bulges in the ground

A `bulge` ([scenes.md](scenes.md#entities)) pushes up the ground around its entity and travels as the entity moves: a hammer's shockwave running along the floor, something burrowing under it, a crater's dent. It moves the vertices themselves, so the floor needs two things: `"bend": 1` on its `mesh`, and enough vertices (a `.prim` box or plane with `segments`, one every quarter of the bulge's `width` or closer). Floors lying edge to edge should have the same segments along the shared edge, or a crack can open between them. Only the picture bends: colliders, and so everything standing there, stay where they are.

```lua
-- A shockwave running right for 1.2 s, rising out of the ground and sinking back.
local wave = wpe.spawn("wave", vector.create(x, floor_y, 0))
wpe.set_bulge(wave, { height = 0, width = 2.2, length = 12, lean = 0.5 })
wpe.tween_value(0, 1, { duration = 1.2, on_done = function() wpe.destroy(wave) end }, function(t)
	wpe.set_position(wave, vector.create(x + 10 * t, floor_y, 0))
	wpe.set_bulge(wave, { height = 0.9 * math.sin(math.pi * t) })
end)
```

For a slam, use a `"ring"` and grow its `radius` while the `height` falls. A wave running left is turned round (a yaw of 180 degrees), or has a negative `lean`.

| Function | Description |
|---|---|
| `wpe.set_bulge(entity, table)` | Changes the fields given, adding a bulge (with the defaults) if the entity has none: `shape` (`"ridge"` or `"ring"`), `height`, `width`, `length`, `radius`, `depth`, `lean`, `rough`, `visible`. |
| `wpe.get_bulge(entity) -> table?` | The settings, or nil. |
| `wpe.remove_bulge(entity)` | Removes the bulge: the ground lies flat again. |
| `wpe.get_bulge_lift(point) -> number` | How many meters the bulges lift the ground at a point on it (negative in a dent; 0 where there are none), to raise a prop or a dust puff with it. For a mesh with a `bend` of 1. |
| `wpe.set_bend(entity, amount)` | How much bulges move every mesh in the entity's subtree: 0 not at all (the default) .. 1. |

### Environment zones

Zones (`env_zone` in scene files, see [scenes.md](scenes.md#environment-zones)) blend their look over the scene's around the camera (or the entity set with `wpe.set_env_zone_focus`). They are placed in the editor; scripts read and fade them.

| Function | Description |
|---|---|
| `wpe.get_env_zone(entity) -> table?` | The zone's `strength`, `blend`, `priority` and `weight`: how much it showed in the last frame (0..1, its strength included), or nil without a zone. Use the weight for things zones don't do themselves, such as an area's ambient sound. |
| `wpe.set_env_zone(entity, {strength, blend, priority})` | Changes the fields given. `strength` (0..1) fades the whole zone: a room whose torches go out, a curse spreading. |
| `wpe.set_env_zone_focus(entity?)` / `wpe.get_env_zone_focus() -> entity?` | Zones blend by this entity's position instead of the camera's (nil: the camera again; also when the entity is gone). In a side-scroller the camera watches from meters away, so set it to the player once in `on_start`. Loading a scene goes back to the camera. |

```lua
-- The forge hums louder the deeper the player walks in.
function Forge:update(dt)
    local zone = wpe.get_env_zone(self.entity)
    wpe.set_sound_volume(self.hum, zone and zone.weight or 0)
end
```

### UI

The scene's UI elements (`ui`, `sprite`, `text`, `button`, `toggle`, `slider` and `text_input` components, see [scenes.md](scenes.md#ui)) are retained: change them and they stay changed. Functions raise when the entity lacks the component they need.

| Function | Description |
|---|---|
| `wpe.get_text(entity) -> string` / `wpe.set_text(entity, text)` | A text's string. |
| `wpe.set_text_color(entity, color)` / `wpe.set_sprite_color(entity, color)` | A text's or sprite's color (`wpe.color`). |
| `wpe.set_text_style(entity, {shadow_color, shadow_offset, outline_color, outline_width})` | A text's drop shadow and outline (fields left out keep their values). The colors are `wpe.color`s, and alpha 0 turns the effect off. `shadow_offset` is a `vector.create(x, y, 0)` in font pixels (times the text's scale, -64..64). `outline_width` is 0..4 font pixels. Example: `wpe.set_text_style(label, {outline_color = wpe.color(0, 0, 0), shadow_color = wpe.color(0, 0, 0), shadow_offset = vector.create(1, 1, 0)})`. |
| `wpe.get_text_style(entity)` | The text's style as the table `set_text_style` takes. |
| `wpe.set_ui_visible(entity, visible)` / `wpe.is_ui_visible(entity) -> boolean` | Hides or shows an element and everything under it. |
| `wpe.get_ui_offsets(entity) -> min_x, min_y, max_x, max_y` / `wpe.set_ui_offsets(entity, min_x, min_y, max_x, max_y)` | The corner offsets in pixels (moving or resizing an element; anchors stay). |
| `wpe.ui_fit_image(entity, [scale = 1])` | Sizes a sprite element to its image (or its `source` region) times `scale`, centered where it is, its anchors met in one point and its corners on whole pixels (the editor's Image size button; [scenes.md](scenes.md#ui)). Raises without a sprite image. |
| `wpe.ui_rect(entity) -> x, y, width, height` | Where the element is on screen, from the last layout (this frame's, which runs before scripts; changes made since show next frame). |
| `wpe.set_interactable(entity, interactable)` | Enables or disables a button. |
| `wpe.ui_focus(entity or nil) -> boolean` / `wpe.ui_focused() -> entity?` | Moves the focus to an interactable button that is visible with all its parents (false if it can't take it), or clears it. A menu just shown with `wpe.set_ui_visible` can take it in the same frame: show the options panel, then focus its first entry. |
| `wpe.ui_value(entity, [value]) -> value` | A toggle's state (boolean), a slider's value (number, clamped to its range and snapped to its step) or a text field's text (string, printable ASCII, cut at its `max_length`). Setting it from a script doesn't call `on_change`. |
| `wpe.ui_edit(entity or nil) -> boolean` / `wpe.ui_editing() -> entity?` | Starts editing a text field (focusing it; false if it can't take the focus), or stops editing with nil; which field is being edited. |

Toggles and sliders report the player's changes to their entity's script as `on_change(value)`, before `on_click`; a toggle's value is a boolean, a slider's a number.

Text fields (`text_input`) edit when clicked or when the player presses the submit action (Return, the pad's A) on a focused one. While a field edits, keys type into it instead of driving actions (a game reading `wpe.action_down("jump")` sees nothing from the keyboard; gamepads and the mouse still work). The keys are the usual ones: arrows, Home/End, Shift to select, Ctrl to move by words, Ctrl+A/C/X/V, Backspace/Delete. Every change calls `on_change(text)`; Return ends editing and calls `on_submit(text)`; Escape puts back the text from before editing; Tab, Up and Down, or a click elsewhere, leave the field. Fonts are bitmap fonts with ASCII glyphs, so fields take printable ASCII only (other characters are dropped).

```lua
local Name = {}
function Name:on_submit(text: string)
	wpe.save_data("player_name", text)
end
return Name
```

`scripts/volume_slider.luau` and `scripts/sound_toggle.luau` (on the title screen) set the music volume and mute the sound, and remember the settings with saved data.

### Profiling

Where does a frame go? `wpe_runtime --profile` (or `wpe.show_profiler(true)`) shows a panel in the top-right corner: the engine's stages (input, physics, scripts, render, ...) and below them the costliest scripts and sections, as bars of their averages over the last half second with a tick at the recent peak. Stages include the scripts they call, so a slow `on_update` shows in "scripts (update)" and under its file's name. Each script's time is its own: when it calls another script (`wpe.send`, `wpe.broadcast`), that time is the other's. The editor's Performance panel shows the same numbers.

| Function | Description |
|---|---|
| `wpe.profile_begin(name)` / `wpe.profile_end()` | Times a section of your own (1 to 47 characters) until `profile_end`; sections nest (up to 16 deep) and show in orange. A section still open when its callback returns ends there. Both cost next to nothing while the profiler is off; `profile_end` with nothing open does nothing. |
| `wpe.show_profiler(shown)` | Shows or hides the panel (showing turns profiling on). |
| `wpe.get_profile() -> {{name, kind, ms, average, peak, calls}}` | The profiler's numbers after the last frame (empty while it is off): `kind` is `"system"`, `"script"` (by asset path) or `"section"`; times in milliseconds (`ms` the last frame, `average` over about half a second, `peak` the slowest frame of the last second or two). For an in-game debug screen. |

```lua
function Crowd:on_update(dt)
	wpe.profile_begin("crowd steering")
	for _, member in self.members do
		self:steer(member, dt)
	end
	wpe.profile_end()
end
```

`assets/scripts/api_tour.luau` exercises every function above, as part of the master test scene that the scene test runs for 60 simulated seconds. `wpe.load_scene` and `wpe.quit` end a scene, so the engine tests cover those two instead.

## Hosting from C

Games normally run inside the engine runtime (`engine/engine.h`, see [runtime.md](runtime.md)), which creates every subsystem, loads scenes and drives the loop. Hosting the script module directly is for tools and tests:

```c
// Assets come through a VFS (directories and/or .pak archives) and a shared asset manager.
wpe_vfs_mount_directory(vfs, "assets");                     // or wpe_vfs_mount_pak(vfs, "game.pak")
wpe_asset_manager_create(&(WPE_AssetManagerDesc){.vfs = vfs}, &assets);
wpe_graphics_register_components(ecs, assets);

WPE_Physics* physics;                                       // optional
wpe_physics_create(&(WPE_PhysicsDesc){.ecs = ecs, .assets = assets, .gravity = {{0, -9.81f, 0}}}, &physics);
WPE_Audio* audio;                                           // optional
wpe_audio_create(&(WPE_AudioDesc){.ecs = ecs, .assets = assets}, &audio);
wpe_audio_set_listener(audio, camera);
WPE_ScriptHost* host;
wpe_script_host_create(&(WPE_ScriptHostDesc){.ecs = ecs, .assets = assets, .physics = physics, .audio = audio,
                                             .input = input,            // optional: input API
                                             .draw2d = draw2d, .font = font, // optional: 2D drawing
                                             .ui = ui,                  // optional: UI focus (ui/ui.h)
                                             .app = &app},              // optional: load_scene, quit, camera
                       &host);
wpe_script_host_register_prefab(host, "box", box_handle);  // optional named prefabs (asset handles)
wpe_script_attach(host, entity, "scripts/spinner.luau");

// Per frame (see samples/script_demo):
uint32_t steps = wpe_fixed_step_advance(&clock, frame_dt);
for (uint32_t i = 0; i < steps; ++i) {
    wpe_script_host_fixed_update(host, clock.step);
    wpe_physics_step(physics, clock.step);
    wpe_script_host_dispatch_physics(host);                 // collision and trigger callbacks
}
wpe_script_host_update(host, frame_dt);
// ... animation, wpe_scene_update_transforms(ecs) ...
wpe_audio_update(audio);                                    // after transforms: listener and 3D sounds
wpe_script_host_reload_changed(host);                       // e.g. a few times per second while editing

wpe_script_host_destroy(host);                              // then audio, physics, the world, the assets
wpe_audio_destroy(audio);
wpe_physics_destroy(physics);
wpe_ecs_destroy(ecs);
wpe_asset_manager_destroy(assets);
```
