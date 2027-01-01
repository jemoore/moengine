#include "moengine/reflect/fields.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {
namespace {

enum class Mode : uint8_t { kSlow = 3, kFast = 7 };

using testing::HasSubstr;

struct Part {
  std::string label = "part";
  float weight = 2;
  friend bool operator==(const Part&, const Part&) = default;
};

// One field of each supported type.
struct Everything {
  bool flag = true;
  int number = -5;
  uint8_t small = 1;
  uint32_t large = 0;
  float real = 0.1f;
  float limited = 0.01f;
  std::string text = "hi";
  Mode mode = Mode::kSlow;
  Vec2 v2 = {1, 2};
  Vec3 v3 = {1, 2, 3};
  Vec4 v4 = {1, 2, 3, 4};
  Quat rotation = glm::identity<Quat>();
  Color color;
  EntityId entity;
  AssetRef asset;
  std::vector<float> numbers;
  std::vector<std::vector<int>> nested;
  Part part = {.label = "special", .weight = 9};
  std::vector<Part> parts;
  std::optional<float> maybe;

  friend bool operator==(const Everything&, const Everything&) = default;
};

constexpr const char* kId = "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c11";

class FieldsTest : public testing::Test {
 protected:
  FieldsTest() {
    registry_.Enum<Mode>("Mode")
        .Value("slow", Mode::kSlow)
        .Value("fast", Mode::kFast);
    registry_.Struct<Part>("Part")
        .Field("label", &Part::label)
        .Field("weight", &Part::weight)
        .Range(0, 10);
    registry_.Component<Everything>("Everything")
        .Field("flag", &Everything::flag)
        .Field("number", &Everything::number)
        .Range(-10, 10)
        .Field("small", &Everything::small)
        .Field("large", &Everything::large)
        .Field("real", &Everything::real)
        .Field("limited", &Everything::limited)
        .Range(0.01, 0.7)
        .Field("text", &Everything::text)
        .Field("mode", &Everything::mode)
        .Field("v2", &Everything::v2)
        .Range(-100, 100)
        .Field("v3", &Everything::v3)
        .Field("v4", &Everything::v4)
        .Field("rotation", &Everything::rotation)
        .Field("color", &Everything::color)
        .Field("entity", &Everything::entity)
        .Field("asset", &Everything::asset)
        .Asset("Mesh")
        .Field("numbers", &Everything::numbers)
        .Range(0, 1)
        .Field("nested", &Everything::nested)
        .Field("part", &Everything::part)
        .Field("parts", &Everything::parts)
        .Field("maybe", &Everything::maybe)
        .Range(0, 1);
  }

  const StructInfo& info() const { return *registry_.Find<Everything>(); }

  // Sets one field from JSON text and returns the error message, or "".
  std::string Set(const char* field, const char* json) {
    const StatusOr<Json> value = ParseJson(json);
    EXPECT_TRUE(value.ok()) << value.status();
    return SetField(info(), field, *value, &object_).message();
  }

  std::string Get(const char* field) const {
    const StatusOr<Json> value = GetField(info(), field, &object_);
    return value.ok() ? value->dump() : value.status().message();
  }

