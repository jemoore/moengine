#include "moengine/script/math_functions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "moengine/core/math.h"

namespace moengine {
namespace {

// Zero stays zero.
template <typename V>
V Normalized(const V& v) {
  const float length = glm::length(v);
  return length > 0 ? v / length : v;
}

// In degrees, from 0 to 180. Exact for small angles too, unlike acos.
float AngleBetween(const Vec3& a, const Vec3& b) {
  return glm::degrees(
      std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b)));
}

template <typename V>
void RegisterVector(FunctionRegistry& f, const std::string& name) {
  f.Add(name + ":length", {"self"}, "The length.",
        [](const V& v) { return glm::length(v); });
  f.Add(name + ":length_squared", {"self"},
        "The square of the length, which is faster to compute.",
        [](const V& v) { return glm::dot(v, v); });
  f.Add(name + ":normalized", {"self"},
        "The same direction with length 1. Zero stays zero.",
        [](const V& v) { return Normalized(v); });
  f.Add(name + ":dot", {"self", "other"},
        "The sum of the products of the fields.",
        [](const V& a, const V& b) { return glm::dot(a, b); });
  f.Add(name + ":distance", {"self", "other"}, "How far apart two points are.",
        [](const V& a, const V& b) { return glm::distance(a, b); });
  f.Add(name + ":lerp", {"self", "other", "t"},
        "A point on the way to the other one: 0 is here and 1 is there.",
        [](const V& a, const V& b, float t) { return glm::mix(a, b, t); });
  f.AddConstant(name + ".zero", "All fields are 0.", V(0));
  f.AddConstant(name + ".one", "All fields are 1.", V(1));
}

void RegisterVectors(FunctionRegistry& f) {
  f.Add("Vec2.new", {"x", "y"}, "A vector. Written as `Vec2(x, y)`.",
        [](float x, float y) { return Vec2(x, y); });
  f.Add("Vec3.new", {"x", "y", "z"},
        "A vector. Written as `Vec3(x, y, z)`. Y is up.",
        [](float x, float y, float z) { return Vec3(x, y, z); });
  f.Add("Vec4.new", {"x", "y", "z", "w"},
        "A vector. Written as `Vec4(x, y, z, w)`.",
        [](float x, float y, float z, float w) { return Vec4(x, y, z, w); });
  RegisterVector<Vec2>(f, "Vec2");
  RegisterVector<Vec3>(f, "Vec3");
  RegisterVector<Vec4>(f, "Vec4");

  f.Add("Vec3:cross", {"self", "other"}, "A vector at a right angle to both.",
        [](const Vec3& a, const Vec3& b) { return glm::cross(a, b); });
  f.Add("Vec3:angle", {"self", "other"},
        "The angle between two directions, in degrees from 0 to 180.",
        [](const Vec3& a, const Vec3& b) { return AngleBetween(a, b); });
  f.Add("Vec3:reflect", {"self", "normal"},
        "The direction after bouncing off a surface with this normal.",
        [](const Vec3& v, const Vec3& normal) {
          return glm::reflect(v, Normalized(normal));
        });
  f.AddConstant("Vec3.up", "(0, 1, 0)", kWorldUp);
  f.AddConstant("Vec3.down", "(0, -1, 0)", -kWorldUp);
  f.AddConstant("Vec3.forward", "(0, 0, -1)", kWorldForward);
  f.AddConstant("Vec3.back", "(0, 0, 1)", -kWorldForward);
  f.AddConstant("Vec3.right", "(1, 0, 0)", Vec3(1, 0, 0));
  f.AddConstant("Vec3.left", "(-1, 0, 0)", Vec3(-1, 0, 0));
}

// Nothing if the directions are zero or along the same line.
std::optional<Quat> LookRotation(const Vec3& forward, const Vec3& up) {
  const Vec3 back = -Normalized(forward);
  const Vec3 right = glm::cross(Normalized(up), back);
  if (!(glm::length(right) > 1e-6f)) return std::nullopt;
  const Vec3 x = glm::normalize(right);
  return glm::normalize(glm::quat_cast(Mat3(x, glm::cross(back, x), back)));
}

