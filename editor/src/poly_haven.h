// Downloads environments from https://polyhaven.com, whose files are free for
// any use (CC0).

#ifndef MOENGINE_EDITOR_SRC_POLY_HAVEN_H_
#define MOENGINE_EDITOR_SRC_POLY_HAVEN_H_

#include <string>
#include <string_view>

#include "moengine/core/status.h"
#include "moengine/editor/http.h"

namespace moengine {

struct DownloadedEnvironment {
  std::string content;  // Of a .hdr file.
  std::string notice;   // Where it is from, and its license.
};

// `name` is as in the address of its page, such as "kloofendal_43d_clear", and
// `resolution` such as "2k". Checks that the file arrived as published.
StatusOr<DownloadedEnvironment> DownloadFromPolyHaven(
    const HttpGet& get, const std::string& name, const std::string& resolution);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_POLY_HAVEN_H_
