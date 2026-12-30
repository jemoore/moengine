#include "script_classes.h"

#include <initializer_list>
#include <utility>
#include <variant>

#include "moengine/core/check.h"

namespace moengine {
namespace {

// Instances of a class share a metatable, so that a new version only has to be
// put there.
constexpr std::string_view kLua = R"lua(
-- Scripts can replace the global ones.
local error, ipairs, next, pairs, rawget, rawlen, setmetatable, tostring, type =
    error, ipairs, next, pairs, rawget, rawlen, setmetatable, tostring, type

local metatables = {}
local pending = {}
local lua = {}

-- Runs a file, and describes the class that it returns.
function lua.prepare(key, chunk, callbacks)
  local class = chunk()
  if type(class) ~= "table" then
    error("the script must return a table with its functions, not "
          .. type(class), 0)
  end
  local found = {}
  for i, name in ipairs(callbacks) do
    local callback = class[name]
    if callback ~= nil and type(callback) ~= "function" then
      error(name .. " must be a function", 0)
    end
    found[i] = callback ~= nil
  end
  pending[key] = class
  return { callbacks = found, properties = class.properties }
end

function lua.commit(key)
  metatables[key] = metatables[key] or {}
  metatables[key].__index = pending[key]
  pending[key] = nil
end

function lua.create(key, entity, values)
  local self = setmetatable({}, metatables[key])
  self.entity = entity
  for name, value in pairs(values) do self[name] = value end
  return self
end

function lua.set(self, values)
  for name, value in pairs(values) do self[name] = value end
end

function lua.add(self, values)
  for name, value in pairs(values) do
    if rawget(self, name) == nil then self[name] = value end
  end
end

function lua.call(self, name, argument)
  self[name](self, argument)
end

-- Makes a copy that can be converted, whatever is in it. Shortens what is too
-- large or refers to itself.
local function describe(value, depth, budget, parents)
  if type(value) == "function" or type(value) == "thread" then
    return "(" .. type(value) .. ")"
  end
  if type(value) ~= "table" then return value end
  if parents[value] then return "(the table around this)" end
  if depth == 0 then return "(table)" end
  parents[value] = true
  local count = 0
  for _ in next, value do count = count + 1 end
  local is_list = count > 0 and count == rawlen(value)
  local result = {}
  for key, element in next, value do
    if budget.left == 0 then
      if not is_list then result["..."] = "(more)" end
      break
    end
    budget.left = budget.left - 1
    if is_list then
      result[#result + 1] = describe(value[#result + 1], depth - 1, budget,
                                     parents)
    elseif type(element) ~= "function" then
      result[tostring(key)] = describe(element, depth - 1, budget, parents)
    end
  end
  parents[value] = nil
  return result
end

function lua.describe(value)
  return describe(value, 8, { left = 2000 }, {})
end

function lua.evaluate(chunk)
  return lua.describe((chunk()))
end

return lua
)lua";

}  // namespace

ScriptClasses::ScriptClasses(ScriptVm& vm, const ScriptContext& context,
                             const ScriptRunner::ScriptLoader& load)
    : vm_(vm), context_(context), load_(load) {
  const StatusOr<ScriptValue> lua = vm_.Run(kLua, "engine");
  MO_CHECK(lua.ok(), lua.status().ToString());
  for (const auto& [name, function] : std::get<ScriptTable>(*lua).fields) {
    lua_.emplace(name, std::get<ScriptFunction>(function));
  }
}

Status ScriptClasses::Load(const AssetRef& script, ScriptClass& target) {
  MO_ASSIGN_OR_RETURN(ScriptRunner::Source source, load_(script));
  target.path = std::move(source.path);
  MO_ASSIGN_OR_RETURN(ScriptFunction chunk, vm_.Load(source.text, target.path));
  ScriptList names;
  names.reserve(kScriptCallbackNames.size());
  for (const std::string_view name : kScriptCallbackNames) {
    names.emplace_back(std::string(name));
  }
  const std::string key = script.id.ToString();
  MO_ASSIGN_OR_RETURN(
      const ScriptValue result,
      vm_.Call(lua_.at("prepare"), {key, std::move(chunk), std::move(names)}));

  const auto& described = std::get<ScriptTable>(result);
  const ScriptValue* const properties = described.Find("properties");
  StatusOr<std::vector<ScriptProperty>> parsed =
      types_.Parse(properties ? *properties : ScriptValue(), context_);
  if (!parsed.ok()) return parsed.status().WithContext(target.path);
  // Nothing can fail from here on.
  target.properties = *std::move(parsed);
  const auto& found = std::get<ScriptList>(*described.Find("callbacks"));
  for (size_t i = 0; i < target.has.size(); ++i) {
    target.has.at(i) = std::get<bool>(found[i]);
  }
  target.usable = true;
  return vm_.Call(lua_.at("commit"), {key}).status();
}

StatusOr<const ScriptClass*> ScriptClasses::Get(const AssetRef& script) {
  const auto [it, is_new] = classes_.try_emplace(script.id);
  if (is_new) {
    it->second.path = script.path;
    MO_RETURN_IF_ERROR(Load(script, it->second));
  }
  return &it->second;
}

Status ScriptClasses::Reload(const AssetRef& script) {
  const auto it = classes_.find(script.id);
  if (it == classes_.end()) return OkStatus();  // Not in use yet.
  ScriptClass fresh = it->second;
  MO_RETURN_IF_ERROR(Load(script, fresh));
  it->second = std::move(fresh);
  return OkStatus();
}

StatusOr<ScriptObject> ScriptClasses::Create(const AssetRef& script,
                                             Entity entity,
                                             ScriptTable values) {
  MO_ASSIGN_OR_RETURN(const ScriptValue instance,
                      vm_.Call(lua_.at("create"), {script.id.ToString(), entity,
                                                   std::move(values)}));
  return std::get<ScriptObject>(instance);
}

Status ScriptClasses::SetFields(const ScriptObject& instance,
                                ScriptTable values) {
  return vm_.Call(lua_.at("set"), {instance, std::move(values)}).status();
}

Status ScriptClasses::AddFields(const ScriptObject& instance,
                                ScriptTable values) {
  return vm_.Call(lua_.at("add"), {instance, std::move(values)}).status();
}

StatusOr<ScriptValue> ScriptClasses::Describe(const ScriptValue& value) {
  return vm_.Call(lua_.at("describe"), {value});
}

StatusOr<ScriptValue> ScriptClasses::Evaluate(const ScriptFunction& chunk) {
  return vm_.Call(lua_.at("evaluate"), {chunk});
}

Status ScriptClasses::Call(const ScriptObject& instance,
                           ScriptCallback callback,
                           const ScriptValue& argument) {
  const std::string_view name =
      kScriptCallbackNames.at(static_cast<size_t>(callback));
  return vm_.Call(lua_.at("call"), {instance, std::string(name), argument})
      .status();
}

}  // namespace moengine
