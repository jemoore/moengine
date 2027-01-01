#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "helper_lines.h"
#include "moengine/physics/components.h"
#include "moengine/renderer/components.h"
#include "moengine/runtime/game.h"
#include "test_gpu.h"
#include "ui_test.h"
#include "viewport_camera.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;

constexpr float kHeight = 600;

void ExpectNear(const Vec3& a, const Vec3& b, float tolerance = 1e-3f) {
  EXPECT_LT(glm::length(a - b), tolerance)
      << a.x << " " << a.y << " " << a.z << ", not " << b.x << " " << b.y << " "
      << b.z;
}

// ---- Camera ----------------------------------------------------------------

TEST(ViewportCamera, OrbitsAroundItsTarget) {
  ViewportCamera camera;
  camera.Focus({1, 2, 3}, 5);
  const Vec3 before = camera.position();
  camera.Orbit({100, 30}, kHeight);
  ExpectNear(camera.target(), {1, 2, 3});
  EXPECT_NEAR(glm::length(camera.position() - camera.target()), 5, 1e-4f);
  EXPECT_GT(glm::length(camera.position() - before), 1);
  // Never over the top.
  camera.Orbit({0, 10'000}, kHeight);
  EXPECT_GT((camera.rotation() * kWorldUp).y, 0);
  // More than half a turn.
  camera.Orbit({0, -700}, kHeight);
  EXPECT_GT((camera.rotation() * kWorldUp).y, 0);
}

TEST(ViewportCamera, LooksAroundWithoutMoving) {
  ViewportCamera camera;
  const Vec3 position = camera.position();
  const Vec3 target = camera.target();
  // To the right.
  const Vec3 right = camera.rotation() * Vec3(1, 0, 0);
  camera.Look({50, 0}, kHeight);
  ExpectNear(camera.position(), position);
  EXPECT_GT(glm::dot(camera.target() - target, right), 0.5f);
}

TEST(ViewportCamera, PansWithThePointer) {
  ViewportCamera camera;
  const Vec3 grabbed = camera.target();
  camera.Pan({60, -40}, kHeight);
  // Where the grabbed point is now, in pixels from the middle.
  const Vec4 clip = PerspectiveReversedZ(ViewportCamera::kFov, 1, 0.1f) *
                    camera.ViewFromWorld() * Vec4(grabbed, 1);
  EXPECT_NEAR(clip.x / clip.w * kHeight / 2, 60, 0.1f);
  EXPECT_NEAR(clip.y / clip.w * kHeight / 2, 40, 0.1f);
}

TEST(ViewportCamera, ZoomsAndFliesWithinLimits) {
  ViewportCamera camera;
  const float distance = camera.distance();
  camera.Zoom(1);
  EXPECT_LT(camera.distance(), distance);
  camera.Zoom(1e6f);
  EXPECT_GT(camera.distance(), 0);
  camera.Zoom(-1e6f);
  EXPECT_LE(camera.distance(), 10'000);

  camera.Focus(Vec3(0), 10);
  const Vec3 forward = camera.rotation() * kWorldForward;
  camera.Fly({0, 0, -1}, 0.5f);
  ExpectNear(camera.target(), forward * 5.0f);
  camera.Fly({0, 0, -1}, 1e9f);
  EXPECT_LE(glm::length(camera.target()), 200'000);
}

// ---- Helper lines ----------------------------------------------------------

class HelperLinesTest : public testing::Test {
 protected:
  HelperLinesTest() {
    RegisterEngineComponents(components_);
    entity_ = scene_.Create("a");
  }
  // The box around the lines of the entity.
  Aabb Bounds() {
    lines_.clear();
    AddHelpers(scene_, entity_, 2, lines_);
    Aabb box;
    for (const RenderLine& line : lines_) {
      box.Include(line.from);
      box.Include(line.to);
    }
    return box;
  }
  void ExpectBounds(const Vec3& min, const Vec3& max) {
    const Aabb box = Bounds();
    ExpectNear(box.min, min);
    ExpectNear(box.max, max);
  }

  ComponentRegistry components_;
  Scene scene_{components_};
  Entity entity_ = kNullEntity;
  std::vector<RenderLine> lines_;
};

TEST_F(HelperLinesTest, NothingForWhatIsVisibleAnyway) {
  scene_.Set<MeshRenderer>(entity_, {});
  EXPECT_TRUE(Bounds().IsEmpty());
}

TEST_F(HelperLinesTest, ShowCollidersAsPhysicsUsesThem) {
  scene_.Set<Transform>(entity_, {.position = {10, 0, 0}, .scale = {2, 3, 4}});
  scene_.Set<BoxCollider>(entity_, {.size = Vec3(1), .offset = {1, 0, 0}});
  ExpectBounds({11, -1.5f, -2}, {13, 1.5f, 2});
  scene_.Remove<BoxCollider>(entity_);
  // The largest scale counts.
  scene_.Set<SphereCollider>(entity_, {.radius = 1});
  ExpectBounds({6, -4, -4}, {14, 4, 4});
  scene_.Remove<SphereCollider>(entity_);
  scene_.Set<CapsuleCollider>(entity_, {.radius = 0.25f, .height = 2});
  ExpectBounds({9, -3, -1}, {11, 3, 1});
  scene_.Remove<CapsuleCollider>(entity_);
  scene_.Set<CharacterController>(entity_, {.height = 2, .radius = 0.25f});
  ExpectBounds({9, -3, -1}, {11, 3, 1});
}

TEST_F(HelperLinesTest, ShowLightsWithoutScale) {
  scene_.Set<Transform>(entity_, {.scale = Vec3(3)});
  scene_.Set<PointLight>(entity_, {.range = 5});
  ExpectBounds(Vec3(-5), Vec3(5));
  scene_.Remove<PointLight>(entity_);
  scene_.Set<SpotLight>(entity_,
                        {.range = 2, .outer_angle = glm::radians(30.0f)});
  ExpectBounds({-1, -1, -std::sqrt(3.0f)}, {1, 1, 0});
  scene_.Remove<SpotLight>(entity_);
  scene_.Set<DirectionalLight>(entity_, {});
  EXPECT_LT(Bounds().min.z, -1);
}

TEST_F(HelperLinesTest, ShowWhatACameraSees) {
  scene_.Set<Camera>(entity_, {.fov = glm::radians(90.0f)});
  ExpectBounds({-10, -5, -5}, {10, 5, -0.1f});
  scene_.Set<Camera>(
      entity_, {.projection = Projection::kOrthographic, .ortho_size = 3});
  ExpectBounds({-6, -3, -5}, {6, 3, -0.1f});
}

TEST_F(HelperLinesTest, SkipWhatHasNoSize) {
  scene_.Set<Transform>(entity_, {.scale = Vec3(0)});
  scene_.Set<BoxCollider>(entity_, {});
  EXPECT_TRUE(Bounds().IsEmpty());
}

TEST(Grid, FollowsTheCameraAndGrows) {
  std::vector<RenderLine> lines;
  AddGrid({102, 7, 0}, 10, lines);
  Aabb box;
  for (const RenderLine& line : lines) {
    box.Include(line.from);
    box.Include(line.to);
  }
  ExpectNear(box.min, {70, 0, -30});
  ExpectNear(box.max, {130, 0, 30});
  lines.clear();
  AddGrid(Vec3(0), 100, lines);
  EXPECT_NEAR(std::abs(lines.front().from.x), 300, 1e-2f);
}

// ---- Panel -----------------------------------------------------------------

class ViewportTest : public EditorUiTest {
 protected:
  ViewportPanel& panel() { return ui_.parts().viewport; }
  std::vector<EntityId> Selected() {
    const auto ids = ui_.parts().selection.ids();
    return {ids.begin(), ids.end()};
  }
  const Transform& TransformOf(const EntityId& id) {
    return *scene().TryGet<Transform>(At(id));
  }

  // Where a point of the world is in the window.
  Vec2 OnScreen(const Vec3& point) {
    const Vec2 size = panel().image_size();
    const Vec4 clip =
        PerspectiveReversedZ(ViewportCamera::kFov, size.x / size.y, 0.1f) *
        panel().camera().ViewFromWorld() * Vec4(point, 1);
    return panel().image_min() +
           Vec2(clip.x / clip.w + 1, 1 - clip.y / clip.w) * size * 0.5f;
  }
  // Drags the handle for an axis by a number of meters.
  void DragHandle(const Vec3& origin, const Vec3& axis, float distance) {
    // A place on the handle.
    const Vec3 grabbed = origin + axis;
    const Vec2 from = OnScreen(grabbed);
    MoveTo(from);
    EXPECT_TRUE(ImGuizmo::IsOver());
    Drag(from, OnScreen(grabbed + axis * distance));
  }
  EntityId CreateAt(const std::string& name, const Vec3& position,
                    const EntityId& parent = {}) {
    const EntityId id = Create(name, parent);
    Run("component.set",
        {{"entity", id.ToString()},
         {"component", "Transform"},
         {"fields", {{"position", {position.x, position.y, position.z}}}}});
    return id;
  }
  void Select(std::vector<EntityId> ids) {
    ui_.parts().selection.SetAll(std::move(ids));
    Frames(2);
  }
};

TEST_F(ViewportTest, MovesWithTheHandles) {
  const EntityId a = CreateAt("a", {1, 0, 0});
  const EntityId other = CreateAt("other", {5, 1, 0});
  const EntityId child = CreateAt("child", {0, 1, 0}, a);
  // The last one has the handles.
  Select({other, child, a});
  const size_t steps = Steps();
  DragHandle({1, 0, 0}, {1, 0, 0}, 2);
  const Vec3 moved = TransformOf(a).position;
  // The pointer stays at the same part of the handle, which becomes smaller
  // when it gets closer to the camera.
  EXPECT_NEAR(moved.x, 3, 0.2f);
  EXPECT_NEAR(moved.y, 0, 1e-4f);
  EXPECT_NEAR(moved.z, 0, 1e-4f);
  ExpectNear(TransformOf(other).position, moved + Vec3(4, 1, 0));
  // It moves with its parent, not twice.
  ExpectNear(TransformOf(child).position, {0, 1, 0});
  EXPECT_EQ(Steps(), steps + 1);
  EXPECT_THAT(ui_.parts().commands.error(), IsEmpty());
  // Handles do not select.
  EXPECT_THAT(Selected(), ElementsAre(other, child, a));

  Hold(CommandKey());
  Press(Button::kZ);
  Hold(CommandKey(), false);
  ExpectNear(TransformOf(a).position, {1, 0, 0});
  ExpectNear(TransformOf(other).position, {5, 1, 0});
}

TEST_F(ViewportTest, MovesBelowATurnedParent) {
  const EntityId parent = Create("parent");
  Run("component.set",
      {{"entity", parent.ToString()},
       {"component", "Transform"},
       {"fields",
        {{"rotation", {0, std::sqrt(0.5f), 0, std::sqrt(0.5f)}},
         {"scale", {2, 2, 2}}}}});
  const EntityId id = CreateAt("a", Vec3(0), parent);
  Select({id});
  DragHandle(Vec3(0), {1, 0, 0}, 2);
  const Vec3 world = Vec3(scene().WorldMatrix(At(id))[3]);
  EXPECT_NEAR(world.x, 2, 0.1f);
  EXPECT_NEAR(world.z, 0, 1e-3f);
  // The parent looks along -X, and is twice as large.
  EXPECT_NEAR(TransformOf(id).position.z, world.x / 2, 1e-3f);
}

TEST_F(ViewportTest, ScalesWithTheHandles) {
  const EntityId id = Create("a");
  Run("component.set", {{"entity", id.ToString()},
                        {"component", "Transform"},
                        {"fields", {{"scale", {2, 3, 4}}}}});
  Select({id});
  Click("Scale");
  DragHandle(Vec3(0), {1, 0, 0}, 1);
  const Vec3 scale = TransformOf(id).scale;
  EXPECT_GT(scale.x, 2.5f);
  EXPECT_NEAR(scale.y, 3, 1e-4f);
  EXPECT_NEAR(scale.z, 4, 1e-4f);
  ExpectNear(TransformOf(id).position, Vec3(0));
}

TEST_F(ViewportTest, RotatesWithTheHandles) {
  const EntityId id = CreateAt("a", {0, 0, 0});
  const EntityId other = CreateAt("other", {2, 0, 0});
  // From above, so that the ring around Y is a circle.
  panel().camera().Orbit({0, 10'000}, kHeight);
  Select({other, id});
  Click("Rotate");
  const Vec2 middle = OnScreen(Vec3(0));
  // Where the ring is depends on the size of the view.
  Vec2 ring(0);
  for (int radius = 20; radius < 200 && ring == Vec2(0); radius += 3) {
    const Vec2 place =
        Vec2(1, 1) * (static_cast<float>(radius) * std::sqrt(0.5f));
    MoveTo(middle + place);
    if (ImGuizmo::GetHoveredHandleType() == ImGuizmo::MT_ROTATE_Y) ring = place;
  }
  ASSERT_NE(ring, Vec2(0));
  Drag(middle + ring, middle + Vec2(ring.x, -ring.y));
  const Quat rotation = TransformOf(id).rotation;
  EXPECT_NEAR(2 * std::acos(std::abs(rotation.w)), glm::radians(90.0f), 0.1f);
  EXPECT_GT(std::abs(rotation.y), 0.6f);
  // The other one goes around it.
  const Vec3 around = TransformOf(other).position;
  EXPECT_NEAR(glm::length(around), 2, 1e-3f);
  EXPECT_NEAR(std::abs(around.z), 2, 0.1f);
  ExpectNear(TransformOf(id).position, Vec3(0));
}

TEST_F(ViewportTest, HandlesPointToLargerNumbers) {
  find_object_ = [](const RenderScene&, uint32_t, uint32_t, uint32_t,
                    uint32_t) { return std::optional<size_t>(); };
  const EntityId id = Create("a");
  // From the other side.
  panel().camera().Orbit({kHeight, 0}, kHeight);
  Select({id});
  DragHandle(Vec3(0), {1, 0, 0}, 1);
  EXPECT_GT(TransformOf(id).position.x, 0.8f);
  // Clicking one does not select what is behind it, which is nothing here.
  ClickAt(OnScreen(TransformOf(id).position + Vec3(1, 0, 0)));
  EXPECT_THAT(Selected(), ElementsAre(id));
}

TEST_F(ViewportTest, HandlesWaitWhileTheCameraMoves) {
  const EntityId id = Create("a");
  Select({id});
  const Vec2 handle = OnScreen({1, 0, 0});
  MoveTo(handle);
  Hold(Button::kMouseRight);
  Hold(Button::kMouseLeft);
  MoveTo(handle + Vec2(60, 0));
  Hold(Button::kMouseLeft, false);
  Hold(Button::kMouseRight, false);
  ExpectNear(TransformOf(id).position, Vec3(0));
}

TEST_F(ViewportTest, Snaps) {
  const EntityId id = Create("a");
  Select({id});
  Click("Snap");
  DragHandle(Vec3(0), {1, 0, 0}, 1.4f);
  const float x = TransformOf(id).position.x;
  EXPECT_GT(x, 0.9f);
  EXPECT_NEAR(x * 2, std::round(x * 2), 1e-3f);
}

TEST_F(ViewportTest, HandlesWorkWithoutSize) {
  const EntityId id = Create("a");
  Run("component.set", {{"entity", id.ToString()},
                        {"component", "Transform"},
                        {"fields", {{"scale", {0, 0, 0}}}}});
  Select({id});
  DragHandle(Vec3(0), {1, 0, 0}, 2);
  EXPECT_NEAR(TransformOf(id).position.x, 2, 0.1f);
  EXPECT_THAT(ui_.parts().commands.error(), IsEmpty());
}

TEST_F(ViewportTest, MovesTheCamera) {
  Create("a");
  const size_t steps = Steps();
  const ViewportCamera& camera = panel().camera();
  const Vec2 middle = panel().image_min() + panel().image_size() * 0.5f;
  const auto drag = [&](Button button) {
    MoveTo(middle);
    Hold(button);
    MoveTo(middle + Vec2(50, 0));
    Hold(button, false);
    WaitForNextClick();
  };
  Vec3 position = camera.position();
  Vec3 target = camera.target();
  drag(Button::kMouseRight);
  ExpectNear(camera.position(), position);
  EXPECT_GT(glm::length(camera.target() - target), 0.5f);

  position = camera.position();
  target = camera.target();
  drag(Button::kMouseMiddle);
  EXPECT_GT(glm::length(camera.target() - target), 0.5f);
  ExpectNear(camera.target() - target, camera.position() - position);

  target = camera.target();
  position = camera.position();
  Hold(Button::kLeftAlt);
  drag(Button::kMouseLeft);
  Hold(Button::kLeftAlt, false);
  ExpectNear(camera.target(), target);
  EXPECT_GT(glm::length(camera.position() - position), 0.5f);

  const float distance = camera.distance();
  ui_.Handle(ScrollEvent{.delta = {0, 2}});
  Frames(2);
  EXPECT_LT(camera.distance(), distance);

  // Flying, where the keys do not choose a tool or delete something.
  position = camera.position();
  Hold(Button::kMouseRight);
  Hold(Button::kW);
  Frames(10);
  Hold(Button::kW, false);
  Hold(Button::kMouseRight, false);
  EXPECT_GT(
      glm::dot(camera.position() - position, camera.rotation() * kWorldForward),
      1);
  position = camera.position();
  Frames(10);
  ExpectNear(camera.position(), position);
  // None of this changes the scene.
  EXPECT_EQ(Steps(), steps);
}

TEST_F(ViewportTest, FocusesOnTheSelection) {
  const EntityId id = CreateAt("a", {30, 0, 5});
  Select({id});
  MoveTo(panel().image_min() + Vec2(20, 20));
  Press(Button::kMouseMiddle);  // Gives it the keyboard.
  Press(Button::kF);
  ExpectNear(panel().camera().target(), {30, 0, 5});
}

TEST_F(ViewportTest, SelectsWhatIsClicked) {
  // Finds the object whose number is the tenth of the pixel.
  Vec2 pixel(-1);
  find_object_ = [&](const RenderScene& picture, uint32_t width,
                     uint32_t height, uint32_t x,
                     uint32_t y) -> std::optional<size_t> {
    EXPECT_EQ(Vec2(width, height), panel().image_size());
    pixel = Vec2(x, y);
    const size_t index = x / 10;
    if (index >= picture.objects.size()) return std::nullopt;
    return index;
  };
  std::vector<EntityId> ids;
  for (const char* const name : {"a", "b"}) {
    ids.push_back(Create(name));
    Run("component.add",
        {{"entity", ids.back().ToString()}, {"component", "MeshRenderer"}});
  }
  // The mesh does not have to exist.
  for (const EntityId& id : ids) {
    Run("component.set",
        {{"entity", id.ToString()},
         {"component", "MeshRenderer"},
         {"fields",
          {{"mesh", {{"id", "00000000-0000-4000-8000-000000000001"}}}}}});
  }
  Frames(2);
  const Vec2 min = panel().image_min();
  ClickAt(min + Vec2(5, 300));
  EXPECT_EQ(pixel, Vec2(5, 300));
  EXPECT_THAT(Selected(), ElementsAre(ids[0]));
  ClickAt(min + Vec2(15, 300));
  EXPECT_THAT(Selected(), ElementsAre(ids[1]));
  Hold(Button::kLeftShift);
  ClickAt(min + Vec2(5, 300));
  EXPECT_THAT(Selected(), ElementsAre(ids[1], ids[0]));
  ClickAt(min + Vec2(200, 300));
  EXPECT_THAT(Selected(), ElementsAre(ids[1], ids[0]));
  Hold(Button::kLeftShift, false);
  // Dragging over something is not a click.
  Drag(min + Vec2(100, 300), min + Vec2(15, 300));
  EXPECT_THAT(Selected(), ElementsAre(ids[1], ids[0]));
  ClickAt(min + Vec2(200, 300));
  EXPECT_THAT(Selected(), IsEmpty());
}

TEST_F(ViewportTest, SelectsWholePrefabsFirst) {
  const EntityId root = Create("root");
  const EntityId part = Create("part", root);
  Run("component.add",
      {{"entity", part.ToString()},
       {"component", "MeshRenderer"},
       {"fields",
        {{"mesh", {{"id", "00000000-0000-4000-8000-000000000001"}}}}}});
  Run("prefab.create",
      {{"entity", root.ToString()}, {"path", "prefabs/thing.prefab.json"}});
  find_object_ = [](const RenderScene& picture, uint32_t, uint32_t, uint32_t,
                    uint32_t) -> std::optional<size_t> {
    EXPECT_EQ(picture.objects.size(), 1);
    return 0;
  };
  Frames(2);
  const EntityId whole = scene().Id(scene().Roots()[0]);
  const Vec2 place = panel().image_min() + Vec2(5, 300);
  ClickAt(place);
  EXPECT_THAT(Selected(), ElementsAre(whole));
  ClickAt(place);
  EXPECT_THAT(Selected(),
              ElementsAre(scene().Id(scene().Children(At(whole))[0])));
  ClickAt(place);
  EXPECT_THAT(Selected(), ElementsAre(whole));
}

// With a real renderer.
TEST_F(ViewportTest, ShowsAndSelectsRealObjects) {
  std::filesystem::copy(
      std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) / "assets",
      directory_.path() / "game/assets",
      std::filesystem::copy_options::recursive |
          std::filesystem::copy_options::overwrite_existing);
  // Solid in the middle, where the test clicks.
  const Json assets =
      Run("asset.list", {{"type", "mesh"}, {"path", "models/"}});
  ASSERT_FALSE(assets["assets"].empty());
  const EntityId id = Create("shape");
  Run("component.add", {{"entity", id.ToString()},
                        {"component", "MeshRenderer"},
                        {"fields", {{"mesh", assets["assets"][0]["asset"]}}}});
  const EntityId sun = Create("sun");
  Run("component.add",
      {{"entity", sun.ToString()}, {"component", "DirectionalLight"}});

  StatusOr<std::unique_ptr<Renderer>> renderer = CreateTestRenderer(
      {.logger = &logger_, .load_asset = [this](const AssetId& asset) {
         return editor_.project()->assets().Load(asset);
       }});
  MO_SKIP_WITHOUT_GPU(renderer.status());
  find_object_ = [&](const RenderScene& picture, uint32_t width,
                     uint32_t height, uint32_t x, uint32_t y) {
    return (*renderer)->FindObject(picture, width, height, x, y);
  };
  Frames(2);
  ASSERT_EQ(canvas_.views.size(), 1);
  ASSERT_EQ((*renderer)->Preload(canvas_.views[0].scene), OkStatus());
  ClickAt(OnScreen(Vec3(0)));
  EXPECT_THAT(Selected(), ElementsAre(id));

  const StatusOr<RenderedImage> image =
      (*renderer)->RenderCanvasImage(canvas_, 1280, 800);
  ASSERT_EQ(image.status(), OkStatus());
  // The green handle, which points up, in front of the shape.
  const Vec2 handle = glm::floor(OnScreen({0, 0.8f, 0}));
  const auto& pixel = image->pixels[static_cast<size_t>(handle.y) * 1280 +
                                    static_cast<size_t>(handle.x)];
  EXPECT_GT(pixel[1], pixel[0] + 50);
  EXPECT_GT(pixel[1], pixel[2] + 50);
  EXPECT_EQ((*renderer)->problem_count(), 0);
}

}  // namespace
}  // namespace moengine
