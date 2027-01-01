/* The options of FreeType, without what the engine does not use. Code that is not
   there cannot be attacked with a font. */
#ifndef MOENGINE_CMAKE_FREETYPE_OPTIONS_H_
#define MOENGINE_CMAKE_FREETYPE_OPTIONS_H_

#include <freetype/config/ftoption.h>

/* Kerning in newer fonts. */
#define TT_CONFIG_OPTION_GPOS_KERNING

/* Nothing outside the program changes how it draws. */
#undef FT_CONFIG_OPTION_ENVIRONMENT_PROPERTIES

/* Compressed fonts, and those of old systems. */
#undef FT_CONFIG_OPTION_USE_LZW
#undef FT_CONFIG_OPTION_USE_ZLIB
#undef FT_CONFIG_OPTION_MAC_FONTS
#undef FT_CONFIG_OPTION_GUESSING_EMBEDDED_RFORK
#undef FT_CONFIG_OPTION_INCREMENTAL

/* Glyphs that are images. */
#undef FT_CONFIG_OPTION_SVG
#undef TT_CONFIG_OPTION_EMBEDDED_BITMAPS
#undef TT_CONFIG_OPTION_COLOR_LAYERS
#undef TT_SUPPORT_COLRV1
#undef TT_CONFIG_OPTION_BDF

/* Names of fonts. */
#undef TT_CONFIG_OPTION_SFNT_NAMES

/* Programs in fonts that move points to the nearest pixel. */
#undef TT_CONFIG_OPTION_BYTECODE_INTERPRETER
#undef TT_CONFIG_OPTION_SUBPIXEL_HINTING
#undef TT_USE_BYTECODE_INTERPRETER
#undef TT_SUPPORT_SUBPIXEL_HINTING_MINIMAL

/* Variable fonts. They have the default shape. */
#undef TT_CONFIG_OPTION_GX_VAR_SUPPORT
#undef TT_CONFIG_OPTION_VARC

#endif /* MOENGINE_CMAKE_FREETYPE_OPTIONS_H_ */
