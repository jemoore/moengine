local area = require("scripts.area")
local checks = require("scripts.checks")
local shared = require("scripts.shared")

local function entities(root)
  local is, equal = checks.is, checks.equal
  local parent = Scene.create("parent", root)
  local child = Scene.create("child", parent)
  is("Scene.create", child:is_valid() and child.name == "child")
  equal("Scene.find", Scene.find("child"), child)
  equal("Scene.find", Scene.find("nobody"), nil)
  is("Entity:is_valid", parent:is_valid())
  is("Entity:id", #child:id() == 36 and child:id() ~= parent:id())
  child.name = "kid"
  equal("Entity:name", child.name, "kid")
  equal("Entity:name", child.Name.name, "kid")

  equal("Entity:parent", child:parent(), parent)
  equal("Entity:children", parent:children()[1], child)
  equal("Entity:children", #parent:children(), 1)
  parent.Transform.position = Vec3(1, 2, 3)
  child:set_parent(nil, true)
  is("Entity:set_parent", child:parent() == nil and #parent:children() == 0)
  checks.near("Entity:set_parent", child.Transform.position, Vec3(1, 2, 3))
  child:set_parent(parent)
  checks.near("Entity:set_parent", child.Transform.world_position,
              Vec3(2, 4, 6))

  child:add_tag("small")
  child:add_tag("small")
  is("Entity:add_tag", #child.Name.tags == 1)
  is("Entity:has_tag", child:has_tag("small") and not child:has_tag("large"))
  equal("Scene.find_all_with_tag", Scene.find_all_with_tag("small")[1], child)
  child:remove_tag("small")
  is("Entity:remove_tag", not child:has_tag("small"))

  local light = child:add("PointLight", { intensity = 7 })
  equal("Entity:add", light.intensity, 7)
  equal("Component:entity", light:entity(), child)
  is("Entity:has", child:has("PointLight") and not child:has("Camera"))
  is("Entity:get", child:get("PointLight").intensity == 7 and
         child:get("Camera") == nil)
  is("Scene.find_all_with", Scene.find_all_with("PointLight")[1] == child)
  child:remove("PointLight")
  is("Entity:remove", not child:has("PointLight"))
  checks.fails("Entity:add", function() child:add("PointLihgt") end,
               "PointLight")

  parent:destroy()
  is("Entity:destroy", parent:is_valid())  -- Until all scripts are done.
  area.frame()
  is("Entity:destroy", not parent:is_valid() and not child:is_valid())
  checks.fails("Entity:is_valid", function() return child.name end,
               "destroyed")
end

local function transforms(root)
  local near = checks.near
  local parent = Scene.create("parent", root)
  local entity = Scene.create("child", parent)
  local transform = entity.Transform
  parent.Transform.position = Vec3(10, 0, 0)
  transform:translate(Vec3(1, 0, 0))
  transform:translate(Vec3(1, 0, 0))
  near("Transform:translate", transform.position, Vec3(2, 0, 0))
  near("Transform:world_position", transform.world_position, Vec3(12, 0, 0))
  transform.world_position = Vec3(0, 5, 0)
  near("Transform:world_position", transform.position, Vec3(-10, 5, 0))

  near("Transform:forward", transform:forward(), Vec3.forward)
  near("Transform:right", transform:right(), Vec3.right)
  near("Transform:up", transform:up(), Vec3.up)
  transform:rotate(Vec3.up, 90)
  near("Transform:rotate", transform:forward(), Vec3.left)
  near("Transform:euler", transform.euler, Vec3(0, 90, 0), 0.01)
  transform.euler = Vec3(0, 180, 0)
  near("Transform:euler", transform:forward(), Vec3.back)
  transform:look_at(Vec3(0, 5, -9))
  near("Transform:look_at", transform:forward(), Vec3.forward)
  transform:look_at(parent)
  near("Transform:look_at", transform:forward(),
       Vec3(10, -5, 0):normalized())
  parent.Transform:rotate(Vec3.up, 90)
  transform.world_rotation = Quat.identity
  near("Transform:world_rotation", transform:forward(), Vec3.forward)
  near("Transform:world_rotation", transform.euler, Vec3(0, -90, 0), 0.01)
  parent:destroy()
end

local function callbacks(root)
  shared.events = {}
  local probe = Scene.create("probe", root)
  probe:add("Script", { scripts = { { script = "scripts/probe",
                                      properties = { label = "x" } } } })
  area.wait_until(function() return shared.events.on_update end, "on_update")
  area.wait_until(function() return shared.events.on_fixed_update end,
                  "on_fixed_update")
  checks.equal("on_start", shared.events.on_start, "x")
  checks.near("on_update", shared.events.on_update, 0, 0.1)
  checks.near("on_fixed_update", shared.events.on_fixed_update, 1 / 60)
  checks.equal("Entity:script", probe:script("probe").label, "x")
  checks.equal("Entity:script", probe:script("hub"), nil)
  checks.equal("on_destroy", shared.events.on_destroy, nil)
  probe:destroy()
  area.frame()
  checks.equal("on_destroy", shared.events.on_destroy, "x")
end

return area.new(function(self)
  entities(self.entity)
  transforms(self.entity)
  callbacks(self.entity)
end)
