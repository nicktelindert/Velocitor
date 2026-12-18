#ifndef TV_OSK_H
#define TV_OSK_H

#include <SDL3/SDL.h>

typedef struct {
    int row, col, lower, multiline;
} TvOsk;

typedef enum { TV_OSK_NONE, TV_OSK_EDIT, TV_OSK_CLOSE, TV_OSK_ACCEPT } TvOskAction;

void tv_osk_move(TvOsk *osk, int dx, int dy);
TvOskAction tv_osk_button(TvOsk *osk, SDL_GamepadButton button, char *text, size_t capacity);
/* Top-left in output pixels. One keyboard unit scales by sx and sy. */
int tv_osk_draw(const TvOsk *osk, SDL_Renderer *r, float x, float y, float sx, float sy);

#endif
