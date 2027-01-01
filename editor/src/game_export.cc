#include "game_export.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <system_error>
#include <thread>
#include <utility>

#include "embedded/WindowsManifest.h"
#include "game_files.h"
#include "icons.h"
#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/uuid.h"
#include "moengine/editor/archive.h"
#include "moengine/platform/program.h"
#include "moengine/reflect/suggest.h"
#include "moengine/runtime/game_package.h"
#include "windows_resources.h"

namespace moengine {
namespace {

namespace fs = std::filesystem;

constexpr const char* kTemplateFile = "template.json";
constexpr const char* kTemplateFormat = "moengine.template";
constexpr const char* kExportFile = "export.json";
constexpr const char* kExportFormat = "moengine.export";
constexpr const char* kPlayerName = "moengine-player";
constexpr const char* kNotices = "THIRD_PARTY_NOTICES.md";
constexpr const char* kMoltenVk = "libMoltenVK.dylib";
constexpr const char* kMacIcon = "icon.icns";

constexpr const char* kWindows = "windows-x64";
constexpr const char* kLinux = "linux-x64";
constexpr const char* kMac = "macos-arm64";

constexpr std::string_view ThisPlatform() {
#ifdef _WIN32
  return kWindows;
#elif defined(__APPLE__)
  return kMac;
#else
  return kLinux;
#endif
}

Status Failed(std::string_view action, const fs::path& path,
              const std::error_code& error) {
  return Status(StatusCode::kUnavailable,
                std::format("cannot {} \"{}\": {}", action, Utf8FromPath(path),
                            error.message()));
}

// On Windows, nothing can be moved or deleted while a program has it open.
// Virus scanners do that with new files, and with programs that have just run,
// so this waits for them. `change` returns the error.
template <typename Change>
std::error_code WhenNotInUse(const Change& change) {
#ifdef _WIN32
  using Clock = std::chrono::steady_clock;
  constexpr std::chrono::seconds kPatience(10);
  const Clock::time_point begin = Clock::now();
  while (true) {
    const std::error_code error = change();
    if (error != std::errc::permission_denied ||
        Clock::now() - begin > kPatience) {
      return error;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
#else
  return change();
#endif
}

std::error_code Move(const fs::path& from, const fs::path& to) {
  return WhenNotInUse([&] {
    std::error_code error;
    fs::rename(from, to, error);
    return error;
  });
}

// A directory that is deleted in the end, unless it was moved away.
class StagingDirectory {
 public:
  static StatusOr<std::unique_ptr<StagingDirectory>> Create(
      const fs::path& parent) {
    const fs::path path =
        parent / (".export-" + Uuid::Random().ToString().substr(0, 8));
    std::error_code error;
    fs::create_directories(path, error);
    if (error) return Failed("create", path, error);
    return std::unique_ptr<StagingDirectory>(new StagingDirectory(path));
  }
  ~StagingDirectory() {
    if (keep_) return;
    [[maybe_unused]] const std::error_code ignored = WhenNotInUse([&] {
      std::error_code error;
      fs::remove_all(path_, error);
      return error;
    });
  }
  StagingDirectory(const StagingDirectory&) = delete;
  StagingDirectory& operator=(const StagingDirectory&) = delete;

  const fs::path& path() const { return path_; }
  // Does not delete it.
  void Keep() { keep_ = true; }

 private:
  explicit StagingDirectory(fs::path path) : path_(std::move(path)) {}

  const fs::path path_;
  bool keep_ = false;
};

// Reads a small JSON file that says what a directory is.
StatusOr<Json> ReadMarker(const fs::path& directory, const char* name,
                          const char* format) {
  MO_ASSIGN_OR_RETURN(const FileSystem files, FileSystem::Open(directory));
  constexpr uintmax_t kMaxBytes = uintmax_t{1} << 20;
  MO_ASSIGN_OR_RETURN(const std::string text, files.ReadFile(name, kMaxBytes));
  MO_ASSIGN_OR_RETURN(Json json, ParseJson(text));
  if (!json.is_object() || json.value("format", Json()) != format) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("{} has another format", name));
  }
  return json;
}

Status WriteText(const fs::path& path, std::string_view text) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream << text;
  stream.close();
  if (stream) return OkStatus();
  return Status(StatusCode::kUnavailable, "cannot write " + Utf8FromPath(path));
}

Status CheckTemplate(const fs::path& templates, const std::string& platform) {
  const StatusOr<Json> json =
      ReadMarker(templates / platform, kTemplateFile, kTemplateFormat);
  if (!json.ok()) {
    return Status(StatusCode::kFailedPrecondition,
                  std::format("there is no export template for {} in \"{}\"",
                              platform, Utf8FromPath(templates)));
  }
  const Json version = json->value("version", Json());
  if (version != MOENGINE_VERSION) {
    return Status(
        StatusCode::kFailedPrecondition,
        std::format("the export template for {} is from version {} of the "
                    "engine, but this is version {}",
                    platform, version.dump(), MOENGINE_VERSION));
  }
  return OkStatus();
}

// ---- What is different on each platform ------------------------------------

// Collects the files of the exported game while they are made.
class Layout {
 public:
  // `name` is the game's as a file name.
  Layout(fs::path root, fs::path player_files, std::string name,
         const ExportPlatform& platform)
      : root_(std::move(root)),
        template_(std::move(player_files)),
        name_(std::move(name)),
        platform_(platform) {}

