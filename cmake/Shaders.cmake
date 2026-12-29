# moengine_target_shaders(<target> SOURCE <file.slang>
#                         ENTRIES <stage>:<function> ...)
#
# Compiles each entry point to SPIR-V and embeds it in <target>. The header
# "shaders/<file>.h" then declares, in namespace moengine::shaders, one
# std::span<const uint32_t> per entry point, named k<Function>.
#
# The shifts are the register offsets NVRHI uses by default: textures 0,
# samplers 128, constant buffers 256, writable resources 384.
set(MOENGINE_SLANG_FLAGS
    -target spirv
    -I
    "${PROJECT_SOURCE_DIR}/shaders"
    -profile spirv_1_5
    -matrix-layout-column-major
    -warnings-as-errors all
    -fvk-t-shift 0 all
    -fvk-s-shift 128 all
    -fvk-b-shift 256 all
    -fvk-u-shift 384 all)
set(MOENGINE_EMBED_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/EmbedShaders.cmake")

function(moengine_target_shaders target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE" "ENTRIES")
  cmake_path(ABSOLUTE_PATH arg_SOURCE)
  cmake_path(GET arg_SOURCE STEM name)
  set(directory "${CMAKE_CURRENT_BINARY_DIR}/${target}_shaders")
  file(MAKE_DIRECTORY "${directory}/shaders")

  set(outputs "")
  set(functions "")
  foreach(entry IN LISTS arg_ENTRIES)
    if(NOT entry MATCHES "^(vertex|fragment|compute):([A-Z][A-Za-z0-9]*)$")
      message(FATAL_ERROR "Bad shader entry '${entry}'")
    endif()
    set(stage "${CMAKE_MATCH_1}")
    set(function "${CMAKE_MATCH_2}")
    set(output "${directory}/${name}.${function}.spv")
    add_custom_command(
      OUTPUT "${output}"
      COMMAND
        "${MOENGINE_SLANGC}" "${arg_SOURCE}" -entry ${function} -stage ${stage}
        ${MOENGINE_SLANG_FLAGS} "$<IF:$<CONFIG:Debug>,-g2,-g0>" -depfile
        "${output}.d" -o "${output}"
      MAIN_DEPENDENCY "${arg_SOURCE}"
      DEPFILE "${output}.d"
      COMMENT "Compiling shader ${name}:${function}"
      VERBATIM)
    list(APPEND outputs "${output}")
    list(APPEND functions "${function}")
  endforeach()

  set(header "${directory}/shaders/${name}.h")
  set(source "${directory}/${name}.cc")
  add_custom_command(
    OUTPUT "${header}" "${source}"
    COMMAND
      "${CMAKE_COMMAND}" "-DNAME=${name}" "-DFUNCTIONS=${functions}"
      "-DDIRECTORY=${directory}" -P "${MOENGINE_EMBED_SCRIPT}"
    DEPENDS ${outputs} "${MOENGINE_EMBED_SCRIPT}"
    COMMENT "Embedding shaders ${name}"
    VERBATIM)
  target_sources(${target} PRIVATE "${header}" "${source}")
  target_include_directories(${target} PRIVATE "${directory}")
endfunction()
