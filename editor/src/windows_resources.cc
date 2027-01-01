#include "windows_resources.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>

#include "moengine/core/check.h"

// The formats are described in "PE Format" and "Resource File Formats" by
// Microsoft.
namespace moengine {
namespace {

// Kinds of resources.
constexpr uint32_t kIcon = 3;
constexpr uint32_t kIconGroup = 14;
constexpr uint32_t kVersionInfo = 16;
constexpr uint32_t kManifest = 24;
constexpr uint32_t kEnglish = 0x409;

void Append(std::string& data, uint64_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    data += static_cast<char>(static_cast<uint8_t>(value));
    value >>= 8;
  }
}

void Align(std::string& data, size_t alignment) {
  data.resize((data.size() + alignment - 1) / alignment * alignment);
}

uint32_t AlignUp(uint32_t value, uint32_t alignment) {
  return (value + alignment - 1) / alignment * alignment;
}

// The program while it is changed. Accesses outside of it are remembered as an
// error, and read as 0.
class Image {
 public:
  explicit Image(std::string_view data) : data_(data) {}

  uint32_t Read(uint64_t offset, int bytes) {
    if (!Check(offset, bytes)) return 0;
    uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) {
      value |= uint32_t{static_cast<uint8_t>(
                   data_[static_cast<size_t>(offset) + static_cast<size_t>(i)])}
               << (8 * i);
    }
    return value;
  }
  void Write(uint64_t offset, std::string_view bytes) {
    if (Check(offset, static_cast<int>(bytes.size()))) {
      data_.replace(static_cast<size_t>(offset), bytes.size(), bytes);
    }
  }
  void Write(uint64_t offset, uint32_t value, int bytes) {
    std::string text;
    Append(text, value, bytes);
    Write(offset, text);
  }

  std::string& data() { return data_; }
  bool is_damaged() const { return is_damaged_; }

 private:
  bool Check(uint64_t offset, int bytes) {
    const auto size = static_cast<uint64_t>(bytes);
    if (offset <= data_.size() && size <= data_.size() - offset) return true;
    is_damaged_ = true;
    return false;
  }

  std::string data_;
  bool is_damaged_ = false;
};

// ---- Version information ---------------------------------------------------

// UTF-16, little-endian, with a zero at the end. Invalid UTF-8 ends the text.
std::string WideText(std::string_view text) {
  std::string wide;
  for (size_t i = 0; i < text.size();) {
    const auto lead = static_cast<uint8_t>(text[i]);
    const size_t length = lead < 0x80   ? 1
                          : lead < 0xC0 ? 0
                          : lead < 0xE0 ? 2
                          : lead < 0xF0 ? 3
                                        : 4;
    if (length == 0 || length > text.size() - i) break;
    uint32_t code = length == 1 ? lead : lead & (0x7Fu >> length);
    for (size_t k = 1; k < length; ++k) {
      code = code << 6 | (static_cast<uint8_t>(text[i + k]) & 0x3Fu);
    }
    i += length;
    if (code >= 0x10000) {
      Append(wide, 0xD800 + ((code - 0x10000) >> 10), 2);
      code = 0xDC00 + ((code - 0x10000) & 0x3FF);
    }
    Append(wide, code, 2);
  }
  Append(wide, 0, 2);
  return wide;
}

// One block of the tree in which Windows stores this. Its length comes first.
std::string VersionBlock(std::string_view key, std::string_view value,
                         bool is_text, std::string_view children) {
  std::string block;
  Append(block, 0, 2);
  // Texts are counted in characters.
  Append(block, is_text ? value.size() / 2 : value.size(), 2);
  Append(block, is_text ? 1 : 0, 2);
  block += WideText(key);
  Align(block, 4);
  block += value;
  if (!children.empty()) Align(block, 4);
  block += children;
  const size_t length = block.size();
  block[0] = static_cast<char>(static_cast<uint8_t>(length));
  block[1] = static_cast<char>(static_cast<uint8_t>(length >> 8));
  return block;
}

// The first numbers in a text such as "1.2.3-beta".
std::array<uint16_t, 4> VersionNumbers(std::string_view text) {
  std::array<uint16_t, 4> numbers = {};
  const char* begin = text.data();
  const char* const end = begin + text.size();
  for (uint16_t& number : numbers) {
    const auto [rest, error] = std::from_chars(begin, end, number);
    if (error != std::errc()) break;
    if (rest == end || *rest != '.') break;
    begin = rest + 1;
  }
  return numbers;
}