  // Everything but the package.
  Status Assemble(const ProjectSettings& settings,
                  const std::vector<IconImage>& icon) {
    const std::string player = kPlayerName + platform_.program_ending;
    if (platform_.name == kWindows) {
      MO_RETURN_IF_ERROR(AddWindowsProgram(player, settings, icon));
      return Copy(kNotices, name_ + "/" + kNotices);
    }
    if (platform_.name == kLinux) {
      MO_RETURN_IF_ERROR(Copy(player, ProgramPath(), /*is_executable=*/true));
      // Programs for Linux cannot contain an icon. Players can use this one.
      if (!icon.empty()) {
        MO_RETURN_IF_ERROR(
            Write(name_ + "/" + name_ + ".png", icon.front().png));
      }
      return Copy(kNotices, name_ + "/" + kNotices);
    }
    const std::string contents = name_ + ".app/Contents/";
    MO_RETURN_IF_ERROR(Copy(player, ProgramPath(), /*is_executable=*/true));
    MO_RETURN_IF_ERROR(Copy(kMoltenVk, contents + "Frameworks/" + kMoltenVk));
    MO_RETURN_IF_ERROR(Copy(kNotices, contents + "Resources/" + kNotices));
    if (!icon.empty()) {
      MO_RETURN_IF_ERROR(
          Write(contents + "Resources/" + kMacIcon, EncodeIcns(icon)));
    }
    MO_RETURN_IF_ERROR(
        Write(contents + "Info.plist",
              InfoPlist(settings, MacProgramName(), !icon.empty())));
    return Write(contents + "PkgInfo", "APPL????");
  }

  // Where the package has to be written. Its directory exists.
  StatusOr<fs::path> AddPackage() {
    return Add(platform_.name == kMac
                   ? name_ + ".app/Contents/Resources/" + kGamePackageName
                   : name_ + "/" + kGamePackageName,
               /*is_executable=*/false, /*is_compressed=*/true);
  }

  // Relative to the root.
  std::string ProgramPath() const {
    return platform_.name == kMac
               ? name_ + ".app/Contents/MacOS/" + MacProgramName()
               : name_ + "/" + name_ + platform_.program_ending;
  }
  // What people start.
  std::string StartPath() const {
    return platform_.name == kMac ? name_ + ".app" : ProgramPath();
  }

  // Call this when everything else is there.
  Status Sign(const ExportOptions& options) {
    if (platform_.name == kWindows && !options.certificate.empty()) {
      return SignWindowsProgram(root_ / PathFromUtf8(ProgramPath()),
                                options.certificate, options.run_tool);
    }
    if (platform_.name == kMac && ThisPlatform() == kMac) {
      MO_RETURN_IF_ERROR(
          SignMacApp(AppPath(), options.certificate, options.run_tool));
      return AddIfThere(name_ + ".app/Contents/_CodeSignature/CodeResources");
    }
    return OkStatus();
  }
  Status Notarize(const fs::path& archive, const ExportOptions& options) {
    MO_RETURN_IF_ERROR(NotarizeMacApp(
        AppPath(), archive, options.notary_profile, options.run_tool));
    return AddIfThere(name_ + ".app/Contents/CodeResources");
  }

  Status WriteArchive(const fs::path& path) {
    std::ranges::sort(files_, {}, &ArchivedFile::name);
    return platform_.name == kLinux ? WriteTarGz(path, files_)
                                    : WriteZip(path, files_);
  }

