-- The marble, which the player rolls and lets jump.
local Ball = {
  properties = {
    push = { type = "float", default = 11, doc = "How hard the player pushes, in newtons." },
    jump = { type = "float", default = 6.2, doc = "Speed upward of a jump, in m/s." },
    lowest = { type = "float", default = -12, doc = "Below this height it has fallen." },
  },
}

function Ball:on_start()
  self.start = self.entity.Transform.position
  self.falls = 0
  self.is_frozen = false
  self.jump_wish = 0
  self.air_time = 0
end

function Ball:on_ground()
  return Physics.sphere_cast(self.entity.Transform.position, 0.4, Vec3.down,
                             0.25, { ignore = self.entity }) ~= nil
end

function Ball:on_fixed_update(delta)
  local body = self.entity.RigidBody
  local position = self.entity.Transform.position
  if position.y < self.lowest then
    self.falls = self.falls + 1
    self:put_back()
    Audio.play("audio/fall")
    return
  end
  if self.is_frozen then return end
  local is_down = self:on_ground()
  self.air_time = is_down and 0 or self.air_time + delta
  local wish = Vec3(Input.axis("move_x"), 0, -Input.axis("move_forward"))
  if wish:length() > 1 then wish = wish:normalized() end
  body:add_force(wish * (is_down and self.push or self.push * 0.5))
  -- A press counts a moment before landing, and after rolling off an edge.
  self.jump_wish = Input.is_pressed("jump") and 0.12 or self.jump_wish - delta
  if self.jump_wish > 0 and self.air_time < 0.1 then
    self.jump_wish = 0
    self.air_time = 1
    local velocity = body.velocity
    body.velocity = Vec3(velocity.x, self.jump, velocity.z)
    Audio.play("audio/jump")
  end
end

function Ball:put_back()
  local body = self.entity.RigidBody
  self.entity.Transform.position = self.start
  body.velocity = Vec3.zero
  body.angular_velocity = Vec3.zero
end

function Ball:freeze()
  self.is_frozen = true
  self.entity.RigidBody.linear_damping = 4
end

function Ball:on_collision_enter(contact)
  if contact.speed > 2 then
    Audio.play("audio/hit", { volume = math.min(contact.speed / 12, 1),
                              pitch = Random.range(0.9, 1.1) })
  end
end

return Ball
