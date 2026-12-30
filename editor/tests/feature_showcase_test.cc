// Plays tests/projects/feature_showcase, whose scripts check everything that
// scripts can use, and makes sure that nothing is left out.
//
// To store files as the editor would, and references by their path, run it with
// MOENGINE_UPDATE_GOLDENS=1.

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "image.h"
#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/editor/engine_importers.h"
#include "moengine/reflect/fields.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using testing::IsEmpty;

constexpr auto kAreas = std::to_array<const char*>(
    {"rendering", "physics", "audio", "scripting", "prefabs", "ui"});
constexpr Vec2 kScreen(1280, 720);

class AllEntries : public LogSink {
 public:
  void Write(const LogEntry& entry) override {
    const std::scoped_lock lock(mutex_);
    entries_.push_back(entry);
  }
  // Those since the last call.
  std::vector<LogEntry> Take() {
    const std::scoped_lock lock(mutex_);
    return std::exchange(entries_, {});
  }

 private:
  std::mutex mutex_;
  std::vector<LogEntry> entries_;
};

class FeatureShowcaseTest : public testing::Test {
 protected:
  FeatureShowcaseTest() {
    logger_.AddSink(log_);
    RegisterEngineComponents(components_);
    // Importing writes to the project, which must not change.
    std::filesystem::copy(MOENGINE_SHOWCASE_DIRECTORY, dir_.path() / "project",
                          std::filesystem::copy_options::recursive);
    files_ = std::make_unique<FileSystem>(
        *FileSystem::Open(dir_.path() / "project"));
    pipeline_ = std::make_unique<AssetPipeline>(*files_);
    AddEngineImporters(*pipeline_, components_);
    const auto report = pipeline_->Refresh();
    EXPECT_EQ(report.status(), OkStatus());
    for (const AssetProblem& problem : report->problems) {
      ADD_FAILURE() << problem.path << ": " << problem.message;
    }
    assets_.SetAssets(AssetsOf(*pipeline_));
  }

  static std::vector<AssetRef> AssetsOf(const AssetPipeline& pipeline) {
    std::vector<AssetRef> assets;
    for (const AssetInfo* asset : pipeline.List()) {
      assets.push_back({.id = asset->id, .path = asset->path});
    }
    return assets;
  }

  std::unique_ptr<Game> MakeGame(RenderSystem::Draw draw) {
    const auto settings =
        ReadProjectSettings(*files_->ReadFile("project.json"));
    EXPECT_EQ(settings.status(), OkStatus());
    return std::make_unique<Game>(Game::Options{
        .components = &components_,
        .logger = &logger_,
        .assets = &assets_,
        .jobs = &jobs_,
        .user_files = &user_files_,
        .read_scene =
            [this](std::string_view path) { return files_->ReadFile(path); },
        .settings = *settings,
        .window = {
            .size = [] { return kScreen; },
            .set_cursor_locked =
                [this](bool locked) {
                  window_.insert(locked ? "locked" : "free");
                },
            .set_title =
                [this](const std::string& title) { window_.insert(title); },
            .set_fullscreen =
                [this](bool on) { window_.insert(on ? "full" : "small"); }},
        .draw = std::move(draw)});
  }

  Logger logger_;
  const std::shared_ptr<AllEntries> log_ = std::make_shared<AllEntries>();
  TempDir dir_;
  TempDir user_dir_;
  FileSystem user_files_ = *FileSystem::Open(user_dir_.path());
  JobSystem jobs_{2};
  ComponentRegistry components_;
  std::unique_ptr<FileSystem> files_;
  std::unique_ptr<AssetPipeline> pipeline_;
  AssetStore assets_{logger_, &jobs_,
                     [this](const AssetId& id) { return pipeline_->Load(id); }};
  std::set<std::string> window_;
};

// ---- Playing ---------------------------------------------------------------

class Player {
 public:
  // Plays with `frame_time` between two frames, or steps if it is 0.
  Player(Game& game, AssetStore& assets, AllEntries& log, Duration frame_time)
      : game_(game), assets_(assets), log_(log), frame_time_(frame_time) {}

