local area = require("scripts.area")
local checks = require("scripts.checks")
local shared = require("scripts.shared")

local function queries()
  local is = checks.is
  local down = Vec3.down
  local from = Vec3(-20, 20, 0)  -- Above the tower of static shapes.
  local hit = Physics.raycast(from, down, 100)
  checks.equal("Physics.raycast", hit.entity.name, "query sphere")
  checks.equal("Physics.raycast", hit.collider, hit.entity)
  checks.near("Physics.raycast", hit.point, Vec3(-20, 6, 0))
  checks.near("Physics.raycast", hit.normal, Vec3.up)
  checks.near("Physics.raycast", hit.distance, 14)
  is("Physics.raycast", Physics.raycast(from, down, 5) == nil)
  local ignoring = Physics.raycast(from, down, 100, { ignore = hit.entity })
  checks.equal("Physics.raycast", ignoring.entity.name, "query floor")

  local all = Physics.raycast_all(from, down, 100, { triggers = true })
  is("Physics.raycast_all", #all >= 3 and
         all[1].entity.name == "query trigger" and
         all[2].entity.name == "query sphere")

  local beside = from + Vec3(1.5, 0, 0)
  is("Physics.sphere_cast",
     Physics.raycast(beside, down, 100).entity.name == "query floor" and
         Physics.sphere_cast(beside, 1, down, 100).entity.name ==
             "query sphere")

  is("Physics.overlap_sphere",
     #Physics.overlap_sphere(Vec3(-20, 3, 0), 2.5) == 2 and
         #Physics.overlap_sphere(Vec3(-20, 15, 0), 1) == 0)
  -- A thin box that only reaches the sphere when it is turned.
  local center, size = Vec3(-20, 4.5, 3), Vec3(6, 0.1, 0.1)
  is("Physics.overlap_box", #Physics.overlap_box(center, size) == 0 and
         #Physics.overlap_box(center, size, Quat.from_euler(0, 90, 0)) == 1)

  -- One of each collider, with all settings changed.
  for _, name in ipairs({ "box", "sphere", "capsule", "mesh" }) do
    local shape = Scene.find("gallery " .. name)
    local above = shape.Transform.world_position + Vec3(0, 5, 0)
    local found = Physics.raycast(above, down, 10,
                                  { triggers = true, layers = { "gallery" } })
    checks.is("Physics.raycast", found and found.entity == shape, name)
    checks.is("Physics.raycast", not Physics.raycast(above, down, 5), name)
  end
end

local function bodies(self)
  local near = checks.near
  local floating = Scene.find("floating")
  local body = floating.RigidBody  -- 2 kg, without gravity or damping.
  body.velocity = Vec3(1, 0, 0)
  near("RigidBody:velocity", body.velocity, Vec3(1, 0, 0))
  body:add_impulse(Vec3(0, 4, 0))
  near("RigidBody:add_impulse", body.velocity, Vec3(1, 2, 0))
  body.velocity = Vec3.zero
  body:add_force(Vec3(120, 0, 0))
  self:wait_steps(2)
  near("RigidBody:add_force", body.velocity, Vec3(1, 0, 0))
  body.velocity = Vec3.zero
  body.angular_velocity = Vec3(0, 2, 0)
  near("RigidBody:angular_velocity", body.angular_velocity, Vec3(0, 2, 0))
  body.angular_velocity = Vec3.zero
  body:add_torque(Vec3(0, 20, 0))
  self:wait_steps(2)
  checks.is("RigidBody:add_torque", body.angular_velocity.y > 0.5)

  body:sleep()
  self:wait_steps(1)
  local before = floating.Transform.rotation
  self:wait_steps(5)
  checks.equal("RigidBody:sleep", floating.Transform.rotation, before)
  body:wake()
  body.angular_velocity = Vec3(0, 2, 0)
  self:wait_steps(5)
  checks.is("RigidBody:wake", floating.Transform.rotation ~= before)

  local lift = Scene.find("lift")
  local goal = lift.Transform.position + Vec3(0, 0.1, 0)
  lift.RigidBody:move_kinematic(goal, Quat.from_euler(0, 45, 0))
  self:wait_steps(2)
  near("RigidBody:move_kinematic", lift.Transform.position, goal)
  near("RigidBody:move_kinematic", lift.Transform.euler, Vec3(0, 45, 0), 0.05)
  checks.fails("RigidBody:move_kinematic", function()
    body:move_kinematic(Vec3.zero)
  end, "kinematic")
end

local function contacts(self)
  shared.events = {}
  local events = shared.events
  local ball = Scene.find("ball")
  ball.RigidBody.velocity = Vec3.zero
  area.wait_until(function() return events.on_collision_enter end, "a contact")
  local contact = events.on_collision_enter
  checks.equal("on_collision_enter", contact.other.name, "ground")
  checks.near("on_collision_enter", contact.normal, Vec3.up, 0.01)
  checks.is("on_collision_enter", contact.speed > 1)
  checks.equal("on_trigger_enter", events.on_trigger_enter, Scene.find("zone"))
  ball.RigidBody.velocity = Vec3(0, 12, 0)
  area.wait_until(function() return events.on_collision_exit end, "leaving")
  checks.equal("on_collision_exit", events.on_collision_exit,
               Scene.find("ground"))
  ball.RigidBody.velocity = Vec3(20, 5, 0)
  area.wait_until(function() return events.on_trigger_exit end, "leaving")
  checks.equal("on_trigger_exit", events.on_trigger_exit, Scene.find("zone"))
end

local function settings(self)
  checks.near("Physics.gravity", Physics.gravity, Vec3(0, -10, 0))
  local faller = Scene.create("faller")
  faller.Transform.position = Vec3(0, 50, 20)
  faller:add("SphereCollider")
  faller:add("RigidBody", { linear_damping = 0 })
  Physics.gravity = Vec3(0, 10, 0)
  self:wait_steps(3)
  checks.is("Physics.gravity", faller.RigidBody.velocity.y > 0.3)
  Physics.gravity = Vec3(0, -10, 0)
  faller:destroy()

  -- The project says that these two do not touch.
  local ghost = Scene.find("ghost")
  local height = ghost.Transform.position.y
  self:wait_steps(60)
  checks.is("Physics.set_layer_collision",
            ghost.Transform.position.y < height - 2)
  Physics.set_layer_collision("default", "ghost", true)
  ghost.Transform.position = Vec3(4, 3, 0)
  ghost.RigidBody.velocity = Vec3.zero
  self:wait_steps(120)
  checks.near("Physics.set_layer_collision", ghost.Transform.position.y, 0.5,
              0.05)
end

local function character(self)
  local hero = Scene.find("hero")
  local controller = hero.CharacterController
  checks.is("CharacterController:is_grounded", not controller:is_grounded())
  checks.equal("CharacterController:ground_normal", controller:ground_normal(),
               nil)
  -- Down to the ground, and then up a step.
  local velocity = Vec3(0, -3, 0)
  self.on_step = function() controller:move(velocity) end
  self:wait_steps(120)
  checks.is("CharacterController:is_grounded", controller:is_grounded())
  checks.near("CharacterController:ground_normal", controller:ground_normal(),
              Vec3.up, 0.01)
  local start = hero.Transform.position
  velocity = Vec3(0, -1, 2)
  self:wait_steps(60)
  local moved = hero.Transform.position - start
  checks.is("CharacterController:move", moved.z > 1.5 and moved.y > 0.15,
            tostring(moved))
  checks.near("CharacterController:velocity", controller:velocity().z, 2, 0.1)
  self.on_step = nil
end

return area.new(function(self)
  self:wait_steps(1)
  queries()
  contacts(self)
  bodies(self)
  settings(self)
  character(self)
end)
