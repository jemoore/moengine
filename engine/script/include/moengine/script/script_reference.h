// Writes documentation for scripts.

#ifndef MOENGINE_SCRIPT_SCRIPT_REFERENCE_H_
#define MOENGINE_SCRIPT_SCRIPT_REFERENCE_H_

#include <string>

#include "moengine/reflect/type_registry.h"
#include "moengine/script/function_registry.h"

namespace moengine {

// Returns Markdown that lists everything scripts can use: functions,
// properties, constants, callbacks, and components with their fields.
std::string WriteScriptReference(const FunctionRegistry& functions,
                                 const TypeRegistry& types);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCRIPT_REFERENCE_H_
