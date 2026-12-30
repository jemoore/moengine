#include "moengine/renderer/render_scene.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <limits>

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;

void ExpectNear(const Vec3& actual, const Vec3& expected) {
  EXPECT_LT(glm::distance(actual, expected), 1e-5f)
      << actual.x << ", " << actual.y << ", " << actual.z;
}

class RenderSceneTest : public testing::Test {
 protected:
  RenderSceneTest() { RegisterRendererComponents(components_); }

  Entity Create(const Transform& transform, Entity parent = kNullEntity) {
    const Entity entity = scene_.Create("entity", parent);
    scene_.Set(entity, transform);
    return entity;
  }

  Scene& scene() { return scene_; }

 private:
  ComponentRegistry components_;
  Scene scene_{components_};
};

TEST_F(RenderSceneTest, EmptySceneHasNoCamera) {
  const RenderScene result = ExtractRenderScene(scene());
  EXPECT_FALSE(result.camera.has_value());
  EXPECT_TRUE(result.environment.hdri.id.is_nil());
  EXPECT_THAT(result.objects, IsEmpty());
}

TEST_F(RenderSceneTest, CameraIgnoresScale) {
  const Entity parent = Create({.scale = {2, 5, 3}});
  const Entity entity = Create({.position = {1, 2, 3},
                                .rotation = QuatFromEulerDegrees({0, 90, 0}),
                                .scale = {-1, 1, 4}},
                               parent);
  scene().Set(entity, Camera{});
  const RenderScene result = ExtractRenderScene(scene());
  ASSERT_TRUE(result.camera.has_value());
  const Mat4& view = result.camera->view_from_world;
  EXPECT_NEAR(glm::determinant(view), 1, 1e-5f);
  // Turned left by 90 degrees, it looks along -X.
  ExpectNear(Vec3(view * Vec4(2, 10, 9, 1)), Vec3(0));
  ExpectNear(Vec3(view * Vec4(-5, 10, 9, 1)), Vec3(0, 0, -7));
  ExpectNear(Vec3(view * Vec4(2, 11, 9, 1)), Vec3(0, 1, 0));
}

TEST_F(RenderSceneTest, OffsetsApplyToEverythingBelow) {
  const Entity root = Create({.position = {1, 0, 0}});
  const Entity middle = Create({.position = {0, 1, 0}, .scale = Vec3(2)}, root);
  const Entity light = Create({.position = {0, 0, 1}}, middle);
  const Entity own = Create({.position = {0, 0, 2}}, middle);
  const Entity other = Create({.position = {7, 0, 0}});
  for (const Entity entity : {light, own, other}) {
    scene().Set(entity, PointLight());
  }
  const RenderScene result = ExtractRenderScene(
      scene(), {{root, ComposeTrs({.position = {10, 0, 0}})},
                {own, ComposeTrs({.position = {0, 20, 0}})}});
  ASSERT_EQ(result.local_lights.size(), 3);
  ExpectNear(result.local_lights[0].position, {11, 1, 2});
  ExpectNear(result.local_lights[1].position, {1, 21, 4});
  ExpectNear(result.local_lights[2].position, {7, 0, 0});
}

TEST_F(RenderSceneTest, ChoosesCameraByPriorityThenOrder) {
  scene().Set(Create({}), Camera{.exposure = 1, .priority = -1});
  scene().Set(Create({}), Camera{.exposure = 2, .priority = 5});
  scene().Set(Create({}), Camera{.exposure = 3, .priority = 5});
  // Flat, so it has no direction to look in.
  scene().Set(Create({.scale = {1, 1, 0}}),
              Camera{.exposure = 4, .priority = 9});
  const RenderScene result = ExtractRenderScene(scene());
  ASSERT_TRUE(result.camera.has_value());
  EXPECT_EQ(result.camera->settings.exposure, 2);
}

TEST_F(RenderSceneTest, ProjectsBothWays) {
  const auto project = [](const Camera& settings, const Vec3& point) {
    const RenderCamera camera{.settings = settings};
    const Vec4 clip = camera.ClipFromView(2) * Vec4(point, 1);
    return Vec3(clip) / clip.w;
  };
  const Camera perspective{.fov = glm::radians(90.0f), .near_plane = 0.5f};
  ExpectNear(project(perspective, {4, 2, -2}), {1, 1, 0.25f});
  const Camera orthographic{.projection = Projection::kOrthographic,
                            .ortho_size = 3,
                            .near_plane = 0.5f};
  ExpectNear(project(orthographic, {6, 3, -0.5f}), {1, 1, 1});
  ExpectNear(project(orthographic, {-6, -3, -0.5f - kOrthographicDepth}),
             {-1, -1, 0});
}

TEST_F(RenderSceneTest, UsesTheFirstEnvironment) {
  scene().Set(Create({}), Environment{.intensity = 2});
  scene().Set(Create({}), Environment{.intensity = 3});
  EXPECT_EQ(ExtractRenderScene(scene()).environment.intensity, 2);
}

