#include "moengine/reflect/json_schema.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {
namespace {

enum class Shape { kBox, kBall };

struct Step {
  std::string name;
  int count = 1;
};

struct Request {
  EntityId entity;
  EntityId parent;
  Shape shape = Shape::kBall;
  float mass = 2;
  uint8_t small = 3;
  bool flag = false;
  Color color;
  Quat rotation = glm::identity<Quat>();
  Vec3 position = Vec3(1, 2, 3);
  AssetRef mesh;
  std::optional<int> limit;
  Json fields = Json::object();
  std::vector<Step> steps;
};

class JsonSchemaTest : public testing::Test {
 protected:
  JsonSchemaTest() {
    registry_.Enum<Shape>("Shape")
        .Value("box", Shape::kBox)
        .Value("ball", Shape::kBall);
    registry_.Struct<Step>("Step")
        .Doc("One step.")
        .Field("name", &Step::name)
        .Required()
        .Field("count", &Step::count);
    registry_.Struct<Request>("Request")
        .Field("entity", &Request::entity)
        .Required()
        .Field("parent", &Request::parent)
        .Field("shape", &Request::shape)
        .Field("mass", &Request::mass)
        .Doc("How heavy it is.")
        .Range(0.5, 10)
        .Unit("kg")
        .Field("small", &Request::small)
        .Field("flag", &Request::flag)
        .Field("color", &Request::color)
        .Field("rotation", &Request::rotation)
        .Field("position", &Request::position)
        .Field("mesh", &Request::mesh)
        .Asset("Mesh")
        .Field("limit", &Request::limit)
        .Field("fields", &Request::fields)
        .Field("steps", &Request::steps);
  }

  const StructInfo& Info() const { return *registry_.Find<Request>(); }

  TypeRegistry registry_;
};

TEST_F(JsonSchemaTest, DescribesEveryKindOfField) {
  const auto expected = ParseJson(R"({
    "type": "object",
    "additionalProperties": false,
    "required": ["entity"],
    "properties": {
      "entity": {"type": "string", "format": "uuid"},
      "parent": {
        "anyOf": [{"type": "string", "format": "uuid"}, {"type": "null"}],
        "default": null},
      "shape": {"type": "string", "enum": ["box", "ball"], "default": "ball"},
      "mass": {"type": "number", "minimum": 0.5, "maximum": 10, "default": 2,
               "description": "How heavy it is. Unit: kg."},
      "small": {"type": "integer", "minimum": 0, "maximum": 255, "default": 3},
      "flag": {"type": "boolean", "default": false},
      "color": {"type": "array", "items": {"type": "number"}, "minItems": 3,
                "maxItems": 4, "default": [1, 1, 1, 1],
                "description": "Linear RGB or RGBA."},
      "rotation": {"type": "array", "items": {"type": "number"}, "minItems": 3,
                   "maxItems": 4, "default": [0, 0, 0, 1],
                   "description": "Quaternion [x, y, z, w], or angles in degrees [pitch, yaw, roll]."},
      "position": {"type": "array", "items": {"type": "number"}, "minItems": 3,
                   "maxItems": 3, "default": [1, 2, 3]},
      "mesh": {
        "anyOf": [
          {"type": "object", "additionalProperties": false,
           "description": "The path alone is enough.",
           "properties": {"id": {"type": "string", "format": "uuid"},
                          "path": {"type": "string"}}},
          {"type": "null"}],
        "default": null, "description": "Asset type: Mesh."},
      "limit": {
        "anyOf": [{"type": "integer", "minimum": -2147483648,
                   "maximum": 2147483647}, {"type": "null"}]},
      "fields": {"type": "object", "default": {}},
      "steps": {
        "type": "array", "default": [],
        "items": {
          "type": "object", "additionalProperties": false,
          "description": "One step.", "required": ["name"],
          "properties": {
            "name": {"type": "string"},
            "count": {"type": "integer", "minimum": -2147483648,
                      "maximum": 2147483647, "default": 1}}}}
    }})");
  ASSERT_EQ(expected.status(), OkStatus());
  const Json schema = JsonSchema(Info());
  EXPECT_EQ(schema, *expected) << Json::diff(schema, *expected).dump(1);
}

TEST_F(JsonSchemaTest, RequiredFieldsMustBePresent) {
  const std::string id = EntityId::Random().ToString();
  Request request;
  EXPECT_EQ(ReadStruct(Info(), {{"entity", id}}, &request), OkStatus());
  EXPECT_EQ(request.entity.ToString(), id);
  EXPECT_EQ(ReadStruct(Info(), Json::object(), &request).message(),
            "Request: \"entity\" is missing");
  EXPECT_EQ(ReadStruct(Info(), {{"entity", nullptr}}, &request).message(),
            "Request: \"entity\" is missing");
  EXPECT_EQ(ReadStruct(Info(), Json::array(), &request).message(),
            "Request: expected an object with fields");

  const Json step = {{"count", 2}};
  EXPECT_EQ(ReadStruct(Info(), {{"entity", id}, {"steps", Json::array({step})}},
                       &request)
                .message(),
            "Request.steps[0]: \"name\" is missing");
  // Changing some fields of a struct is something else.
  EXPECT_EQ(SetFields(Info(), {{"mass", 1}}, &request), OkStatus());
}

}  // namespace
}  // namespace moengine
