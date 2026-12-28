// Components for tests of the scene module.

#ifndef MOENGINE_SCENE_TESTS_TEST_COMPONENTS_H_
#define MOENGINE_SCENE_TESTS_TEST_COMPONENTS_H_

#include <string>
#include <vector>

#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

struct Health {
  int points = 100;
  std::string note;
};

struct Follow {
  EntityId target;
  std::vector<EntityId> others;
  float distance = 0.1f;
};

struct Marker {};  // Without fields.

inline void RegisterTestComponents(ComponentRegistry& components) {
  components.Component<Health>("Health", 2)
      .Field("points", &Health::points)
      .Range(0, 1000)
      .Field("note", &Health::note)
      // Version 1 called it "hp".
      .MigrateFromNext([](Json& fields) {
        if (!fields.is_object()) {
          return Status(StatusCode::kInvalidArgument, "expected an object");
        }
        if (fields.contains("hp")) {
          fields["points"] = fields["hp"];
          fields.erase("hp");
        }
        return OkStatus();
      });
  components.Component<Follow>("Follow")
      .Field("target", &Follow::target)
      .Field("others", &Follow::others)
      .Field("distance", &Follow::distance);
  components.Component<Marker>("Marker");
}

}  // namespace moengine

#endif  // MOENGINE_SCENE_TESTS_TEST_COMPONENTS_H_
