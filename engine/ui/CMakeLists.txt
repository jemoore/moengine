moengine_add_module(
  ui
  SOURCES
  src/components.cc
  src/font.cc
  src/glyph_atlas.cc
  src/text_layout.cc
  src/ui.cc
  TESTS
  tests/font_test.cc
  tests/glyph_atlas_test.cc
  tests/text_layout_test.cc
  tests/ui_test.cc
  DEPENDS
  moengine::assets
  moengine::core
  moengine::reflect
  moengine::scene
  PRIVATE_DEPENDS
  stb_truetype)

moengine_target_file(moengine_ui DefaultFont
                     "${roboto_SOURCE_DIR}/Roboto-Regular.ttf")

if(MOENGINE_BUILD_TESTS)
  target_include_directories(moengine_ui_tests PRIVATE src)
  target_link_libraries(moengine_ui_tests PRIVATE stb_truetype)
  target_compile_definitions(
    moengine_ui_tests
    PRIVATE MOENGINE_FONTS_DIRECTORY="${roboto_SOURCE_DIR}")
endif()
