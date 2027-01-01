-- Turns in the air until the marble touches it.
local Gem = {}

function Gem:on_start()
  self.height = self.entity.Transform.position.y
  self.phase = self.entity.Transform.position.x + self.entity.Transform.position.z
end

function Gem:on_update(delta)
  local transform = self.entity.Transform
  transform:rotate(Vec3.up, 120 * delta)
  local place = transform.position
  transform.position =
      Vec3(place.x, self.height + 0.12 * math.sin(Time.now() * 3 + self.phase), place.z)
end

function Gem:on_trigger_enter(other)
  if self.is_taken or not other:has_tag("player") then return end
  self.is_taken = true
  Scene.find("level"):script("level"):gem_taken()
  self.entity:destroy()
end

return Gem
