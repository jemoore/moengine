-- Makes a script that runs its checks from top to bottom, over many frames.
local checks = require("scripts.checks")

local area = {}

-- The next frame.
function area.frame()
  coroutine.yield()
end

function area.wait_until(condition, what)
  local frames = 0
  while not condition() do
    -- A player may take as long as it takes.
    if not checks.prompt then
      frames = frames + 1
      if frames > 600 then error("waited too long for " .. what, 2) end
    end
    coroutine.yield()
  end
end

function area.ask(prompt, condition)
  checks.ask(prompt)
  area.wait_until(condition, prompt)
  checks.ask(nil)
end

-- `run` gets the instance of the script.
function area.new(run)
  local Area = {}

  function Area:on_start()
    self.steps = 0
    checks.start()
    self.routine = coroutine.create(run)
  end

  function Area:on_fixed_update()
    self.steps = self.steps + 1
    -- Set this for what has to happen in every step.
    if self.on_step then self.on_step() end
  end

  -- The scene can end before the checks do.
  function Area:on_destroy()
    if self.routine then checks.running = checks.running - 1 end
  end

  -- At a high frame rate, not every frame has a step of physics.
  function Area:wait_steps(count)
    local goal = self.steps + count
    area.wait_until(function() return self.steps >= goal end, "physics")
  end

  function Area:on_update()
    if self.routine then
      local ok, message = coroutine.resume(self.routine, self)
      if not ok then
        checks.is(Scene.current(), false, tostring(message))
      end
      if coroutine.status(self.routine) == "dead" then
        self.routine = nil
        checks.finish()
      end
    elseif checks.running == 0 and Input.is_pressed("back") then
      Scene.load("scenes/hub")
    end
  end

  return Area
end

return area
