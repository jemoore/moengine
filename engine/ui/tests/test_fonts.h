// Fonts for tests.

#ifndef MOENGINE_UI_TESTS_TEST_FONTS_H_
#define MOENGINE_UI_TESTS_TEST_FONTS_H_

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "font.h"
#include "moengine/core/file_system.h"

namespace moengine {

// Such as "Regular" or "Bold".
inline std::string ReadRoboto(const std::string& style) {
  const auto files = FileSystem::Open(MOENGINE_FONTS_DIRECTORY);
  EXPECT_EQ(files.status(), OkStatus());
  return files->ReadFile("Roboto-" + style + ".ttf").value();
}

// The letters "AIVo" of Roboto as an OpenType font, whose shapes are stored in
// another way.
inline std::string ReadOpenTypeFont() {
  const auto files = FileSystem::Open(MOENGINE_TEST_FONTS_DIRECTORY);
  EXPECT_EQ(files.status(), OkStatus());
  return files->ReadFile("small.otf").value();
}

inline std::unique_ptr<const Font> OpenRoboto(const std::string& style) {
  StatusOr<std::unique_ptr<const Font>> font = Font::Open(ReadRoboto(style));
  EXPECT_EQ(font.status(), OkStatus());
  return *std::move(font);
}

}  // namespace moengine

#endif  // MOENGINE_UI_TESTS_TEST_FONTS_H_
