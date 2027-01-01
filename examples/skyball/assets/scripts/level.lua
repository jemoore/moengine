-- Counts gems and time, and leads to the next level.
local Level = {
  properties = {
    title = { type = "string", default = "", doc = "Shown at the start." },
    next = { type = "string", default = "", doc = "The next scene, or empty at the end." },
  },
}

local function clock(seconds)
  return string.format("%d:%04.1f", seconds // 60, seconds % 60)
end

function Level:on_start()
  self.time = 0
  self.taken = 0
  self.gems = #Scene.find_all_with_tag("gem")
  self.is_done = false
  self.ball = Scene.find("ball"):script("ball")
  self.goal = Scene.find("goal"):script("goal")
  self.message = Scene.find("message").UiText
  self.hint = Scene.find("hint").UiText
  self.stats = Scene.find("stats").UiText
  self:say(self.title, "Arrows or WASD to roll, Space to jump")
  Timer.after(3, function()
    if not self.is_done then self:say("", "") end
  end)
end

function Level:say(message, hint)
  self.message.text = message
  self.hint.text = hint
end

function Level:gem_taken()
  self.taken = self.taken + 1
  Audio.play("audio/gem", { pitch = 1 + 0.08 * self.taken })
  if self.taken == self.gems then
    self.goal:open()
    Audio.play("audio/open")
  end
end

function Level:finish()
  if self.is_done then return end
  self.is_done = true
  self.ball:freeze()
  Audio.play("audio/win")
  local key = "best " .. Scene.current()
  local best = Save.get(key)
  local is_best = not best or self.time < best
  if is_best then Save.set(key, self.time) end
  self:say(self.next == "" and "YOU MADE IT!" or "WELL DONE!",
           (is_best and "New best time: " or "Time: ") .. clock(self.time) ..
           (self.next == "" and "\nEnter to start again" or "\nEnter for the next level"))
end

function Level:on_update()
  if self.is_done then
    if Input.is_pressed("continue") then
      Scene.load(self.next == "" and "scenes/main" or self.next)
    end
    return
  end
  if Input.is_pressed("restart") then Scene.reload() end
  self.stats.text = string.format("Gems  %d / %d\nTime  %s\nFalls  %d", self.taken,
                                  self.gems, clock(self.time), self.ball.falls)
end

function Level:on_fixed_update(delta)
  if not self.is_done then self.time = self.time + delta end
end

return Level
