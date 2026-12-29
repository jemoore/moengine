#include "lua_stack.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include "moengine/core/check.h"

namespace moengine {
namespace {

// Deeper tables are refused, because converting them recurses.
constexpr int kMaxDepth = 32;
// What each level needs at most.
constexpr int kStackPerLevel = 6;

constexpr std::array<const char*, kBoxKindCount> kBoxNames = {
    "Vec2", "Vec3", "Vec4", "Quat", "Color", "Entity", "Component"};

// Their addresses are keys in Lua's registry.
constexpr char kModules = 0;   // The tables of modules, by name.
constexpr char kEntities = 0;  // The userdata of entities, by handle.

// ---- Userdata --------------------------------------------------------------

template <typename T>
constexpr BoxKind KindOf() {
  if constexpr (std::is_same_v<T, Vec2>) return BoxKind::kVec2;
  if constexpr (std::is_same_v<T, Vec3>) return BoxKind::kVec3;
  if constexpr (std::is_same_v<T, Vec4>) return BoxKind::kVec4;
  if constexpr (std::is_same_v<T, Quat>) return BoxKind::kQuat;
  if constexpr (std::is_same_v<T, Color>) return BoxKind::kColor;
  if constexpr (std::is_same_v<T, Entity>) return BoxKind::kEntity;
  if constexpr (std::is_same_v<T, ComponentRef>) return BoxKind::kComponent;
}

template <typename T>
void PushBox(lua_State* lua, const T& value) {
  static_assert(std::is_trivially_copyable_v<T>);
  constexpr BoxKind kKind = KindOf<T>();
  void* const memory = lua_newuserdatauv(lua, sizeof(T), 0);
  std::memcpy(memory, &value, sizeof(T));
  lua_rawgetp(lua, LUA_REGISTRYINDEX,
              StateOf(lua).metatables[static_cast<size_t>(kKind)]);
  lua_setmetatable(lua, -2);
}

// An entity is always the same userdata, so that it can be a key of a table.
void PushEntity(lua_State* lua, Entity entity) {
  const auto key = static_cast<lua_Integer>(entity);
  lua_rawgetp(lua, LUA_REGISTRYINDEX, &kEntities);
  if (lua_rawgeti(lua, -1, key) == LUA_TNIL) {
    lua_pop(lua, 1);
    PushBox(lua, entity);
    lua_pushvalue(lua, -1);
    lua_rawseti(lua, -3, key);
  }
  lua_remove(lua, -2);
}

template <typename T>
T ReadBox(lua_State* lua, int index) {
  T value;
  std::memcpy(&value, lua_touserdata(lua, index), sizeof(T));
  return value;
}

std::optional<ScriptValue> ReadUserdata(lua_State* lua, int index) {
  if (lua_getmetatable(lua, index) == 0) return std::nullopt;
  const void* const metatable = lua_topointer(lua, -1);
  lua_pop(lua, 1);
  const auto& known = StateOf(lua).metatables;
  const auto it = std::ranges::find(known, metatable);
  if (it == known.end()) return std::nullopt;
  switch (static_cast<BoxKind>(it - known.begin())) {
    case BoxKind::kVec2:
      return ReadBox<Vec2>(lua, index);
    case BoxKind::kVec3:
      return ReadBox<Vec3>(lua, index);
    case BoxKind::kVec4:
      return ReadBox<Vec4>(lua, index);
    case BoxKind::kQuat:
      return ReadBox<Quat>(lua, index);
    case BoxKind::kColor:
      return ReadBox<Color>(lua, index);
    case BoxKind::kEntity:
      return ReadBox<Entity>(lua, index);
    case BoxKind::kComponent:
      return ReadBox<ComponentRef>(lua, index);
  }
  return std::nullopt;
}

// ---- Operators -------------------------------------------------------------

std::optional<double> NumberOf(const ScriptValue& value) {
  if (const auto* const number = std::get_if<double>(&value)) return *number;
  if (const auto* const number = std::get_if<int64_t>(&value)) {
    return static_cast<double>(*number);
  }
  return std::nullopt;
}

Vec4 ToVector(const Color& c) { return {c.r, c.g, c.b, c.a}; }
Color ToColor(const Vec4& v) {
  return {.r = v.x, .g = v.y, .b = v.z, .a = v.w};
}

enum class Operator { kAdd, kSubtract, kMultiply, kDivide };

// Nothing if the operator has no meaning for these.
template <typename V>
std::optional<V> Compute(Operator op, const ScriptValue& a,
                         const ScriptValue& b) {
  const V* const v = std::get_if<V>(&a);
  const V* const w = std::get_if<V>(&b);
  if (v && w) {
    switch (op) {
      case Operator::kAdd:
        return *v + *w;
      case Operator::kSubtract:
        return *v - *w;
      case Operator::kMultiply:
        return *v * *w;
      case Operator::kDivide:
        return *v / *w;
    }
  }
  const std::optional<double> left = NumberOf(a);
  const std::optional<double> right = NumberOf(b);
  if (v && right && op == Operator::kMultiply) {
    return *v * static_cast<float>(*right);
  }
  if (v && right && op == Operator::kDivide) {
    return *v / static_cast<float>(*right);
  }
  if (left && w && op == Operator::kMultiply) {
    return static_cast<float>(*left) * *w;
  }
  return std::nullopt;
}

std::optional<ScriptValue> ComputeAny(Operator op, const ScriptValue& a,
                                      const ScriptValue& b) {
  if (const auto v = Compute<Vec3>(op, a, b)) return *v;
  if (const auto v = Compute<Vec2>(op, a, b)) return *v;
  if (const auto v = Compute<Vec4>(op, a, b)) return *v;
  if (const auto* const q = std::get_if<Quat>(&a);
      q && op == Operator::kMultiply) {
    if (const auto* const r = std::get_if<Quat>(&b)) return *q * *r;
    if (const auto* const v = std::get_if<Vec3>(&b)) return *q * *v;
  }
  // Colors compute like vectors.
  const auto as_vector = [](const ScriptValue& value) -> ScriptValue {
    const auto* const color = std::get_if<Color>(&value);
    return color ? ScriptValue(ToVector(*color)) : value;
  };
  const bool both =
      std::holds_alternative<Color>(a) && std::holds_alternative<Color>(b);
  if (both || NumberOf(a) || NumberOf(b)) {
    if (const auto v = Compute<Vec4>(op, as_vector(a), as_vector(b))) {
      return ToColor(*v);
    }
  }
  return std::nullopt;
}

template <Operator op>
StatusOr<int> Arithmetic(lua_State* lua) {
  constexpr std::array<std::string_view, 4> kSymbols = {"+", "-", "*", "/"};
  // Anything can be on one of the sides, so it may not be readable.
  const auto read = [&](int index) {
    const StatusOr<ScriptValue> value = ReadValue(lua, index);
    return value.ok() ? *value : ScriptValue();
  };
  const ScriptValue a = read(1);
  const ScriptValue b = read(2);
  const std::optional<ScriptValue> result = ComputeAny(op, a, b);
  if (!result) {
    return Status(
        StatusCode::kInvalidArgument,
        std::format("cannot compute {} {} {}", TypeNameOf(a),
                    kSymbols[static_cast<size_t>(op)], TypeNameOf(b)));
  }
  MO_RETURN_IF_ERROR(PushValue(lua, *result));
  return 1;
}

StatusOr<int> Negate(lua_State* lua) {
  MO_ASSIGN_OR_RETURN(const ScriptValue value, ReadValue(lua, 1));
  const std::optional<ScriptValue> result =
      ComputeAny(Operator::kMultiply, value, -1.0);
  if (!result) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("cannot negate a {}", TypeNameOf(value)));
  }
  MO_RETURN_IF_ERROR(PushValue(lua, *result));
  return 1;
}

