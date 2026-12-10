#ifndef TV_NOTICE_H
#define TV_NOTICE_H

#include "route.h"
#include <SDL3/SDL.h>

typedef struct TvNotice TvNotice;

TvNotice *tv_notice_load(const char *path, SDL_Renderer *renderer);
/* The flight UI presentation: 0 = original (the centred 4:3 region),
   1 = stretch (the full window). */
void tv_notice_set_ui_stretch(TvNotice *notice, int stretch);
int tv_notice_draw(const TvNotice *notice, SDL_Renderer *renderer, TvRouteNotice message);
void tv_notice_free(TvNotice *notice);

#endif
