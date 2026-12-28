#include "moengine/assets/binary.h"

#include <bit>
#include <format>

#include "moengine/core/check.h"

namespace moengine {
namespace {

template <typename T>
void Append(std::string& data, T value) {
  for (size_t i = 0; i < sizeof(T); ++i) {
    data += static_cast<char>(static_cast<uint8_t>(value >> (8 * i)));
  }
}

// `bytes` is empty after an error, which gives zero.
template <typename T>
T Decode(std::string_view bytes) {
  T value = 0;
  for (size_t i = 0; i < bytes.size(); ++i) {
    value |= static_cast<T>(static_cast<uint8_t>(bytes[i])) << (8 * i);
  }
  return value;
}

}  // namespace

void BinaryWriter::U32(uint32_t value) { Append(data_, value); }
void BinaryWriter::U64(uint64_t value) { Append(data_, value); }
void BinaryWriter::F32(float value) { U32(std::bit_cast<uint32_t>(value)); }

void BinaryWriter::String(std::string_view text) {
  U64(text.size());
  Bytes(text);
}

uint8_t BinaryReader::U8() {
  const std::string_view bytes = Bytes(1);
  return bytes.empty() ? uint8_t{0} : static_cast<uint8_t>(bytes[0]);
}

uint32_t BinaryReader::U32() { return Decode<uint32_t>(Bytes(4)); }
uint64_t BinaryReader::U64() { return Decode<uint64_t>(Bytes(8)); }
float BinaryReader::F32() { return std::bit_cast<float>(U32()); }

std::string_view BinaryReader::Bytes(uint64_t size) {
  if (size > rest_.size()) Fail();
  if (failed_) return {};
  const std::string_view result = rest_.substr(0, static_cast<size_t>(size));
  rest_.remove_prefix(result.size());
  return result;
}

std::string_view BinaryReader::String() { return Bytes(U64()); }

size_t BinaryReader::Count(size_t item_bytes) {
  MO_CHECK(item_bytes > 0, "items must have a size");
  const uint64_t count = U64();
  if (count > rest_.size() / item_bytes) Fail();
  return failed_ ? 0 : static_cast<size_t>(count);
}

Status BinaryReader::status() const {
  if (!failed_) return OkStatus();
  return Status(StatusCode::kDataLoss, "the data ends too early");
}

Status BinaryReader::Finish() const {
  MO_RETURN_IF_ERROR(status());
  if (rest_.empty()) return OkStatus();
  return Status(StatusCode::kDataLoss,
                std::format("{} unexpected bytes at the end", rest_.size()));
}

void BinaryReader::Fail() {
  failed_ = true;
  rest_ = {};
}

}  // namespace moengine
