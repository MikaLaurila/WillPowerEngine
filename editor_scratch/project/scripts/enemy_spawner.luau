-- EnemySpawner: what this script does.
local EnemySpawner = {}
-- Declared properties: every entity using the script gets them, and the inspector shows them.
EnemySpawner.properties = {
	speed = 1,
}

-- Once, before the first on_update. self.entity is the entity the script is on.
function EnemySpawner:on_start()
end

-- Every frame; dt is the frame's time in seconds.
function EnemySpawner:on_update(dt: number)
end

-- More callbacks: on_fixed_update(dt), on_destroy(), on_reload(), on_collision_enter(other),
-- on_trigger_enter(other), on_click(), on_change(value), on_focus(), on_blur(),
-- on_animation_state(state), on_animation_event(name). See docs/scripting.md.

return EnemySpawner