std::string VersionInfo(const WindowsResources& resources) {
  // Each of the two numbers has the more significant part in front.
  const std::array<uint16_t, 4> version = VersionNumbers(resources.version);
  std::string fixed;
  Append(fixed, 0xFEEF04BD, 4);
  Append(fixed, 0x00010000, 4);
  for (int i = 0; i < 2; ++i) {  // Of the file, and of the product.
    Append(fixed, uint32_t{version[0]} << 16 | version[1], 4);
    Append(fixed, uint32_t{version[2]} << 16 | version[3], 4);
  }
  Append(fixed, 0x3F, 4);     // Which flags are valid: all,
  Append(fixed, 0, 4);        // and none is set.
  Append(fixed, 0x40004, 4);  // For Windows NT.
  Append(fixed, 1, 4);        // A program.
  Append(fixed, 0, 4);
  Append(fixed, 0, 8);  // No date.

  const std::pair<std::string_view, std::string_view> texts[] = {
      {"FileDescription", resources.name},
      {"FileVersion", resources.version},
      {"OriginalFilename", resources.file_name},
      {"ProductName", resources.name},
      {"ProductVersion", resources.version}};
  std::string strings;
  for (const auto& [key, value] : texts) {
    Align(strings, 4);
    strings += VersionBlock(key, WideText(value), /*is_text=*/true, "");
  }
  // English, and UTF-16.
  const std::string table =
      VersionBlock("040904b0", "", /*is_text=*/true, strings);
  std::string children =
      VersionBlock("StringFileInfo", "", /*is_text=*/true, table);
  Align(children, 4);
  std::string translation;
  Append(translation, kEnglish, 2);
  Append(translation, 1200, 2);
  children += VersionBlock(
      "VarFileInfo", "", /*is_text=*/true,
      VersionBlock("Translation", translation, /*is_text=*/false, ""));
  return VersionBlock("VS_VERSION_INFO", fixed, /*is_text=*/false, children);
}

// ---- The section with the resources ----------------------------------------

// By kind and number. Windows wants both sorted.
using ResourceMap = std::map<uint32_t, std::map<uint32_t, std::string>>;

ResourceMap CollectResources(const WindowsResources& resources) {
  ResourceMap map;
  std::string group;
  uint32_t count = 0;
  for (const IconImage& image : resources.icon) {
    if (image.size > 256) continue;  // The largest that Windows knows.
    const uint32_t number = ++count;
    map[kIcon][number] = image.png;
    // 256 does not fit, and is written as 0.
    Append(group, image.size, 1);
    Append(group, image.size, 1);
    Append(group, 0, 2);   // No palette.
    Append(group, 1, 2);   // Color planes.
    Append(group, 32, 2);  // Bits per pixel.
    Append(group, image.png.size(), 4);
    Append(group, number, 2);
  }
  if (count > 0) {
    std::string header;
    Append(header, 0, 2);
    Append(header, 1, 2);  // Icons, and not cursors.
    Append(header, count, 2);
    map[kIconGroup][1] = header + group;
  }
  map[kVersionInfo][1] = VersionInfo(resources);
  map[kManifest][1] = resources.manifest;
  return map;
}

// Three levels of directories: kind, number and language. Then a description of
// each resource, and then the resources. `address` is where the section will be
// in memory.
std::string EncodeResources(const ResourceMap& map, uint32_t address) {
  constexpr size_t kDirectory = 16;
  constexpr size_t kEntry = 8;
  constexpr size_t kDescription = 16;
  constexpr uint32_t kIsDirectory = 0x80000000;
  size_t count = 0;
  for (const auto& [kind, numbers] : map) count += numbers.size();
  const size_t kinds_end = kDirectory + map.size() * kEntry;
  const size_t numbers_end =
      kinds_end + map.size() * kDirectory + count * kEntry;
  const size_t languages_end = numbers_end + count * (kDirectory + kEntry);
  const size_t descriptions_end = languages_end + count * kDescription;

  const auto add_directory = [](std::string& data, size_t entries) {
    Append(data, 0, 4 + 4 + 4);  // Flags, time and version.
    Append(data, 0, 2);          // Entries with a name.
    Append(data, entries, 2);
  };
  std::string kinds;
  std::string numbers_part;
  std::string languages;
  std::string descriptions;
  std::string contents;
  add_directory(kinds, map.size());
  for (const auto& [kind, numbers] : map) {
    Append(kinds, kind, 4);
    Append(kinds, kIsDirectory | (kinds_end + numbers_part.size()), 4);
    add_directory(numbers_part, numbers.size());
    for (const auto& [number, content] : numbers) {
      Append(numbers_part, number, 4);
      Append(numbers_part, kIsDirectory | (numbers_end + languages.size()), 4);
      add_directory(languages, 1);
      Append(languages, kEnglish, 4);
      Append(languages, languages_end + descriptions.size(), 4);
      Align(contents, 8);
      Append(descriptions, address + descriptions_end + contents.size(), 4);
      Append(descriptions, content.size(), 4);
      Append(descriptions, 0, 4 + 4);  // Code page, and reserved.
      contents += content;
    }
  }
  return kinds + numbers_part + languages + descriptions + contents;
}

}  // namespace

