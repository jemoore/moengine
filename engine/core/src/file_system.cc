#include "moengine/core/file_system.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <format>
#include <fstream>
#include <optional>
#include <system_error>
#include <utility>

#include "moengine/core/uuid.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace moengine {
namespace {

namespace fs = std::filesystem;

Status InvalidPath(std::string_view path, std::string_view reason) {
  return Status(StatusCode::kInvalidArgument,
                std::format("invalid path \"{}\": {}", path, reason));
}

Status FromError(std::string_view action, std::string_view path,
                 const std::error_code& error) {
  StatusCode code = StatusCode::kUnavailable;
  if (error == std::errc::no_such_file_or_directory) {
    code = StatusCode::kNotFound;
  } else if (error == std::errc::permission_denied) {
    code = StatusCode::kPermissionDenied;
  } else if (error == std::errc::no_space_on_device) {
    code = StatusCode::kResourceExhausted;
  }
  return Status(
      code, std::format("cannot {} \"{}\": {}", action, path, error.message()));
}

// The system's native encoding differs on Windows, so convert explicitly.
fs::path PathFromUtf8(std::string_view text) {
  return fs::path(std::u8string(text.begin(), text.end()));
}

std::string Utf8FromPath(const fs::path& path) {
  const std::u8string text = path.generic_u8string();
  return std::string(text.begin(), text.end());
}

bool IsValidUtf8(std::string_view text) {
  size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<unsigned char>(text[i]);
    size_t length = 0;
    uint32_t code_point = 0;
    if (lead < 0x80) {
      length = 1;
      code_point = lead;
    } else if ((lead & 0xE0) == 0xC0) {
      length = 2;
      code_point = lead & 0x1Fu;
    } else if ((lead & 0xF0) == 0xE0) {
      length = 3;
      code_point = lead & 0x0Fu;
    } else if ((lead & 0xF8) == 0xF0) {
      length = 4;
      code_point = lead & 0x07u;
    } else {
      return false;
    }
    if (length > text.size() - i) return false;
    for (size_t k = 1; k < length; ++k) {
      const auto byte = static_cast<unsigned char>(text[i + k]);
      if ((byte & 0xC0) != 0x80) return false;
      code_point = (code_point << 6) | (byte & 0x3Fu);
    }
    constexpr std::array<uint32_t, 5> kSmallest = {0, 0, 0x80, 0x800, 0x10000};
    if (code_point < kSmallest[length] || code_point > 0x10FFFF ||
        (code_point >= 0xD800 && code_point <= 0xDFFF)) {
      return false;
    }
    i += length;
  }
  return true;
}

// Windows treats these as devices, with or without an extension.
bool IsReservedName(std::string_view name) {
  std::string stem(name.substr(0, name.find('.')));
  std::ranges::transform(stem, stem.begin(), [](char c) {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
  });
  if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") {
    return true;
  }
  return stem.size() == 4 &&
         (stem.starts_with("COM") || stem.starts_with("LPT")) &&
         stem[3] >= '1' && stem[3] <= '9';
}

// Explains why `name` cannot be used on every platform, if so.
std::optional<std::string_view> NameProblem(std::string_view name) {
  if (name == "..") return "\"..\" is not allowed";
  for (const char c : name) {
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
      return "control characters are not allowed";
    }
    if (std::string_view("<>:\"|?*\\").find(c) != std::string_view::npos) {
      return "the characters < > : \" | ? * \\ are not allowed";
    }
  }
  if (name.ends_with('.') || name.ends_with(' ')) {
    return "names must not end with a dot or space";
  }
  if (name.size() > 255) return "a name is longer than 255 bytes";
  if (IsReservedName(name)) return "the name is reserved on Windows";
  return std::nullopt;
}

bool IsWithin(const fs::path& path, const fs::path& root) {
  const auto [root_end, unused] =
      std::mismatch(root.begin(), root.end(), path.begin(), path.end());
  return root_end == root.end();
}

