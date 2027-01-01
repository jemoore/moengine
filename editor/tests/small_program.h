// The smallest program for Windows, and how to look into it.

#ifndef MOENGINE_EDITOR_TESTS_SMALL_PROGRAM_H_
#define MOENGINE_EDITOR_TESTS_SMALL_PROGRAM_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace moengine {

inline constexpr size_t kPe = 0x80;
inline constexpr size_t kOptional = kPe + 24;
inline constexpr size_t kDirectories = kOptional + 112;
inline constexpr size_t kSections = kOptional + 240;
inline constexpr size_t kProgramSize = 0x400;

inline void Put(std::string& data, size_t offset, uint32_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    data[offset + static_cast<size_t>(i)] =
        static_cast<char>(static_cast<uint8_t>(value >> (8 * i)));
  }
}

inline uint32_t Get(std::string_view data, size_t offset, int bytes) {
  uint32_t value = 0;
  for (int i = 0; i < bytes; ++i) {
    value |=
        uint32_t{static_cast<uint8_t>(data.at(offset + static_cast<size_t>(i)))}
        << (8 * i);
  }
  return value;
}

// A program for Windows with one section, and a signature at the end.
inline std::string SmallProgram() {
  std::string data(kProgramSize, '\0');
  Put(data, 0, 0x5A4D, 2);
  Put(data, 0x3C, kPe, 4);
  Put(data, kPe, 0x4550, 4);
  Put(data, kPe + 4, 0x8664, 2);
  Put(data, kPe + 6, 1, 2);
  Put(data, kPe + 20, 240, 2);
  Put(data, kOptional, 0x20B, 2);
  Put(data, kOptional + 32, 0x1000, 4);
  Put(data, kOptional + 36, 0x200, 4);
  Put(data, kOptional + 56, 0x2000, 4);
  Put(data, kOptional + 60, 0x200, 4);
  Put(data, kOptional + 108, 16, 4);
  Put(data, kDirectories + 32, kProgramSize, 4);
  Put(data, kDirectories + 36, 8, 4);
  data.replace(kSections, 5, ".text");
  Put(data, kSections + 8, 0x10, 4);
  Put(data, kSections + 12, 0x1000, 4);
  Put(data, kSections + 16, 0x200, 4);
  Put(data, kSections + 20, 0x200, 4);
  return data + "SIGNATUR";
}

}  // namespace moengine

#endif  // MOENGINE_EDITOR_TESTS_SMALL_PROGRAM_H_
