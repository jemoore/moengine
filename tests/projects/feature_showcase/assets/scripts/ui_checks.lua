local area = require("scripts.area")
local checks = require("scripts.checks")

return area.new(function()
  local button = Scene.find("button")
  checks.is("Ui.is_hovered", not Ui.is_hovered(button))
  checks.is("Ui.is_clicked", not Ui.is_clicked(button))
  area.ask("Move the mouse over the button", function()
    return Ui.is_hovered(button)
  end)
  checks.is("Ui.is_hovered", not Ui.is_hovered(Scene.find("corner")))
  checks.is("Ui.is_clicked", not Ui.is_clicked(button))
  area.ask("Click the button", function() return Ui.is_clicked(button) end)
  checks.is("Ui.is_hovered", Ui.is_hovered(button))
  -- A hidden element covers the button, and does not take the click.
  local hidden = Scene.find("hidden")
  checks.is("Ui.is_hovered", not Ui.is_hovered(hidden))
  hidden.UiImage.visible = true
  checks.is("Ui.is_hovered", Ui.is_hovered(hidden))
  hidden.UiImage.visible = false
  button.UiImage.color = Color.green
  area.frame()
  checks.is("Ui.is_clicked", not Ui.is_clicked(button))
  local size = Ui.screen_size()
  checks.is("Ui.screen_size", size.x >= 1 and size.y >= 1)
end)
