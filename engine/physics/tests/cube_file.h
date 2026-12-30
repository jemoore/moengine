// A mesh for tests.

#ifndef MOENGINE_PHYSICS_TESTS_CUBE_FILE_H_
#define MOENGINE_PHYSICS_TESTS_CUBE_FILE_H_

#include <string>

#include "moengine/assets/mesh.h"
#include "moengine/core/math.h"

namespace moengine {

// A cooked cube around the origin.
inline std::string CubeFile(float size) {
  Mesh mesh;
  for (int i = 0; i < 8; ++i) {
    mesh.vertices.push_back(
        {.position =
             Vec3(i & 1, i >> 1 & 1, i >> 2 & 1) * size - Vec3(size / 2)});
  }
  mesh.indices = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                  2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
  mesh.submeshes.push_back({.index_count = 36});
  return EncodeMesh(mesh);
}

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_TESTS_CUBE_FILE_H_
