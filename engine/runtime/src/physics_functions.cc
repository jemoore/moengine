#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "game_functions.h"
#include "moengine/physics/components.h"
#include "moengine/physics/physics_world.h"
#include "script_options.h"

namespace moengine {
namespace {

StatusOr<QueryOptions> ReadQueryOptions(
    const PhysicsWorld& world, const std::optional<ScriptTable>& table) {
  std::optional<std::vector<std::string>> layers;
  QueryOptions result;
  ScriptOptions options(table);
  options.Read("layers", layers);
  options.Read("triggers", result.triggers);
  options.Read("ignore", result.ignore);
  MO_RETURN_IF_ERROR(options.Finish());
  if (layers) {
    result.layers = 0;
    for (const std::string& name : *layers) {
      MO_ASSIGN_OR_RETURN(const int layer, world.layers().Find(name));
      result.layers |= uint32_t{1} << layer;
    }
  }
  return result;
}

ScriptTable HitToScript(const QueryHit& hit) {
  ScriptTable table;
  table.Set("entity", hit.body);
  table.Set("collider", hit.collider);
  table.Set("point", hit.point);
  table.Set("normal", hit.normal);
  table.Set("distance", static_cast<double>(hit.distance));
  return table;
}

std::optional<ScriptTable> HitToScript(const std::optional<QueryHit>& hit) {
  if (!hit) return std::nullopt;
  return HitToScript(*hit);
}

void RegisterQueries(FunctionRegistry& f, PhysicsSystem& physics) {
  f.Add("Physics.raycast", {"origin", "direction", "distance", "options"},
        "The closest collider that a ray hits, or nil. The result has "
        "`entity`, which is the body or, without one, the collider, "
        "`collider`, `point`, `normal` and `distance`. Options are `layers`, "
        "a list of names, `triggers`, which is true to find them too, and "
        "`ignore`, an entity.",
        [&physics](const Vec3& origin, const Vec3& direction, float distance,
                   const std::optional<ScriptTable>& options)
            -> StatusOr<std::optional<ScriptTable>> {
          PhysicsWorld& world = physics.world();
          MO_ASSIGN_OR_RETURN(const QueryOptions query,
                              ReadQueryOptions(world, options));
          return HitToScript(world.Raycast(origin, direction, distance, query));
        });
  f.Add("Physics.raycast_all", {"origin", "direction", "distance", "options"},
        "A list of all colliders that a ray hits, from near to far. Otherwise "
        "like Physics.raycast.",
        [&physics](const Vec3& origin, const Vec3& direction, float distance,
                   const std::optional<ScriptTable>& options)
            -> StatusOr<std::vector<ScriptTable>> {
          PhysicsWorld& world = physics.world();
          MO_ASSIGN_OR_RETURN(const QueryOptions query,
                              ReadQueryOptions(world, options));
          std::vector<ScriptTable> hits;
          for (const QueryHit& hit :
               world.RaycastAll(origin, direction, distance, query)) {
            hits.push_back(HitToScript(hit));
          }
          return hits;
        });
  f.Add("Physics.sphere_cast",
        {"origin", "radius", "direction", "distance", "options"},
        "The first collider that a moving sphere hits, or nil. "
        "The radius and the distance are at most 10000. "
        "Otherwise like Physics.raycast.",
        [&physics](const Vec3& origin, float radius, const Vec3& direction,
                   float distance, const std::optional<ScriptTable>& options)
            -> StatusOr<std::optional<ScriptTable>> {
          PhysicsWorld& world = physics.world();
          MO_ASSIGN_OR_RETURN(const QueryOptions query,
                              ReadQueryOptions(world, options));
          return HitToScript(
              world.SphereCast(origin, radius, direction, distance, query));
        });
  f.Add("Physics.overlap_box", {"center", "size", "rotation", "options"},
        "A list of the entities whose colliders touch a box. Options are as "
        "for Physics.raycast.",
        [&physics](const Vec3& center, const Vec3& size,
                   const std::optional<Quat>& rotation,
                   const std::optional<ScriptTable>& options)
            -> StatusOr<std::vector<Entity>> {
          PhysicsWorld& world = physics.world();
          MO_ASSIGN_OR_RETURN(const QueryOptions query,
                              ReadQueryOptions(world, options));
          return world.OverlapBox(
              center, size, rotation.value_or(glm::identity<Quat>()), query);
        });
  f.Add("Physics.overlap_sphere", {"center", "radius", "options"},
        "A list of the entities whose colliders touch a sphere. Options are as "
        "for Physics.raycast.",
        [&physics](const Vec3& center, float radius,
                   const std::optional<ScriptTable>& options)
            -> StatusOr<std::vector<Entity>> {
          PhysicsWorld& world = physics.world();
          MO_ASSIGN_OR_RETURN(const QueryOptions query,
                              ReadQueryOptions(world, options));
          return world.OverlapSphere(center, radius, query);
        });
}

void RegisterSettings(FunctionRegistry& f, PhysicsSystem& physics) {
  f.AddProperty(
      "Physics.gravity",
      "Meters per second squared. A new scene starts with that of the project.",
      [&physics] { return physics.world().gravity(); },
      [&physics](const Vec3& gravity) -> Status {
        if (!std::isfinite(gravity.x + gravity.y + gravity.z)) {
          return Status(StatusCode::kInvalidArgument,
                        "the gravity is not finite");
        }
        physics.world().SetGravity(gravity);
        return OkStatus();
      });
  f.Add("Physics.set_layer_collision", {"a", "b", "enabled"},
        "Whether colliders in two layers can touch each other. A new scene "
        "starts with the settings of the project.",
        [&physics](const std::string& a, const std::string& b,
                   bool enabled) -> Status {
          PhysicsWorld& world = physics.world();
          MO_ASSIGN_OR_RETURN(const int first, world.layers().Find(a));
          MO_ASSIGN_OR_RETURN(const int second, world.layers().Find(b));
          world.SetLayerCollision(first, second, enabled);
          return OkStatus();
        });
}

// Moves the entity in the world, which physics sees as a movement.
Status MoveKinematic(FunctionRegistry& f, Engine& engine,
                     const ComponentRef& self, const Vec3& position,
                     const std::optional<Quat>& rotation) {
  const Scene& scene = engine.scene();
  const RigidBody* const body = scene.IsAlive(self.entity)
                                    ? scene.TryGet<RigidBody>(self.entity)
                                    : nullptr;
  if (!body || body->type != BodyType::kKinematic) {
    return Status(StatusCode::kFailedPrecondition,
                  "this needs a kinematic body");
  }
  const ComponentRef transform{
      .entity = self.entity,
      .type = scene.components().types().Find<Transform>()};
  const auto set = [&](std::string_view property, ScriptValue value) {
    const std::vector<ScriptValue> arguments = {transform, std::move(value)};
    return f.FindProperty("Transform", true, property)->set(arguments).status();
  };
  if (rotation) MO_RETURN_IF_ERROR(set("world_rotation", *rotation));
  return set("world_position", position);
}

void RegisterRigidBody(FunctionRegistry& f, const GameParts& game) {
  PhysicsSystem& physics = *game.physics;
  f.AddProperty(
      "RigidBody:velocity", "Meters per second.",
      [&physics](const ComponentRef& self) {
        return physics.world().Velocity(self.entity);
      },
      [&physics](const ComponentRef& self, const Vec3& velocity) {
        return physics.world().SetVelocity(self.entity, velocity);
      });
  f.AddProperty(
      "RigidBody:angular_velocity",
      "Radians per second, around the axis along which it points.",
      [&physics](const ComponentRef& self) {
        return physics.world().AngularVelocity(self.entity);
      },
      [&physics](const ComponentRef& self, const Vec3& velocity) {
        return physics.world().SetAngularVelocity(self.entity, velocity);
      });
  f.Add("RigidBody:add_force", {"self", "force", "point"},
        "Pushes the body during the next step, in newtons. Call it in each "
        "on_fixed_update to go on pushing. `point` is in the world, and the "
        "center of mass if it is left out.",
        [&physics](const ComponentRef& self, const Vec3& force,
                   const std::optional<Vec3>& point) {
          return physics.world().AddForce(self.entity, force, point);
        });
  f.Add("RigidBody:add_impulse", {"self", "impulse", "point"},
        "Changes the velocity at once, in newton seconds. `point` is as for "
        "add_force.",
        [&physics](const ComponentRef& self, const Vec3& impulse,
                   const std::optional<Vec3>& point) {
          return physics.world().AddImpulse(self.entity, impulse, point);
        });
  f.Add("RigidBody:add_torque", {"self", "torque"},
        "Turns the body during the next step, in newton meters.",
        [&physics](const ComponentRef& self, const Vec3& torque) {
          return physics.world().AddTorque(self.entity, torque);
        });
  f.Add(
      "RigidBody:move_kinematic", {"self", "position", "rotation"},
      "Moves a kinematic body to a place in the world during the next step, "
      "so that it pushes what is in the way.",
      [&f, engine = game.engine](const ComponentRef& self, const Vec3& position,
                                 const std::optional<Quat>& rotation) {
        return MoveKinematic(f, *engine, self, position, rotation);
      });
  f.Add("RigidBody:sleep", {"self"},
        "Stops simulating the body until something touches it.",
        [&physics](const ComponentRef& self) {
          return physics.world().Sleep(self.entity);
        });
  f.Add("RigidBody:wake", {"self"}, "Ends sleep.",
        [&physics](const ComponentRef& self) {
          return physics.world().Wake(self.entity);
        });
}

void RegisterCharacter(FunctionRegistry& f, PhysicsSystem& physics) {
  f.Add("CharacterController:move", {"self", "velocity"},
        "Moves the character during the next step, as far as nothing is in the "
        "way. Call it in each on_fixed_update. Add gravity to the velocity "
        "while the character is not on the ground.",
        [&physics](const ComponentRef& self, const Vec3& velocity) {
          return physics.world().MoveCharacter(self.entity, velocity);
        });
  f.Add("CharacterController:velocity", {"self"},
        "How the character really moved in the last step.",
        [&physics](const ComponentRef& self) {
          return physics.world().Velocity(self.entity);
        });
  f.Add("CharacterController:is_grounded", {"self"},
        "Whether it stands on something that is not too steep.",
        [&physics](const ComponentRef& self) {
          return physics.world().IsGrounded(self.entity);
        });
  f.Add("CharacterController:ground_normal", {"self"},
        "Points away from the ground. Nil in the air.",
        [&physics](const ComponentRef& self) {
          return physics.world().GroundNormal(self.entity);
        });
}

}  // namespace

void RegisterPhysicsFunctions(FunctionRegistry& f, const GameParts& game) {
  RegisterQueries(f, *game.physics);
  RegisterSettings(f, *game.physics);
  RegisterRigidBody(f, game);
  RegisterCharacter(f, *game.physics);
}

}  // namespace moengine
