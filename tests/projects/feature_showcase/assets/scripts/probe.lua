-- Notes which callbacks were called, and with what.
local shared = require("scripts.shared")

local Probe = {
  properties = { label = { type = "string", default = "" } },
}

function Probe:on_start() shared.events.on_start = self.label end
function Probe:on_update(delta) shared.events.on_update = delta end
function Probe:on_fixed_update(delta) shared.events.on_fixed_update = delta end
function Probe:on_destroy() shared.events.on_destroy = self.label end
function Probe:on_collision_enter(contact)
  shared.events.on_collision_enter = contact
end
function Probe:on_collision_exit(other)
  shared.events.on_collision_exit = other
end
function Probe:on_trigger_enter(other)
  shared.events.on_trigger_enter = other
end
function Probe:on_trigger_exit(other)
  shared.events.on_trigger_exit = other
end

return Probe
