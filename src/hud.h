#ifndef TV_HUD_H
#define TV_HUD_H

#include "fighter.h"
#include "tank.h"
#include "route.h"
#include "weapon.h"
#include <SDL.h>

typedef struct TvHud TvHud;

typedef struct {
    const TvPlayerHealth *health;
    const TvFlightCamera *player;
    const TvMission *mission;
    const TvObjects *objects;
    const TvFighter *fighters;
    const TvTank *tanks;
    const TvPlayerWeapon *weapon;
    const TvAfterburner *afterburner;
    size_t waypoint;
    double speed;
    int tunnel_active;
    double tunnel_exit_x, tunnel_exit_y, tunnel_exit_z;
} TvHudState;

TvHud *tv_hud_load(const char *path, SDL_Renderer *renderer);
int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvHudState *state);
int tv_hud_draw_fps(SDL_Renderer *renderer, unsigned fps);
void tv_hud_free(TvHud *hud);

#endif
