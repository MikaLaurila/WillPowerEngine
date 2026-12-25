# Scene files

A scene is a JSON document (`.scene`) holding entities, their components and the scene's environment (render settings, post-processing, gravity, music). Scenes are assets: they live in the game's files and are loaded by asset path (`scenes/level1.scene`). The format is written for people and tools alike, including AI agents:

- assets are referenced by **path**;
- angles are in **degrees**;
- entities refer to each other by **file-local ids**;
- everything optional has a default.

Loading is **strict**. Unknown keys, wrong types, out-of-range values, dangling references and cycles are errors. The log names the file and line (`scene 'scenes/a.scene', line 12: collider: unknown key "sise"`). A failed load creates nothing.

```json
{
  "format": "wpe.scene",
  "version": 1,
  "environment": {
    "ambient": [0.2, 0.21, 0.25],
    "fog": {"mode": "linear", "color": [0.36, 0.45, 0.58], "start": 22, "end": 55},
    "postfx": [{"effect": "vignette", "strength": 0.35}],
    "music": {"path": "music/ambient.wav", "fade": 2}
  },
  "camera": 1,
  "entities": [
    {"id": 1, "name": "camera", "transform": {"position": [0, 4, 8], "euler": [-20, 0, 0]}, "camera": {"fov": 65}},
    {"id": 2, "name": "sun", "transform": {"euler": [-52, 35, 0]},
     "light": {"type": "directional", "intensity": 0.85, "cast_shadows": true}},
    {"id": 3, "name": "ground", "mesh": {"model": "meshes/ground.prim"},
     "collider": {"shape": "box", "size": [60, 1, 60], "offset": [0, -0.5, 0]}},
    {"id": 4, "name": "crate", "transform": {"position": [0, 3, 0]}, "mesh": {"model": "meshes/crate.prim"},
     "rigidbody": {"type": "dynamic"}, "collider": {"shape": "box"}},
    {"id": 5, "name": "helmet", "parent": 4, "transform": {"position": [0, 1, 0]},
     "instance": {"model": "meshes/damaged_helmet.glb"},
     "script": {"path": "scripts/spinner.luau", "properties": {"speed": 0.8}}}
  ]
}
```

