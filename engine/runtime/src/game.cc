#include "moengine/runtime/game.h"

#include <array>
#include <optional>
#include <random>
#include <utility>

#include "game_functions.h"
#include "moengine/assets/original_file.h"
#include "moengine/audio/audio_mixer.h"
#include "moengine/audio/components.h"
#include "moengine/core/check.h"
#include "moengine/physics/components.h"
#include "moengine/renderer/components.h"
#include "moengine/runtime/audio_system.h"
#include "moengine/runtime/input_system.h"
#include "moengine/runtime/physics_system.h"
#include "moengine/runtime/save_data.h"
#include "moengine/runtime/script_system.h"
#include "moengine/runtime/ui_system.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene_file.h"
#include "moengine/script/script_component.h"
#include "moengine/ui/components.h"

namespace moengine {
namespace {

constexpr std::string_view kSceneExtension = ".scene.json";
// How often changed save data is written, at most.
constexpr uint64_t kFramesBetweenSaves = 60;

// Fails with a message for programmers.
Game::Options Checked(Game::Options options) {
  MO_CHECK(options.components && options.logger && options.assets,
           "options are missing");
  MO_CHECK(options.read_scene, "a function to read scenes is required");
  return options;
}

}  // namespace

void RegisterEngineComponents(ComponentRegistry& components) {
  RegisterRendererComponents(components);
  RegisterPhysicsComponents(components);
  RegisterAudioComponents(components);
  RegisterUiComponents(components);
  RegisterScriptComponent(components);
}

class Game::Impl {
 public:
  explicit Impl(Options options)
      : options_(Checked(std::move(options))),
        assets_(*options_.assets),
        load_asset_([this](const AssetId& id) { return assets_.Load(id); }),
        input_(options_.settings.input),
        save_(*options_.logger, options_.user_files),
        random_(options_.seed),
        prefabs_(*options_.components,
                 [this](const AssetRef& asset) {
                   return LoadOriginal(asset, AssetType::kPrefab);
                 }),
        mixer_({.logger = options_.logger,
                .jobs = options_.jobs,
                .load_asset = load_asset_,
                .open_device = options_.open_audio_device}),
        scripts_(
            {.logger = options_.logger,
             .load_script = [this](const AssetRef& script)
                 -> StatusOr<ScriptRunner::Source> {
               MO_ASSIGN_OR_RETURN(std::string text,
                                   LoadOriginal(script, AssetType::kScript));
               return ScriptRunner::Source{.path = assets_.PathOf(script.id),
                                           .text = std::move(text)};
             },
             .find_asset =
                 [this](std::string_view path) { return assets_.Find(path); },
             .load_prefab =
                 [this](const AssetRef& asset) { return prefabs_.Load(asset); },
             .vm = {.seed = options_.seed}}),
        engine_(*options_.components, *options_.logger) {
    AddSystems();
  }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;
  // Nothing may call back to scripts that no longer exist.
  ~Impl() { assets_.SceneChanged(); }

  Status Request(const std::string& path) {
    const std::string file =
        path.ends_with(".json") ? path : path + std::string(kSceneExtension);
    StatusOr<std::string> text = options_.read_scene(file);
    StatusOr<LoadedScene> loaded =
        text.ok() ? ParseScene(*options_.components, *text, &prefabs_)
                  : StatusOr<LoadedScene>(text.status());
    if (!loaded.ok()) return loaded.status().WithContext(file);
    for (const std::string& warning : loaded->warnings) {
      options_.logger->Warning("scene", warning, {{"scene", file}});
    }
    next_scene_ = NextScene{.path = file, .scene = std::move(loaded->scene)};
    return OkStatus();
  }

  void ApplyRequest() {
    if (!next_scene_) return;
    NextScene next = *std::move(next_scene_);
    next_scene_.reset();
    scene_path_ = std::move(next.path);
    engine_.SetScene(std::move(next.scene));
    assets_.SceneChanged();
  }

  // Runs one frame.
  template <typename Function>
  Status Run(bool wait_for_assets, Function&& function) {
    if (has_quit_) return OkStatus();
    assets_.Update(wait_for_assets);
    MO_RETURN_IF_ERROR(function(engine_));
    ApplyRequest();
    if (has_quit_ || engine_.frames() % kFramesBetweenSaves == 0) save_.Flush();
    return OkStatus();
  }

  Status Reload(const AssetRef& asset) {
    assets_.Drop(asset.id);
    prefabs_.Clear();
    mixer_.ForgetClip(asset.id);
    ui_->ForgetFont(asset.id);
    physics_->world().ReloadMeshes(std::array{asset.id});
    MO_ASSIGN_OR_RETURN(const std::string file, assets_.Load(asset.id));
    if (!DecodeOriginalFile(file, AssetType::kScript).ok()) return OkStatus();
    return scripts_.Reload(asset);
  }

