// Writes image files for tests.

#ifndef MOENGINE_EDITOR_TESTS_IMAGE_FILES_H_
#define MOENGINE_EDITOR_TESTS_IMAGE_FILES_H_

#include <string>

namespace moengine {

// `pixels` has `channels` bytes per pixel.
std::string MakePng(int width, int height, int channels,
                    const std::string& pixels);
std::string MakeJpeg(int width, int height, int channels,
                     const std::string& pixels);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_TESTS_IMAGE_FILES_H_