StatusOr<std::string> SetWindowsResources(std::string_view program,
                                          const WindowsResources& resources) {
  const Status damaged(StatusCode::kDataLoss,
                       "the player is no program for 64-bit Windows");
  Image image(program);
  const uint64_t pe = image.Read(0x3C, 4);
  if (image.Read(0, 2) != 0x5A4D || image.Read(pe, 4) != 0x00004550) {
    return damaged;
  }
  const uint64_t coff = pe + 4;
  const uint32_t section_count = image.Read(coff + 2, 2);
  const uint32_t optional_size = image.Read(coff + 16, 2);
  const uint64_t optional = coff + 20;
  const uint32_t section_alignment = image.Read(optional + 32, 4);
  const uint32_t file_alignment = image.Read(optional + 36, 4);
  const uint32_t headers_size = image.Read(optional + 60, 4);
  const uint32_t directory_count = image.Read(optional + 108, 4);
  constexpr uint32_t kMaxAlignment = 1 << 20;
  if (image.Read(optional, 2) != 0x20B || directory_count < 5 ||
      section_count == 0 || section_alignment == 0 || file_alignment == 0 ||
      section_alignment > kMaxAlignment || file_alignment > kMaxAlignment) {
    return damaged;
  }
  const uint64_t directories = optional + 112;
  constexpr uint64_t kSectionBytes = 40;
  const uint64_t sections = optional + optional_size;
  const uint64_t new_section = sections + section_count * kSectionBytes;

  // A signature is behind everything else, and refers to the old content.
  const uint64_t signature = directories + uint64_t{4} * 8;
  if (const uint32_t start = image.Read(signature, 4); start != 0) {
    if (start > image.data().size()) return damaged;
    image.data().resize(start);
    image.Write(signature, std::string(8, '\0'));
  }

  // Behind the last section in memory, and at the end of the file.
  uint64_t memory_end = 0;
  uint64_t first_content = image.data().size();
  for (uint32_t i = 0; i < section_count; ++i) {
    const uint64_t section = sections + i * kSectionBytes;
    memory_end = std::max(
        memory_end,
        uint64_t{image.Read(section + 12, 4)} +
            std::max(image.Read(section + 8, 4), image.Read(section + 16, 4)));
    const uint32_t content = image.Read(section + 20, 4);
    if (content != 0) {
      first_content = std::min<uint64_t>(first_content, content);
    }
  }
  constexpr uint64_t kMaxProgram = uint64_t{1} << 30;
  if (image.is_damaged() || memory_end > kMaxProgram ||
      image.data().size() > kMaxProgram) {
    return damaged;
  }
  if (new_section + kSectionBytes >
      std::min<uint64_t>(headers_size, first_content)) {
    return Status(StatusCode::kFailedPrecondition,
                  "the player has no room for another section");
  }
  const uint32_t address =
      AlignUp(static_cast<uint32_t>(memory_end), section_alignment);
  std::string content = EncodeResources(CollectResources(resources), address);
  const auto content_size = static_cast<uint32_t>(content.size());
  Align(content, file_alignment);
  Align(image.data(), file_alignment);
  const auto offset = static_cast<uint32_t>(image.data().size());
  image.data() += content;

  std::string section(".rsrc\0\0\0", 8);
  Append(section, content_size, 4);
  Append(section, address, 4);
  Append(section, content.size(), 4);
  Append(section, offset, 4);
  Append(section, 0, 4 + 4 + 2 + 2);  // No relocations and line numbers.
  Append(section, 0x40000040, 4);     // Initialized data that can be read.
  image.Write(new_section, section);
  image.Write(coff + 2, section_count + 1, 2);
  image.Write(
      optional + 8,
      image.Read(optional + 8, 4) + static_cast<uint32_t>(content.size()), 4);
  image.Write(optional + 56, AlignUp(address + content_size, section_alignment),
              4);
  image.Write(optional + 64, 0, 4);  // No checksum, as usual for programs.
  const uint64_t directory = directories + uint64_t{2} * 8;
  image.Write(directory, address, 4);
  image.Write(directory + 4, content_size, 4);
  if (image.is_damaged()) return damaged;
  return std::move(image.data());
}

}  // namespace moengine