void RegisterRotations(FunctionRegistry& f) {
  f.Add("Quat.new", {"x", "y", "z", "w"},
        "A rotation from the four numbers of a quaternion. Usually one of the "
        "other functions is easier.",
        [](float x, float y, float z, float w) { return Quat(w, x, y, z); });
  f.AddConstant("Quat.identity", "No rotation.", glm::identity<Quat>());
  f.Add("Quat.from_euler", {"x", "y", "z"},
        "A rotation from angles in degrees: x is pitch, y is yaw and z is "
        "roll. Roll happens first, then pitch, then yaw.",
        [](float x, float y, float z) {
          return QuatFromEulerDegrees({x, y, z});
        });
  f.Add("Quat.from_axis_angle", {"axis", "degrees"},
        "A rotation around an axis.",
        [](const Vec3& axis, float degrees) -> StatusOr<Quat> {
          if (!(glm::length(axis) > 0)) {
            return Status(StatusCode::kInvalidArgument,
                          "the axis must not be zero");
          }
          return glm::angleAxis(glm::radians(degrees), glm::normalize(axis));
        });
  f.Add(
      "Quat.look_rotation", {"forward", "up"},
      "The rotation of something that looks in a direction. `up` says where "
      "its top points, as far as possible, and is Vec3.up if left out.",
      [](const Vec3& forward, const std::optional<Vec3>& up) -> StatusOr<Quat> {
        const std::optional<Quat> rotation =
            LookRotation(forward, up.value_or(kWorldUp));
        if (!rotation) {
          return Status(StatusCode::kInvalidArgument,
                        "the directions must not be zero or on one line");
        }
        return *rotation;
      });
  f.Add("Quat:euler", {"self"},
        "The angles in degrees that Quat.from_euler takes.",
        [](const Quat& q) { return EulerDegreesFromQuat(Normalized(q)); });
  f.Add("Quat:inverse", {"self"}, "The rotation back.",
        [](const Quat& q) { return glm::conjugate(Normalized(q)); });
  f.Add("Quat:normalized", {"self"}, "The same rotation with length 1.",
        [](const Quat& q) { return Normalized(q); });
  f.Add("Quat:dot", {"self", "other"}, "The sum of the products of the fields.",
        [](const Quat& a, const Quat& b) { return glm::dot(a, b); });
  f.Add("Quat:angle", {"self", "other"},
        "How far one rotation is from another, in degrees from 0 to 180.",
        [](const Quat& a, const Quat& b) {
          const Quat difference = glm::conjugate(Normalized(a)) * Normalized(b);
          const float sine =
              glm::length(Vec3(difference.x, difference.y, difference.z));
          return glm::degrees(2 * std::atan2(sine, std::abs(difference.w)));
        });
  f.Add("Quat:slerp", {"self", "other", "t"},
        "A rotation on the shortest way to the other one: 0 is this one and 1 "
        "is the other.",
        [](const Quat& a, const Quat& b, float t) {
          return glm::slerp(Normalized(a), Normalized(b), t);
        });
}

StatusOr<Color> ColorFromHex(std::string_view text) {
  const Status wrong(
      StatusCode::kInvalidArgument,
      std::format("\"{}\" is not a color such as \"#ff8000\"", text));
  if (text.starts_with('#')) text.remove_prefix(1);
  if (text.size() != 6 && text.size() != 8) return wrong;
  std::array<float, 4> channels = {0, 0, 0, 1};
  for (size_t i = 0; i < text.size(); ++i) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    const char c = text[i];
    const char lower =
        c >= 'A' && c <= 'F' ? static_cast<char>(c - 'A' + 'a') : c;
    const size_t digit = kDigits.find(lower);
    if (digit == std::string_view::npos) return wrong;
    float& channel = channels.at(i / 2);
    channel = i % 2 == 0 ? static_cast<float>(digit) * 16
                         : (channel + static_cast<float>(digit)) / 255;
  }
  return Color{.r = LinearFromSrgb(channels[0]),
               .g = LinearFromSrgb(channels[1]),
               .b = LinearFromSrgb(channels[2]),
               .a = channels[3]};
}

std::string HexFromColor(const Color& color) {
  const auto byte = [](float value) {
    // Written so that NaN becomes 0.
    const float limited = value > 0 ? std::min(value, 1.0f) : 0.0f;
    return static_cast<int>(std::lround(limited * 255));
  };
  return std::format("#{:02x}{:02x}{:02x}{:02x}", byte(SrgbFromLinear(color.r)),
                     byte(SrgbFromLinear(color.g)),
                     byte(SrgbFromLinear(color.b)), byte(color.a));
}

void RegisterColors(FunctionRegistry& f) {
  f.Add("Color.new", {"r", "g", "b", "a"},
        "A color from linear channels, which can be above 1 for bright light. "
        "Written as `Color(r, g, b, a)`. `a` is 1 if left out, which is "
        "opaque.",
        [](float r, float g, float b, const std::optional<float>& a) {
          return Color{.r = r, .g = g, .b = b, .a = a.value_or(1)};
        });
  f.Add("Color.from_hex", {"text"},
        "The color that is written like this in design programs, such as "
        "\"#ff8000\" or, with opacity, \"#ff800080\".",
        [](const std::string& text) { return ColorFromHex(text); });
  f.Add("Color:to_hex", {"self"}, "The text for Color.from_hex, with opacity.",
        [](const Color& color) { return HexFromColor(color); });
  f.Add("Color:lerp", {"self", "other", "t"},
        "A mixture: 0 is this color and 1 is the other.",
        [](const Color& a, const Color& b, float t) {
          return Color{.r = glm::mix(a.r, b.r, t),
                       .g = glm::mix(a.g, b.g, t),
                       .b = glm::mix(a.b, b.b, t),
                       .a = glm::mix(a.a, b.a, t)};
        });
  f.AddConstant("Color.white", "(1, 1, 1)", Color{});
  f.AddConstant("Color.black", "(0, 0, 0)", Color{.r = 0, .g = 0, .b = 0});
  f.AddConstant("Color.red", "(1, 0, 0)", Color{.r = 1, .g = 0, .b = 0});
  f.AddConstant("Color.green", "(0, 1, 0)", Color{.r = 0, .g = 1, .b = 0});
  f.AddConstant("Color.blue", "(0, 0, 1)", Color{.r = 0, .g = 0, .b = 1});
  f.AddConstant("Color.clear", "Invisible.",
                Color{.r = 0, .g = 0, .b = 0, .a = 0});
}

}  // namespace

void RegisterMathFunctions(FunctionRegistry& functions) {
  RegisterVectors(functions);
  RegisterRotations(functions);
  RegisterColors(functions);
}

}  // namespace moengine
