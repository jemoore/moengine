// Describes the functions that scripts can call. The bindings, the reference
// and the check that everything is tested all use these descriptions.

#ifndef MOENGINE_SCRIPT_FUNCTION_REGISTRY_H_
#define MOENGINE_SCRIPT_FUNCTION_REGISTRY_H_

#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/script/script_value.h"

namespace moengine {

// ---- Conversions -----------------------------------------------------------
// ScriptType<T> has the name of T in scripts, and converts both ways. From
// returns nothing if the value has another type.

template <typename T>
struct ScriptType;

// Types that a ScriptValue holds directly.
template <typename T>
struct DirectScriptType {
  static std::optional<T> From(const ScriptValue& value) {
    const T* const held = std::get_if<T>(&value);
    return held ? std::optional<T>(*held) : std::nullopt;
  }
  static ScriptValue To(T value) { return ScriptValue(std::move(value)); }
};

template <>
struct ScriptType<bool> : DirectScriptType<bool> {
  static std::string Name() { return "boolean"; }
};
template <>
struct ScriptType<std::string> : DirectScriptType<std::string> {
  static std::string Name() { return "string"; }
};
template <>
struct ScriptType<Vec2> : DirectScriptType<Vec2> {
  static std::string Name() { return "Vec2"; }
};
template <>
struct ScriptType<Vec3> : DirectScriptType<Vec3> {
  static std::string Name() { return "Vec3"; }
};
template <>
struct ScriptType<Vec4> : DirectScriptType<Vec4> {
  static std::string Name() { return "Vec4"; }
};
template <>
struct ScriptType<Quat> : DirectScriptType<Quat> {
  static std::string Name() { return "Quat"; }
};
template <>
struct ScriptType<Color> : DirectScriptType<Color> {
  static std::string Name() { return "Color"; }
};
template <>
struct ScriptType<Entity> : DirectScriptType<Entity> {
  static std::string Name() { return "Entity"; }
};
template <>
struct ScriptType<ScriptFunction> : DirectScriptType<ScriptFunction> {
  static std::string Name() { return "function"; }
};

template <>
struct ScriptType<ScriptTable> {
  static std::string Name() { return "table"; }
  static std::optional<ScriptTable> From(const ScriptValue& value) {
    const auto* const table = std::get_if<ScriptTable>(&value);
    return table ? std::optional(*table) : std::nullopt;
  }
  static ScriptValue To(ScriptTable value) {
    return ScriptValue(std::move(value));
  }
};

// Anything, including nil.
template <>
struct ScriptType<ScriptValue> {
  static std::string Name() { return "any"; }
  static std::optional<ScriptValue> From(const ScriptValue& value) {
    return value;
  }
  static ScriptValue To(ScriptValue value) { return value; }
};

template <std::floating_point T>
struct ScriptType<T> {
  static std::string Name() { return "number"; }
  static std::optional<T> From(const ScriptValue& value) {
    if (const auto* const number = std::get_if<double>(&value)) {
      return static_cast<T>(*number);
    }
    if (const auto* const number = std::get_if<int64_t>(&value)) {
      return static_cast<T>(*number);
    }
    return std::nullopt;
  }
  static ScriptValue To(T value) {
    return ScriptValue(static_cast<double>(value));
  }
};

template <std::integral T>
  requires(!std::same_as<T, bool>)
struct ScriptType<T> {
  static std::string Name() { return "integer"; }
  static std::optional<T> From(const ScriptValue& value) {
    if (const auto* const number = std::get_if<int64_t>(&value)) {
      if (!std::in_range<T>(*number)) return std::nullopt;
      return static_cast<T>(*number);
    }
    const auto* const number = std::get_if<double>(&value);
    // 2^53: beyond it, not every integer is a double.
    if (!number || std::trunc(*number) != *number ||
        std::abs(*number) > 9007199254740992.0) {
      return std::nullopt;
    }
    return From(ScriptValue(static_cast<int64_t>(*number)));
  }
  static ScriptValue To(T value) {
    return ScriptValue(static_cast<int64_t>(value));
  }
};

template <typename T>
struct ScriptType<std::vector<T>> {
  static std::string Name() { return "list of " + ScriptType<T>::Name(); }
  static std::optional<std::vector<T>> From(const ScriptValue& value) {
    // An empty table can be either.
    const auto* const table = std::get_if<ScriptTable>(&value);
    if (table && table->fields.empty()) return std::vector<T>();
    const auto* const list = std::get_if<ScriptList>(&value);
    if (!list) return std::nullopt;
    std::vector<T> result;
    result.reserve(list->size());
    for (const ScriptValue& element : *list) {
      std::optional<T> converted = ScriptType<T>::From(element);
      if (!converted) return std::nullopt;
      result.push_back(*std::move(converted));
    }
    return result;
  }
  static ScriptValue To(std::vector<T> values) {
    ScriptList list;
    list.reserve(values.size());
    for (T& value : values) {
      list.push_back(ScriptType<T>::To(std::move(value)));
    }
    return ScriptValue(std::move(list));
  }
};

// nil, or missing at the end, means nothing.
template <typename T>
struct ScriptType<std::optional<T>> {
  static std::string Name() { return ScriptType<T>::Name(); }
  static std::optional<std::optional<T>> From(const ScriptValue& value) {
    if (value.is_nil()) return std::optional<std::optional<T>>(std::in_place);
    std::optional<T> converted = ScriptType<T>::From(value);
    if (!converted) return std::nullopt;
    return std::optional<std::optional<T>>(std::move(converted));
  }
  static ScriptValue To(std::optional<T> value) {
    return value ? ScriptType<T>::To(*std::move(value)) : ScriptValue();
  }
};

// ---- Functions -------------------------------------------------------------

struct ScriptParameter {
  std::string name;
  std::string type;
  bool optional = false;
};

struct ScriptFunctionInfo {
  std::string module;  // Such as "Physics".
  std::string name;    // Such as "raycast".
  // Whether it is called as `value:name()`. The first parameter is then the
  // value.
  bool is_method = false;
  std::string doc;
  std::vector<ScriptParameter> parameters;
  std::string returns;  // A type, or empty.
  bool can_return_nil = false;

