#ifndef TV_HUD_H
#define TV_HUD_H

#include "fighter.h"
#include "tank.h"
#include "route.h"
#include <SDL.h>

typedef struct TvHud TvHud;

typedef struct {
    const TvPlayerHealth *health;
    const TvFlightCamera *player;
    const TvMission *mission;
    const TvObjects *objects;
    const TvFighter *fighters;
    const TvTank *tanks;
    size_t waypoint;
    double speed;
} TvHudState;

TvHud *tv_hud_load(const char *path, SDL_Renderer *renderer);
int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvHudState *state);
void tv_hud_free(TvHud *hud);

#endif