 private:
  static std::string EscapeXml(std::string_view text) {
    std::string escaped;
    for (const char c : text) {
      if (c == '&') {
        escaped += "&amp;";
      } else if (c == '<') {
        escaped += "&lt;";
      } else if (c == '>') {
        escaped += "&gt;";
      } else if (static_cast<unsigned char>(c) >= 0x20) {
        escaped += c;
      }
    }
    return escaped;
  }

  static std::string InfoPlist(const ProjectSettings& settings,
                               const std::string& program, bool has_icon) {
    std::string text =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n<dict>\n";
    std::vector<std::pair<const char*, std::string>> entries = {
        {"CFBundleName", settings.name},
        {"CFBundleDisplayName", settings.name},
        {"CFBundleExecutable", program},
        {"CFBundleIdentifier", IdentifierOf(settings)},
        {"CFBundlePackageType", "APPL"},
        {"CFBundleShortVersionString", settings.version},
        {"CFBundleVersion", settings.version},
        {"CFBundleInfoDictionaryVersion", "6.0"},
        {"LSMinimumSystemVersion", "14.0"},
        {"LSApplicationCategoryType", "public.app-category.games"}};
    if (has_icon) entries.emplace_back("CFBundleIconFile", kMacIcon);
    for (const auto& [key, value] : entries) {
      text += std::format("  <key>{}</key>\n  <string>{}</string>\n", key,
                          EscapeXml(value));
    }
    // Otherwise, the picture would have a quarter of the pixels.
    text += "  <key>NSHighResolutionCapable</key>\n  <true/>\n";
    return text + "</dict>\n</plist>\n";
  }

  // Identifiers can only have ASCII letters, digits, dots and hyphens.
  static std::string IdentifierOf(const ProjectSettings& settings) {
    if (!settings.exporting.identifier.empty()) {
      return settings.exporting.identifier;
    }
    std::string word;
    for (const char c : settings.name) {
      const char lower =
          c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
      if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9')) {
        word += lower;
      }
    }
    if (word.empty()) word = "x" + HashContent(settings.name).ToString();
    return "game.moengine." + word.substr(0, 100);
  }

