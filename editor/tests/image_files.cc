#include "image_files.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

namespace moengine {
namespace {

// The library requires this signature.
// NOLINTNEXTLINE(misc-const-correctness)
void Append(void* result, void* data, int size) {
  static_cast<std::string*>(result)->append(static_cast<const char*>(data),
                                            static_cast<size_t>(size));
}

}  // namespace

std::string MakePng(int width, int height, int channels,
                    const std::string& pixels) {
  std::string file;
  stbi_write_png_to_func(&Append, &file, width, height, channels, pixels.data(),
                         width * channels);
  return file;
}

std::string MakeJpeg(int width, int height, int channels,
                     const std::string& pixels) {
  std::string file;
  stbi_write_jpg_to_func(&Append, &file, width, height, channels, pixels.data(),
                         /*quality=*/95);
  return file;
}

}  // namespace moengine