  // One frame, after which it does what the scripts ask for.
  void Play() {
    if (frame_time_ == Duration(0)) {
      ASSERT_EQ(game_.Step(1), OkStatus());
    } else {
      assets_.Update(/*wait=*/true);  // So that nothing depends on timing.
      ASSERT_EQ(game_.Tick(frame_time_), OkStatus());
    }
    for (const LogEntry& entry : log_.Take()) Read(entry);
    if (const int voices = game_.mixer().active_voices(); voices > 0) {
      played_ = true;
    }
    if (game_.mixer().bus_volume(AudioBus::kMusic) == 0.25f) quiet_ = true;
  }

  void Press(Button button, bool down = true) {
    ASSERT_EQ(game_.input().Handle(ButtonEvent{.button = button, .down = down}),
              OkStatus());
  }
  void Tap(Button button) {
    Press(button);
    Press(button, false);
  }

  bool Finished(const std::string& scene) const {
    return done_.contains(scene);
  }
  bool played() const { return played_; }
  bool quiet() const { return quiet_; }
  // By name, and by message.
  const std::set<std::string>& passed() const { return passed_; }
  const std::vector<std::string>& problems() const { return problems_; }

 private:
  void Read(const LogEntry& entry) {
    const std::string_view message = entry.message;
    if (message.starts_with("PASS ")) {
      passed_.emplace(message.substr(5));
    } else if (message.starts_with("DONE ")) {
      done_.emplace(message.substr(5));
    } else if (message.starts_with("ASK ")) {
      Do(std::string(message.substr(4)));
    } else if (message == "an information") {
      if (entry.level == LogLevel::kInfo) passed_.insert("Log.info");
    } else if (message == "a warning") {
      if (entry.level == LogLevel::kWarning) passed_.insert("Log.warn");
    } else if (message == "an error on purpose") {
      if (entry.level == LogLevel::kError) passed_.insert("Log.error");
    } else if (entry.level >= LogLevel::kWarning) {
      problems_.emplace_back(message);
    }
  }

  void Do(const std::string& prompt) {
    const std::map<std::string, std::function<void()>> actions = {
        {"Press and hold Space", [&] { Press(Button::kSpace); }},
        {"Release Space", [&] { Press(Button::kSpace, false); }},
        {"Hold A", [&] { Press(Button::kA); }},
        {"Release A and hold D",
         [&] {
           Press(Button::kA, false);
           Press(Button::kD);
         }},
        {"Release D", [&] { Press(Button::kD, false); }},
        {"Move the mouse", [&] { MoveMouse({20, 30}); }},
        {"Turn the mouse wheel",
         [&] {
           ASSERT_EQ(game_.input().Handle(ScrollEvent{.delta = Vec2(0, 1)}),
                     OkStatus());
         }},
        {"Move the mouse over the button",
         [&] { MoveMouse(kScreen / 2.0f + Vec2(0, 40)); }},
        {"Click the button", [&] { Tap(Button::kMouseLeft); }},
    };
    const auto it = actions.find(prompt);
    ASSERT_TRUE(it != actions.end()) << prompt;
    it->second();
  }

  void MoveMouse(const Vec2& position) {
    ASSERT_EQ(game_.input().Handle(
                  MouseMoveEvent{.position = position, .delta = Vec2(5, 5)}),
              OkStatus());
  }

  Game& game_;
  AssetStore& assets_;
  AllEntries& log_;
  const Duration frame_time_;
  std::set<std::string> passed_;
  std::set<std::string> done_;
  std::vector<std::string> problems_;
  bool played_ = false;
  bool quiet_ = false;
};

// ---- Completeness ----------------------------------------------------------

std::vector<std::string> NamesForScripts(const FunctionRegistry& functions) {
  std::vector<std::string> names = {"on_start",          "on_update",
                                    "on_fixed_update",   "on_collision_enter",
                                    "on_collision_exit", "on_trigger_enter",
                                    "on_trigger_exit",   "on_destroy"};
  for (const auto& [name, info] : functions.functions()) names.push_back(name);
  for (const auto& [name, info] : functions.properties()) names.push_back(name);
  for (const auto& [name, info] : functions.constants()) names.push_back(name);
  return names;
}

// Adds "Component.field" for each field of a struct, and those of structs
// inside it.
void AddFields(const std::string& prefix, const StructInfo& type,
               std::set<std::string>& fields);

void AddFields(const std::string& name, const TypeInfo& type,
               std::set<std::string>& fields) {
  if (type.element) return AddFields(name, *type.element, fields);
  if (type.structure) AddFields(name, *type.structure, fields);
}

