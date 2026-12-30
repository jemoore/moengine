// What the commands that run games have in common.

#ifndef MOENGINE_EDITOR_SRC_PLAY_SUPPORT_H_
#define MOENGINE_EDITOR_SRC_PLAY_SUPPORT_H_

#include <chrono>
#include <string>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/platform/input.h"

namespace moengine {

// Agents give up on a command after some time, often a minute.
inline constexpr std::chrono::seconds kGameTimeLimit(45);

// For text from outside of our code, such as file names of the system: replaces
// what JSON cannot hold.
std::string ValidUtf8(const std::string& text);

// `name` is an action of the project, or a button. Fails if there is neither.
StatusOr<InputEvent> EventFor(const InputMap& map, const std::string& name,
                              bool down);

// `value` must be a number from -1 to 1.
StatusOr<InputEvent> AxisEventFor(const InputMap& map, const std::string& axis,
                                  const Json& value);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_PLAY_SUPPORT_H_