StatusOr<int> AreEqual(lua_State* lua) {
  const StatusOr<ScriptValue> a = ReadValue(lua, 1);
  const StatusOr<ScriptValue> b = ReadValue(lua, 2);
  lua_pushboolean(lua, a.ok() && b.ok() && *a == *b ? 1 : 0);
  return 1;
}

StatusOr<int> ToText(lua_State* lua) {
  MO_ASSIGN_OR_RETURN(const ScriptValue value, ReadValue(lua, 1));
  std::string text;
  if (const auto* const v2 = std::get_if<Vec2>(&value)) {
    text = std::format("Vec2({}, {})", v2->x, v2->y);
  } else if (const auto* const v3 = std::get_if<Vec3>(&value)) {
    text = std::format("Vec3({}, {}, {})", v3->x, v3->y, v3->z);
  } else if (const auto* const v4 = std::get_if<Vec4>(&value)) {
    text = std::format("Vec4({}, {}, {}, {})", v4->x, v4->y, v4->z, v4->w);
  } else if (const auto* const q = std::get_if<Quat>(&value)) {
    text = std::format("Quat({}, {}, {}, {})", q->x, q->y, q->z, q->w);
  } else if (const auto* const c = std::get_if<Color>(&value)) {
    text = std::format("Color({}, {}, {}, {})", c->r, c->g, c->b, c->a);
  } else {
    text = TypeNameOf(value);
  }
  lua_pushlstring(lua, text.data(), text.size());
  return 1;
}

