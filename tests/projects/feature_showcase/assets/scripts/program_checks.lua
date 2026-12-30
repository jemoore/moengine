local area = require("scripts.area")
local checks = require("scripts.checks")
local shared = require("scripts.shared")

local function time()
  local is = checks.is
  checks.near("Time.fixed_delta", Time.fixed_delta(), 1 / 60)
  local now, frame = Time.now(), Time.frame()
  area.frame()
  is("Time.delta", Time.delta() > 0)
  is("Time.now", Time.now() > now and Time.now() < now + 1)
  checks.equal("Time.frame", Time.frame(), frame + 1)
  Time.scale = 0
  area.frame()
  now = Time.now()
  area.frame()
  is("Time.scale", Time.scale == 0 and Time.now() == now and
         Time.delta() == 0)
  Time.scale = 1
  checks.fails("Time.scale", function() Time.scale = 11 end, "from 0 to 10")

  local after, every, cancelled = 0, 0, 0
  local start = Time.now()
  Timer.after(0.2, function() after = Time.now() end)
  local ticking = Timer.every(0.1, function() every = every + 1 end)
  Timer.cancel(Timer.after(0.1, function() cancelled = cancelled + 1 end))
  area.wait_until(function() return every == 3 end, "timers")
  Timer.cancel(ticking)
  area.wait_until(function() return Time.now() > start + 0.6 end, "time")
  checks.near("Timer.after", after - start, 0.2, 0.05)
  checks.equal("Timer.every", every, 3)
  checks.equal("Timer.cancel", cancelled, 0)
end

local function random()
  local is = checks.is
  Random.seed(5)
  local a, b = Random.int(1, 1000000), Random.range(0, 1)
  Random.seed(5)
  is("Random.seed", Random.int(1, 1000000) == a and Random.range(0, 1) == b)
  local seen = {}
  for _ = 1, 200 do
    local x, n = Random.range(-1, 3), Random.int(1, 3)
    if x < -1 or x > 3 then is("Random.range", false) end
    seen[n] = true
    seen[Random.pick({ "a", "b" })] = true
  end
  is("Random.range", b >= 0 and b <= 1)
  is("Random.int", #seen == 3)
  is("Random.pick", seen.a and seen.b)
end

local function save()
  Save.set("list", { 1, "two", { three = true } })
  local list = Save.get("list")
  checks.is("Save.set", list[1] == 1 and list[2] == "two" and list[3].three)
  checks.equal("Save.get", Save.get("nothing", "default"), "default")
  Save.delete("list")
  checks.equal("Save.delete", Save.get("list"), nil)
  checks.fails("Save.set", function() Save.set("a", Vec3.up) end, "Vec3")
end

local function assets()
  checks.is("Assets.exists", Assets.exists("prefabs/ball") and
                not Assets.exists("prefabs/bell"))
  local done = false
  Assets.preload({ "prefabs/ball", "audio/tone.wav" }, function() done = true end)
  checks.is("Assets.preload", not done)
  area.wait_until(function() return done end, "assets")
  checks.is("Assets.preload", done)
end

-- Scripts cannot see these effects, so the test looks for them.
local function program()
  Log.info("an information")
  Log.warn("a warning")
  Log.error("an error on purpose")
  checks.equal("App.version", App.version(), "1.2.3")
  local platforms = { windows = true, linux = true, macos = true }
  checks.is("App.platform", platforms[App.platform()])
  App.set_window_title("moengine showcase")
  App.set_fullscreen(true)
  area.frame()
  App.set_fullscreen(false)
  Input.set_cursor_locked(true)
  area.frame()
  Input.set_cursor_locked(false)
end

local function input()
  local is = checks.is
  area.ask("Press and hold Space", function()
    return Input.is_pressed("jump")
  end)
  is("Input.is_pressed", true)
  is("Input.is_down", Input.is_down("jump"))
  is("Input.is_key_down", Input.is_key_down("Space"))
  area.frame()
  is("Input.is_pressed", not Input.is_pressed("jump"))
  is("Input.is_released", not Input.is_released("jump"))
  area.ask("Release Space", function() return Input.is_released("jump") end)
  is("Input.is_released", not Input.is_down("jump"))
  area.ask("Hold A", function() return Input.axis("strafe") < -0.5 end)
  area.ask("Release A and hold D", function()
    return Input.axis("strafe") > 0.5
  end)
  is("Input.axis", true)
  area.ask("Release D", function() return Input.axis("strafe") == 0 end)
  local before = Input.mouse_position()
  area.ask("Move the mouse", function()
    return Input.mouse_delta() ~= Vec2.zero
  end)
  is("Input.mouse_delta", true)
  is("Input.mouse_position", Input.mouse_position() ~= before)
  area.ask("Turn the mouse wheel", function()
    return Input.scroll() ~= Vec2.zero
  end)
  is("Input.scroll", true)
end

return area.new(function()
  if not shared.reloading then
    time()
    random()
    save()
    assets()
    program()
    input()
    checks.fails("Scene.load", function() Scene.load("scenes/none") end,
                 "none")
    shared.reloading = true
    shared.old_frame = Time.frame()
    Scene.create("not in the file")
    Scene.reload()
    checks.is("Scene.reload", Scene.find("not in the file"))
    -- The other scene starts with the count at 0.
    area.frame()
  end
  shared.reloading = false
  checks.is("Scene.reload", not Scene.find("not in the file"))
  checks.is("Scene.load", Scene.current() == "scenes/scripting.scene.json")
end)
