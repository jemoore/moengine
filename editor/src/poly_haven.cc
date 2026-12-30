#include "poly_haven.h"

#include <algorithm>
#include <cstddef>

#include "md5.h"
#include "moengine/core/json.h"

namespace moengine {
namespace {

// The API is documented at https://api.polyhaven.com.
constexpr std::string_view kFilesUrl = "https://api.polyhaven.com/files/";
constexpr std::string_view kDownloadUrl = "https://dl.polyhaven.org/";
constexpr size_t kMaxListBytes = size_t{8} << 20;
constexpr size_t kMaxFileBytes = size_t{512} << 20;

struct RemoteFile {
  std::string url;
  std::string md5;
  size_t size = 0;
};

Status Unexpected() {
  return Status(StatusCode::kDataLoss,
                "Poly Haven answered in an unknown form");
}

// The member of an object, or null.
const Json* Member(const Json* json, std::string_view name) {
  if (!json || !json->is_object()) return nullptr;
  const auto it = json->find(name);
  return it == json->end() ? nullptr : &*it;
}

// The answer is
//   { "hdri": { "2k": { "hdr": { "url": ..., "size": ..., "md5": ... } } } }
StatusOr<RemoteFile> FindFile(const Json& files, const std::string& name,
                              const std::string& resolution) {
  const Json* const sizes = Member(&files, "hdri");
  if (!sizes) {
    return Status(StatusCode::kInvalidArgument,
                  "\"" + name + "\" is not an environment");
  }
  const Json* const file = Member(Member(sizes, resolution), "hdr");
  if (!file) {
    return Status(StatusCode::kNotFound, "\"" + name +
                                             "\" does not exist with the "
                                             "resolution " +
                                             resolution);
  }
  const Json* const url = Member(file, "url");
  const Json* const md5 = Member(file, "md5");
  const Json* const size = Member(file, "size");
  if (!url || !url->is_string() || !md5 || !md5->is_string() || !size ||
      !size->is_number_unsigned()) {
    return Unexpected();
  }
  RemoteFile result{.url = url->get<std::string>(),
                    .md5 = md5->get<std::string>(),
                    .size = size->get<size_t>()};
  // Whatever the answer says, nothing else is ever contacted.
  if (!result.url.starts_with(kDownloadUrl)) return Unexpected();
  if (result.size > kMaxFileBytes) {
    return Status(StatusCode::kResourceExhausted, "the file is too large");
  }
  return result;
}

bool IsName(std::string_view name) {
  return !name.empty() && name.size() <= 100 &&
         std::ranges::all_of(name, [](char c) {
           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
         });
}

}  // namespace

StatusOr<DownloadedEnvironment> DownloadFromPolyHaven(
    const HttpGet& get, const std::string& name,
    const std::string& resolution) {
  if (!IsName(name)) {
    return Status(StatusCode::kInvalidArgument,
                  "the name is the last part of the address of its page, such "
                  "as \"kloofendal_43d_clear\"");
  }
  const StatusOr<std::string> list =
      get(std::string(kFilesUrl) + name, kMaxListBytes);
  if (!list.ok()) {
    if (list.status().code() != StatusCode::kNotFound) return list.status();
    return Status(StatusCode::kNotFound,
                  "Poly Haven has nothing with the name \"" + name + "\"");
  }
  const StatusOr<Json> files = ParseJson(*list);
  if (!files.ok()) return Unexpected();
  MO_ASSIGN_OR_RETURN(const RemoteFile file,
                      FindFile(*files, name, resolution));
  DownloadedEnvironment result;
  MO_ASSIGN_OR_RETURN(result.content, get(file.url, file.size));
  if (result.content.size() != file.size || Md5(result.content) != file.md5) {
    return Status(StatusCode::kDataLoss,
                  "the file was damaged on the way; try again");
  }
  result.notice = "https://polyhaven.com/a/" + name + "\nDownloaded from " +
                  file.url +
                  "\nLicense: CC0 1.0, "
                  "https://creativecommons.org/publicdomain/zero/1.0/\n"
                  "Powered by Poly Haven\n";
  return result;
}

}  // namespace moengine