  // Nobody sees this name. With other letters, codesign would not recognize the
  // program, and the signature would be wrong.
  std::string MacProgramName() const {
    const bool is_ascii = std::ranges::all_of(
        name_, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    return is_ascii ? name_ : "Game";
  }

  fs::path AppPath() const { return root_ / PathFromUtf8(name_ + ".app"); }

  // For files that other programs have made.
  Status AddIfThere(const std::string& name) {
    std::error_code error;
    if (!fs::exists(root_ / PathFromUtf8(name), error)) return OkStatus();
    return Add(name, /*is_executable=*/false, /*is_compressed=*/false).status();
  }

  Status AddWindowsProgram(const std::string& player,
                           const ProjectSettings& settings,
                           const std::vector<IconImage>& icon) {
    MO_ASSIGN_OR_RETURN(const FileSystem files, FileSystem::Open(template_));
    MO_ASSIGN_OR_RETURN(const std::string program, files.ReadFile(player));
    const std::span<const uint8_t> manifest = embedded::kWindowsManifest;
    MO_ASSIGN_OR_RETURN(
        const std::string changed,
        SetWindowsResources(
            program,
            {.icon = icon,
             .name = settings.name,
             .version = settings.version,
             .file_name = name_ + platform_.program_ending,
             .manifest = std::string(manifest.begin(), manifest.end())}));
    MO_ASSIGN_OR_RETURN(
        const fs::path path,
        Add(ProgramPath(), /*is_executable=*/true, /*is_compressed=*/false));
    return WriteText(path, changed);
  }

  StatusOr<fs::path> Add(const std::string& name, bool is_executable,
                         bool is_compressed) {
    fs::path path = root_ / PathFromUtf8(name);
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    if (error) return Failed("create", path.parent_path(), error);
    files_.push_back({.source = path,
                      .name = name,
                      .is_executable = is_executable,
                      .is_compressed = is_compressed});
    return path;
  }

  Status Copy(const std::string& from, const std::string& to,
              bool is_executable = false) {
    MO_ASSIGN_OR_RETURN(const fs::path path, Add(to, is_executable, false));
    const fs::path source = template_ / PathFromUtf8(from);
    std::error_code error;
    fs::copy_file(source, path, error);
    if (error) return Failed("copy", source, error);
    // Templates may have been unpacked in a way that lost the permissions.
    using fs::perms;
    fs::permissions(path, is_executable ? perms(0755) : perms(0644), error);
    if (error) return Failed("change", path, error);
    return OkStatus();
  }

  Status Write(const std::string& to, std::string_view text) {
    MO_ASSIGN_OR_RETURN(const fs::path path, Add(to, false, false));
    return WriteText(path, text);
  }

  const fs::path root_;
  const fs::path template_;
  const std::string name_;
  const ExportPlatform& platform_;
  std::vector<ArchivedFile> files_;
};

// ---- The package -----------------------------------------------------------

StatusOr<GameFiles> Collect(const Project& project) {
  ProjectFiles files;
  MO_ASSIGN_OR_RETURN(files.scenes, project.ListScenes());
  for (const AssetInfo* const asset : project.assets().List()) {
    files.assets.push_back(*asset);
  }
  files.read_scene = [&](const std::string& path) {
    return project.files().ReadFile(path);
  };
  files.load_asset = [&](const AssetId& id) {
    return project.assets().Load(id);
  };
  return CollectGameFiles(files, project.settings());
}

Status WritePackage(const fs::path& path, const Project& project,
                    const GameFiles& files,
                    const std::optional<DecodedImage>& icon, JobSystem& jobs) {
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<GamePackageWriter> writer,
                      GamePackageWriter::Create(path));
  if (icon) MO_RETURN_IF_ERROR(writer->AddIcon(EncodeWindowIcon(*icon)));
  for (const auto& [name, text] : files.scenes) {
    MO_RETURN_IF_ERROR(writer->AddScene(name, text));
  }
  // Compresses some at a time, so that not all are in memory. The order is
  // always the same.
  const size_t batch =
      static_cast<size_t>(std::max(jobs.worker_count(), 1)) * 2;
  for (size_t begin = 0; begin < files.assets.size(); begin += batch) {
    const size_t count = std::min(batch, files.assets.size() - begin);
    std::vector<StatusOr<PackedContent>> packed(
        count, Status(StatusCode::kInternal, "not packed"));
    std::vector<JobSystem::Handle> handles;
    handles.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      handles.push_back(jobs.Submit([&, i] {
        const StatusOr<std::string> file =
            project.assets().Load(files.assets[begin + i].id);
        packed[i] = file.ok() ? PackContent(*file) : file.status();
      }));
    }
    for (const JobSystem::Handle& handle : handles) jobs.Wait(handle);
    for (size_t i = 0; i < count; ++i) {
      const AssetRef& asset = files.assets[begin + i];
      if (!packed[i].ok()) return packed[i].status().WithContext(asset.path);
      MO_RETURN_IF_ERROR(writer->AddAsset(asset, *packed[i]));
    }
  }
  return writer->Finish(project.settings());
}

StatusOr<std::optional<DecodedImage>> ReadIcon(const Project& project) {
  const std::string& path = project.settings().exporting.icon;
  if (path.empty()) return std::optional<DecodedImage>();
  const auto read = [&]() -> StatusOr<DecodedImage> {
    MO_ASSIGN_OR_RETURN(const std::string file, project.files().ReadFile(path));
    return DecodeIcon(file);
  };
  StatusOr<DecodedImage> image = read();
  if (!image.ok()) return image.status().WithContext("the icon " + path);
  return std::optional<DecodedImage>(*std::move(image));
}

// What cannot work is better said before doing everything else.
Status CheckSigning(const ExportOptions& options) {
  const std::string& platform = options.platform.name;
  const auto invalid = [](const std::string& message) {
    return Status(StatusCode::kInvalidArgument, message);
  };
  if (options.certificate.empty()) {
    if (options.notary_profile.empty()) return OkStatus();
    return invalid(
        "only games that are signed with a certificate can be "
        "notarized");
  }
  if (platform == kLinux) return invalid("games for Linux are not signed");
  if (!options.platform.is_this) {
    return invalid(std::format("games for {} can only be signed on that system",
                               platform));
  }
  if (!options.notary_profile.empty() && platform != kMac) {
    return invalid("only games for macOS can be notarized");
  }
  return OkStatus();
}

