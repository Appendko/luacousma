/* The single translation unit holding the miniaudio and stb_vorbis implementations.
 * stb_vorbis's header part must come before miniaudio so miniaudio enables its Vorbis decoder. */
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
