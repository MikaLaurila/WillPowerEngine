-- my_tools: functions shared between scripts. Load it with
--   local my_tools = require("scripts/lib/my_tools")
-- A module runs once; every require returns the same table.
local my_tools = {}

function my_tools.example(value: number): number
	return value
end

return my_tools
