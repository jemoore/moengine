#include "moengine/script/math_functions.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "moengine/core/log.h"
#include "moengine/script/script_vm.h"

namespace moengine {
namespace {

using testing::HasSubstr;

class MathFunctionsTest : public testing::Test {
 protected:
  MathFunctionsTest() { RegisterMathFunctions(functions_); }

  // Runs code that ends with an error unless everything is right.
  void Check(std::string_view code) {
    const std::string start =
        "local function near(a, b) return math.abs(a - b) < 1e-4 end "
        "local function same(a, b) return a:distance(b) < 1e-4 end ";
    const StatusOr<ScriptValue> result =
        vm_.Run(start + std::string(code), "test");
    EXPECT_TRUE(result.ok()) << code << "\n" << result.status();
  }
  std::string Error(std::string_view code) {
    const StatusOr<ScriptValue> value = vm_.Run(code, "test");
    return value.ok() ? "no error" : value.status().message();
  }

  Logger logger_;
  FunctionRegistry functions_;
  // Reads the registry when a test first uses it.
  struct Lazy {
    MathFunctionsTest& test;
    std::unique_ptr<ScriptVm> vm;
    StatusOr<ScriptValue> Run(std::string_view code, std::string_view name) {
      if (!vm) {
        vm = std::make_unique<ScriptVm>(
            test.functions_, ScriptVm::Options{.logger = &test.logger_});
      }
      return vm->Run(code, name);
    }
  } vm_{*this, nullptr};
};

TEST_F(MathFunctionsTest, Operators) {
  Check("assert(Vec3(1, 2, 3) + Vec3(1, 1, 1) == Vec3(2, 3, 4))");
  Check("assert(Vec3(1, 2, 3) - Vec3(1, 1, 1) == Vec3(0, 1, 2))");
  Check("assert(Vec3(1, 2, 3) * Vec3(2, 3, 4) == Vec3(2, 6, 12))");
  Check("assert(Vec3(1, 2, 3) * 2 == Vec3(2, 4, 6))");
  Check("assert(2 * Vec3(1, 2, 3) == Vec3(2, 4, 6))");
  Check("assert(Vec3(2, 4, 6) / 2 == Vec3(1, 2, 3))");
  Check("assert(Vec4(2, 4, 6, 8) / Vec4(1, 2, 3, 4) == Vec4(2, 2, 2, 2))");
  Check("assert(-Vec2(1, 2) == Vec2(-1, -2))");
  Check("assert(Color(1, 0, 0) + Color(0, 1, 0) == Color(1, 1, 0, 2))");
  Check("assert(Color(1, 0.5, 0) * 2 == Color(2, 1, 0, 2))");
  Check("assert(Vec3(1, 2, 3) ~= Vec3(1, 2, 4))");
  Check("assert(Vec2(0, 0) ~= Vec3(0, 0, 0))");
  EXPECT_THAT(Error("return Vec3(1, 2, 3) + 1"),
              HasSubstr("test:1: cannot compute Vec3 + number"));
  EXPECT_THAT(Error("return Vec3(1, 2, 3) + Vec2(1, 2)"),
              HasSubstr("Vec3 + Vec2"));
  EXPECT_THAT(Error("return Vec3.zero * Color.red"), HasSubstr("cannot"));
  EXPECT_THAT(Error("return 1 / Vec3.one"), HasSubstr("cannot"));
  EXPECT_THAT(Error("return Vec3.one + nil"), HasSubstr("cannot"));
}

TEST_F(MathFunctionsTest, Fields) {
  Check("local v = Vec4(1, 2, 3, 4) assert(v.x + v.y * v.z - v.w == 3)");
  Check("local c = Color(1, 2, 3) assert(c.r == 1 and c.b == 3 and c.a == 1)");
  Check("local q = Quat(1, 2, 3, 4) assert(q.x == 1 and q.w == 4)");
  Check("assert(tostring(Vec2(1.5, -2)) == 'Vec2(1.5, -2)')");
  Check("assert(tostring(Color.red) == 'Color(1, 0, 0, 1)')");
  EXPECT_THAT(Error("return Vec2(1, 2).z"),
              HasSubstr("a Vec2 has no field \"z\""));
  EXPECT_THAT(Error("return Vec3.zero.lenght"), HasSubstr("\"lenght\""));
  EXPECT_THAT(Error("return Vec3.zero[1]"), HasSubstr("no field"));
  EXPECT_THAT(Error("return Vec3.zero[nil]"), HasSubstr("no field"));
  EXPECT_THAT(Error("local v = Vec3(1, 2, 3) v.x = 5"),
              HasSubstr("create another Vec3"));
}

TEST_F(MathFunctionsTest, Vectors) {
  Check("assert(Vec3(3, 4, 0):length() == 5)");
  Check("assert(Vec2(3, 4):length_squared() == 25)");
  Check("assert(same(Vec3(0, 0, 9):normalized(), Vec3.back))");
  Check("assert(Vec3.zero:normalized() == Vec3.zero)");
  Check("assert(Vec4(1, 2, 3, 4):dot(Vec4.one) == 10)");
  Check("assert(Vec3.dot(Vec3.up, Vec3.down) == -1)");
  Check("assert(Vec2(0, 0):distance(Vec2(3, 4)) == 5)");
  Check("assert(Vec3.zero:lerp(Vec3(4, 8, 0), 0.25) == Vec3(1, 2, 0))");
  Check("assert(Vec3.right:cross(Vec3.up) == Vec3.back)");
  Check("assert(near(Vec3.up:angle(Vec3(1, 1, 0)), 45))");
  Check("assert(near(Vec3.up:angle(Vec3.down), 180))");
  Check("assert(same(Vec3(1, -1, 0):reflect(Vec3(0, 2, 0)), Vec3(1, 1, 0)))");
  Check("assert(Vec3.left + Vec3.right == Vec3.forward + Vec3.back)");
}

TEST_F(MathFunctionsTest, Rotations) {
  // Turning left by 90 degrees.
  Check(
      "local q = Quat.from_euler(0, 90, 0) "
      "assert(same(q * Vec3.forward, Vec3.left)) "
      "assert(same(q:inverse() * Vec3.left, Vec3.forward)) "
      "assert(same(q:euler(), Vec3(0, 90, 0))) "
      "assert(near(q:angle(Quat.identity), 90)) "
      "assert(near(Quat.identity:slerp(q, 0.5):angle(q), 45)) "
      "assert(same(q * q * Vec3.forward, Vec3.back)) "
      "assert(near(q:dot(q), 1))");
  Check(
      "assert(same(Quat.from_axis_angle(Vec3(0, 5, 0), 90) * Vec3.forward, "
      "Vec3.left))");
  Check(
      "assert(same(Quat.look_rotation(Vec3(3, 0, 0)) * Vec3.forward, "
      "Vec3.right))");
  Check(
      "assert(same(Quat.look_rotation(Vec3.down, Vec3.right) * Vec3.up, "
      "Vec3.right))");
  Check("assert(near(Quat(0, 0, 0, 2):normalized().w, 1))");
  EXPECT_THAT(Error("return Quat.look_rotation(Vec3.up)"),
              HasSubstr("on one line"));
  EXPECT_THAT(Error("return Quat.look_rotation(Vec3.zero)"),
              HasSubstr("must not be zero"));
  EXPECT_THAT(Error("return Quat.from_axis_angle(Vec3.zero, 1)"),
              HasSubstr("must not be zero"));
}

TEST_F(MathFunctionsTest, Colors) {
  Check("assert(Color.from_hex('#ffffff') == Color.white)");
  Check("assert(near(Color.from_hex('#808080').r, 0.21586))");
  Check("assert(near(Color.from_hex('00000080').a, 128 / 255))");
  Check("assert(Color.from_hex('#Ff8000'):to_hex() == '#ff8000ff')");
  Check("assert(Color(5, -1, 0/0):to_hex() == '#ff0000ff')");
  Check("assert(Color.black:lerp(Color.white, 0.5) == Color(0.5, 0.5, 0.5))");
  Check(
      "assert(Color.clear.a == 0 and Color.green.g == 1 "
      "and Color.blue.b == 1)");
  for (const char* const wrong : {"", "#fff", "#gggggg", "#ffffffff0", "red"}) {
    EXPECT_THAT(Error("Color.from_hex('" + std::string(wrong) + "')"),
                HasSubstr("is not a color"));
  }
}

}  // namespace
}  // namespace moengine
