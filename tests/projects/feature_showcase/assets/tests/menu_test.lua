-- For test.run. What the areas check is up to their scripts.
local checks = require("scripts.checks")

local Tests = {}

function Tests.numbers_open_the_areas(t)
  local seen = { [Scene.current()] = true }
  for number = 1, 6 do
    t:load("scenes/hub")
    t:step()
    t:tap("area" .. number)
    t:check(not seen[Scene.current()], "area " .. number .. " did not open")
    seen[Scene.current()] = true
  end
end

function Tests.an_area_finishes_and_leads_back(t)
  t:load("scenes/prefabs")
  t:step(300)
  t:equal(checks.running, 0, "running checks")
  t:equal(checks.failed, {})
  t:check(checks.passed > 0)
  t:tap("back")
  t:equal(Scene.current(), "scenes/hub.scene.json")
end

function Tests.the_menu_can_quit(t)
  t:tap("quit")
  t:check(t:has_quit())
end

return Tests
