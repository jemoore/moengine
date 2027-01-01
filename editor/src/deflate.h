// The compression of ZIP and gzip files.

#ifndef MOENGINE_EDITOR_SRC_DEFLATE_H_
#define MOENGINE_EDITOR_SRC_DEFLATE_H_

#include <cstddef>
#include <string>
#include <string_view>

namespace moengine {

// stb counts bytes with an int, and needs some more than it gets.
inline constexpr size_t kMaxDeflateBytes = size_t{1} << 29;

// Returns a raw DEFLATE stream, or nothing if there is not enough memory.
// Implemented in image.cc, because PNG files need the same.
std::string Deflate(std::string_view data);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_DEFLATE_H_
