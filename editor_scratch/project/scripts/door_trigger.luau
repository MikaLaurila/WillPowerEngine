-- DoorTrigger: reacts to touching other bodies and to trigger volumes. The entity needs a collider
-- (a trigger collider for the trigger callbacks).
local DoorTrigger = {}
DoorTrigger.properties = {}

function DoorTrigger:on_collision_enter(other: number)
end

function DoorTrigger:on_collision_exit(other: number)
end

function DoorTrigger:on_trigger_enter(other: number)
end

function DoorTrigger:on_trigger_exit(other: number)
end

return DoorTrigger
