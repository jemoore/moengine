#include "moengine/assets/package.h"

#include <zstd.h>

#include <cstddef>
#include <format>
#include <ios>
#include <utility>

#include "moengine/assets/binary.h"
#include "moengine/core/file_system.h"

namespace moengine {
namespace {

// The file: this header, the stored files, and the list of files.
//
// The bytes after "MOP" make it obvious when a program that converts line ends
// has damaged the file.
constexpr std::string_view kMagic = "MOP\r\n\x1a\n\x01";
constexpr uint32_t kVersion = 1;
// Magic, version, offset and size of the list, and its hash.
constexpr uint64_t kHeaderBytes = 8 + 4 + 8 + 8 + 16;
// Enough for about a million files.
constexpr uint64_t kMaxListBytes = uint64_t{1} << 27;
// Two lengths, offset, sizes, compression and hash.
constexpr size_t kMinEntryBytes = 8 + 8 + 8 + 8 + 1 + 16;
// Higher levels take many times as long and save a few percent. Reading is
// equally fast.
constexpr int kCompressionLevel = 9;

Status Damaged(std::string_view what) {
  return Status(StatusCode::kDataLoss,
                std::format("the package is damaged: {}", what));
}

ContentHash HashOfList(uint64_t offset, std::string_view list) {
  return ContentHasher().Add(uint64_t{kVersion}).Add(offset).Add(list).Finish();
}

void WriteHash(BinaryWriter& writer, const ContentHash& hash) {
  for (const uint8_t byte : hash.bytes) writer.U8(byte);
}

ContentHash ReadHash(BinaryReader& reader) {
  ContentHash hash;
  for (uint8_t& byte : hash.bytes) byte = reader.U8();
  return hash;
}

// Empty if it would not become smaller.
StatusOr<std::string> Compress(std::string_view content) {
  std::string result(ZSTD_compressBound(content.size()), '\0');
  const size_t size =
      ZSTD_compress(result.data(), result.size(), content.data(),
                    content.size(), kCompressionLevel);
  if (ZSTD_isError(size)) {
    return Status(StatusCode::kInternal,
                  std::format("cannot compress: {}", ZSTD_getErrorName(size)));
  }
  result.resize(size < content.size() ? size : 0);
  return result;
}

StatusOr<std::string> Decompress(std::string_view stored, uint64_t size) {
  std::string result(size, '\0');
  const size_t written = ZSTD_decompress(result.data(), result.size(),
                                         stored.data(), stored.size());
  if (ZSTD_isError(written) || written != size) {
    return Damaged("a file cannot be decompressed");
  }
  return result;
}

StatusOr<std::string> ReadBytes(std::ifstream& stream, uint64_t offset,
                                uint64_t size) {
  std::string bytes(size, '\0');
  stream.clear();
  stream.seekg(static_cast<std::streamoff>(offset));
  stream.read(bytes.data(), static_cast<std::streamsize>(size));
  if (!stream) return Damaged("it ends too early");
  return bytes;
}

StatusOr<PackedFile> ReadEntry(BinaryReader& reader, uint64_t end) {
  PackedFile file;
  file.offset = reader.U64();
  file.stored_size = reader.U64();
  file.size = reader.U64();
  file.compression = static_cast<PackedFile::Compression>(reader.U8());
  file.hash = ReadHash(reader);
  MO_RETURN_IF_ERROR(reader.status());
  const bool is_inside = file.offset >= kHeaderBytes && file.offset <= end &&
                         file.stored_size <= end - file.offset;
  const bool has_right_size =
      file.compression == PackedFile::Compression::kZstd
          ? file.stored_size < file.size
          : file.compression == PackedFile::Compression::kNone &&
                file.stored_size == file.size;
  if (!is_inside || !has_right_size || file.size > kMaxPackedFileBytes) {
    return Damaged("the list of files is invalid");
  }
  return file;
}

}  // namespace

StatusOr<std::unique_ptr<PackageWriter>> PackageWriter::Create(
    const std::filesystem::path& path) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  // Zeros, so that an unfinished package is no package.
  stream << std::string(kHeaderBytes, '\0');
  if (!stream) {
    return Status(StatusCode::kUnavailable, "cannot create the package");
  }
  std::unique_ptr<PackageWriter> writer(new PackageWriter(std::move(stream)));
  writer->offset_ = kHeaderBytes;
  return writer;
}

StatusOr<PackedContent> PackContent(std::string_view content) {
  if (content.size() > kMaxPackedFileBytes) {
    return Status(StatusCode::kResourceExhausted, "a file is larger than 1 GB");
  }
  PackedContent packed;
  MO_ASSIGN_OR_RETURN(packed.stored, Compress(content));
  packed.size = content.size();
  if (packed.stored.empty()) {
    packed.stored = content;
  } else {
    packed.compression = PackedFile::Compression::kZstd;
  }
  packed.hash = HashContent(packed.stored);
  return packed;
}

