#include "windows_resources.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"
#include "small_program.h"

namespace moengine {
namespace {

using testing::HasSubstr;

WindowsResources SomeResources() {
  return {.icon = {{.size = 512, .png = "too large"},
                   {.size = 256, .png = "large"},
                   {.size = 16, .png = "small"}},
          .name = "Caf\xC3\xA9 \xF0\x9F\x8E\xAE",
          .version = "1.2.3-beta",
          .file_name = "a.exe",
          .manifest = "<assembly/>"};
}

// As Windows finds them: by kind and number.
std::map<uint32_t, std::map<uint32_t, std::string>> ReadResources(
    const std::string& program) {
  const uint32_t address = Get(program, kDirectories + 16, 4);
  size_t start = 0;
  for (size_t i = 0; i < Get(program, kPe + 6, 2); ++i) {
    const size_t section = kSections + i * 40;
    if (Get(program, section + 12, 4) == address) {
      start = Get(program, section + 20, 4);
    }
  }
  const std::string_view data = std::string_view(program).substr(start);
  std::map<uint32_t, std::map<uint32_t, std::string>> result;
  const auto entries = [&](size_t directory, const auto& use) {
    for (size_t i = 0; i < Get(data, directory + 14, 2); ++i) {
      const size_t entry = directory + 16 + i * 8;
      use(Get(data, entry, 4), Get(data, entry + 4, 4) & 0x7FFFFFFF);
    }
  };
  entries(0, [&](uint32_t kind, size_t numbers) {
    entries(numbers, [&](uint32_t number, size_t languages) {
      entries(languages, [&](uint32_t language, size_t description) {
        EXPECT_EQ(language, 0x409);
        result[kind][number] = data.substr(Get(data, description, 4) - address,
                                           Get(data, description + 4, 4));
      });
    });
  });
  return result;
}

std::string Wide(std::u16string_view text) {
  std::string bytes;
  for (const char16_t unit : text) {
    bytes += static_cast<char>(static_cast<uint8_t>(unit));
    bytes += static_cast<char>(static_cast<uint8_t>(unit >> 8));
  }
  return bytes;
}

TEST(WindowsResourcesTest, AddsEverything) {
  const auto program = SetWindowsResources(SmallProgram(), SomeResources());
  ASSERT_EQ(program.status(), OkStatus());
  auto resources = ReadResources(*program);
  EXPECT_EQ(resources.size(), 4);
  EXPECT_EQ(resources[3][1], "large");
  EXPECT_EQ(resources[3][2], "small");
  const std::string& group = resources[14][1];
  ASSERT_EQ(group.size(), 6 + 2 * 14);
  EXPECT_EQ(Get(group, 4, 2), 2);
  EXPECT_EQ(Get(group, 6, 1), 0);  // Means 256.
  EXPECT_EQ(Get(group, 6 + 8, 4), 5);
  EXPECT_EQ(Get(group, 6 + 12, 2), 1);
  EXPECT_EQ(Get(group, 20, 1), 16);
  EXPECT_EQ(resources[24][1], "<assembly/>");

  const std::string& version = resources[16][1];
  EXPECT_EQ(Get(version, 0, 2), version.size());
  EXPECT_EQ(Get(version, 40, 4), 0xFEEF04BD);
  EXPECT_EQ(Get(version, 48, 4), 0x00010002);
  EXPECT_EQ(Get(version, 52, 4), 0x00030000);
  EXPECT_THAT(version, HasSubstr(Wide(u"Caf\u00E9 \U0001F3AE")));
  EXPECT_THAT(version, HasSubstr(Wide(u"1.2.3-beta")));
}

TEST(WindowsResourcesTest, KeepsTheProgramValid) {
  const std::string before = SmallProgram();
  const auto program = SetWindowsResources(before, SomeResources());
  ASSERT_EQ(program.status(), OkStatus());
  EXPECT_EQ(Get(*program, kPe + 6, 2), 2);
  const size_t section = kSections + 40;
  EXPECT_EQ(program->substr(section, 5), ".rsrc");
  EXPECT_EQ(Get(*program, section + 12, 4), 0x2000);
  EXPECT_EQ(Get(*program, kOptional + 56, 4), 0x3000);
  EXPECT_EQ(program->size() % 0x200, 0);
  EXPECT_EQ(Get(*program, section + 20, 4) + Get(*program, section + 16, 4),
            program->size());
  // The code is the same, and the signature is gone.
  EXPECT_EQ(program->substr(0x200, 0x200), before.substr(0x200, 0x200));
  EXPECT_EQ(Get(*program, kDirectories + 32, 4), 0);
  EXPECT_EQ(program->find("SIGNATUR"), std::string::npos);
}

TEST(WindowsResourcesTest, ReplacesEarlierOnes) {
  const auto first = SetWindowsResources(SmallProgram(), SomeResources());
  ASSERT_EQ(first.status(), OkStatus());
  const auto second = SetWindowsResources(*first, {.icon = {},
                                                   .name = "B",
                                                   .version = "",
                                                   .file_name = "b.exe",
                                                   .manifest = "<b/>"});
  ASSERT_EQ(second.status(), OkStatus());
  auto resources = ReadResources(*second);
  EXPECT_EQ(resources.size(), 2);
  EXPECT_EQ(resources[24][1], "<b/>");
}

TEST(WindowsResourcesTest, SurvivesDamage) {
  const std::string program = SmallProgram();
  for (size_t size = 0; size < kSections + 40; ++size) {
    EXPECT_FALSE(
        SetWindowsResources(program.substr(0, size), SomeResources()).ok())
        << size;
  }
  for (size_t i = 0; i < kSections + 40; ++i) {
    for (const int value : {0x00, 0x01, 0x7F, 0xFF}) {
      std::string damaged = program;
      damaged[i] = static_cast<char>(value);
      // Not all damage can be seen, but none may crash.
      (void)SetWindowsResources(damaged, SomeResources());
    }
  }
}

TEST(WindowsResourcesTest, NeedsRoomForASection) {
  std::string program = SmallProgram();
  Put(program, kOptional + 60, kSections + 40, 4);
  EXPECT_EQ(SetWindowsResources(program, SomeResources()).status().code(),
            StatusCode::kFailedPrecondition);
}

}  // namespace
}  // namespace moengine