// Creates a new file, writes `content` and forces it to disk.
std::error_code WriteNewFile(const fs::path& path, std::string_view content) {
#ifdef _WIN32
  const auto last_error = [] {
    return std::error_code(static_cast<int>(GetLastError()),
                           std::system_category());
  };
  const HANDLE file =
      CreateFileW(path.c_str(), GENERIC_WRITE, /*dwShareMode=*/0, nullptr,
                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return last_error();
  std::error_code error;
  while (!content.empty() && !error) {
    const auto chunk =
        static_cast<DWORD>(std::min<size_t>(content.size(), 1u << 30));
    DWORD written = 0;
    if (!WriteFile(file, content.data(), chunk, &written, nullptr)) {
      error = last_error();
    }
    content.remove_prefix(written);
  }
  if (!error && !FlushFileBuffers(file)) error = last_error();
  if (!CloseHandle(file) && !error) error = last_error();
  return error;
#else
  const auto last_error = [] {
    return std::error_code(errno, std::generic_category());
  };
  const int file =
      open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
  if (file < 0) return last_error();
  std::error_code error;
  while (!content.empty() && !error) {
    const ssize_t written =
        write(file, content.data(), std::min<size_t>(content.size(), 1u << 30));
    if (written >= 0) {
      content.remove_prefix(static_cast<size_t>(written));
    } else if (errno != EINTR) {
      error = last_error();
    }
  }
  if (!error && fsync(file) != 0) error = last_error();
  if (close(file) != 0 && !error) error = last_error();
  return error;
#endif
}

std::error_code ReplaceWith(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
  if (!MoveFileExW(from.c_str(), to.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    return std::error_code(static_cast<int>(GetLastError()),
                           std::system_category());
  }
  return {};
#else
  std::error_code error;
  fs::rename(from, to, error);
  return error;
#endif
}

}  // namespace

std::string FileNameFor(std::string_view text) {
  constexpr size_t kMaxBytes = 100;  // Leaves room for endings.
  constexpr std::string_view kFallback = "Game";
  if (!IsValidUtf8(text)) return std::string(kFallback);
  std::string name;
  for (const char c : text) {
    const bool is_allowed =
        c != '/' && !NameProblem(std::string("a") + c + "a").has_value();
    if (is_allowed) name += c;
  }
  if (name.size() > kMaxBytes) {
    // Not in the middle of a character.
    size_t end = kMaxBytes;
    while ((static_cast<unsigned char>(name[end]) & 0xC0) == 0x80) --end;
    name.resize(end);
  }
  // Names that start with a dot are hidden on some platforms.
  name.erase(0, std::min(name.find_first_not_of(". "), name.size()));
  name.erase(name.find_last_not_of(". ") + 1);
  if (name.empty()) return std::string(kFallback);
  return IsReservedName(name) ? "Game " + name : name;
}

StatusOr<std::string> NormalizeVirtualPath(std::string_view path) {
  if (!IsValidUtf8(path)) {
    return Status(StatusCode::kInvalidArgument,
                  "invalid path: it is not valid UTF-8");
  }
  if (path.starts_with('/')) {
    return InvalidPath(path, "it must be relative to the project");
  }
  std::string result;
  while (!path.empty()) {
    const size_t slash = path.find('/');
    const std::string_view name = path.substr(0, slash);
    path = slash == std::string_view::npos ? std::string_view()
                                           : path.substr(slash + 1);
    if (name.empty() || name == ".") continue;
    if (const auto problem = NameProblem(name)) {
      return InvalidPath(name, *problem);
    }
    if (!result.empty()) result += '/';
    result += name;
  }
  return result;
}

StatusOr<FileSystem> FileSystem::Open(const fs::path& root) {
  std::error_code error;
  fs::path canonical = fs::canonical(root, error);
  if (error) return FromError("open", Utf8FromPath(root), error);
  if (!fs::is_directory(canonical, error)) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" is not a directory", Utf8FromPath(root)));
  }
  return FileSystem(std::move(canonical));
}

StatusOr<fs::path> FileSystem::Resolve(std::string_view path) const {
  MO_ASSIGN_OR_RETURN(const std::string normalized, NormalizeVirtualPath(path));
  fs::path current = root_;
  for (const fs::path& name : PathFromUtf8(normalized)) {
    if (name.empty()) continue;
    current /= name;
    std::error_code error;
    const fs::file_type type = fs::symlink_status(current, error).type();
    if (type == fs::file_type::regular || type == fs::file_type::directory ||
        type == fs::file_type::not_found) {
      continue;
    }
    if (type == fs::file_type::none) {
      return FromError("access", normalized, error);
    }
    // A symbolic link, or a Windows junction. One with a missing target is
    // refused too, since writing through it could create a file elsewhere.
    current = fs::canonical(current, error);
    if (error) return FromError("follow the link", normalized, error);
    if (!IsWithin(current, root_)) {
      return Status(
          StatusCode::kPermissionDenied,
          std::format("\"{}\" links outside the project", normalized));
    }
  }
  return current;
}

StatusOr<bool> FileSystem::Exists(std::string_view path) const {
  MO_ASSIGN_OR_RETURN(const fs::path real, Resolve(path));
  std::error_code error;
  const bool exists = fs::exists(real, error);
  if (error) return FromError("access", path, error);
  return exists;
}