  // Takes one value for each parameter, which can be nil.
  std::function<StatusOr<ScriptValue>(std::span<const ScriptValue>)> call;

  // "Physics.raycast" or "Entity:destroy".
  std::string FullName() const {
    return module + (is_method ? ":" : ".") + name;
  }
};

struct ScriptConstantInfo {
  std::string module;
  std::string name;
  std::string doc;
  ScriptValue value;
};

inline constexpr size_t kMaxScriptParameters = 8;

namespace internal {

template <typename T>
struct ResultOf {
  using Type = T;
};
template <typename T>
struct ResultOf<StatusOr<T>> {
  using Type = T;
};
template <>
struct ResultOf<Status> {
  using Type = void;
};

template <typename T>
inline constexpr bool kIsOptional = false;
template <typename T>
inline constexpr bool kIsOptional<std::optional<T>> = true;
template <>
inline constexpr bool kIsOptional<ScriptValue> = true;

template <typename F>
struct Signature : Signature<decltype(&F::operator())> {};
template <typename C, typename R, typename... P>
struct Signature<R (C::*)(P...) const> {
  using Result = R;
  using Parameters = std::tuple<std::remove_cvref_t<P>...>;
};

// The value of an argument that was checked.
template <typename T>
const T& Converted(const std::optional<T>& argument) {
  MO_CHECK(argument.has_value(), "the argument has the wrong type");
  return *argument;
}

Status WrongArgument(const ScriptParameter& parameter, size_t index,
                     const ScriptValue& value);

}  // namespace internal

class FunctionRegistry {
 public:
  // Adds a function named "Module.name", or a method named "Type:name", whose
  // first parameter is the value it is called on.
  //
  // `function` can take and return any type with a ScriptType, and return a
  // Status or StatusOr. An error becomes an error of the script, at the line of
  // the call. Parameters at the end that are optional can be left out.
  // `parameters` are their names. The names must be new.
  template <typename Function>
  void Add(std::string_view name,
           std::initializer_list<std::string_view> parameters,
           std::string_view doc, Function function) {
    using Parameters = internal::Signature<Function>::Parameters;
    constexpr size_t kCount = std::tuple_size_v<Parameters>;
    static_assert(kCount <= kMaxScriptParameters);
    ScriptFunctionInfo info = Describe(name, doc);
    [&]<size_t... I>(std::index_sequence<I...>) {
      (info.parameters.push_back(
           {.type = ScriptType<std::tuple_element_t<I, Parameters>>::Name(),
            .optional =
                internal::kIsOptional<std::tuple_element_t<I, Parameters>>}),
       ...);
    }(std::make_index_sequence<kCount>());
    using Result = internal::ResultOf<
        typename internal::Signature<Function>::Result>::Type;
    if constexpr (!std::is_void_v<Result>) {
      info.returns = ScriptType<Result>::Name();
      info.can_return_nil = internal::kIsOptional<Result>;
    }
    // `described` is a copy, so that messages can name the parameters.
    Insert(std::move(info), parameters,
           [function = std::move(function)](
               const std::vector<ScriptParameter>& described,
               std::span<const ScriptValue> arguments) {
             return Invoke(function, described, arguments,
                           std::make_index_sequence<kCount>());
           });
  }

