// What the headers of a download say.

#ifndef MOENGINE_EDITOR_SRC_HTTP_STATUS_H_
#define MOENGINE_EDITOR_SRC_HTTP_STATUS_H_

#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

// OK only for 200. `headers` are all that arrived, also those of a proxy that
// answered before the server.
Status StatusFromHttpHeaders(std::string_view headers);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_HTTP_STATUS_H_
