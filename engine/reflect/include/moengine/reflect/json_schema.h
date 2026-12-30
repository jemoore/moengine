// Descriptions of structs for other programs, such as AI agents.

#ifndef MOENGINE_REFLECT_JSON_SCHEMA_H_
#define MOENGINE_REFLECT_JSON_SCHEMA_H_

#include "moengine/core/json.h"
#include "moengine/reflect/type_info.h"

namespace moengine {

// The JSON Schema (draft 2020-12) of the objects that ReadStruct accepts.
Json JsonSchema(const StructInfo& info);

}  // namespace moengine

#endif  // MOENGINE_REFLECT_JSON_SCHEMA_H_
