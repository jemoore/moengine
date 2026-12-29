#include "moengine/script/function_registry.h"

#include <format>
#include <utility>

#include "moengine/core/check.h"

namespace moengine {
namespace internal {

Status WrongArgument(const ScriptParameter& parameter, size_t index,
                     const ScriptValue& value) {
  const std::string_view article =
      parameter.type == "integer" || parameter.type == "Entity" ? "an" : "a";
  return Status(
      StatusCode::kInvalidArgument,
      std::format("argument {} ({}) must be {} {}, not {}", index + 1,
                  parameter.name, article, parameter.type, TypeNameOf(value)));
}

}  // namespace internal

ScriptFunctionInfo FunctionRegistry::Describe(std::string_view name,
                                              std::string_view doc) {
  const size_t separator = name.find_first_of(".:");
  MO_CHECK(separator != std::string_view::npos && separator > 0 &&
               separator + 1 < name.size(),
           "a name needs a module");
  return {.module = std::string(name.substr(0, separator)),
          .name = std::string(name.substr(separator + 1)),
          .is_method = name[separator] == ':',
          .doc = std::string(doc)};
}

void FunctionRegistry::Insert(
    ScriptFunctionInfo info, std::initializer_list<std::string_view> parameters,
    Implementation implementation) {
  MO_CHECK(parameters.size() == info.parameters.size(),
           "every parameter needs a name");
  MO_CHECK(!info.is_method || !info.parameters.empty(),
           "a method needs a parameter for its value");
  bool was_optional = false;
  size_t i = 0;
  for (const std::string_view name : parameters) {
    ScriptParameter& parameter = info.parameters[i++];
    parameter.name = name;
    MO_CHECK(parameter.optional || !was_optional,
             "optional parameters must come last");
    was_optional = parameter.optional;
  }
  info.call = [described = info.parameters,
               implementation = std::move(implementation)](
                  std::span<const ScriptValue> arguments) {
    MO_CHECK(arguments.size() == described.size(),
             "there must be a value for each parameter");
    return implementation(described, arguments);
  };
  std::string name = info.FullName();
  // Both are called in the same way, so they share their names.
  const std::string other =
      info.module + (info.is_method ? "." : ":") + info.name;
  MO_CHECK(!functions_.contains(other) && !constants_.contains(name),
           "the name is taken");
  const bool added =
      functions_.emplace(std::move(name), std::move(info)).second;
  MO_CHECK(added, "the name is taken");
}

void FunctionRegistry::InsertConstant(std::string_view name,
                                      std::string_view doc, ScriptValue value) {
  const ScriptFunctionInfo parts = Describe(name, doc);
  MO_CHECK(!functions_.contains(name), "the name is taken");
  const bool added =
      constants_
          .emplace(name, ScriptConstantInfo{.module = parts.module,
                                            .name = parts.name,
                                            .doc = parts.doc,
                                            .value = std::move(value)})
          .second;
  MO_CHECK(added, "the name is taken");
}

}  // namespace moengine
