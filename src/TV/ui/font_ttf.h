#ifndef TV_FONT_TTF_H
#define TV_FONT_TTF_H

#include "frontend.h"

/* Rasterizes a modern TrueType menu font into the frontend glyph atlas:
   coverage bytes at 4x detail in uniform FONT_HEIGHT*4 rows cells, with the
   logical advances written to glyph_width. Returns 0 when the font file is
   unavailable or cannot be rasterized, leaving the frontend untouched so the
   original bitmap font remains the fallback. */
int tv_font_ttf_load(TvFrontend *front, const char *path);

#endif
