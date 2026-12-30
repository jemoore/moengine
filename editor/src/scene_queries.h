// What commands tell about entities, of the edited scene or the running game.

#ifndef MOENGINE_EDITOR_SRC_SCENE_QUERIES_H_
#define MOENGINE_EDITOR_SRC_SCENE_QUERIES_H_

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/scene.h"

namespace moengine {

// RegisterSceneCommands registers these structs.
struct QueryRequest {
  std::string name;
  std::string tag;
  std::string component;
  int offset = 0;
  int limit = 200;
};
struct EntitySummary {
  EntityId entity;
  std::string name;
  EntityId parent;
  int depth = 0;
  int child_count = 0;
  std::vector<std::string> tags;
  std::vector<std::string> components;
};
struct EntityList {
  std::vector<EntitySummary> entities;
  int total = 0;
  std::optional<int> next_offset;
};

struct EntityDetails {
  EntityId entity;
  std::string name;
  std::vector<std::string> tags;
  EntityId parent;
  std::vector<EntityId> children;
  Json components = Json::object();
  std::vector<std::string> unknown_components;
  Vec3 rotation_degrees = Vec3(0.0f);
  Vec3 world_position = Vec3(0.0f);
  AssetRef prefab;
  bool is_prefab_part = false;
  int revision = 0;
};

// Collects one page of a longer list.
class EntityPage {
 public:
  EntityPage(const Scene& scene, int offset, int limit)
      : scene_(scene), offset_(offset), limit_(limit) {}

  void Add(Entity entity, int depth);
  EntityList Take() { return std::move(list_); }

 private:
  const Scene& scene_;
  const int offset_;
  const int limit_;
  EntityList list_;
};

// Calls `visit(entity, depth)` in the order of the hierarchy, for `root` or
// everything, up to `max_depth`.
template <typename Function>
void VisitTree(const Scene& scene, Entity root, std::optional<int> max_depth,
               const Function& visit) {
  std::vector<std::pair<Entity, int>> remaining;
  const auto add = [&](std::span<const Entity> entities, int depth) {
    if (max_depth && depth > *max_depth) return;
    for (size_t i = entities.size(); i-- > 0;) {
      remaining.emplace_back(entities[i], depth);
    }
  };
  if (root == kNullEntity) {
    add(scene.Roots(), 0);
  } else {
    remaining.emplace_back(root, 0);
  }
  while (!remaining.empty()) {
    const auto [entity, depth] = remaining.back();
    remaining.pop_back();
    visit(entity, depth);
    add(scene.Children(entity), depth + 1);
  }
}

// Finds what matches all conditions.
StatusOr<EntityList> QueryEntities(const Scene& scene,
                                   const QueryRequest& request);

// Everything but the revision.
StatusOr<EntityDetails> DescribeEntity(const Scene& scene, Entity entity);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_SCENE_QUERIES_H_