StatusOr<std::string> FileSystem::ReadFile(std::string_view path,
                                           uintmax_t max_bytes) const {
  MO_ASSIGN_OR_RETURN(const fs::path real, Resolve(path));
  std::error_code error;
  const fs::file_status status = fs::status(real, error);
  if (status.type() == fs::file_type::not_found) {
    return Status(StatusCode::kNotFound,
                  std::format("\"{}\" does not exist", path));
  }
  if (!fs::is_regular_file(status)) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" is not a file", path));
  }
  std::ifstream stream(real, std::ios::binary);
  if (!stream) {
    return Status(StatusCode::kPermissionDenied,
                  std::format("cannot open \"{}\"", path));
  }
  // Read until the end instead of trusting the reported size, because the
  // file may be growing.
  std::string content;
  std::array<char, size_t{64} * 1024> buffer;
  while (stream) {
    stream.read(buffer.data(), buffer.size());
    content.append(buffer.data(), static_cast<size_t>(stream.gcount()));
    if (content.size() > max_bytes) {
      return Status(
          StatusCode::kResourceExhausted,
          std::format("\"{}\" is larger than {} bytes", path, max_bytes));
    }
  }
  if (stream.bad()) {
    return Status(StatusCode::kUnavailable,
                  std::format("error while reading \"{}\"", path));
  }
  return content;
}

Status FileSystem::WriteFile(std::string_view path,
                             std::string_view content) const {
  MO_ASSIGN_OR_RETURN(const fs::path real, Resolve(path));
  std::error_code error;
  if (real == root_ || fs::is_directory(real, error)) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" is a directory", path));
  }
  fs::create_directories(real.parent_path(), error);
  if (error) return FromError("create the directory of", path, error);

  // In the same directory, so that the rename cannot cross file systems.
  const fs::path temporary =
      real.parent_path() / (".tmp-" + Uuid::Random().ToString());
  error = WriteNewFile(temporary, content);
  if (!error) error = ReplaceWith(temporary, real);
  if (error) {
    std::error_code ignored;
    fs::remove(temporary, ignored);
    return FromError("write", path, error);
  }
  return OkStatus();
}

Status FileSystem::RemoveFile(std::string_view path) const {
  MO_ASSIGN_OR_RETURN(const fs::path real, Resolve(path));
  std::error_code error;
  if (fs::is_directory(real, error)) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" is a directory", path));
  }
  const bool removed = fs::remove(real, error);
  if (error) return FromError("delete", path, error);
  if (!removed) {
    return Status(StatusCode::kNotFound,
                  std::format("\"{}\" does not exist", path));
  }
  return OkStatus();
}

template <typename Function>
Status FileSystem::ForEachFile(std::string_view directory,
                               const Function& visit) const {
  MO_ASSIGN_OR_RETURN(const std::string normalized,
                      NormalizeVirtualPath(directory));
  MO_ASSIGN_OR_RETURN(const fs::path real, Resolve(normalized));
  const std::string prefix = normalized.empty() ? "" : normalized + "/";
  std::error_code error;
  fs::recursive_directory_iterator entry(real, error);
  while (!error && entry != fs::recursive_directory_iterator()) {
    if (fs::is_regular_file(entry->symlink_status(error))) {
      visit(prefix + Utf8FromPath(entry->path().lexically_relative(real)),
            *entry);
    }
    if (!error) entry.increment(error);
  }
  if (error) return FromError("list", directory, error);
  return OkStatus();
}

StatusOr<std::vector<std::string>> FileSystem::ListFiles(
    std::string_view directory) const {
  std::vector<std::string> files;
  MO_RETURN_IF_ERROR(
      ForEachFile(directory, [&](std::string path, const fs::directory_entry&) {
        files.push_back(std::move(path));
      }));
  std::ranges::sort(files);
  return files;
}

StatusOr<FileStamp> FileSystem::Stamp(std::string_view path) const {
  MO_ASSIGN_OR_RETURN(const fs::path real, Resolve(path));
  std::error_code error;
  const fs::file_status status = fs::status(real, error);
  if (status.type() == fs::file_type::not_found) {
    return Status(StatusCode::kNotFound,
                  std::format("\"{}\" does not exist", path));
  }
  if (error) return FromError("access", path, error);
  // Windows gives a size for directories.
  if (!fs::is_regular_file(status)) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" is not a file", path));
  }
  FileStamp stamp;
  stamp.size = fs::file_size(real, error);
  if (!error) stamp.modified = fs::last_write_time(real, error);
  if (error) return FromError("access", path, error);
  return stamp;
}

StatusOr<std::map<std::string, FileStamp>> FileSystem::StampFiles(
    std::string_view directory) const {
  std::map<std::string, FileStamp> files;
  MO_RETURN_IF_ERROR(ForEachFile(
      directory, [&](std::string path, const fs::directory_entry& entry) {
        std::error_code error;
        FileStamp stamp;
        stamp.size = entry.file_size(error);
        if (!error) stamp.modified = entry.last_write_time(error);
        // Otherwise it was deleted a moment ago.
        if (!error) files.emplace(std::move(path), stamp);
      }));
  return files;
}

}  // namespace moengine