// The field with a one-letter name.
std::optional<float> FieldOf(const ScriptValue& value, char name) {
  const auto pick = [&](std::string_view names,
                        const Vec4& numbers) -> std::optional<float> {
    const size_t index = names.find(name);
    if (index == std::string_view::npos) return std::nullopt;
    return numbers[static_cast<Vec4::length_type>(index)];
  };
  if (const auto* const v3 = std::get_if<Vec3>(&value)) {
    return pick("xyz", Vec4(*v3, 0));
  }
  if (const auto* const v2 = std::get_if<Vec2>(&value)) {
    return pick("xy", Vec4(*v2, 0, 0));
  }
  if (const auto* const v4 = std::get_if<Vec4>(&value)) {
    return pick("xyzw", *v4);
  }
  if (const auto* const q = std::get_if<Quat>(&value)) {
    return pick("xyzw", {q->x, q->y, q->z, q->w});
  }
  if (const auto* const color = std::get_if<Color>(&value)) {
    return pick("rgba", ToVector(*color));
  }
  return std::nullopt;
}

// Pushes a function of a module or type, if there is one with the name on top
// of the stack, which stays there.
bool PushFunction(lua_State* lua, std::string_view module) {
  lua_rawgetp(lua, LUA_REGISTRYINDEX, &kModules);
  lua_pushlstring(lua, module.data(), module.size());
  if (lua_rawget(lua, -2) == LUA_TTABLE) {
    lua_pushvalue(lua, -3);
    if (lua_rawget(lua, -2) != LUA_TNIL) return true;
    lua_pop(lua, 1);
  }
  lua_pop(lua, 2);
  return false;
}

// Components have the functions and properties of their own type, and those of
// all components.
std::string_view BaseOf(const ScriptValue& value) {
  return std::holds_alternative<ComponentRef>(value) ? "Component"
                                                     : TypeNameOf(value);
}

Status NoField(const ScriptValue& value, std::string_view name) {
  return Status(StatusCode::kNotFound, std::format("a {} has no field \"{}\"",
                                                   TypeNameOf(value), name));
}

// value[name]
StatusOr<int> Index(lua_State* lua) {
  MO_ASSIGN_OR_RETURN(const ScriptValue value, ReadValue(lua, 1));
  const std::optional<std::string_view> name = ReadString(lua, 2);
  if (!name) return NoField(value, "?");
  if (name->size() == 1) {
    if (const std::optional<float> field = FieldOf(value, name->front())) {
      lua_pushnumber(lua, static_cast<double>(*field));
      return 1;
    }
  }
  const std::string_view type = TypeNameOf(value);
  const std::string_view base = BaseOf(value);
  if (PushFunction(lua, type) || PushFunction(lua, base)) return 1;
  const FunctionRegistry& functions = *StateOf(lua).functions;
  StatusOr<ScriptValue> result = ScriptValue();
  if (const ScriptPropertyInfo* const property =
          functions.FindProperty(type, true, *name)) {
    result = property->get(std::span(&value, 1));
  } else if (const ScriptFieldAccess* const fields =
                 functions.FindFieldAccess(base)) {
    result = fields->get(value, *name);
  } else {
    return NoField(value, *name);
  }
  MO_RETURN_IF_ERROR(result.status());
  MO_RETURN_IF_ERROR(PushValue(lua, *result));
  return 1;
}

// value[name] = new_value
StatusOr<int> SetIndex(lua_State* lua) {
  MO_ASSIGN_OR_RETURN(const ScriptValue value, ReadValue(lua, 1));
  const std::string_view type = TypeNameOf(value);
  const FunctionRegistry& functions = *StateOf(lua).functions;
  const ScriptFieldAccess* const fields =
      functions.FindFieldAccess(BaseOf(value));
  if (!fields) {
    return Status(StatusCode::kFailedPrecondition,
                  std::format("the fields of a {0} cannot be changed; create "
                              "another {0}",
                              type));
  }
  const std::optional<std::string_view> name = ReadString(lua, 2);
  if (!name) return NoField(value, "?");
  const std::string place = std::format("{}.{}", type, *name);
  StatusOr<ScriptValue> new_value = ReadValue(lua, 3);
  if (!new_value.ok()) return new_value.status().WithContext(place);
  const ScriptPropertyInfo* const property =
      functions.FindProperty(type, true, *name);
  if (!property) {
    MO_RETURN_IF_ERROR(fields->set(value, *name, *new_value));
    return 0;
  }
  if (!property->set) {
    return Status(StatusCode::kFailedPrecondition,
                  place + " cannot be changed");
  }
  const std::array<ScriptValue, 2> arguments = {value, *std::move(new_value)};
  MO_RETURN_IF_ERROR(property->set(arguments).status().WithContext(place));
  return 0;
}