// Messages of the player that are at least warnings.
void ReadLog(const fs::path& path, ExportTest& test) {
  constexpr size_t kMaxMessages = 20;
  std::ifstream stream(path, std::ios::binary);
  std::string line;
  while (std::getline(stream, line)) {
    const StatusOr<Json> entry = ParseJson(line);
    if (!entry.ok() || !entry->is_object()) continue;
    const Json level = entry->value("level", Json());
    std::vector<std::string>* const messages = level == "error" ? &test.errors
                                               : level == "warning"
                                                   ? &test.warnings
                                                   : nullptr;
    const Json message = entry->value("message", Json());
    if (!messages || !message.is_string()) continue;
    std::string text = message.get<std::string>();
    // Scripts often repeat theirs in each frame.
    if (messages->size() < kMaxMessages &&
        std::ranges::find(*messages, text) == messages->end()) {
      messages->push_back(std::move(text));
    }
  }
}

}  // namespace

const std::vector<ExportPlatform>& ExportPlatforms() {
  static const std::vector<ExportPlatform> platforms = {
      {.name = kWindows,
       .program_ending = ".exe",
       .is_this = ThisPlatform() == kWindows},
      {.name = kLinux,
       .program_ending = "",
       .is_this = ThisPlatform() == kLinux},
      {.name = kMac, .program_ending = "", .is_this = ThisPlatform() == kMac}};
  return platforms;
}

StatusOr<ExportPlatform> FindExportPlatform(std::string_view name) {
  std::vector<std::string_view> names;
  for (const ExportPlatform& platform : ExportPlatforms()) {
    if (name.empty() ? platform.is_this : platform.name == name) {
      return platform;
    }
    names.push_back(platform.name);
  }
  return Status(StatusCode::kInvalidArgument,
                std::format("there is no platform \"{}\"; use {}, {} or {}",
                            name, names[0], names[1], names[2]));
}

std::vector<std::string> AvailableTemplates(const fs::path& templates) {
  std::vector<std::string> names;
  for (const ExportPlatform& platform : ExportPlatforms()) {
    if (CheckTemplate(templates, platform.name).ok()) {
      names.push_back(platform.name);
    }
  }
  return names;
}

StatusOr<ExportedGame> ExportGame(const ExportOptions& options) {
  const Project& project = *options.project;
  const ProjectSettings& settings = project.settings();
  const ExportPlatform& platform = options.platform;
  MO_RETURN_IF_ERROR(CheckTemplate(options.templates, platform.name));
  MO_RETURN_IF_ERROR(CheckSigning(options));
  MO_ASSIGN_OR_RETURN(const GameFiles files, Collect(project));
  MO_ASSIGN_OR_RETURN(const std::optional<DecodedImage> icon,
                      ReadIcon(project));
  std::vector<IconImage> icon_images;
  if (icon) {
    MO_ASSIGN_OR_RETURN(icon_images, MakeIcon(*icon));
  }

  MO_ASSIGN_OR_RETURN(const std::unique_ptr<StagingDirectory> staging,
                      StagingDirectory::Create(options.directory));
  const std::string name = FileNameFor(settings.name);
  Layout layout(staging->path(), options.templates / platform.name, name,
                platform);
  MO_RETURN_IF_ERROR(layout.Assemble(settings, icon_images));
  MO_ASSIGN_OR_RETURN(const fs::path package, layout.AddPackage());
  MO_RETURN_IF_ERROR(
      WritePackage(package, project, files, icon, *options.jobs));
  MO_RETURN_IF_ERROR(layout.Sign(options));

  const std::string archive =
      FileNameFor(
          std::format("{}-{}-{}", name, settings.version, platform.name)) +
      (platform.name == kLinux ? ".tar.gz" : ".zip");
  const fs::path archive_path = staging->path() / PathFromUtf8(archive);
  MO_RETURN_IF_ERROR(layout.WriteArchive(archive_path));
  MO_ASSIGN_OR_RETURN(const std::string marker,
                      WriteJson({{"format", kExportFormat},
                                 {"name", settings.name},
                                 {"version", settings.version},
                                 {"platform", platform.name},
                                 {"program", layout.ProgramPath()}},
                                JsonStyle::kPretty));
  MO_RETURN_IF_ERROR(WriteText(staging->path() / kExportFile, marker));

  ExportedGame game;
  for (const std::string& path : files.not_found) {
    game.warnings.push_back(std::format(
        "\"always_include\" has \"{}\", but there is nothing there", path));
  }
  if (options.test && platform.is_this) {
    constexpr int kFrames = 120;
    MO_ASSIGN_OR_RETURN(
        const ExportTest test,
        TestExportedGame(staging->path(), kFrames, std::chrono::minutes(2)));
    if (!test.passed) {
      std::string message = "the exported game does not work";
      for (const std::string& error : test.errors) message += "\n  " + error;
      return Status(StatusCode::kFailedPrecondition, message);
    }
    std::ranges::copy(test.warnings, std::back_inserter(game.warnings));
    game.was_tested = true;
  }

  if (!options.notary_profile.empty()) {
    MO_RETURN_IF_ERROR(layout.Notarize(archive_path, options));
    MO_RETURN_IF_ERROR(layout.WriteArchive(archive_path));
  }
  if (platform.name == kMac && ThisPlatform() != kMac) {
    game.warnings.emplace_back(
        "macOS may refuse to start the game, because only a Mac can sign it; "
        "export it on a Mac to distribute it");
  }

  const fs::path result = options.directory / platform.name;
  MO_RETURN_IF_ERROR(ReplaceExport(staging->path(), result));
  game.program = result / PathFromUtf8(layout.StartPath());
  game.archive = result / PathFromUtf8(archive);
  std::error_code error;
  game.archive_bytes = fs::file_size(game.archive, error);
  if (error) return Failed("read", game.archive, error);
  for (const auto& [path, text] : files.scenes) game.scenes.push_back(path);
  game.asset_count = files.assets.size();
  game.left_out = files.left_out;
  return game;
}