  Input& input() { return input_; }
  Engine& engine() { return engine_; }
  ScriptRunner& scripts() { return scripts_; }
  AudioMixer& mixer() { return mixer_; }
  const std::string& scene_path() const { return scene_path_; }
  bool has_quit() const { return has_quit_; }

 private:
  struct NextScene {
    std::string path;
    std::unique_ptr<Scene> scene;
  };

  StatusOr<std::string> LoadOriginal(const AssetRef& asset,
                                     AssetType type) const {
    MO_ASSIGN_OR_RETURN(const std::string file, assets_.Load(asset.id));
    return DecodeOriginalFile(file, type);
  }

  // In the order of docs/design/01-architecture.md, section 4.
  void AddSystems() {
    auto physics = std::make_unique<PhysicsSystem>(
        PhysicsWorld::Options{.logger = options_.logger,
                              .jobs = options_.jobs,
                              .load_asset = load_asset_,
                              .layers = options_.settings.layers,
                              .gravity = options_.settings.gravity});
    auto audio = std::make_unique<AudioSystem>(mixer_);
    auto ui = std::make_unique<UiSystem>(UiSystem::Options{
        .ui = {.logger = options_.logger, .load_asset = load_asset_},
        .screen_size = options_.window.size});
    physics_ = physics.get();
    ui_ = ui.get();

    parts_ = GameParts{
        .logger = options_.logger,
        .engine = &engine_,
        .input = &input_,
        .physics = physics_,
        .mixer = &mixer_,
        .audio = audio.get(),
        .ui = ui_,
        .assets = &assets_,
        .save = &save_,
        .scripts = &scripts_,
        .window = options_.window,
        .version = options_.settings.version,
        .load_scene = [this](const std::string& path) { return Request(path); },
        .current_scene = [this] { return scene_path_; },
        .quit = [this] { has_quit_ = true; }};
    RegisterPhysicsFunctions(scripts_.functions(), parts_);
    RegisterDeviceFunctions(scripts_.functions(), parts_);
    RegisterProgramFunctions(scripts_.functions(), parts_, random_);

    engine_.AddSystem(std::make_unique<InputSystem>(input_));
    engine_.AddSystem(std::make_unique<ScriptSystem>(scripts_));
    engine_.AddSystem(std::move(physics));
    engine_.AddSystem(std::make_unique<ContactSystem>(scripts_, *physics_));
    engine_.AddSystem(std::move(audio));
    engine_.AddSystem(std::move(ui));
    if (options_.draw) {
      engine_.AddSystem(
          std::make_unique<RenderSystem>(options_.draw, physics_, ui_));
    }
  }

  const Options options_;
  AssetStore& assets_;
  const AssetStore::Reader load_asset_;
  Input input_;
  SaveData save_;
  std::mt19937_64 random_;
  GameParts parts_ = {};  // For the functions of scripts.
  PrefabLibrary prefabs_;
  AudioMixer mixer_;
  ScriptRunner scripts_;
  Engine engine_;
  // Belong to the engine.
  PhysicsSystem* physics_ = nullptr;
  UiSystem* ui_ = nullptr;

  std::string scene_path_;
  std::optional<NextScene> next_scene_;
  bool has_quit_ = false;
};

Game::Game(Options options)
    : impl_(std::make_unique<Impl>(std::move(options))) {}
Game::~Game() = default;

Status Game::LoadScene(std::string_view path) {
  MO_RETURN_IF_ERROR(impl_->Request(std::string(path)));
  impl_->ApplyRequest();
  return OkStatus();
}

const std::string& Game::scene_path() const { return impl_->scene_path(); }

Status Game::Tick(Duration real_delta) {
  return impl_->Run(/*wait_for_assets=*/false,
                    [&](Engine& engine) { return engine.Tick(real_delta); });
}

Status Game::Step(int count) {
  for (int i = 0; i < count; ++i) {
    MO_RETURN_IF_ERROR(impl_->Run(/*wait_for_assets=*/true, [](Engine& engine) {
      return engine.Step(1);
    }));
  }
  return OkStatus();
}

Status Game::Redraw() { return impl_->engine().Redraw(); }

bool Game::has_quit() const { return impl_->has_quit(); }
Input& Game::input() { return impl_->input(); }
Engine& Game::engine() { return impl_->engine(); }
ScriptRunner& Game::scripts() { return impl_->scripts(); }
AudioMixer& Game::mixer() { return impl_->mixer(); }
Status Game::ReloadAsset(const AssetRef& asset) { return impl_->Reload(asset); }

}  // namespace moengine
