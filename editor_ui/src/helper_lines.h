// Lines in the 3D view that show what has no surface.

#ifndef MOENGINE_EDITOR_UI_SRC_HELPER_LINES_H_
#define MOENGINE_EDITOR_UI_SRC_HELPER_LINES_H_

#include <vector>

#include "moengine/core/math.h"
#include "moengine/renderer/render_scene.h"
#include "moengine/scene/scene.h"

namespace moengine {

// The ground around `center`, with lines every meter, or farther apart if
// `distance`, that of the camera, is large.
void AddGrid(const Vec3& center, float distance,
             std::vector<RenderLine>& lines);

// The shapes of colliders, the reach of lights and what a camera sees.
// `aspect` is that of the picture of the game.
void AddHelpers(const Scene& scene, Entity entity, float aspect,
                std::vector<RenderLine>& lines);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_HELPER_LINES_H_
