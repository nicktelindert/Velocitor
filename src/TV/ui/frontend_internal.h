#ifndef TV_FRONTEND_INTERNAL_H
#define TV_FRONTEND_INTERNAL_H

#include "frontend.h"

/* Picture slots loaded from STARTUP.POD by tv_frontend_load(). */
enum { PUBLISHER, LOGO, TITLE, BRIEF, STORY, INST, CONTROLS, CREDITS, REG1, REG2, SAVESC };

/* The original menu font: 95 glyphs starting at ASCII 32, 23 rows each. */
enum { FONT_FIRST = 32, FONT_HEIGHT = 23 };

/* Validates and returns the selected test campaign level, NULL if invalid. */
const TvVoxEntry *frontend_selected_level(const TvFrontend *f);

#endif
