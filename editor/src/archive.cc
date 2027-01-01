#include "moengine/editor/archive.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <string_view>
#include <system_error>

#include "crc32.h"
#include "deflate.h"
#include "moengine/core/status.h"

namespace moengine {
namespace {

// Both formats use little-endian numbers.
void Append(std::string& data, uint64_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    data += static_cast<char>(static_cast<uint8_t>(value >> (8 * i)));
  }
}

StatusOr<uint64_t> SizeOf(const ArchivedFile& file) {
  std::error_code error;
  const uintmax_t size = std::filesystem::file_size(file.source, error);
  if (!error) return uint64_t{size};
  return Status(
      StatusCode::kUnavailable,
      std::format("cannot read \"{}\": {}", file.name, error.message()));
}

// Calls `use` with one part after the other. Fails if there are not `size`
// bytes.
Status ReadParts(const ArchivedFile& file, uint64_t size, size_t part_bytes,
                 const std::function<void(std::string_view)>& use) {
  std::ifstream stream(file.source, std::ios::binary);
  std::string part;
  while (size > 0) {
    part.resize(static_cast<size_t>(std::min<uint64_t>(size, part_bytes)));
    stream.read(part.data(), static_cast<std::streamsize>(part.size()));
    if (!stream) {
      return Status(StatusCode::kUnavailable,
                    std::format("cannot read \"{}\"", file.name));
    }
    use(part);
    size -= part.size();
  }
  return OkStatus();
}

Status Close(std::ofstream& stream) {
  stream.close();
  if (stream) return OkStatus();
  return Status(StatusCode::kUnavailable, "cannot write the archive");
}

// ---- ZIP -------------------------------------------------------------------

constexpr uint64_t kMaxZipBytes = 0xFFFF'FFFE;
// 1980-01-01, the first one that the format can express.
constexpr uint32_t kZipTime = 0x0021'0000;

struct ZipEntry {
  uint32_t crc = 0;
  uint64_t stored_size = 0;
  uint64_t size = 0;
  bool is_deflated = false;
};

// What both headers of an entry have in common.
void AppendZipFields(std::string& data, const ZipEntry& entry,
                     const std::string& name) {
  constexpr uint32_t kVersionNeeded = 20;
  constexpr uint32_t kNameIsUtf8 = 1 << 11;
  Append(data, kVersionNeeded, 2);
  Append(data, kNameIsUtf8, 2);
  Append(data, entry.is_deflated ? 8 : 0, 2);
  Append(data, kZipTime, 4);
  Append(data, entry.crc, 4);
  Append(data, entry.stored_size, 4);
  Append(data, entry.size, 4);
  Append(data, name.size(), 2);
  Append(data, 0, 2);  // No extra field.
}

// ---- tar -------------------------------------------------------------------

constexpr size_t kTarBlock = 512;

// Rounds up with zeros.
std::string TarPadding(uint64_t size) {
  return std::string((kTarBlock - size % kTarBlock) % kTarBlock, '\0');
}

// `type` is '0' for a file, and 'x' for attributes of the next one.
std::string TarHeader(std::string_view name, uint64_t size, int mode,
                      char type) {
  // Name, mode, user, group, size, time, checksum, type, and more.
  std::string header(name);
  header.resize(100);
  header += std::format("{:07o}", mode) + '\0';
  header += std::string("0000000\0", 8) + std::string("0000000\0", 8);
  header += std::format("{:011o}", size) + '\0';
  header += std::string("00000000000\0", 12);
  const size_t checksum = header.size();
  header += std::string(8, ' ');
  header += type;
  header += std::string(100, '\0');
  header += std::string("ustar") + '\0' + "00";
  header.resize(kTarBlock);
  uint32_t sum = 0;
  for (const char c : header) sum += static_cast<uint8_t>(c);
  header.replace(checksum, 8, std::format("{:06o}", sum) + '\0' + ' ');
  return header;
}

// The ordinary header only has room for 100 bytes, and says nothing about how
// they are encoded.
std::string TarNameRecord(const std::string& name) {
  const std::string rest = " path=" + name + "\n";
  // The record begins with its length, which includes that number.
  size_t length = rest.size();
  while (length != rest.size() + std::to_string(length).size()) {
    length = rest.size() + std::to_string(length).size();
  }
  return std::to_string(length) + rest;
}

// A gzip file may have several members, which are one file after unpacking.
// That way, no more than one part is in memory.
void WriteGzipMember(std::ofstream& stream, std::string_view data,
                     bool compress) {
  std::string member("\x1F\x8B\x08\0\0\0\0\0\0\xFF", 10);
  std::string deflated = compress ? Deflate(data) : "";
  if (deflated.empty()) {
    // Stored blocks, which have at most 65535 bytes.
    std::string_view rest = data;
    do {
      const std::string_view block = rest.substr(0, 0xFFFF);
      rest.remove_prefix(block.size());
      deflated += rest.empty() ? '\x01' : '\0';
      Append(deflated, block.size(), 2);
      Append(deflated, ~block.size(), 2);
      deflated += block;
    } while (!rest.empty());
  }
  member += deflated;
  Append(member, Crc32(data), 4);
  Append(member, data.size(), 4);
  stream.write(member.data(), static_cast<std::streamsize>(member.size()));
}

}  // namespace

