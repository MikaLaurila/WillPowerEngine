-- Exercises every function of the `wpe` scripting API. Part of the master test scene
-- (scenes/test_full.scene), which the scene test runs for 60 simulated seconds, and a living
-- reference. Fails loudly via assert. wpe.load_scene and wpe.quit end the scene, and wpe.net_host,
-- wpe.net_join and wpe.net_find_games open network sockets, so the engine tests cover them instead.
local JudgementCut = require("scripts/lib/judgement_cut")
local Tour = {}

local function near(a, b, eps)
	return math.abs(a - b) <= (eps or 1e-4)
end

local function vnear(a, b, eps)
	return near(a.x, b.x, eps) and near(a.y, b.y, eps) and near(a.z, b.z, eps)
end

function Tour:on_start()
	local e = self.entity
	wpe.log("api tour starting on", e)

	-- Names and liveness.
	wpe.set_name(e, "tour")
	assert(wpe.get_name(e) == "tour")
	assert(wpe.is_alive(e))
	assert(wpe.find("tour") == e) -- look entities up by name once, then keep the handle
	assert(wpe.find("no such entity") == nil)
	local named = wpe.find_all("tour")
	assert(#named == 1 and named[1] == e)
	assert(#wpe.find_all("no such entity") == 0)

	-- Transforms.
	wpe.set_position(e, vector.create(1, 2, 3))
	assert(wpe.get_position(e) == vector.create(1, 2, 3))
	wpe.set_rotation(e, vector.create(0.1, 0.2, 0.3))
	assert(vnear(wpe.get_rotation(e), vector.create(0.1, 0.2, 0.3)))
	wpe.set_scale(e, vector.create(1, 2, 1))
	assert(wpe.get_scale(e) == vector.create(1, 2, 1))
	wpe.set_scale(e, 1)

	-- Hierarchy and world-space queries.
	self.child = wpe.spawn("tour_child")
	wpe.set_parent(self.child, e, false)
	wpe.set_position(self.child, vector.create(0, 1, 0))
	assert(wpe.get_parent(self.child) == e)
	assert(#wpe.children(e) == 1)
	assert(wpe.get_world_position(self.child).y > 2)
	-- Child order (the UI's draw order): the second child moves first, then past the end (last).
	local second = wpe.spawn("tour_second_child")
	wpe.set_parent(second, e, false)
	assert(wpe.get_sibling_index(self.child) == 1 and wpe.get_sibling_index(second) == 2)
	wpe.set_sibling_index(second, 1)
	assert(wpe.children(e)[1] == second and wpe.get_sibling_index(self.child) == 2)
	wpe.set_sibling_index(second, 99)
	assert(wpe.children(e)[2] == second)
	assert(not pcall(wpe.set_sibling_index, e, 1)) -- a root
	assert(not pcall(wpe.set_sibling_index, second, 0))
	wpe.destroy(second)
	wpe.set_parent(self.child, nil) -- keeps its world placement by default
	assert(wpe.get_parent(self.child) == nil)

	-- Orientation helpers.
	self.pointer = wpe.spawn("tour_pointer")
	wpe.look_at(self.pointer, vector.create(0, 0, -5))
	assert(vnear(wpe.forward(self.pointer), vector.create(0, 0, -1)))
	wpe.rotate(self.pointer, vector.create(0, 1, 0), math.pi / 2)

	-- Lights.
	wpe.set_light(self.pointer, { type = wpe.LIGHT_SPOT, intensity = 2, range = 5, inner_cone = 0.2, outer_cone = 0.4 })
	local light = wpe.get_light(self.pointer)
	assert(light.type == wpe.LIGHT_SPOT and light.range == 5)
	wpe.remove_light(self.pointer)
	assert(wpe.get_light(self.pointer) == nil)

	-- Prefabs, visibility, animation.
	self.figure = wpe.instantiate("figure", vector.create(-2, 0, 0))
	-- Prefab files instantiate by asset path (or by a project prefab name mapped to one).
	local crate = wpe.instantiate("prefabs/crate.prefab", vector.create(6, 3, 6))
	assert(wpe.get_position(crate).y == 3, "prefab instance placed")
	wpe.destroy(crate)
	wpe.set_visible(self.figure, false)
	wpe.set_visible(self.figure, true)
	wpe.set_unlit(self.figure, true)
	wpe.set_unlit(self.figure, false)
	wpe.set_reflection(self.figure, 0.6)
	assert(not pcall(wpe.set_reflection, self.figure, 1.5))
	wpe.set_reflection(self.figure, 0)
	wpe.set_snow(self.figure, 0.7) -- (snow settling on what faces up)
	assert(not pcall(wpe.set_snow, self.figure, -0.1))
	wpe.set_snow(self.figure, 0)
	wpe.set_depth_bias(self.figure, 2) -- (a layer lying on something wins its depth ties)
	assert(not pcall(wpe.set_depth_bias, self.figure, -1) and not pcall(wpe.set_depth_bias, self.figure, 17))
	wpe.set_depth_bias(self.figure, 0)
	wpe.set_glow(self.figure, 0.5) -- (shines for a bloom effect; emissive light does anyway)
	wpe.set_post_layer(self.figure, 1) -- (effects whose skip_layers have bit 1 leave it alone)
	assert(not pcall(wpe.set_glow, self.figure, 2) and not pcall(wpe.set_post_layer, self.figure, 8))
	assert(not pcall(wpe.set_post_layer, self.figure, 0.5))
	wpe.set_glow(self.figure, 0)
	wpe.set_post_layer(self.figure, 0)
	-- Dissolving: a noise pattern eats the model away with a glowing edge (tween the amount for deaths, spawns).
	assert(wpe.get_dissolve(self.figure) == 0)
	wpe.set_dissolve(self.figure, 0.5, { edge = 0.1, color = wpe.color(0.3, 0.8, 1), scale = 0.1 })
	local dissolve, look = wpe.get_dissolve(self.figure)
	assert(near(dissolve, 0.5) and near(look.edge, 0.1) and near(look.scale, 0.1) and look.color == wpe.color(0.3, 0.8, 1))
	assert(not pcall(wpe.set_dissolve, self.figure, 1.5) and not pcall(wpe.set_dissolve, self.figure, 0.5, { scale = 0 }))
	local bare = wpe.spawn("tour no mesh")
	assert(not pcall(wpe.set_dissolve, bare, 0.5) and wpe.get_dissolve(bare) == nil)
	wpe.destroy(bare)
	wpe.set_dissolve(self.figure, 0)
	-- Coating: stone, ice or char grows over the model in a noise pattern (or from a point), its front an edge.
	assert(wpe.get_coat(self.figure) == 0)
	wpe.set_coat(self.figure, 0.6, { color = wpe.color(0.5, 0.5, 0.48), mottle = 0.4, shine = 0.2, edge = 0.1,
		edge_color = wpe.color(1, 0.4, 0.1, 1), scale = 0.2, from = vector.create(0, 1, 0), spread = 2, inward = true })
	local coat, coating = wpe.get_coat(self.figure)
	assert(near(coat, 0.6) and near(coating.mottle, 0.4) and near(coating.shine, 0.2) and near(coating.edge, 0.1))
	assert(near(coating.scale, 0.2) and near(coating.spread, 2) and coating.inward and coating.from == vector.create(0, 1, 0))
	assert(coating.color == wpe.color(0.5, 0.5, 0.48) and coating.edge_color == wpe.color(1, 0.4, 0.1, 1))
	assert(not pcall(wpe.set_coat, self.figure, -0.1) and not pcall(wpe.set_coat, self.figure, 0.5, { shine = 2 }))
	assert(not pcall(wpe.set_coat, self.figure, 0.5, { from = 1 }) and not pcall(wpe.set_coat, self.figure, 0.5, { inward = 1 }))
	wpe.set_coat(self.figure, 0, { spread = 0, inward = false })
	-- Holograms: a mesh turning into a flickering projection.
	assert(wpe.get_hologram(self.figure) == 0)
	wpe.set_hologram(self.figure, 0.8, { color = wpe.color(1, 0.8, 0.3, 1), lines = 4, flicker = 0.3, glitch = 0.1 })
	local projected, projection = wpe.get_hologram(self.figure)
	assert(near(projected, 0.8) and projection.lines == 4 and near(projection.flicker, 0.3) and near(projection.glitch, 0.1))
	assert(projection.color == wpe.color(1, 0.8, 0.3, 1))
	assert(not pcall(wpe.set_hologram, self.figure, 2) and not pcall(wpe.set_hologram, self.figure, 1, { lines = -1 }))
	wpe.set_hologram(self.figure, 0)
	assert(wpe.get_hologram(self.figure) == 0 and near(select(2, wpe.get_hologram(self.figure)).glitch, 0.1))
	wpe.set_shadows(self.figure, { cast = false, receive = false })
	wpe.set_shadows(self.figure, { cast = true })
	wpe.set_shadows(self.figure, { receive = true })
	assert(not pcall(wpe.set_shadows, self.figure, { cast = 1 }))
	-- A hit flash and a fade (an afterimage's look), then back to normal.
	wpe.set_overlay(self.figure, wpe.color(1, 1, 1, 0.8))
	wpe.set_transparency(self.figure, 0.5)
	assert(not pcall(wpe.set_transparency, self.figure, -0.1))
	wpe.set_clip_plane(self.figure, wpe.get_world_position(self.figure) + vector.create(0, 1, 0), vector.create(0, 1, 0.3),
		wpe.color(0.5, 0, 0))
	assert(not pcall(wpe.set_clip_plane, self.figure, vector.create(0, 0, 0), vector.create(0, 0, 0)))
	wpe.set_clip_plane(self.figure)
	-- A chunk: in front of three planes at once.
	local at = wpe.get_world_position(self.figure) + vector.create(0, 1, 0)
	wpe.set_clip_planes(self.figure, { { at, vector.create(1, 0, 0) }, { at, vector.create(0, 1, 0) }, { at, vector.create(0, 0, 1) } },
		wpe.color(0.5, 0, 0))
	assert(not pcall(wpe.set_clip_planes, self.figure, { { at, vector.create(1, 0, 0) }, { at, vector.create(0, 1, 0) },
		{ at, vector.create(0, 0, 1) }, { at, vector.create(-1, 0, 0) } }))
	wpe.set_clip_planes(self.figure, nil)
	wpe.set_overlay(self.figure)
	wpe.set_transparency(self.figure, 0)
	wpe.play_animation(self.figure, 1, true)
	wpe.animation_time(self.figure, 0.25)
	assert(near(wpe.animation_time(self.figure), 0.25))
	-- By name, crossfading over 0.3 s; speed; what's playing.
	local clip = wpe.get_animation(self.figure)
	assert(clip.index == 1 and clip.playing and clip.loop and clip.duration > 0 and #clip.names >= 1)
	wpe.play_animation(self.figure, clip.names[1], true, 0.3)
	assert(wpe.get_animation(self.figure).fading and near(wpe.animation_time(self.figure), 0))
	assert(wpe.animation_speed(self.figure, 1.5) == 1.5 and wpe.animation_speed(self.figure) == 1.5)
	wpe.animation_speed(self.figure, 1)
	assert(not pcall(wpe.play_animation, self.figure, "no such clip"))
	assert(not pcall(wpe.play_animation, self.figure, 1, true, -1))
	-- A layer: the clip again over the upper body only (from the torso's second joint down), fading in.
	assert(wpe.get_layer(self.figure) == nil)
	wpe.play_layer(self.figure, clip.names[1], "torso_joint_2", false, 0.1)
	local layer = wpe.get_layer(self.figure)
	assert(layer.index == 1 and layer.bone == "torso_joint_2" and layer.playing and not layer.loop)
	assert(layer.weight == 0 and not layer.stopping and layer.duration > 0)
	assert(not pcall(wpe.play_layer, self.figure, 1, "no such bone"))
	assert(not pcall(wpe.play_layer, self.figure, "no such clip", "torso_joint_2"))
	assert(not pcall(wpe.stop_layer, self.figure, -1))
	wpe.stop_layer(self.figure, 0.2)
	assert(wpe.get_layer(self.figure).stopping)

	-- Scripts attaching scripts, and deferred destruction.
	self.temp = wpe.spawn("tour_temp")
	assert(wpe.attach_script(self.temp, "scripts/spinner.luau"))
	assert(not pcall(wpe.get_position, 4294967295)) -- invalid handles raise errors

	-- Physics (the host provides a ground collider with its top at y = 0).
	self.ball = wpe.spawn("tour_ball")
	wpe.set_position(self.ball, vector.create(8, 3, 8))
	wpe.add_rigidbody(self.ball, {
		type = wpe.BODY_DYNAMIC,
		linear_damping = 0.1,
		angular_damping = 0.1,
		gravity_scale = 1,
		lock_rotation = false,
		continuous = true,
		velocity = vector.create(0, 0.5, 0), -- initial velocity
	})
	wpe.add_collider(self.ball, { shape = wpe.COLLIDER_SPHERE, radius = 0.5, density = 2, friction = 0.5, restitution = 0.1 })
	wpe.set_velocity(self.ball, vector.create(0, 1, 0))
	assert(vnear(wpe.get_velocity(self.ball), vector.create(0, 1, 0)))
	wpe.apply_impulse(self.ball, vector.create(0.1, 0, 0))
	wpe.apply_force(self.ball, vector.create(0, 0, 1))
	local body = wpe.get_rigidbody(self.ball)
	assert(body.type == wpe.BODY_DYNAMIC and body.continuous and not body.lock_rotation and near(body.linear_damping, 0.1))

	self.pillar = wpe.spawn("tour_pillar")
	wpe.set_position(self.pillar, vector.create(-8, 1, -8))
	wpe.add_rigidbody(self.pillar, { type = wpe.BODY_KINEMATIC })
	wpe.add_collider(self.pillar, { shape = wpe.COLLIDER_CAPSULE, radius = 0.3, height = 2, offset = vector.create(0, 0, 0), layer = 2, ignore_layers = { 2 } })
	local layer, ignored = wpe.get_collision_layer(self.pillar)
	assert(layer == 2 and #ignored == 1 and ignored[1] == 2)
	wpe.set_collision_layer(self.pillar, 3, { 1, 3 })
	layer, ignored = wpe.get_collision_layer(self.pillar)
	assert(layer == 3 and #ignored == 2 and ignored[1] == 1 and ignored[2] == 3)
	assert(not pcall(wpe.set_collision_layer, self.pillar, 32))
	-- Queries can skip layers: the pillar (layer 3 now) isn't seen.
	local through = wpe.raycast(vector.create(-8, 1, -6), vector.create(0, 0, -1), 4, { ignore_layers = { 3 } })
	assert(through == nil or through.entity ~= self.pillar)
	wpe.set_collision_layer(self.pillar, 0)
	wpe.remove_collider(self.pillar)
	wpe.remove_rigidbody(self.pillar)
	assert(wpe.get_rigidbody(self.pillar) == nil)
	-- Without a rigid body a collider is static level geometry; this one is a trigger hull from a prefab.
	wpe.add_collider(self.pillar, { shape = wpe.COLLIDER_CONVEX, model = "box", mesh = 1, trigger = true })
	-- Without a model, a convex (or mesh) collider takes the shape of the entity's own mesh.
	-- (An instantiated model's meshes are on the entities of its nodes, under the returned root.)
	local block = wpe.instantiate("box", vector.create(-9, 3, 9))
	wpe.add_collider(wpe.children(block)[1], { shape = wpe.COLLIDER_CONVEX, trigger = true })
	wpe.destroy(block)

	local gravity = wpe.get_gravity()
	assert(gravity.y < 0)
	wpe.set_gravity(gravity)
	local hit = wpe.raycast(vector.create(20, 5, 20), vector.create(0, -1, 0), 10)
	assert(hit and near(hit.distance, 5, 1e-3) and hit.normal.y > 0.99 and wpe.get_name(hit.entity) == "ground")
	assert(wpe.raycast(vector.create(20, 5, 20), vector.create(0, 1, 0)) == nil)
	local ground = hit.entity
	assert(wpe.raycast(vector.create(20, 5, 20), vector.create(0, -1, 0), 10, { ignore = ground }) == nil)
	assert(wpe.raycast(vector.create(20, 5, 20), vector.create(0, -1, 0), 10, { triggers = true }).entity == ground)

	-- Shape casts and overlaps.
	local ball = { shape = wpe.COLLIDER_SPHERE, radius = 0.5 }
	hit = wpe.shape_cast(ball, vector.create(20, 5, 20), vector.create(0, -1, 0), 10)
	assert(hit and hit.entity == ground and near(hit.distance, 4.5, 1e-2) and hit.normal.y > 0.99)
	local slab = { shape = wpe.COLLIDER_BOX, size = vector.create(2, 0.2, 2), rotation = vector.create(0, 0.5, 0) }
	assert(near(wpe.shape_cast(slab, vector.create(20, 5, 20), vector.create(0, -1, 0)).distance, 4.9, 1e-2))
	local rod = { shape = wpe.COLLIDER_CAPSULE, radius = 0.2, height = 1 }
	assert(wpe.shape_cast(rod, vector.create(20, 5, 20), vector.create(0, 1, 0), 10, { ignore = ground }) == nil)
	local touching = wpe.overlap(ball, vector.create(20, 0.2, 20))
	assert(#touching == 1 and touching[1] == ground)
	assert(#wpe.overlap(ball, vector.create(20, 3, 20), { triggers = true }) == 0)
	assert(not pcall(wpe.overlap, { shape = wpe.COLLIDER_MESH }, vector.create(0, 0, 0)))

	-- UI toggles and sliders: values set by scripts (clamped and snapped) don't call on_change.
	local toggle, slider = wpe.find("tour toggle"), wpe.find("tour slider")
	assert(wpe.ui_value(toggle) == true and wpe.ui_value(toggle, false) == false)
	assert(near(wpe.ui_value(slider), 0.25) and near(wpe.ui_value(slider, 0.62), 0.6))
	assert(wpe.ui_value(slider, 7) == 1 and wpe.ui_value(slider, -1) == 0)
	assert(not pcall(wpe.ui_value, self.entity))
	-- Text fields: scripts set the text (cut at max_length; printable ASCII only) and start or stop editing.
	local field = wpe.find("tour field")
	assert(wpe.ui_value(field) == "42" and wpe.ui_value(field, "8080123") == "80801")
	assert(not pcall(wpe.ui_value, field, "caf\195\169") and wpe.ui_value(field) == "80801")
	assert(wpe.ui_editing() == nil and wpe.ui_edit(field) and wpe.ui_editing() == field and wpe.ui_focused() == field)
	assert(wpe.ui_edit(nil) and wpe.ui_editing() == nil)
	assert(not wpe.ui_edit(slider)) -- not a text field
	wpe.ui_value(field, "42")
	wpe.ui_focus(nil)

	-- Modules: loaded once, by path with or without ".luau".
	local util = require("scripts/lib/util")
	assert(require("scripts/lib/util.luau") == util, "a module loads once")
	assert(util.approach(0, 10, 3) == 3 and near(util.angle_delta(0, 1.5 * math.pi), -0.5 * math.pi))
	assert(not pcall(require, "scripts/lib/missing"))
	local parent, inner = wpe.spawn("tour_find_parent"), wpe.spawn("tour_find_inner")
	local leaf = wpe.spawn("tour_find_leaf")
	wpe.set_parent(inner, parent)
	wpe.set_parent(leaf, inner)
	assert(util.find_child(parent, "tour_find_leaf") == leaf and util.find_child(parent, "nothing") == nil)
	wpe.destroy(parent)
	assert(not pcall(require, "../outside"))

	-- Timers run on game time; a cancelled one never runs.
	self.timer_hits = 0
	self.ticks = 0
	wpe.after(0.5, function()
		self.timer_hits += 1
	end)
	local cancelled = wpe.after(0.5, function()
		error("a cancelled timer ran")
	end)
	assert(wpe.cancel(cancelled) and not wpe.cancel(cancelled))
	self.ticker = wpe.every(0.25, function()
		self.ticks += 1
	end)
	assert(not pcall(wpe.every, 0, function() end))

	-- Messages: another script's self, method calls that skip scripts without the method, broadcasts.
	assert(wpe.get_script(self.entity) == self)
	assert(wpe.send(self.entity, "add", 2, 3) == 5)
	assert(wpe.send(self.entity, "no_such_method") == nil)
	assert(wpe.get_script(self.ball) == nil and wpe.send(self.ball, "add", 1, 1) == nil) -- the ball has no script
	assert(wpe.broadcast("on_tour_ping", 7) >= 1 and self.pinged == 7)

	-- Saved data: tables of numbers, strings, booleans and vectors, nested.
	local data = { level = 3, name = "tour", alive = true, spot = vector.create(1, 2, 3), items = { "a", "b" }, deep = { x = { y = 1 } } }
	wpe.save_data("tour", data)
	local loaded = wpe.load_data("tour")
	assert(loaded.level == 3 and loaded.name == "tour" and loaded.alive == true and vnear(loaded.spot, data.spot))
	assert(#loaded.items == 2 and loaded.items[2] == "b" and loaded.deep.x.y == 1)
	wpe.save_data("tour_b", 1)
	wpe.save_data("tour_a", 2)
	local listed = wpe.list_data("tour_")
	assert(#listed == 2 and listed[1] == "tour_a" and listed[2] == "tour_b")
	assert(wpe.delete_data("tour_a") and wpe.delete_data("tour_b") and #wpe.list_data("tour_") == 0)
	assert(table.find(wpe.list_data(), "tour") ~= nil)
	assert(wpe.open_data_folder() == false) -- (headless)
	assert(wpe.delete_data("tour") and wpe.load_data("tour") == nil and not wpe.delete_data("tour"))
	assert(not pcall(wpe.save_data, "bad name!", 1))
	assert(not pcall(wpe.save_data, "tour", { f = print }))
	assert(not pcall(wpe.save_data, "tour", { [2] = 1 }))
	assert(not pcall(wpe.save_data, "tour", nil))

	-- Post effects at runtime: read, change, add and remove (the scene file's list is the starting point).
	local effects = wpe.get_postfx()
	local before = #effects
	assert(before >= 1 and type(effects[1].effect) == "string" and type(effects[1].enabled) == "boolean")
	wpe.set_postfx("vignette", { strength = 0.4, enabled = true })
	local vignette
	for _, effect in wpe.get_postfx() do
		if effect.effect == "vignette" then
			vignette = effect
		end
	end
	assert(vignette and near(vignette.strength, 0.4) and vignette.enabled)
	-- An added effect's id (over 1000) stays its handle while effects before it come and go.
	assert(wpe.postfx_room() == wpe.MAX_POSTFX - before)
	local wave = wpe.add_postfx({ effect = "shockwave", radius = 0.1, strength_pixels = 4 })
	local function the(id)
		for _, effect in wpe.get_postfx() do
			if effect.id == id then
				return effect
			end
		end
		return nil
	end
	assert(wave > 1000 and wpe.get_postfx()[before + 1].id == wave and the(wave).effect == "shockwave")
	assert(near(the(wave).radius, 0.1) and near(the(wave).width, 0.08)) -- defaults fill in
	wpe.set_postfx(wave, { radius = 9 }) -- clamped to its range
	assert(near(the(wave).radius, 4))
	wpe.set_postfx(before + 1, { length = 0.5, angle = 0.8 }) -- a straight cut's wave (by position too)
	assert(near(the(wave).length, 0.5) and near(the(wave).angle, 0.8))
	assert(not pcall(wpe.set_postfx, wave, { sparkle = 1 }))
	assert(not pcall(wpe.set_postfx, 99, {}) and not pcall(wpe.set_postfx, "radial_blur", {}))
	assert(not pcall(wpe.add_postfx, { effect = "sparkle" }))
	local blur = wpe.add_postfx({ effect = "radial_blur", strength = 0 })
	assert(blur ~= wave and wpe.postfx_room() == wpe.MAX_POSTFX - before - 2)
	wpe.remove_postfx(wave) -- the blur moves up a place; its id stays
	wpe.set_postfx(blur, the(blur)) -- an entry of get_postfx goes back as it is (its id and effect ignored)
	wpe.set_postfx(blur, { strength = 0.25 })
	assert(near(the(blur).strength, 0.25) and wpe.get_postfx()[before + 1].id == blur)
	assert(not pcall(wpe.set_postfx, wave, {}) and not pcall(wpe.remove_postfx, wave)) -- gone
	wpe.remove_postfx(blur)
	assert(#wpe.get_postfx() == before)
	-- Bloom: glowing pixels bleed light around them; skip_layers (every effect has it) spares post layers.
	local bloom = wpe.add_postfx({ effect = "bloom", radius_pixels = 1.5, skip_layers = 2 })
	assert(near(the(bloom).radius_pixels, 1.5) and the(bloom).threshold == 1 and the(bloom).skip_layers == 2)
	wpe.set_postfx(bloom, { skip_layers = 300 }) -- clamped (bits for layers 0..7)
	assert(the(bloom).skip_layers == 255)
	wpe.remove_postfx(bloom)
	-- Speed lines: streaks rushing out from a point round the screen's edges.
	local rush = wpe.add_postfx({ effect = "speed_lines", strength = 0.8, lines = 60, center_y = 0.4 })
	assert(near(the(rush).strength, 0.8) and the(rush).lines == 60 and the(rush).right == 1)
	wpe.remove_postfx(rush)
	-- Glitch: the picture breaking up like a bad video signal.
	local broken = wpe.add_postfx({ effect = "glitch", strength = 0.7, blocks = 12, calm = 0 })
	assert(near(the(broken).strength, 0.7) and the(broken).blocks == 12 and near(the(broken).rate, 14))
	wpe.remove_postfx(broken)
	-- Trails: a ribbon between two moving entities through where they were lately.
	local trail_base, trail_tip = wpe.spawn("tour trail base"), wpe.spawn("tour trail tip")
	wpe.set_position(trail_tip, vector.create(0, 1, 0))
	wpe.set_trail(trail_base, { base = trail_base, tip = trail_tip, lifetime = 0.3, blend = "alpha",
		color_start = wpe.color(1, 1, 1, 1), color_end = wpe.color(1, 1, 1, 0), width_end = 0.5, smoothing = 2 })
	local trail = wpe.get_trail(trail_base)
	assert(trail.tip == trail_tip and trail.blend == "alpha" and trail.emitting and near(trail.lifetime, 0.3))
	wpe.set_trail(trail_base, { emitting = false })
	assert(not wpe.get_trail(trail_base).emitting and wpe.get_trail(trail_base).smoothing == 2)
	assert(not pcall(wpe.set_trail, trail_base, { blend = "glow" }) and not pcall(wpe.set_trail, trail_base, { lifetime = 0 }))
	wpe.clear_trail(trail_base)
	assert(wpe.get_trail(trail_base).samples == 0)
	wpe.remove_trail(trail_base)
	assert(wpe.get_trail(trail_base) == nil and not pcall(wpe.clear_trail, trail_base))
	wpe.destroy(trail_base)
	wpe.destroy(trail_tip)
	-- Marks: what an entity leaves on the ground where it goes (skid marks, tracks), lasting, then fading.
	local wheel = wpe.spawn("tour wheel")
	assert(wpe.get_marks(wheel) == nil)
	wpe.set_marks(wheel, { width = 0.2, color = wpe.color(0.1, 0.1, 0.1, 0.8), lifetime = 5, fade = 2, spacing = 0.3 })
	local marks = wpe.get_marks(wheel)
	assert(marks.emitting and near(marks.width, 0.2) and near(marks.fade, 2) and marks.capacity == 512 and marks.blend == "alpha")
	wpe.set_marks(wheel, { strength = 0.5, emitting = false })
	assert(near(wpe.get_marks(wheel).strength, 0.5) and not wpe.get_marks(wheel).emitting and near(wpe.get_marks(wheel).spacing, 0.3))
	assert(not pcall(wpe.set_marks, wheel, { strength = 2 }) and not pcall(wpe.set_marks, wheel, { capacity = 0 }))
	assert(not pcall(wpe.set_marks, wheel, { blend = "glow" }))
	wpe.clear_marks(wheel)
	assert(wpe.get_marks(wheel).samples == 0)
	wpe.remove_marks(wheel)
	assert(wpe.get_marks(wheel) == nil and not pcall(wpe.clear_marks, wheel))
	wpe.destroy(wheel)
	-- Lightning: a branching arc from an entity to a point or another entity, a new shape every flicker.
	local coil, terminal = wpe.spawn("tour coil"), wpe.spawn("tour terminal")
	wpe.set_position(terminal, vector.create(3, 0, 0))
	assert(wpe.get_lightning(coil) == nil)
	wpe.set_lightning(coil, { target = terminal, branches = 5, voltage = 0.8, color = wpe.color(0.4, 0.6, 1, 0.5) })
	local arc = wpe.get_lightning(coil)
	assert(arc.target == terminal and arc.branches == 5 and near(arc.voltage, 0.8) and arc.visible and arc.blend == "additive")
	assert(near(arc.glow, 1) and arc.detail == 5 and arc.duration == 0)
	wpe.set_lightning(coil, { target = false, tip = vector.create(0, 2, 0), duration = 0.2, visible = false })
	assert(wpe.get_lightning(coil).target == nil and not wpe.get_lightning(coil).visible and wpe.get_lightning(coil).tip.y == 2)
	local shape = wpe.get_lightning(coil).shape
	wpe.strike_lightning(coil)
	arc = wpe.get_lightning(coil)
	assert(arc.visible and arc.shape == shape + 1 and near(arc.remaining, 0.2))
	assert(not pcall(wpe.set_lightning, coil, { voltage = 2 }) and not pcall(wpe.set_lightning, coil, { branches = 99 }))
	assert(not pcall(wpe.set_lightning, coil, { detail = 0 }) and not pcall(wpe.set_lightning, coil, { blend = "glow" }))
	wpe.remove_lightning(coil)
	assert(wpe.get_lightning(coil) == nil and not pcall(wpe.strike_lightning, coil))
	wpe.destroy(coil)
	wpe.destroy(terminal)
	-- Flames: burning up from an entity, leaning back from its movement.
	local brazier = wpe.spawn("tour brazier")
	assert(wpe.get_flame(brazier) == nil)
	wpe.set_flame(brazier, { height = 2, width = 0.8, color = wpe.color(0.3, 1, 0.5), blend = "additive" })
	local flame = wpe.get_flame(brazier)
	assert(flame.visible and near(flame.height, 2) and near(flame.width, 0.8) and flame.blend == "additive")
	assert(near(flame.strength, 1) and near(flame.speed, 2.5) and near(flame.trail, 0.5) and near(flame.glow, 1))
	assert(flame.color == wpe.color(0.3, 1, 0.5) and near(flame.tongues, 3) and flame.seed == 0)
	wpe.set_flame(brazier, { strength = 0.25, soft = 0.4, turbulence = 1, wind = 0, seed = 7, visible = false })
	flame = wpe.get_flame(brazier)
	assert(near(flame.strength, 0.25) and near(flame.height, 2) and flame.seed == 7 and not flame.visible) -- (The rest kept.)
	wpe.set_glow(brazier, 0.5)
	assert(near(wpe.get_flame(brazier).glow, 0.5))
	assert(not pcall(wpe.set_flame, brazier, { strength = 2 }) and not pcall(wpe.set_flame, brazier, { tongues = 0 }))
	assert(not pcall(wpe.set_flame, brazier, { height = -1 }) and not pcall(wpe.set_flame, brazier, { blend = "glow" }))
	wpe.remove_flame(brazier)
	assert(wpe.get_flame(brazier) == nil)
	wpe.destroy(brazier)
	-- Bulges: a swelling that travels through a floor with vertices to bend.
	local quake = wpe.spawn("tour quake", vector.create(0, 50, 0))
	assert(wpe.get_bulge(quake) == nil)
	wpe.set_bulge(quake, { height = 2, width = 3, lean = -0.5, rough = 0 })
	local bulge = wpe.get_bulge(quake)
	assert(bulge.visible and bulge.shape == "ridge" and near(bulge.height, 2) and near(bulge.width, 3))
	assert(near(bulge.length, 4) and near(bulge.radius, 0) and near(bulge.depth, 1) and near(bulge.lean, -0.5))
	wpe.set_bulge(quake, { shape = "ring", radius = 5, rough = 0.5, visible = false })
	bulge = wpe.get_bulge(quake)
	assert(bulge.shape == "ring" and near(bulge.radius, 5) and near(bulge.height, 2) and not bulge.visible) -- (The rest kept.)
	assert(wpe.get_bulge_lift(vector.create(5, 50, 0)) == 0) -- (Hidden.)
	assert(not pcall(wpe.set_bulge, quake, { shape = "square" }) and not pcall(wpe.set_bulge, quake, { width = 0 }))
	assert(not pcall(wpe.set_bulge, quake, { rough = 2 }) and not pcall(wpe.set_bend, quake, 2))
	wpe.set_bend(quake, 1) -- (No meshes: nothing to bend.)
	wpe.remove_bulge(quake)
	assert(wpe.get_bulge(quake) == nil)
	wpe.destroy(quake)
	-- Ropes: hanging from an entity, swinging under gravity and wind, tied to another or carrying one.
	local hook, lantern = wpe.spawn("tour hook"), wpe.spawn("tour lantern")
	wpe.set_position(hook, vector.create(0, 6, 0))
	assert(wpe.get_rope(hook) == nil)
	wpe.set_rope(hook, { carry = lantern, end_weight = 10, length = 2, segments = 6, color = wpe.color(0.5, 0.5, 0.55), wind = 0 })
	local rope = wpe.get_rope(hook)
	assert(rope.carry == lantern and rope.target == nil and rope.segments == 6 and near(rope.length, 2) and near(rope.end_weight, 10))
	assert(rope.lit and rope.visible and rope.blend == "cutout" and #rope.points == 0 and rope.image == nil)
	wpe.set_rope(hook, { image = "ui/panel.png", tile = 0.5, width_end = 0.5 })
	rope = wpe.get_rope(hook)
	assert(rope.image == "ui/panel.png" and near(rope.tile, 0.5) and rope.carry == lantern) -- (A new image keeps the rest.)
	wpe.set_rope(hook, { image = false, collider = lantern, collider_radius = 0.2, target = false, carry = false })
	rope = wpe.get_rope(hook)
	assert(rope.image == nil and rope.collider == lantern and rope.carry == nil)
	wpe.set_rope(hook, { collider = false, carry = lantern })
	wpe.set_glow(hook, 0.5)
	assert(near(wpe.get_rope(hook).glow, 0.5))
	wpe.reset_rope(hook)
	assert(not pcall(wpe.set_rope, hook, { segments = 0 }) and not pcall(wpe.set_rope, hook, { segments = 33 }))
	assert(not pcall(wpe.set_rope, hook, { damping = 2 }) and not pcall(wpe.set_rope, hook, { blend = "glow" }))
	assert(not pcall(wpe.set_rope, hook, { end_weight = 0.5 }) and not pcall(wpe.set_rope, hook, { image = "../x.png" }))
	wpe.after(0.2, function()
		-- (By now it has hung itself out under the hook, with the lantern on its end.)
		local hung = wpe.get_rope(hook)
		assert(#hung.points == 7 and near(hung.points[1].y, 6) and hung.end_point.y < 4.3)
		assert(math.abs(wpe.get_world_position(lantern).y - hung.end_point.y) < 1e-3)
		wpe.remove_rope(hook)
		assert(wpe.get_rope(hook) == nil and not pcall(wpe.reset_rope, hook))
		wpe.destroy(hook)
		wpe.destroy(lantern)
	end)
	-- Cloth: a sheet pinned to an entity (its top, its top corners, or its left edge on a pole), in the wind.
	local pole = wpe.spawn("tour pole")
	wpe.set_position(pole, vector.create(0, 6, 0))
	assert(wpe.get_cloth(pole) == nil)
	wpe.set_cloth(pole, { pin = "left", width = 1.6, height = 1, columns = 8, rows = 5, color = wpe.color(0.8, 0.1, 0.1) })
	local flag = wpe.get_cloth(pole)
	assert(flag.pin == "left" and flag.columns == 8 and flag.rows == 5 and near(flag.width, 1.6) and #flag.points == 0)
	assert(flag.lit and flag.visible and flag.blend == "cutout" and flag.image == nil and flag.collider == nil)
	wpe.set_cloth(pole, { image = "ui/panel.png", stiffness = 0.8, collider = hook, collider_radius = 0.3 })
	flag = wpe.get_cloth(pole)
	assert(flag.image == "ui/panel.png" and near(flag.stiffness, 0.8) and flag.pin == "left" and flag.collider == hook)
	wpe.set_cloth(pole, { image = false, collider = false })
	assert(wpe.get_cloth(pole).image == nil and wpe.get_cloth(pole).collider == nil)
	wpe.set_glow(pole, 0.25)
	assert(near(wpe.get_cloth(pole).glow, 0.25))
	wpe.reset_cloth(pole)
	assert(not pcall(wpe.set_cloth, pole, { columns = 1 }) and not pcall(wpe.set_cloth, pole, { rows = 17 }))
	assert(not pcall(wpe.set_cloth, pole, { pin = "middle" }) and not pcall(wpe.set_cloth, pole, { width = 0 }))
	wpe.after(0.2, function()
		-- (By now it is laid out on its pole: the pinned left edge straight down from the entity.)
		local hung = wpe.get_cloth(pole)
		assert(#hung.points == 40 and near(hung.points[1].y, 6, 1e-3) and near(hung.points[33].x, 0, 1e-3))
		wpe.remove_cloth(pole)
		assert(wpe.get_cloth(pole) == nil and not pcall(wpe.reset_cloth, pole))
		wpe.destroy(pole)
	end)
	-- Spring bones: an entity (a bone) swinging around the pose its animation gives it.
	local tail = wpe.spawn("tour tail")
	assert(wpe.get_spring_bone(tail) == nil)
	wpe.set_spring_bone(tail, { tip = vector.create(0, -0.5, 0), stiffness = 0.3, damping = 0.4, drag = 1, max_angle = math.rad(50) })
	local spring = wpe.get_spring_bone(tail)
	assert(spring.tip.y == -0.5 and near(spring.stiffness, 0.3) and near(spring.damping, 0.4) and near(spring.drag, 1))
	assert(near(spring.max_angle, math.rad(50)) and spring.gravity == 0 and near(spring.wind, 0.5) and spring.swing == nil)
	wpe.set_spring_bone(tail, { gravity = 2, wind = 0 })
	assert(near(wpe.get_spring_bone(tail).gravity, 2) and wpe.get_spring_bone(tail).tip.y == -0.5) -- (The rest kept.)
	assert(not pcall(wpe.set_spring_bone, tail, { stiffness = 2 }) and not pcall(wpe.set_spring_bone, tail, { tip = vector.create(0, 0, 0) }))
	assert(not pcall(wpe.set_spring_bone, tail, { max_angle = 4 }))
	wpe.reset_spring_bone(tail)
	wpe.after(0.2, function()
		local swung = wpe.get_spring_bone(tail)
		assert(swung.tip_point and swung.swing < 0.01) -- (Still: it keeps its pose.)
		wpe.remove_spring_bone(tail)
		assert(wpe.get_spring_bone(tail) == nil and not pcall(wpe.reset_spring_bone, tail))
		wpe.destroy(tail)
	end)
	-- Afterimages: fading copies of an entity's model left where it was.
	local dasher = wpe.spawn("tour dasher")
	assert(wpe.get_afterimages(dasher) == nil and not pcall(wpe.leave_afterimage, dasher))
	wpe.set_afterimages(dasher, { interval = 0.02, color = wpe.color(1, 0.5, 0.2, 0.6), offset = vector.create(0, 0, -0.25) })
	local ghosts = wpe.get_afterimages(dasher)
	assert(ghosts.emitting and near(ghosts.interval, 0.02) and near(ghosts.lifetime, 0.3) and ghosts.offset.z == -0.25)
	assert(ghosts.max_images == 16 and ghosts.images == 0 and near(ghosts.transparency, 0.35) and ghosts.visible)
	wpe.set_afterimages(dasher, { emitting = false, glow = 0.5 })
	assert(not wpe.get_afterimages(dasher).emitting and near(wpe.get_afterimages(dasher).interval, 0.02)) -- (The rest kept.)
	assert(not pcall(wpe.set_afterimages, dasher, { max_images = 33 }) and not pcall(wpe.set_afterimages, dasher, { transparency = 2 }))
	assert(not pcall(wpe.set_afterimages, dasher, { lifetime = -1 }))
	wpe.leave_afterimage(dasher)
	wpe.clear_afterimages(dasher)
	wpe.remove_afterimages(dasher)
	assert(wpe.get_afterimages(dasher) == nil and not pcall(wpe.clear_afterimages, dasher))
	wpe.destroy(dasher)
	-- Slashes: a ribbon sweeping along a Bezier curve when played; its head entity follows the head.
	local slash, slash_head = wpe.spawn("tour slash"), wpe.spawn("tour slash head")
	wpe.set_parent(slash_head, slash, false)
	wpe.set_slash(slash, { points = { vector.create(0, 0, 0), vector.create(1, 1, 0), vector.create(2, 1, 0), vector.create(3, 0, 0) },
		width = 0.2, length = 0.4, duration = 0.25, head = slash_head, blend = "alpha", segments = 8 })
	local info = wpe.get_slash(slash)
	assert(not info.playing and info.head == slash_head and info.blend == "alpha" and info.segments == 8)
	assert(near(info.points[4].x, 3) and near(info.length, 0.4) and info.distortion == 0)
	wpe.set_slash(slash, { distortion = 5, distortion_width = 12, distortion_tint = wpe.color(1, 0, 0, 0.5) })
	assert(wpe.get_slash(slash).distortion == 5 and wpe.get_slash(slash).distortion_width == 12)
	assert(not pcall(wpe.set_slash, slash, { distortion_width = 0 }))
	wpe.play_slash(slash)
	assert(wpe.get_slash(slash).playing and wpe.get_slash(slash).time == 0)
	assert(not pcall(wpe.set_slash, slash, { length = 0 }) and not pcall(wpe.set_slash, slash, { points = { vector.create(0, 0, 0) } }))
	wpe.remove_slash(slash)
	assert(wpe.get_slash(slash) == nil and not pcall(wpe.play_slash, slash))
	wpe.destroy(slash)	-- Captured frames are image assets by path; slots 1 to 8.
	assert(wpe.capture_screen(2) == "capture/2" and not pcall(wpe.capture_screen, 9))
	self.cut_phases = {}
	-- A flashback: grayscale with a warm (sepia) tint, faded in by strength.
	local memory = wpe.add_postfx({ effect = "grayscale", strength = 0.5, tint_b = 0.7 })
	local remembered = wpe.get_postfx()[#wpe.get_postfx()]
	assert(remembered.id == memory and near(remembered.strength, 0.5) and near(remembered.tint_r, 1))
	wpe.remove_postfx(memory)
	-- Texture filtering for the whole scene: Nintendo 64 style three-point, then back as it was.
	local filter = wpe.get_texture_filter()
	assert(filter == "material")
	wpe.set_texture_filter("three_point")
	assert(wpe.get_texture_filter() == "three_point")
	assert(not pcall(wpe.set_texture_filter, "trilinear") and not pcall(wpe.set_texture_filter))
	wpe.set_texture_filter(filter)
	-- PS1 vertex wobble: the scene snaps to half pixels; whole pixels, then back as it was.
	local snap = wpe.get_vertex_snap()
	assert(snap == 0.5)
	wpe.set_vertex_snap(1)
	assert(wpe.get_vertex_snap() == 1)
	assert(not pcall(wpe.set_vertex_snap, -1) and not pcall(wpe.set_vertex_snap, 65) and not pcall(wpe.set_vertex_snap))
	wpe.set_vertex_snap(snap)
	-- PS1 texture swim: the scene has affine textures on; off and back.
	assert(wpe.get_affine_textures() == true)
	wpe.set_affine_textures(false)
	assert(wpe.get_affine_textures() == false)
	assert(not pcall(wpe.set_affine_textures, 1) and not pcall(wpe.set_affine_textures))
	wpe.set_affine_textures(true)
	-- Weather: fog, ambient light, sky and wind change while playing (vectors for colors), checked whole before
	-- anything changes, and are put back.
	local fog, ambient, sky, wind = wpe.get_fog(), wpe.get_ambient(), wpe.get_sky(), wpe.get_wind()
	assert(fog.mode == "exponential" and math.abs(fog.density - 0.012) < 1e-6 and math.abs(fog.color.y - 0.125) < 1e-6)
	assert(math.abs(ambient.x - 0.16) < 1e-6 and sky.mode == "panorama" and sky.sun_size == 1.5)
	assert(wind.direction.x == 1 and wind.direction.z == 0.5 and math.abs(wind.strength - 0.4) < 1e-6)
	wpe.set_fog({ mode = "linear", start = 5, ["end"] = 40, color = vector.create(0.8, 0.6, 0.3) })
	local thick = wpe.get_fog()
	assert(thick.mode == "linear" and thick["end"] == 40 and math.abs(thick.density - 0.012) < 1e-6)
	assert(not pcall(wpe.set_fog, { start = -1, color = vector.create(0, 0, 0) }))
	assert(math.abs(wpe.get_fog().color.x - 0.8) < 1e-6, "a refused table changes nothing")
	assert(not pcall(wpe.set_fog, { mode = "thick" }) and not pcall(wpe.set_fog))
	wpe.set_fog(fog)
	wpe.set_ambient(vector.create(0.5, 0.4, 0.3))
	assert(wpe.get_ambient() == vector.create(0.5, 0.4, 0.3) and not pcall(wpe.set_ambient, 1))
	wpe.set_ambient(ambient)
	wpe.set_sky({ zenith = vector.create(0.9, 0.6, 0.3), sun_glow = 1 })
	assert(math.abs(wpe.get_sky().zenith.x - 0.9) < 1e-6 and wpe.get_sky().sun_glow == 1 and wpe.get_sky().sun_size == 1.5)
	assert(not pcall(wpe.set_sky, { sun_glow = 2 }) and not pcall(wpe.set_sky, { curve = 0 }))
	-- Clouds (the master scene has some): a nested table, checked whole before anything changes.
	assert(math.abs(wpe.get_sky().clouds.coverage - 0.35) < 1e-6 and wpe.get_sky().clouds.height == 150)
	wpe.set_sky({ clouds = { coverage = 0.9, speed = -4, shade = vector.create(0.2, 0.2, 0.3) } })
	local clouds = wpe.get_sky().clouds
	assert(math.abs(clouds.coverage - 0.9) < 1e-6 and clouds.speed == -4 and clouds.scale == 120)
	assert(math.abs(clouds.shade.z - 0.3) < 1e-6)
	assert(not pcall(wpe.set_sky, { clouds = { coverage = 2 } }) and not pcall(wpe.set_sky, { clouds = 1 }))
	assert(not pcall(wpe.set_sky, { zenith = vector.create(0, 0, 0), clouds = { height = 0 } }))
	assert(math.abs(wpe.get_sky().clouds.coverage - 0.9) < 1e-6 and math.abs(wpe.get_sky().zenith.x - 0.9) < 1e-6)
	wpe.set_sky(sky)
	wpe.set_wind({ direction = vector.create(-1, 0, 0), strength = 2 })
	assert(wpe.get_wind().direction.x == -1 and wpe.get_wind().strength == 2 and wpe.get_wind().gust_size == 8)
	assert(not pcall(wpe.set_wind, { flutter = 1.5 }) and not pcall(wpe.set_wind, { gust_size = 0 }))
	wpe.set_wind(wind)
	-- Height fog (mist lying low) and the color grade, from the scene file, changed and put back.
	local mist = wpe.get_height_fog()
	assert(near(mist.density, 0.08) and mist.height == 0.5 and mist.falloff == 2 and near(mist.color.x, 0.6))
	wpe.set_height_fog({ density = 0.3, color = vector.create(0.9, 0.9, 1) })
	assert(near(wpe.get_height_fog().density, 0.3) and wpe.get_height_fog().height == 0.5)
	assert(not pcall(wpe.set_height_fog, { falloff = 0 }) and not pcall(wpe.set_height_fog, { density = -1 }))
	wpe.set_height_fog(mist)
	local lut, strength = wpe.get_color_grade()
	assert(lut == "luts/forge.png" and strength == 0.5)
	wpe.set_color_grade(nil)
	local none, full = wpe.get_color_grade()
	assert(none == nil and full == 1)
	assert(not pcall(wpe.set_color_grade, "../outside.png") and not pcall(wpe.set_color_grade, lut, 2))
	wpe.set_color_grade(lut, strength)
	-- Environment zones are placed in the scene; scripts read how much one shows and fade it.
	local zone = wpe.find("mist zone")
	local look = wpe.get_env_zone(zone)
	assert(look.strength == 1 and look.blend == 3 and look.priority == 1 and look.weight >= 0 and look.weight <= 1)
	wpe.set_env_zone(zone, { strength = 0.5 })
	assert(wpe.get_env_zone(zone).strength == 0.5 and wpe.get_env_zone(e) == nil)
	assert(not pcall(wpe.set_env_zone, zone, { strength = 2 }) and not pcall(wpe.set_env_zone, e, {}))
	wpe.set_env_zone(zone, { strength = 1 })
	-- Zones blend by the camera, or by an entity the game names (a side-scroller's hero).
	assert(wpe.get_env_zone_focus() == nil)
	wpe.set_env_zone_focus(e)
	assert(wpe.get_env_zone_focus() == e and not pcall(wpe.set_env_zone_focus, "hero"))
	wpe.set_env_zone_focus(nil)
	assert(wpe.get_env_zone_focus() == nil)
	-- Split screen: two views (here both from the scene's camera), then one camera again.
	local split_camera = wpe.get_camera()
	if split_camera then
		wpe.set_views({ { camera = split_camera, width = 0.5 }, { camera = split_camera, x = 0.5, width = 0.5 } })
		local views = wpe.get_views()
		assert(#views == 2 and views[2].pixel_x > 0 and views[1].pixel_width + views[2].pixel_width == wpe.screen_size())
		assert(not pcall(wpe.set_views, { { camera = e } }) and #wpe.get_views() == 2)
		wpe.set_views(nil)
	end
	assert(#wpe.get_views() == 0)
	-- Animated textures and retro water. An instantiated model is a tree: the UV functions reach its meshes.
	local pool = wpe.instantiate("box")
	assert(wpe.get_uv_scroll(pool) == 0 and wpe.get_uv_offset(pool) == 0)
	wpe.set_uv_scroll(pool, 0.5, -0.25)
	local su, sv = wpe.get_uv_scroll(pool)
	assert(su == 0.5 and sv == -0.25)
	wpe.set_uv_offset(pool, 2.5, -0.5) -- Kept in [0, 2), the same picture for repeating textures.
	local ou, ov = wpe.get_uv_offset(pool)
	assert(near(ou, 0.5) and near(ov, 1.5))
	assert(not pcall(wpe.set_uv_scroll, wpe.spawn("no mesh"), 1, 0) and wpe.get_uv_offset(wpe.spawn("bare")) == nil)
	assert(wpe.get_water(pool) == nil)
	wpe.set_water(pool, { amplitude = 0.2, wavelength = 5 })
	local water = wpe.get_water(pool)
	assert(near(water.amplitude, 0.2) and water.wavelength == 5 and water.speed == 1 and near(water.shimmer, 0.2))
	wpe.set_water(pool, { shimmer = 0.5 })
	assert(near(wpe.get_water(pool).shimmer, 0.5) and wpe.get_water(pool).wavelength == 5)
	assert(not pcall(wpe.set_water, pool, { shimmer = 2 }) and not pcall(wpe.set_water, pool, { wavelength = 0 }))
	wpe.remove_water(pool)
	assert(wpe.get_water(pool) == nil)
	assert(wpe.get_blob_shadow(pool) == nil)
	wpe.set_blob_shadow(pool, { radius = 0.6, offset = vector.create(0, 0.1, 0) })
	local blob = wpe.get_blob_shadow(pool)
	assert(near(blob.radius, 0.6) and near(blob.offset.y, 0.1) and near(blob.opacity, 0.5) and blob.reach == 8)
	assert(near(blob.shrink, 0.5))
	wpe.set_blob_shadow(pool, { shrink = 0.9 })
	assert(near(wpe.get_blob_shadow(pool).shrink, 0.9) and not pcall(wpe.set_blob_shadow, pool, { shrink = -1 }))
	wpe.set_blob_shadow(pool, { opacity = 0.9 })
	assert(near(wpe.get_blob_shadow(pool).opacity, 0.9) and near(wpe.get_blob_shadow(pool).radius, 0.6))
	assert(not pcall(wpe.set_blob_shadow, pool, { opacity = 2 }) and not pcall(wpe.set_blob_shadow, pool, { reach = 0 }))
	wpe.remove_blob_shadow(pool)
	assert(wpe.get_blob_shadow(pool) == nil)
	wpe.destroy(pool)
	-- Game feel: the game clock's speed and shakes. This scene counts its fixed steps, so the clock is only
	-- touched and put back here (the engine tests play hit-stops and slow motion).
	assert(wpe.get_time_scale() == 1 and wpe.real_delta() >= 0)
	wpe.set_time_scale(0.5)
	assert(wpe.get_time_scale() == 0.5)
	wpe.set_time_scale(1)
	assert(not pcall(wpe.set_time_scale, -1) and not pcall(wpe.slow_motion, 0.5, 0) and not pcall(wpe.hit_stop, 0))
	assert(not pcall(wpe.slow_motion, -1, 1) and not pcall(wpe.slow_motion, 0.5, 1, -1))
	-- Animation state machines: a figure that walks (at a pace) and holds still on a trigger while not calm.
	self.dancer = wpe.instantiate("figure")
	self.anim_steps, self.anim_seen = 0, {}
	wpe.set_anim_states(self.dancer, {
		params = { pace = 1, go = "trigger", calm = true },
		states = {
			Walk = { clip = 1, loop = true, speed_param = "pace", events = { step = { 0.05, 0.3 } } },
			Hold = { clip = 1, speed = 0 },
		},
		start = "Walk",
		transitions = {
			{ from = "Walk", to = "Hold", when = { "go", { "pace", ">", 0.5 }, "!calm" }, fade = 0.1 },
			{ from = "Hold", to = "Walk", when = { "calm" } },
		},
	})
	assert(wpe.anim_state(self.dancer) == nil) -- Its first update enters the start state.
	wpe.anim_set(self.dancer, "pace", 2)
	assert(wpe.anim_get(self.dancer, "pace") == 2 and wpe.anim_get(self.dancer, "calm") == true)
	assert(not pcall(wpe.anim_set, self.dancer, "go", 1) and not pcall(wpe.anim_trigger, self.dancer, "pace"))
	assert(not pcall(wpe.anim_get, self.dancer, "nope") and not pcall(wpe.anim_state, self.entity))
	assert(not pcall(wpe.set_anim_states, self.dancer, { states = { A = { clip = "no such clip" } } }))
	assert(not pcall(wpe.set_anim_states, self.dancer, { states = { A = { clip = 1 } }, transitions = { { from = "A", to = "B" } } }))
	assert(not pcall(wpe.set_anim_states, self.dancer, { params = { x = 0 }, states = { A = { clip = 1 } },
		transitions = { { from = "A", to = "A", when = { { "x", "=>", 1 } } } } }))
	assert(not pcall(wpe.set_anim_states, self.entity, { states = { A = { clip = 1 } } })) -- no model there
	-- Tweens: a transform eased to a target (the newest tween of a property takes it over), and any number.
	local mover = wpe.spawn("tour mover")
	local arrived = false
	wpe.tween(mover, { position = vector.create(0, 2, 0), scale = vector.create(2, 2, 2), duration = 0.5,
		ease = "out_back", on_done = function() arrived = true end })
	wpe.tween(mover, { rotation = vector.create(0, math.pi, 0), duration = 1, ease = "in_out_sine",
		loop = "yoyo", times = 2, real_time = true })
	assert(wpe.is_tweening(mover) and not arrived)
	local pulse = wpe.tween_value(0, 1, { duration = 0.3, loop = "repeat" }, function(v) end)
	assert(wpe.cancel_tween(pulse) and not wpe.cancel_tween(pulse))
	assert(wpe.stop_tweens(mover) == 2 and not wpe.is_tweening(mover))
	assert(not pcall(wpe.tween, mover, { position = vector.create(1, 0, 0), ease = "wobbly" }))
	wpe.destroy(mover)
	local shaker = wpe.spawn("tour shaker")
	wpe.shake(shaker, { amplitude = 0.2, rotation = 3, duration = 0.2, frequency = 25 })
	assert(wpe.is_shaking(shaker))
	wpe.stop_shake(shaker)
	assert(not wpe.is_shaking(shaker))
	wpe.shake(shaker) -- The defaults: 0.1 m for 0.3 s.
	assert(wpe.is_shaking(shaker))
	assert(not pcall(wpe.shake, shaker, { duration = 0 }) and not pcall(wpe.shake, shaker, { rotation = 500 }))
	wpe.shake(shaker, { amplitude = 0, kick = vector.create(0.3, 0, 0), duration = 0.2 }) -- A jolt along +X.
	assert(wpe.is_shaking(shaker) and not pcall(wpe.shake, shaker, { kick = 1 }))
	-- A zoom punch: the camera's field of view, in degrees.
	local view = wpe.get_camera()
	local fov = wpe.get_fov(view)
	wpe.set_fov(view, fov - 4)
	assert(math.abs(wpe.get_fov(view) - (fov - 4)) < 1e-3)
	assert(not pcall(wpe.set_fov, view, 0) and not pcall(wpe.set_fov, shaker, 40))
	wpe.set_fov(view, fov)
	wpe.destroy(shaker)

	-- The scene the world was loaded from.
	assert(wpe.get_scene() == "scenes/test_full.scene", "get_scene: " .. wpe.get_scene())

	-- Screen positions: a point straight ahead of the camera is in the middle of the screen.
	local camera = wpe.get_camera()
	local ahead = wpe.get_world_position(camera) + wpe.forward(camera) * 5
	local sx, sy, in_front = wpe.world_to_screen(ahead)
	local width, height = wpe.screen_size()
	assert(in_front and near(sx, width / 2, 0.5) and near(sy, height / 2, 0.5),
		string.format("world_to_screen: %s %s %s of %d x %d", tostring(sx), tostring(sy), tostring(in_front), width, height))
	assert(select(3, wpe.world_to_screen(wpe.get_world_position(camera) - wpe.forward(camera) * 5)) == false)

	-- Display options: headless, so they are kept (and saved) but there is no window to apply them to.
	local display = wpe.get_display()
	assert(not display.window and display.scaling == "integer" and display.scale >= 1 and display.max_scale >= 1)
	wpe.set_display({ vsync = display.vsync, scale = display.scale })
	assert(not pcall(wpe.set_display, { scaling = "crop" }))
	assert(not pcall(wpe.set_display, { scale = 17 }))
	assert(wpe.get_display().scale == display.scale)

	-- A character controller, walked in a circle at the fixed rate.
	self.walker = wpe.spawn("tour_walker")
	wpe.set_position(self.walker, vector.create(-12, 0.5, 12))
	wpe.add_character(self.walker, { radius = 0.3, height = 1.6, offset = vector.create(0, 0.8, 0), max_slope = 40, step_height = 0.25, snap_distance = 0.2 })
	local character = wpe.get_character(self.walker)
	assert(not character.grounded and near(character.radius, 0.3) and near(character.max_slope, 40))
	assert(near(character.step_height, 0.25) and near(character.snap_distance, 0.2))
	assert(vnear(character.offset, vector.create(0, 0.8, 0)) and character.ground == nil)
	self.walker_velocity = vector.create(0, 0, 0)
	self.walker_start = wpe.get_position(self.walker)
	assert(not pcall(wpe.add_character, self.walker, { radius = -1 }))
	assert(not pcall(wpe.move_character, self.ball, vector.create(0, 0, 0), 0.1)) -- not a character

	-- Navigation (docs/navigation.md): the scene's guard patrols (scripts/nav_guard.luau) and its cart is an
	-- obstacle; here, questions about the grid, a chaser following the guard, and an obstacle of our own.
	self.guard = wpe.find("nav guard")
	local guard = wpe.get_nav_agent(self.guard)
	assert(near(guard.speed, 3) and near(guard.turn_speed, 540) and guard.avoid_others, "the scene's agent settings")
	local from, to = vector.create(19, 0, -28), vector.create(19, 0, -22)
	local path, length, partial = wpe.nav_find_path(from, to)
	assert(path and #path == 2 and near(length, 6, 1e-3) and not partial, "a straight path on open ground")
	assert(wpe.nav_can_walk(from, to) and wpe.nav_reachable(from, to))
	assert(near(wpe.nav_nearest(vector.create(19, 0.4, -25)).y, 0, 0.11)) -- onto the ground
	assert(wpe.nav_nearest(vector.create(19, 8, -25)) == nil) -- nothing to stand on near there
	assert(wpe.nav_find_path(from, vector.create(200, 0, 0)) == nil) -- off the grid
	local raw = wpe.nav_find_path(from, vector.create(21, 0, -22), { raw = true, partial = true, radius = 2, obstacles = false })
	assert(#raw > 2, "raw paths list cell centers")
	local spot = wpe.nav_random_point(vector.create(19, 0, -25), 3)
	assert(spot and vector.magnitude(vector.create(spot.x - 19, 0, spot.z + 25)) <= 3.5, "a random point nearby")
	assert(wpe.nav_random_point() ~= nil)
	assert(not pcall(wpe.nav_random_point, from, -1))
	assert(not pcall(wpe.nav_move_to, e, from)) -- the tour is not an agent
	assert(not pcall(wpe.nav_find_path, vector.create(0 / 0, 0, 0), to))
	self.cart = wpe.spawn("tour_cart") -- carved at the next fixed step, across the straight way
	wpe.set_position(self.cart, vector.create(19, 0.5, -25))
	wpe.add_nav_obstacle(self.cart, { size = vector.create(4, 1, 1), offset = vector.create(0, 0, 0), carve = true })
	assert(not pcall(wpe.add_nav_obstacle, self.cart, { size = vector.create(0, 1, 1) }))
	self.nav_from, self.nav_to = from, to
	self.chaser = wpe.spawn("tour_chaser")
	wpe.set_position(self.chaser, vector.create(18, 0, -18))
	wpe.add_nav_agent(self.chaser, { speed = 5, acceleration = 30, arrive_distance = 0.5, slow_distance = 0.5, turn_speed = 0, repath_interval = 0.25, avoid_others = false })
	assert(not pcall(wpe.add_nav_agent, self.chaser, { speed = -1 }))
	wpe.nav_follow(self.chaser, self.guard)
	assert(wpe.nav_state(self.chaser) == "moving" and wpe.get_nav_agent(self.chaser).following == self.guard)
	assert(not pcall(wpe.nav_follow, self.chaser, self.chaser))

	-- Audio.
	local voice = wpe.play_sound("sounds/chime.wav", {
		volume = 0.5,
		pitch = 1.2,
		bus = wpe.BUS_EFFECTS,
		position = vector.create(0, 1, 0),
		min_distance = 1,
		max_distance = 20,
		loop = false,
	})
	assert(voice > 0)
	wpe.set_sound_volume(voice, 0.2, 0.5) -- (A fade; then at once.)
	wpe.set_sound_volume(voice, 0.4)
	wpe.set_sound_pitch(voice, 1.5)
	wpe.set_sound_pitch(voice, 1)
	assert(not pcall(wpe.set_sound_pitch, voice, 0))
	assert(not pcall(wpe.set_sound_volume, voice, -1))
	wpe.stop_sound(voice)
	wpe.set_sound_volume(voice, 1) -- (Finished voices are ignored.)
	self.speaker = wpe.spawn("tour_speaker")
	wpe.add_audio_source(self.speaker, {
		sound = "sounds/thud.wav",
		loop = true,
		volume = 0.2,
		pitch = 1,
		spatial = true,
		min_distance = 1,
		max_distance = 30,
		bus = wpe.BUS_EFFECTS,
		play = false,
	})
	assert(not wpe.is_audio_playing(self.speaker))
	wpe.set_audio_playing(self.speaker, true)
	assert(wpe.is_audio_playing(self.speaker))
	wpe.set_volume(wpe.BUS_EFFECTS, 0.8)
	assert(near(wpe.get_volume(wpe.BUS_EFFECTS), 0.8))
	wpe.set_volume(wpe.BUS_VOICE, 0.9)
	assert(near(wpe.get_volume(wpe.BUS_VOICE), 0.9))
	-- A muffle (under water): every bus through a low-pass, then off again.
	wpe.set_lowpass(wpe.BUS_MASTER, 600)
	assert(wpe.get_lowpass(wpe.BUS_EFFECTS) == 600 and wpe.get_lowpass(wpe.BUS_MUSIC) == 600)
	wpe.set_lowpass(wpe.BUS_MASTER, 0)
	assert(wpe.get_lowpass(wpe.BUS_EFFECTS) == 0)
	assert(not pcall(wpe.set_lowpass, wpe.BUS_EFFECTS, -5))
	wpe.stop_sound(wpe.play_sound("sounds/chime.wav", { bus = wpe.BUS_UI, volume = 0.1 }))
	wpe.stop_sound(wpe.play_sound("sounds/chime.wav", { duck = true, volume = 0.1 }))

	-- Input. The scene test runs headless (no keyboard or mouse); gamepads are optional, so their
	-- results are only checked for type. Player 4 has neither the keyboard nor (normally) a pad.
	assert(wpe.action_value("move_x", 4) == 0 and not wpe.action_down("jump", 4))
	assert(not wpe.action_pressed("release_mouse") and not wpe.action_released("release_mouse"))
	assert(not pcall(wpe.action_value, "no_such_action"))
	assert(not wpe.key_down("space") and not wpe.key_pressed("w") and not wpe.key_released("escape"))
	assert(not pcall(wpe.key_down, "not a key"))
	assert(not wpe.mouse_down("left") and not wpe.mouse_pressed("right") and not wpe.mouse_released("middle"))
	local mx, my = wpe.mouse_position()
	local dx, dy = wpe.mouse_delta()
	assert(type(mx) == "number" and type(my) == "number" and dx == 0 and dy == 0 and wpe.mouse_wheel() == 0)
	wpe.set_mouse_captured(false)
	assert(not wpe.is_mouse_captured())
	assert(wpe.gamepad_count() >= 0)
	assert(type(wpe.gamepad_connected(1)) == "boolean")
	assert(wpe.gamepad_connected(1) or wpe.gamepad_name(1) == nil)
	assert(type(wpe.gamepad_down("south")) == "boolean" and type(wpe.gamepad_pressed("start", 2)) == "boolean")
	assert(type(wpe.gamepad_released("dpad_up", 1)) == "boolean")
	assert(math.abs(wpe.gamepad_axis("left_x")) <= 1 and wpe.gamepad_axis("right_trigger", 3) >= 0)
	assert(type(wpe.rumble(0, 0, 0)) == "boolean") -- whether a pad accepted it
	assert(not pcall(wpe.gamepad_axis, "left_z"))

	-- Rebinding (saved for the player; the test's save directory) and prompts.
	local names = wpe.input_actions()
	assert(table.find(names, "jump") and table.find(names, "move_x"))
	local jump = wpe.get_bindings("jump")
	assert(jump[1].key == "space" and jump[2].pad_button == "south")
	wpe.set_bindings("jump", { { key = "k" }, { pad_axis = "right_trigger" }, { pad_axis = "left_y", range = "negative", scale = -1 } })
	local now = wpe.get_bindings("jump")
	assert(now[1].key == "k" and now[2].pad_axis == "right_trigger" and now[3].range == "negative" and now[3].scale == -1)
	assert(wpe.get_bindings("jump", true)[1].key == "space") -- the project's stay the defaults
	assert(not pcall(wpe.set_bindings, "jump", { { key = "k", pad_button = "south" } })) -- one source only
	assert(not pcall(wpe.set_bindings, "jump", { { button = "k" } }))
	assert(not pcall(wpe.set_bindings, "jump", { { key = "k", range = "positive" } })) -- axes only
	assert(wpe.get_bindings("jump")[1].key == "k") -- a failed call changes nothing
	-- The keyboard can change hands (split screen); this test scene's is player 1's.
	assert(wpe.get_keyboard_player() == 1)
	wpe.set_keyboard_player(2)
	assert(wpe.get_keyboard_player() == 2 and not pcall(wpe.set_keyboard_player, 5))
	wpe.set_keyboard_player(1)
	if wpe.input_device(4) == "keyboard" then -- player 4 has no pad (normally): keyboard prompts
		local label, binding = wpe.action_prompt("jump", 4)
		assert(label == "K" and binding.key == "k")
	end
	wpe.reset_bindings("jump")
	assert(wpe.get_bindings("jump")[1].key == "space")
	wpe.set_bindings("move_x", {})
	assert(#wpe.get_bindings("move_x") == 0 and wpe.action_prompt("move_x") == nil)
	wpe.reset_bindings()
	assert(#wpe.get_bindings("move_x") > 0)
	if wpe.input_device(4) == "keyboard" then
		assert(wpe.action_prompt("move_x", 4, -1) == "A" and wpe.action_prompt("move_x", 4, 1) == "D")
	end
	local device, style = wpe.input_device()
	assert((device == "keyboard" and style == nil) or (device == "gamepad" and type(style) == "string"))
	assert(wpe.binding_label({ key = "space" }) == "Space")
	assert(wpe.binding_label({ pad_button = "south" }, "playstation") == "Cross")
	assert(wpe.binding_label({ pad_axis = "left_y", range = "negative" }) == "L Stick Up")
	assert(not pcall(wpe.binding_label, { pad_button = "south" }, "sega"))
	wpe.listen_binding("gamepad", 2)
	assert(wpe.is_listening() and wpe.heard_binding() == nil)
	wpe.stop_listening()
	assert(not wpe.is_listening())
	assert(not pcall(wpe.listen_binding, "joystick"))

	-- Application services: canvas size and the camera rendered from.
	local width, height = wpe.screen_size()
	assert(width > 0 and height > 0)
	local camera = wpe.get_camera()
	assert(camera ~= nil)
	wpe.set_camera(camera)
	assert(not pcall(wpe.set_camera, e)) -- the tour has no camera component
	assert(not pcall(wpe.load_scene, "scenes/missing.scene"))

	-- Multiplayer, offline: everything is local and nothing can be sent.
	assert(wpe.net_status() == "offline" and not wpe.net_is_host() and wpe.net_player() == nil)
	assert(#wpe.net_players() == 0)
	assert(wpe.net_send("all", "hello", { 1, 2, vector.create(1, 2, 3) }) == false)
	assert(wpe.net_send(1, "hello", nil, false) == false)
	assert(not pcall(wpe.net_send, "everyone", "hello")) -- a player id, "host" or "all"
	assert(not pcall(wpe.net_send, "all", "")) -- names are 1..31 bytes
	assert(not pcall(wpe.net_send, "all", "f", print)) -- functions can't be sent
	local cycle = {}
	cycle.self = cycle
	assert(not pcall(wpe.net_send, "all", "loop", cycle)) -- nor tables that contain themselves
	assert(wpe.net_is_local(e) and wpe.net_owner(e) == nil)
	assert(not pcall(wpe.net_set_owner, e, 1)) -- not networked
	assert(wpe.net_kick(1) == false)
	assert(wpe.net_set_accepting(false) == false) -- not hosting
	assert(not pcall(wpe.net_set_accepting)) -- a boolean
	wpe.net_leave() -- not in a game: nothing happens
	wpe.net_stop_finding()

	-- 2D drawing (also every frame in on_update).
	local tw, th = wpe.text_size("tour", 2)
	assert(tw > 0 and th > 0)
	local fw, fh = wpe.text_size("tour", 1, "fonts/large.png") -- (another font, by its path)
	assert(fw > tw / 2 and fh > th / 2)
	assert(wpe.color(1, 0, 0) == 0xFFFF0000)
	local iw, ih = wpe.image_size("sprites/coin.png", 2)
	assert(iw > 0 and ih > 0 and iw % 2 == 0)

	-- Billboards (3D sprites): read, change, add, swap the image, remove.
	local coin = wpe.find("coin")
	local b = wpe.get_billboard(coin)
	assert(b.image == "sprites/coin.png" and b.columns == 4 and b.frame == 1 and b.fps == 8)
	assert(b.mode == "axis_aligned_y" and b.blend == "alpha" and b.loop and not b.lit and b.visible)
	assert(near(b.size.x, 0.8) and near(b.size.y, 0.8) and near(b.pivot.x, 0.5))
	wpe.set_billboard(coin, { frame = 3, fps = 0 }) -- hold the third frame
	assert(wpe.get_billboard(coin).frame == 3)
	assert(not pcall(wpe.set_billboard, coin, { frame = 5 })) -- the sheet has 4 frames
	assert(not pcall(wpe.set_billboard, coin, { mode = "sideways" }))
	wpe.set_billboard(coin, { depth_bias = 2 }) -- (a quad lying on a surface wins its depth ties)
	assert(wpe.get_billboard(coin).depth_bias == 2)
	assert(not pcall(wpe.set_billboard, coin, { depth_bias = 17 }))
	wpe.set_billboard(coin, { depth_bias = 0 })
	wpe.set_billboard(coin, { fps = 8 })
	self.marker = wpe.spawn("tour_marker")
	wpe.set_position(self.marker, vector.create(2, 3, 2))
	wpe.set_billboard(self.marker, { image = "sprites/glow.png", blend = "additive", color = wpe.color(0.4, 1, 0.4) })
	assert(wpe.get_billboard(self.marker).image == "sprites/glow.png")
	wpe.set_billboard(self.marker, { image = "sprites/tree.png", lit = true, size = vector.create(1, 1.5, 0) })
	local swapped = wpe.get_billboard(self.marker)
	assert(swapped.image == "sprites/tree.png" and swapped.blend == "additive" and swapped.lit)
	assert(not pcall(wpe.set_billboard, self.marker, { image = "sprites/missing.png" }))
	wpe.remove_billboard(self.marker)
	assert(wpe.get_billboard(self.marker) == nil)
	wpe.set_billboard(self.marker, { color = wpe.color(1, 0, 0) }) -- a plain quad, no image
	assert(wpe.get_billboard(self.marker).image == nil)
	self.coin = coin
	self.coin_frames = {}

	-- Particles: read and change an emitter, emit on demand, stop and restart, add and remove.
	local fire = wpe.find("fire")
	local p = wpe.get_particles(fire)
	assert(p.rate == 40 and p.max_particles == 128 and p.playing and p.loop and p.world_space)
	assert(near(p.lifetime[1], 0.5) and near(p.lifetime[2], 0.9) and near(p.size[1], 0.5) and near(p.size[2], 0.1))
	assert(near(p.spread, math.rad(12)) and p.direction == vector.create(0, 1, 0))
	wpe.set_particles(fire, { rate = 60, size = { 0.6, 0.1 } })
	assert(wpe.get_particles(fire).rate == 60)
	assert(not pcall(wpe.set_particles, fire, { lifetime = { 2, 1 } })) -- low above high
	assert(not pcall(wpe.set_particles, fire, { spread = 4 })) -- more than pi
	-- Spawn shapes: a curve given as four points (a slash's), read back with the shape's name.
	local arc = { vector.create(-1, 0, 0), vector.create(-0.5, 1, 0), vector.create(0.5, 1, 0), vector.create(1, 0, 0) }
	wpe.set_particles(fire, { shape = "curve", curve = arc })
	local shaped = wpe.get_particles(fire)
	assert(shaped.shape == "curve" and shaped.curve[2] == arc[2] and #shaped.curve == 4)
	assert(not pcall(wpe.set_particles, fire, { shape = "cone" })) -- not a shape
	assert(not pcall(wpe.set_particles, fire, { curve = { arc[1] } })) -- not four points
	-- A burst from a ring's edge outward, and a point pulling particles in.
	wpe.set_particles(fire, { shape = "disk_edge", outward = true, attractor = vector.create(0, 2, 0), attraction = 3, attractor_radius = 0.1 })
	shaped = wpe.get_particles(fire)
	assert(shaped.outward and shaped.attractor == vector.create(0, 2, 0) and shaped.attraction == 3)
	assert(near(shaped.attractor_radius, 0.1))
	assert(not pcall(wpe.set_particles, fire, { attractor_radius = -1 }))
	wpe.set_particles(fire, { shape = "sphere_edge" })
	assert(wpe.get_particles(fire).shape == "sphere_edge")
	wpe.set_particles(fire, { shape = p.shape, shape_size = p.shape_size, outward = false, attraction = 0, attractor_radius = 0 })
	-- Snow-like sway.
	wpe.set_particles(fire, { flutter = 0.5, flutter_rate = 0.8 })
	shaped = wpe.get_particles(fire)
	assert(near(shaped.flutter, 0.5) and near(shaped.flutter_rate, 0.8))
	assert(not pcall(wpe.set_particles, fire, { flutter = -1 }))
	wpe.set_particles(fire, { flutter = p.flutter, flutter_rate = p.flutter_rate })
	assert(wpe.get_particles(fire).shape == p.shape)
	assert(wpe.emit_particles(fire, 5) == 5)
	assert(wpe.particle_count(fire) >= 5)
	wpe.stop_particles(fire, true)
	assert(wpe.particle_count(fire) == 0 and not wpe.get_particles(fire).playing)
	wpe.play_particles(fire)
	assert(wpe.get_particles(fire).playing)
	-- Leaves: carried by the scene's wind, flipping as they fall, resting on the ground, each its own frame.
	local leaves = wpe.find("falling leaves")
	local fall = wpe.get_particles(leaves)
	assert(fall.random_frame and fall.land and near(fall.land_y, 0.02) and fall.wind == 2)
	assert(near(fall.tumble[1], 0.4) and fall.tumble[2] == 1)
	wpe.set_particles(leaves, { tumble = { 0.2, 0.8 }, wind = 3 })
	assert(near(wpe.get_particles(leaves).tumble[1], 0.2) and wpe.get_particles(leaves).wind == 3)
	assert(not pcall(wpe.set_particles, leaves, { tumble = { -1, 1 } }) and not pcall(wpe.set_particles, leaves, { wind = 500 }))
	wpe.set_particles(leaves, { tumble = fall.tumble, wind = fall.wind })
	-- Debris: bounces, slides and lies on the ground its emitter stands on, in different sizes.
	local debris = wpe.find("debris")
	local rubble = wpe.get_particles(debris)
	assert(rubble.land and rubble.land_local and near(rubble.bounce, 0.5) and near(rubble.friction, 0.5))
	assert(near(rubble.size_vary, 0.75) and not fall.land_local and fall.bounce == 0 and fall.size_vary == 0)
	wpe.set_particles(debris, { bounce = 0.3, friction = 1.5, size_vary = 0.2, land_local = false })
	local changed = wpe.get_particles(debris)
	assert(near(changed.bounce, 0.3) and changed.friction == 1.5 and near(changed.size_vary, 0.2) and not changed.land_local)
	assert(not pcall(wpe.set_particles, debris, { bounce = 2 }) and not pcall(wpe.set_particles, debris, { friction = -1 }))
	assert(not pcall(wpe.set_particles, debris, { size_vary = 1.1 }))
	wpe.set_particles(debris, { bounce = 0.5, friction = 0.5, size_vary = 0.75, land_local = true })
	self.puff = wpe.spawn("tour_puff")
	wpe.set_particles(self.puff, { rate = 0, burst = 10, duration = 0.5, loop = false })
	assert(wpe.get_particles(self.puff).burst == 10)
	assert(not pcall(wpe.emit_particles, self.child, 1)) -- no emitter
	self.fire = fire

	-- UI: the scene's HUD (a nine-sliced panel with wrapped text and a button). The UI was laid out at the
	-- start of this frame, so rectangles are known and buttons can take the focus.
	local hud, hud_text, button = wpe.find("hud"), wpe.find("hud text"), wpe.find("hud button")
	assert(wpe.get_text(hud_text) == "UI over 3D")
	wpe.set_text(hud_text, "API tour")
	assert(wpe.get_text(hud_text) == "API tour")
	wpe.set_text_color(hud_text, wpe.color(1, 1, 0.6))
	local style = wpe.get_text_style(hud_text)
	assert(style.outline_width == 1 and style.shadow_offset.x == 1 and style.shadow_offset.y == 1)
	wpe.set_text_style(hud_text, { outline_color = wpe.color(0, 0, 0), shadow_offset = vector.create(2, 1, 0) })
	style = wpe.get_text_style(hud_text)
	assert(style.outline_color == wpe.color(0, 0, 0) and style.shadow_offset.x == 2 and style.shadow_color == 0)
	assert(not pcall(wpe.set_text_style, hud_text, { outline_width = 5 })) -- 0..4
	assert(not pcall(wpe.set_text_style, hud, {})) -- the panel has no Text
	wpe.set_sprite_color(hud, wpe.color(0.1, 0.2, 0.4, 0.9))
	assert(not pcall(wpe.set_text, hud, "x")) -- the panel has no Text
	assert(not pcall(wpe.set_sprite_color, hud_text, 0)) -- and the text no Sprite
	local x0, y0, x1, y1 = wpe.get_ui_offsets(hud)
	assert(x0 == -110 and y0 == 14 and x1 == -6 and y1 == 50)
	local rx, ry, rw, rh = wpe.ui_rect(hud)
	assert(rw == 104 and rh == 36 and ry == 14 and rx == width - 110)
	wpe.set_ui_offsets(hud, x0, y0 + 4, x1, y1 + 4) -- takes effect at the next layout
	assert(select(2, wpe.get_ui_offsets(hud)) == 18)
	assert(wpe.is_ui_visible(hud))
	wpe.set_ui_visible(hud, false)
	assert(not wpe.is_ui_visible(hud))
	wpe.set_ui_visible(hud, true)
	assert(wpe.ui_focused() == nil)
	assert(wpe.ui_focus(button) and wpe.ui_focused() == button)
	wpe.set_interactable(button, false) -- the next update takes the focus away
	assert(not wpe.ui_focus(button))
	wpe.set_interactable(button, true)
	assert(wpe.ui_focus(nil) and wpe.ui_focused() == nil)
	-- "Image size": the button takes its sprite's 12 x 12 source region, centered where it was.
	wpe.ui_fit_image(button)
	local _, _, bw, bh = wpe.ui_rect(button)
	assert(bw == 12 and bh == 12)
	assert(not pcall(wpe.ui_fit_image, hud_text)) -- a text: no sprite
	assert(not pcall(wpe.ui_fit_image, button, 0))
	self.hud = hud

	self.updates = 0
	self.fixed = 0
end

function Tour:on_update(dt)
	self.updates += 1
	if self.updates == 10 then
		wpe.destroy(self.temp)
		wpe.stop_animation(self.figure)
	elseif self.updates == 11 then
		assert(not wpe.is_alive(self.temp), "destroy should have completed at the end of the previous update")
	elseif self.updates == 20 then
		wpe.play_music("music/ambient.wav", 0.5, true) -- crossfades from the spawner's track
	elseif self.updates == 25 then
		wpe.remove_audio_source(self.speaker)
		wpe.stop_music(0.25)
		wpe.play_music("music/ambient.wav", 0, true)
		-- Music position and seeking (in the track's own seconds), and ducking under a voice line.
		local length = wpe.music_length()
		assert(length and length > 0 and near(wpe.music_position(), 0))
		assert(wpe.seek_music(length / 2) and near(wpe.music_position(), length / 2))
		assert(not pcall(wpe.seek_music, -1))
		wpe.set_ducking({ volume = 0.4, attack = 0.1 })
		local ducking = wpe.get_ducking()
		assert(near(ducking.volume, 0.4) and near(ducking.attack, 0.1) and near(ducking.release, 0.6))
		assert(not pcall(wpe.set_ducking, { volume = 2 }))
		wpe.play_sound("sounds/chime.wav", { bus = wpe.BUS_VOICE, volume = 0.1 })
		assert(wpe.get_ducking().active)
		wpe.set_ducking({ volume = 0.35, attack = 0.15 })
	elseif self.updates == 2 then
		assert(select(2, wpe.ui_rect(self.hud)) == 18, "the moved HUD should be laid out again")
	elseif self.updates == 3 then
		-- The puff's single burst went out at its first update; it emits nothing more.
		assert(wpe.particle_count(self.puff) == 10, "the burst should be out")
	elseif self.updates == 60 then
		assert(wpe.particle_count(self.puff) == 0, "the puff's particles should have expired")
		assert(not wpe.get_particles(self.puff).playing)
		assert(wpe.particle_count(self.fire) > 10, "the fire should be burning")
		wpe.remove_particles(self.puff)
		assert(wpe.get_particles(self.puff) == nil)
	elseif self.updates == 120 then
		local shown = 0
		for _ in self.coin_frames do
			shown += 1
		end
		assert(shown >= 3, "the coin's sprite sheet should animate")
	elseif self.updates == 130 then
		assert(wpe.get_position(self.ball).y < 0.55, "the ball should rest on the ground")
		local walker = wpe.get_character(self.walker)
		assert(walker.grounded and walker.ground_normal.y > 0.99, "the walker should be on the ground")
		assert(vector.magnitude(wpe.get_position(self.walker) - self.walker_start) > 0.5, "the walker should walk")
		-- Headroom: resting on the ground fits; sunk halfway into it doesn't.
		assert(wpe.character_fits(self.walker), "a resting character fits its own size")
		assert(not wpe.character_fits(self.walker, { offset = vector.create(0, 0, 0) }), "the ground blocks")
		assert(not wpe.resize_character(self.walker, { offset = vector.create(0, 0, 0) }))
		assert(wpe.resize_character(self.walker, { height = 1, offset = vector.create(0, 0.5, 0) }), "shrinking works")
		assert(near(wpe.get_character(self.walker).height, 1) and wpe.get_character(self.walker).grounded)
		assert(wpe.resize_character(self.walker, { height = 1.6, offset = vector.create(0, 0.8, 0) }), "room to stand")
		assert(not pcall(wpe.resize_character, self.walker, { radius = 0 }))
		assert(self.timer_hits == 1, "a one-shot timer fires once")
		assert(self.ticks >= 6, "a repeating timer keeps firing")
		assert(wpe.cancel(self.ticker))
	elseif self.updates == 70 then
		-- The carts are carved now: the straight way is closed, and paths go around them.
		assert(not wpe.nav_can_walk(self.nav_from, self.nav_to), "the tour's cart closes the straight way")
		local around, length = wpe.nav_find_path(self.nav_from, self.nav_to)
		assert(around and #around > 2 and length > 6.2, "paths go around obstacles")
		assert(#wpe.nav_find_path(self.nav_from, self.nav_to, { obstacles = false }) == 2)
		assert(#wpe.nav_path(self.chaser) >= 1 or wpe.nav_state(self.chaser) == "arrived")
		-- The guard is sent somewhere it can't get to: it reports on_nav_failed and goes back to patrolling.
		wpe.nav_move_to(self.guard, vector.create(500, 0, 0))
	elseif self.updates == 140 then
		local guard = wpe.get_script(self.guard)
		assert(guard.arrivals >= 1, "the guard should have reached a patrol point")
		assert(guard.failures == 1, "the guard should have failed once")
		assert(wpe.nav_state(self.guard) == "moving" or wpe.nav_state(self.guard) == "arrived")
		local gap = vector.magnitude(wpe.get_world_position(self.chaser) - wpe.get_world_position(self.guard))
		assert(gap < 2.5, "the chaser should keep up with the guard: " .. gap)
		wpe.nav_stop(self.chaser)
		assert(wpe.nav_state(self.chaser) == "idle")
		wpe.remove_nav_obstacle(self.cart)
		wpe.remove_nav_agent(self.chaser)
		assert(not pcall(wpe.get_nav_agent, self.chaser))
		wpe.remove_character(self.walker)
		assert(not pcall(wpe.get_character, self.walker))
	elseif self.updates == 150 then
		-- A Judgement Cut through every phase (scripts/lib/judgement_cut.luau): cuts, hold, shatter.
		self.effects_before_cut = #wpe.get_postfx()
		self.cut = JudgementCut.start(0.5, 0.5, { lines = 6, interval = 0.02, hold = 0.05, shatter_time = 0.3, slot = 4 })
	elseif self.updates == 260 then
		assert(self.cut_phases.cutting and self.cut_phases.holding and self.cut_phases.shattering, "every phase ran")
		assert(self.cut == nil and #wpe.get_postfx() == self.effects_before_cut, "the cut ended and cleaned up")
	end
	-- The state machine: steps heard while walking; a trigger (with the other conditions) stops it.
	if self.updates == 30 then
		assert(self.anim_seen.Walk and self.anim_steps > 0, "the walk should have entered and stepped")
		assert(select(2, wpe.anim_state(self.dancer)) > 0)
		wpe.anim_set(self.dancer, "calm", false)
		wpe.anim_trigger(self.dancer, "go")
	elseif self.updates == 31 then
		assert(wpe.anim_state(self.dancer) == "Hold" and self.anim_seen.Hold, "the trigger should have stopped it")
		assert(wpe.anim_get(self.dancer, "go") == false, "the trigger is used up")
		wpe.anim_play(self.dancer, "Walk", 0)
		assert(wpe.anim_state(self.dancer) == "Walk" and not pcall(wpe.anim_play, self.dancer, "Fly"))
	elseif self.updates == 32 then
		wpe.remove_anim_states(self.dancer)
		assert(not pcall(wpe.anim_state, self.dancer))
	end
	-- Render interpolation: on by default; switched off and on again (between steps nothing changes), and a
	-- skipped entity just shows its next moves at once.
	if self.updates == 46 then
		assert(wpe.get_interpolation())
		wpe.set_interpolation(false)
		assert(not wpe.get_interpolation())
		wpe.set_interpolation(true)
		wpe.skip_interpolation(self.entity)
		assert(not pcall(wpe.skip_interpolation, "nobody"))
	end
	-- The profiler: shown (profiling) for a few frames, with this script's own section among its entries.
	wpe.profile_begin("tour update")
	if self.updates == 40 then
		wpe.show_profiler(true)
	elseif self.updates == 44 then
		local found = { input = false, render = false, section = false }
		for _, entry in wpe.get_profile() do
			if entry.kind == "system" and found[entry.name] ~= nil then
				found[entry.name] = entry.average >= 0 and entry.peak >= entry.ms
			end
			if entry.kind == "section" and entry.name == "tour update" then
				found.section = entry.calls == 1
			end
		end
		assert(found.input and found.render and found.section, "the profiler should list the stages and the section")
		wpe.show_profiler(false)
		assert(not pcall(wpe.profile_begin, ""))
	end
	wpe.profile_end()
	if self.cut then
		self.cut_phases[self.cut.phase] = true
		if not self.cut:update(dt) then
			self.cut = nil
		end
	end
	self.coin_frames[wpe.get_billboard(self.coin).frame] = true
	assert(wpe.time() >= 0 and wpe.frame() >= 0)
	wpe.draw_rect(256, 0, 64, 10, wpe.color(0.1, 0.2, 0.4, 0.7))
	wpe.draw_text(258, 2, "tour " .. self.updates, wpe.color(1, 1, 1), 1)
	wpe.draw_text(258, 12, "big", wpe.color(1, 1, 1), 1, "fonts/large.png")
	wpe.draw_image(300, 24, "sprites/coin.png", wpe.color(1, 1, 1, 0.8), 0.25)
end

-- Called by wpe.send and wpe.broadcast in on_start.
function Tour:add(a, b)
	return a + b
end

-- From the dancer's state machine.
function Tour:on_animation_event(name)
	if name == "step" then
		self.anim_steps += 1
	end
end

function Tour:on_animation_state(state)
	self.anim_seen[state] = true
end

function Tour:on_tour_ping(value)
	self.pinged = value
end

function Tour:on_fixed_update(dt)
	self.fixed += 1
	wpe.rotate(self.entity, vector.create(0, 1, 0), dt)
	if self.updates < 140 then
		local t = self.fixed * dt
		local v = vector.create(math.cos(t) * 1.5, self.walker_velocity.y - 9.81 * dt, math.sin(t) * 1.5)
		local grounded
		self.walker_velocity, grounded = wpe.move_character(self.walker, v, dt)
		assert(type(grounded) == "boolean")
	end
	-- Report progress through the entity name so the host side can check both callbacks ran.
	wpe.set_name(self.entity, string.format("tour:%d:%d", self.updates, self.fixed))
end

function Tour:on_destroy()
	wpe.destroy(self.pointer)
	wpe.destroy(self.child)
	wpe.destroy(self.figure)
	wpe.destroy(self.ball)
	wpe.destroy(self.pillar)
	wpe.destroy(self.walker)
	wpe.destroy(self.speaker)
	wpe.destroy(self.marker)
	wpe.destroy(self.puff)
	wpe.destroy(self.cart)
	wpe.destroy(self.chaser)
end

return Tour
