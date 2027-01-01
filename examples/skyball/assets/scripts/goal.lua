-- The gate at the end, which opens when all gems were taken.
local Goal = {}

function Goal:on_start()
  self.is_open = false
  self:show()
end

function Goal:show()
  local color = self.is_open and Color(0.1, 1, 0.4) or Color(0.5, 0.05, 0.05)
  for _, child in ipairs(self.entity:children()) do
    if child:has("MeshRenderer") then
      child.MeshRenderer.overrides = { {
        base_color = color, emissive = Vec3(color.r, color.g, color.b),
        emissive_strength = self.is_open and 3 or 0.4,
      } }
    end
  end
  self.entity:children()[1].PointLight.intensity = self.is_open and 25 or 0
end

function Goal:open()
  self.is_open = true
  self:show()
end

function Goal:check(other)
  if self.is_open and other:has_tag("player") then
    Scene.find("level"):script("level"):finish()
  end
end

function Goal:on_trigger_enter(other) self:check(other) end

return Goal
