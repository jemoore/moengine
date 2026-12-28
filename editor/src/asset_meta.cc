#include "moengine/editor/asset_meta.h"

#include <format>
#include <utility>

namespace moengine {
namespace {

constexpr std::string_view kFormat = "moengine.asset";
constexpr int kVersion = 1;

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

}  // namespace

StatusOr<AssetMeta> ParseAssetMeta(std::string_view text) {
  MO_ASSIGN_OR_RETURN(const Json json, ParseJson(text));
  if (!json.is_object() || !json.contains("format") ||
      json["format"] != Json(kFormat)) {
    return Invalid("not the import settings of an asset");
  }
  if (!json.contains("version") || !json["version"].is_number_integer() ||
      json["version"] < 1) {
    return Invalid("\"version\" must be a whole number from 1");
  }
  if (json["version"] > kVersion) {
    return Status(StatusCode::kFailedPrecondition, "saved by a newer engine");
  }
  AssetMeta meta;
  for (const auto& [key, value] : json.items()) {
    if (key == "id") {
      if (!value.is_string()) return Invalid("\"id\" must be a string");
      MO_ASSIGN_OR_RETURN(meta.id,
                          AssetId::Parse(value.get_ref<const std::string&>()));
    } else if (key == "settings") {
      if (!value.is_object()) return Invalid("\"settings\" must be an object");
      meta.settings = value;
    } else if (key != "format" && key != "version") {
      return Invalid(std::format("unknown key \"{}\"", key));
    }
  }
  if (meta.id.is_nil()) return Invalid("the asset needs an ID");
  return meta;
}

StatusOr<std::string> WriteAssetMeta(const AssetMeta& meta) {
  Json json = {
      {"format", kFormat}, {"version", kVersion}, {"id", meta.id.ToString()}};
  if (!meta.settings.empty()) json["settings"] = meta.settings;
  return WriteJson(json, JsonStyle::kPretty);
}

}  // namespace moengine
