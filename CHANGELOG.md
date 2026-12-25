# Changelog

All notable changes to WillPowerEngine are recorded here. Backward-incompatible changes are marked **BREAKING**.

## [Unreleased]

### Fixed
- `wpe.open_data_folder()` no longer costs the calling script its time budget: on Windows, starting the file
  manager could take longer than the budget, so the script was stopped and its menu froze.
- A trigger overlapping a triangle-mesh collider (a checkpoint lying on a race track's road) asserted in Debug
  builds (Box3D can't test a sensor against a mesh) and tested an empty shape in Release: mesh colliders no
  longer visit triggers.

### Added
- Bulges (`WPE_Bulge`, `WPE_COMP_BULGE` 40, scene key `bulge`, `wpe.set/get/remove_bulge`): a swelling that
  travels through the ground as its entity moves, a straight `ridge` (a quake's shockwave) or a `ring` (a slam's,
  or a round hump or dent), leaning and lumpy as wanted. It really moves the vertices, with their light and
  shadows, of meshes with a `bend` (scene key, `wpe.set_bend`); colliders stay flat. `wpe.get_bulge_lift` says how
  high the ground is lifted at a point.
- Box `.prim`s take `segments` (one number or `[x, y, z]`): a grid of vertices per face, for bulges to bend and
  for smoother light from lamps. The box's `segments` was ignored before.
- Flames (`WPE_Flame`, `WPE_COMP_FLAME` 39, scene key `flame`, `wpe.set/get/remove_flame`): a stylized flame in
  three flat bands of color that licks, throws off loose pieces, streams back from its entity's movement, whips
  round in turns, flattens in a jump and bends in the scene's wind. `strength` 1 to 0 puts it out. The sample
  project has `prefabs/soul_fire.prefab` (pale green) and `prefabs/flame.prefab` (warm), with embers and a light.
- Bouncing debris: a particle emitter's `bounce` (with `land`) makes particles jump back off the ground, lower
  each time and each piece a little differently, slide on, stop, and tip onto a flat side; `friction` is what
  the ground takes from their speed along it (the same at any frame rate). `land_local` measures `land_y` from
  the emitter's height, so one effect works on any floor, and `size_vary` draws particles in different sizes.
  `prefabs/debris.prefab` in the sample project is ready to place. C: `WPE_ParticleEmitter.bounce`,
  `friction`, `land_local`, `size_vary`.
- Holograms (mesh keys `hologram`, `hologram_color`, `hologram_lines`, `hologram_flicker`, `hologram_glitch`;
  `wpe.set/get_hologram`): a mesh turns into a see-through projection in the tones of one color, brightest at
  its outline, with scanlines, a drifting band of light, a flicker and slices that jump sideways now and then.
  Tween the amount to beam something in.
- Glitch: a `glitch` post effect breaks the picture up like a bad video signal, several new pictures a second:
  strips slide sideways (`shift_pixels`, `strip_pixels`), `blocks` show another part of it, red and blue come
  apart (`split_pixels`), now and then it tears (`tear`), whole for moments between (`calm`, `rate`, `seed`),
  over the whole screen or one part of it.
- Afterimages (`WPE_Afterimages`, `WPE_COMP_AFTERIMAGES` 38, scene key `afterimages`,
  `wpe.set/get/clear/remove_afterimages`, `wpe.leave_afterimage`): a moving entity leaves tinted copies of its
  whole model behind (skinned pose, hat and sword included) that fade out by themselves, every `interval`
  seconds and `spacing` meters. Dashes, double jumps, finishers and drifts without posing and tweening copies
  by hand.
- `wpe.net_set_accepting(on)`: a host closes its game to new players (a race under way) and opens it again; the
  LAN list shows it (`accepting`), and one refused gets "not accepting players".
- Speed lines: a `speed_lines` post effect draws crisp anime streaks rushing out from a point round the screen's
  edges, the middle left clear (`strength`, color, `lines`, `clear`, `length`, `width_pixels`, `speed`, `seed`),
  over the whole screen or one part of it (`left`, `top`, `right`, `bottom`: a view of a split screen).
- Ropes (`WPE_Rope`, `WPE_COMP_ROPE` 35, scene key `rope`, `wpe.set/get/reset/remove_rope`): a rope, chain
  or lock of hair hanging from an entity, swinging under gravity and the scene's wind (verlet points in
  fixed 1/120 s steps, so frame rates don't change it). Tie its other end to a `target`, or let it `carry`
  an entity on its free end (a lantern on a chain, with an `end_weight`); a `collider` sphere keeps hair off
  a body. Drawn as a lit, camera-facing ribbon shaded round like a tube, narrowing to `width_end`, with an
  optional image tiled along it. Ropes hang and swing in the editor's edit mode too.
- Spring bones (`WPE_SpringBone`, `WPE_COMP_SPRING_BONE` 37, scene key `spring_bone`,
  `wpe.set/get/reset/remove_spring_bone`): a bone (or any entity) swings around the pose its animation gives
  it each frame, like a weight on a spring, so coat tails, hair, ears and tails trail behind runs, flop on
  landings and ruffle in the wind on top of hand-made animation. A damping ratio, air `drag`, gravity, wind
  and a `max_angle` from the pose; only the rotation changes.
- Cloth (`WPE_Cloth`, `WPE_COMP_CLOTH` 36, scene key `cloth`, `wpe.set/get/reset/remove_cloth`): a sheet of
  up to 16 x 16 verlet points pinned to an entity along its top, at its two top corners or along its left
  edge (a flag on a pole), following the entity as it moves and turns (a cape on a bone). Gravity, bending
  `stiffness`, a `collider` sphere, and the scene's wind pushing it by how squarely it meets it, so flags
  ripple and banners billow. Drawn lit on both sides with an optional image stretched over it.
- Coats (mesh keys `coat`, `coat_color`, `coat_mottle`, `coat_shine`, `coat_edge`, `coat_edge_color`,
  `coat_scale`, `coat_from`, `coat_spread`, `coat_inward`; `wpe.set/get_coat`): a second surface (stone by
  default; ice, rust, char) grows over a mesh in the dissolve's noise pattern, mottled and lit as its own matte
  or glossy surface, with a crack or a glowing line along its front. It can grow from a point outward or
  toward it (`spread`, `inward`), so taking it away cracks a statue's stone off from its heart. The look only:
  the shape and the shadow stay.
- `wpe.draw_image(x, y, image, [color], [scale])` and `wpe.image_size(image, [scale])`: an image in the
  scripts' 2D drawing, in order with the rects and text (a logo over streaks drawn before it).
- Lightning arcs (`WPE_Lightning`, `WPE_COMP_LIGHTNING` 34, scene key `lightning`,
  `wpe.set/get/strike/remove_lightning`): a jagged bolt from an entity to a `target` entity or a `tip` point,
  made by splitting the line and pushing the middle aside again and again (`detail`), with `branches` forks
  (some off forks), a new shape every `flicker` seconds, `voltage` for how jagged, bright and wide-glowing,
  `spread` for an end that wanders (sparks reaching out), and `duration` + a strike for chain lightning.
  Drawn as camera-facing ribbons (a white core in a soft glow) through the billboard shader, additive, with
  glow 1 so bloom lights it up; shapes replay from `seed`. C: `wpe_lightning_update` (engine simulation and
  the editor's edit frames), `wpe_lightning_strike`, `wpe_lightning_build`, `wpe_lightning_ends`.
- Dissolve (mesh keys `dissolve`, `dissolve_edge`, `dissolve_color`, `dissolve_scale`;
  `wpe.set_dissolve(entity, amount, {edge, color, scale})`, `wpe.get_dissolve`): a noise pattern eats a mesh
  away, its shadow too, with a glowing (bloom) edge along the cut. The pattern is evened out so the amount is
  about the share eaten, and kept in the space of the entity a script dissolved, so a whole model dissolves
  as one and the holes travel with it. In the material shader (the world-position varying already there) and
  the masked depth program (which now carries the world position). Golden test `dissolve_lightning`.
- Sharing saves: `wpe.list_data(prefix?)` lists the saves there are (sorted), files a player put in the save
  directory included, and `wpe.open_data_folder()` shows that directory in the file manager (false headless), so
  games can let players swap files (ghost laps, levels). `wpe_platform_open_folder` in platform.
- Texture blending: a glTF material can name a second color texture in the engine's `WPE_materials_blend`
  extension (with its own `scale`/`offset` on UV set 0), and the vertex alpha mixes it over the base texture,
  so surfaces fade into each other (asphalt into gravel, gravel into grass) instead of meeting at a seam
  ([assets.md](docs/assets.md#texture-blending-gltf-wpe_materials_blend)). `WPE_Material.blend`/`.blend_texture`;
  on such a material the vertex alpha is the blend weight, not opacity.
- Bloom: a `bloom` post effect (`threshold`, `intensity`, `radius_pixels`) makes what shines bleed light a
  pixel or two into its surroundings. The renderer keeps a glow byte per pixel: emissive light writes it by its
  brightness, and meshes, billboards, particles, trails, marks and slashes take a `glow` (scene key,
  `wpe.set_glow(entity, amount)` over a subtree). With `threshold` below 1, every pixel brighter than it
  blooms too. Fog hides glow with the light.
- Selective post-processing: everything drawn marks its pixels with a post layer (`post_layer` 0..7, scene key,
  `wpe.set_post_layer`), and every effect takes `skip_layers`, a mask of layers whose pixels keep what they were
  before it, so a heat haze or a blur can leave the hero and enemies crisp. `skip_layers`, `glow` and
  `post_layer` are written to scene files only when set (the editor's inspector shows them always).
- Renderer: `WPE_Framebuffer.glow`/`.layer`, `WPE_FragmentInput.glow` (shaders write a pixel's glow),
  `WPE_DrawDesc.post_layer`; post effects read them through `WPE_PostContext.glow`/`.layer`, and
  `WPE_PostEffect.skip_layers` masks any effect.
- Post effects have stable ids: `wpe.add_postfx` returns one (a number over 1000, so it can't be taken for a
  position), `wpe.get_postfx()` lists each effect's `id`, and `wpe.set_postfx`/`remove_postfx` take it
  besides a position or a name. Removing an earlier effect no longer makes a kept handle point at the wrong
  one, and a removed effect's (or an earlier scene's) id raises instead of changing another effect.
  `wpe.postfx_room()` tells how many more fit and `wpe.MAX_POSTFX` is the limit (8).
  **BREAKING** only for scripts that used `add_postfx`'s result as a position (`wpe.get_postfx()[i]`): find
  the effect by its `id` instead. Scripts that only pass it back to `set_postfx`/`remove_postfx` work as before.
- Render interpolation: what the fixed steps move (scripts' `on_fixed_update`, physics, characters,
  navigation agents) is drawn between its poses before and after the frame's last step, so motion is smooth
  at any display rate instead of stepping (on a 144 Hz display a hero running at 60 steps a second moved on
  one frame in two or three; slow motion stepped too). On by default (`"simulation": {"interpolate": true}`
  in project.json); `on_update` sees the drawn poses, so following cameras glide with their targets, while
  fixed steps, physics and everything between frames see the simulated ones. Teleports show at once (moves
  over 100 m/s, turns over 90 degrees, new parents, or `wpe.skip_interpolation(entity)`). Also
  `wpe.set_interpolation`/`get_interpolation`, `wpe_engine_set_interpolation()` and
  `wpe_runtime --no-interpolation` to compare.
- Input replays and recordings: `wpe_runtime --input <file>` plays an input file into the run (keys, pad
  buttons and sticks, text, the mouse; at frames or times; taps, holds, presses), `--record-input <file>`
  writes the run's input as one (docs/runtime.md#input-replays, `engine/input_replay.h`,
  `WPE_RunOptions.input`/`record_input`). Automated tests can play a game through its title screen and menus
  unchanged. Pad events go to simulated gamepads that take the players' slots from real ones.
  `wpe_input_simulate()` feeds single events and `wpe_input_set_observer()` watches them.
- `wpe_export` names the platform the game is for, and warns when a Linux game is named `.exe` (or a Windows
  game isn't).
- Billboards take a `depth_bias` too (`WPE_Billboard.depth_bias`, scene key, `wpe.set_billboard`): a quad
  lying on a road (a headlight's pool of light) wins against the road and the biased layers on it.
- Depth bias (polygon offset): `WPE_RenderState.depth_bias` pulls each pixel's depth toward the viewer by that
  many pixels of the triangle's own depth slope (plus a tiny constant), and meshes have it as `depth_bias`
  (scene key, `wpe.set_depth_bias` for a subtree), so a thin layer lying on a surface (snow or puddles on a
  road) stops flickering through it, even with vertex snapping.
- Marks on the ground (`WPE_Marks`, `WPE_COMP_MARKS` 33, scene key `marks`, `wpe.set/get/clear/remove_marks`):
  an entity leaves a flat strip where it goes while `emitting` (skid marks, tracks in snow), a sample every
  `spacing` meters, `strength` per sample; marks last `lifetime` seconds, then fade over `fade`, in a ring of
  `capacity` samples. Drawn in one batch per component through the billboard shader, before anything else
  see-through. C: `wpe_marks_update` (the engine runs it after trails), `wpe_marks_clear`.
- `wpe.draw_text` and `wpe.text_size` take an optional font (an asset path), so a HUD can mix fonts; the
  script host loads each once and keeps it, like sounds.
- `smooth_materials` (environment key, `WPE_SceneRenderSettings.smooth_materials`): with
  `dither_transparency` on, alpha-blended materials such as a car's windscreen still blend smoothly, while
  see-through meshes (ghosts), billboards and particles keep the PlayStation dither.
- `wpe.find_all(name)`: every entity with a name, not only the first (the lamps along a tunnel).
- Snow cover: a mesh's `snow` (0..1, scene key, `wpe.set_snow` for a subtree) turns its faces that look up
  a slightly blue white in place of their vertex colors, fully on flat ground and not at all on walls, before
  the lighting, so snowy ground keeps its shading, shadows and fog. C: `wpe_snow_cover`, `WPE_SNOW_COLOR`.
- Collision layers: a collider's `layer` (0..31) and `ignore_layers` (scene keys, `wpe.add_collider` options,
  `wpe.set_collision_layer` / `get_collision_layer`, C `wpe_physics_set_collision_layer`). Two colliders touch
  unless either ignores the other's layer, so cars on one layer ignoring it pass through each other but not
  through the walls: ghosts, qualifying laps. Queries can skip layers (`ignore_layers` in the raycast,
  shape cast and overlap options; `WPE_QueryFilter.ignore_layers`).
- Lens flare: the `lens_flare` post effect, the sun shining into the camera as 1990s racing games drew it: a
  glow, a horizontal streak, a chain of tinted hexagon ghosts through the middle of the screen and a wash over
  it all looking straight at the sun. It finds the scene's sun on screen by itself (`WPE_PostCamera.has_sun`,
  `sun_x`, `sun_y`, filled by the engine) and hides behind anything in front of it (depth), flickering
  through trees. C: `wpe_postfx_lens_flare`, and `wpe_scene_sun` for the sun the renderer lights with.
- Reflections: a mesh's `reflection` (0..1; `wpe.set_reflection(entity, amount)` for a subtree) mirrors the
  environment, screen-blended over its lit color, so the sky's bright parts and the sun's glint slide over it
  as it turns: the shine of a PlayStation-era racing car's paint. It mirrors the sky (a panorama sky's image,
  else the sky's gradient colors) unless the environment's `reflection` names an `image` of its own (an
  equirectangular panorama, with `rotation` and `glint`). Lit, not normal-mapped materials only. C:
  `WPE_MeshRenderer.reflection`, `WPE_SceneRenderSettings.reflection`, `wpe_reflection_color`.
- Editor: corner snap (T, the Corner gizmo mode). Drag a corner of the selection's box onto a corner of
  another entity's box and the entity moves so the two meet, as one undo step. Boxes turn and scale with
  their entities, so a flat tile lines up exactly with a sloped one. The `snap_corner` command does the same
  for scripts and agents.
- Split screen: `wpe.set_views({{camera = one, width = 0.5}, {camera = two, x = 0.5, width = 0.5}})` draws up to
  4 views, each from its own camera into its part of the screen, with its own shadows and the environment zones
  round its camera; `wpe.get_views` gives each one's pixels for its HUD. C: `wpe_engine_set_views`,
  `WPE_ScreenView`, `wpe_screen_view_pixels`, and the renderer's `wpe_renderer_set_viewport` (draws map into a
  rectangle of the framebuffer and stay inside it).
- `wpe.set_keyboard_player(player)` / `get_keyboard_player`: hand the keyboard and mouse to another player
  (split screen with one pad and the keyboard). Loading a scene gives it back to the project's player.
- Blob shadows: the `blob_shadow` component drops a soft round shadow straight down from an entity (`radius`,
  `opacity`, `reach`, `softness`, `shrink`, `offset`) onto every mesh below it that receives shadows, shrinking and
  fading as the ground falls away, so a jump shows where it will land. Scripts: `wpe.set_blob_shadow`,
  `get_blob_shadow`, `remove_blob_shadow`; the editor adds it like any component. C: `WPE_BlobShadow`.

### Changed
- Font sheets accept near-magenta separators (red at least E0, green at most 20, blue at least C0, opaque),
  such as #FF00DA from a paint program's palette, not only pure #FF00FF.
- `WPE_COMP_USER_FIRST` is now 48 (was 32): blob shadows took id 32. C code with its own components moves up.
- `.prim` boxes: `faces` colors single faces (`front`, `back`, `left`, `right`, `top`, `bottom`, or `sides`
  for the four upright ones), with an optional `top`-to-`bottom` gradient on upright faces, multiplying the
  color and texture. For side-view ground whose camera-facing front darkens from the lip down.
- `wpe.set_sound_pitch(voice, pitch)` (C: `wpe_audio_set_voice_pitch`): change a playing voice's pitch at once,
  for engine sounds that follow the revs.
- Sun rays: the `sun_rays` post effect, beams of light fanning out from a screen point (which may lie off the
  screen: a sunrise below its edge), screen-blended over the image. Each beam has its own brightness and
  length and can `shimmer`; `angle` sweeps them, `glow` lights the point itself, and with `occlusion` things
  nearer than `occlusion_distance` stand in the light and shadow the beams behind them (a silhouette against
  the dawn). C: `WPE_SunRaysParams`, `wpe_postfx_sun_rays`.
- Clouds: the sky's `clouds` (gradient and panorama skies) lay a layer of drifting clouds on a ceiling above
  the camera, with perspective (big overhead, packed toward the horizon) and parallax as the camera moves.
  They drift with the wind's direction at their own `speed`, their thick parts darken, edges facing the sun
  light up and the sun shines through thin parts. `coverage` (0 none .. 1 overcast), `height`, `scale`,
  `softness`, `opacity`, `speed`, `fade`, `color`, `shade`. Environment zones have a `clouds` part (an
  overcast or stormy area); `wpe.set_sky({clouds = {...}})`. C: `WPE_SkyClouds`, `wpe_sky_clouds_advance`.
- Falling leaves: particle emitters can `tumble` (each particle flips over at its own rate, edge-on and
  back), drift in the scene's `wind` and gusts (as zones make it), `land` at a ground height (`land_y`) and
  lie there, and show a `random_frame` of their sprite sheet each. The sample project has a leaf sheet
  (`sprites/leaves.png`) and the master test scene a leaf emitter. C: `wpe_particles_update_in_wind`.
- Heat haze: the `heat_haze` post effect (the image shimmering as through hot air, ripples rising, stronger
  with distance) and a `heat_haze` part for environment zones, which fades in like the rest of the zone.
- `wpe.set_env_zone_focus(entity)` / `get_env_zone_focus`: zones blend by an entity's position instead of the
  camera's, for side-scrollers whose camera stays meters away from the player (C:
  `wpe_engine_set_env_zone_focus`).
- Environment zones (`env_zone`, component 31): a box or sphere that gives an area its own look. Around the
  camera, zones blend their ambient light, distance fog, height fog, sky colors, a sun tint, a color grade and
  the wind over the scene's, fading in over a `blend` distance outside the shape; `priority` orders overlapping
  ones and `strength` fades a zone (`wpe.set_env_zone`, `wpe.get_env_zone` with the zone's current `weight`).
  The editor outlines the selected zone and its blend distance.
- Height fog (ground mist): the environment's `height_fog` (`density`, `height`, `falloff`, `color`), the mist
  along the line of sight, so it pools in low places seen from above and fills the view from inside. It covers
  meshes, billboards, particles and the sky. `wpe.set_height_fog` / `get_height_fog`.
- Color grading with lookup tables: the environment's `grade` (`lut`, `strength`) maps every color of the frame
  through a LUT image (an N*N by N strip), before the post effects; zones' grades cross-fade with it.
  `wpe.set_color_grade` / `get_color_grade`. The editor's **Write a neutral LUT** (Environment panel) and the
  `neutral_lut` command write a neutral table to grade in an image editor. The sample project has three
  (`luts/neutral.png`, `forge.png`, `crypt.png`), and the master test scene uses them with a mist zone.
- Multi-selection in the editor: Ctrl+click (toggle) and Shift+click (add) in the viewport and the hierarchy,
  Shift+click ranges in the hierarchy, and box selection by dragging over empty space in the 3D view. The
  gizmo moves, rotates (around the primary selection) and scales every selected entity in one undo step, and
  duplicate and delete (Ctrl+D, Del, the menus) take the whole selection. Commands: `select` takes `add`,
  `toggle` and `ids` and answers with the selection; `duplicate_entity` and `delete_entity` take `ids`;
  `status` lists `selected`. C: `wpe_editor_selected`, `wpe_editor_is_selected`.
- Dragging a selected row in the editor's hierarchy reparents the whole selection (onto an entity, before or
  after a child, or to the roots), keeping the rows' order, as one undo step. `set_parent` takes `ids`.
- Several clip planes at once: `wpe.set_clip_planes(entity, {{point, normal}, ...}, [cap_color])` cuts a model
  along up to three planes, drawing only what is in front of all of them (a wedge or a chunk), so a body can be
  diced into pieces (one copy per piece) and not only halved. C: `WPE_MeshRenderer.clip_point`/`clip_normal`
  are arrays of `WPE_MAX_CLIP_PLANES`; `WPE_MaterialUniforms.clip_planes`/`clip_plane_count`.
- `wpe.set_sound_volume(voice, volume, [seconds])` fades a playing voice to a new volume from wherever it is
  (an ambience fading in and out). C: `wpe_audio_set_voice_volume`.
- Particle flutter: an emitter's `flutter` (units per second) and `flutter_rate` (sways per second) make each
  particle drift back and forth sideways from its own start, like snowflakes or leaves, without changing its
  velocity (streaks and drag ignore it). Scene files, the editor and `wpe.set_particles`/`get_particles`. C:
  `WPE_ParticleEmitter.flutter`, `flutter_rate`.
- `cracks`' `slide_pixels` takes -64..64 (was 0..32): negative swaps which side of a cut goes which way, and
  larger slides split the screen further (the Nightfall special's crack drifting apart and snapping).
- Muffled sound: `wpe.set_lowpass(bus, hz)` / `wpe.get_lowpass(bus)` put a bus through a steep low-pass filter
  (0: off; the master bus sets every bus), for under water or behind walls; a scene load turns it off. C:
  `wpe_audio_set_lowpass`, `wpe_audio_lowpass`.
- An `underwater` post effect: below a water line on screen (and between its sides) the image is tinted
  toward the water's color, more and darker deeper below the line, distant things fading into the water
  by depth (murk) while near ones stay clear, rows swaying sideways and the line itself waving and glowing.
  Just below the line the image ripples, light shafts lean down from it and caustics shimmer, fading
  with depth. It animates on game time. Scene files, scripts and the editor. C: `WPE_UnderwaterParams`,
  `wpe_postfx_underwater`, `WPE_POSTFX_UNDERWATER`, `wpe_postfx_advance` (moves effects' clocks).
- Particle bursts and attractors: an emitter's `outward` sends each particle away from the emitter's origin
  through where it appeared (a `"disk_edge"` ring bursts out like a shockwave); a new `"sphere_edge"` shape
  spawns on a sphere's surface; `attractor` (a point in the emitter's space), `attraction` (pull, negative
  pushes) and `attractor_radius` (particles reaching it die) suck particles in for charge-ups or blow them
  away. Scene files, the editor and `wpe.set_particles`/`get_particles`. C: `WPE_ParticleEmitter.outward`,
  `attractor`, `attraction`, `attractor_radius`, `WPE_PARTICLES_SPHERE_EDGE`.
- Particle spawn shapes `"hemisphere"` (the upper half of the sphere), `"disk"` (on a disk in the XZ
  plane), `"disk_edge"` (a ring), `"line"` (along X) and `"curve"`: a cubic Bezier through the emitter's
  `curve` (four points, like a slash's `points`), spawning evenly along its length, so sparks can follow a
  slash's arc. Scene files, the editor, and `wpe.set_particles`/`get_particles`, which now take `shape`,
  `shape_size` and `curve` too. C: `WPE_PARTICLES_HEMISPHERE`/`DISK`/`DISK_EDGE`/`LINE`/`CURVE`,
  `WPE_ParticleEmitter.curve`.
- Camera punches: `wpe.shake`'s `kick` (a vector) throws the entity along it and springs back with a small
  overshoot, so a hit can knock the view away from it; `wpe.set_fov`/`get_fov` change a camera's field of view
  (a zoom punch). C: `WPE_ShakeParams.kick`.
- Weather from scripts: `wpe.set_fog`/`get_fog`, `set_ambient`/`get_ambient`, `set_sky`/`get_sky` (colors and
  sun disc) and `set_wind`/`get_wind` change the scene's environment while playing (colors are vectors, so
  they ease with `wpe.tween_value`), until the scene is loaded again.
- Particle streaks: an emitter's `stretch` (seconds; scene files, the editor and `wpe.set_particles`) draws
  each particle along its motion, `size` wide and as long as the distance it covers in that time, the
  image's top at the head: rain, sparks, blown sand. C: `WPE_ParticleEmitter.stretch`.
- A mesh's `texture_offset` (`[u, v]` in texture repeats, scene files and the editor's inspector) shifts
  every texture of the mesh, to line up world-tiled `.prim` textures across neighbouring pieces. C:
  `WPE_MeshRenderer.texture_offset` (added to the runtime `uv_offset` that `uv_scroll` moves).
- Wind: meshes sway in the scene's wind (grass, leaves, flags). A mesh's `wind` (0..; 0 still) sets how much,
  each vertex by its height within its whole model (squared, so bases stay put and tips bend; a tree's
  trunk and leaves, separate meshes in one file, sway together); the scene's
  environment `wind` sets the `direction`, `strength` (meters at the top), gusts rolling across the world
  (`gust_speed`, `gust_size`) and a `flutter`. It moves vertices in the vertex shader, shadows included, and
  runs on game time (and while editing). C: `WPE_MeshRenderer.wind`, `WPE_SceneRenderSettings.wind`
  (`WPE_WindSettings`, `wpe_wind_default`, `wpe_wind_advance`), `wpe_wind_offset`; models record each
  mesh's model-space height (`WPE_Mesh.model_y`) and their height range (`WPE_Model.min_y`/`max_y`).
- Textured `.prim` shapes with world-space tiling: `texture` (an image), `tile` (meters per repeat, 1),
  `tile_space` (`"world"`: seamless across neighbouring pieces; `"object"`: moves with the shape) and `filter`
  (`"nearest"` for pixel art). Each face is box-mapped along the axis it faces, so a scaled box repeats its
  texture instead of stretching it: big boxes block out a level instead of many small cubes. C:
  `WPE_Material.uv_projection`/`.uv_tile` (`WPE_UvProjection`: any mesh's material can use it),
  `wpe_model_load_primitive` (`wpe_model_parse_primitive` with a VFS for the image).
- `wpe.get_scene()`: the scene file the world was loaded from, also while the editor plays its open scene (so
  scripts can key what a level remembers by it). C: `WPE_ScriptApp.scene_name`, `wpe_engine_set_scene_name`.
- Straight shockwaves: a `shockwave` effect's `length` (a fraction of the screen height) and `angle` (radians)
  turn its center into a line, so the wave spreads out from both sides of a cut, rounded at its ends (0, the
  default, is the round ring as before). C: `WPE_ShockwaveParams.length`, `.angle`.
- A `ui` audio bus (`wpe.BUS_UI`, `WPE_AUDIO_BUS_UI`, scene `bus: "ui"`, project `audio.ui`) for menu sounds: it
  keeps its speed, so its sounds play while the game is paused (on the effects bus they waited for the game to
  run again, then all played at once).
- The `acrylic` post effect: frosted glass behind menus (blur, saturation, a tint, a still grain), all scaled
  by `strength` so it fades in. C: `WPE_AcrylicParams`, `wpe_postfx_acrylic`.
- The `black_hole` post effect: the image pulled in and swirled around a screen point, a black event horizon
  and a glowing ring at its edge (`radius`, `reach`, `pull_pixels`, `swirl`, `darkness`, `ring_pixels`, ring
  color). C: `WPE_BlackHoleParams`, `wpe_postfx_black_hole`.
- `wpe.set_clip_plane(entity, [point, normal, [cap_color]])`: cuts every mesh in a subtree along a plane, drawing
  (and shadowing) only the side the normal points to. The plane is kept in the entity's space, so it moves with
  it; a cap color draws the back faces seen through the cut flat, so a cut body looks solid. Two copies of a
  model clipped with opposite normals make a body cut in half. C: `WPE_MeshRenderer.clip_space`, `clip_point`,
  `clip_normal`, `cap_color`.
- Asset hot reload: models, images and sounds whose files changed on disk are loaded again. The editor checks
  when play starts (so a new export shows up without restarting the editor, including models scripts
  instantiate) and, with hot reload on, twice a second, rebuilding the scene in edit mode (not an edit; the
  editor camera stays); `reload_assets` command; the View menu's toggle is now "Reload changed scripts and
  assets". `wpe_runtime --watch` reloads them too, for what the game makes afterwards. C:
  `wpe_asset_manager_reload_changed` (a changed file loads into a fresh asset that takes over the cache, the
  old one stays valid for its holders; a broken file keeps the old one), `wpe_asset_is_outdated`,
  `wpe_script_host_refresh_assets`, `wpe_engine_reload_changed_assets`.

### Changed
- The editor's Duplicate (Ctrl+D, `duplicate_entity`) copies the entity with all its children, as saving and
  loading them would: prefab instances inside stay linked with their overrides, and references between the
  copied entities (a trail's ends...) point at the copies. Before, only the entity itself was copied. C:
  `wpe_scene_duplicate`.
- `wpe.shake` (`wpe_game_feel_shake`) no longer lets a weaker shake replace a stronger one still running: the
  new one is ignored while what's left of the running shake moves and turns at least as far. Before, a sword
  hit's small shake right after the enemy's own killing-blow shake cut the big one to nothing.
- A slash's `length` goes up to 16 (was at most 1): above 1 the whole curve shows from 1/(1 + length) of the
  sweep until length/(1 + length), so a crescent can fly whole (drawn in quickly, let go at the end).

### Fixed
- A prefab a script instantiated had no physics body until the next physics step, so `wpe.get_velocity` and
  the other body functions raised "has no rigid body" on it. A script started in a frame without a fixed step
  (common on fast displays) ran its first `on_fixed_update` before that step. `wpe.instantiate` now makes the
  instance's bodies at once, at the position given, as `wpe.add_rigidbody` does.
- `wpe.set_sound_volume` (`wpe_audio_set_voice_volume`) turning a voice up past the volume it was played at:
  miniaudio's fader clips before the voice's own volume applies, so the sound came out clipped and near its
  starting volume, or dropped out when set every frame. A louder volume now becomes the voice's base.
- Saving a scene with a prefab instance under a parent logged a false warning that the instance's root "was
  moved within it".
- The editor camera jumped back to its starting view whenever the scene was rebuilt from a snapshot (undo,
  redo, stopping play, saving a prefab with other instances); it now stays where it was.
- `wpe.emit_particles` (`wpe_particles_emit`) on a world-space emitter moved in the same frame emitted from
  where the emitter was at the last transform update (the scene origin for one never moved before), not where
  it is now: a script placing a puff and emitting it at once got it in the wrong place.

### Added
- `wpe.set_shadows(entity, {cast, receive})`: whether every mesh in a subtree casts the sun's shadow and is
  darkened by it (`WPE_MeshRenderer.cast_shadows`/`receive_shadows`, until now only from scene files), for
  models made in code such as effects attached to a character.
- Character resizing with a headroom check (crouching, rolling into a ball): `wpe.character_fits(entity,
  [{radius, height, offset}])` tells whether the capsule would fit where the character stands with that size,
  and `wpe.resize_character(entity, {radius, height, offset})` changes it only when it does (shrinking inside
  the current capsule always works), returning whether it did. Resting on the ground or against a wall still
  fits; static and kinematic colliders and other characters block, dynamic bodies and triggers don't. C:
  `wpe_character_fits`, `wpe_character_resize`.
- PS1-style vertex snapping: the scene environment's `vertex_snap` (pixels, 0..64; 0 = off, the default, not
  written then) rounds every mesh and billboard vertex's screen position to a grid that coarse, so geometry
  wobbles as it or the camera moves (1 is the PlayStation's whole pixels). Scripts switch it with
  `wpe.set_vertex_snap(pixels)`/`wpe.get_vertex_snap()`. Renderer: `WPE_DrawDesc.vertex_snap`;
  `WPE_SceneRenderSettings.vertex_snap`. Shadow maps, the sky, debug lines and 2D drawing are not snapped.
- PS1-style affine texture mapping: the scene environment's `affine_textures` (default false, not written then)
  interpolates mesh texture coordinates linearly in screen space, so textures bend and swim across large
  triangles seen at an angle; lighting, fog and other varyings stay perspective-correct, and texture LOD uses
  the affine UV's exact derivatives. Subdivision reduces the warping (levels 0 shows it fully). Scripts:
  `wpe.set_affine_textures(on)`/`wpe.get_affine_textures()`. Renderer: `WPE_DrawDesc.affine_textures`
  (the program's `uv_varying` pair, for programs with `uv_derivatives`).
- Animation layers: a second animation over one bone's subtree (an upper body firing while the legs run,
  jump or crouch), blended over the base animation with its own fade in and out. Scripts:
  `wpe.play_layer(entity, animation, bone, [loop], [fade])`, `wpe.stop_layer(entity, [fade])` and
  `wpe.get_layer(entity)`. Bones outside the subtree, and those in it the layer doesn't key, follow the base
  animation; a non-looping layer holds its last pose until stopped; while a layer is on, the base pose is
  written every update even when the base animation is paused. C: `wpe_animator_play_layer`,
  `wpe_animator_stop_layer`, the `WPE_Animator.layer_*` fields and `wpe_model_find_node`.
- Mesh overlay and transparency for game code: `wpe.set_overlay(entity, color)` lays a color over every mesh
  in a subtree by the color's alpha (hit flashes, afterimage tints), `wpe.set_transparency(entity, amount)`
  fades them (dithered with the scene's `dither_transparency`, else alpha-blended while still writing depth;
  faded meshes cast no shadow). `WPE_MeshRenderer.overlay`/`transparency`, runtime only (not in scene files).

### Changed
- `wpe.instantiate` gives a prefab root written without a `"transform"` one (at the origin, or at the position
  given), instead of leaving an entity that `position` and `wpe.set_position` couldn't place.
- UI focus navigation compares the buttons' edges, not their centers: only buttons wholly past the focused one's
  edge in the pressed direction count, and those in line with it come first. In a list whose rows put their
  buttons in different places (sliders in the middle, toggles at the end), up and down now go row by row,
  where they could skip a row or jump to the wrong one, and left and right no longer jump to another row.
- Development now also happens on Linux (PikaOS: system GCC 16, Ninja, CMake 4); all tests pass there.
  CLAUDE.md lists both toolchains and the packages SDL3 needs on Linux for windows and sound (the CI list plus
  `pkgconf libwayland-bin libpipewire-0.3-dev`).
- Builds compile through ccache when it is installed (`WPE_USE_CCACHE`, on by default), with precompiled
  headers off so that SDL3's compiles are cached too: a rebuild from a clean tree takes about 1 s instead of 20.

### Fixed
- Skinned meshes scaled by a negative amount on one axis (a character flipped sprite-style to face the other
  way) drew inside out: the culled face flipped for mirrored static meshes but not for skinned ones, whose
  mirroring now comes from their joints. Their shadows too.
- Animations: bones a clip has no keys for are at the model's rest pose while it plays (crossfades blend them
  between rest and the clip that keys them). They used to keep whatever pose an earlier clip left, so a model
  whose idle doesn't key the hands (Blockbench, and other exporters, key only the bones a clip moves) showed
  its jump's hands in idle after jumping, while `model_viewer`, playing one clip, looked right.

### Added
- `wpe.set_unlit(entity, bool)`: draws every mesh in the entity's subtree unlit (or lit again), the mesh's
  `unlit` setting for models instantiated by scripts, such as a player with a hat on a socket.
- `model_viewer --attach NODE=model.glb` shows another model held by a bone or socket, the way a game parents it
  there, so a sword's grip can be checked from any angle (`--yaw`, `--pitch`, `--time`) without running the game.
  Up to 8 per run; a mistyped node lists the names the model has.
- `model_viewer --animation NAME` plays a chosen clip, by name or number; without a match it lists the model's clips.
- `model_viewer --unlit` draws the model and its attachments unlit, as a game's `wpe.set_unlit` does.
- Display options for settings screens: `wpe.set_display({fullscreen, scaling, scale, vsync})` applies them at
  once and saves them for the player (`wpe.display.json` beside the bindings), and `wpe.get_display()` reads
  them, with `max_scale` (the largest window size that fits the desktop) and `window` (false in the editor's
  play mode and headless runs, where they are kept but not applied). The runtime opens the window as the player
  left it, so a fullscreen player never sees a window first. Alt+Enter switches fullscreen (project
  `display.alt_enter`, default true); the game never sees that key press, and the choice is saved. In C:
  `wpe_engine_display` / `wpe_engine_set_display` / `wpe_engine_load_display`, `WPE_EngineDesc.player_display`,
  `wpe_engine_window`, and the window's `wpe_window_set_fullscreen` / `_is_fullscreen` / `_set_size` /
  `_set_scaling` / `_set_vsync` / `_desktop_size`.
- Text shadows and outlines: a UI text's `shadow_color` + `shadow_offset` (a drop shadow, in font pixels
  times the text's scale) and `outline_color` + `outline_width` (0..4 font pixels). Alpha 0 turns each off,
  which is the default. Shown in the editor's inspector; scripts use `wpe.set_text_style(entity, {...})` /
  `wpe.get_text_style(entity)`. The shadow is of the outlined text, and button tints apply to both effects.
  Text fields draw their text without them.
- Child order (the UI's drawing order) can be changed: in the editor's Hierarchy, drag onto the top or bottom
  edge of a child to place before or after it, or use Move up / down / to first / to last in the right-click
  menu; the `set_sibling_index` command and an `index` for `set_parent`; scripts' `wpe.get_sibling_index` /
  `wpe.set_sibling_index` (1-based); in C `wpe_scene_sibling_index` / `wpe_scene_set_sibling_index`. Roots
  keep their creation order (put them under a common parent to order them).
- `on_focus` / `on_blur` script callbacks on UI buttons, whatever moved the focus (mouse, navigation,
  `wpe.ui_focus`, the focused button hidden, disabled or destroyed): `on_blur` on the old one, then `on_focus`
  on the new one, before `on_click`. In C, `wpe_ui_focus_change`. The editor's `ui` script template has them.
- UI images at their own size: the inspector's **Image size** (and **2x**, **3x**) buttons on a sprite, the
  `fit_ui_image` editor command, `wpe.ui_fit_image(entity, [scale])`, and in C `wpe_ui_fit_image` /
  `wpe_ui_fit_image_rect`. The element takes its image's (or `source` region's) size times the scale,
  centered where it was, with its anchors in one point (the size stays on any screen) and its corners on whole
  pixels (crisp).
- `display.scaling` in project.json (`WPE_WindowDesc.scaling`, `WPE_WindowScaling`), how the game's image
  fills the window or screen: `"integer"` (whole multiples only, with a border around the rest, so every game
  pixel is the same size on screen; at fractional scales, such as a maximized window, nearest filtering made
  some pixels wider and thin diagonals and text looked uneven), `"fit"` (the old behaviour: as large as fits,
  keeping the aspect ratio) or `"stretch"` (fills it all, distorted). With `"integer"`, a window smaller than
  the resolution still shrinks the image. The editor's viewport scales by whole multiples for `"integer"` and
  places the image on whole pixels either way. **`"integer"` is the default**, for projects without the key
  too. Fullscreen is documented as what it always was: borderless on the desktop's mode, never exclusive.

### Fixed
- The editor's 2D view: the label beside the mouse while moving or resizing a UI element always read
  "0, 0  0 x 0"; it shows the element's place and size again.
- Hidden files and folders (names starting with a dot: `.git/`, `.claude/`, `.vscode/`, `.gitignore`) are no
  longer game assets: the editor doesn't list them, `wpe_pak` / `wpe_export` leave them out of archives without
  warnings, and they don't load. Before, a game folder's `.git` history (and, since 1.0.0, its Claude skill)
  went into exported games. **BREAKING** for asset paths with a segment starting with a dot (rename them).
- `wpe.ui_focus` (and `wpe_ui_focus`) on a button in a menu just shown with `wpe.set_ui_visible` failed until
  the next frame's layout, so a script that showed a menu and focused its first entry left nothing focused. It
  now checks the elements' visibility as it is.

## [1.0.0] - 2026-11-04

The first release: a C23 software-rasterizer engine for Windows and Linux with scenes, glTF models and
skinned animation, lighting and post-processing, Luau scripting, Box3D physics, audio, `.pak` archives,
export to a standalone game, input with rebinding, an editor driven by people and agents alike, LAN
multiplayer, navigation, a profiler, nine game templates, and a Claude skill that ships with every project.
Everything below, down to the first milestone, is in it.

### Added (v1.0: the Claude skill in game projects)
- New projects (`wpe_editor <dir> --init`, `wpe_project_create`) get the `willpowerengine` Claude skill in
  `.claude/skills/willpowerengine/`, with `references/` holding the docs it points to (scripting, scenes,
  runtime, editor, navigation, networking, assets), so Claude can help with a game outside the engine's
  repository. The skill and docs are embedded at build time (`cmake/WpeEmbedSkill.cmake`); the copy's links
  point at its references, and its front matter records `engine_version` and `skill_id` (a hash of the
  content), so it always matches the engine that wrote it. Line endings are LF on every platform.
- Refreshing after an engine update: `wpe_editor <project> --update-skill`, the `update_skill` command, or
  File > Update Claude skill (replaces the skill's files, removes ones the new copy lacks). The editor warns
  when a project's copy is from another build. C: `wpe_project_install_skill`, `wpe_project_skill_status`,
  `wpe_project_skill_id`.
- SKILL.md reads right in both places: template paths are explained for game projects (make a scratch copy
  with `--init --template`), and a section says how the copy is kept current.

### Added (v1.0: the dialogue template)
- `dialogue` template: a village square on the third-person player and camera, with three villagers who
  turn to you and show the interact prompt for the device last used, and a dialogue box that types their
  lines with voice blips on the voice bus (the music ducks under them) and offers choices (keys, pad, mouse).
- Conversations as data (`dialogues/*.luau`): nodes with pages of text, choices, `when`/`unless` conditions
  on story flags, and `set`/`clear`/`event` effects, checked when a villager starts (mistakes name the node).
  The runner (`scripts/lib/conversation.luau`) keeps no drawing state; story flags in
  `scripts/lib/story.luau` (optionally saved). A small quest (Maren's ring) shows branching, flags and
  events; `scripts/quest.luau` shows the goal.
- `scripts/lib/states.luau`: a reusable state machine for characters (states as tables of
  `enter`/`exit`/`update`/`fixed_update`/event functions, transitions by returning a state's name,
  `States.extend` for shared behaviour, `push`/`pop` for interruptions, a loop guard). The villagers use it.
- Generated sounds: a voice blip, a quest jingle and a village music loop.

### Changed
- The `platformer` hero's movement runs on the same state machine (`scripts/lib/states.luau`): `idle`/`run`
  extend a shared `grounded` state, `jump`/`fall` an `airborne` one, plus `respawn` (a short pause at the
  checkpoint when hurt) and `finished`. Same feel (jump buffer, coyote time, jump cut, squash and stretch);
  `show_state` in the inspector draws the state over the hero.

### Added (v1.0: the profiler)
- `wpe_runtime --profile` shows a profiler in the top-right corner: the engine's stages (input, network, ui,
  scripts (fixed), navigation, physics, scripts (update), animation, effects, transforms, audio, render, post
  effects, overlay, present, scene loads, other) and the costliest scripts and script sections, as bars of
  their averages (about half a second) with a tick at the recent peak.
- Scripts are timed per file: callbacks, `wpe.send` and `wpe.broadcast` receivers, timers and tweens; a call
  into another script counts for that one. Their own sections: `wpe.profile_begin(name)` /
  `wpe.profile_end()`. `wpe.show_profiler(shown)`, `wpe.get_profile()` (for in-game debug screens).
- C: `wpe_engine_set_profiling`, `wpe_engine_profile` (`WPE_ProfileEntry` in `core/profile.h`),
  `WPE_EngineDebugDraw.profiler`; `wpe_script_host_set_profiling`, `wpe_script_host_take_profile`.
- The editor's Performance panel lists the same stages, scripts and sections with bars, averages and peaks.

### Added (v1.0: music position and ducking)
- Music position: `wpe.music_position()`, `wpe.music_length()` and `wpe.seek_music(seconds)` (C:
  `wpe_audio_music_position`, `_music_length`, `_seek_music`), in the track's own seconds; a seek counts at
  once, past the end clamps to the end, a looping track starts over at 0.
- Ducking: the music fades down while a ducking sound plays and comes back after the last one ends. Sounds on
  the new voice bus always duck; others do with `duck = true` (`wpe.play_sound`, `wpe.add_audio_source`, the
  scene key `duck`, `WPE_AudioPlayDesc.duck`, `WPE_AudioSource.duck`). `wpe.set_ducking({volume, attack,
  release})` / `wpe.get_ducking()` (C: `wpe_audio_set_ducking`, `wpe_audio_ducked`); defaults 0.35, 0.15 s and
  0.6 s, set per project with `duck_volume`, `duck_attack`, `duck_release` in `audio`.
- A voice bus for dialogue (`WPE_AUDIO_BUS_VOICE`, `wpe.BUS_VOICE`, scene bus `"voice"`, project volume
  `voice`): its own volume, ducks the music, and keeps its speed in slow motion.

### Added (v1.0: input rebinding and device prompts)
- Rebinding: `wpe.get_bindings(action, [defaults])`, `wpe.set_bindings(action, list)`,
  `wpe.reset_bindings([action])`, `wpe.input_actions()`. Bindings are tables in the project file's schema.
  Each change is saved for the player (`wpe.bindings.json` in the save directory, only the actions that
  differ from the project's); the runtime applies the file at startup and the editor when play starts
  (stopping puts the project's bindings back). Reading it never creates the save directory.
- Listening for a binding: `wpe.listen_binding([device], [player])` catches the next key, mouse button, pad
  button, trigger or stick direction (things held when it starts must be let go first), and
  `wpe.heard_binding()` hands it over once. The input heard is swallowed: neither its press nor its release
  reaches actions, the UI or the key functions. `wpe.stop_listening`, `wpe.is_listening`.
- Device prompts: `wpe.input_device([player])` (keyboard or gamepad, used last, plus the pad's style: xbox,
  playstation, nintendo, generic), `wpe.action_prompt(action, [player], [direction])` (the label and binding
  to show: "Space", "A", "Cross", "L Stick"), `wpe.binding_label(binding, [style])`. Key labels follow the
  player's keyboard layout.
- C: `wpe_input_set_bindings`, `_reset_bindings`, `_action_default`, `_binding_equal`, `_listen`,
  `_take_heard`, `_last_device`, `_gamepad_style`, `_action_prompt`, `_binding_label`;
  `wpe_bindings_parse` / `wpe_bindings_write`; `wpe_engine_load_bindings`;
  `wpe_platform_find_save_directory` (finds without creating).
- `platformer` template: a pause menu (Esc / Start) with a controls screen (keyboard and gamepad columns,
  swapping a key with the row that had it, reset to defaults), and HUD hints that show the keys or buttons
  of the device last used.

### Added (v1.0: UI text fields)
- Text fields: a `text_input` component (with a `button`) the player types in, with a cursor, selection
  (mouse drag, Shift), word moves (Ctrl), the clipboard (Ctrl+A/C/X/V), a placeholder, a password mode,
  `max_length` and filters (`digits`, `number`, `name`, `address`). Every change calls `on_change(text)`,
  Return calls `on_submit(text)`, Escape restores the text from before editing. ASCII only (bitmap fonts).
- While a field edits, keys type instead of driving input actions, and the window composes text (keyboard
  layout, IME). A key still held when typing ends (the Return that submitted) waits for its release before
  it drives actions again.
- Scripts: `wpe.ui_value` reads and sets a field's text; `wpe.ui_edit(field | nil)` and `wpe.ui_editing()`.
- Input: `wpe_input_text`, `wpe_input_key_typed` (presses plus key repeats), `wpe_input_set_keyboard_actions`;
  the key codes `WPE_KEY_HOME`, `_DELETE`, `_END`, `_KP_ENTER`. Platform: `wpe_clipboard_set_text`, `wpe_clipboard_text`.
- Editor: **+ Entity > Text field**, and `text_input` in Add component.

### Changed
- `racing_online`'s menu types the host's address and the player's name in text fields instead of scanning
  keys (any keyboard layout works now; Return on the row types, Return again joins or keeps the name).
### Added (templates: the shooter)
- `shooter` template: a first-person shooter to build on. A gun model in front of the camera
  (`scripts/gun.luau`) shooting rays from the screen's center, with a muzzle flash and light, recoil and
  view kick, walking bob, a magazine with reloading, impact sparks, a crosshair with a hit marker, and a
  pull-back near walls. Targets take damage through `on_shot`; three training dummies wander with the
  navigation system, topple when shot and get back up. Generated sounds to replace.

### Fixed
- Log lines go to stderr in one write. On Windows stderr is unbuffered, so lines from processes sharing a
  pipe interleaved mid-line (a flaky `tools_network_cli` failure on Windows Release).

### Added (Milestone 12: navigation, phase 5: the stealth template)
- `stealth` template: get past three guards to the exit. Guards (`scripts/guard.luau`) walk with the
  navigation system: they patrol routes (entities whose children are the points), see in a cone with a
  line-of-sight ray, grow suspicious (`?` with a bar) and then chase (`!`), call nearby guards, lose track
  and search around where they last saw you, and go back to their routes. The player is heard sprinting
  and landing (`on_noise` broadcasts). `scripts/game.luau` shows the goal and the guards' alertness and
  starts over when you are caught or escape. A pushable crate is a nav obstacle.
- `third_person` template: a villager that wanders around on its own (`scripts/wanderer.luau`, a nav
  agent walking to random reachable spots near its home).
- docs/navigation.md: a walkthrough of the stealth template; docs/runtime.md lists it.
- A `willpowerengine` agent skill (`.claude/skills/willpowerengine/SKILL.md`): the engine's workflow and
  pitfalls, and the generic game-dev skills (game AI, cameras, game feel, input, UI, saving...) mapped to
  its API and templates.

### Added (Milestone 12: navigation, phase 4: the editor)
- View > Navigation (N): the grid, agents' footprints and ways ahead, obstacles' boxes and the cells they
  close, in edit and play mode. In edit mode the grid is rebuilt a moment after the edits stop, and
  obstacles carve as they are moved. The menu shows the grid's cells and islands, and has **Rebuild
  navigation**, **Test a path...** (click a start and a goal in the viewport) and **Clear the test path**.
- Commands `nav_info`, `nav_rebuild` and `nav_path` (a path on the grid, drawn in the viewport until
  cleared); `set_view`'s `navigation`.
- `nav_agent` and `nav_obstacle` in the inspector's Add component list (and `list_entities`); the
  Environment panel lists every navigation setting.
- `WPE_EngineDebugDraw.extra_lines`: a tool's own lines drawn with the overlays. `wpe_nav_system_refresh`
  carves obstacles without moving agents. The navigation overlay draws agents' footprints and obstacles'
  boxes.

### Changed
- `wpe_scene_write_environment` (the editor's environment, `get_environment`) includes every navigation
  setting; scene files still only save the ones that differ from the defaults.

### Added (Milestone 12: navigation, phase 3: agents, obstacles and the Luau API)
- Navigation agents (`WPE_NavAgent`, component 28, scene key `nav_agent`): entities that walk to a
  destination or after another entity by themselves. They plan around walls and obstacles, slow down
  on arrival, sidestep each other and turn to face their way. With a character controller they walk
  through it (with gravity); without one they move along the floor. An unreachable destination is
  walked to as near as possible. Run by `WPE_NavSystem` (`navigation/nav_agents.h`), which the engine
  steps in every fixed step before physics.
- Obstacles (`WPE_NavObstacle`, component 29, scene key `nav_obstacle`): moving boxes whose cells close
  to paths wherever they go (`WPE_NavBlockers` in `nav_path.h`, also usable by paths, straight lines and
  flow fields from C). Agents whose way gets blocked plan again; one caught inside walks out.
- Script callbacks `on_nav_arrived` and `on_nav_failed`, and the Luau API: `wpe.add_nav_agent`,
  `remove_nav_agent`, `get_nav_agent`, `nav_move_to`, `nav_follow`, `nav_stop`, `nav_state`,
  `nav_path`, `add_nav_obstacle`, `remove_nav_obstacle`, `nav_find_path`, `nav_nearest`,
  `nav_can_walk`, `nav_reachable` and `nav_random_point`.
- The navigation overlay also shows agents' ways ahead and closed cells. `wpe_engine_navigation`.
- docs/navigation.md: a guide to navigation, from how the grid is built to agents, obstacles and the C API.
- The master test scene has a patrolling guard (`scripts/nav_guard.luau`) and an obstacle; the API tour
  covers every navigation function.

### Changed
- `wpe_nav_flow_build` takes the blocked cells to route around (NULL for none).

### Added (Milestone 12: navigation, phase 2: pathfinding)
- `navigation/nav_path.h`: finding the way on a nav grid.
  - `wpe_nav_grid_nearest` (the nearest walkable point within limits), `wpe_nav_grid_reachable`
    (same island, O(1)) and `wpe_nav_grid_line_walkable` (a straight walk, following floors up and
    down, never squeezing past a wall's corner).
  - `wpe_nav_find_path`: A* over straight and diagonal moves (diagonals only where both ways around
    the corner are open), pulled straight into corner points. Start and goal snap onto the walkable
    area within `search_radius`; `allow_partial` returns the way to the reachable point nearest an
    unreachable goal; `max_visited` bounds the work; `raw` keeps the cell centers. Searches run in a
    reusable `WPE_NavQuery` and don't allocate once warmed up; results are deterministic.
  - Flow fields (`WPE_NavFlowField`): walking distances from every cell to the nearest of several
    goals in one pass, the next cell toward them, and `wpe_nav_flow_direction` for steering many
    agents at once.
- `stress_navigation`: A* checked against Dijkstra on a random 100 x 100 m maze, every move and
  smoothed segment checked walkable, and Release performance budgets.

### Changed
- Nav grids are limited to 65535 columns along either axis, and keep each cell's column.

### Added (Milestone 12: navigation, phase 1: the nav grid)
- New `navigation` module (`navigation/navigation.h`): a 2.5D, multi-layer grid of where a character
  of a given size can stand and walk, built from triangles. Our own design, not Recast: triangles
  are rasterized into solid spans per column, walkable span tops with headroom become cells, cells
  link to neighbors within a step, cells too close to an edge for the agent's radius are eroded away,
  and connected areas are numbered as islands. Floors stack (the ground under a bridge and the deck
  are two cells of one column).
- `wpe_nav_geometry_add_colliders`: the triangles of a world's static colliders (boxes, spheres,
  capsules, convex and mesh colliders), sized exactly as physics builds them; triggers and moving
  bodies are left out. `wpe_nav_grid_build_from_world` does both steps.
- Queries: `wpe_nav_grid_info`, `wpe_nav_grid_cell` (position, ceiling, layer, island, linked
  neighbors) and `wpe_nav_grid_find_cell` (the cell a point stands on). `wpe_nav_grid_debug_draw`
  emits the walkable area's outline and a meter grid, colored by island.
- Engine: `wpe_engine_nav_grid` builds the scene's grid on first use (again after a scene load or
  `wpe_engine_invalidate_nav_grid`). Scenes set its agent size and resolution with
  `environment.navigation` (defaults match the default character controller).
- Debug overlay `WPE_EngineDebugDraw.navigation`; `wpe_runtime --debug-nav` and `--debug-physics`.

### Added (Milestone 11: networking, phase 7: the racing_online template)
- `racing_online` template: the arcade racer for 1–4 players. A menu (practice, host, join on this
  computer, at a typed address or from LAN discovery, player name), a lobby to warm up in, a host-run
  countdown, laps each racer's own machine counts, live positions, results ranked by the host from
  the racers' own times, names over the other cars, and back to the menu with a notice when the game
  ends. Four networked cars (and their turning `body` children) are handed out by the host with
  `wpe.net_set_owner`; the free ones are parked. `wpe_runtime --host`/`--connect` skip the menu.
- `wpe_physics_teleport`: puts a body at its entity's pose at once, stopped (no kinematic move).
- docs/networking.md: "Jumps" and a walkthrough of the template (what travels over the network, who
  decides what, its messages, things to try).

### Fixed
- Replication: a remote entity that jumps (its first pose on a player's screen, or a teleport by its
  owner: states implying more than `WPE_NET_JUMP_SPEED`, 100 m/s) is no longer interpolated across
  the gap, and its kinematic body jumps instead of travelling there with velocity, which flung away
  whatever stood in between (a parked car crossing the grid hit the joining player's car).

### Added (Milestone 11: networking, phase 6: the runtime and the editor)
- `wpe_runtime --host [port]`, `--connect <address>`, `--name`, `--local`,
  `--net-sim latency=,jitter=,loss=` and `--net-stats`; the settings also apply to games scripts host
  or join. `--headless --host` is a dedicated server, paced at 60 frames per second (`--max-fps`,
  `WPE_RunOptions.max_fps`). A `--connect` run that never gets in exits with an error.
- The network overlay (`WPE_EngineDebugDraw.network`): the session, players with pings, traffic per
  second and the simulated conditions, top left.
- Editor: the **Network** menu and `play_network` (the editor hosts the saved scene on 127.0.0.1, any
  free port, and starts 1..3 `wpe_runtime` players that join it; optional simulated network on every
  side), `net_status`, `net_wait`, and the view's `network` setting. `stop` ends multiplayer games,
  also ones scripts started.
- Engine: `WPE_EngineNetDesc.scene` (the file to share when the world came from text) and `any_port`;
  the game id is recomputed at each `wpe_engine_net_start`.
- Platform: `wpe_process_start`/`_running`/`_destroy` (SDL3 processes), `wpe_platform_sleep_ms`.
- Tests: `tools_network_cli` (a dedicated server and a player over UDP, a different game refused,
  bad command lines, the editor's `play_network` with a headless player); the engine test covers the
  overlay, `scene`, `any_port` and the refreshed game id.

### Added (Milestone 11: networking, phase 5: the Luau API)
- `wpe.net_host`, `net_join`, `net_leave`, `net_status`, `net_is_host`, `net_player`, `net_players`,
  `net_send`, `net_is_local`, `net_owner`, `net_set_owner`, `net_kick`, `net_find_games`,
  `net_stop_finding`; callbacks `on_net_joined`, `on_player_joined`, `on_player_left`,
  `on_net_ended`, `on_net_message`, delivered after `on_update` (so a just-loaded scene's scripts
  hear them).
- Script messages (session kind 18) carry a name and a Luau value in the network value format;
  players' messages travel through the host, which passes them on (to one player or everyone) and
  sets the sender. Malformed values are dropped.
- Script host: `WPE_ScriptNet` services in `WPE_ScriptApp`, `wpe_script_host_net_event`. Engine:
  `wpe_engine_set_net_defaults` (hub, conditions, local_only for scripts' sessions).
- Sessions name `WPE_SESSION_REASON_GAME` "kicked".
- Tests: three engines' scripts hosting, joining (one through LAN discovery), welcoming with nested
  tables, thanking everyone, private and unreliable messages, kicking and leaving; the API tour
  covers the offline behavior.

### Added (Milestone 11: networking, phase 4: replication)
- Replication (`engine/replication.h`): `WPE_NetIdentity` (`WPE_COMP_NET_IDENTITY` 27, scene key
  `"net": {"owner": n}`) makes an entity networked. Its owner sends its state (position, rotation,
  velocity) at the project's tick rate; the host relays players' entities and only accepts states
  from an entity's owner. Remote entities are shown `interpolation_ms` in the past between received
  states (coasting briefly on velocity), and their dynamic bodies turn kinematic so they still push.
- Ownership: `wpe_engine_net_set_owner` (host), `wpe_engine_net_is_local`; the host sends the table
  reliably on changes and to joiners; leavers' entities go back to the host.
- Sessions carry a scene epoch (`wpe_session_scene_epoch`, in WELCOME and SCENE), which tags
  replication messages so nothing about one scene reaches the next.
- Project `"network"`: `tick_rate` and `interpolation_ms`. The editor can add the `net` component.
- Tests: smooth, exact replication of two owners' cars on a perfect and a bad network, ownership
  transfer, late joiners, leavers, scene changes, forged states and random replication messages.

### Added (Milestone 11: networking, phase 3: sessions and LAN discovery)
- Sessions (`network/session.h`): a host and up to 7 players in a star. The join handshake checks
  the protocol version and the game id and refuses with reasons (full, wrong game, not accepting,
  protocol errors); players get ids and names, join/leave events, kicks, a shared scene, and
  messages of their own kinds (16..255) for the layers above.
- LAN discovery (`network/discovery.h`): beacons answer broadcast queries with the game's port,
  names and player counts; browsers list them and drop silent ones. Datagram sockets over ENet
  or the in-memory hub (deterministic).
- Engine: `wpe_engine_net_start`/`_stop`/`_session`, `wpe_engine_game_id` (a hash of the
  project file, scenes, prefabs and scripts, line endings ignored), `wpe_engine_scene_path`.
  Players follow the host's scene loads. Project files get a `"network"` block (ports, player
  limit, timeout).
- Tests: joining, refusals, names, scenes, leaving, kicks, timeouts, hostile players and a
  hostile host sending random messages, discovery on the hub and over UDP, and two engines
  playing together (scene following, another build refused, discovery).

### Added (Milestone 11: networking, phase 2: serialization)
- Bit packing (`network/bits.h`): any-width integers, varints and zigzag signed integers, exact
  floats and doubles, quantized floats and vectors, "smallest three" quaternions (15 bits per
  component: under 0.01° of error in 47 bits), byte runs. Errors are sticky flags, never UB.
- Script value wire format (`network/value.h`): nil, booleans, compact integers, doubles, strings,
  vectors and tables, read by a validating pull reader (depth, value-count and entry-count limits,
  Luau key rules) so malformed or hostile messages are rejected.
- `docs/networking.md`: a guide to the networking concepts and the transport, hub and packing APIs.
- Tests: round trips at every width, quantization error bounds, quaternion accuracy, malformed
  varints, structure limits, and fuzzing with random and corrupted messages.

### Added (Milestone 11: networking, phase 1: transport)
- Network module (`src/network/`, `network/network.h`): `WPE_NetTransport` hosts or connects, with
  a reliable ordered channel and an unreliable sequenced channel, connection and disconnection
  events (reasons: closed, timeout, connect failed, or the game's own), peer round-trip/loss stats,
  byte totals and IPv4 address parsing (with DNS) and formatting.
- Two backends: real UDP through ENet, and an in-memory network (`WPE_NetHub`) whose clock moves
  only when advanced, so networked tests are deterministic. Both take simulated conditions
  (latency, jitter, loss, seed); over UDP, loss drops datagrams below ENet so reliable messages are
  really resent. `wpe_network_hub_cut` pulls a transport's cable to test timeouts.
- Dependency: ENet v1.3.18 (approved, MIT).
- Tests: both channels on both backends, reliability under 20–30% loss, determinism, user
  disconnect reasons, full hosts, timeouts, failed connections, argument checks, addresses.

### Added (Milestone 10: the editor)
- `wpe_editor` (`editor/`, docs in `docs/editor.md`): Dear ImGui (cimgui) interface drawn by the
  engine's software rasterizer, with docked panels: viewport (fly camera, picking, move/rotate/scale
  gizmos, model drag and drop), hierarchy (reparenting by drag and drop), inspector (every component
  and script property, add/remove), environment, assets, and a console that runs commands. Play,
  pause and stop run the game in place and restore the scene afterwards; undo/redo covers every
  edit (continuous drags are one step); scenes are created, opened and saved; games are exported.
- Agent control: one JSON command set (entities, components, environment, scenes, undo, play,
  frames, screenshots of the game or the whole editor, Luau, assets, export) used by the UI itself,
  headless batches (`--run`), one-shot calls (`--command`) and a live local channel to the running
  editor (127.0.0.1:47800, `--send` client). Replies carry the log messages raised by the command.
- Engine: embedded mode (the host owns the window and forwards events), a simulation switch (edit
  mode), scenes loaded from text, entity- and component-level scene functions
  (`wpe_scene_save_entity`, `wpe_scene_create_entity`, `wpe_scene_set_component`,
  `wpe_scene_remove_component`, environment read/write) and a save filter.
- Renderer: per-draw scissor rectangles; `wpe_texture_update`. Platform: local TCP sockets
  (`platform/net.h`), window size and text input. Core: compact JSON writing.
- Dependency: Dear ImGui v1.92.9b (docking) with cimgui 1.92.9bdock (both approved, MIT).
- Tests: scissor, texture updates, the UI backend (rendered headless), sockets, scene editing
  functions, edit mode, editor commands (undo/redo, coalescing, scenes, play mode, screenshots),
  and a command-line test that drives the editor like an agent.

### Added (2D scenes and UI)
- UI module (`ui/ui.h`, docs in `docs/scenes.md#ui`): retained UI elements as entities.
  - `ui`: a rectangle anchored to its parent element or the screen (anchor fractions plus pixel
    offsets; the default fills the parent).
  - `sprite`: an image (PNG/JPEG, a region of it, optionally nine-sliced) or a plain color.
  - `text`: bitmap-font text, aligned horizontally and vertically, optionally word-wrapped.
  - `button`: focusable and clickable; its state tints it and its children.
- Navigation: the mouse, arrow keys, D-pad and left stick (nearest button in that direction, with
  repeat), Return/Space/pad south to click. Project actions `ui_up`... `ui_submit` rebind it.
- 2D scenes: a scene without a camera shows its clear color and UI. The UI draws after
  post-processing and debug lines, under the scripts' immediate 2D.
- Scripts: `on_click`, and `wpe.get_text`/`set_text`, `set_text_color`, `set_sprite_color`,
  `set_ui_visible`/`is_ui_visible`, `get_ui_offsets`/`set_ui_offsets`, `ui_rect`,
  `set_interactable`, `ui_focus`/`ui_focused`. C: `wpe_script_host_notify`.
- Assets: images (`WPE_ASSET_IMAGE`). Engine: `wpe_engine_ui`, `wpe_engine_set_draw_ui`.
- Demo: `scenes/title.scene`, a 2D title menu (now the start scene) with buttons for the demo, the
  master test scene and quitting; `ui/panel.png`. The master test scene has a HUD over 3D.
- Tests: layout, picking, drawing (pixel-exact sprites, nine-slice, tints, text alignment and
  wrapping against plain 2D drawing), keyboard and mouse navigation with clicks, action rebinding;
  UI scene round trips and rejected mistakes; engine clicks reaching scripts in a 2D scene.

### Added (editor: 2D view)
- A 2D view (toolbar **2D**, View menu, `set_view {"mode": "2d"}`): edit mode shows what the game
  shows, the scene's camera (or only the clear color without one) with the UI on top. UI elements
  have outlines; click to select, drag to move, drag the eight handles to resize; anchors are marked.
  Drags change offsets in whole pixels, or in steps of the new `snap_ui` (8 px) when snapping. The
  3D view hides the UI.
- **+ Entity** adds a UI panel, text or button (with its label), inside the selected UI element;
  images in Assets become sprites at their size (double-click or drag). The inspector adds `ui`,
  `sprite`, `text` and `button` components, with choices for text alignment.
- The inspector edits empty asset fields (a text's font, a sprite's image, a mesh's model...): type a
  path to set one; clearing a path removes the asset.
- Engine: `wpe_engine_set_draw_scene`. UI: `wpe_ui_pick` can count every element (editors).
- Tests: the 2D and 3D views (camera, UI, a scene without a camera, play mode), view settings.

### Added (mesh options)
- Mesh renderers (`mesh` in scenes) take `unlit`, `cast_shadows`, `receive_shadows` and
  `double_sided`. Unlit meshes show their material's colors without lighting but still receive the
  sun's shadow (darkened toward the ambient light) unless told not to; double-sided draws and lights
  both faces whatever the material says. `wpe_mesh_renderer_default` gives the defaults.
- Tests: shadows cast and received or not, unlit color with and without shadow, double-sided from
  behind.

### Added (editor: managing asset files)
- Right-click in Assets: Edit script, Copy path, Show in file browser (opens the folder, `SDL_OpenURL`),
  Duplicate, Rename..., Delete.... The dialogs list the files that name the asset.
- Commands `asset_references`, `rename_asset` (with `update_references`, default on: the quoted names in
  scenes, prefabs, scripts — `require` paths too — and JSON files, plus the open scene and its undo/redo
  snapshots, change to the new name; unsaved changes stay unsaved), `duplicate_asset` and `delete_asset`
  (refuses the open scene and `project.json`). Rename and delete need edit mode.
- The Script panel follows: a renamed file's tab is renamed, a deleted file's tab closes (unless it has
  unsaved changes), and tabs without changes show the rewritten text
  (`wpe_script_panel_files_changed`).

### Added (editor: new scripts from templates, completion for the script's own names)
- `new_script {path, template}`: a script from a template (`behavior`, `physics`, `ui`, `module`), its
  class or module named after the file (`enemy_spawner.luau` declares `EnemySpawner`), opened in the
  Script panel; refused when the file exists. The UI asks for the path and template from the Script
  panel's **New** button or **New script** in Assets.
- Completion beyond `wpe.`: `self.` lists the declared properties, the fields the file sets on `self` and
  the class's functions (`self:` only methods); `name.` a local table's fields and functions, a
  `require`d module's (read from its file) or a library's (`math`, `string`, `table`, `vector`, ...).
  Plain names (from two letters) list the locals in scope (innermost first, with their line),
  parameters, `self` in methods, globals and keywords. When the typed text is already a whole name,
  Enter starts a new line instead of inserting.
- `editor/code_symbols.{h,c}`: a small Luau lexer and scans for this (scopes follow the block keywords,
  so unfinished code works too); unit tests cover the context rules, scopes and members.

### Added (editor: script completion and API help)
- Completion after `wpe.`: matching functions and constants (prefix matches first, then substring),
  with the highlighted entry's signature and description; ↑/↓, Enter/Tab inserts (and `(` after a
  function), Esc, Ctrl+Space. The mouse wheel scrolls the list, and hovering an entry shows its help
  (the counter under it shows which entries are in view). Hovering a `wpe.` function shows its help; inside a call's parentheses the
  signature shows above the line.
- The names come from the running VM (`wpe_script_host_list_api`); signatures and descriptions from
  docs/scripting.md, embedded in the editor at configure time and parsed by `editor/api_docs.{h,c}`.
- `open_script` takes a `column`.
- Tests: the docs parser (several functions in a cell, escaped pipes, links, sections, duplicates keep
  the first row), and every function scripts can call is documented with a signature; the command-line
  test draws the signature popup.

### Added (editor: Script panel)
- A Luau code editor in the editor (a tab behind the viewport): files in tabs with unsaved marks, syntax
  highlighting (keywords, constants, numbers, strings, comments, libraries; long comments and strings
  across lines), line numbers, auto-indent after block openers, Tab/Shift+Tab over selected lines,
  undo/redo, clipboard, word moves, mouse selection, find (Ctrl+F, F3). Compiled a moment after typing
  stops: a mistake marks its line with the compiler's message; runtime errors logged for the file mark
  theirs. Ctrl+S saves (hot reload runs it at once, also while playing); closing a tab or the editor
  with unsaved scripts asks first.
- Opening: double-click a script in Assets, **Edit script** on a script component, or double-click a
  console error naming a script line.
- Text model `editor/code_text.{h,c}` (no UI: buffer, cursor, selection, undo, search, Luau tokenizer)
  and panel `editor/script_panel.{h,c}`.
- Commands `read_file`, `write_file` (scripts only; reloads the script at once with hot reload on),
  `check_script` (compile without running) and `open_script`. Script API `wpe_script_check_syntax`.
- Tests: the text model (positions, undo coalescing, auto-indent, UTF-8 erasing, block indent, moves,
  search, the tokenizer), the file commands (a save while playing runs on the next frame), and the
  command-line test draws the panel with a broken script.

### Added (animation state machines)
- `graphics/anim_states.h`: graphs of parameters (numbers, bools, buffered triggers), states (an
  animation, loop, speed, an optional speed parameter, events at clip times) and ordered transitions
  (from a state or any; conditions on parameters; `exit` at a point of the clip; `window`, a span of it in
  which the transition may fire; fade; restart). Component `WPE_AnimStates` (`WPE_COMP_ANIM_STATES` 26)
  runs one on the entity's animator: its add hook copies the graph, its remove hook frees it.
  `wpe_anim_states_update` fires transitions before the animation update, `wpe_anim_states_scan` finds the
  events after it; both queue notices.
- Luau: `wpe.set_anim_states(entity, graph)`, `anim_set`, `anim_trigger`, `anim_get`, `anim_state`,
  `anim_play`, `remove_anim_states`; the builder's script gets `on_animation_state(state)` and
  `on_animation_event(name)` (`wpe_script_host_dispatch_animation`, after the animation update).
- Demo: Beowulf's sword scene runs on a state machine: Fire starts Slash0, pressing again late in a swing
  chains the next (a combo to Slash5, with input buffering), the trail and katana follow the states; by
  itself it plays the whole combo. Properties `slash_speed` and `combo_window`.
- Tests: a graph on Beowulf's clips frame by frame (start state, speed parameter, a trigger lapsing, any
  transitions, a press buffered into a combo window, events firing once, exits, entering by name,
  copies owning their graph, bad graphs refused); the API tour builds one and hears its events.

### Added (tweens and scene transitions)
- Tweens (`wpe.tween`, `wpe.tween_value`, `cancel_tween`, `stop_tweens`, `is_tweening`): a transform's
  position, rotation (shorter arc, overshoot allowed) and scale, or any number through a function,
  eased over a duration with a delay, once/repeat/yoyo loops with a play count, relative targets,
  game or real time, and `on_done`. Run by the script host after the timers; owned by the script that
  starts them (they end with it); a newer tween of a property takes it over.
- Easing curves (`math/easing.h`): linear, smooth, and in/out/in_out quad, cubic, sine, expo, back,
  elastic and bounce, by name.
- Scene transitions: `wpe.load_scene(path, {transition = "fade" | "wipe" | "iris" | "dissolve",
  duration, color, center_x, center_y})`. The screen closes on real time, the scene loads covered,
  then it opens; the cover goes over everything (UI and HUD too). `graphics/transition.h`
  (`wpe_transition_cover`); `WPE_ScriptApp.load_scene` takes the transition. **BREAKING** for hosts
  implementing `load_scene` (one more parameter, NULL for a cut).
- Demo: title-menu buttons slide in (staggered, overshooting) and open their scene through an iris on
  the button; Tab in the demo scenes dissolves to the next.
- CI: the error report names failing tests; `engine_templates` gets a 600 s timeout (the Linux
  sanitizer build was timing out on it).
- Tests: every ease (ends, clamping, continuity, which overshoot, names), transition shapes, tweens
  (progress, on_done, delay with relative targets, rotation, yoyo counts, takeover, stop, cancel,
  failing callbacks, owner removal, a destroyed target, validation), a fade between scenes frame by
  frame, and a load from outside cutting a transition.

### Added (sound follows slow motion)
- `wpe_audio_set_time_scale`/`wpe_audio_time_scale`: effects-bus voices (one-shots and sources) play at
  their pitch times the scale, so slow motion slows and lowers them; below 0.01 they are held in place
  and resume after. The music bus keeps its speed. The engine feeds it `wpe_game_feel_audio_scale`
  (slow motion and the base scale, not hit-stops, so a hit's sound plays on while the game holds).
- Tests: an effect slowed and a music-bus sound not, sounds held at a standstill (also ones started
  then) and resumed where they were; the audio scale through hit-stops and slow motion.

### Added (game feel: slow motion, hit-stop, shake)
- `scene/game_feel.h` (`WPE_GameFeel`): the game clock's time scale and entity shakes. A hit-stop (0)
  wins over slow motion (which can ease back over a fade), which wins over the base scale;
  `wpe_game_feel_advance` turns a frame's real time into game time, integrating the scales through
  the frame. Shakes are smooth seeded noise fading over their duration, put on the transform just
  before transforms update and restored at the start of the next frame (unless something moved the
  entity meanwhile), so game code and physics only see real poses.
- Engine: every simulated system runs on game time (fixed steps, scripts and timers, animation,
  particles, trails, slashes, scrolling textures and water); the UI and audio keep real time; shakes,
  slow motion and hit-stops count real time. Scene loads reset them. `wpe_engine_game_feel`,
  `WPE_ScriptApp.game_feel`.
- Luau: `wpe.slow_motion(scale, seconds, fade)`, `wpe.hit_stop(seconds)`, `wpe.set_time_scale`,
  `get_time_scale`, `wpe.real_delta()`, `wpe.shake(entity, {...})`, `stop_shake`, `is_shaking`.
- Demo: in `scenes/character.scene` the shockwave (F) hits with a hit-stop and a camera jolt, and the
  Judgement Cut (Q) runs in slow motion with a rolling camera.
- Tests: time scale, hit-stops ending mid-frame, slow motion with its fade and inside a hit-stop,
  shake bounds, fading and determinism, exact pose restoring (moved during the frame, moved while
  shaken, finished, stopped, destroyed), limits; an engine test that records each update's game time
  through a hit-stop and slow motion and checks scripts never see the shake.

### Added (animated textures and retro water)
- Mesh renderers take `uv_scroll` (`[u, v]` texture repeats per second); the runtime `uv_offset` it moves
  is added to every texture coordinate of the mesh and kept in [0, 2) so it never loses precision.
- Component `water` (`WPE_Water`, `WPE_COMP_WATER` 25, `graphics/water.c`), after the Sega Saturn's: the
  material vertex shader lifts vertices by two sine waves crossing along world X and Z
  (`wpe_water_wave`), tilts their lighting normals by the slope and changes their brightness
  (`shimmer`). Shadow casters move the same way; culling bounds grow by the wave height.
  `wpe_surface_update` advances both in the engine's simulation, and in the editor's edit mode too.
- Luau: `wpe.set_uv_scroll`, `get_uv_scroll`, `set_uv_offset`, `get_uv_offset` (an entity's meshes and
  those below it), `wpe.set_water`, `get_water`, `remove_water`.
- Sample: `scenes/water.scene` (a shallow lagoon, between the sword and demo scenes), `meshes/water.glb`
  (a 16 m plane, one vertex per meter, with a tileable 64x64 caustics texture) and `meshes/sand.prim`.
- Fixed: a mesh without a Transform wasn't drawn; it now sits at the origin, as physics already
  treated it. The grounds of `character.scene` and `sword.scene` (which have no `transform`) show again.
- Changed: textures are shrunk and mipmapped by point sampling when their glTF sampler *minifies* with
  `NEAREST` (was: magnifies), so a texture can be crisp up close and smooth far away
  (`NEAREST` / `LINEAR_MIPMAP_LINEAR`, as the water's is) without distant sparkle.
- Tests: scrolling and wave-time wrapping, wave periodicity and slopes, UV offsets and wave displacement
  in rendered frames, a mesh without a transform; the API tour covers the new functions and the master
  scene has a pond.

### Added (Nintendo 64 style texture filtering)
- Sampler filter `WPE_FILTER_THREE_POINT`: blends the three nearest texels (the half of the 2x2 footprint
  the sample falls in), with the N64's diagonal look.
- Scene environment `texture_filter` (`"material"`, the default, `"nearest"`, `"bilinear"` or
  `"three_point"`) replaces the filter of every material texture (`WPE_SceneRenderSettings.texture_filtering`);
  it's in the editor's Environment panel. Mip filtering stays as the model's samplers set it.
- Luau: `wpe.set_texture_filter(name)` and `wpe.get_texture_filter()` switch it while the game runs
  (until the scene is loaded again), through the new `WPE_ScriptApp.render_settings`.
  `wpe_texture_filtering_name`/`_from_name` give the names.
- Pixel art stays crisp: textures whose glTF sampler magnifies with `NEAREST` are shrunk to
  `max_texture_size` and mipmapped by point sampling (`WPE_TextureDesc.point_downsample`: the texel in
  the middle of each block, mips taken from the full-size level) instead of averaging, which blended
  painted edges into new colors (Beowulf's 1024 atlas at 256). The `"nearest"` override also picks
  one mip level instead of blending two.
- `model_viewer --filter NAME` (`material`, `nearest`, `bilinear`, `three_point`).
- Tests: three-point sampling (corners, both halves, the diagonal, edges); point-sampled shrinking and
  mips; the API tour switches filters.

### Added (Bezier slashes)
- Component `slash` (`WPE_Slash`, `WPE_COMP_SLASH` 24): a ribbon sweeping along a cubic Bezier curve when
  played, `length` of it visible at a time, thin at both ends and full in the middle, facing the camera,
  colored from tail to head. A `head` child follows the sweep (sparks from a particle emitter on it). In
  scene files, the editor and scripts (`wpe.set_slash`, `play_slash`, `get_slash`, `remove_slash`).
- The sword demo's Q / right shoulder sends a wave a moment into the swing: a standing crescent slash
  flying off to the right with sparks, a radial blur and a blue tint.
- Slashes sweep at an even speed along the curve (by its length, `even`, on by default), so a head entity
  travels it steadily. The sword demo's E / left shoulder casts a curve spell: a faint line from Beowulf's
  hand over to the ground with red blobs left along it by the traveling emitter (after the project
  owner's earlier effect).
- Slash distortion (`distortion`, `distortion_width`, `distortion_tint` on slashes, after the project
  owner's earlier curve effect): the screen around a playing slash's visible piece is pushed across it
  and smeared, with red and blue pulled apart, a wavering edge and a tint; widest in the middle, pinched
  at the ends, weaker over things in front of the curve and fading out at the end of the sweep. It is a
  new post pass, `wpe_postfx_curve_distort` (a screen polyline with depth), which the engine runs before
  the environment's effects for each slash that asks for it (`wpe_slash_distortions` projects them). The
  sword demo's wave and curve spell use it.
- Cracks: `shear_waves` sets how often the streak shear changes along a cut (per 100 pixels, 8 as before);
  at 0 each cut's edge slides by one amount all along it, as in the project owner's original. The
  Judgement Cut helper uses 0 by default (option `shear_waves`).
- Tests: the curve, the sweep and its head entity, drawing while playing only; the master scene (round
  trip) and the tour.
### Added (weapon trails)
- Component `trail` (`WPE_Trail`, `WPE_COMP_TRAIL` 23): a ribbon between two entities (`base` and `tip`,
  e.g. points on a blade) through where they were in the last `lifetime` seconds, Catmull-Rom smoothed
  between samples, fading from `color_start` to `color_end` and narrowing toward the tip at the old end;
  additive, alpha or cutout. Records while `emitting`. In scene files, the editor and scripts
  (`wpe.set_trail`, `get_trail`, `clear_trail`, `remove_trail`).
- Demo `scenes/sword.scene` (after the character scene): Beowulf slashes (fire, or by himself) with the
  katana drawn and a trail on it. `Beowulf.glb` now has the empties `blade_base` and `blade_tip` under
  the `right_hand` bone (which carries the skinned katana), made in Blender; `scripts/sword_trail.luau`
  uses them, or adds its own points for a model without them.
- Tests: recording, aging, a full trail, copies, clearing, drawing; the trail in the master scene (round
  trip) and the script functions in its tour.
### Changed (cracks look like broken glass)
- `cracks` now works like broken glass (after the project owner's earlier effect): only pixels near a cut
  change. At the cut the image is pulled across it (a seam, each cut by its own amount), near it the image
  is sheared along the cut by an amount that wanders along it (the streaks of fractured glass), and a rim on
  one side, tinted by the glow color, darkens bright areas toward the tint and lights dark ones with it.
  `slide_pixels` slides each side of every cut along it, opposite ways (the whole image, for depth).
  `split_pixels` is replaced by `bevel_pixels` (the streaks' reach), `glow_pixels` is the rim's width,
  and `width_pixels` an optional line in the core color (0 by default). Effects may have up to
  `WPE_POSTFX_MAX_PARAMS` (24) parameters, checked at compile time.
- `shatter` gains `fade`: the pieces fade into the scene behind them over that many seconds;
  `judgement_cut.luau` fades them over the shatter. `judgement_cut.luau` draws a core line only when given a `core` color.
- Tests: a core line lights the cut; the rim is on one side only; seams and streaks move the image near
  the cut and nowhere else; the slide moves it everywhere; faded pieces leave only the background.
### Added (Judgement Cut: cracks, shatter, screen capture)
- Post effect `cracks`: straight cuts across the screen crossing near a point; the image slides along each
  (opposite ways on its sides), the line glows in its core and glow colors with color fringes, and a
  fractional `count` grows the newest cut, so scripts draw them in one by one.
- Post effect `shatter`: the screen breaks along the same lines (same count, seed, center, spread) into
  the pieces they enclose, which fly outward, turn and fall with `time`, over a darkened live scene.
- `wpe.capture_screen([slot])`: keeps this frame as the scene renders it (before post effects and 2D) in
  one of eight slots, as an image asset ("capture/1") for billboards and sprites or for shatter
  (`capture` parameter).
- `scripts/lib/judgement_cut.luau` runs the move: cuts drawn in one by one over a dimming scene, a hold,
  then "shatter", "fade" or "stay". The character demo's hero uses it on Q / right shoulder.
- Post effects can have a `prepare` function, run once before their passes with scratch memory the chain
  keeps. Effect name lists check their length at compile time.
- Tests: crack lines (determinism, placement, growth), glow and slide; shatter in place at time 0, moving
  later, deterministic; captures hold the pre-post-effect frame; a whole Judgement Cut in the master scene.
### Added (editor: performance panel)
- A Performance panel (docked with the console): the editor's FPS, a graph of the game's frame times, the
  frame split into simulation (of which physics), scene render, post effects and overlay, the scene's draw
  calls, triangles and shaded pixels, entities, bodies, scripts and memory. Command `stats` returns the
  same numbers.
- `WPE_EngineStats` gains `simulate_ms`, `physics_ms`, `render_ms`, `postfx_ms`, `overlay_ms`, the scene
  pass's `WPE_RenderStats` (taken before the overlay frame resets the renderer's) and `entities`.
- Tests: the engine's timings and scene counts in the master scene; the `stats` command.
### Added (editor: camera gizmo)
- Scene cameras show in the edit view (with the other icons, L): a camera body and the outline of what
  the camera sees, from its field of view (or orthographic size) and the game's aspect ratio, with an
  up marker; the game's camera is drawn brighter. Clicking the body selects the camera.
### Added (editor: drag assets onto fields)
- Assets dragged from the Assets panel drop onto the inspector's asset fields (models, images, sounds,
  scripts, fonts, the sky's image) and onto the "Add component" path box. A field lights up only for an
  asset that fits it; the drop is the same undoable edit as typing the path. Sounds and scripts can now be
  dragged too, and the viewport accepts only what it can place (models, prefabs, images).
### Added (console clear, grayscale)
- Editor console: typing `clear`, `cls` or `clr` empties it (command `clear_log`, which also empties the
  `log` command's lines).
- Post effect `grayscale`: the image's brightness alone, mixed in by `strength` (fade into a flashback)
  and multiplied by a tint (`tint_r`, `tint_g`, `tint_b`; warm for sepia). In scene files, scripts
  (`wpe.add_postfx({effect = "grayscale"})`) and the editor's effect list.
- Tests: clearing the log; grayscale's luma, strength and tint.
### Added (project templates: racing)
- `racing` template: an arcade car (a sphere rigid body driven by a script: throttle, brake and reverse,
  speed-scaled steering, adjustable grip and a handbrake for drifts) on a walled eight-sided circuit, a
  chase camera, a 3-2-1 countdown, three laps counted through ordered checkpoints, lap times and a best
  lap saved with `wpe.save_data`.
- Tests: the countdown holds the car, it drives and steers and the walls hold it, laps need every
  checkpoint in order, and the race finishes with the best lap saved.

### Changed
- A save directory given by the host (`WPE_EngineDesc.save_dir`, `wpe_runtime --save-dir`) is made if
  it's missing, as the player's own directory always was.
### Added (project templates: platformer)
- `platformer` template: a 2.5D side-scroller. The hero runs along one plane on a character controller
  with jump buffering, coyote time, variable jump height and squash and stretch; a side camera looks
  ahead. Coins (a prefab instanced across the level) with a counter and sparkle bursts, spikes, a moving
  platform the hero rides, a checkpoint, and a goal that shows the time and restarts the level. Scripts
  talk through `wpe.send` messages.
- Tests: coins and their count, tapped versus held jumps, spikes and pits sending the hero back to the
  last checkpoint, riding the platform, finishing and restarting.

### Fixed (character controllers moved by game code)
- A character moved by game code (a respawn, a teleport) was carried to its new place with velocity, and
  Box3D caps body speed, so over long distances it took several steps and entered triggers on the way
  (a respawned platformer hero was hurt by spikes it never touched). Its body now jumps to positions that
  `wpe_character_move()` didn't produce, and walks keep moving it with velocity (pushing crates).
### Added (project templates: third person)
- `third_person` template: an animated figure on a character controller with an orbiting camera (mouse
  and right-stick look, wheel zoom, a sphere cast that keeps the camera in front of walls), walking
  relative to the camera, sprinting, jumping and turning to face its way. Idle, move and jump
  animations are script properties chosen by name, so another character drops in; the move animation
  plays faster with speed. The level is the first-person one plus an archway. `RiggedFigure.glb`
  (CC BY 4.0) comes with its attribution.
- Tests: the figure walks away from the camera, turns, animates only while moving, jumps, and the camera
  stays under the archway's roof.
### Fixed (editor: post effects, mesh colliders)
- The Environment panel's `postfx` list can be edited: an "Add effect" menu (the effect starts with its
  default parameters), and Move up and Remove under each effect. An effect's kind is no longer an
  editable dropdown, which produced effects with the wrong parameters.
- Convex and mesh colliders without a `model` take the entity's own mesh, in scene files, the editor
  and `wpe.add_collider`. Before, switching a collider's shape to `mesh` in the editor failed.

### Fixed (editor: games that capture the mouse)
- A play test whose game captured the mouse (mouse look) couldn't be stopped with the mouse. Shift+F1
  now frees the mouse whatever the game does (command `release_mouse`), the viewport shows how while
  the game holds it, and pausing frees it too.

### Added (project templates: first person)
- Project templates: each directory of `templates/` is a complete, runnable project, embedded into
  the engine at build time (`cmake/WpeEmbedTemplates.cmake`). `wpe_editor <dir> --init --template
  <name>` creates a game from one (the usage text lists them); the project gets its name in
  `project.json`. `empty` (the former starter project) stays the default.
- **BREAKING** (C API): `wpe_project_create(dir, name, template_name)` takes the template (NULL: the
  default); `wpe_project_template_count` and `wpe_project_template_name` list them.
- `first_person` template: a character controller with an eye-height camera, mouse look (click to
  capture, Escape to release) and right-stick look, walking, sprinting and jumping, a crosshair, and
  a "use" ray that pushes the crate in sight; a walled test level with stairs, a ramp, a jumping
  route onto a platform, pillars and crates.
- Script API: `wpe.get_rigidbody(entity)` returns a body's settings (its type tells pushable crates
  from walls).
- Tests: every template creates a project equal to its source files that plays for 20 seconds
  without a script error; the first-person template walks up the stairs, jumps and pushes a crate.

### Added (post effects from scripts; shockwave and radial blur)
- Scripts change the scene's post effects while the game runs: `wpe.get_postfx`, `wpe.set_postfx`
  (by index or effect name), `wpe.add_postfx`, `wpe.remove_postfx` (`WPE_ScriptApp.postfx`).
- New effects to animate: `shockwave` (a ring warping the image outward from a screen point) and
  `radial_blur` (smearing toward a point). `wpe.world_to_screen` turns a world position into
  pixels through the current camera (fresh, even after scripts moved it this frame).
- Effect kinds, configs and a table of each kind's parameters (names, ranges, whole numbers) moved
  to `graphics/postfx.h` (`WPE_PostFxConfig`, `wpe_postfx_params`, `wpe_postfx_from_config`); scene
  files read and write post effects through it, with unchanged text.
- The character demo's fire button sends a shockwave out from the hero.
- Tests: the shockwave moves only its ring, the radial blur leaves its center; configs (names,
  parameters, clamping); the script functions in the master scene.

### Added (depth of field)
- `depth_of_field` post effect (`wpe_postfx_depth_of_field`): sharp around `focus_distance` (within
  `focus_range`), blurring over `falloff` to `radius_pixels`, in front and behind. Each pixel's blur
  radius comes from the depth buffer, then a separable blur over it, where samples count only when
  they're behind the pixel and within its blur, or in front and their own blur reaches it. So sharp
  objects in front of a blurred background keep their edges (no halos), and a blurred foreground
  softens over what's behind it.
- Scene files and the editor's effect list; the character demo uses it.
- Tests: the sharp half unchanged, the far half blurred without the near half's color, a blurred
  foreground spilling over, no radius no change.

### Added (sky)
- `sky` in the scene environment (`WPE_SkySettings` in the render settings): `color` (the clear
  color, as before), `gradient` (zenith, horizon and ground colors, with a curve) or `panorama` (an
  equirectangular image, turned by `rotation`), plus a sun disc with a glow where the scene's sun
  is. One full-screen triangle at the far plane, depth-tested after the opaque geometry (so covered
  pixels aren't shaded), on the same multithreaded pipeline. The engine loads the panorama image
  named by the environment (`sky_image`).
- The character demo has a gradient sky with a sun; the master test scene a panorama
  (`assets/skies/dusk.png`, a generated 256 x 128 dusk). The editor's Environment panel offers the
  sky's modes, and its image is an editable asset path.
- Tests: gradient colors up, level and down; the sun's disc; geometry covering the sky; no holes at
  any angle at 320 x 240 (a sky exactly on the far plane left some); panorama directions and
  rotation; color mode and a missing image draw nothing.

### Added (UI toggles and sliders)
- `toggle` (component 21) and `slider` (22) turn a UI button into an on/off switch (clicks flip
  it; a mark is drawn while on) or a value: a track, the part up to the value filled and a handle.
  Pressing jumps the value there and dragging follows the mouse; focused, left/right step it
  (`step`, or 1/20 of the range) while up/down still move the focus. Values clamp and snap
  (`wpe_slider_constrain`).
- Changes are collected like clicks (`wpe_ui_changes`); the engine calls the entity's script's
  `on_change(value)` before `on_click` (`wpe_script_host_notify_value`). Scripts read and set values
  with `wpe.ui_value`.
- Scene files, editor ("+ Entity" toggle and slider, Add component), docs.
- The title screen has a Music volume slider and a Sound on toggle, remembered with saved data
  (`scripts/volume_slider.luau`, `scripts/sound_toggle.luau`).
- Tests: mouse clicks and drags, keyboard stepping and repeats, steps and clamping, no button no
  reaction, exact pixels drawn; `on_change` reaching a script with the value; scene round trip.

### Added (animation crossfades)
- `wpe_animator_play(animator, animation, fade_seconds, loop)`: with a fade, the previous animation
  keeps playing underneath while the new one's weight rises to 1 (rotations slerp, translations and
  scales lerp). `wpe_model_find_animation` finds an animation by name.
- Scripts: `wpe.play_animation(entity, index or name, loop, fade)`, `wpe.get_animation` (what's
  playing, whether it ended, the model's animation names) and `wpe.animation_speed`.
- Tests: a crossfade's pose halfway and after it ends, cuts, fading out of a paused animation,
  arguments and names. With `assets/meshes/Beowulf.glb` (the project owner's character, 24 clips):
  Run fading into the single-pose Idle, and a one-shot Slash0 ending.

### Added (modules, timers, messages, saved data)
- `require(path)` loads Luau modules from the game's files (`.luau` optional): each runs once in
  its own sandbox and every require returns its value. Circular requires raise. A changed module
  reloads every script; a broken one leaves them running until it's fixed (it stays watched).
- Timers: `wpe.after`, `wpe.every`, `wpe.cancel`, on game time, run after `on_update`. A timer
  goes with the script that made it; one that errors is cancelled.
- Messages: `wpe.get_script` (another script's `self`), `wpe.send` (call a method if it exists,
  errors go to the caller), `wpe.broadcast` (every script with the method; an error disables only
  that receiver).
- Saved data: `wpe.save_data`, `wpe.load_data`, `wpe.delete_data` keep JSON files in the player's
  directory for the game (`wpe_platform_save_directory`, made on first use;
  `WPE_EngineDesc.save_dir` overrides it). Files are replaced whole.
- `WPE_ScriptApp.save_directory`; `scripts/lib/util.luau` holds the demo scripts' shared helpers.
- Tests: modules (caching, circular, hot reload, a broken module fixed later), timers (order,
  cancellation, errors, long frames, owners), messages, saved data (round trip, refusals, damaged
  files, no save directory), and all of it in the master test scene.

### Added (character controller and shape queries)
- Character controllers (`WPE_CharacterController`, component 20, `"character"` in scenes and the
  editor): an upright capsule moved by `wpe_character_move` (Box3D's mover). It slides along walls,
  walks up slopes up to `max_slope` and steps up to `step_height`, follows the ground down
  (`snap_distance`) without sliding downhill, stops at ceilings, pushes dynamic bodies and enters
  triggers through its kinematic body. Its capsule shows in the physics view (cyan).
- Shape casts (`wpe_physics_shape_cast`: box, sphere, capsule) and overlaps (`wpe_physics_overlap`).
- **BREAKING:** `wpe_physics_raycast` takes a `WPE_QueryFilter` (NULL as before): ignore an entity,
  or include triggers. All queries share it.
- Scripts: `wpe.shape_cast`, `wpe.overlap`, options for `wpe.raycast` (`ignore`, `triggers`),
  `wpe.add_character`, `wpe.move_character`, `wpe.get_character`, `wpe.remove_character`.
- Demo: `scenes/character.scene` with `scripts/hero.luau` (ramps, stairs, a ledge, a low ceiling,
  crates and a trigger). `game.luau` takes a `help` property for the scene's control lines.
- Fixed: the master test scene's ball-at-rest check never ran (two branches tested the same frame).
- Tests: queries and filters; characters landing, walking, sliding along walls, on walkable and
  steep slopes, on stairs and against a taller ledge, under a ceiling, pushing crates (and stopped by
  a pinned one), entering triggers, and the component's lifecycle.

### Added (declared script properties)
- Scripts declare their properties with defaults (`Spinner.properties = {speed = 1.2}`): every
  instance starts with them, hot reload adds newly declared ones, and a value equal to its default is
  not saved. Setting a declared property to nil resets it. `wpe_script_visit_declared` lists them,
  sorted by name, with current values and defaults.
- Editor: the inspector shows a script's declared properties ready to edit, with Reset for changed
  ones, × for undeclared ones, and a row to add a property (name and type). Commands
  `get_script_properties` and `set_script_property` (undoable; null removes or resets).
- The demo scripts and the `--init` template declare their properties instead of `self.x = self.x or`.
- Tests: defaults, values equal to defaults, resets, hot reload, sorting; the editor commands with undo.

### Added (editor: particle icons)
- Particle emitters have viewport icons (a sparkle in their starting color) next to the light icons;
  clicking one selects the emitter. The view setting `lights` is now `icons` (View > Icons, L).

### Fixed (editor play tests)
- A key held when a play test stopped stayed held in the next one: key releases now always reach
  the game, and play and stop release every key and mouse button (`wpe_input_release_all`).
- While the game holds the mouse (mouse look), the editor's panels no longer react to the hidden
  cursor, so it can't drift onto them and take the focus from the game view.

### Added (particles)
- `WPE_ParticleEmitter` (`particles` in scenes, docs in `docs/scenes.md#particles`): emits and
  simulates particles drawn through the billboard shader, one draw per emitter.
  - Emission: rate, bursts, cycles with a duration (looping or once), a particle limit, point/sphere/
    box shapes, a direction cone; world or local space; a seed for repeatable effects.
  - Motion: lifetime and speed ranges, gravity, drag, spin and random rotation.
  - Look: size and color over life, sprite sheets over life, cutout/alpha/additive (alpha sorted back
    to front), optional lighting.
  - Large emitters integrate on the job system with results identical to a single thread.
- Scripts: `wpe.set_particles`, `get_particles`, `emit_particles`, `play_particles`,
  `stop_particles`, `particle_count`, `remove_particles`.
- Editor: the selected emitter plays in edit mode without changing the scene; **+ Entity** adds an
  emitter; the inspector has choices for blend and shape.
- Graphics: `wpe_particles_update`, `wpe_particles_emit`, `wpe_particles_restart`,
  `wpe_particles_clear`, `wpe_particles_preview`; render stats count particles.
- Assets: `prefabs/fire.prefab`, `smoke.prefab`, `sparks.prefab`; the master test scene has them and a
  lit local-space emitter.
- Tests: emission, bursts, cycles, limits, clearing, restarting and preview; motion, emission
  direction and spaces; identical results with and without worker threads; drawing and culling; scene
  round trips and rejected mistakes; the script API in the master test scene.

### Added (billboards)
- `WPE_Billboard` (`billboard` in scenes, docs in `docs/scenes.md#billboards`): 3D sprites drawn by
  the scene renderer, depth tested and fogged.
  - Modes: fixed, axis-aligned (faces the camera from any side, upright), axis-aligned to world Y, and screen-aligned; a pivot
    and an in-plane rotation.
  - Blending: cutout (no sorting), alpha (sorted with transparent geometry) or additive.
  - Unlit by default; `lit` uses the ambient, point/spot lights and the sun with its shadow, wrapped
    softly.
  - Sprite sheets: a grid of frames played at `fps` (looping or once) by `wpe_billboard_update`.
- Scripts: `wpe.set_billboard`, `wpe.get_billboard`, `wpe.remove_billboard`.
- Editor: billboards are picked in the viewport, added from **+ Entity** or by dropping an image
  into the 3D view, and have choices for mode and blend in the inspector.
- Graphics: `wpe_billboard_corners`, `wpe_fog_factor`; render stats count billboards.
- Assets: `sprites/tree.png`, `glow.png` and `coin.png`; the master test scene has a billboard of
  every mode and blend.
- Tests: corner geometry for every mode, pivot, scale and rotation; sprite-sheet timing; drawing
  (frames, cutout, additive, lit, culling, image lifetime); scene round trips and rejected mistakes;
  the script API in the master test scene.

### Added (new projects)
- `wpe_editor <dir> --init [--name <title>]` (and `wpe_project_create`): creates a project in a new or
  empty directory: project.json with move/jump actions, and a starter scene (camera, sun, ground with a
  collider, a cube spun by a script). It never overwrites files.

### Added (editor: fit colliders to meshes)
- `fit_collider` command and inspector buttons (**Fit to meshes** on a collider, **Add box collider fitted
  to meshes** without one): sizes and centers a box, sphere or capsule collider around the meshes of
  the entity and its children, in the entity's own space; other collider settings are kept.

### Added (built-in font)
- `assets/fonts/small.png` is compiled into the engine (`wpe_font_create_builtin`): projects that name no
  font, or whose font file is missing (with a warning), get text with it.

### Changed
- Scene, prefab and other engine JSON files write floats in their shortest exact form: a value typed
  as `0.06` is saved as `0.06` rather than `0.0599999987`, and whole numbers as integers.
- The editor's ImGui backend functions are renamed `wpe_ui_backend_*` (the `wpe_ui_` prefix now
  belongs to the UI module).

### Added (editor: light icons)
- An icon at every light in the viewport in edit mode, in the light's color: a bulb for point lights,
  a cone showing a spot light's direction and angle, and a sun with an arrow for directional lights.
  Clicking an icon selects its light. View > Light icons (L) and `set_view` `lights` switch them.

### Fixed (editor)
- The fly camera no longer snaps to another direction when the right mouse button is pressed again
  after turning more than 90 degrees from where it started: the yaw and pitch it resumes from now come
  from the view direction instead of Euler angles, whose yaw only reads back within ±90 degrees.
- Moving along an axis that points nearly at the camera no longer flings the entity thousands of
  units away. Move drags follow the point on the axis nearest the mouse ray (and pause where that
  point is undefined), and handles shorter than 12 pixels on screen can't be grabbed.

### Added (prefabs)
- Prefab files (`.prefab`): reusable entity trees in the scene schema, placed in scenes as linked
  instances (`"prefab": {path, ids, overrides}`, docs in `docs/scenes.md#prefabs`). Editing a prefab
  updates every instance except where an instance overrides it.
  - Overrides are found by comparing each instance with its prefab as instantiated, so any change
    counts (editor, agent, script or code).
  - Members can be removed per instance, and entities attached beneath them.
- Engine: `engine/prefab.h`:
  - instantiate, save as prefab or apply to it, revert (a component or the whole instance),
    unpack, and override queries;
  - `WPE_COMP_PREFAB`;
  - a cache of parsed prefab files, re-read when they change.
- Scripts: `wpe.instantiate` takes prefab files, by path or by a project prefab name.
- Editor:
  - Commands `save_prefab`, `apply_prefab`, `revert_prefab` and `unpack_prefab`. `create_entity`
    places prefabs, `list_entities` shows membership, and members can't be reparented.
  - Hierarchy: instances in blue, right-click Save as prefab / Apply / Revert / Unpack.
  - Inspector: a prefab bar with Apply, Revert all and Unpack; overridden components are marked
    and revert from their header's right-click menu.
  - Assets place prefabs by double-click or drag.
- Core JSON: `wpe_json_write_value` (shortest exact numbers) and `wpe_json_equal`.
- Demo: `prefabs/crate.prefab`. The demo's crates are instances of it, and the master test scene
  has an instance with an override.
- Tests: instances and overrides, exact scene round trips with instances, prefab edits reaching
  instances, save/apply/revert/unpack, scripts, rejected mistakes; the editor's prefab commands;
  JSON value writing and equality.

### Added (editor: unsaved changes, focus, snapping)
- An unsaved-changes prompt (Save / Don't save / Cancel) before a new scene, opening a scene,
  quitting or closing the window. Saving a scene that was never saved asks for a name, then
  continues. Platform: `wpe_window_cancel_close`.
- **BREAKING (commands):** `new_scene`, `load_scene` and `quit` refuse while the scene has unsaved
  changes, unless they carry `"discard": true`.
- Focus on the selection: F, Edit menu, double-click in the hierarchy, and the `focus` command.
  The camera moves, keeping its direction, until the entity and its children fill the view.
- Gizmo snapping: the Snap toggle (toolbar and View menu), adjustable steps, Ctrl to invert while
  dragging. World-axis moves land on the step grid; rotations and local moves go in whole steps;
  scales land on multiples. New view settings `snap`, `snap_move`, `snap_rotate` and `snap_scale`.
- The fly camera starts from where commands left the camera: before, it snapped back to where the
  user last flew.

### Added (editor: the rest of the spec's tool list)
- Ground grid in the viewport: fades with distance, X axis red and Z axis blue, adjustable spacing.
- Physics debug drawing: collider wireframes colored by body type, in edit and play mode.
- Gizmo axes in world or local space (toolbar, X key). Moves and rotations are converted into the
  parent's space, and scaling uses the entity's own axes.
- Script hot reload in the editor, in edit and play mode (on by default).
- View settings for all of the above through the `get_view`/`set_view` commands; they are never
  saved or undone. View menu, plus shortcuts G (grid) and P (physics).
- Engine: `wpe_engine_set_debug_draw` (grid, physics wireframes), drawn after post-processing and
  depth tested.
- Physics: `wpe_physics_sync` updates bodies for an edited world without stepping.
- Tests: view settings and overlays, edit-mode physics, hot reload in the editor, `wpe_physics_sync`.

### Fixed
- A collider rescaled in the editor kept its old size in play mode, because shapes are built for
  the world scale they were created with. Edit mode now rebuilds them.

### Changed (editor performance)
- The editor window draws its interface on the GPU through SDL's renderer (a C backend after Dear
  ImGui's `imgui_impl_sdlrenderer3`) instead of the software rasterizer. Measured at 1600x900:
  - before: about 13 ms per frame for the interface alone, so frame rates were capped well below the
    display's refresh rate;
  - after: the editor reaches the display's refresh rate (about 236 fps on a 240 Hz display).
  - The game view is still rendered by the engine.
- Headless runs keep the software path. In a running editor, `screenshot` with target `"editor"`
  reads back the frame the window showed.
- Platform: `wpe_window_renderer` gives hosts that draw the window themselves its SDL renderer
  (opaque `WPE_PlatformRenderer`).
- UI backend API: `wpe_ui_create` takes the renderer (or NULL for software); `wpe_ui_present`,
  `wpe_ui_capture` and `wpe_ui_output_size` are new. `wpe_ui_set_image` replaces
  `wpe_ui_texture_id`.
- Test: the GPU path, run on SDL's software `SDL_Renderer`, must draw the same frame as the
  software path.
- Vertices for SDL are interleaved. SDL's software renderer reads UVs with the color stride in its
  rectangle fast path, so separate arrays crashed it (found by the new test, about 70% of runs).

### Fixed (editor, after hands-on testing)
- The rotate gizmo draws one colored ring per axis instead of handles that looked like the move
  gizmo's; dragging follows the ring's direction where it was grabbed, and the angle is shown.
- Dragging a field flickered every field below it: the inspector and environment panels stopped
  drawing after the changed field. They now draw everything and apply the change afterwards.
- Field IDs could collide with their component header (the `mesh` field of the `mesh` component);
  every field has its own ID scope.

### Changed
- Editor look: rounded widgets, more spacing, a dark palette with an amber accent, and a fixed
  column for field names in the inspector and environment.
- Spec: the viewport keeps its fly camera rather than Blender-style orbit navigation (user's
  decision after testing).
- `format` and `lint` also cover `editor/`, `runtime/` and `tools/` (two unchecked `atoi` calls in
  the tools were replaced).
- Enumeration errors in scene and project files name the rejected value.
- Command-line programs (`wpe_pak`, the new `wpe_export` and `wpe_runtime`) build into `build/bin/`.
- `WPE_PakEntryInfo.offset` is the byte offset in the file, which includes the embedding offset for
  archives appended to another file.
- The scripting integration test is replaced by the master scene test (`integration_full_scene`):
  the API tour now runs inside `scenes/test_full.scene` under the engine runtime.
- Example scripts read their settings from script properties (`spinner.luau`: speed;
  `orbit_light.luau`: radius, speed, height).
- **BREAKING** Assets are shared through a reference-counted asset manager instead of borrowed
  pointers: `WPE_MeshRenderer`/`WPE_Animator` hold a `model_asset` handle (the `model` pointer is
  resolved by the component's add hook), `WPE_Collider.model` is a handle,
  `wpe_graphics_register_components(ecs, assets)` and `wpe_model_instantiate(ecs, assets, handle,
  ...)` take the manager, and `wpe_script_host_register_prefab()` takes a handle.
- **BREAKING** `WPE_ScriptHostDesc` takes `assets` (scripts and prefabs are asset paths in its
  VFS) instead of `asset_root`, `jobs` and `max_texture_size`; a missing script file is reported
  as `WPE_RESULT_ERROR_NOT_FOUND`. `WPE_PhysicsDesc` gains `assets` (for convex/mesh colliders).

### Added
- Engine runtime (`src/engine`): `WPE_Engine` owns every subsystem of a running game, reads
  `project.json`, loads scenes, runs the frame loop (input, fixed-step simulation, scripts,
  animation, audio, rendering with the scene's post-processing and the scripts' 2D drawing on top)
  and performs scene switches and quits requested by scripts. Headless mode renders without a
  window and mixes audio without a device.
- Scene files (`engine/scene_file.h`, format in `docs/scenes.md`): JSON scenes with every built-in
  component, file-local entity references, model instances (`"instance"`), script properties, the
  environment (render settings, fog, shadows, up to 8 post effects, gravity, music) and game
  components through serializers. Loading is strict (errors name the line) and atomic; saving is
  lossless and stable (load-save cycles reproduce the text).
- Project files (`engine/project.h`, `docs/runtime.md`): name, display, start scene, fixed rate,
  audio levels, script limits, named prefabs and input actions.
- Input (`src/input`): keyboard (physical keys), mouse (framebuffer coordinates, deltas, wheel,
  capture) and gamepads (standard layout, up to 4 player slots, hot-plug, radial stick and trigger
  dead zones, rumble) with named actions bound across devices, per player or for any player.
- `wpe_runtime`: plays a project directory, an archive, or the game embedded in its own executable;
  `--headless`, `--frames`, `--fixed-dt` and `--screenshot` for automated runs, `--watch` for hot
  reload. A windowed program on Windows that still logs to a parent terminal; statically linked
  compiler runtimes.
- Game export: `wpe_export` (and `wpe_export_game()`) validates a project, packs it and appends the
  archive to the runtime, producing one self-contained game executable.
- `.pak` embedding: archives appended to another file are found through a trailer
  (`wpe_pak_probe`, `wpe_pak_embed`); `wpe_pak_create_from_directory` packs a directory (used by the
  tool and export).
- Scripting: input (`wpe.action_*`, `wpe.key_*`, `wpe.mouse_*`, `wpe.set_mouse_captured`,
  `wpe.gamepad_*`, `wpe.rumble`), game services (`wpe.load_scene`, `wpe.quit`, `wpe.set_camera`,
  `wpe.get_camera`, `wpe.screen_size`), 2D drawing (`wpe.draw_text`, `wpe.draw_rect`,
  `wpe.text_size`, `wpe.color`), `wpe.find`, `velocity` in `wpe.add_rigidbody`, and script
  properties (`wpe_script_set_property`, `wpe_script_visit_properties`, `wpe_script_path`).
- Primitive model files (`.prim`): planes, boxes and spheres with a material, described in JSON and
  loaded as models; `wpe_model_create_sphere`.
- Core: strict JSON reader and pretty-printing writer (`core/json.h`). ECS:
  `wpe_ecs_component_size`, `wpe_ecs_spawn_serial`. Physics: `WPE_RigidBody.initial_velocity`, and
  `wpe_physics_create_bodies` (bodies exist right after a scene loads, before the first step).
  Platform: window event handlers, a window-less event pump, relative mouse mode, window titles,
  fullscreen windows, the executable's path, file renaming and executable permissions, console
  attachment and error message boxes.
- The demo game (`assets/`): `project.json`, a playable third-person scene (`scenes/demo.scene`:
  a rolling ball with camera-relative movement, jumping, throwing crates, rumble on hard landings,
  a trigger zone, and a HUD that shows every connected gamepad's live state) and the master test
  scene (`scenes/test_full.scene`) with every component type, edge cases (an entity without
  components, extreme transforms, a 2000-entity spawn, prefab cycles) and four post effects.
- Tests: JSON, input (real SDL events and SDL virtual gamepads: edges, actions, dead zones,
  triggers, slots, hot-plug, rumble), embedded archives, primitive models, script properties and
  services, project and scene files (round trips, 40+ rejected mistakes with rollback, game
  components), the engine (scene switching, quitting, saving, headless rendering) and export, the
  60-second master scene test, and an export round trip that plays the exported executable.
- Virtual file system (`src/vfs`): asset paths over mounted directories and `.pak` archives
  (later mounts override earlier ones), whole-file reads, streaming, listing, change times and path
  validation/normalization. glTF models load through it, including `..` references.
- `.pak` archives: format version 1 (documented in `docs/assets.md`) with per-file zstd
  compression where it pays off, CRC-32 integrity checks, a sorted index and strict validation;
  writer and reader APIs and the `wpe_pak` tool (create/list/verify/extract; reproducible output).
- Asset manager (`assets/asset_manager.h`): generational, reference-counted handles cached by type
  and path, built-in model and font loaders, code-created assets (`wpe_asset_add`), user asset
  types, and leak reports at shutdown.
- Audio (`src/audio`, miniaudio 0.11.25): WAV/FLAC/MP3 sound assets decoded once and shared, 3D
  `WPE_AudioSource` components (distance attenuation, panning, looping, pitch), one-shot voices
  with stealing, streamed music with crossfades (also straight from archives), master/effects/music
  buses, a listener that follows an entity, and a device-less mode rendered on demand (tests,
  headless runs, machines without audio hardware).
- Scripting: `wpe.play_sound`, `wpe.stop_sound`, `wpe.add_audio_source`,
  `wpe.remove_audio_source`, `wpe.set_audio_playing`, `wpe.is_audio_playing`, `wpe.play_music`,
  `wpe.stop_music`, `wpe.set_volume`, `wpe.get_volume` and the `wpe.BUS_*` constants.
- Platform: file streams (`wpe_file_open/read/write/seek/...`), recursive directory walks and
  directory creation/removal. Core: CRC-32.
- Samples: `script_demo` plays impact thuds (louder for harder hits) and an ambient music loop
  (`--mute`), and runs entirely from an archive with `--pak`; all samples load through the VFS.
  Synthesized demo sounds in `assets/sounds` and `assets/music`.
- Tests: VFS and archive tests (round trips, corruption, priority, streaming, listing), asset
  manager tests (caching, references, stale handles, custom types, glTF from archives), audio
  tests (rendered without a device: playback, pitch, buses, panning, attenuation, sources, voice
  stealing, streamed and crossfaded music), script audio API tests, a `wpe_pak` round trip, and
  audio in the 60-second integration test. Golden images are unchanged.
- Dependencies: zstd v1.5.7 and miniaudio 0.11.25 (both on the approved list).
- Physics (`src/physics`): Box3D v0.1.0 rigid bodies driven by the `WPE_RigidBody` (static,
  kinematic, dynamic; damping, gravity scale, rotation lock, continuous collision) and
  `WPE_Collider` (box, sphere, capsule, convex hull and triangle mesh from model meshes; offset,
  density, friction, restitution, triggers) components. World scale is baked into shapes; a
  collider without a rigid body becomes static level geometry. Each fixed step creates missing
  bodies, follows game-code moves (kinematic bodies move with velocity so they push; others
  teleport), simulates, writes poses back into local transforms (parent-relative) and reports
  contact/trigger begin/end events. Raycasts, forces, impulses, velocities, gravity, refresh after
  settings changes, statistics and wireframe debug drawing. Box3D allocates through `wpe_alloc`
  and reports assertions through the engine.
- Scripting: `wpe.add_rigidbody`, `wpe.add_collider`, `wpe.remove_rigidbody`,
  `wpe.remove_collider`, `wpe.apply_force`, `wpe.apply_impulse`, `wpe.get/set_velocity`,
  `wpe.raycast`, `wpe.get/set_gravity`, body/collider constants, and the callbacks
  `on_collision_enter/exit(other)` and `on_trigger_enter/exit(other)` dispatched by
  `wpe_script_host_dispatch_physics()`. `WPE_ScriptHostDesc.physics` enables them.
- Graphics: `graphics/debug_lines.h`, depth-tested screen-space-width 3D lines drawn after the
  scene and before 2D.
- `script_demo` uses physics: boxes fall, tumble and get batted away by the spinning (kinematic)
  helmets, then remove themselves after landing; `--debug-physics` draws collider wireframes.
- Tests: physics unit tests (resting, restitution, contacts, triggers, raycasts, teleports,
  component removal, determinism, rotation lock, parenting, scaling, capsules, mesh/convex
  colliders, kinematic carrying, forces, refresh, debug drawing), script physics tests, a
  physics stress test, and physics in the 60-second scripting integration test.
- Dependency: Box3D v0.1.0 (MIT).
- Scripting (`src/script`): Luau 0.742 VM host with per-entity scripts (`on_start`,
  `on_update`, `on_fixed_update`, `on_destroy`, `on_reload`), sandbox (safe libraries only,
  read-only globals, per-file environments, asset-root path checks), per-callback time budget,
  VM memory limit, error isolation with tracebacks, hot reload preserving instance state, named
  and path-based prefabs, and the `wpe` API (entities, hierarchy, transforms, lights,
  visibility, animation, time). API reference in `docs/scripting.md`.
- Core: fixed-timestep clock (`core/fixed_step.h`) with spiral-of-death protection.
- ECS: `wpe_ecs_unregister_component`.
- Math: `wpe_quat_to_euler_xyz`. Platform: `wpe_file_modified_time`.
- Example scripts (`assets/scripts`), `samples/script_demo` (fixed-step game loop, `--watch`
  hot reload), and an integration test running the full scripting API for 60 simulated seconds.
- Lighting: `WPE_Light` component (directional/point/spot). Hybrid shading: per-vertex lighting
  for ambient, up to 4 point/spot lights per object and the sun; per-pixel sun shadows and
  normal-mapped sun lighting. Ambient is also reflected specularly.
- Renderer: crack-free adaptive subdivision of near-camera triangles before vertex shading
  (`subdivision_levels`, `vertex_lerp`), depth-only draws, 32 varyings, writable framebuffer
  access between frames.
- Shadows: texel-snapped orthographic shadow map for the main directional light with 3x3 PCF.
- Fog (linear/exponential) in the material shader.
- Post-processing chain (`graphics/postfx.h`): multi-pass, row-parallel effects with SSAO,
  chromatic aberration, PS1-style dither/quantization, vignette and color adjustment.
- Assets: tangent generation for normal-mapped meshes without tangents; procedural plane/box
  models and `wpe_model_create_mesh`.
- `samples/lighting_demo`; golden images for lights/shadows and post-processing.
- Assets (`src/assets`): glTF 2.0 / GLB loader (meshes, materials, textures, nodes, skins,
  animations; strips/fans, flat normals, data URIs, KHR_texture_transform, emissive_strength,
  specular-glossiness, unlit, transmission approximation, mesh quantization; parallel texture
  decoding with optional downscaling), JPEG/PNG decoding, bitmap font sheets.
- Renderer: mipmapped textures (sRGB-correct mip generation, nearest/bilinear/trilinear, wrap
  modes) and exact per-pixel UV derivatives from the rasterizer for LOD selection.
- Graphics (`src/graphics`): MeshRenderer/Camera/Animator components, model instantiation into
  entities, keyframe animation (linear/step/cubic spline), CPU skinning in the vertex shader,
  material shader (diffuse/specular/gloss, per-pixel metallic-roughness conversion, alpha
  mask/blend/dither, emissive, occlusion), scene rendering with frustum culling and depth sorting,
  batched 2D drawing with pixel-exact bitmap text.
- Platform: UTF-8 safe whole-file reading.
- `samples/model_viewer`; golden images for a textured model with text and a skinned figure.
- Dependencies: cgltf v1.15, stb_image (pinned commit), both approved.
- Renderer (`src/renderer`): multithreaded tile-based software rasterizer with C vertex/fragment
  shaders, homogeneous clipping with guard band, top-left fill rule, perspective-correct varyings,
  depth test/write, culling, sort keys, opaque/alpha/additive/Bayer-dithered-alpha blending,
  deterministic output for any thread count, allocation-free steady-state frames.
- Built-in vertex-color shader program.
- Jobs (`src/jobs`): worker pool with deterministic `parallel_for`.
- Platform (`src/platform`): SDL3 window with letterboxed nearest-neighbor presentation, timing,
  PNG load/save.
- Core: frame arena allocator (`core/arena.h`).
- Math: perspective/orthographic/look-at matrices, matrix × vec4.
- `samples/spinning_cubes` demo (`--frames`, `--screenshot` for automated runs).
- Golden-image test infrastructure (`tests/golden`, `WPE_UPDATE_GOLDEN=1` to regenerate).
- Dependency: SDL3 3.4.8 (static, FetchContent, hash-pinned).
- ECS (`src/ecs`): generational 32-bit entities with slot retirement, sparse-set component pools,
  add/remove hooks, queries with include/exclude masks, deferred despawn, pool views.
- Math (`src/math`): vector/quaternion/matrix types and operations wrapping cglm v0.9.7.
- Scene (`src/scene`): Transform/Hierarchy/Name components, parenting with cycle checks and
  keep-world reparenting, recursive destroy, non-recursive world-matrix propagation.
- Stress tests: randomized ECS operations checked against a reference model; 10k-entity transform
  update benchmark (Release budget 4 ms).
- clang-format / clang-tidy configuration.
- CMake + Ninja build with C23, warnings-as-errors, optional sanitizers, `format`/`lint`/`test_all` targets.
- Core module: `WPE_Result` codes, leveled module-tagged logging with sinks, `wpe_assert`/`wpe_check`,
  tracked allocation (`wpe_alloc`, `wpe_free`, …) with leak statistics.
- Unit test framework with per-test leak detection and engine-assert capture.
- GitHub Actions CI for Linux (GCC 14) and Windows (MSYS2 UCRT64 GCC).

### Changed
- ECS `on_remove` hooks now run in descending component type id order (higher-level components
  such as scripts see transform/hierarchy intact during teardown).
- **BREAKING**: `WPE_SceneRenderSettings` replaced its single `light` with ambient, fog, shadow,
  subdivision and default-sun settings; lights now come from `WPE_Light` entities.
- **BREAKING**: `WPE_MAX_VARYINGS` raised to 32; `WPE_ShaderProgram` gained `vertex_lerp`.
- **BREAKING**: `wpe_assert_fail` is now `[[noreturn]]`; an assert handler that returns aborts the process.
