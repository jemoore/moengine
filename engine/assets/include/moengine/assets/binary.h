// Reading and writing of binary data, little-endian on every platform.

#ifndef MOENGINE_ASSETS_BINARY_H_
#define MOENGINE_ASSETS_BINARY_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "moengine/core/status.h"

namespace moengine {

class BinaryWriter {
 public:
  void U8(uint8_t value) { data_ += static_cast<char>(value); }
  void U32(uint32_t value);
  void U64(uint64_t value);
  void F32(float value);
  // Without the length.
  void Bytes(std::string_view bytes) { data_ += bytes; }
  // With the length before it.
  void String(std::string_view text);

  const std::string& data() const { return data_; }
  std::string Take() { return std::move(data_); }

 private:
  std::string data_;
};

// Reads data that may be damaged. After the first error, every method returns
// zero or nothing, so callers need to check status() only before they use what
// they have read.
class BinaryReader {
 public:
  // `data` must outlive the reader and the views that it returns.
  explicit BinaryReader(std::string_view data) : rest_(data) {}

  uint8_t U8();
  uint32_t U32();
  uint64_t U64();
  float F32();
  std::string_view Bytes(uint64_t size);
  std::string_view String();

  // Reads the length of a list whose items take at least `item_bytes` each.
  // Fails if the rest of the data is too short for that many, so that a damaged
  // length cannot cause a huge allocation. `item_bytes` must not be zero.
  size_t Count(size_t item_bytes);

  size_t remaining() const { return rest_.size(); }

  // kDataLoss after an error.
  Status status() const;
  // Also an error if anything is left.
  Status Finish() const;

 private:
  void Fail();

  std::string_view rest_;
  bool failed_ = false;
};

}  // namespace moengine

#endif  // MOENGINE_ASSETS_BINARY_H_
