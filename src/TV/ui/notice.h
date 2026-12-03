#ifndef TV_NOTICE_H
#define TV_NOTICE_H

#include "route.h"
#include <SDL3/SDL.h>

typedef struct TvNotice TvNotice;

TvNotice *tv_notice_load(const char *path, SDL_Renderer *renderer);
int tv_notice_draw(const TvNotice *notice, SDL_Renderer *renderer, TvRouteNotice message);
void tv_notice_free(TvNotice *notice);

#endif
