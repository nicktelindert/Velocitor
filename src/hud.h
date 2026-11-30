#ifndef TV_HUD_H
#define TV_HUD_H

#include "fighter.h"
#include <SDL.h>

typedef struct TvHud TvHud;

TvHud *tv_hud_load(const char *path, SDL_Renderer *renderer);
int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvPlayerHealth *health);
void tv_hud_free(TvHud *hud);

#endif
