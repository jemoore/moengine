-- Plays each level to its end with the controls, as a player would.
local Tests = {}

local function ball() return Scene.find("ball") end
local function level() return Scene.find("level"):script("level") end

-- Steers for one step so that the marble comes to rest at a place.
local function steer(t, x, z)
  local place, velocity = ball().Transform.position, ball().RigidBody.velocity
  local function axis(to, from, speed)
    return math.max(-1, math.min(1, (to - from) * 0.9 - speed * 0.45))
  end
  t:axis("move_x", axis(x, place.x, velocity.x))
  t:axis("move_forward", -axis(z, place.z, velocity.z))
  t:step()
  return Vec3(x - place.x, 0, z - place.z):length()
end

local function roll(t, x, z)
  for _ = 1, 900 do
    if steer(t, x, z) < 0.35 or level().is_done then return end
  end
  t:check(false, string.format("it did not get to %g, %g, but to %s", x, z,
                               tostring(ball().Transform.position)))
end

-- Jumps on the way, after `run` meters.
local function jump(t, x, z, run)
  local from = ball().Transform.position
  for _ = 1, 300 do
    steer(t, x, z)
    local place = ball().Transform.position
    if Vec3(place.x - from.x, 0, place.z - from.z):length() > run then break end
  end
  t:press("jump")
  steer(t, x, z)
  t:release("jump")
  roll(t, x, z)
end

local function wait_for(t, x, z, condition)
  for _ = 1, 1200 do
    steer(t, x, z)
    if condition() then return end
  end
  t:check(false, "waited in vain")
end

local function finished(t, next_scene)
  t:equal(level().taken, level().gems, "gems")
  t:check(level().is_done, "the goal was reached")
  t:equal(ball():script("ball").falls, 0, "falls")
  t:check(Save.get("best " .. Scene.current()) > 0, "the time is saved")
  t:axis("move_x", 0)
  t:axis("move_forward", 0)
  t:step(10)
  t:tap("continue")
  t:step(5)
  t:equal(Scene.current(), next_scene)
end

function Tests.level_1_can_be_finished(t)
  t:step(30)
  roll(t, 0, -9)
  roll(t, 0, -15)
  roll(t, -2.8, -18)
  roll(t, 2.8, -20)
  roll(t, 0, -21)
  roll(t, 0, -26)
  roll(t, 0, -32)
  t:check(Scene.find("goal"):script("goal").is_open, "the gate is open")
  roll(t, 0, -36)
  finished(t, "scenes/level2.scene.json")
end

function Tests.level_2_can_be_finished(t)
  t:load("scenes/level2")
  t:step(10)
  local ferry = Scene.find("ferry").Transform
  roll(t, 0, -2)
  -- The start of a stay there, so that there is time to roll on.
  wait_for(t, 0, -2, function() return ferry.position.z < -6 end)
  wait_for(t, 0, -2, function() return ferry.position.z > -5.1 end)
  roll(t, 0, -5)
  for _ = 1, 600 do
    steer(t, 0, ferry.position.z)
    if ferry.position.z < -12.95 then break end
  end
  roll(t, 0, -18)
  roll(t, 1.5, -18)
  jump(t, 6, -18, 1)
  jump(t, 10.5, -18, 0.5)
  jump(t, 10.5, -24.5, 0.5)
  roll(t, 10.5, -26.5)
  roll(t, 12.6, -28.3)
  roll(t, 10.5, -28.5)
  finished(t, "scenes/level3.scene.json")
end

function Tests.level_3_can_be_finished(t)
  t:load("scenes/level3")
  t:step(10)
  local elevator = Scene.find("elevator").Transform
  roll(t, 0, -2)
  roll(t, 0, -9)
  roll(t, 0, -15.5)
  roll(t, -4.3, -15.8)
  roll(t, -4.4, -24.2)
  roll(t, 4, -24.3)
  roll(t, 0, -24.4)
  wait_for(t, 0, -24.4, function() return elevator.position.y > 1 end)
  wait_for(t, 0, -24.4, function() return elevator.position.y < -0.2 end)
  roll(t, 0, -27)
  wait_for(t, 0, -27, function() return elevator.position.y > 4.7 end)
  roll(t, 0, -30.5)
  roll(t, -3, -31)
  roll(t, 0, -35)
  finished(t, "scenes/main.scene.json")
end

return Tests
