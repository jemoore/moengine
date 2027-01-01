// The icon of a game, in the formats of the platforms.

#ifndef MOENGINE_EDITOR_SRC_ICONS_H_
#define MOENGINE_EDITOR_SRC_ICONS_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/editor/image.h"

namespace moengine {

struct IconImage {
  uint32_t size = 0;  // Width and height.
  std::string png;
};

// `png` is a file. Fails unless it is a square image with at least 256 pixels
// per side, which is what Windows shows at most.
StatusOr<DecodedImage> DecodeIcon(std::string_view png);

// The picture in all sizes that the platforms use, except for larger ones than
// itself. Largest first.
StatusOr<std::vector<IconImage>> MakeIcon(const DecodedImage& image);

// A cooked texture for GamePackageWriter::AddIcon.
std::string EncodeWindowIcon(const DecodedImage& image);

// A file for macOS.
std::string EncodeIcns(const std::vector<IconImage>& images);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_ICONS_H_
