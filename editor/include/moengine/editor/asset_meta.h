// The ".meta" file beside each source file of a project.

#ifndef MOENGINE_EDITOR_ASSET_META_H_
#define MOENGINE_EDITOR_ASSET_META_H_

#include <string>
#include <string_view>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"

namespace moengine {

struct AssetMeta {
  // Stays the same when the source file is changed, moved or renamed.
  AssetId id;
  // An object. What it may contain is up to the importer.
  Json settings = Json::object();
};

StatusOr<AssetMeta> ParseAssetMeta(std::string_view text);
StatusOr<std::string> WriteAssetMeta(const AssetMeta& meta);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ASSET_META_H_
