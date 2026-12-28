# Writes DIRECTORY/shaders/NAME.h and DIRECTORY/NAME.cc from the SPIR-V files
# DIRECTORY/NAME.<function>.spv. Run by moengine_target_shaders.
string(TOUPPER "${NAME}" guard)
set(guard "MOENGINE_SHADERS_${guard}_H_")
set(header "// Generated.\n#ifndef ${guard}\n#define ${guard}\n
#include <cstdint>\n#include <span>\n\nnamespace moengine::shaders {\n\n")
set(source "// Generated.\n#include \"shaders/${NAME}.h\"\n
namespace moengine::shaders {\n")

foreach(function IN LISTS FUNCTIONS)
  file(READ "${DIRECTORY}/${NAME}.${function}.spv" bytes HEX)
  # SPIR-V files are little-endian words; reverse the bytes of each.
  string(REGEX REPLACE "(..)(..)(..)(..)" "0x\\4\\3\\2\\1,\n" words "${bytes}")
  string(APPEND header "extern const std::span<const uint32_t> k${function};\n")
  string(
    APPEND
    source
    "\nstatic constexpr uint32_t k${function}Words[] = {\n${words}};\n"
    "constinit const std::span<const uint32_t> k${function} = "
    "k${function}Words;\n")
endforeach()

string(APPEND header "\n}  // namespace moengine::shaders\n\n#endif\n")
string(APPEND source "\n}  // namespace moengine::shaders\n")
file(WRITE "${DIRECTORY}/shaders/${NAME}.h" "${header}")
file(WRITE "${DIRECTORY}/${NAME}.cc" "${source}")
