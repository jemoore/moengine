-- The menu. Click on an entry, or press its number.
local checks = require("scripts.checks")

local Hub = {
  properties = {
    scenes = { type = "string", default = "",
               doc = "Names in scenes/, separated by spaces." },
  },
}

function Hub:on_start()
  self.entries = {}
  for name in self.scenes:gmatch("%S+") do
    local number = #self.entries + 1
    local entry = Scene.create(name, self.entity)
    entry:add("UiText", {
      text = number .. "  " .. name, size = 56, anchor = "center",
      offset = Vec2(0, 80 * number - 220),
    })
    self.entries[number] = entry
  end
  checks.equal("Scene.current", Scene.current(), "scenes/hub.scene.json")
end

function Hub:on_update()
  for number, entry in ipairs(self.entries) do
    entry.UiText.color = Ui.is_hovered(entry) and Color(1, 0.6, 0.1)
                             or Color.white
    if Ui.is_clicked(entry) or Input.is_pressed("area" .. number) then
      Scene.load("scenes/" .. entry.name)
    end
  end
  if Input.is_pressed("quit") then App.quit() end
end

return Hub
