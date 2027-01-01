#include "moengine/assets/package.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/assets/binary.h"
#include "moengine/core/job_system.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;

constexpr size_t kHeaderBytes = 44;

// Does not become smaller.
std::string Noise(size_t size) {
  std::string noise;
  uint32_t state = 1;
  for (size_t i = 0; i < size; ++i) {
    state = state * 1664525 + 1013904223;
    noise += static_cast<char>(state >> 24);
  }
  return noise;
}

class PackageTest : public testing::Test {
 protected:
  // Returns the bytes of a package with these files.
  std::string Write(const std::map<std::string, std::string>& files) {
    const auto writer = PackageWriter::Create(path_);
    EXPECT_EQ(writer.status(), OkStatus());
    for (const auto& [name, content] : files) {
      EXPECT_EQ((*writer)->Add(name, content), OkStatus());
    }
    EXPECT_EQ((*writer)->Finish(), OkStatus());
    return ReadRaw(path_);
  }

  StatusCode OpenCode(std::string_view bytes) {
    WriteRaw(path_, bytes);
    return Package::Open(path_).status().code();
  }

  const TempDir directory_;
  const std::filesystem::path path_ = directory_.path() / "game.mopak";
};

TEST_F(PackageTest, ReturnsWhatWasWritten) {
  const std::map<std::string, std::string> files = {
      {"empty", ""},
      {"noise", Noise(5000)},
      {"scenes/main.scene.json", std::string(100'000, 'x')},
      {"zeros", std::string("a\0b", 3)}};
  Write(files);
  const auto package = Package::Open(path_);
  ASSERT_EQ(package.status(), OkStatus());
  EXPECT_EQ((*package)->files().size(), files.size());
  for (const auto& [name, content] : files) {
    const auto read = (*package)->Read(name);
    ASSERT_EQ(read.status(), OkStatus()) << name;
    EXPECT_EQ(*read, content) << name;
  }
  EXPECT_LT((*package)->files().at("scenes/main.scene.json").stored_size, 1000);
  EXPECT_EQ((*package)->files().at("noise").stored_size, 5000);
  const Status missing = (*package)->Read("other").status();
  EXPECT_EQ(missing.code(), StatusCode::kNotFound);
  EXPECT_THAT(missing.message(), HasSubstr("\"other\""));
}

TEST_F(PackageTest, MayBeEmpty) {
  Write({});
  const auto package = Package::Open(path_);
  ASSERT_EQ(package.status(), OkStatus());
  EXPECT_TRUE((*package)->files().empty());
}

// So that exports can be compared. The hash shows that all platforms agree.
// Another version of zstd may change it.
TEST_F(PackageTest, GivesTheSameBytesEverywhere) {
  std::string text;
  for (int i = 0; i < 20'000; ++i) text += std::to_string(i * i % 9973) + " ";
  const std::string bytes =
      Write({{"a", text}, {"b", Noise(1000)}, {"c", Noise(99) + text}});
  EXPECT_EQ(HashContent(bytes).ToString(), "820ba0a4816a2842e9153a5be0cabf2e");
}

TEST_F(PackageTest, RefusesWrongNames) {
  const auto writer = PackageWriter::Create(path_);
  ASSERT_EQ(writer.status(), OkStatus());
  for (const std::string name : {"", "../a", "/a", "a//b", "./a", "a\\b"}) {
    EXPECT_FALSE((*writer)->Add(name, "x").ok()) << name;
  }
  EXPECT_EQ((*writer)->Add("a", "x"), OkStatus());
  EXPECT_EQ((*writer)->Add("a", "x").code(), StatusCode::kAlreadyExists);
}

TEST_F(PackageTest, ReportsThatItCannotBeWrittenOrFound) {
  const auto missing = directory_.path() / "missing" / "game.mopak";
  EXPECT_EQ(PackageWriter::Create(missing).status().code(),
            StatusCode::kUnavailable);
  EXPECT_EQ(Package::Open(missing).status().code(), StatusCode::kNotFound);
}

TEST_F(PackageTest, IsNoPackageBeforeItIsFinished) {
  const auto writer = PackageWriter::Create(path_);
  ASSERT_EQ(writer.status(), OkStatus());
  ASSERT_EQ((*writer)->Add("a", "x"), OkStatus());
  EXPECT_EQ(Package::Open(path_).status().code(), StatusCode::kDataLoss);
}

TEST_F(PackageTest, NoticesEveryDamagedBit) {
  const std::map<std::string, std::string> files = {
      {"a", std::string(200, 'x')}, {"b", "short"}};
  std::string bytes = Write(files);
  for (size_t i = 0; i < bytes.size() * 8; ++i) {
    const char original = bytes[i / 8];
    bytes[i / 8] = static_cast<char>(original ^ (1 << (i % 8)));
    WriteRaw(path_, bytes);
    const auto package = Package::Open(path_);
    bool is_noticed = !package.ok();
    if (package.ok()) {
      for (const auto& [name, content] : files) {
        const Status status = (*package)->Read(name).status();
        if (status.ok()) continue;
        is_noticed = true;
        EXPECT_EQ(status.code(), StatusCode::kDataLoss);
        EXPECT_THAT(status.message(), testing::StartsWith(name + ": "));
      }
    }
    EXPECT_TRUE(is_noticed) << "bit " << i;
    bytes[i / 8] = original;
  }
}

TEST_F(PackageTest, NoticesWhereItWasCutOff) {
  const std::string bytes = Write({{"a", "x"}, {"b", "y"}});
  for (size_t length = 0; length < bytes.size(); ++length) {
    EXPECT_EQ(OpenCode(bytes.substr(0, length)), StatusCode::kDataLoss)
        << length;
  }
}

TEST_F(PackageTest, TellsAnotherVersionFromDamage) {
  std::string bytes = Write({{"a", "x"}});
  bytes[8] = 2;
  WriteRaw(path_, bytes);
  const Status status = Package::Open(path_).status();
  EXPECT_EQ(status.code(), StatusCode::kFailedPrecondition);
  EXPECT_THAT(status.message(), HasSubstr("has version 2"));
}

// With correct checksums, as from someone who made them on purpose.
TEST_F(PackageTest, RefusesAnInvalidList) {
  struct Content {
    uint64_t count = 1;
    std::string name = "a";
    uint64_t offset = kHeaderBytes;
    uint64_t stored_size = 4;
    uint64_t size = 4;
    uint8_t compression = 0;
    std::string rest;
  };
  const auto open = [&](const std::function<void(Content&)>& change) {
    Content content;
    change(content);
    BinaryWriter list;
    list.U64(content.count);
    list.String(content.name);
    list.U64(content.offset);
    list.U64(content.stored_size);
    list.U64(content.size);
    list.U8(content.compression);
    for (const uint8_t byte : HashContent("data").bytes) list.U8(byte);
    list.Bytes(content.rest);
    BinaryWriter file;
    file.Bytes("MOP\r\n\x1a\n\x01");
    file.U32(1);
    const uint64_t list_offset = kHeaderBytes + 4;
    file.U64(list_offset);
    file.U64(list.data().size());
    const ContentHash hash = ContentHasher()
                                 .Add(uint64_t{1})
                                 .Add(list_offset)
                                 .Add(list.data())
                                 .Finish();
    for (const uint8_t byte : hash.bytes) file.U8(byte);
    file.Bytes("data");
    file.Bytes(list.data());
    return OpenCode(file.data());
  };
  EXPECT_EQ(open([](Content&) {}), StatusCode::kOk);
  const std::function<void(Content&)> changes[] = {
      [](Content& c) { c.count = 2; },
      [](Content& c) { c.count = ~uint64_t{0}; },
      [](Content& c) { c.offset = 0; },
      [](Content& c) { c.offset = kHeaderBytes + 1; },
      [](Content& c) { c.offset = ~uint64_t{0}; },
      [](Content& c) { c.stored_size = c.size = 5; },
      [](Content& c) { c.stored_size = c.size = ~uint64_t{0}; },
      [](Content& c) { c.size = 5; },
      [](Content& c) { c.compression = 1; },
      [](Content& c) { c.compression = 2; },
      [](Content& c) {
        c.compression = 1;
        c.size = kMaxPackedFileBytes + 1;
      },
      [](Content& c) { c.rest = "x"; },
  };
  for (size_t i = 0; i < std::size(changes); ++i) {
    EXPECT_EQ(open(changes[i]), StatusCode::kDataLoss) << "change " << i;
  }
}

// The checksum is right, but the compressed data is not.
TEST_F(PackageTest, RefusesWhatCannotBeDecompressed) {
  Write({{"a", std::string(200, 'x')}});
  const auto good = Package::Open(path_);
  ASSERT_EQ(good.status(), OkStatus());
  const PackedFile file = (*good)->files().at("a");
  ASSERT_EQ(file.compression, PackedFile::Compression::kZstd);
  const std::string bytes = ReadRaw(path_);
  const std::string stored = bytes.substr(file.offset, file.stored_size);
  const auto read = [&](const std::string& data, uint64_t size) {
    BinaryWriter list;
    list.U64(1);
    list.String("a");
    list.U64(kHeaderBytes);
    list.U64(data.size());
    list.U64(size);
    list.U8(1);
    for (const uint8_t byte : HashContent(data).bytes) list.U8(byte);
    BinaryWriter out;
    out.Bytes(bytes.substr(0, 12));
    out.U64(kHeaderBytes + data.size());
    out.U64(list.data().size());
    const ContentHash hash = ContentHasher()
                                 .Add(uint64_t{1})
                                 .Add(uint64_t{kHeaderBytes + data.size()})
                                 .Add(list.data())
                                 .Finish();
    for (const uint8_t byte : hash.bytes) out.U8(byte);
    out.Bytes(data);
    out.Bytes(list.data());
    WriteRaw(path_, out.data());
    const auto package = Package::Open(path_);
    return package.ok() ? (*package)->Read("a").status() : package.status();
  };
  EXPECT_EQ(read(stored, 200), OkStatus());
  EXPECT_EQ(read(stored, 199).code(), StatusCode::kDataLoss);
  EXPECT_EQ(read(stored, 201).code(), StatusCode::kDataLoss);
  // Every other damage must fail, or give something of the right size.
  for (size_t i = 0; i < stored.size() * 8; ++i) {
    std::string damaged = stored;
    damaged[i / 8] = static_cast<char>(damaged[i / 8] ^ (1 << (i % 8)));
    const Status status = read(damaged, 200);
    EXPECT_TRUE(status.ok() || status.code() == StatusCode::kDataLoss) << i;
  }
}

TEST_F(PackageTest, CanBeReadFromSeveralThreads) {
  std::map<std::string, std::string> files;
  for (size_t i = 0; i < 20; ++i) {
    files["file" + std::to_string(i)] =
        i % 2 == 0 ? Noise(1000 + i) : std::string(1000, static_cast<char>(i));
  }
  Write(files);
  const auto package = Package::Open(path_);
  ASSERT_EQ(package.status(), OkStatus());
  std::atomic<int> correct = 0;
  {
    JobSystem jobs(4);
    std::vector<JobSystem::Handle> handles;
    for (int round = 0; round < 10; ++round) {
      for (const auto& [name, content] : files) {
        handles.push_back(jobs.Submit([&] {
          const auto read = (*package)->Read(name);
          if (read.ok() && *read == content) ++correct;
        }));
      }
    }
    for (const auto& handle : handles) jobs.Wait(handle);
  }
  EXPECT_EQ(correct, 200);
}

}  // namespace
}  // namespace moengine
