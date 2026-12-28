#include "moengine/reflect/type_registry.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace moengine {
namespace {

enum class Shape { kBox, kSphere };

struct Light {
  Color color;
  float range = 10;
};
struct Body {
  Shape shape = Shape::kBox;
  std::vector<Light> lights;
};

TEST(TypeRegistryTest, DescribesComponents) {
  TypeRegistry registry;
  registry.Component<Light>("Light", 3)
      .Doc("Shines.")
      .Field("color", &Light::color)
      .Field("range", &Light::range)
      .Range(0.01, 1000)
      .Unit("m")
      .Doc("How far it reaches.");

  const StatusOr<const StructInfo*> info = registry.FindComponent("Light");
  ASSERT_TRUE(info.ok()) << info.status();
  EXPECT_EQ(*info, registry.Find<Light>());
  EXPECT_EQ((*info)->doc, "Shines.");
  EXPECT_EQ((*info)->version, 3);
  ASSERT_EQ((*info)->fields.size(), 2);
  const FieldInfo& range = (*info)->fields[1];
  EXPECT_EQ(range.name, "range");
  EXPECT_EQ(range.doc, "How far it reaches.");
  EXPECT_EQ(range.unit, "m");
  ASSERT_TRUE(range.range.has_value());
  EXPECT_EQ(range.range->min, 0.01);
  EXPECT_EQ(range.range->max, 1000);
  EXPECT_EQ(range.default_value, 10);
  EXPECT_EQ(range.type->kind, TypeKind::kFloat);
}

TEST(TypeRegistryTest, ListsOnlyComponentsByName) {
  TypeRegistry registry;
  registry.Enum<Shape>("Shape")
      .Value("box", Shape::kBox)
      .Value("sphere", Shape::kSphere);
  registry.Struct<Light>("Light").Field("range", &Light::range);
  registry.Component<Body>("Body")
      .Field("shape", &Body::shape)
      .Field("lights", &Body::lights);
  struct Another {};
  registry.Component<Another>("Another");

  std::vector<std::string> names;
  for (const auto& [name, info] : registry.components()) names.push_back(name);
  EXPECT_EQ(names, (std::vector<std::string>{"Another", "Body"}));

  const TypeInfo& lights = *registry.Find<Body>()->FindField("lights")->type;
  EXPECT_EQ(lights.kind, TypeKind::kList);
  EXPECT_EQ(lights.element->structure, registry.Find<Light>());
  EXPECT_EQ(registry.FindComponent("Light").status().code(),
            StatusCode::kNotFound);
}

TEST(TypeRegistryTest, SuggestsASimilarComponent) {
  TypeRegistry registry;
  registry.Component<Light>("PointLight");
  EXPECT_EQ(registry.FindComponent("pointlight").status().message(),
            "unknown component \"pointlight\"; did you mean \"PointLight\"?");
  EXPECT_EQ(registry.Find<Body>(), nullptr);
}

TEST(TypeRegistryDeathTest, CatchesMistakesInRegistration) {
  TypeRegistry registry;
  auto light = registry.Component<Light>("Light");
  light.Field("range", &Light::range);
  EXPECT_DEATH(registry.Component<Light>("Again"), "type registered twice");
  EXPECT_DEATH(registry.Component<Body>("Light"), "name registered twice");
  EXPECT_DEATH(registry.Component<Body>("not valid"), "identifiers");
  EXPECT_DEATH(light.Field("range", &Light::range), "field registered twice");
  EXPECT_DEATH(light.Field("a-b", &Light::color), "identifiers");
  EXPECT_DEATH(light.Range(20, 30), "invalid default");
  EXPECT_DEATH(light.Asset("Mesh"), "not an asset");
  EXPECT_DEATH(registry.Component<Body>("Body").Field("shape", &Body::shape),
               "register enums and structs before");
}

}  // namespace
}  // namespace moengine
