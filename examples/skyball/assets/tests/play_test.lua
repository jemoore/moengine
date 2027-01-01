local Tests = {}

local function ball() return Scene.find("ball") end

function Tests.keys_roll_the_marble(t)
  t:step(30)
  local start = ball().Transform.position
  t:near(start.y, 0.5, 0.05)
  t:axis("move_x", 1)
  t:step(30)
  t:axis("move_x", 0)
  t:check(ball().Transform.position.x > start.x + 0.5)
  t:check(ball().RigidBody.angular_velocity.z < -1, "it rolls and does not slide")
end

function Tests.it_jumps_only_from_the_ground(t)
  t:step(30)
  t:tap("jump")
  t:step(20)
  local speed = ball().RigidBody.velocity.y
  t:check(ball().Transform.position.y > 1.5)
  t:tap("jump")
  t:check(ball().RigidBody.velocity.y < speed, "not in the air")
  t:step(90)
  t:near(ball().Transform.position.y, 0.5, 0.05)
end

function Tests.a_fall_puts_it_back(t)
  t:step(10)
  t:axis("move_x", 1)
  for _ = 1, 400 do
    t:step()
    if ball():script("ball").falls > 0 then break end
  end
  t:axis("move_x", 0)
  t:equal(ball():script("ball").falls, 1)
  t:step(60)
  t:near(ball().Transform.position, Vec3(0, 0.5, 2), 0.1)
  t:check(Scene.find("stats").UiText.text:find("Falls  1"), "it is shown")
end

function Tests.the_goal_is_closed_without_the_gems(t)
  t:step(5)
  ball().Transform.position = Vec3(0, 2.6, -36)
  t:step(30)
  t:check(not Scene.find("level"):script("level").is_done)
end

function Tests.crates_fall_over(t)
  t:step(30)
  local crate = Scene.find("crate")
  local before = crate.Transform.position
  ball().Transform.position = Vec3(1.8, 0.6, -12)
  ball().RigidBody.velocity = Vec3(0, 0, -12)
  t:step(90)
  t:check(crate.Transform.position:distance(before) > 0.3)
end

function Tests.bumpers_throw_it_away(t)
  t:load("scenes/level2")
  t:step(5)
  ball().Transform.position = Vec3(8.8, 1.5, -22.4)
  ball().RigidBody.velocity = Vec3(0, 0, -4)
  t:step(12)
  t:check(ball().RigidBody.velocity.z > 4)
end

function Tests.restarting_begins_again(t)
  t:step(100)
  ball().Transform.position = Vec3(0, 0.8, -9)
  t:step(5)
  t:equal(Scene.find("level"):script("level").taken, 1)
  t:tap("restart")
  t:step(3)
  t:equal(Scene.find("level"):script("level").taken, 0)
  t:check(Scene.find("level"):script("level").time < 1)
end

return Tests
