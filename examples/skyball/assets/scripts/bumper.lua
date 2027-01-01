-- Throws the marble away.
local Bumper = {
  properties = { speed = { type = "float", default = 8, doc = "In m/s." } },
}

function Bumper:on_start() self.glow = 0 end

function Bumper:on_collision_enter(contact)
  local other = contact.other
  if not other:has_tag("player") then return end
  local away = other.Transform.position - self.entity.Transform.position
  away = Vec3(away.x, 0, away.z):normalized()
  other.RigidBody.velocity = away * self.speed + Vec3(0, 2, 0)
  self.glow = 1
  Audio.play("audio/bump")
end

function Bumper:on_update(delta)
  self.glow = math.max(self.glow - 3 * delta, 0)
  self.entity.MeshRenderer.overrides = { { emissive_strength = 0.3 + 6 * self.glow } }
end

return Bumper