Status PackageWriter::Add(const std::string& name, std::string_view content) {
  const StatusOr<PackedContent> packed = PackContent(content);
  if (!packed.ok()) return packed.status().WithContext(name);
  return Add(name, *packed);
}

Status PackageWriter::Add(const std::string& name,
                          const PackedContent& content) {
  const StatusOr<std::string> normal = NormalizeVirtualPath(name);
  if (!normal.ok()) return normal.status();
  if (*normal != name || name.empty()) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" is no name for a file", name));
  }
  const auto [it, is_new] =
      files_.try_emplace(name, PackedFile{.offset = offset_,
                                          .stored_size = content.stored.size(),
                                          .size = content.size,
                                          .compression = content.compression,
                                          .hash = content.hash});
  if (!is_new) {
    return Status(StatusCode::kAlreadyExists,
                  std::format("the package already has \"{}\"", name));
  }
  stream_ << content.stored;
  if (!stream_) {
    return Status(StatusCode::kUnavailable, "cannot write the package");
  }
  offset_ += content.stored.size();
  return OkStatus();
}

Status PackageWriter::Finish() {
  BinaryWriter list;
  list.U64(files_.size());
  for (const auto& [name, file] : files_) {
    list.String(name);
    list.U64(file.offset);
    list.U64(file.stored_size);
    list.U64(file.size);
    list.U8(static_cast<uint8_t>(file.compression));
    WriteHash(list, file.hash);
  }
  if (list.data().size() > kMaxListBytes) {
    return Status(StatusCode::kResourceExhausted,
                  "there are too many files for a package");
  }
  BinaryWriter header;
  header.Bytes(kMagic);
  header.U32(kVersion);
  header.U64(offset_);
  header.U64(list.data().size());
  WriteHash(header, HashOfList(offset_, list.data()));
  stream_ << list.data();
  stream_.seekp(0);
  stream_ << header.data();
  stream_.close();
  if (!stream_) {
    return Status(StatusCode::kUnavailable, "cannot write the package");
  }
  return OkStatus();
}

StatusOr<std::unique_ptr<Package>> Package::Open(
    const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return Status(StatusCode::kNotFound, "cannot open the package");
  }
  MO_ASSIGN_OR_RETURN(const std::string header,
                      ReadBytes(stream, 0, kHeaderBytes));
  BinaryReader reader(header);
  if (reader.Bytes(kMagic.size()) != kMagic) {
    return Status(StatusCode::kDataLoss, "this is not a package");
  }
  const uint32_t version = reader.U32();
  if (version != kVersion) {
    return Status(StatusCode::kFailedPrecondition,
                  std::format("the package has version {}, but this program "
                              "reads version {}",
                              version, kVersion));
  }
  const uint64_t list_offset = reader.U64();
  const uint64_t list_size = reader.U64();
  const ContentHash list_hash = ReadHash(reader);
  if (list_size > kMaxListBytes || list_offset < kHeaderBytes ||
      list_offset > (uint64_t{1} << 62)) {
    return Damaged("the header is invalid");
  }
  MO_ASSIGN_OR_RETURN(const std::string list,
                      ReadBytes(stream, list_offset, list_size));
  if (HashOfList(list_offset, list) != list_hash) {
    return Damaged("the list of files has the wrong checksum");
  }

  std::unique_ptr<Package> package(new Package(std::move(stream)));
  BinaryReader entries(list);
  const size_t count = entries.Count(kMinEntryBytes);
  for (size_t i = 0; i < count; ++i) {
    std::string name(entries.String());
    MO_ASSIGN_OR_RETURN(const PackedFile file, ReadEntry(entries, list_offset));
    if (!package->files_.emplace(std::move(name), file).second) {
      return Damaged("it has a file twice");
    }
  }
  MO_RETURN_IF_ERROR(entries.Finish());
  return package;
}

StatusOr<std::string> Package::Read(std::string_view name) const {
  const auto it = files_.find(name);
  if (it == files_.end()) {
    return Status(StatusCode::kNotFound,
                  std::format("the package has no file \"{}\"", name));
  }
  const PackedFile& file = it->second;
  StatusOr<std::string> stored = [&] {
    const std::scoped_lock lock(mutex_);
    return ReadBytes(stream_, file.offset, file.stored_size);
  }();
  if (!stored.ok()) return stored.status().WithContext(name);
  if (HashContent(*stored) != file.hash) {
    return Damaged("wrong checksum").WithContext(name);
  }
  if (file.compression == PackedFile::Compression::kNone) return stored;
  StatusOr<std::string> content = Decompress(*stored, file.size);
  if (!content.ok()) return content.status().WithContext(name);
  return content;
}

}  // namespace moengine
