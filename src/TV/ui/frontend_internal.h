#ifndef TV_FRONTEND_INTERNAL_H
#define TV_FRONTEND_INTERNAL_H

#include "frontend.h"

/* The original menu font: 95 glyphs starting at ASCII 32, 23 rows each. */
enum { FONT_FIRST = 32, FONT_HEIGHT = 23 };

/* The SAVESC.RAW cockpit monitor opening in 320x200 frontend space, with the
   256x108 help pages centred inside it. */
enum { TV_MONITOR_X = 28, TV_MONITOR_Y = 26,
       TV_MONITOR_W = 267, TV_MONITOR_H = 116,
       TV_HELP_W = 256, TV_HELP_H = 108 };

/* Validates and returns the selected test campaign level, NULL if invalid. */
const TvVoxEntry *frontend_selected_level(const TvFrontend *f);

/* The menu line geometry shared by the renderer and the mouse buttons: the
   line gap and the text scale that fit `count` lines between the title band
   and the footer of the 320x200 menu box. */
void tv_menu_line_geometry(int count, float *gap, float *scale);

#endif
