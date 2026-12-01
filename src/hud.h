#ifndef TV_HUD_H
#define TV_HUD_H

#include "fighter.h"
#include "tank.h"
#include "route.h"
#include "weapon.h"
#include <SDL.h>

typedef struct {
    float scale, width, height;
    SDL_FRect vitals, radar, weapon, navigation;
} TvHudLayout;

TvHudLayout tv_hud_layout(int width, int height);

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
    int tunnel_active;
    double tunnel_exit_x, tunnel_exit_y, tunnel_exit_z;
} TvHudState;

int tv_hud_draw(SDL_Renderer *renderer, const TvHudState *state);
int tv_hud_draw_fps(SDL_Renderer *renderer, unsigned fps);

#endif
