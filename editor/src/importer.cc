#include "moengine/editor/importer.h"

#include <format>

namespace moengine {

AssetId ImportedAssetId(const AssetId& source, std::string_view key) {
  if (key.empty()) return source;
  return AssetId::Derive(source, AssetId(Uuid(HashContent(key).bytes)));
}

StatusOr<std::string> ResolveRelativePath(std::string_view from,
                                          std::string_view relative_path) {
  if (relative_path.starts_with('/')) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" is not a relative path", relative_path));
  }
  std::vector<std::string_view> names;
  const auto append = [&](std::string_view path) {
    while (!path.empty()) {
      const size_t slash = path.find('/');
      const std::string_view name = path.substr(0, slash);
      path.remove_prefix(slash == std::string_view::npos ? path.size()
                                                         : slash + 1);
      if (name == "..") {
        if (names.empty()) return false;
        names.pop_back();
      } else {
        names.push_back(name);
      }
    }
    return true;
  };
  const size_t slash = from.rfind('/');
  append(slash == std::string_view::npos ? "" : from.substr(0, slash));
  if (!append(relative_path)) {
    return Status(StatusCode::kPermissionDenied,
                  std::format("\"{}\" is outside the project", relative_path));
  }
  std::string joined;
  for (const std::string_view name : names) {
    if (!joined.empty()) joined += '/';
    joined += name;
  }
  return NormalizeVirtualPath(joined);
}

StatusOr<std::string> ImportContext::ReadDependency(
    std::string_view relative_path) {
  MO_ASSIGN_OR_RETURN(const std::string path,
                      ResolveRelativePath(path_, relative_path));
  StatusOr<std::string> content = files_.ReadFile(path);
  dependencies_[path] =
      content.ok() ? std::optional(HashContent(*content)) : std::nullopt;
  return content;
}

}  // namespace moengine
