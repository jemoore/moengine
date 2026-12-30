local area = require("scripts.area")
local checks = require("scripts.checks")

local function vectors()
  local is, near, equal = checks.is, checks.near, checks.equal

  equal("Vec2.new", Vec2.new(1, 2).y, 2)
  equal("Vec2.zero", Vec2.zero, Vec2(0, 0))
  equal("Vec2.one", Vec2.one, Vec2(1, 1))
  equal("Vec2:length", Vec2(3, 4):length(), 5)
  equal("Vec2:length_squared", Vec2(3, 4):length_squared(), 25)
  near("Vec2:normalized", Vec2(3, 4):normalized(), Vec2(0.6, 0.8))
  equal("Vec2:dot", Vec2(1, 2):dot(Vec2(3, 4)), 11)
  equal("Vec2:distance", Vec2(1, 1):distance(Vec2(4, 5)), 5)
  equal("Vec2:lerp", Vec2(0, 2):lerp(Vec2(4, 4), 0.25), Vec2(1, 2.5))

  equal("Vec3.new", Vec3.new(1, 2, 3).z, 3)
  equal("Vec3.zero", Vec3.zero, Vec3(0, 0, 0))
  equal("Vec3.one", Vec3.one, Vec3(1, 1, 1))
  equal("Vec3.up", Vec3.up, Vec3(0, 1, 0))
  equal("Vec3.down", Vec3.down, Vec3(0, -1, 0))
  equal("Vec3.left", Vec3.left, Vec3(-1, 0, 0))
  equal("Vec3.right", Vec3.right, Vec3(1, 0, 0))
  equal("Vec3.forward", Vec3.forward, Vec3(0, 0, -1))
  equal("Vec3.back", Vec3.back, Vec3(0, 0, 1))
  equal("Vec3:length", Vec3(2, 3, 6):length(), 7)
  equal("Vec3:length_squared", Vec3(2, 3, 6):length_squared(), 49)
  near("Vec3:normalized", Vec3(0, 0, 9):normalized(), Vec3.back)
  equal("Vec3:normalized", Vec3.zero:normalized(), Vec3.zero)
  equal("Vec3:dot", Vec3(1, 2, 3):dot(Vec3(4, 5, 6)), 32)
  equal("Vec3:cross", Vec3.right:cross(Vec3.up), Vec3.back)
  equal("Vec3:distance", Vec3(1, 1, 1):distance(Vec3(3, 4, 7)), 7)
  equal("Vec3:lerp", Vec3.zero:lerp(Vec3(4, 8, 2), 0.5), Vec3(2, 4, 1))
  near("Vec3:angle", Vec3.up:angle(Vec3(1, 1, 0)), 45, 0.01)
  near("Vec3:reflect", Vec3(1, -1, 0):reflect(Vec3.up), Vec3(1, 1, 0))

  equal("Vec4.new", Vec4.new(1, 2, 3, 4).w, 4)
  equal("Vec4.zero", Vec4.zero, Vec4(0, 0, 0, 0))
  equal("Vec4.one", Vec4.one, Vec4(1, 1, 1, 1))
  equal("Vec4:length", Vec4(1, 1, 1, 1):length(), 2)
  equal("Vec4:length_squared", Vec4(1, 2, 2, 4):length_squared(), 25)
  near("Vec4:normalized", Vec4(2, 2, 2, 2):normalized(),
       Vec4(0.5, 0.5, 0.5, 0.5))
  equal("Vec4:dot", Vec4(1, 2, 3, 4):dot(Vec4.one), 10)
  equal("Vec4:distance", Vec4.zero:distance(Vec4(1, 1, 1, 1)), 2)
  equal("Vec4:lerp", Vec4.zero:lerp(Vec4.one, 0.5), Vec4(0.5, 0.5, 0.5, 0.5))

  -- Values cannot be changed in place, which would only change a copy.
  checks.fails("Vec3.new", function() local v = Vec3.one; v.x = 5 end,
               "cannot be changed")
  is("Vec3.new", -Vec3(1, 2, 3) * 2 + Vec3.one / 2 == Vec3(-1.5, -3.5, -5.5))
end

local function rotations()
  local near = checks.near
  local quarter = Quat.from_axis_angle(Vec3.up, 90)
  near("Quat.from_axis_angle", quarter * Vec3.forward, Vec3.left)
  near("Quat.from_euler", Quat.from_euler(0, 90, 0) * Vec3.forward, Vec3.left)
  near("Quat.look_rotation", Quat.look_rotation(Vec3.right) * Vec3.forward,
       Vec3.right)
  checks.equal("Quat.identity", Quat.identity * Vec3(1, 2, 3), Vec3(1, 2, 3))
  checks.equal("Quat.new", Quat.new(0, 0, 0, 1), Quat.identity)
  near("Quat:angle", quarter:angle(Quat.identity), 90, 0.05)
  near("Quat:dot", quarter:dot(quarter), 1)
  near("Quat:euler", Quat.from_euler(10, 20, 30):euler(), Vec3(10, 20, 30),
       0.01)
  near("Quat:inverse", quarter:inverse() * Vec3.left, Vec3.forward)
  near("Quat:normalized", Quat(0, 0, 0, 5):normalized().w, 1)
  near("Quat:slerp", Quat.identity:slerp(quarter, 0.5):angle(Quat.identity),
       45, 0.05)
end

local function colors()
  local equal = checks.equal
  equal("Color.new", Color.new(0.1, 0.2, 0.3).a, 1)
  equal("Color.black", Color.black, Color(0, 0, 0))
  equal("Color.white", Color.white, Color(1, 1, 1))
  equal("Color.red", Color.red, Color(1, 0, 0))
  equal("Color.green", Color.green, Color(0, 1, 0))
  equal("Color.blue", Color.blue, Color(0, 0, 1))
  equal("Color.clear", Color.clear.a, 0)
  -- Written colors are not linear: half as bright is much less than 0.5.
  checks.near("Color.from_hex", Color.from_hex("#808080").r, 0.2159)
  equal("Color:to_hex", Color.from_hex("#ff800080"):to_hex(), "#ff800080")
  equal("Color:lerp", Color.black:lerp(Color.red, 0.5), Color(0.5, 0, 0))
end

return area.new(function()
  vectors()
  rotations()
  colors()
end)
