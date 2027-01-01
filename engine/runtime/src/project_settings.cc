#include "moengine/runtime/project_settings.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/reflect/suggest.h"

namespace moengine {
namespace {

constexpr const char* kFormat = "moengine.project";

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

Status CheckFields(const Json& json, std::string_view what,
                   std::initializer_list<std::string_view> names) {
  if (!json.is_object()) {
    return Invalid(std::format("{} must be an object", what));
  }
  for (const auto& [name, value] : json.items()) {
    if (std::ranges::find(names, name) == names.end()) {
      return Invalid(std::format(
          "{} has no field \"{}\"{}", what, name,
          DidYouMean(name, std::span(names.begin(), names.size()))));
    }
  }
  return OkStatus();
}

Status ReadText(const Json& json, const char* name, std::string& text) {
  if (!json.contains(name)) return OkStatus();
  if (!json[name].is_string()) {
    return Invalid(std::format("\"{}\" must be a string", name));
  }
  text = json[name].get<std::string>();
  return OkStatus();
}

StatusOr<Vec3> ReadGravity(const Json& json) {
  if (!json.is_array() || json.size() != 3) {
    return Invalid("\"gravity\" must be a list of 3 numbers");
  }
  Vec3 gravity;
  for (int i = 0; i < 3; ++i) {
    const Json& number = json[static_cast<size_t>(i)];
    if (!number.is_number()) {
      return Invalid("\"gravity\" must be a list of 3 numbers");
    }
    gravity[i] = number.get<float>();
    if (!std::isfinite(gravity[i])) return Invalid("\"gravity\" is too large");
  }
  return gravity;
}

StatusOr<int> ReadLayer(const Json& json, const PhysicsLayers& layers) {
  if (!json.is_string()) return Invalid("layers must be given by name");
  return layers.Find(json.get_ref<const std::string&>());
}

Status ReadPhysics(const Json& json, ProjectSettings& settings) {
  MO_RETURN_IF_ERROR(
      CheckFields(json, "\"physics\"", {"gravity", "layers", "no_collision"}));
  if (json.contains("gravity")) {
    MO_ASSIGN_OR_RETURN(settings.gravity, ReadGravity(json["gravity"]));
  }
  if (json.contains("layers")) {
    if (!json["layers"].is_array()) return Invalid("\"layers\" must be a list");
    for (const Json& name : json["layers"]) {
      if (!name.is_string()) return Invalid("names of layers must be strings");
      MO_RETURN_IF_ERROR(
          settings.layers.Add(name.get_ref<const std::string&>()));
    }
  }
  if (json.contains("no_collision")) {
    if (!json["no_collision"].is_array()) {
      return Invalid("\"no_collision\" must be a list");
    }
    for (const Json& pair : json["no_collision"]) {
      if (!pair.is_array() || pair.size() != 2) {
        return Invalid("\"no_collision\" must have pairs of layers");
      }
      MO_ASSIGN_OR_RETURN(const int a, ReadLayer(pair[0], settings.layers));
      MO_ASSIGN_OR_RETURN(const int b, ReadLayer(pair[1], settings.layers));
      settings.layers.SetCollision(a, b, false);
    }
  }
  return OkStatus();
}

Status ReadWindow(const Json& json, WindowSettings& window) {
  MO_RETURN_IF_ERROR(CheckFields(json, "\"window\"", {"size", "fullscreen"}));
  if (json.contains("size")) {
    constexpr int kMin = 64;
    constexpr int kMax = 16'384;
    const Json& size = json["size"];
    const auto is_length = [](const Json& number) {
      return number.is_number_integer() && number >= kMin && number <= kMax;
    };
    if (!size.is_array() || size.size() != 2 ||
        !std::ranges::all_of(size, is_length)) {
      return Invalid(std::format(
          "\"size\" must be a list of 2 whole numbers from {} to {}", kMin,
          kMax));
    }
    window.size = {.width = size[0].get<int>(), .height = size[1].get<int>()};
  }
  if (json.contains("fullscreen")) {
    if (!json["fullscreen"].is_boolean()) {
      return Invalid("\"fullscreen\" must be true or false");
    }
    window.fullscreen = json["fullscreen"].get<bool>();
  }
  return OkStatus();
}

// What Apple allows, with at least two parts.
bool IsIdentifier(std::string_view text) {
  const auto is_allowed = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.';
  };
  return std::ranges::all_of(text, is_allowed) && text.size() <= 155 &&
         text.find('.') != std::string_view::npos && !text.starts_with('.') &&
         !text.ends_with('.') && text.find("..") == std::string_view::npos;
}

Status ReadExport(const Json& json, ExportSettings& exporting) {
  MO_RETURN_IF_ERROR(CheckFields(json, "\"export\"",
                                 {"icon", "identifier", "always_include"}));
  MO_RETURN_IF_ERROR(ReadText(json, "icon", exporting.icon));
  MO_RETURN_IF_ERROR(ReadText(json, "identifier", exporting.identifier));
  if (!exporting.identifier.empty() && !IsIdentifier(exporting.identifier)) {
    return Invalid(
        "\"identifier\" must be like \"com.example.tetris\", with letters, "
        "digits, dots and hyphens");
  }
  if (!json.contains("always_include")) return OkStatus();
  if (!json["always_include"].is_array()) {
    return Invalid("\"always_include\" must be a list");
  }
  for (const Json& path : json["always_include"]) {
    if (!path.is_string() || path.get_ref<const std::string&>().empty()) {
      return Invalid("\"always_include\" must have paths");
    }
    exporting.always_include.push_back(path.get<std::string>());
  }
  return OkStatus();
}

}  // namespace

