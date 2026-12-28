#ifndef MOENGINE_RENDERER_TESTS_PROCESS_MEMORY_H_
#define MOENGINE_RENDERER_TESTS_PROCESS_MEMORY_H_

#include <cstdint>

namespace moengine {

// Memory the system charges to this process, including GPU memory on macOS.
// 0 if unknown.
uint64_t ProcessMemoryBytes();

}  // namespace moengine

#endif  // MOENGINE_RENDERER_TESTS_PROCESS_MEMORY_H_