  TypeRegistry registry_;
  Everything object_;
};

TEST_F(FieldsTest, SetsAndGetsEveryType) {
  const std::string asset =
      std::string(R"({"id":")") + kId + R"(","path":"a.glb#Box"})";
  const std::string entity = "\"" + std::string(kId) + "\"";
  const std::vector<std::pair<const char*, std::string>> values = {
      {"flag", "false"},
      {"number", "10"},
      {"small", "255"},
      {"large", "4294967295"},
      {"real", "0.3"},
      {"limited", "0.7"},
      {"text", R"("héllo\n")"},
      {"mode", R"("fast")"},
      {"v2", "[-1.5,0.2]"},
      {"v3", "[7,8,9]"},
      {"v4", "[7,8,9,1e-07]"},
      {"rotation", "[0,1,0,0]"},
      {"color", "[5,0.5,0,0.25]"},
      {"entity", entity},
      {"asset", asset},
      {"numbers", "[0,0.1,1]"},
      {"nested", "[[1,2],[],[3]]"},
      {"part", R"({"label":"x","weight":1})"},
      {"parts", R"([{"label":"a","weight":1},{"label":"b","weight":3}])"},
      {"maybe", "0.5"}};
  ASSERT_EQ(values.size(), info().fields.size());
  for (const auto& [field, json] : values) {
    EXPECT_NE(Get(field), json) << field;
    EXPECT_EQ(Set(field, json.c_str()), "") << field;
    EXPECT_EQ(Get(field), json) << field;
  }
  EXPECT_EQ(object_.rotation, Quat(0, 0, 1, 0));  // w, x, y, z
  EXPECT_EQ(object_.mode, Mode::kFast);

  // The whole object survives being saved and loaded.
  const StatusOr<Json> saved =
      GetFields(info(), &object_, FieldSelection::kChanged);
  ASSERT_TRUE(saved.ok()) << saved.status();
  EXPECT_EQ(saved->size(), values.size());
  Everything loaded;
  ASSERT_EQ(SetFields(info(), *saved, &loaded), OkStatus());
  EXPECT_EQ(loaded, object_);
  EXPECT_EQ(loaded.asset.path, "a.glb#Box");
}

TEST_F(FieldsTest, LeavesOutDefaults) {
  StatusOr<Json> saved = GetFields(info(), &object_, FieldSelection::kChanged);
  ASSERT_TRUE(saved.ok()) << saved.status();
  EXPECT_EQ(saved->dump(), "{}");
  EXPECT_EQ(GetFields(info(), &object_, FieldSelection::kAll)->size(),
            info().fields.size());

  // A struct is written in full: its default here is not that of its type.
  object_.part.weight = 2;
  saved = GetFields(info(), &object_, FieldSelection::kChanged);
  EXPECT_EQ(saved->dump(), R"({"part":{"label":"special","weight":2}})");
  Everything loaded;
  ASSERT_EQ(SetFields(info(), *saved, &loaded), OkStatus());
  EXPECT_EQ(loaded, object_);
}

TEST_F(FieldsTest, OptionalValuesCanBeNull) {
  EXPECT_EQ(Get("maybe"), "null");
  EXPECT_EQ(Set("maybe", "0"), "");
  EXPECT_EQ(object_.maybe, 0.0f);
  EXPECT_THAT(Set("maybe", "2"), HasSubstr("must be from 0"));
  EXPECT_THAT(Set("maybe", "\"x\""), HasSubstr("expected a number"));
  EXPECT_EQ(object_.maybe, 0.0f);
  EXPECT_EQ(Set("maybe", "null"), "");
  EXPECT_EQ(object_.maybe, std::nullopt);
}

TEST_F(FieldsTest, ReplacesStructsAndListsAsAWhole) {
  EXPECT_EQ(Set("part", "{}"), "");
  EXPECT_EQ(object_.part, Part());
  object_.numbers = {1, 1, 1};
  EXPECT_EQ(Set("numbers", "[0]"), "");
  EXPECT_EQ(object_.numbers, std::vector<float>{0});
}

TEST_F(FieldsTest, RejectsBadValues) {
  const Everything before = object_;
  const std::vector<std::array<const char*, 3>> cases = {
      {"flag", "1", ".flag: expected true or false"},
      {"number", "11", ".number: must be from -10.0 to 10.0"},
      {"number", "1.5", ".number: expected a whole number"},
      {"number", "\"1\"", ".number: expected a whole number"},
      {"number", "1e300", ".number: must be from -2147483648 to 2147483647"},
      {"small", "256", ".small: must be from 0 to 255"},
      {"small", "-1", ".small: must be from 0 to 255"},
      {"large", "18446744073709551615", ".large: must be from 0 to 4294967295"},
      {"real", "1e39", ".real: is not a finite 32-bit number"},
      {"real", "null", ".real: expected a number"},
      {"limited", "0.0099", ".limited: must be from 0.01 to 0.7"},
      {"text", "5", ".text: expected a string"},
      {"mode", "\"fsat\"",
       ".mode: unknown value \"fsat\"; did you mean \"fast\"?"},
      {"mode", "3", ".mode: expected a string"},
      {"v2", "[1,101]", ".v2[1]: must be from -100.0 to 100.0"},
      {"v3", "[1,2]", ".v3: expected a list of 3 numbers"},
      {"v3", "{}", ".v3: expected a list of 3 numbers"},
      {"v4", "[1,2,3,\"4\"]", ".v4[3]: expected a number"},
      {"rotation", "[0,0,0,0]",
       ".rotation: expected a quaternion [x, y, z, w] of length 1"},
      {"rotation", "[0,90,0,0]",
       ".rotation: expected a quaternion [x, y, z, w] of length 1"},
      {"rotation", "[0,3e38,3e38,3e38]",
       ".rotation: expected a quaternion [x, y, z, w] of length 1"},
      {"rotation", "[1,2]",
       ".rotation: expected angles in degrees [pitch, yaw, roll] or a "
       "quaternion [x, y, z, w]"},
      {"rotation", "[0,1e6,0]",
       ".rotation[1]: must be from -3600 to 3600 degrees"},
      {"rotation", "[0,\"90\",0]", ".rotation[1]: expected a number"},
      {"color", "[1,1]", ".color: expected a color [r, g, b] or [r, g, b, a]"},
      {"color", "[1,-1,1]", ".color[1]: must not be negative"},
      {"color", "[1,1,1,2]", ".color[3]: alpha must be from 0 to 1"},
      {"asset", "\"a.glb\"",
       R"(.asset: expected null or {"id": ..., "path": ...})"},
      {"numbers", "[0,2]", ".numbers[1]: must be from 0.0 to 1.0"},
      {"nested", "[[1],[2,true]]", ".nested[1][1]: expected a whole number"},
      {"parts", R"([{},{"weight":11}])",
       ".parts[1].weight: must be from 0.0 to 10.0"},
      {"parts", R"([{"wieght":1}])",
       ".parts[0]: unknown field \"wieght\"; did you mean \"weight\"?"}};
  for (const auto& [field, json, message] : cases) {
    EXPECT_EQ(Set(field, json), std::string("Everything") + message) << json;
  }
  EXPECT_NE(Set("entity", "\"not-an-id\""), "");
  EXPECT_NE(Set("asset", R"({"id":"x"})"), "");
  EXPECT_EQ(object_, before);
}

TEST_F(FieldsTest, RejectsValuesThatOnlyCodeCanProduce) {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  for (const double value : {kNan, kInfinity, -kInfinity}) {
    EXPECT_FALSE(SetField(info(), "real", value, &object_).ok());
    EXPECT_FALSE(SetField(info(), "number", value, &object_).ok());
  }
  EXPECT_EQ(SetField(info(), "text", "\xff", &object_).message(),
            "Everything.text: is not valid UTF-8");
  EXPECT_FALSE(SetField(info(), "mode", "\xff", &object_).ok());

  object_.parts.resize(2);
  object_.parts[1].weight = std::nanf("");
  EXPECT_EQ(Get("parts"), "Everything.parts[1].weight: is not a finite number");
  object_.mode = Mode{99};
  EXPECT_EQ(Get("mode"), "Everything.mode: has no name for 99");
}

TEST_F(FieldsTest, ChangesAllFieldsOrNone) {
  const StatusOr<Json> values =
      ParseJson(R"({"flag": false, "numbers": [1], "text": 3})");
  EXPECT_FALSE(SetFields(info(), *values, &object_).ok());
  EXPECT_EQ(object_, Everything());
  EXPECT_FALSE(SetFields(info(), Json::array(), &object_).ok());
  EXPECT_FALSE(SetFields(info(), Json(), &object_).ok());

  EXPECT_EQ(SetFields(info(), {{"flag", false}, {"number", 3.0}}, &object_),
            OkStatus());
  EXPECT_FALSE(object_.flag);
  EXPECT_EQ(object_.number, 3);
}

TEST_F(FieldsTest, ReportsUnknownFields) {
  EXPECT_EQ(Set("colour", "1"),
            "Everything: unknown field \"colour\"; did you mean \"color\"?");
  EXPECT_EQ(Get("colour"),
            "Everything: unknown field \"colour\"; did you mean \"color\"?");
}

TEST_F(FieldsTest, KeepsEveryFloatExactly) {
  std::mt19937 random(1);
  const auto check = [&](float value) {
    object_.real = value;
    const StatusOr<Json> json = GetField(info(), "real", &object_);
    ASSERT_TRUE(json.ok()) << json.status();
    // Through text, as in a file.
    const StatusOr<Json> read = ParseJson(json->dump());
    ASSERT_TRUE(read.ok()) << read.status();
    object_.real = 0;
    ASSERT_EQ(SetField(info(), "real", *read, &object_), OkStatus());
    EXPECT_EQ(std::bit_cast<uint32_t>(object_.real),
              std::bit_cast<uint32_t>(value))
        << json->dump();
  };
  for (const float value :
       {0.0f, -0.0f, 1.0f, 16777217.0f, std::numeric_limits<float>::max(),
        std::numeric_limits<float>::min(),
        std::numeric_limits<float>::denorm_min()}) {
    check(value);
  }
  for (int i = 0; i < 20000; ++i) {
    const auto value = std::bit_cast<float>(static_cast<uint32_t>(random()));
    if (std::isfinite(value)) check(value);
  }
}

TEST_F(FieldsTest, ReadsRotationsFromAngles) {
  EXPECT_EQ(Set("rotation", "[-90, 0, 0]"), "");
  // Turned down, forward (-Z) becomes down (-Y).
  const Vec3 down = object_.rotation * Vec3(0, 0, -1);
  EXPECT_NEAR(glm::distance(down, Vec3(0, -1, 0)), 0, 1e-6f);
  EXPECT_EQ(Set("rotation", "[10, 20, 30]"), "");
  EXPECT_EQ(object_.rotation, QuatFromEulerDegrees({10, 20, 30}));
}

TEST_F(FieldsTest, NormalizesQuaternionsOnlyIfNeeded) {
  EXPECT_EQ(Set("rotation", "[0, 1.005, 0, 0]"), "");
  EXPECT_EQ(object_.rotation, Quat(0, 0, 1, 0));

  std::mt19937 random(1);
  std::uniform_real_distribution<float> angle(-180, 180);
  for (int i = 0; i < 1000; ++i) {
    const Quat rotation = glm::normalize(
        QuatFromEulerDegrees({angle(random), angle(random), angle(random)}));
    object_.rotation = rotation;
    const StatusOr<Json> json = GetField(info(), "rotation", &object_);
    ASSERT_EQ(SetField(info(), "rotation", *json, &object_), OkStatus());
    EXPECT_EQ(object_.rotation, rotation);
  }
}

struct Link {
  EntityId target;
};
struct Links {
  EntityId first;
  int other = 0;
  std::vector<Link> more;
  std::optional<Link> last;
  std::optional<Link> none;
};

TEST(VisitEntityRefsTest, FindsAndChangesNestedReferences) {
  TypeRegistry registry;
  registry.Struct<Link>("Link").Field("target", &Link::target);
  registry.Component<Links>("Links")
      .Field("first", &Links::first)
      .Field("other", &Links::other)
      .Field("more", &Links::more)
      .Field("last", &Links::last)
      .Field("none", &Links::none);
  Links links = {.first = EntityId::Random(),
                 .more = {{EntityId::Random()}, {EntityId()}},
                 .last = Link{EntityId::Random()},
                 .none = {}};
  const std::vector<EntityId> expected = {links.first, links.more[0].target,
                                          EntityId(), links.last->target};

  std::vector<EntityId> found;
  const EntityId replacement = EntityId::Random();
  VisitEntityRefs(*registry.Find<Links>(), &links, [&](EntityId& id) {
    found.push_back(id);
    id = replacement;
  });
  EXPECT_EQ(found, expected);
  EXPECT_EQ(links.first, replacement);
  EXPECT_EQ(links.more[1].target, replacement);
  EXPECT_EQ(links.last->target, replacement);
  EXPECT_FALSE(links.none.has_value());
}

struct Look {
  AssetRef mesh;
  std::vector<AssetRef> materials;
  Json data = Json::object();
};
struct Looks {
  AssetRef any;
  std::optional<Look> look;
};

TEST(VisitAssetRefsTest, FindsNestedReferences) {
  TypeRegistry registry;
  registry.Struct<Look>("Look")
      .Field("mesh", &Look::mesh)
      .Asset("Mesh")
      .Field("materials", &Look::materials)
      .Asset("Material")
      .Field("data", &Look::data);
  registry.Component<Looks>("Looks")
      .Field("any", &Looks::any)
      .Field("look", &Looks::look);
  const auto reference = [](std::string path) {
    return AssetRef{.id = AssetId::Random(), .path = std::move(path)};
  };
  const AssetRef inside = reference("e");
  const Looks looks = {
      .any = reference("a"),
      .look = Look{.mesh = reference("b"),
                   // The one without an ID refers to nothing.
                   .materials = {reference("c"), AssetRef(), reference("d")},
                   .data = {{"list", {1, {{"asset", AssetRefToJson(inside)}}}},
                            {"wrong", {{"asset", "no reference"}}}}}};
  std::vector<std::string> found;
  VisitAssetRefs(*registry.Find<Looks>(), &looks,
                 [&](const AssetRef& asset, const std::string& type) {
                   found.push_back(asset.path + ":" + type);
                 });
  EXPECT_THAT(found, testing::ElementsAre("a:", "b:Mesh", "c:Material",
                                          "d:Material", "e:"));
}

TEST(CompleteAssetRefsTest, AddsTheIdsOfPaths) {
  TypeRegistry registry;
  registry.Struct<Look>("Look")
      .Field("mesh", &Look::mesh)
      .Asset("Mesh")
      .Field("materials", &Look::materials)
      .Asset("Material")
      .Field("data", &Look::data);
  registry.Component<Looks>("Looks")
      .Field("any", &Looks::any)
      .Field("look", &Looks::look);
  const StructInfo& info = *registry.Find<Looks>();
  const AssetRef known{.id = AssetId::Random(), .path = "a"};
  const auto find = [&](std::string_view path) -> StatusOr<AssetRef> {
    if (path == "a") return known;
    return Status(StatusCode::kNotFound, "no such asset");
  };
  const Json full = AssetRefToJson(known);
  const Json path = {{"path", "a"}};
  const Json other = {{"id", AssetId::Random().ToString()}, {"path", "gone"}};
  const auto values = [&](const Json& asset) {
    return Json{
        {"any", asset},
        {"look",
         {{"mesh", asset},
          {"materials", {asset, nullptr, other}},
          {"data", {{"list", {1, {{"asset", asset}}}}, {"no_asset", path}}}}}};
  };
  Json json = values(path);
  EXPECT_EQ(CompleteAssetRefs(info, find, json), OkStatus());
  EXPECT_EQ(json, values(full));
  EXPECT_EQ(CompleteAssetRefs(info, find, json), OkStatus());
  EXPECT_EQ(json, values(full));

  json = {{"look", {{"materials", {path, {{"path", "b"}}}}}}};
  const Status status = CompleteAssetRefs(info, find, json);
  EXPECT_EQ(status.code(), StatusCode::kNotFound);
  EXPECT_THAT(status.message(), HasSubstr("materials[1]: no such asset"));

  // SetFields explains other mistakes.
  for (const char* const text :
       {"3", R"({"nope": {"path": "b"}})", R"({"any": "a"})",
        R"({"any": {"path": 3}})", R"({"look": {"materials": {"path": "b"}}})",
        R"({"look": [1]})"}) {
    Json wrong = *ParseJson(text);
    EXPECT_EQ(CompleteAssetRefs(info, find, wrong), OkStatus()) << text;
    EXPECT_EQ(wrong, *ParseJson(text));
  }
}

struct Loose {
  Json data = Json::object();
};

class JsonFieldTest : public testing::Test {
 protected:
  static const StructInfo& Register(TypeRegistry& registry) {
    registry.Component<Loose>("Loose").Field("data", &Loose::data);
    return *registry.Find<Loose>();
  }
  TypeRegistry registry_;
  const StructInfo& info_ = Register(registry_);
  Loose loose_;
};

TEST_F(JsonFieldTest, HoldsAnyObject) {
  const Json data = {{"a", {1, 2, {{"b", nullptr}}}}, {"c", "d"}};
  ASSERT_EQ(SetField(info_, "data", data, &loose_), OkStatus());
  EXPECT_EQ(loose_.data, data);
  EXPECT_EQ(*GetField(info_, "data", &loose_), data);
}

TEST_F(JsonFieldTest, RefusesWhatFilesCannotHold) {
  for (const Json& wrong : {Json(5), Json::array(), Json(nullptr),
                            Json{{"a", std::nan("")}}, Json{{"a", "\xff"}}}) {
    EXPECT_FALSE(SetField(info_, "data", wrong, &loose_).ok());
  }
  EXPECT_EQ(loose_.data, Json::object());
}

TEST_F(JsonFieldTest, HasReferencesToEntities) {
  const EntityId first = EntityId::Random();
  const EntityId second = EntityId::Random();
  const auto reference = [](const EntityId& id) {
    return Json{{"entity", id.ToString()}};
  };
  // Only this exact form is a reference.
  const Json others = {{"wrong", {{"entity", "no ID"}}},
                       {"both", {{"entity", first.ToString()}, {"b", 1}}},
                       {"text", first.ToString()}};
  loose_.data = {{"one", reference(first)},
                 {"list", {1, reference(second)}},
                 {"others", others}};
  std::vector<EntityId> found;
  const EntityId replacement = EntityId::Random();
  VisitEntityRefs(info_, &loose_, [&](EntityId& id) {
    found.push_back(id);
    id = id == first ? replacement : EntityId();
  });
  EXPECT_THAT(found, testing::UnorderedElementsAre(first, second));
  const Json expected = {{"one", reference(replacement)},
                         {"list", {1, {{"entity", nullptr}}}},
                         {"others", others}};
  EXPECT_EQ(loose_.data, expected);
}

struct Versioned {
  float size = 1;
};

TEST(MigrateFieldsTest, UpgradesStepByStep) {
  TypeRegistry registry;
  registry.Component<Versioned>("Versioned", 3)
      .Field("size", &Versioned::size)
      // Version 2 renamed "radius" to "size".
      .MigrateFromNext([](Json& fields) {
        if (fields.contains("radius")) {
          fields["size"] = fields["radius"];
          fields.erase("radius");
        }
        return OkStatus();
      })
      // Version 3 stores the diameter.
      .MigrateFromNext([](Json& fields) {
        if (!fields.contains("size")) return OkStatus();
        if (!fields["size"].is_number()) {
          return Status(StatusCode::kInvalidArgument, "bad size");
        }
        fields["size"] = fields["size"].get<double>() * 2;
        return OkStatus();
      });
  const StructInfo& info = *registry.Find<Versioned>();
  EXPECT_EQ(*MigrateFields(info, 1, {{"radius", 2}}), Json({{"size", 4}}));
  EXPECT_EQ(*MigrateFields(info, 2, {{"size", 2}}), Json({{"size", 4}}));
  EXPECT_EQ(*MigrateFields(info, 3, {{"size", 2}}), Json({{"size", 2}}));

  EXPECT_EQ(MigrateFields(info, 1, {{"radius", "x"}}).status().message(),
            "Versioned: upgrading from version 2: bad size");
  EXPECT_EQ(MigrateFields(info, 4, {}).status().code(),
            StatusCode::kFailedPrecondition);
  EXPECT_EQ(MigrateFields(info, 0, {}).status().code(),
            StatusCode::kInvalidArgument);
}

TEST(MigrateFieldsTest, ReportsAMissingMigration) {
  TypeRegistry registry;
  registry.Component<Versioned>("Versioned", 2);
  EXPECT_EQ(MigrateFields(*registry.Find<Versioned>(), 1, {}).status().code(),
            StatusCode::kUnimplemented);
}

}  // namespace
}  // namespace moengine
