#include "moengine/renderer/components.h"

#include <gtest/gtest.h>

#include "moengine/scene/scene.h"
#include "moengine/scene/scene_file.h"

namespace moengine {
namespace {

TEST(RendererComponentsTest, SurviveSaving) {
  ComponentRegistry components;
  RegisterRendererComponents(components);
  Scene scene(components);
  const AssetRef mesh{.id = AssetId::Random(), .path = "a.glb#mesh/A"};
  const MaterialOverride change{.base_color = Color{.r = 0.5f, .a = 0.25f},
                                .roughness = 0.0f};
  const Entity a = scene.Create("a");
  scene.Set(a, MeshRenderer{.mesh = mesh,
                            .materials = {{}, mesh},
                            .overrides = {{}, change},
                            .cast_shadows = false});
  scene.Set(a, DirectionalLight{.intensity = 7});
  scene.Set(a, Camera{.projection = Projection::kOrthographic,
                      .tonemapper = Tonemapper::kAces,
                      .priority = 3});
  scene.Set(a, Environment{.hdri = mesh, .rotation = 2});
  const Entity b = scene.Create("b");
  scene.Set(b, PointLight{.color = {1, 0, 0.5f}});
  scene.Set(b, SpotLight{.inner_angle = 0.1f, .outer_angle = 1.5f});

  const auto text = WriteScene(scene);
  ASSERT_EQ(text.status(), OkStatus());
  const auto loaded = ParseScene(components, *text);
  ASSERT_EQ(loaded.status(), OkStatus());
  EXPECT_TRUE(loaded->warnings.empty());
  EXPECT_EQ(*WriteScene(*loaded->scene), *text);
  const auto* const renderer =
      loaded->scene->TryGet<MeshRenderer>(loaded->scene->Roots()[0]);
  ASSERT_NE(renderer, nullptr);
  EXPECT_EQ(renderer->mesh, mesh);
  ASSERT_EQ(renderer->materials.size(), 2);
  ASSERT_EQ(renderer->overrides.size(), 2);
  EXPECT_EQ(renderer->overrides[0], MaterialOverride());
  EXPECT_EQ(renderer->overrides[1], change);
  EXPECT_FALSE(renderer->cast_shadows);
}

}  // namespace
}  // namespace moengine
