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
  CheckNameIsFree(info.module, info.name);
  std::string name = info.FullName();
  functions_.emplace(std::move(name), std::move(info));
}

// Scripts reach everything as a field, so the names must differ.
void FunctionRegistry::CheckNameIsFree(const std::string& module,
                                       const std::string& name) const {
  for (const char* const separator : {".", ":"}) {
    std::string full = module;
    full += separator;
    full += name;
    MO_CHECK(!functions_.contains(full) && !constants_.contains(full) &&
                 !properties_.contains(full),
             "the name is taken");
  }
}

void FunctionRegistry::AddPropertyImpl(std::string_view name,
                                       std::string_view doc, Implementation get,
                                       Implementation set,
                                       ScriptParameter type) {
  const ScriptFunctionInfo parts = Describe(name, doc);
  CheckNameIsFree(parts.module, parts.name);
  std::vector<ScriptParameter> parameters;
  if (parts.is_method) {
    parameters.push_back({.name = "self", .type = parts.module});
  }
  ScriptPropertyInfo info{.module = parts.module,
                          .name = parts.name,
                          .is_method = parts.is_method,
                          .doc = parts.doc,
                          .type = type.type,
                          .can_be_nil = type.optional};
  info.get = [parameters,
              get = std::move(get)](std::span<const ScriptValue> arguments) {
    return get(parameters, arguments);
  };
  if (set) {
    type.name = "value";
    parameters.push_back(std::move(type));
    info.set = [parameters,
                set = std::move(set)](std::span<const ScriptValue> arguments) {
      return set(parameters, arguments);
    };
  }
  properties_.emplace(name, std::move(info));
}

void FunctionRegistry::SetFieldAccess(std::string_view type,
                                      ScriptFieldAccess access) {
  MO_CHECK(access.get && access.set, "both functions are required");
  field_access_.insert_or_assign(std::string(type), std::move(access));
}

const ScriptPropertyInfo* FunctionRegistry::FindProperty(
    std::string_view module, bool is_method, std::string_view name) const {
  std::string full(module);
  full += is_method ? ':' : '.';
  full += name;
  const auto it = properties_.find(full);
  return it == properties_.end() ? nullptr : &it->second;
}

const ScriptFieldAccess* FunctionRegistry::FindFieldAccess(
    std::string_view type) const {
  const auto it = field_access_.find(type);
  return it == field_access_.end() ? nullptr : &it->second;
}

void FunctionRegistry::InsertConstant(std::string_view name,
                                      std::string_view doc, ScriptValue value) {
  const ScriptFunctionInfo parts = Describe(name, doc);
  CheckNameIsFree(parts.module, parts.name);
  constants_.emplace(name, ScriptConstantInfo{.module = parts.module,
                                              .name = parts.name,
                                              .doc = parts.doc,
                                              .value = std::move(value)});
}

}  // namespace moengine