// Module[name] for names that are not in the table. The name of the module is
// an upvalue.
StatusOr<int> IndexModule(lua_State* lua) {
  const std::string_view module =
      ReadString(lua, lua_upvalueindex(1)).value_or("");
  const std::string_view name = ReadString(lua, 2).value_or("?");
  const ScriptPropertyInfo* const property =
      StateOf(lua).functions->FindProperty(module, false, name);
  if (!property) {
    return Status(StatusCode::kNotFound,
                  std::format("{} has no \"{}\"", module, name));
  }
  MO_ASSIGN_OR_RETURN(const ScriptValue value, property->get({}));
  MO_RETURN_IF_ERROR(PushValue(lua, value));
  return 1;
}

StatusOr<int> SetIndexOfModule(lua_State* lua) {
  const std::string_view module =
      ReadString(lua, lua_upvalueindex(1)).value_or("");
  const std::string_view name = ReadString(lua, 2).value_or("?");
  const std::string place = std::format("{}.{}", module, name);
  const ScriptPropertyInfo* const property =
      StateOf(lua).functions->FindProperty(module, false, name);
  if (!property || !property->set) {
    return Status(StatusCode::kFailedPrecondition,
                  place + " cannot be changed");
  }
  const StatusOr<ScriptValue> value = ReadValue(lua, 3);
  if (!value.ok()) return value.status().WithContext(place);
  MO_RETURN_IF_ERROR(
      property->set(std::span(&*value, 1)).status().WithContext(place));
  return 0;
}

// `Vec3(1, 2, 3)` calls `Vec3.new(1, 2, 3)`. Has no objects, so it can raise.
int CallNew(lua_State* lua) {
  lua_pushliteral(lua, "new");
  if (lua_rawget(lua, 1) != LUA_TFUNCTION) {
    return luaL_error(lua, "this type cannot be created like this");
  }
  lua_replace(lua, 1);
  lua_call(lua, lua_gettop(lua) - 1, 1);
  return 1;
}

// ---- Tables ----------------------------------------------------------------

StatusOr<ScriptValue> Read(lua_State* lua, int index, int depth);

StatusOr<ScriptValue> ReadTable(lua_State* lua, int index, int depth) {
  if (depth >= kMaxDepth || lua_checkstack(lua, kStackPerLevel) == 0) {
    return Status(StatusCode::kInvalidArgument,
                  "a table is nested too deeply, or contains itself");
  }
  const auto length = static_cast<int64_t>(lua_rawlen(lua, index));
  if (length > 0) {
    ScriptList list;
    for (int64_t i = 1; i <= length; ++i) {
      lua_rawgeti(lua, index, i);
      StatusOr<ScriptValue> element = Read(lua, lua_gettop(lua), depth + 1);
      lua_pop(lua, 1);
      if (!element.ok()) return element.status();
      list.push_back(*std::move(element));
    }
    // Whether there is anything else.
    int64_t count = 0;
    lua_pushnil(lua);
    while (lua_next(lua, index) != 0) {
      lua_pop(lua, 1);
      ++count;
    }
    if (count > length) {
      return Status(StatusCode::kInvalidArgument,
                    "a table must be either a list or have only names");
    }
    return ScriptValue(std::move(list));
  }
  ScriptTable table;
  lua_pushnil(lua);
  while (lua_next(lua, index) != 0) {
    const std::optional<std::string_view> name = ReadString(lua, -2);
    if (!name) {
      lua_pop(lua, 2);
      return Status(StatusCode::kInvalidArgument,
                    "a table must be either a list without gaps or have only "
                    "names");
    }
    StatusOr<ScriptValue> value = Read(lua, lua_gettop(lua), depth + 1);
    if (!value.ok()) {
      lua_pop(lua, 2);
      return value.status();
    }
    table.fields.push_back(
        {.name = std::string(*name), .value = *std::move(value)});
    lua_pop(lua, 1);
  }
  std::ranges::sort(table.fields, {}, &ScriptField::name);
  return ScriptValue(std::move(table));
}

