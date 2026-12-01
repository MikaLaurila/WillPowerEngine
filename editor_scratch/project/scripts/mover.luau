local M = {}
function M:on_update(dt) wpe.set_position(self.entity, wpe.get_position(self.entity) + vector.create(0, 1, 0)) end
return M
