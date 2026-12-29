// Vectors, rotations and colors for scripts.

#ifndef MOENGINE_SCRIPT_MATH_FUNCTIONS_H_
#define MOENGINE_SCRIPT_MATH_FUNCTIONS_H_

#include "moengine/script/function_registry.h"

namespace moengine {

// Adds the functions and constants of Vec2, Vec3, Vec4, Quat and Color. Every
// ScriptVm needs them.
void RegisterMathFunctions(FunctionRegistry& functions);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_MATH_FUNCTIONS_H_
