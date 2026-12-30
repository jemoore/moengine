// Downloads files, for the few commands that need the network.

#ifndef MOENGINE_EDITOR_HTTP_H_
#define MOENGINE_EDITOR_HTTP_H_

#include <cstddef>
#include <functional>
#include <string>

#include "moengine/core/status.h"

namespace moengine {

// Returns what is at `url`. Fails if that has more than `max_bytes`, and with
// kNotFound if there is nothing.
using HttpGet = std::function<StatusOr<std::string>(const std::string& url,
                                                    size_t max_bytes)>;

// Uses the program curl, which comes with Windows, macOS and most Linux
// systems. Only for https, and does not follow redirections, so that nothing
// but the host in `url` is contacted, apart from a proxy that the user has
// configured. Stops after 40 seconds.
StatusOr<std::string> HttpsGet(const std::string& url, size_t max_bytes);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_HTTP_H_