void AddFields(const std::string& prefix, const StructInfo& type,
               std::set<std::string>& fields) {
  for (const FieldInfo& field : type.fields) {
    const std::string name = prefix + "." + field.name;
    fields.insert(name);
    AddFields(name, *field.type, fields);
  }
}

// Removes the fields that a file sets.
void RemoveFields(const std::string& prefix, const Json& json,
                  std::set<std::string>& fields) {
  if (json.is_array()) {
    for (const Json& element : json) RemoveFields(prefix, element, fields);
  }
  if (!json.is_object()) return;
  for (const auto& [key, value] : json.items()) {
    const std::string name = std::format("{}.{}", prefix, key);
    fields.erase(name);
    RemoveFields(name, value, fields);
  }
}

class FeatureShowcasePlayTest
    : public FeatureShowcaseTest,
      public testing::WithParamInterface<std::chrono::milliseconds> {};

INSTANTIATE_TEST_SUITE_P(FrameTimes, FeatureShowcasePlayTest,
                         testing::Values(std::chrono::milliseconds(0),
                                         std::chrono::milliseconds(7),
                                         std::chrono::milliseconds(40)));

TEST_P(FeatureShowcasePlayTest, EverythingWorks) {
  const std::unique_ptr<Game> game = MakeGame(nullptr);
  Player player(*game, assets_, *log_, GetParam());
  ASSERT_EQ(game->LoadScene("scenes/hub"), OkStatus());
  player.Play();
  for (size_t i = 0; i < kAreas.size(); ++i) {
    const std::string scene =
        std::string("scenes/") + kAreas.at(i) + ".scene.json";
    player.Tap(static_cast<Button>(static_cast<size_t>(Button::k1) + i));
    player.Play();
    ASSERT_EQ(game->scene_path(), scene);
    for (int frame = 0; frame < 3000 && !player.Finished(scene); ++frame) {
      player.Play();
    }
    EXPECT_TRUE(player.Finished(scene)) << scene;
    player.Tap(Button::kEscape);
    player.Play();
    ASSERT_EQ(game->scene_path(), "scenes/hub.scene.json");
    player.Play();
  }
  EXPECT_FALSE(game->has_quit());
  player.Tap(Button::kQ);
  player.Play();
  EXPECT_THAT(player.problems(), IsEmpty());

  // What scripts cannot see.
  std::set<std::string> passed = player.passed();
  if (game->has_quit()) passed.insert("App.quit");
  if (window_.contains("moengine showcase")) {
    passed.insert("App.set_window_title");
  }
  if (window_.contains("full") && window_.contains("small")) {
    passed.insert("App.set_fullscreen");
  }
  if (window_.contains("locked") && window_.contains("free")) {
    passed.insert("Input.set_cursor_locked");
  }
  if (player.quiet()) passed.insert("Audio.set_bus_volume");
  if (!player.played()) passed.erase("Audio.play");

  std::vector<std::string> not_checked;
  for (const std::string& name :
       NamesForScripts(std::as_const(game->scripts()).functions())) {
    if (passed.erase(name) == 0) not_checked.push_back(name);
  }
  EXPECT_THAT(not_checked, IsEmpty()) << "Add checks to the feature showcase.";
  EXPECT_THAT(passed, IsEmpty()) << "These do not exist.";
}

TEST_F(FeatureShowcaseTest, UsesAllFieldsOfComponents) {
  std::set<std::string> missing;
  for (const auto& [name, type] : components_.types().components()) {
    missing.insert(name);
    AddFields(name, *type, missing);
  }
  // Stored beside the components.
  missing.erase("Name");
  missing.erase("Name.name");
  const auto paths = files_->ListFiles("");
  ASSERT_EQ(paths.status(), OkStatus());
  for (const std::string& path : *paths) {
    if (!path.ends_with(".scene.json") && !path.ends_with(".prefab.json")) {
      continue;
    }
    const auto json = ParseJson(*files_->ReadFile(path));
    ASSERT_EQ(json.status(), OkStatus());
    for (const Json& entity : (*json)["entities"]) {
      if (entity.contains("tags")) missing.erase("Name.tags");
      for (const auto& [name, component] : entity["components"].items()) {
        missing.erase(name);
        RemoveFields(name, component, missing);
      }
    }
  }
  EXPECT_THAT(missing, IsEmpty()) << "Set them in a scene of the showcase.";
}

// ---- Files -----------------------------------------------------------------

