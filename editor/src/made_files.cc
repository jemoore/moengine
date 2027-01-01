#include "moengine/editor/made_files.h"

#include <array>

#include "moengine/assets/material.h"
#include "moengine/editor/shape.h"
#include "moengine/editor/sound.h"

namespace moengine {
namespace {

template <typename T>
const StructInfo* TypeOf(const TypeRegistry& types) {
  return types.Find<T>();
}

constexpr std::array kKinds = {
    MadeFileKind{.noun = "material",
                 .directory = "materials/",
                 .ending = ".material.json",
                 .create = "material.create",
                 .set = "material.set",
                 .type = &TypeOf<Material>},
    MadeFileKind{.noun = "mesh",
                 .directory = "meshes/",
                 .ending = ".mesh.json",
                 .create = "mesh.create",
                 .set = "mesh.set",
                 .type = &TypeOf<Shape>},
    MadeFileKind{.noun = "sound",
                 .directory = "audio/",
                 .ending = ".sound.json",
                 .create = "sound.create",
                 .set = "sound.set",
                 .type = &TypeOf<Sound>},
};

}  // namespace

std::span<const MadeFileKind> MadeFileKinds() { return kKinds; }

const MadeFileKind* FindMadeFileKind(std::string_view path) {
  for (const MadeFileKind& kind : kKinds) {
    if (path.ends_with(kind.ending)) return &kind;
  }
  return nullptr;
}

}  // namespace moengine