// Keeps what is at `index` until the result is gone.
std::shared_ptr<const int> MakeReference(lua_State* lua, int index) {
  lua_pushvalue(lua, index);
  const int reference = luaL_ref(lua, LUA_REGISTRYINDEX);
  const std::weak_ptr<VmState*> alive = StateOf(lua).alive;
  return std::shared_ptr<const int>(
      new int(reference), [alive](const int* released) {
        if (const std::shared_ptr<VmState*> state = alive.lock()) {
          luaL_unref((*state)->lua, LUA_REGISTRYINDEX, *released);
        }
        delete released;
      });
}

// `index` is not relative to the top.
StatusOr<ScriptValue> Read(lua_State* lua, int index, int depth) {
  switch (lua_type(lua, index)) {
    case LUA_TNONE:
    case LUA_TNIL:
      return ScriptValue();
    case LUA_TBOOLEAN:
      return ScriptValue(lua_toboolean(lua, index) != 0);
    case LUA_TNUMBER:
      if (lua_isinteger(lua, index) != 0) {
        return ScriptValue(int64_t{lua_tointegerx(lua, index, nullptr)});
      }
      return ScriptValue(double{lua_tonumberx(lua, index, nullptr)});
    case LUA_TSTRING:
      return ScriptValue(std::string(ReadString(lua, index).value_or("")));
    case LUA_TTABLE:
      if (lua_getmetatable(lua, index) != 0) {
        lua_pop(lua, 1);
        return ScriptValue(ScriptObject(MakeReference(lua, index)));
      }
      return ReadTable(lua, index, depth);
    case LUA_TFUNCTION:
      return ScriptValue(ScriptFunction(MakeReference(lua, index)));
    case LUA_TUSERDATA:
      if (std::optional<ScriptValue> value = ReadUserdata(lua, index)) {
        return *std::move(value);
      }
      break;
    default:
      break;
  }
  return Status(StatusCode::kInvalidArgument,
                std::format("a {} cannot be used here",
                            lua_typename(lua, lua_type(lua, index))));
}

Status Push(lua_State* lua, const ScriptValue& value, int depth) {
  if (depth >= kMaxDepth || lua_checkstack(lua, kStackPerLevel) == 0) {
    return Status(StatusCode::kInvalidArgument, "a value is nested too deeply");
  }
  if (value.is_nil()) {
    lua_pushnil(lua);
  } else if (const auto* const boolean = std::get_if<bool>(&value)) {
    lua_pushboolean(lua, *boolean ? 1 : 0);
  } else if (const auto* const integer = std::get_if<int64_t>(&value)) {
    lua_pushinteger(lua, *integer);
  } else if (const auto* const number = std::get_if<double>(&value)) {
    lua_pushnumber(lua, *number);
  } else if (const auto* const text = std::get_if<std::string>(&value)) {
    lua_pushlstring(lua, text->data(), text->size());
  } else if (const auto* const v2 = std::get_if<Vec2>(&value)) {
    PushBox(lua, *v2);
  } else if (const auto* const v3 = std::get_if<Vec3>(&value)) {
    PushBox(lua, *v3);
  } else if (const auto* const v4 = std::get_if<Vec4>(&value)) {
    PushBox(lua, *v4);
  } else if (const auto* const quat = std::get_if<Quat>(&value)) {
    PushBox(lua, *quat);
  } else if (const auto* const color = std::get_if<Color>(&value)) {
    PushBox(lua, *color);
  } else if (const auto* const entity = std::get_if<Entity>(&value)) {
    PushEntity(lua, *entity);
  } else if (const auto* const component = std::get_if<ComponentRef>(&value)) {
    PushBox(lua, *component);
  } else if (const auto* const function = std::get_if<ScriptFunction>(&value)) {
    lua_rawgeti(lua, LUA_REGISTRYINDEX, *function->reference());
  } else if (const auto* const object = std::get_if<ScriptObject>(&value)) {
    lua_rawgeti(lua, LUA_REGISTRYINDEX, *object->reference());
  } else if (const auto* const list = std::get_if<ScriptList>(&value)) {
    lua_createtable(lua, static_cast<int>(list->size()), 0);
    int64_t i = 0;
    for (const ScriptValue& element : *list) {
      if (Status status = Push(lua, element, depth + 1); !status.ok()) {
        lua_pop(lua, 1);
        return status;
      }
      lua_rawseti(lua, -2, ++i);
    }
  } else if (const auto* const table = std::get_if<ScriptTable>(&value)) {
    lua_createtable(lua, 0, static_cast<int>(table->fields.size()));
    for (const auto& [name, field] : table->fields) {
      lua_pushlstring(lua, name.data(), name.size());
      if (Status status = Push(lua, field, depth + 1); !status.ok()) {
        lua_pop(lua, 2);
        return status;
      }
      lua_rawset(lua, -3);
    }
  }
  return OkStatus();
}

}  // namespace

