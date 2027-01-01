// The checksum of PNG, ZIP and gzip files.

#ifndef MOENGINE_EDITOR_SRC_CRC32_H_
#define MOENGINE_EDITOR_SRC_CRC32_H_

#include <array>
#include <cstdint>
#include <string_view>

namespace moengine {

// `previous` is the checksum of what comes before `data`, if it is only a part.
inline uint32_t Crc32(std::string_view data, uint32_t previous = 0) {
  static constexpr std::array<uint32_t, 256> kTable = [] {
    std::array<uint32_t, 256> table = {};
    for (uint32_t i = 0; i < table.size(); ++i) {
      uint32_t value = i;
      for (int bit = 0; bit < 8; ++bit) {
        value = value & 1 ? 0xEDB88320u ^ (value >> 1) : value >> 1;
      }
      table[i] = value;
    }
    return table;
  }();
  uint32_t crc = ~previous;
  for (const char c : data) {
    crc = kTable[(crc ^ static_cast<uint8_t>(c)) & 0xFF] ^ (crc >> 8);
  }
  return ~crc;
}

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_CRC32_H_
