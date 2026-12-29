#include "moengine/physics/components.h"

#include <string_view>

namespace moengine {
namespace {

constexpr double kMinSize = 0.001;
constexpr double kMaxSize = 10'000;

template <typename Collider>
StructBuilder<Collider> AddCollider(ComponentRegistry& components,
                                    std::string_view name) {
  return components.Component<Collider>(name);
}

template <typename Collider>
void AddCommonFields(StructBuilder<Collider>& builder) {
  builder.Field("offset", &Collider::offset)
      .Unit("m")
      .Field("friction", &Collider::friction)
      .Doc("Two surfaces use the square root of the product.")
      .Range(0, 100)
      .Field("restitution", &Collider::restitution)
      .Doc("How much bounces back. The larger one of two surfaces counts.")
      .Range(0, 1)
      .Field("layer", &Collider::layer)
      .Doc("Decides what it collides with. Layers are set up in the project.")
      .Field("is_trigger", &Collider::is_trigger)
      .Doc("Reports what touches it, but stops nothing.");
}

}  // namespace

void RegisterPhysicsComponents(ComponentRegistry& components) {
  components.types()
      .Enum<BodyType>("BodyType")
      .Value("static", BodyType::kStatic)
      .Value("kinematic", BodyType::kKinematic)
      .Value("dynamic", BodyType::kDynamic);
  components.types()
      .Struct<AxisLocks>("AxisLocks")
      .Field("x", &AxisLocks::x)
      .Field("y", &AxisLocks::y)
      .Field("z", &AxisLocks::z);
  components.Component<RigidBody>("RigidBody")
      .Doc(
          "Moves the entity as one rigid body, with all colliders on it and "
          "below it.")
      .Field("type", &RigidBody::type)
      .Doc(
          "Physics moves dynamic bodies, which must be root entities. The game "
          "moves kinematic ones, which push others.")
      .Field("mass", &RigidBody::mass)
      .Range(0.001, 1e6)
      .Unit("kg")
      .Field("linear_damping", &RigidBody::linear_damping)
      .Doc("How much velocity is lost per second.")
      .Range(0, 100)
      .Field("angular_damping", &RigidBody::angular_damping)
      .Doc("How much rotation is lost per second.")
      .Range(0, 100)
      .Field("gravity_scale", &RigidBody::gravity_scale)
      .Range(-100, 100)
      .Field("lock_position", &RigidBody::lock_position)
      .Doc("Keeps it from moving along these axes of the world.")
      .Field("lock_rotation", &RigidBody::lock_rotation)
      .Doc("Keeps it from turning around these axes of the world.")
      .Field("continuous", &RigidBody::continuous)
      .Doc("Keeps small, fast bodies from passing through thin walls. Slower.");

  auto box = AddCollider<BoxCollider>(components, "BoxCollider");
  box.Doc("Lets things touch a box.")
      .Field("size", &BoxCollider::size)
      .Range(kMinSize, kMaxSize)
      .Unit("m");
  AddCommonFields(box);
  auto sphere = AddCollider<SphereCollider>(components, "SphereCollider");
  sphere.Doc("Lets things touch a sphere.")
      .Field("radius", &SphereCollider::radius)
      .Range(kMinSize, kMaxSize)
      .Unit("m");
  AddCommonFields(sphere);
  auto capsule = AddCollider<CapsuleCollider>(components, "CapsuleCollider");
  capsule.Doc("Lets things touch a cylinder with round ends, along the Y axis.")
      .Field("radius", &CapsuleCollider::radius)
      .Range(kMinSize, kMaxSize)
      .Unit("m")
      .Field("height", &CapsuleCollider::height)
      .Doc("Including both round ends.")
      .Range(kMinSize, kMaxSize)
      .Unit("m");
  AddCommonFields(capsule);
  auto mesh = AddCollider<MeshCollider>(components, "MeshCollider");
  mesh.Doc("Lets things touch a mesh.")
      .Field("mesh", &MeshCollider::mesh)
      .Asset("mesh")
      .Field("convex", &MeshCollider::convex)
      .Doc(
          "Uses the smallest convex shape around the mesh. Faster, and "
          "required "
          "for dynamic bodies.");
  AddCommonFields(mesh);
  components.Component<CharacterController>("CharacterController")
      .Doc(
          "Lets the game move the entity like a person, who slides along walls "
          "and climbs steps. Must be a root entity.")
      .Field("height", &CharacterController::height)
      .Doc("Including both round ends.")
      .Range(kMinSize, kMaxSize)
      .Unit("m")
      .Field("radius", &CharacterController::radius)
      .Range(kMinSize, kMaxSize)
      .Unit("m")
      .Field("offset", &CharacterController::offset)
      .Doc("Of the middle. The position of the entity is there if it is 0.")
      .Unit("m")
      .Field("max_slope", &CharacterController::max_slope)
      .Doc("It cannot climb steeper ground.")
      .Range(0, 1.5707)
      .Unit("rad")
      .Field("step_height", &CharacterController::step_height)
      .Doc("How high the steps are that it can climb.")
      .Range(0, 100)
      .Unit("m")
      .Field("push_force", &CharacterController::push_force)
      .Doc("How hard it can push dynamic bodies.")
      .Range(0, 1e6)
      .Unit("N")
      .Field("layer", &CharacterController::layer)
      .Doc("Decides what it collides with. Layers are set up in the project.");
}

}  // namespace moengine
