-- MenuButton: a UI element's behavior. Clicks come from a button on the entity; a toggle or a slider
-- also reports the player's changes (on_change, before on_click).
local MenuButton = {}
MenuButton.properties = {}

function MenuButton:on_click()
end

function MenuButton:on_change(value)
end

-- The button got the focus (the mouse, navigation or wpe.ui_focus), and lost it.
function MenuButton:on_focus()
end

function MenuButton:on_blur()
end

return MenuButton
