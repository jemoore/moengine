/* Compiles miniaudio together with the decoder that it uses for Ogg Vorbis. */

/* Comments are not used. A small damaged file can claim to have gigabytes of them,
   and then needs as much memory and several seconds. */
#define STB_VORBIS_NO_COMMENTS
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis_fixed.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio_fixed.h"

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis_fixed.c"