  // Adds a value named "Module.name".
  template <typename T>
  void AddConstant(std::string_view name, std::string_view doc, T value) {
    InsertConstant(name, doc, ScriptType<T>::To(std::move(value)));
  }

  // By full name.
  const std::map<std::string, ScriptFunctionInfo, std::less<>>& functions()
      const {
    return functions_;
  }
  const std::map<std::string, ScriptConstantInfo, std::less<>>& constants()
      const {
    return constants_;
  }

 private:
  using Implementation = std::function<StatusOr<ScriptValue>(
      const std::vector<ScriptParameter>&, std::span<const ScriptValue>)>;

  template <typename Function, size_t... I>
  static StatusOr<ScriptValue> Invoke(
      const Function& function,
      [[maybe_unused]] const std::vector<ScriptParameter>& described,
      [[maybe_unused]] std::span<const ScriptValue> arguments,
      std::index_sequence<I...> /*indices*/) {
    using Signature = internal::Signature<Function>;
    using Parameters = Signature::Parameters;
    using Result = Signature::Result;
    const std::tuple<std::optional<std::tuple_element_t<I, Parameters>>...>
        converted{ScriptType<std::tuple_element_t<I, Parameters>>::From(
            arguments[I])...};
    Status wrong;
    // Stops at the first one.
    static_cast<void>(
        ((std::get<I>(converted).has_value() ||
          (wrong = internal::WrongArgument(described[I], I, arguments[I]),
           false)) &&
         ...));
    if (!wrong.ok()) return wrong;
    if constexpr (std::is_void_v<Result>) {
      function(internal::Converted(std::get<I>(converted))...);
      return ScriptValue();
    } else if constexpr (std::same_as<Result, Status>) {
      const Status status =
          function(internal::Converted(std::get<I>(converted))...);
      if (!status.ok()) return status;
      return ScriptValue();
    } else {
      StatusOr<typename internal::ResultOf<Result>::Type> result =
          function(internal::Converted(std::get<I>(converted))...);
      if (!result.ok()) return result.status();
      return ScriptType<typename internal::ResultOf<Result>::Type>::To(
          *std::move(result));
    }
  }

  static ScriptFunctionInfo Describe(std::string_view name,
                                     std::string_view doc);
  void Insert(ScriptFunctionInfo info,
              std::initializer_list<std::string_view> parameters,
              Implementation implementation);
  void InsertConstant(std::string_view name, std::string_view doc,
                      ScriptValue value);

  std::map<std::string, ScriptFunctionInfo, std::less<>> functions_;
  std::map<std::string, ScriptConstantInfo, std::less<>> constants_;
};

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_FUNCTION_REGISTRY_H_