`assets/scenes/title.scene` (the demo's 2D title menu), `assets/scenes/demo.scene` (the playable demo) and `assets/scenes/test_full.scene` (the master test scene, which uses every component) are complete examples.

## Document

| Key | Description |
|---|---|
| `format` | Always `"wpe.scene"`. Required. |
| `version` | Format version, currently `1`. Required. Files from a newer engine are rejected. |
| `environment` | Scene-wide settings (below). Optional. |
| `camera` | Id of the entity rendered from (it must have a camera). Optional: without it, the first camera found is used. Scripts can change it with `wpe.set_camera`. |
| `entities` | Array of entities (below). |

## Entities

| Key | Description |
|---|---|
| `id` | A whole number from 1 to 2147483647, unique in the file. Required. Other entities refer to this one by it. Ids only matter within the file: loading creates new entities. |
| `name` | Display name (also what `wpe.find` searches). |
| `parent` | Id of the parent entity. Children are attached in file order, which is their order among siblings. Without a parent the entity is a root. |
| `transform` | `position` `[x, y, z]`; the rotation as `rotation` `[x, y, z, w]` (a quaternion, written by tools) or `euler` `[x, y, z]` (degrees, applied X, then Y, then Z; handy by hand); `scale` `[x, y, z]`. All optional (identity). Relative to the parent. |
| `instance` | Authoring shorthand that places a whole model under this entity: `model` (asset path), `animation` (index to attach, optional), `play` (start playing). Creates the model's node entities, meshes, skins and animator. Saving writes those created entities out explicitly. |
| `mesh` | `model` (asset path, or null), `mesh` (index in the model, default 0), `skin` and `joints` (skinned meshes: the skin index and one entity id or null per joint), `visible` (default true), `unlit` (false: the material's own colors without lighting, so the mesh stands out; the sun's shadow still darkens it toward the ambient light unless `receive_shadows` is off), `cast_shadows` (true), `receive_shadows` (true), `double_sided` (false: both faces drawn and lit even when the material is single-sided, which also hides gaps in low-poly models), `uv_scroll` (`[u, v]`, default `[0, 0]`: texture repeats per second every texture of the mesh moves by, for flowing water, lava or conveyor belts; scripts can also set the offset itself, see [scripting.md](scripting.md#animated-textures-and-water)), `texture_offset` (`[u, v]`, default `[0, 0]`: a fixed shift of every texture of the mesh, in texture repeats, so 0.5 moves a texture tiled every 2 m by 1 m. Use it to line up world-tiled `.prim` textures (whose pattern stays put in the world when the piece moves) across neighbouring pieces), `wind` (0: how much the scene's `wind` sways it; 1 moves the top of its model the wind's full `strength`, by height within the whole model (from its lowest to its highest point, as exported) and squared, so the bottom stays put and it bends: grass 1, leaves or a flag less. Every mesh of one model measures against the same height, so a tree's trunk and leaves, exported as separate meshes, sway together when they have the same `wind`; give the leaves more and they move further than the trunk beside them. The anchored end is the lowest point, so hair or vines that hang down move the wrong way round. Skinned meshes ignore it), `bend` (0..1, default 0: how much `bulge`s move it, for floors; it needs vertices to bend, such as a `.prim` box with `segments`; `wpe.set_bend`), `reflection` (0..1, default 0: how much it mirrors the environment, the environment's `reflection` below: the sky's bright parts and the sun's glint shine on it and slide over it as it turns, the way PlayStation-era racing games made car paint shine; car paint 0.4..0.7, chrome 1. Lit materials only: unlit and normal-mapped ones ignore it), `snow` (0..1, default 0: how much snow settles on it: faces turned up take a slightly blue white in place of their vertex colors, the steeper ones less and walls none, with the light, shadows and fog still on them; scripts set it with `wpe.set_snow`), `depth_bias` (0..16 pixels, default 0: a slope-scaled depth bias, so a thin layer lying on another surface, like snow or puddles on a road or a decal, wins against it instead of flickering, even with vertex snapping; 1..2 is usually enough; `wpe.set_depth_bias`), `glow` (0..1, default 0: the whole mesh shines for a `bloom` effect; emissive light glows anyway; `wpe.set_glow`) and `post_layer` (0..7, default 0: effects with this layer in their `skip_layers` leave its pixels alone; `wpe.set_post_layer`); `glow` and `post_layer` are written only when set, and billboards, particles, trails, marks, slashes, lightning, ropes and cloth take them too; `dissolve` (0..1, default 0: a noise pattern eats the mesh away, its shadow too, with a glowing edge along the cut; 1 is gone; tween it with `wpe.set_dissolve` for deaths and spawns), `dissolve_edge` (0..1, 0.08: the edge's width, as a share of the pattern), `dissolve_color` (RGBA, `[1, 0.55, 0.15, 1]`: the edge, unlit; its alpha is how much it glows for `bloom`, 0 a bare cut) and `dissolve_scale` (0.001..1000, 0.25: meters a cell of the pattern, in the mesh's entity's space, or that of the entity a script dissolved), each written only when set; `coat` (0..1, default 0: a second surface grows over the mesh in a noise pattern, stone, ice, rust or char, 1 covering it all; the shape and the shadow stay; tween it with `wpe.set_coat`: a statue coming to life, a freeze, a burnt body), `coat_color` (RGBA, `[0.56, 0.55, 0.52, 1]`, stone grey: the coat, lit like a matte surface; its alpha is how fully it hides the surface under it), `coat_mottle` (0..1, 0.35: how much a finer noise varies its color, for a stone or ice look), `coat_shine` (0..1, 0: glossy highlights, for ice), `coat_edge` (0..1, 0.06: the width of the edge along its front, as a share of the pattern), `coat_edge_color` (RGBA, `[0.16, 0.15, 0.14, 0]`: the edge; alpha 0 is a lit dark crack, above 0 it is unlit and glows that much for `bloom`, a burning or frosty line), `coat_scale` (0.001..1000, 0.25: meters a cell of the pattern, in the mesh's entity's space, or that of the entity a script coated), `coat_spread` (0..10000 meters, default 0: the coat appears everywhere at once; above 0 it grows from `coat_from` and reaches that far from it when complete), `coat_from` (`[x, y, z]`, `[0, 0, 0]`: the point it grows from, in that space, in meters, scale left out) and `coat_inward` (false; true grows it from far away toward `coat_from`, so taking a coat from 1 back to 0 cracks it off from that point outward), `hologram` (0..1, default 0: the mesh turns into a see-through projection, 1 all the way; it casts and takes no shadow above 0), `hologram_color` (RGBA, `[0.3, 0.75, 1, 0.5]`; the alpha is how much it glows for `bloom`), `hologram_lines` (0..64, 3: pixels a scanline, under 1 none), `hologram_flicker` (0..1, 0.15), `hologram_glitch` (0..100, 0.15: meters its slices jump sideways now and then; per vertex, so big faces bend rather than cut), each written only when set. A mesh without a `transform` sits at the origin. |
| `camera` | `fov` (vertical, degrees, default 60), `near` (0.1), `far` (500), `orthographic` (false), `ortho_height` (visible height of orthographic cameras, 10). Cameras look down their local −Z axis. |
| `light` | `type` (`"directional"`, `"point"`, `"spot"`), `color` `[r, g, b]`, `intensity`, `range`, `inner_cone` and `outer_cone` (spot half-angles in degrees), `cast_shadows` (the main directional light). Lights shine along local −Z. |
| `billboard` | A 3D sprite: a textured quad at the entity (see [Billboards](#billboards)). `image` (asset path, or null for a plain quad), `size` `[width, height]` (world units, default `[1, 1]`, times the entity's scale), `pivot` `[x, y]` (the point at the entity: `[0.5, 0.5]` centered, `[0.5, 0]` standing on it), `rotation` (degrees, in the quad's plane), `color` `[r, g, b, a]`, `source` `[x, y, width, height]` (a region of the image in texels), `columns`, `rows`, `frame_count` (0 = the whole grid), `frame` (from 0), `fps` (0 = still), `loop` (default true), `mode` (`"fixed"`, `"axis_aligned"`, `"axis_aligned_y"`, `"screen_aligned"`, the default), `blend` (`"cutout"`, the default, `"alpha"`, `"additive"`), `lit` (default false), `visible`, `depth_bias` (0..16 pixels, default 0: a quad lying on a surface, such as a pool of light on a road, wins depth ties against it and against layers on it with a smaller bias; written only when set). |
| `particles` | A particle emitter (see [Particles](#particles)). |
| `trail` | A weapon trail: a ribbon between two entities, `base` and `tip` (ids, e.g. points on a blade), through where they were lately. `emitting` (true) records their places each frame; `lifetime` (0.2) seconds each place lasts; `color_start` and `color_end` (RGBA 0..1) at the newest and oldest end; `width_end` (0.3): at the oldest end the ribbon narrows toward the tip to this share; `smoothing` (4, 1..8) curve segments between places; `blend` (`"additive"`, `"alpha"`, `"cutout"`); `visible`. Recorded places aren't saved. |
| `marks` | Marks the entity leaves on the ground where it goes: skid marks, tracks in snow. Put the entity where the mark should lie (a tire's contact patch); the strip lies across the way it went, facing the entity's up (+Y). `emitting` (true) lays them; `strength` (1, 0..1) is the alpha share of marks laid from now on (0 lays none); `width` (0.25) meters; `color` (RGBA 0..1, `[0.05, 0.05, 0.05, 0.6]`); `lifetime` (20) seconds a mark stays whole, then `fade` (10) seconds to fade away; `spacing` (0.5) meters between samples; `lift` (0.03) meters above the entity, along its up (against flickering into the ground); `capacity` (512, up to 16384) samples kept, the oldest going first; `blend` (`"alpha"`, `"additive"`, `"cutout"`); `visible`. A pause in emitting, or a jump of over 10 m (a teleport), starts a new stroke. Laid marks aren't saved. |
| `rope` | A rope, chain or lock of hair hanging from the entity's origin and swinging under gravity and the scene's `wind` ([scripting.md](scripting.md#ropes)): `target` (an entity id the other end is tied to, or null: it hangs free), `carry` (an entity id placed on the free end and turned with its +Y up the rope, or null), `end_weight` (1..1000, 1: how many times as heavy the free end is as each piece; a lantern 10), `length` (2 m), `segments` (1..32, 12), `width` (0.04 m), `width_end` (0..1, 1: the share of the width at the end), `color` (RGBA, `[0.42, 0.3, 0.18, 1]`), `image` (an image path, or none: plain color), `tile` (0: meters per repeat of the image along it; 0 stretches it once), `gravity` (9.81 m/s^2 down, -100..100), `wind` (1: how much the wind pushes it), `damping` (0..1, 0.3: the share of its swing lost each second), `stiffness` (0..1, 1), `collider` (an entity id whose origin pushes it away, or null) with `collider_radius` (0.5 m, written with it), `blend` (`"cutout"`, the default, `"alpha"`, `"additive"`), `lit` (true), `visible`, `glow` and `post_layer`. Its swing isn't saved: it starts laid out straight. |
| `cloth` | A sheet of cloth pinned to the entity, moving under gravity and the scene's `wind` ([scripting.md](scripting.md#cloth)): `width` (1 m), `height` (1.4 m), `columns` and `rows` (points along each side, 2..16, 10 and 12), `pin` (`"top"`, the default: its whole top edge, across X either side of the origin, hanging down -Y; `"top_corners"`: its two top corners; `"left"`: its left edge from the origin down, the sheet along +X, a flag on a pole), `color` (RGBA, `[0.9, 0.88, 0.82, 1]`), `image` (an image path, stretched over it), `gravity` (9.81), `wind` (1), `damping` (0..1, 0.4), `stiffness` (0..1, 0.3: how firmly it resists bending), `collider` (an entity id whose origin keeps it off, or null) with `collider_radius` (0.5 m, written with it), `blend` (`"cutout"`, the default, `"alpha"`, `"additive"`), `lit` (true), `visible`, `glow` and `post_layer`. Its motion isn't saved: it starts flat at rest. |
| `spring_bone` | The entity swings around its pose each frame (its animation's) like a weight on a spring: coat tails, hair, ears, tails, a clapper ([scripting.md](scripting.md#spring-bones)): `tip` (`[x, y, z]` in its own space, `[0, 0.5, 0]`: bones point along +Y), `stiffness` (0..1, 0.4), `damping` (0..1, 0.3: 1 settles without overshooting), `drag` (0.5), `gravity` (0), `wind` (0.5), `max_angle` (degrees from its pose, 0..180, 70). Mostly set by scripts on a model's bones, which scene files don't list; a plain child entity (a hanging sign, a clapper) can have it in the scene. |
| `afterimages` | Fading, tinted copies of everything drawn under the entity, left behind as it moves ([scripting.md](scripting.md#afterimages)): `emitting` (default true), `interval` (seconds between them, 0.05), `spacing` (meters it must move between them, 0.1), `lifetime` (seconds to fade out, 0.3), `color` (RGBA, the alpha how much it covers the texture, `[0.4, 0.85, 1, 0.65]`), `transparency` (0..1, how see-through they start, 0.35), `offset` (`[x, y, z]`, a world-space shift), `max_images` (1..32, 16), `visible` and `glow`. The images aren't saved. |
| `lightning` | A lightning arc: a jagged bolt from the entity's origin to `target` (an entity id, or null: to `tip`, `[x, y, z]` in the entity's space, default `[0, 2, 0]`), with forks, a new random shape every `flicker` seconds (0.05; 0: one shape). `thickness` (0.04 m across its white-hot core; the soft glow around it is 2.5..6 times wider by voltage), `branches` (3, 0..16: forks, thinner and dimmer, narrowing to their tips; some fork off forks), `voltage` (0.5, 0..1: more jagged, brighter, a wider glow), `spread` (0 m: the end wanders that far around where it is, a new place every shape; sparks reaching out at random), `detail` (5, 1..7: 2^detail pieces along the bolt), `color` (the glow, RGBA, `[0.45, 0.65, 1, 0.45]`), `core_color` (`[1, 1, 1, 1]`), `seed` (0, up to 16777215: shapes come from it, the entity and the shape's number), `duration` (0: seconds `wpe.strike_lightning` shows it before it hides; 0 until hidden), `blend` (`"additive"`, the default, `"alpha"`, `"cutout"`), `visible`, `glow` (1, always written: it lights up a `bloom` effect) and `post_layer`. Its shapes aren't saved. |
| `flame` | A stylized flame burning up from the entity's origin (always toward the sky, however the entity is turned), leaning back from its movement ([scripting.md](scripting.md#flames)): `height` (1 m) and `width` (0.5 m), both times the entity's scale; `strength` (0..1, 1: how high it burns, 0 is out), `speed` (2.5 m/s it rises: faster licks quicker and trails less), `trail` (0..2, 0.5: how much it is left behind by movement; 0 stays upright), `wind` (1: how much the scene's `wind` bends it), `turbulence` (0..1, 0.6: how wildly it licks; 0 is a smooth drop), `tongues` (1..16, 3: how many fit across it; more for wide fires), `soft` (0..1, 0.15: how much its three bands of color blend; 0 is flat as in a cartoon), `core_color`, `color`, `edge_color` (RGBA, from the inside out: `[1, 0.95, 0.65, 1]`, `[1, 0.55, 0.12, 1]`, `[0.75, 0.16, 0.05, 0.9]`), `seed` (0, up to 16777215), `blend` (`"alpha"`, the default, `"additive"`, `"cutout"`), `visible`, `glow` (1) and `post_layer`. `prefabs/soul_fire.prefab` and `prefabs/flame.prefab` in the sample project add embers and a light. |
| `slash` | A slash sweeping along a cubic Bezier curve: `points` (four `[x, y, z]` in the entity's space: start, two handles, end), `width` (0.25, widest in the middle of the visible piece; the ends are thin), `length` (0.5, the visible piece's share of the curve; up to 16: above 1 the whole curve shows from 1/(1 + length) of the duration until length/(1 + length), so a flying crescent drawn in quickly stays whole while it flies and lets go at the end), `duration` (0.3 s for the sweep: the head runs from start to end and the tail follows), `color_head`, `color_tail` (RGBA 0..1), `blend` (`"additive"`), `segments` (24, 2..64), `head` (optional id of a child moved to the head, e.g. a particle emitter for sparks), `even` (true: the sweep and the head move at an even speed along the curve, by its length; false: at the curve parameter's pace, faster in the middle), `visible`, `playing` (false; scripts play it), `distortion` (0: none; pixels the screen around the visible piece is pushed across it, smeared, with red and blue pulled apart, weaker over things in front of the curve and fading out over the last fifth of the sweep; negative pushes the other way), `distortion_width` (10 pixels, where the push has fallen to about a third), `distortion_tint` (RGBA `[1, 1, 1, 0]`, a color cast in the distortion by its alpha). The ribbon faces the camera. |
| `blob_shadow` | A round shadow dropped straight down from the entity's origin (plus `offset`, `[x, y, z]` in the entity's space; characters have their origin at the feet), darkening whatever meshes lie below it: it shows where something stands or will land, which a side view or a sun from the side hides. `radius` (0.4 m on the ground right below), `opacity` (0.5, 0..1, how dark its middle gets), `reach` (8 m: it fades out on the way down, gone that far below), `shrink` (0.5, 0..1: the share of its radius gone at `reach`, shrinking evenly on the way, so a higher jump casts a smaller shadow; 0 keeps its size), `softness` (0.5, 0..1: the share of the radius its edge fades over; 0 is a hard edge). It falls on every mesh within reach that receives shadows (`receive_shadows`) except the entity's own and its children's, also on lower floors under a higher one, and on surfaces up to half the radius above the point (a slope rising beside the feet); not on billboards or particles. One mesh takes at most 8 (on a long floor under a crowd, those nearest the camera). A camera that looks at the ground nearly edge-on sees only a sliver of the disc: give side views a bigger, darker one (radius 0.6, opacity 0.8). |
| `bulge` | A swelling in the ground that travels as its entity moves ([scripting.md](scripting.md#bulges-in-the-ground)). The entity stands on the surface, and every mesh around it with a `bend` really bends, with its light and shadows; colliders stay flat. `shape` (`"ridge"`: a straight one across the entity's X axis, or `"ring"` around it), `height` (0.6 m the crest rises; negative: a dent), `width` (2 m, flat to flat), `length` (4 m, a ridge's, across; its ends slope down), `radius` (0 m, a ring's, to its crest; 0 is a round hump), `depth` (1 m below and above the entity over which it fades out, so how far down a floor's front face stretches), `lean` (-4..4, 0: meters the crest leans toward the entity's +X, a ring's outward, per meter it rises), `rough` (0..1, 0.3: how lumpy) and `visible` (true). In meters, whatever the entity's scale. |
| `water` | Makes the entity's `mesh` a retro water surface (after the Sega Saturn's): its vertices bob on two sine waves crossing along world X and Z, the lighting tilts with the slope, and their brightness changes as the waves pass. `amplitude` (0.1 m the surface rises and falls), `wavelength` (3 m between crests; the second wave's are 3/4 of it), `speed` (1 m/s the crests travel), `shimmer` (0.2, 0..1). Waves are in world space, so neighbouring water meshes line up. Only vertices move: give the mesh about one vertex per meter (`meshes/water.glb` is a 16 m plane with one). Pair it with the mesh's `uv_scroll`. Skinned meshes ignore it. |
| `env_zone` | An environment zone: an area with its own look, blended over the scene's around the camera (see [Environment zones](#environment-zones)). |
| `net` | Makes the entity networked in multiplayer games ([networking.md](networking.md#replication)): `owner` (0..7, default 0: the host) is the player who simulates it and sends its position, rotation and velocity; everyone else shows it smoothly, slightly in the past. The host can give it to another player while playing. |
| `animator` | `model`, `animation` (index), `time`, `speed`, `playing`, `loop`, `nodes` (one entity id or null per model node). Usually created by `instance`. |
| `rigidbody` | `type` (`"static"`, `"kinematic"`, `"dynamic"`), `linear_damping`, `angular_damping`, `gravity_scale`, `lock_rotation`, `continuous`, `initial_velocity` `[x, y, z]`. |
| `collider` | `shape` (`"box"`, `"sphere"`, `"capsule"`, `"convex"`, `"mesh"`), `size` (box: full extents; sphere: `[radius, …]`; capsule: `[radius, height, …]` with height ≥ 2 × radius), `offset`, `density`, `friction`, `restitution`, `trigger`, `layer` (0..31, default 0) and `ignore_layers` (layers it passes through, default `[]`: two colliders touch unless either ignores the other's layer; triggers too; queries see every layer unless they skip some); convex and mesh colliders also take `model` and `mesh` (the mesh's index in the model, from 0); without `model` they use the entity's own mesh (its `mesh` component). Without a rigid body a collider is static level geometry. |
| `character` | A character controller ([scripting.md](scripting.md#character-controllers)): `radius` (0.4), `height` (1.8), `offset` (`[0, 0.9, 0]`, the capsule's center from the entity's origin), `max_slope` (45, degrees), `step_height` (0.3), `snap_distance` (0.3). Scripts move it with `wpe.move_character`. |
| `nav_agent` | Walks itself to destinations along nav grid paths ([navigation.md](navigation.md#agents)): `speed` (3.5), `acceleration` (20), `arrive_distance` (0.2), `slow_distance` (1), `turn_speed` (720 degrees/s, 0: never turns), `repath_interval` (0.5 s, while following), `avoid_others` (true). With a `character` it moves through it. Where it goes is set by scripts; it starts idle. |
| `nav_obstacle` | A box paths go around wherever it moves ([navigation.md](navigation.md#obstacles)): `size` (`[1, 1, 1]`, in the entity's space), `offset`, `carve` (true; false: agents only sidestep it). |
| `audio_source` | `sound` (asset path, required), `volume`, `pitch`, `min_distance`, `max_distance`, `bus` (`"effects"`, `"music"`, `"voice"` or `"ui"`), `loop`, `spatial`, `playing`, `duck` (lowers the music while it plays; voice-bus sources always do). |
| `ui` | Makes the entity a UI element (see [UI](#ui) below): `anchor_min`, `anchor_max`, `offset_min`, `offset_max` (each `[x, y]`), `visible` (default true). |
| `sprite` | `image` (asset path of a PNG or JPEG, or null for a plain rectangle), `color` `[r, g, b, a]` (0..1, default white), `source` `[x, y, width, height]` (a region of the image in texels; zero size = all of it), `slice` `[left, top, right, bottom]` (nine-slice borders in texels; 0 = stretch the whole image). |
| `text` | `text` (the string; `\n` breaks lines), `font` (asset path of a font sheet, or null for the project's font, which is the built-in one when the project names none), `color` `[r, g, b, a]`, `scale` (0.1..64, default 1), `align` (`"left"`, `"center"`, `"right"`), `valign` (`"top"`, `"middle"`, `"bottom"`), `wrap` (break lines at spaces to fit the width), `shadow_color` `[r, g, b, a]` and `shadow_offset` `[x, y]` (a drop shadow: the text drawn again under itself, moved by that many font pixels times `scale`; off while the alpha is 0, the default; offset default `[1, 1]`, -64..64), `outline_color` `[r, g, b, a]` and `outline_width` (an outline: the text drawn under itself at every offset up to that many font pixels times `scale` in each direction, 0..4, default 1; off while the alpha is 0, the default). The shadow is of the outlined text. Copies overlap, so use opaque colors for outlines. Text fields draw their text without these effects. |
| `button` | `interactable` (default true), and the tints `normal`, `focused`, `pressed`, `disabled` (`[r, g, b, a]`, 0..2, multiplying everything the button and its descendants draw; defaults 1, 1.25, 0.75 and 0.6 with alpha 0.6). |
| `toggle` | With a `button`: `on` (default false), `mark_color` `[r, g, b, a]` (the mark drawn while on; alpha 0 for none), `mark_inset` (pixels from the edge, default 3). See [Toggles and sliders](#ui). |
| `slider` | With a `button`: `value`, `min` (0), `max` (1), `step` (0 = any value; the value must be in range and on a step), `track_color`, `fill_color`, `handle_color` `[r, g, b, a]`, `handle_width` (pixels, default 6; 0 for none). |
| `text_input` | With a `button`, a text field (see [Text fields](#ui)): `value` (the text, printable ASCII), `placeholder` (shown dimmed while empty), `max_length` (characters, 0 = 256, at most 4096), `filter` (`"any"`, `"digits"`, `"number"`, `"name"`: letters, digits, space, `_ - .`; `"address"`: letters, digits, `. : - [ ]`), `password` (draws `*`), `placeholder_color`, `cursor_color`, `selection_color` `[r, g, b, a]`, `padding` (pixels from the sides, default 3). A `text` on the entity gives the font, scale and color. |
| `script` | `path` (asset path of a Luau script) and `properties` (an object of numbers, booleans, strings and `[x, y, z]` vectors, set on the instance before `on_start`; see [scripting.md](scripting.md#script-properties)). |
| `components` | Game-defined components by name, read and written by the game's `WPE_ComponentSerializer`s. |

An entity may have no components at all (`{"id": 7}`).

## Billboards

A `billboard` is a 3D sprite: an image on a quad that lives in the world like any object (depth tested, fogged), placed by the entity's transform.

- **Turning** (`mode`):
  - `screen_aligned` lies parallel to the screen, turning and rolling with the camera: particles, icons, pick-ups.
  - `axis_aligned_y` stays upright and turns only about the world's Y axis toward the camera: trees, characters, signs that shouldn't tip back when seen from above.
  - `axis_aligned` faces the camera from every side, above included, and stays upright: it tips back to face a camera above it, but never tilts sideways or rolls with the camera (clouds, smoke, distant trees).
  - `fixed` is a double-sided quad in the entity's XY plane, turned only by its transform: a decal, a sign on a wall. It is the only mode that follows the entity's rotation; the others use its position and scale (and `rotation` turns any of them within its plane).
- **Blending** (`blend`): `cutout` draws texels with alpha ≥ 0.5 as solid and skips the rest, so it needs no sorting. `alpha` blends soft edges and is drawn back to front after opaque geometry. `additive` adds light, for glows, fire and sparks (fog fades it out rather than tinting it).
- **Lighting:** unlit by default: the image's own colors. With `lit`, the scene's ambient light, point and spot lights and the sun (with its shadow) light it from the side facing the camera, softly, so a quad turned away from a light is dimmer rather than black.
- **Sprite sheets:** `columns` × `rows` cells of the image (or of `source`), read left to right and top to bottom. `fps` plays them; `loop` false stops on the last frame. Scripts can set `frame` directly.

NOTE(limitation): billboards don't cast shadows yet, and their images are sampled without mipmaps (pixel-art style).

```json
{"id": 9, "name": "tree", "transform": {"position": [-6, 0, -5]},
 "billboard": {"image": "sprites/tree.png", "size": [2, 3], "pivot": [0.5, 0], "mode": "axis_aligned_y", "lit": true}},
{"id": 10, "name": "coin", "transform": {"position": [3, 1.5, -3]},
 "billboard": {"image": "sprites/coin.png", "size": [0.8, 0.8], "columns": 4, "fps": 8, "blend": "alpha"}}
```

## Particles

A `particles` component emits particles from its entity and simulates them: screen-facing quads, many per draw, shaded like billboards (depth tested, fogged, the same blending and optional lighting). `prefabs/fire.prefab`, `smoke.prefab`, `sparks.prefab` and `debris.prefab` are ready-made effects to place and tweak.

| Key | Meaning (default) |
|---|---|
| `image` | Asset path, or null for plain squares. With `columns`, `rows` and `frame_count` (0 = the whole grid) it is a sprite sheet played over each particle's life. |
| `blend`, `lit` | As for billboards (`"alpha"`, false). Alpha-blended particles are sorted back to front within the emitter. |
| `color_start`, `color_end` | RGBA (0..1) from birth to death (white to transparent white). |
| `size` | `[start, end]` in world units over each particle's life (`[0.2, 0.05]`). |
| `size_vary` | How much smaller than `size` a particle may be (0): each is drawn at a random share of it between 1 − `size_vary` and 1, for rubble or snow. |
| `stretch` | Seconds of motion each particle is drawn along (0: square quads). Above 0 a particle is a streak, `size` wide, from where it is back to where its velocity had it `stretch` seconds before (and half its size past each end), the image's top at the head: rain, sparks, blown sand. Faster particles make longer streaks; spin and `random_rotation` don't apply to streaks. |
| `playing` | Emitting now (true). Particles already out live on when it stops. |
| `rate` | Particles per second while playing (20). |
| `burst` | Particles emitted at once when a cycle starts (0). |
| `duration`, `loop` | Seconds of emission per cycle (0 = endless); `loop` starts the next cycle (and burst), otherwise the emitter stops (true). |
| `max_particles` | At most this many alive at once, 1..100000 (256). |
| `world_space` | Particles stay where they were emitted (true); false: they move and turn with the emitter. |
| `seed` | Random seed (0 = from the entity): a scene plays the same every time. |
| `shape`, `shape_size` | Where particles appear, in the emitter's space: `"point"`, `"sphere"` (inside, radius `shape_size[0]`), `"sphere_edge"` (on its surface), `"hemisphere"` (the sphere's upper, +Y half), `"box"` (full extents), `"disk"` (anywhere on a disk of radius `shape_size[0]` in the XZ plane), `"disk_edge"` (on its rim: a ring), `"line"` (along X, `shape_size[0]` long, centered) or `"curve"` (along `curve`). |
| `curve` | Four control points (`[[x, y, z], ...]`: start, two handles, end) of the cubic Bezier curve the `"curve"` shape spawns along, evenly by length. They mean the same as a slash's `points`, so an emitter on a slash's entity given the slash's points spawns along its arc (the default is the default slash's crescent). Saved only when the shape is `"curve"` or the points changed. |
| `lifetime`, `speed` | `[low, high]` ranges in seconds and world units per second (`[1, 1]`, `[1, 2]`). |
| `direction`, `spread` | Emission direction in the emitter's space (`[0, 1, 0]`) and the half-angle of the cone around it in degrees (15). |
| `outward` | Each particle flies away from the emitter's origin through the point where it appeared, `spread` around that line, instead of along `direction` (false). A `"disk_edge"` ring bursts out flat like a shockwave, a `"sphere_edge"` in every direction; a negative `speed` sends them inward. Particles born at the origin use `direction`. |
| `gravity`, `drag` | World-space acceleration (`[0, 0, 0]`) and the fraction of velocity lost per second (0). |
| `flutter`, `flutter_rate` | A sideways sway on top of the motion, for snowflakes, ash or leaves: each particle drifts back and forth along world X (and half as much along Z, out of step) at up to `flutter` units per second (0: off), `flutter_rate` sways per second (1), each from its own random point of the sway. It moves particles without changing their velocity, so streaks (`stretch`) and `drag` ignore it. A sway reaches about `flutter / (pi * flutter_rate)` either way. |
| `attractor`, `attraction`, `attractor_radius` | A point in the emitter's space (`[0, 0, 0]`) that pulls every particle toward it with `attraction` units per second squared (0: off; negative pushes away). Particles whose path comes within `attractor_radius` of it die (0: none do), so a charge-up swallows what it pulls in instead of letting it swing through and back. The point moves with the emitter. |
| `spin`, `random_rotation` | Spin range in degrees per second (`[0, 0]`) and a random starting angle (false). |
| `random_frame` | Each particle shows one frame of the sprite sheet, picked at random, for its whole life, instead of the sheet playing over its life (false): a sheet of different leaves, pebbles or debris. |
| `tumble` | `[low, high]` flips per second (`[0, 0]`: flat): each particle turns over at a random rate between them, either way round, narrowing to its edge and opening again with its back showing, like a falling leaf. |
| `wind` | How much the scene's wind (the environment's `wind`, as zones make it around the camera) carries the particles (0): they drift along its direction at its strength × `wind` meters per second, a quarter of that always and the rest as its gusts roll by. World-space emitters only. |
| `land`, `land_y` | Particles reaching world height `land_y` (0) from above come to rest there (false): no more motion, spin or flipping, drawn lower, lying on the ground, until their life ends. World-space emitters only; the ground is one height, so place leaf emitters over level ground. |
| `land_local` | `land_y` is measured from the emitter's height when each particle appears instead of from the world's zero (false): one effect works on any floor, and what it left on another floor stays there. |
| `bounce`, `friction` | Debris, with `land`: above 0, `bounce` (0..1, default 0) is the share of its falling speed a particle jumps back up with at each touch, every piece its own 60..100% of it. When it no longer leaves the ground it slides on, stops, and tips onto a flat side, where it lies at its full size (plain squares on the nearest quarter turn, images on the nearest half, so draw them lying down). `friction` (0.5) is what the ground takes from its speed along it, as real friction does: 0 ice, 1 rough. |

The simulation runs while the game plays (after transforms each frame); large emitters are spread over the worker threads with the same result. In the editor, the selected emitter plays in edit mode so it can be tuned without pressing Play.

Falling leaves (`sprites/leaves.png` in the sample project is a 4 × 2 sheet of leaves): a wide box high up, slow fall with drag, a sway, a flip, the wind, and rest on the ground. Give them a long `lifetime` (they lie on the ground for whatever is left of it) and fade them out at the end with `color_end`'s alpha, or keep them (`"cutout"` blending ignores alpha, so use `"alpha"` to fade). To have them fall wherever the player goes, make the emitter a child of the camera, keeping `world_space` true, so they spawn around the view but stay where they fall.

```json
{"id": 20, "name": "leaves", "transform": {"position": [0, 6, 0]},
 "particles": {"image": "sprites/leaves.png", "columns": 4, "rows": 2, "random_frame": true, "blend": "cutout",
               "lit": true, "size": [0.3, 0.3], "color_end": [1, 1, 1, 1], "rate": 8, "max_particles": 200,
               "shape": "box", "shape_size": [16, 1, 6], "lifetime": [8, 10], "speed": [0, 0.2],
               "direction": [0, -1, 0], "gravity": [0, -0.5, 0], "drag": 1.5, "flutter": 1, "flutter_rate": 0.4,
               "random_rotation": true, "spin": [-60, 60], "tumble": [0.4, 1], "wind": 3,
               "land": true, "land_y": 0}}
```

Debris: `prefabs/debris.prefab` (with `sprites/stones.png`, a 4 × 2 sheet of grey stones to tint) throws up stones that bounce, slide and stay lying a while. Stand it on the floor (`land_local` takes the floor's height from it) and set `playing` false to throw them from a script: `wpe.emit_particles(debris, 40)` where the hammer hits. Particles born below the ground fall on through it, so give it a flat shape (`"disk"`) or a `"hemisphere"`. The ground is one level height: pieces don't meet walls, steps or slopes. For a few big pieces that must, use rigid bodies.

```json
{"id": 12, "name": "campfire", "transform": {"position": [0, 0, -4]}, "prefab": {"path": "prefabs/fire.prefab"}},
{"id": 13, "name": "dust", "transform": {"position": [2, 0, 0]},
 "particles": {"rate": 0, "burst": 20, "duration": 1, "loop": false, "speed": [0.5, 1.5], "spread": 80,
               "size": [0.3, 0.8], "color_start": [0.6, 0.5, 0.4, 0.6], "color_end": [0.6, 0.5, 0.4, 0]}}
```

## UI

Menus, HUDs and other 2D interfaces are entities with a `ui` component, drawn over the scene after post-processing. A **2D scene** is simply a scene without a camera: it shows the clear color and its UI. A scene with a camera can have UI too (a HUD, or a menu over a 3D backdrop).

**Layout.** Each corner of an element is placed relative to its parent element's rectangle (or to the screen, the game's framebuffer, when the parent is not a UI element):

- `anchor_min` / `anchor_max` pick a point of the parent for the top-left and bottom-right corners, as fractions: `[0, 0]` is the parent's top-left, `[1, 1]` its bottom-right, `[0.5, 0.5]` its center.
- `offset_min` / `offset_max` move each corner from its anchor, in pixels (y grows downwards).

With both anchors at the same point the element keeps its size (`offset_max - offset_min`); with the anchors apart it stretches with its parent. The defaults (anchors at the parent's corners, no offsets) fill the parent, so `"ui": {}` makes a full-screen background or a label covering its button. Some common layouts:

| Element | `ui` |
|---|---|
| 200 × 40, centered | `{"anchor_min": [0.5, 0.5], "anchor_max": [0.5, 0.5], "offset_min": [-100, -20], "offset_max": [100, 20]}` |
| 64 × 16 in the top-right corner, 4 pixels in | `{"anchor_min": [1, 0], "anchor_max": [1, 0], "offset_min": [-68, 4], "offset_max": [-4, 20]}` |
| A bar across the bottom, 12 pixels tall | `{"anchor_min": [0, 1], "offset_min": [0, -12]}` |
| Its parent, minus a 6-pixel margin | `{"offset_min": [6, 6], "offset_max": [-6, -6]}` |

**An image at its own size** (a logo, an icon): an element is as big as its rectangle, so a sprite stretches to fit it. The editor's **Image size** button on a sprite (or **2x**, **3x** for small pixel art) sizes the element to its image (its `source` region, if it has one), centered where it is, with both anchors moved to one point (the middle of the old ones) so the size stays on any screen, and the corners on whole pixels so every texel covers whole pixels and the image stays crisp. Scripts: `wpe.ui_fit_image(entity, [scale])`; agents: the `fit_ui_image` command. A 283 × 48 logo near the top center comes out as `{"anchor_min": [0.5, 0], "anchor_max": [0.5, 0], "offset_min": [-141, 16], "offset_max": [142, 64]}`.

**Drawing order.** Parents draw before their children, children in hierarchy order, and top-level elements in the order they were created, so later ones are on top. To put a highlight or a cursor under its siblings' labels, make it the parent's first child: in the editor's Hierarchy, drag it onto the top edge of the first sibling, or use **Move to first** in its right-click menu (the `set_sibling_index` command; scripts: `wpe.set_sibling_index`, which also brings a popup to the front by moving it last). In a scene file, children are in the order they are listed. Top-level elements can't be reordered after creation, so keep screens that overlap under one full-screen parent (`"ui": {}`) and order them there. An element's `Transform` is ignored, and children are not clipped to their parent.

**Buttons.** A `button` makes its element focusable and clickable. One button has the focus at a time, and its state tints the button and everything under it:

- **Mouse:** moving over a button focuses it; pressing and releasing the left button on it clicks it.
- **Keyboard and gamepad:** the arrow keys, the D-pad and the left stick move the focus to the nearest button in that direction (holding one repeats). Only buttons wholly past the focused one's edge on that side count, and those in line with it come first, so in a list whose rows put their buttons in different places (a slider in the middle, a toggle at the end) up and down go row by row and left and right find nothing. A focused slider takes left and right itself. Return, Space or the pad's south button (A / Cross) click the focused button. When nothing has the focus, the first of these inputs focuses the first button.
- **Rebinding:** input actions named `ui_up`, `ui_down`, `ui_left`, `ui_right` or `ui_submit` in `project.json` replace that input's defaults.

A click calls `on_click` on the button entity's script, and the focus moving calls `on_blur` on the button that lost it and `on_focus` on the one that got it (to show only the focused entry's background, set its sprite's alpha there with `wpe.set_sprite_color`: the button's tints would hide its label too). Scripts can also move the focus (`wpe.ui_focus`), see [scripting.md](scripting.md#ui). The UI reacts only while the game runs (not in the editor's edit mode).

**Toggles and sliders.** Add a `toggle` or a `slider` to a button for an on/off switch or a value. Each change calls `on_change(value)` on the entity's script.

- **Toggle:** every click flips it. While on, it draws a mark in its rectangle (a check box over the button's sprite).
- **Slider:** draws a track across the middle of its rectangle, filled up to the value, with a handle there. Pressing on it jumps the value there, and dragging follows the mouse until the button is released. While it has the focus, left and right step it (by `step`, or by 1/20 of the range without one), and up and down still move the focus.

**Text fields.** Add a `text_input` to a button for a field the player types in (a name, an address). A click or the submit input (Return, A) on the focused field starts editing; while it edits, keys type into it and drive no input actions (so typing "w" doesn't walk; gamepads and the mouse still work, and a key still held when typing ends waits for its release). Arrows, Home and End move the cursor, Shift selects, Ctrl moves by words, Ctrl+A/C/X/V select all, copy, cut and paste, Backspace and Delete erase. Every change calls `on_change(text)`; Return ends editing and calls `on_submit(text)`; Escape puts back the text from before editing; Tab, Up, Down or a click elsewhere leave the field. The text is drawn in the element's rectangle, vertically centered, scrolled to keep the cursor in view. Fonts are bitmap fonts with ASCII glyphs, so other characters are dropped, and there is no on-screen keyboard. `templates/racing_online`'s menu types the host's address and the player's name in two.

```json
{"id": 8, "name": "player name", "ui": {"anchor_min": [0.5, 0.5], "anchor_max": [0.5, 0.5], "offset_min": [-60, -8], "offset_max": [60, 8]},
 "sprite": {"color": [0.12, 0.13, 0.18, 1]}, "text": {"text": ""}, "button": {},
 "text_input": {"placeholder": "your name", "max_length": 15, "filter": "name"}, "script": {"path": "scripts/name_field.luau"}}
```
```json
{"id": 7, "name": "volume", "parent": 3, "ui": {"anchor_max": [1, 0], "offset_min": [58, 100], "offset_max": [-12, 110]},
 "button": {}, "slider": {"value": 0.7, "step": 0.05}, "script": {"path": "scripts/volume_slider.luau"}}
```

```json
{"id": 1, "name": "menu", "ui": {"anchor_min": [0.5, 0.5], "anchor_max": [0.5, 0.5], "offset_min": [-70, -30], "offset_max": [70, 30]},
 "sprite": {"image": "ui/panel.png", "color": [0.17, 0.19, 0.27, 1], "slice": [4, 4, 4, 4]}},
{"id": 2, "name": "play", "parent": 1, "ui": {"anchor_max": [1, 0], "offset_min": [10, 10], "offset_max": [-10, 32]},
 "sprite": {"image": "ui/panel.png", "color": [0.93, 0.6, 0.22, 1], "slice": [4, 4, 4, 4]},
 "button": {}, "script": {"path": "scripts/menu_button.luau", "properties": {"scene": "scenes/demo.scene"}}},
{"id": 3, "parent": 2, "ui": {}, "text": {"text": "Play", "align": "center", "valign": "middle"}}
```

## Prefabs

A prefab is a reusable entity tree: an enemy with its collider, script and lights, a lamp post, a crate. It is stored in a `.prefab` file and placed in scenes as **linked instances**. Edit the prefab, and every instance changes too, except where an instance overrides it.

A prefab file holds entities in the scene schema above, exactly one of them without a parent (the root):

```json
{
  "format": "wpe.prefab",
  "version": 1,
  "entities": [
    {"id": 1, "name": "lamp", "transform": {}, "light": {"type": "point", "intensity": 2}},
    {"id": 2, "name": "bulb", "parent": 1, "transform": {"position": [0, 1, 0]}, "mesh": {"model": "meshes/bulb.prim"}}
  ]
}
```

A scene places an instance with a `prefab` entry:

```json
{"id": 4, "name": "porch lamp", "transform": {"position": [2, 0, 0]},
 "prefab": {"path": "prefabs/lamp.prefab", "ids": {"2": 5},
            "overrides": {"1": {"light": {"type": "spot"}}, "2": {"mesh": null}}}}
```

| Key | Description |
|---|---|
| `id`, `name`, `parent`, `transform` | The instance's own. They replace the prefab root's name and transform. An instance takes no other components: they come from the prefab, changed by `overrides`. |
| `prefab.path` | The prefab file. Required. |
| `prefab.ids` | Scene ids for the prefab's other entities, keyed by their ids in the prefab file. With them, other scene entities can refer to them, for example to be attached to the bulb (`"parent": 5`) or to use a camera inside the prefab. Optional; tools write it. |
| `prefab.overrides` | How this instance differs from the prefab, keyed by prefab entity id. Each entry maps a component key (or `"name"`) to its value for this instance, or to `null` to remove it. An entity mapped to `null` is removed from this instance. Values use the scene schema, and their entity references are prefab ids. |

When a scene is saved, each instance is compared with its prefab as the prefab instantiates it. Only the differences are written, so changes made by the editor, by a script or by code all count, and nothing is duplicated. Entities attached beneath an instance are saved as ordinary scene entities.

Rules and limits:
- An instance keeps its prefab's structure. Its entities can be removed (a `null` override), and others attached beneath them, but they can't be moved. To restructure an instance, unpack it.
- A prefab file can't contain prefab instances (no nesting yet).
- Override values are whole components: a changed light writes the whole light.

From C (`engine/prefab.h`):
- `wpe_prefab_instantiate` creates an instance.
- `wpe_prefab_save_file` saves an entity tree as a prefab file, or writes an instance back into its prefab ("apply").
- `wpe_prefab_revert`, `wpe_prefab_unpack` and `wpe_prefab_is_overridden` revert, unpack and inspect instances.

Scene contexts that load instances need `WPE_COMP_PREFAB` registered (`wpe_prefab_register`), and should pass a `WPE_PrefabCache`, which keeps parsed prefab files until they change on disk. The engine does both.

## Environment

| Key | Description |
|---|---|
| `clear_color` | Background `[r, g, b]` (0..1) where nothing is drawn. |
| `ambient` | Ambient light `[r, g, b]`. |
| `fog` | `mode` (`"none"`, `"linear"`, `"exponential"`), `color`, `start` and `end` (linear), `density` (exponential). |
| `sky` | What shows where no geometry is. `mode`: `"color"` (the `clear_color`; the default), `"gradient"` (`zenith`, `horizon` and `ground` colors by view direction; `curve`, default 0.5, is how fast the zenith and ground colors take over: 1 linear, lower keeps the horizon color thinner), or `"panorama"` (`image`: an equirectangular image, its middle straight ahead along −Z, turned by `rotation` degrees). Both draw a disc where the scene's sun is: `sun_size` (its radius in degrees, 0 for none), `sun_color`, `sun_glow` (0..1). With fog, give the horizon the fog's color so distant geometry fades into the sky. Panorama images are scaled to the project's `max_texture_size` like other images. `clouds` (written only when `coverage` > 0) lays a cloud layer over either: generated noise on a flat ceiling above the camera, so clouds overhead look big and those toward the horizon small and packed, and they slide past with parallax as the camera moves sideways. They drift along the `wind`'s direction (+X without one) on the game's clock, thick parts take the `shade` color, edges facing the sun brighten, the sun shines through thin parts, and they cover its disc. Fields: `coverage` (0..1, default 0 = none, 1 overcast), `height` (200: meters above the camera), `scale` (150: meters across a typical cloud), `softness` (0.4, 0..1: hard edges to wispy), `opacity` (0.9), `speed` (8: meters per second; negative: against the wind), `fade` (3000: meters away along the ceiling where they have dissolved into the sky), `color` (`[1, 1, 1]`), `shade` (`[0.62, 0.66, 0.74]`). For a side view, a lower `height` or a smaller `scale` makes them bigger on screen and their parallax stronger. |
| `shadows` | `enabled`, `map_size` (16..4096), `distance` (shadows cover the view up to this distance), `caster_extension`, `bias`. |
| `dither_transparency` | Render alpha-blended materials with ordered dithering (order-independent). |
| `smooth_materials` | With `dither_transparency`: alpha-blended materials (a car's windscreen, a window) still blend smoothly, sorted back to front and casting no shadow, while see-through meshes (`wpe.set_transparency`: ghosts), billboards and particles keep the dither (default false, then not written). |
| `texture_filter` | How material textures are filtered: `"material"` (each texture as its model says; the default), `"nearest"`, `"bilinear"` or `"three_point"` (Nintendo 64 style: the three nearest texels blended, with that console's diagonal look). Mip levels are still chosen as the model says. |
| `frustum_culling` | Skip objects outside the view (default true). |
| `subdivision` | Adaptive subdivision of near triangles: `levels` (0..4, 0 = off) and `edge_pixels`. |
| `vertex_snap` | PlayStation-style vertex snapping in screen pixels (0..64; 0 = off, the default and then not written): mesh and billboard vertices land on a grid this coarse, so geometry wobbles as it or the camera moves. 1 is the PS1's whole pixels at the game's resolution; more exaggerates it. Pairs well with the `ps1` effect. |
| `affine_textures` | PlayStation-style affine texture mapping (default false, then not written): mesh textures are interpolated in screen space without perspective correction, so they bend and swim across large triangles seen at an angle. `subdivision` splits near triangles and so reduces the warping (as PS1 games did); `levels` 0 shows it fully. Only texture coordinates are affected: lighting and fog stay correct. |
| `default_sun` | `enabled`, `direction`, `color`: a light used when the scene has no light entities at all. |
| `gravity` | Physics gravity `[x, y, z]` in m/s² (default `[0, -9.81, 0]`). |
| `wind` | How meshes with a `wind` amount sway (grass, leaves): `direction` (`[x, z]`, default `[1, 0]`: the world direction it blows toward; `[0, 0]` stops it), `strength` (0.25: meters the top of a mesh with `wind` 1 moves in a full gust; 0 stops it), `gust_speed` (4 m/s) and `gust_size` (10 m): stronger bands rolling along the direction, so neighbouring plants move together and a field ripples; `flutter` (0.3, 0..1: a quick wobble on top, varying by position). Its clock runs on game time, so it stops while the game is paused, and while editing too. Saved only when it differs from the defaults. |
| `height_fog` | Mist lying low (ground mist, a foggy valley): `density` (per meter inside the layer, like exponential fog's; 0, the default, is none, and then it isn't written), `height` (0: the world Y of the layer's top), `falloff` (1: meters above `height` over which it thins by a factor e; at least 0.01), `color` (`[0.75, 0.78, 0.8]`). How much mist covers something is the mist along the whole line of sight from the camera: from above, it pools in low places and thickens toward the horizon; from inside, everything fades. It goes on top of `fog`, covers billboards and particles too, and the sky as if it were at the camera's far plane, so use a `gradient` or `panorama` sky (a `color` sky shows the plain `clear_color`). |
| `reflection` | What meshes with a `reflection` amount mirror: `image` (null by default: the sky, a panorama sky's image or else the `sky`'s gradient colors whatever its mode, so a `"color"` sky still gives its gradient to reflections) or the asset path of an equirectangular image (as a panorama sky's: its middle along −Z), turned by `rotation` degrees; `glint` (true: a bright spot where the scene's sun is, in the sky's `sun_color`). For a stylized shine, paint an image with a few bright bands and streaks over a dark ground: dark parts leave the paint as it is. The lookup is per pixel from each vertex's bounced view ray, so it slides smoothly over a low-poly body. Written only when it differs from the defaults. |
| `grade` | The color grade: `lut` (the asset path of a lookup table image, or null) mixed in by `strength` (0..1, default 1). Every color of the frame becomes what the table maps it to, before the `postfx` effects. A table is a strip of N squares of N×N pixels (N×N by N, N 2..64; 16 or 32 are usual): square b holds the colors with blue b/(N−1), red grows to the right and green downward within each. Make one by grading a neutral table (`neutral_lut` editor command, or the Environment panel's button) together with a screenshot in an image editor, then keeping the strip. Written only when there is a `lut`. |
| `navigation` | How the scene's navigation grid is built from its static colliders (where characters can walk; see `navigation/navigation.h`). The size of the character it is for: `agent_radius` (default 0.4: kept from walls and drops), `agent_height` (1.8: the headroom it needs), `max_slope` (45 degrees) and `step_height` (0.3, below `agent_height`); the defaults match the default character controller. The grid's resolution: `cell_size` (0.25, the width of its columns) and `cell_height` (0.1). `bounds_min` and `bounds_max` limit it to a box (default: everything). Saved only when it differs from the defaults. `wpe_runtime --debug-nav` shows the result. |
| `music` | `path` of a music track started when the scene loads (looping) and the crossfade `fade` in seconds. The same track keeps playing across scenes. Without `music`, the previous scene's music fades out. |
| `postfx` | Up to 8 post-processing effects, applied in order. Each object has `effect` and `enabled` (default true), plus the effect's parameters: `ssao` (`radius_pixels`, `strength`, `depth_range`, `bias`), `chromatic_aberration` (`strength_pixels`), `ps1` (`levels`, `dither_strength`), `vignette` (`strength`, `radius`), `color_adjust` (`brightness`, `contrast`, `saturation`), `grayscale` (`strength` 0..1: how much of the image turns gray; `tint_r`, `tint_g`, `tint_b` 0..2 multiply the gray, e.g. 1, 0.9, 0.7 for sepia), `depth_of_field` (`focus_distance`: the sharpest distance from the camera; `focus_range`: how far either side of it stays sharp; `falloff`: over how much further the blur grows to full; `radius_pixels`: the full blur, up to 16). Depth of field keeps sharp edges in front of a blurred background, while a blurred foreground softens over what's behind it. `underwater` makes everything below a water line look under water: `surface_y` is the line, a fraction of the screen's height from the top (-1, the default: all of the screen; a script moves it as the camera moves, see [scripting.md](scripting.md#post-processing)), `left` and `right` the water's sides as fractions of the width (-1 and 2: all of it) and `bottom` its floor as a fraction of the height (2: below the screen); the image is mixed toward `color_r`/`g`/`b` (a deep blue), `tint` (0.2) just below the line rising to `deep_tint` (0.55) at `deep` screen heights below it (1.5), darkened by up to `darken` (0.3) over the same depth; distant things fade into the water by `murk` (0.7), from `murk_start` (8) over `murk_distance` (30) view units from the camera (0: no murk), while near ones stay clear; rows sway sideways by `wobble_pixels` (1), one sway every `wobble_rows` pixels down the screen (24), `wobble_speed` sways per second (0.6); the line waves by `wave_pixels` (1.5) every `wave_length` pixels (48) and glows by `glow` (0.35); just below it the image ripples by `ripple_pixels` (1.5), fading over `ripple_depth` screen heights (0.06); light `shafts` (0.12, 0..1) lean down from the surface, about `shaft_width` pixels apart (28), `shaft_slant` pixels sideways per pixel down (0.35), fading over `shaft_depth` (0.5); `caustics` (0.15), a shimmering net of light with cells `caustic_size` pixels across (10), fade over `caustic_depth` (0.12). Shafts and caustics are placed from the water's left edge and line, so they move with the water as the camera moves. Its waves and sways run on game time (slow motion slows them, a pause stops them). `heat_haze` makes the image shimmer as through hot air: ripples of `size_pixels` (12) rise `speed` pixels per second (24) and push the image by up to `strength_pixels` (1.5); from `start` view units away it grows to full over `distance` (0, the default: the same everywhere), so near things shimmer less. It runs on game time; zones have it too. `sun_rays` fans beams of light out from a point, screen-blended over the image: `center_x`, `center_y` (fractions of the screen, -4..5: the point may lie off it, a sunrise just below the bottom edge); `strength` (0..4, 1); `color_r`/`g`/`b` (0..4, a warm 1, 0.8, 0.45); `length`, how far the longest beams reach in screen heights (1.2; each beam has its own, down to about half); `beams` around the full circle (1..64, 24), each filling `beam_width` of its slot (0..1, 0.45) with its own brightness picked by `seed`; `angle` turns them clockwise in radians (animate it to sweep them); `shimmer` (0..1, 0.3) flickers each beam about `shimmer_speed` times a second (0.5, game time); `glow` (0..4, 0.5) lights the point itself, `glow_radius` screen heights big (0.15); `occlusion` (0..1, 0) shadows the beams behind anything nearer than `occlusion_distance` view units (10), darkest right behind it and fading further out, so a figure in front of the light casts shafts, and light from a point hidden behind a figure streams out around its outline. `lens_flare` is the sun shining into the camera as 1990s racing games drew it, screen-blended: a `glow` (0..4, 0.8) `glow_radius` screen heights big (0.12) on the sun, a horizontal `streak` (0..4, 0.35) reaching `streak_length` (0.7) either side, and a chain of tinted ghosts along the line from the sun through the middle of the screen, `ghosts` bright (0..4, 0.4), `ghost_size` (1) times their own sizes, polygons of `sides` corners (6: hexagons, like a lens's aperture; 0 round); `wash` (0..1, 0.2) lightens the whole screen the more directly the camera looks at the sun; all in `color_r`/`g`/`b` (0..4, 1, 0.92, 0.78) and scaled by `strength` (0..4, 1). It follows the scene's sun (`follow_sun` 1; 0: at `center_x`, `center_y` instead, fractions of the screen) and fades out as it leaves the screen; with `occlusion` (0..1, 1) anything in front of the sun's disc (`sun_radius` screen heights round its center, 0.02) hides it by how much it covers, so it flickers through trees and goes out behind a hill. A sun high above the horizon is rarely on screen: give the scene a low one. Not in split screen. `bloom` lets what shines bleed light into its surroundings, a pixel or two into nearby shadow: pixels by their glow (emissive light, by its brightness; meshes, billboards, particles, trails, marks, slashes, lightning, ropes and cloth with a `glow` key, 0..1), plus, with `threshold` (0..1, 1) below 1, pixels whose brightest channel is above it; the light is blurred `radius_pixels` far (0.5..32, 2) and added by `intensity` (0..8, 2). The glow stays where the scene drew it, so put bloom before effects that move the image. Every effect also takes `skip_layers` (0..255, 0: none; written only when set): a bit mask of post layers whose pixels keep what they were before the effect (bit 1 is layer 0, 2 is layer 1, ...). Give the hero and enemies `post_layer` 1 (a key of meshes, billboards, particles, trails, marks and slashes, 0..7, or `wpe.set_post_layer`) and a heat haze or blur `skip_layers` 2, and they stay crisp while the scenery shimmers. A pixel belongs to the layer of what covers it (opaque, dithered, or blended at least half opaque; additive light never does). Skipping keeps the skipped pixels themselves; an effect that moves the image (a haze, a shockwave) may still pull them a pixel or two into the scenery beside them, a faint outline at most. Six effects are mostly for scripts to animate ([scripting.md](scripting.md#post-processing)): `acrylic` (frosted glass behind a menu: `strength` 0..1 scales all of it, so it can fade in; `radius_pixels` the blur at full strength (two rounds of box blur, 0..32); `tint_r`/`g`/`b` and `tint` 0..1, how much of that color is mixed in; `saturation` (1 as it is); `noise` 0..0.25, a still grain), `black_hole` (the image bent around a point: `center_x`, `center_y`; `radius` of the event horizon and `reach`, how far beyond it the bending fades, as fractions of the height; `pull_pixels`, how far toward the center the image is drawn at the horizon; `swirl`, radians it is turned around the center there; `darkness` 0..1, how black inside the horizon; `ring_pixels` and `ring_r`/`g`/`b` (0..4), a glowing ring added at its edge), `shockwave` (`center_x`, `center_y`: fractions of the screen; `radius`, `width`: fractions of its height; `strength_pixels`; `length`, also a fraction of the height, makes the center a straight line through the point, turned `angle` radians clockwise from pointing right, so the wave spreads out from both sides of a cut; 0 is a round ring), `radial_blur` (`center_x`, `center_y`, `strength` 0..1), `cracks` (straight cuts across the screen: `count` 0..32, fractional while the newest grows; `seed`; `center_x`, `center_y` where they cross; `spread`; `slide_pixels` how far each side of every cut slides along it, opposite ways (-64..64; negative swaps which side goes which way; it scales with `strength`, so fading a cut brings its sides back together); like broken glass, only pixels near a cut change otherwise: `offset_pixels` how far the image is pulled across a cut (a seam), `bevel_pixels` how far from it the image is sheared along it (streaks), `shear_waves` how often that shear changes along the cut, per 100 pixels (8; 0: each cut slides by one amount all along), `glow_pixels` the width of a rim on one side, tinted by `glow_r`/`g`/`b` (darkening bright areas toward the tint, lighting dark ones with it); `width_pixels` an optional line along the cut in `core_r`/`g`/`b`; `strength` 0..1), `speed_lines` (crisp streaks rushing out from `center_x`, `center_y` round the screen's edges, as anime draws speed: `strength` 0..1 how solid; `color_r`/`g`/`b`; `lines` 4..256 around the circle, 72; `clear` how far round the center stays clear and `length` how long they are, 1 being from the middle of the screen to its sides; `width_pixels` at their outer end; `speed` passes per second, 0 stands still; `seed`; `left`, `top`, `right`, `bottom` the part of the screen they keep to, fractions, for one view of a split screen), `glitch` (a broken video signal, a new broken picture `rate` (14) times a second: `strength` 0..1 how much breaks; `shift_pixels` the farthest strips slide sideways, 24; `split_pixels` how far red and blue part, 4; `strip_pixels` how tall the strips are, 10; `blocks` 0..64 showing another part of the picture, 8; `tear` 0..1 how often everything below a line slides, 0.25; `calm` 0..1 the share of whole moments between, 0.25; `seed`; `left`, `top`, `right`, `bottom` as for `speed_lines`) and `shatter` (the screen breaking along the same lines as a cracks effect with the same `count` (up to 16), `seed`, `center_x`, `center_y` and `spread`; `time` since the break; `speed`, `gravity` in screen heights per second; `spin`; `background` 0..1 darkens what's behind the pieces; `capture` 1..8 shows a frame from `wpe.capture_screen`, 0 the live one; `fade` seconds over which the pieces fade into the scene behind, 0 for never). |

## Environment zones

An `env_zone` gives an area its own mood: walking from a meadow into a forge, the light warms, a haze rises and the colors take on a grade, without a hard switch. Each frame the zones around the camera (or the entity a script names with `wpe.set_env_zone_focus`: in a side-scroller, the player, since the camera is meters away from the action) blend their settings over the scene's `environment`, each by its weight: 1 inside its shape, falling smoothly to 0 at `blend` meters outside. Zones go on top of each other by `priority` (higher on top; equal ones by creation order), so a cellar zone inside a castle zone wins while the camera is in it.

```json
{"id": 12, "name": "Forge", "transform": {"position": [40, 2, -8]},
 "env_zone": {"shape": "box", "size": [16, 6, 12], "blend": 4,
              "ambient": {"color": [0.45, 0.28, 0.18]},
              "height_fog": {"density": 0.15, "height": 0.5, "falloff": 1.5, "color": [0.6, 0.35, 0.2]},
              "sun": {"tint": [1, 0.7, 0.5]},
              "grade": {"lut": "luts/forge.png", "strength": 0.8}}}
```

| Key | Description |
|---|---|
| `shape` | `"box"` (default) or `"sphere"`, in the entity's space: its transform places, turns and scales it. |
| `size` | The box's full size `[x, y, z]` (default 10 m each way). |
| `radius` | The sphere's radius (5). |
| `blend` | Meters outside the shape over which the zone fades in (2; 0: a hard edge). |
| `priority` | A whole number (0); higher zones go on top. |
| `strength` | 0..1 (1): how much of the zone shows even inside it. Scripts fade zones with it (`wpe.set_env_zone`). |

Then the parts it changes, each an object with `enabled` (true when the object is written by hand without it; the editor writes every part, switched off until you turn it on):

| Part | Fields |
|---|---|
| `ambient` | `color`: the ambient light. |
| `fog` | `mode`, `color`, `start`, `end`, `density`, as the environment's `fog`. Fog fading in from none comes in from the distance; `"none"` clears the scene's fog. |
| `height_fog` | `density`, `height`, `falloff`, `color`, as the environment's `height_fog`. Mist fades in (or, with `density` 0, out) where it is. |
| `sky` | `zenith`, `horizon`, `ground`: the gradient sky's colors (the `clear_color` follows the horizon). A panorama's image stays. |
| `clouds` | `coverage`, `softness`, `opacity`, `speed`, `color`, `shade`, as the sky's `clouds` (a stormy pass: `coverage` 0.9, a dark `shade`, `speed` 30). Their `height`, `scale` and `fade` stay the scene's (changing those would slide the clouds across the sky). Clouds fading in from none grow out of the clear sky. |
| `sun` | `tint`: multiplies the sun's color (a dim red sun over a battlefield; `[0.3, 0.3, 0.35]` under a forest roof). |
| `grade` | `lut` (or null: no table, so the scene's grade fades out) and `strength`, as the environment's `grade`. Overlapping grades cross-fade. |
| `wind` | `strength`: the wind's (a gusty clifftop, a still cave). Only meshes with a `wind` amount sway. |
| `heat_haze` | A shimmer over the picture, as through hot air (a forge, lava): `strength_pixels` (1.5, 0..32: how far pixels are pushed), `size_pixels` (12: the ripples' size), `speed` (24: pixels per second they rise), `start` and `distance` (0: from `start` view units away the haze grows to full over `distance`, so near things shimmer less; `distance` 0 is the same everywhere). It fades in by the zone's weight and runs on game time. The same effect is the `heat_haze` post effect, for haze everywhere in a scene. |

The editor outlines a selected zone and its blend distance in the viewport; scripts read how much it shows with `wpe.get_env_zone(entity).weight` (for an area's ambience, say).

## Saving
## Saving

`wpe_scene_save()` (or `wpe_engine_save_scene()`) writes every entity of the world. Roots come in creation order, each followed by its descendants in child order. Every value is written, defaults included, so a saved file documents itself.

Loading a saved file and saving it again produces the same text, which keeps diffs clean. Saved state is each component's authored state: physics bodies, playing voices and similar runtime internals are recreated on load. For scripts, the path and the current values of their properties are saved; other fields of `self` are not.

## From C

```c
const WPE_SceneContext context = {.ecs = ecs, .assets = assets, .scripts = scripts};
WPE_SceneEnvironment environment;
WPE_Entity camera;
wpe_scene_load_asset(&context, "scenes/level1.scene", &environment, &camera); // adds to the world
wpe_scene_save_file(&context, &environment, camera, "out/level1.scene");     // OS path
wpe_scene_clear(ecs);                                                       // despawns everything
```

Game components join through `WPE_ComponentSerializer` (a name, a save and a load function). Entity references inside them map through `wpe_scene_ids_to_file()` and `wpe_scene_ids_to_entity()`, so they survive saving and loading.
