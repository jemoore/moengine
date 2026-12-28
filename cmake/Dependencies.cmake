# Fetches third-party code at the versions pinned in dependencies.json.
#
# For offline work, set FETCHCONTENT_SOURCE_DIR_<NAME> to a local copy.
include(FetchContent)

set(MOENGINE_DEPENDENCIES_FILE "${CMAKE_CURRENT_LIST_DIR}/dependencies.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                                       "${MOENGINE_DEPENDENCIES_FILE}")

function(moengine_declare_dependency name)
  file(READ "${MOENGINE_DEPENDENCIES_FILE}" manifest)
  foreach(key repository commit sha256)
    string(JSON ${key} GET "${manifest}" "${name}" "${key}")
  endforeach()
  FetchContent_Declare(
    ${name}
    URL "https://github.com/${repository}/archive/${commit}.tar.gz"
    URL_HASH "SHA256=${sha256}"
    DOWNLOAD_EXTRACT_TIMESTAMP OFF
    EXCLUDE_FROM_ALL SYSTEM)
endfunction()

moengine_declare_dependency(glm)
moengine_declare_dependency(nlohmann_json)
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(glm nlohmann_json)

if(MOENGINE_BUILD_TESTS)
  moengine_declare_dependency(googletest)
  set(INSTALL_GTEST OFF CACHE INTERNAL "")
  set(gtest_force_shared_crt ON CACHE INTERNAL "")
  FetchContent_MakeAvailable(googletest)
endif()