StatusOr<ProjectSettings> ReadProjectSettings(std::string_view text) {
  MO_ASSIGN_OR_RETURN(const Json json, ParseJson(text));
  MO_RETURN_IF_ERROR(CheckFields(json, "the project",
                                 {"format", "name", "version", "start_scene",
                                  "input", "physics", "window", "export"}));
  if (!json.contains("format") || json["format"] != kFormat) {
    return Invalid(std::format("\"format\" must be \"{}\"", kFormat));
  }
  ProjectSettings settings;
  settings.name.clear();
  MO_RETURN_IF_ERROR(ReadText(json, "name", settings.name));
  if (settings.name.empty()) return Invalid("\"name\" is missing");
  MO_RETURN_IF_ERROR(ReadText(json, "version", settings.version));
  MO_RETURN_IF_ERROR(ReadText(json, "start_scene", settings.start_scene));
  if (json.contains("input")) {
    StatusOr<InputMap> input = ReadInputMap(json["input"]);
    MO_RETURN_IF_ERROR(input.status().WithContext("input"));
    settings.input = *std::move(input);
  }
  if (json.contains("physics")) {
    MO_RETURN_IF_ERROR(
        ReadPhysics(json["physics"], settings).WithContext("physics"));
  }
  if (json.contains("window")) {
    MO_RETURN_IF_ERROR(
        ReadWindow(json["window"], settings.window).WithContext("window"));
  }
  if (json.contains("export")) {
    MO_RETURN_IF_ERROR(
        ReadExport(json["export"], settings.exporting).WithContext("export"));
  }
  return settings;
}

StatusOr<std::string> WriteProjectSettings(const ProjectSettings& settings) {
  Json layers = Json::array();
  Json pairs = Json::array();
  const std::span<const std::string> names = settings.layers.names();
  for (size_t a = 0; a < names.size(); ++a) {
    if (a > 0) layers.push_back(names[a]);
    for (size_t b = a; b < names.size(); ++b) {
      if (!settings.layers.Collide(static_cast<int>(a), static_cast<int>(b))) {
        pairs.push_back(Json::array({names[a], names[b]}));
      }
    }
  }
  const Vec3& gravity = settings.gravity;
  return WriteJson(
      {{"format", kFormat},
       {"name", settings.name},
       {"version", settings.version},
       {"start_scene", settings.start_scene},
       {"input", WriteInputMap(settings.input)},
       {"physics",
        {{"gravity", Json::array({gravity.x, gravity.y, gravity.z})},
         {"layers", std::move(layers)},
         {"no_collision", std::move(pairs)}}},
       {"window",
        {{"size", Json::array({settings.window.size.width,
                               settings.window.size.height})},
         {"fullscreen", settings.window.fullscreen}}},
       {"export",
        {{"icon", settings.exporting.icon},
         {"identifier", settings.exporting.identifier},
         {"always_include", settings.exporting.always_include}}}},
      JsonStyle::kPretty);
}

}  // namespace moengine