TEST_F(RenderSceneTest, CopiesVisibleMeshes) {
  const AssetRef mesh{.id = AssetId::Random(), .path = ""};
  const AssetRef material{.id = AssetId::Random(), .path = ""};
  const Entity parent = Create({.position = {1, 0, 0}});
  const Entity visible = Create({.position = {0, 2, 0}}, parent);
  scene().Set(visible, MeshRenderer{.mesh = mesh,
                                    .materials = {{}, material},
                                    .overrides = {{.metallic = 1.0f}},
                                    .cast_shadows = false});
  scene().Set(Create({}), MeshRenderer{.mesh = mesh, .visible = false});
  scene().Set(Create({}), MeshRenderer{});
  const float huge = std::numeric_limits<float>::max();
  scene().Set(Create({.scale = Vec3(huge)}, Create({.scale = Vec3(huge)})),
              MeshRenderer{.mesh = mesh});

  const RenderScene result = ExtractRenderScene(scene());
  ASSERT_EQ(result.objects.size(), 1);
  const RenderObject& object = result.objects[0];
  EXPECT_EQ(object.entity, visible);
  EXPECT_EQ(object.mesh, mesh.id);
  EXPECT_THAT(object.materials, ElementsAre(AssetId(), material.id));
  EXPECT_THAT(object.overrides,
              ElementsAre(MaterialOverride{.metallic = 1.0f}));
  ExpectNear(Vec3(object.world_from_object[3]), {1, 2, 0});
  EXPECT_FALSE(object.cast_shadows);
  EXPECT_TRUE(object.receive_shadows);
}

TEST_F(RenderSceneTest, CopiesLights) {
  const Transform down{.position = {0, 3, 0},
                       .rotation = QuatFromEulerDegrees({-90, 0, 0}),
                       .scale = Vec3(7)};
  scene().Set(Create(down), DirectionalLight{.color = {1, 0.5f, 0},
                                             .intensity = 4,
                                             .angular_size = 0.2f,
                                             .cast_shadows = false,
                                             .shadow_distance = 50,
                                             .shadow_bias = 3});
  scene().Set(
      Create(down),
      PointLight{
          .intensity = 2, .range = 5, .cast_shadows = true, .shadow_bias = 4});
  scene().Set(Create(down), SpotLight{.inner_angle = 0.9f,
                                      .outer_angle = 0.6f,
                                      .cast_shadows = true,
                                      .shadow_bias = 5});
  // Without light.
  scene().Set(Create(down), DirectionalLight{.intensity = 0});
  scene().Set(Create(down), PointLight{.color = Vec3(0)});
  scene().Set(Create(down), SpotLight{.outer_angle = 0});

  const RenderScene result = ExtractRenderScene(scene());
  ASSERT_EQ(result.directional_lights.size(), 1);
  ExpectNear(result.directional_lights[0].direction, {0, -1, 0});
  ExpectNear(result.directional_lights[0].illuminance, {4, 2, 0});
  EXPECT_EQ(result.directional_lights[0].angular_size, 0.2f);
  EXPECT_FALSE(result.directional_lights[0].cast_shadows);
  EXPECT_EQ(result.directional_lights[0].shadow_distance, 50);
  EXPECT_EQ(result.directional_lights[0].shadow_bias, 3);
  ASSERT_EQ(result.local_lights.size(), 2);
  EXPECT_TRUE(result.local_lights[0].cast_shadows);
  EXPECT_EQ(result.local_lights[0].shadow_bias, 4);
  EXPECT_TRUE(result.local_lights[1].cast_shadows);
  EXPECT_EQ(result.local_lights[1].shadow_bias, 5);
  EXPECT_FALSE(result.local_lights[0].is_spot);
  ExpectNear(result.local_lights[0].position, {0, 3, 0});
  ExpectNear(result.local_lights[0].intensity, Vec3(2));
  EXPECT_EQ(result.local_lights[0].range, 5);
  EXPECT_TRUE(result.local_lights[1].is_spot);
  ExpectNear(result.local_lights[1].direction, {0, -1, 0});
  EXPECT_EQ(result.local_lights[1].inner_angle, 0.6f);
}

TEST_F(RenderSceneTest, FlatObjectsStillShineAsPointLights) {
  const Entity entity = Create({.scale = Vec3(0)});
  scene().Set(entity, DirectionalLight{});
  scene().Set(entity, PointLight{});
  scene().Set(entity, SpotLight{});
  const RenderScene result = ExtractRenderScene(scene());
  EXPECT_THAT(result.directional_lights, IsEmpty());
  ASSERT_EQ(result.local_lights.size(), 1);
  EXPECT_FALSE(result.local_lights[0].is_spot);
}

}  // namespace
}  // namespace moengine
