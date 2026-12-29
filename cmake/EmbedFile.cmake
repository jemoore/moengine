# moengine_target_file(<target> <name> <file>)
#
# Embeds a file in <target>. The header "embedded/<name>.h" then declares
# moengine::embedded::k<name>, a std::span<const uint8_t>.
set(MOENGINE_EMBED_FILE_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

function(moengine_target_file target name file)
  set(directory "${CMAKE_CURRENT_BINARY_DIR}/${target}_files")
  set(header "${directory}/embedded/${name}.h")
  set(source "${directory}/${name}.cc")
  file(MAKE_DIRECTORY "${directory}/embedded")
  add_custom_command(
    OUTPUT "${header}" "${source}"
    COMMAND "${CMAKE_COMMAND}" "-DNAME=${name}" "-DFILE=${file}"
            "-DHEADER=${header}" "-DSOURCE=${source}" -P
            "${MOENGINE_EMBED_FILE_SCRIPT}"
    DEPENDS "${file}" "${MOENGINE_EMBED_FILE_SCRIPT}"
    COMMENT "Embedding ${name}"
    VERBATIM)
  target_sources(${target} PRIVATE "${header}" "${source}")
  target_include_directories(${target} PRIVATE "${directory}")
endfunction()

# Run as a script, by the command above.
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(READ "${FILE}" bytes HEX)
  string(REGEX REPLACE "(................................)" "\\1\n" bytes
                       "${bytes}")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
  file(
    WRITE "${HEADER}"
    "// Generated.\n#pragma once\n\n#include <cstdint>\n#include <span>\n
namespace moengine::embedded {\n\nextern const std::span<const uint8_t> k${NAME};
\n}  // namespace moengine::embedded\n")
  file(
    WRITE "${SOURCE}"
    "// Generated.\n#include \"embedded/${NAME}.h\"\n
namespace moengine::embedded {\n\nstatic constexpr uint8_t kBytes[] = {\n${bytes}};
constinit const std::span<const uint8_t> k${NAME} = kBytes;
\n}  // namespace moengine::embedded\n")
endif()
