// Converts the fields of components to and from the values of scripts.

#ifndef MOENGINE_SCRIPT_SRC_COMPONENT_FIELDS_H_
#define MOENGINE_SCRIPT_SRC_COMPONENT_FIELDS_H_

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/type_info.h"
#include "moengine/script/scene_functions.h"
#include "moengine/script/script_value.h"

namespace moengine {

// Assets become their path, entities a handle or nil, and enums their name.
// `value` must point to the C++ type that `type` describes.
ScriptValue ReadField(const TypeInfo& type, const void* value,
                      const Scene& scene);

// The JSON for SetFields. Only checks what gets lost in JSON, or could not be
// explained there in terms of a script; SetFields does the rest.
StatusOr<Json> FieldToJson(const TypeInfo& type, const ScriptValue& value,
                           const ScriptContext& context);

// The same for some fields of a struct.
StatusOr<Json> FieldsToJson(const StructInfo& info, const ScriptTable& values,
                            const ScriptContext& context);

// Fails with a suggestion if there is no such field.
StatusOr<const FieldInfo*> FindField(const StructInfo& info,
                                     std::string_view name);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SRC_COMPONENT_FIELDS_H_