int RaiseMessage(lua_State* lua) {
  luaL_where(lua, 1);
  lua_insert(lua, -2);
  lua_concat(lua, 2);
  return lua_error(lua);
}

StatusOr<ScriptValue> ReadValue(lua_State* lua, int index) {
  return Read(lua, lua_absindex(lua, index), 0);
}

Status PushValue(lua_State* lua, const ScriptValue& value) {
  return Push(lua, value, 0);
}

std::optional<std::string_view> ReadString(lua_State* lua, int index) {
  // lua_tolstring would turn a number into text, in place.
  if (lua_type(lua, index) != LUA_TSTRING) return std::nullopt;
  size_t size = 0;
  const char* const text = lua_tolstring(lua, index, &size);
  return std::string_view(text, size);
}

void OpenBoxes(lua_State* lua) {
  constexpr auto kMetamethods = std::to_array<luaL_Reg>({
      {"__add", &CallSafely<Arithmetic<Operator::kAdd>>},
      {"__sub", &CallSafely<Arithmetic<Operator::kSubtract>>},
      {"__mul", &CallSafely<Arithmetic<Operator::kMultiply>>},
      {"__div", &CallSafely<Arithmetic<Operator::kDivide>>},
      {"__unm", &CallSafely<Negate>},
      {"__eq", &CallSafely<AreEqual>},
      {"__tostring", &CallSafely<ToText>},
      {"__index", &CallSafely<Index>},
      {"__newindex", &CallSafely<SetIndex>},
      {nullptr, nullptr},
  });
  for (size_t i = 0; i < kBoxKindCount; ++i) {
    lua_newtable(lua);
    luaL_setfuncs(lua, kMetamethods.data(), 0);
    // What getmetatable returns, so that scripts cannot change it.
    lua_pushstring(lua, kBoxNames[i]);
    lua_setfield(lua, -2, "__metatable");
    const void* const metatable = lua_topointer(lua, -1);
    StateOf(lua).metatables[i] = metatable;
    lua_rawsetp(lua, LUA_REGISTRYINDEX, metatable);
  }

  lua_newtable(lua);
  lua_rawsetp(lua, LUA_REGISTRYINDEX, &kModules);

  // Does not keep its values alive.
  lua_newtable(lua);
  lua_newtable(lua);
  lua_pushliteral(lua, "v");
  lua_setfield(lua, -2, "__mode");
  lua_setmetatable(lua, -2);
  lua_rawsetp(lua, LUA_REGISTRYINDEX, &kEntities);
}

void PushModule(lua_State* lua, std::string_view name) {
  lua_rawgetp(lua, LUA_REGISTRYINDEX, &kModules);
  lua_pushlstring(lua, name.data(), name.size());
  if (lua_rawget(lua, -2) == LUA_TNIL) {
    lua_pop(lua, 1);
    lua_newtable(lua);
    lua_newtable(lua);  // Its metatable.
    lua_pushcfunction(lua, &CallNew);
    lua_setfield(lua, -2, "__call");
    lua_pushlstring(lua, name.data(), name.size());
    lua_pushcclosure(lua, &CallSafely<IndexModule>, 1);
    lua_setfield(lua, -2, "__index");
    lua_pushlstring(lua, name.data(), name.size());
    lua_pushcclosure(lua, &CallSafely<SetIndexOfModule>, 1);
    lua_setfield(lua, -2, "__newindex");
    lua_pushliteral(lua, "protected");
    lua_setfield(lua, -2, "__metatable");
    lua_setmetatable(lua, -2);

    lua_pushlstring(lua, name.data(), name.size());
    lua_pushvalue(lua, -2);
    lua_rawset(lua, -4);
    lua_pushglobaltable(lua);
    lua_pushlstring(lua, name.data(), name.size());
    lua_pushvalue(lua, -3);
    lua_rawset(lua, -3);
    lua_pop(lua, 1);
  }
  lua_remove(lua, -2);
}

}  // namespace moengine
