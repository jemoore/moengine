#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game_functions.h"
#include "moengine/audio/audio_mixer.h"
#include "moengine/renderer/render_scene.h"
#include "script_options.h"

namespace moengine {
namespace {

void RegisterInput(FunctionRegistry& f, const GameParts& game) {
  Input& input = *game.input;
  f.Add("Input.is_down", {"action"},
        "Whether an action of the project is held.",
        [&input](const std::string& action) { return input.IsDown(action); });
  f.Add(
      "Input.is_pressed", {"action"},
      "Whether an action was pressed since the last frame or, in "
      "on_fixed_update, the last step.",
      [&input](const std::string& action) { return input.IsPressed(action); });
  f.Add(
      "Input.is_released", {"action"},
      "Whether an action was released. Otherwise like Input.is_pressed.",
      [&input](const std::string& action) { return input.IsReleased(action); });
  f.Add("Input.axis", {"name"}, "The value of an axis, from -1 to 1.",
        [&input](const std::string& name) { return input.Axis(name); });
  f.Add("Input.is_key_down", {"key"},
        "Whether a key or button is held, such as \"Space\", \"MouseLeft\" or "
        "\"GamepadA\". Actions are better, since players can change them.",
        [&input](const std::string& key) -> StatusOr<bool> {
          MO_ASSIGN_OR_RETURN(const Button button, FindButton(key));
          return input.IsButtonDown(button);
        });
  f.Add("Input.mouse_position", {},
        "In pixels from the top left corner, with +Y down.",
        [&input] { return input.mouse_position(); });
  f.Add("Input.mouse_delta", {},
        "How far the mouse moved since the last frame or step, in pixels.",
        [&input] { return input.mouse_delta(); });
  f.Add("Input.scroll", {}, "How far the wheel turned since the last frame.",
        [&input] { return input.scroll(); });
  f.Add("Input.set_cursor_locked", {"locked"},
        "Hides the mouse pointer and lets the mouse move without limit, for "
        "looking around.",
        [&window = game.window](bool locked) {
          if (window.set_cursor_locked) window.set_cursor_locked(locked);
        });
}

StatusOr<AudioBus> FindBus(const std::string& name) {
  constexpr auto kBuses = std::to_array<std::pair<std::string_view, AudioBus>>(
      {{"master", AudioBus::kMaster},
       {"music", AudioBus::kMusic},
       {"sfx", AudioBus::kSfx}});
  std::vector<std::string_view> names;
  for (const auto& [known, bus] : kBuses) {
    if (known == name) return bus;
    names.push_back(known);
  }
  return Status(
      StatusCode::kNotFound,
      std::format("there is no bus \"{}\"{}", name, DidYouMean(name, names)));
}

Status PlaySound(const GameParts& game, const std::string& clip,
                 const std::optional<ScriptTable>& table) {
  VoiceSettings settings;
  std::string bus = "sfx";
  ScriptOptions options(table);
  options.Read("volume", settings.volume);
  options.Read("pitch", settings.pitch);
  options.Read("loop", settings.loop);
  options.Read("bus", bus);
  options.Read("position", settings.position);
  options.Read("min_distance", settings.min_distance);
  options.Read("max_distance", settings.max_distance);
  MO_RETURN_IF_ERROR(options.Finish());
  MO_ASSIGN_OR_RETURN(settings.bus, FindBus(bus));
  MO_ASSIGN_OR_RETURN(const AssetRef asset, game.assets->Find(clip));
  game.mixer->Play(asset, settings);
  return OkStatus();
}

void RegisterAudio(FunctionRegistry& f, const GameParts& game) {
  f.Add("Audio.play", {"clip", "options"},
        "Plays a sound once, such as \"audio/jump\". Options are `volume`, "
        "`pitch`, `loop`, `bus`, which is \"sfx\" or \"music\", `position` for "
        "a sound in the world, and its `min_distance` and `max_distance`.",
        [&game](const std::string& clip,
                const std::optional<ScriptTable>& options) {
          return PlaySound(game, clip, options);
        });
  f.Add("Audio.set_bus_volume", {"bus", "volume"},
        "The volume of all sounds of \"music\" or \"sfx\", or of everything "
        "with \"master\", from 0 to 10.",
        [mixer = game.mixer](const std::string& name, float volume) -> Status {
          MO_ASSIGN_OR_RETURN(const AudioBus bus, FindBus(name));
          mixer->SetBusVolume(bus, volume);
          return OkStatus();
        });
  f.Add("Audio.stop_all", {}, "Stops all sounds.",
        [mixer = game.mixer] { mixer->StopAll(); });

  AudioSystem& audio = *game.audio;
  f.Add(
      "AudioSource:play", {"self"},
      "Continues after a pause, and otherwise starts from the beginning.",
      [&audio](const ComponentRef& self) { audio.world().Play(self.entity); });
  f.Add(
      "AudioSource:stop", {"self"}, "Stops the sound.",
      [&audio](const ComponentRef& self) { audio.world().Stop(self.entity); });
  f.Add(
      "AudioSource:pause", {"self"}, "Stops until the next play().",
      [&audio](const ComponentRef& self) { audio.world().Pause(self.entity); });
  f.Add("AudioSource:is_playing", {"self"}, "Not while it is paused.",
        [&audio](const ComponentRef& self) {
          return audio.world().IsPlaying(self.entity);
        });
}

StatusOr<RenderCamera> FindCamera(const GameParts& game,
                                  const ComponentRef& self) {
  const std::optional<RenderCamera> camera =
      CameraOf(game.engine->scene(), self.entity);
  if (camera) return *camera;
  return Status(StatusCode::kFailedPrecondition,
                "the entity has no camera that can see something");
}

StatusOr<ScriptTable> ScreenToRay(const GameParts& game,
                                  const ComponentRef& self, const Vec2& point) {
  MO_ASSIGN_OR_RETURN(const RenderCamera camera, FindCamera(game, self));
  const Vec2 size = game.ui->ScreenSize();
  const Vec2 share = point / size;
  const Mat4 view_from_clip =
      glm::inverse(camera.ClipFromView(size.x / size.y));
  // The depth is 1 at the near plane.
  const Vec4 on_near_plane =
      view_from_clip * Vec4(share.x * 2 - 1, 1 - share.y * 2, 1, 1);
  const Vec3 start = Vec3(on_near_plane) / on_near_plane.w;
  const bool is_parallel =
      camera.settings.projection == Projection::kOrthographic;
  const Mat4 world_from_view = glm::inverse(camera.view_from_world);
  const Vec3 direction = glm::normalize(Mat3(world_from_view) *
                                        (is_parallel ? Vec3(0, 0, -1) : start));
  if (!std::isfinite(direction.x + direction.y + direction.z)) {
    return Status(StatusCode::kInvalidArgument, "the point is not finite");
  }
  ScriptTable ray;
  ray.Set("origin", Vec3(world_from_view * Vec4(start, 1)));
  ray.Set("direction", direction);
  return ray;
}

StatusOr<std::optional<Vec2>> WorldToScreen(const GameParts& game,
                                            const ComponentRef& self,
                                            const Vec3& point) {
  MO_ASSIGN_OR_RETURN(const RenderCamera camera, FindCamera(game, self));
  const Vec4 in_view = camera.view_from_world * Vec4(point, 1);
  if (!(in_view.z <= -camera.settings.near_plane)) return std::nullopt;
  const Vec2 size = game.ui->ScreenSize();
  const Vec4 clip = camera.ClipFromView(size.x / size.y) * in_view;
  return Vec2(clip.x / clip.w + 1, 1 - clip.y / clip.w) * 0.5f * size;
}

void RegisterScreen(FunctionRegistry& f, const GameParts& game) {
  f.Add("Camera:screen_to_ray", {"self", "point"},
        "The line behind a point of the screen in pixels, such as "
        "Input.mouse_position(). It has an `origin` and a `direction`, for "
        "Physics.raycast.",
        [&game](const ComponentRef& self, const Vec2& point) {
          return ScreenToRay(game, self, point);
        });
  f.Add("Camera:world_to_screen", {"self", "point"},
        "Where a point of the world is on the screen in pixels, which can be "
        "outside of it. Nil if it is behind the camera.",
        [&game](const ComponentRef& self, const Vec3& point) {
          return WorldToScreen(game, self, point);
        });
  const auto is_hovered = [&game](Entity entity) {
    return game.ui->IsAt(game.engine->scene(), entity,
                         game.input->mouse_position());
  };
  f.Add("Ui.is_hovered", {"entity"},
        "Whether the mouse is over the UiText or UiImage of an entity.",
        is_hovered);
  f.Add("Ui.is_clicked", {"entity"},
        "Whether the left mouse button was pressed over the UiText or UiImage "
        "of an entity since the last frame or step.",
        [&game, is_hovered](Entity entity) {
          return game.input->IsButtonPressed(Button::kMouseLeft) &&
                 is_hovered(entity);
        });
  f.Add("Ui.screen_size", {}, "The size of the picture in pixels.",
        [ui = game.ui] { return ui->ScreenSize(); });
}

}  // namespace

void RegisterDeviceFunctions(FunctionRegistry& f, const GameParts& game) {
  RegisterInput(f, game);
  RegisterAudio(f, game);
  RegisterScreen(f, game);
}

}  // namespace moengine
