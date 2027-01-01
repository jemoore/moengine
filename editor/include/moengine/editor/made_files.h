// Assets that are made in the editor: JSON files with the fields of a
// structure.

#ifndef MOENGINE_EDITOR_MADE_FILES_H_
#define MOENGINE_EDITOR_MADE_FILES_H_

#include <span>
#include <string_view>

#include "moengine/reflect/type_info.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

struct MadeFileKind {
  std::string_view noun;       // Such as "material".
  std::string_view directory;  // Where they belong, such as "materials/".
  std::string_view ending;     // Such as ".material.json".
  // The commands that create and change such a file.
  std::string_view create;
  std::string_view set;
  // In the registry of the commands.
  const StructInfo* (*type)(const TypeRegistry& types);
};

std::span<const MadeFileKind> MadeFileKinds();

// Null if files with this path are not made in the editor.
const MadeFileKind* FindMadeFileKind(std::string_view path);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_MADE_FILES_H_
