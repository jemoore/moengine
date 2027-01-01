// Checks font files.

#ifndef MOENGINE_UI_FONT_FILE_H_
#define MOENGINE_UI_FONT_FILE_H_

#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

// Fails unless this is an undamaged TrueType or OpenType font that can be
// drawn.
Status CheckFontFile(std::string_view file);

}  // namespace moengine

#endif  // MOENGINE_UI_FONT_FILE_H_