Status WriteZip(const std::filesystem::path& path,
                const std::vector<ArchivedFile>& files) {
  Status too_large(
      StatusCode::kResourceExhausted,
      "the archive would be larger than 4 GB, which ZIP files cannot be");
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  std::string directory;
  uint64_t offset = 0;
  for (const ArchivedFile& file : files) {
    ZipEntry entry;
    MO_ASSIGN_OR_RETURN(entry.size, SizeOf(file));
    if (offset + entry.size > kMaxZipBytes) return too_large;
    // Found out by reading it once, or by compressing it.
    std::string deflated;
    if (!file.is_compressed && entry.size > 0 &&
        entry.size <= kMaxDeflateBytes) {
      MO_RETURN_IF_ERROR(ReadParts(file, entry.size, kMaxDeflateBytes,
                                   [&](std::string_view part) {
                                     entry.crc = Crc32(part);
                                     deflated = Deflate(part);
                                   }));
      entry.is_deflated = !deflated.empty() && deflated.size() < entry.size;
    } else {
      MO_RETURN_IF_ERROR(ReadParts(
          file, entry.size, size_t{1} << 20,
          [&](std::string_view part) { entry.crc = Crc32(part, entry.crc); }));
    }
    entry.stored_size = entry.is_deflated ? deflated.size() : entry.size;

    std::string header("PK\x03\x04");
    AppendZipFields(header, entry, file.name);
    header += file.name;
    stream << header;
    if (entry.is_deflated) {
      stream << deflated;
    } else {
      MO_RETURN_IF_ERROR(
          ReadParts(file, entry.size, size_t{1} << 20,
                    [&](std::string_view part) { stream << part; }));
    }

    directory += "PK\x01\x02";
    // Made on Unix, so that the permissions count.
    Append(directory, 3 << 8 | 20, 2);
    AppendZipFields(directory, entry, file.name);
    Append(directory, 0, 2 + 2 + 2);  // Comment, disk, internal attributes.
    const uint32_t mode = file.is_executable ? 0100755 : 0100644;
    Append(directory, uint64_t{mode} << 16, 4);
    Append(directory, offset, 4);
    directory += file.name;
    offset += header.size() + entry.stored_size;
  }
  if (offset + directory.size() > kMaxZipBytes || files.size() > 0xFFFE) {
    return too_large;
  }
  std::string end("PK\x05\x06");
  Append(end, 0, 4);  // Disks.
  Append(end, files.size(), 2);
  Append(end, files.size(), 2);
  Append(end, directory.size(), 4);
  Append(end, offset, 4);
  Append(end, 0, 2);  // Comment.
  stream << directory << end;
  return Close(stream);
}

Status WriteTarGz(const std::filesystem::path& path,
                  const std::vector<ArchivedFile>& files) {
  constexpr uint64_t kMaxTarFileBytes = (uint64_t{1} << 33) - 1;
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  for (const ArchivedFile& file : files) {
    MO_ASSIGN_OR_RETURN(const uint64_t size, SizeOf(file));
    if (size > kMaxTarFileBytes) {
      return Status(StatusCode::kResourceExhausted,
                    std::format("\"{}\" is larger than 8 GB", file.name));
    }
    std::string header;
    const bool is_ascii = std::ranges::all_of(
        file.name, [](char c) { return static_cast<uint8_t>(c) < 0x80; });
    if (file.name.size() > 100 || !is_ascii) {
      const std::string record = TarNameRecord(file.name);
      header = TarHeader("PaxHeader", record.size(), 0644, 'x') + record +
               TarPadding(record.size());
    }
    header += TarHeader(std::string_view(file.name).substr(0, 100), size,
                        file.is_executable ? 0755 : 0644, '0');
    WriteGzipMember(stream, header, /*compress=*/true);
    MO_RETURN_IF_ERROR(
        ReadParts(file, size, size_t{16} << 20, [&](std::string_view part) {
          WriteGzipMember(stream, part, !file.is_compressed);
        }));
    const std::string padding = TarPadding(size);
    if (!padding.empty()) WriteGzipMember(stream, padding, /*compress=*/true);
  }
  // Two empty blocks are the end.
  WriteGzipMember(stream, std::string(2 * kTarBlock, '\0'), /*compress=*/true);
  return Close(stream);
}

}  // namespace moengine