Status ReplaceExport(const fs::path& from, const fs::path& to) {
  std::error_code ignored;
  if (!fs::exists(to, ignored)) {
    const std::error_code error = Move(from, to);
    return error ? Failed("create", to, error) : OkStatus();
  }
  const bool is_empty =
      fs::is_directory(to, ignored) && fs::is_empty(to, ignored);
  if (!is_empty && !ReadMarker(to, kExportFile, kExportFormat).ok()) {
    return Status(StatusCode::kAlreadyExists,
                  std::format("\"{}\" exists, but is not an exported game",
                              Utf8FromPath(to)));
  }
  // The old one is only deleted when the new one is in its place.
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<StagingDirectory> temporary,
                      StagingDirectory::Create(to.parent_path()));
  const fs::path old = temporary->path() / "old";
  if (const std::error_code error = Move(to, old)) {
    return Status(
        StatusCode::kUnavailable,
        std::format("cannot replace \"{}\": {} If the exported game is "
                    "running, close it.",
                    Utf8FromPath(to), error.message()));
  }
  if (const std::error_code error = Move(from, to)) {
    if (const std::error_code stuck = Move(old, to)) {
      temporary->Keep();
      return Status(
          StatusCode::kUnavailable,
          std::format("cannot create \"{}\": {} The last export is now "
                      "in \"{}\"",
                      Utf8FromPath(to), stuck.message(), Utf8FromPath(old)));
    }
    return Failed("replace", to, error);
  }
  return OkStatus();
}

StatusOr<ExportTest> TestExportedGame(const fs::path& directory, int frames,
                                      std::chrono::milliseconds time_limit) {
  const StatusOr<Json> marker =
      ReadMarker(directory, kExportFile, kExportFormat);
  if (!marker.ok()) {
    return Status(StatusCode::kNotFound,
                  std::format("there is no exported game in \"{}\"",
                              Utf8FromPath(directory)));
  }
  if (marker->value("platform", Json()) != Json(ThisPlatform())) {
    return Status(StatusCode::kFailedPrecondition,
                  "the exported game is for another platform");
  }
  const Json program = marker->value("program", Json());
  if (!program.is_string()) {
    return Status(StatusCode::kDataLoss, "export.json is damaged");
  }
  // Inside of the directory, whatever the file says.
  MO_ASSIGN_OR_RETURN(const FileSystem files, FileSystem::Open(directory));
  MO_ASSIGN_OR_RETURN(const fs::path path,
                      files.Resolve(program.get_ref<const std::string&>()));

  MO_ASSIGN_OR_RETURN(const std::unique_ptr<StagingDirectory> temporary,
                      StagingDirectory::Create(directory));
  const fs::path log = temporary->path() / "game.log";
  const std::vector<std::string> arguments = {"--headless", "--frames",
                                              std::to_string(frames), "--log",
                                              Utf8FromPath(log)};
  const StatusOr<int> code =
      RunProgram(Utf8FromPath(path), arguments, time_limit);
  ExportTest test;
  ReadLog(log, test);
  if (!code.ok()) {
    // It crashed, hung, or cannot be started.
    test.errors.push_back(code.status().message());
    return test;
  }
  test.passed = *code == 0;
  if (!test.passed && test.errors.empty()) {
    test.errors.push_back(std::format("it ended with the code {}", *code));
  }
  return test;
}

}  // namespace moengine