// Gives references the ID that belongs to their path. For files that were
// written by hand.
void SetIds(Json& json, const std::map<std::string, AssetId>& ids) {
  if (json.is_object() && json.size() == 2 && json.contains("id") &&
      json.contains("path")) {
    const auto it = ids.find(json["path"].get<std::string>());
    ASSERT_TRUE(it != ids.end()) << json["path"];
    json["id"] = it->second.ToString();
    return;
  }
  for (Json& element : json) {
    // A number would contain itself.
    if (element.is_structured()) SetIds(element, ids);
  }
}

TEST_F(FeatureShowcaseTest, FilesAreAsTheEditorSavesThem) {
  const bool update = std::getenv("MOENGINE_UPDATE_GOLDENS") != nullptr;
  const FileSystem source = *FileSystem::Open(MOENGINE_SHOWCASE_DIRECTORY);
  std::map<std::string, AssetId> ids;
  for (const AssetInfo* asset : pipeline_->List()) ids[asset->path] = asset->id;

  const auto paths = files_->ListFiles("");
  ASSERT_EQ(paths.status(), OkStatus());
  PrefabLibrary prefabs(components_, [&](const AssetRef& asset) {
    return files_->ReadFile("assets/" + asset.path);
  });
  // Prefabs come first, since "assets" does.
  for (const std::string& path : *paths) {
    if (path.starts_with(".moengine/")) continue;
    if (path.ends_with(".meta")) {
      const bool is_there = *source.Exists(path);
      if (!is_there && update) {
        ASSERT_EQ(source.WriteFile(path, *files_->ReadFile(path)), OkStatus());
      } else {
        EXPECT_TRUE(is_there) << path;
      }
    }
    if (!path.ends_with(".json") || path == "project.json") continue;
    const std::string text = *files_->ReadFile(path);
    Json json = *ParseJson(text);
    SetIds(json, ids);
    StatusOr<std::string> saved = WriteJson(json, JsonStyle::kPretty);
    if (path.ends_with(".scene.json")) {
      const auto loaded = ParseScene(components_, *saved, &prefabs);
      ASSERT_EQ(loaded.status(), OkStatus()) << path;
      EXPECT_THAT(loaded->warnings, IsEmpty()) << path;
      saved = WriteScene(*loaded->scene);
    } else if (path.ends_with(".prefab.json")) {
      const auto prefab = ParsePrefab(components_, *saved, &prefabs);
      ASSERT_EQ(prefab.status(), OkStatus()) << path;
      EXPECT_THAT(prefab->warnings, IsEmpty()) << path;
      saved = WritePrefab(*prefab->scene);
    }
    ASSERT_EQ(saved.status(), OkStatus()) << path;
    if (update) {
      ASSERT_EQ(source.WriteFile(path, *saved), OkStatus());
      ASSERT_EQ(files_->WriteFile(path, *saved), OkStatus());
    } else {
      EXPECT_EQ(text, *saved) << path;
    }
  }
}

// ---- Pictures --------------------------------------------------------------

TEST_F(FeatureShowcaseTest, LooksAsExpected) {
  auto renderer = CreateTestRenderer(
      {.logger = &logger_,
       .load_asset = [this](const AssetId& id) { return pipeline_->Load(id); },
       .enable_validation = true});
  MO_SKIP_WITHOUT_GPU(renderer.status());
  for (const char* const area : {"hub", "rendering", "ui"}) {
    RenderScene drawn;
    const std::unique_ptr<Game> game = MakeGame([&](const RenderScene& scene) {
      drawn = scene;
      return OkStatus();
    });
    ASSERT_EQ(game->LoadScene(std::string("scenes/") + area), OkStatus());
    // The number of checks would change the picture.
    Scene& scene = game->engine().scene();
    for (const Entity entity : scene.Roots()) {
      if (scene.TryGet<Name>(entity)->name == "checks") scene.Destroy(entity);
    }
    ASSERT_EQ(game->Step(1), OkStatus());
    const auto image = (*renderer)->RenderImage(drawn, 1280, 720);
    ASSERT_EQ(image.status(), OkStatus());
    ExpectMatchesGolden(Image{.width = static_cast<int>(image->width),
                              .height = static_cast<int>(image->height),
                              .pixels = image->pixels},
                        (std::string("showcase/") + area).c_str());
  }
  EXPECT_EQ((*renderer)->problem_count(), 0);
}

}  // namespace
}  // namespace moengine
