// For tests that damage inputs at random. They use a fixed sequence, so that
// failures can be repeated. Two environment variables change that for a longer
// search, which finds most with the asan preset.

#ifndef MOENGINE_CORE_TESTS_FUZZ_H_
#define MOENGINE_CORE_TESTS_FUZZ_H_

#include <cstdint>
#include <cstdlib>

namespace moengine {

// How many inputs to try: MOENGINE_FUZZ_ITERATIONS, or else `usual`.
inline int FuzzIterations(int usual) {
  const char* const value = std::getenv("MOENGINE_FUZZ_ITERATIONS");
  return value ? static_cast<int>(std::strtol(value, nullptr, 10)) : usual;
}

// Where the sequence begins. Each MOENGINE_FUZZ_SEED gives another one.
inline uint32_t FuzzSeed(uint32_t usual) {
  const char* const value = std::getenv("MOENGINE_FUZZ_SEED");
  return value ? usual + 1000 * static_cast<uint32_t>(
                                    std::strtoul(value, nullptr, 10))
               : usual;
}

}  // namespace moengine

#endif  // MOENGINE_CORE_TESTS_FUZZ_H_
