#ifndef TV_CREDITS_H
#define TV_CREDITS_H

#include <stddef.h>

/* The original credits screen: the 1995 front end scrolls this text over the
   CREDITS.RAW artwork. The lines come from the original GAME.EXE string
   table; the beta tester entries keep the original two-column layout. */
extern const char *const tv_credits_lines[];
extern const size_t tv_credits_line_count;

/* Presentation metrics in 320x200 frontend space: the vertical distance
   between two credit lines and the scroll speed in units per second. */
enum { TV_CREDITS_LINE_GAP = 12 };
extern const double tv_credits_scroll_speed;

/* Total scrolled distance at which the credits have fully passed. */
double tv_credits_scroll_end(void);

#endif
