#include "moengine/assets/binary.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>

namespace moengine {
namespace {

TEST(BinaryTest, ReadsWhatWasWritten) {
  BinaryWriter writer;
  writer.U8(200);
  writer.U32(0x89ABCDEF);
  writer.U64(0x0123456789ABCDEF);
  writer.F32(-1.5f);
  writer.String("text");
  writer.Bytes("raw");
  const std::string data = writer.Take();

  BinaryReader reader(data);
  EXPECT_EQ(reader.U8(), 200);
  EXPECT_EQ(reader.U32(), 0x89ABCDEF);
  EXPECT_EQ(reader.U64(), 0x0123456789ABCDEF);
  EXPECT_EQ(reader.F32(), -1.5f);
  EXPECT_EQ(reader.String(), "text");
  EXPECT_EQ(reader.remaining(), 3);
  EXPECT_EQ(reader.Finish().code(), StatusCode::kDataLoss);
  EXPECT_EQ(reader.Bytes(3), "raw");
  EXPECT_EQ(reader.Finish(), OkStatus());
}

TEST(BinaryTest, IsLittleEndian) {
  BinaryWriter writer;
  writer.U32(0x04030201);
  EXPECT_EQ(writer.data(), "\x01\x02\x03\x04");
}

TEST(BinaryTest, StaysFailedAfterAnError) {
  BinaryReader reader("abc");
  EXPECT_EQ(reader.U32(), 0);
  EXPECT_EQ(reader.status().code(), StatusCode::kDataLoss);
  // Three bytes were left, but what they mean is no longer known.
  EXPECT_EQ(reader.U8(), 0);
  EXPECT_EQ(reader.Bytes(1), "");
  EXPECT_EQ(reader.F32(), 0);
  EXPECT_EQ(reader.Finish().code(), StatusCode::kDataLoss);
}

TEST(BinaryTest, RefusesImpossibleLengths) {
  for (const uint64_t length :
       {uint64_t{3}, uint64_t{1} << 62, std::numeric_limits<uint64_t>::max()}) {
    BinaryWriter writer;
    writer.U64(length);
    writer.Bytes("0123456789");
    BinaryReader text(writer.data());
    text.String();
    EXPECT_EQ(text.status().ok(), length == 3) << length;
    // 10 bytes have room for two items of 4 bytes, but not for three.
    BinaryReader list(writer.data());
    EXPECT_EQ(list.Count(4), 0) << length;
    EXPECT_FALSE(list.status().ok()) << length;
  }
  BinaryWriter writer;
  writer.U64(2);
  writer.Bytes("01234567");
  BinaryReader reader(writer.data());
  EXPECT_EQ(reader.Count(4), 2);
}

}  // namespace
}  // namespace moengine
