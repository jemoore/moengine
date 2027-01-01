# Fails if PROGRAM contains code of the editor, by looking for its texts and for
# the names of its classes.
file(STRINGS "${PROGRAM}" engine_texts LIMIT_COUNT 1 REGEX "moengine\\.scene")
if(NOT engine_texts)
  message(FATAL_ERROR "This is not a program of moengine.")
endif()
foreach(text IN ITEMS ImGui fastgltf simdjson McpServer TextureImporter
                      "entity\\.create" "tools/list")
  file(STRINGS "${PROGRAM}" found LIMIT_COUNT 1 REGEX "${text}")
  if(found)
    message(FATAL_ERROR "The program contains \"${text}\": ${found}")
  endif()
endforeach()
