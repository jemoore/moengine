#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/image.h"
#include "moengine/editor/play_commands.h"
#include "moengine/renderer/components.h"
#include "moengine/scene/components.h"
#include "scene_queries.h"

namespace moengine {
namespace {

enum class ViewSource : uint8_t { kAuto, kGame, kEdited };

struct ViewCamera {
  Vec3 position = Vec3(0, 5, 10);
  Vec3 target = Vec3(0);
  float fov_degrees = 60;
};
struct ScreenshotRequest {
  ViewSource source = ViewSource::kAuto;
  std::optional<ViewCamera> camera;
  std::optional<int> width;
  std::optional<int> height;
  bool list_entities = false;
};
struct VisibleEntity {
  EntityId entity;
  std::string name;
  Vec2 position = Vec2(0);
  float distance = 0;
};
struct Screenshot {
  int width = 0;
  int height = 0;
  std::optional<std::string> png;
  std::vector<VisibleEntity> entities;
};

std::string EncodeBase64(std::string_view bytes) {
  constexpr std::string_view kDigits =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string text;
  text.reserve((bytes.size() + 2) / 3 * 4);
  for (size_t i = 0; i < bytes.size(); i += 3) {
    const size_t count = std::min<size_t>(3, bytes.size() - i);
    uint32_t group = 0;
    for (size_t k = 0; k < 3; ++k) {
      group = group << 8 | (k < count ? static_cast<uint8_t>(bytes[i + k]) : 0);
    }
    for (size_t k = 0; k < 4; ++k) {
      text += k <= count ? kDigits[group >> (18 - 6 * k) & 63] : '=';
    }
  }
  return text;
}

StatusOr<RenderCamera> CameraFor(const ViewCamera& view,
                                 const std::optional<RenderCamera>& scene) {
  const Vec3 forward = view.target - view.position;
  const std::optional<Quat> rotation = LookRotation(forward, kWorldUp);
  // Straight up or down, any other direction can be up in the picture.
  const std::optional<Quat> other = LookRotation(forward, kWorldForward);
  if (!rotation && !other) {
    return Status(StatusCode::kInvalidArgument,
                  "the camera must not be at its target");
  }
  RenderCamera camera;
  // With the exposure of the scene's camera.
  if (scene) camera.settings = scene->settings;
  camera.settings.projection = Projection::kPerspective;
  camera.settings.fov = view.fov_degrees * std::numbers::pi_v<float> / 180;
  camera.view_from_world = glm::inverse(ComposeTrs(
      {.position = view.position, .rotation = rotation ? *rotation : *other}));
  return camera;
}

// Everything with a mesh whose origin is in the picture, nearest first.
std::vector<VisibleEntity> ListVisible(const Scene& scene,
                                       const RenderCamera& camera,
                                       const Vec2& size) {
  constexpr size_t kMaxCount = 200;
  const Mat4 clip_from_world =
      camera.ClipFromView(size.x / size.y) * camera.view_from_world;
  std::vector<VisibleEntity> visible;
  scene.ForEach<MeshRenderer>([&](Entity entity, const MeshRenderer& mesh) {
    if (!mesh.visible) return;
    const Vec4 world(Vec3(scene.WorldMatrix(entity)[3]), 1);
    const Vec4 clip = clip_from_world * world;
    const Vec4 view = camera.view_from_world * world;
    if (!(clip.w > 0) || !(view.z < 0)) return;
    const Vec2 point(clip.x / clip.w, clip.y / clip.w);
    if (!(std::max(std::abs(point.x), std::abs(point.y)) <= 1)) return;
    visible.push_back({.entity = scene.Id(entity),
                       .name = scene.TryGet<Name>(entity)->name,
                       .position = Vec2(point.x + 1, 1 - point.y) * size / 2.0f,
                       .distance = -view.z});
  });
  std::ranges::stable_sort(visible, {}, &VisibleEntity::distance);
  if (visible.size() > kMaxCount) visible.resize(kMaxCount);
  return visible;
}

StatusOr<Screenshot> TakeScreenshot(PlayMode& play, EditorSession& session,
                                    const ScreenshotRequest& request) {
  Game* const game = play.game();
  if (request.source == ViewSource::kGame && !game) {
    return Status(StatusCode::kFailedPrecondition,
                  "the game does not run; use play.start first");
  }
  const bool of_game = game && request.source != ViewSource::kEdited;
  const Scene& scene = of_game ? game->engine().scene() : session.scene();
  if (!of_game) MO_RETURN_IF_ERROR(session.RefreshAssets());
  RenderScene picture =
      of_game ? play.GamePicture() : ExtractRenderScene(scene);
  if (request.camera) {
    MO_ASSIGN_OR_RETURN(picture.camera,
                        CameraFor(*request.camera, picture.camera));
  }
  if (!picture.camera) {
    return Status(StatusCode::kFailedPrecondition,
                  "the scene has no camera; add an entity with a Camera, or "
                  "set `camera`");
  }
  Screenshot result;
  const Vec2 size =
      of_game ? play.start().screen_size : PlayMode::Start().screen_size;
  result.width = request.width.value_or(static_cast<int>(size.x));
  result.height = request.height.value_or(static_cast<int>(size.y));
  MO_ASSIGN_OR_RETURN(const RenderedImage image,
                      play.Draw(picture, static_cast<uint32_t>(result.width),
                                static_cast<uint32_t>(result.height)));
  std::vector<uint8_t> bytes;
  bytes.reserve(image.pixels.size() * 4);
  for (const std::array<uint8_t, 4>& pixel : image.pixels) {
    bytes.insert(bytes.end(), pixel.begin(), pixel.end());
  }
  MO_ASSIGN_OR_RETURN(const std::string png,
                      EncodePng(image.width, image.height, bytes));
  result.png = EncodeBase64(png);
  if (request.list_entities) {
    result.entities =
        ListVisible(scene, *picture.camera, Vec2(result.width, result.height));
  }
  return result;
}

// ---- Profile ---------------------------------------------------------------

// Of a system or of a step of the renderer.
struct PartProfile {
  std::string name;
  float milliseconds = 0;
};
struct Profile {
  int frames = 0;
  float average_frame_ms = 0;
  float longest_frame_ms = 0;
  int entity_count = 0;
  float script_memory_mb = 0;
  std::vector<PartProfile> systems;
  std::vector<PartProfile> gpu_passes;
  int graphics_problems = 0;
};

Profile ReadProfile(const PlayMode& play) {
  Profile profile;
  if (Game* const game = play.game()) {
    const PlayMode::StepTimes& times = play.last_times();
    profile.frames = times.frames;
    if (times.frames > 0) {
      profile.average_frame_ms = static_cast<float>(times.total.count()) /
                                 static_cast<float>(times.frames);
      for (const SystemTime& system : times.systems) {
        const std::chrono::duration<float, std::milli> total = system.time;
        profile.systems.push_back(
            {.name = system.name,
             .milliseconds = total.count() / static_cast<float>(times.frames)});
      }
    }
    profile.longest_frame_ms = static_cast<float>(times.longest.count());
    profile.entity_count = static_cast<int>(game->engine().scene().size());
    profile.script_memory_mb =
        static_cast<float>(game->scripts().vm().memory_used()) / (1 << 20);
  }
  if (const Renderer* const renderer = play.renderer()) {
    for (PassTime& pass : renderer->PassTimes()) {
      profile.gpu_passes.push_back(
          {.name = std::move(pass.name), .milliseconds = pass.milliseconds});
    }
    profile.graphics_problems = renderer->problem_count();
  }
  return profile;
}

}  // namespace

void RegisterViewCommands(CommandRegistry& registry,
                          const std::unique_ptr<PlayMode>& play) {
  TypeRegistry& types = registry.types();
  types.Enum<ViewSource>("ViewSource")
      .Value("auto", ViewSource::kAuto)
      .Value("game", ViewSource::kGame)
      .Value("edited", ViewSource::kEdited);
  types.Struct<ViewCamera>("ViewCamera")
      .Field("position", &ViewCamera::position)
      .Field("target", &ViewCamera::target)
      .Doc("Where it looks.")
      .Field("fov_degrees", &ViewCamera::fov_degrees)
      .Doc("From the bottom to the top of the picture.")
      .Range(1, 170);
  types.Struct<ScreenshotRequest>("ScreenshotRequest")
      .Field("source", &ScreenshotRequest::source)
      .Doc("\"auto\" is the game if it runs, and otherwise the edited scene.")
      .Field("camera", &ScreenshotRequest::camera)
      .Doc("To look from elsewhere. The scene's camera by default.")
      .Field("width", &ScreenshotRequest::width)
      .Range(16, 4096)
      .Field("height", &ScreenshotRequest::height)
      .Range(16, 4096)
      .Field("list_entities", &ScreenshotRequest::list_entities)
      .Doc("Also returns where entities with a mesh are in the picture.");
  types.Struct<VisibleEntity>("VisibleEntity")
      .Field("entity", &VisibleEntity::entity)
      .Field("name", &VisibleEntity::name)
      .Field("position", &VisibleEntity::position)
      .Doc("Pixels from the top left corner.")
      .Field("distance", &VisibleEntity::distance);
  types.Struct<Screenshot>("Screenshot")
      .Field("width", &Screenshot::width)
      .Field("height", &Screenshot::height)
      .Field("png", &Screenshot::png)
      .Doc("In Base64. Null for agents, who get a picture instead.")
      .Field("entities", &Screenshot::entities)
      .Doc("Nearest first. Something else may hide them.");
  types.Struct<PartProfile>("PartProfile")
      .Field("name", &PartProfile::name)
      .Field("milliseconds", &PartProfile::milliseconds);
  types.Struct<Profile>("Profile")
      .Field("frames", &Profile::frames)
      .Doc(
          "In the last play.step, or in half a second if the game runs in real "
          "time.")
      .Field("average_frame_ms", &Profile::average_frame_ms)
      .Doc("Without drawing. A game has 16.6 for everything.")
      .Field("longest_frame_ms", &Profile::longest_frame_ms)
      .Field("entity_count", &Profile::entity_count)
      .Field("script_memory_mb", &Profile::script_memory_mb)
      .Field("systems", &Profile::systems)
      .Doc("What the parts of the engine need of the average frame.")
      .Field("gpu_passes", &Profile::gpu_passes)
      .Doc("Of the last picture.")
      .Field("graphics_problems", &Profile::graphics_problems)
      .Doc("Warnings and errors of the graphics driver.");

  registry.Add<ScreenshotRequest, Screenshot>(
      "view.screenshot", CommandKind::kRead,
      "Draws a picture of the running game or of the edited scene.",
      [&play](EditorSession& session, const ScreenshotRequest& request) {
        return TakeScreenshot(*play, session, request);
      });
  registry.Add<NoParameters, Profile>(
      "profile.read", CommandKind::kRead,
      "Tells how much time and memory the game needs.",
      [&play](const EditorSession&, const NoParameters&) -> StatusOr<Profile> {
        return ReadProfile(*play);
      });
}

}  // namespace moengine
