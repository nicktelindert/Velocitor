#ifndef TV_HUD_H
#define TV_HUD_H

#include "fighter.h"
#include "pickup.h"
#include "tank.h"
#include "route.h"
#include "weapon.h"
#include <SDL3/SDL.h>

typedef struct TvHud TvHud;

typedef struct {
    const TvPlayerHealth *health;
    const TvFlightCamera *player;
    const TvMission *mission;
    const TvObjects *objects;
    const TvPickups *pickups;
    const TvFighter *fighters;
    const TvTank *tanks;
    const TvPlayerWeapon *weapon;
    const TvAfterburner *afterburner;
    size_t waypoint;
    double speed;
    double time;
    int tunnel_active;
    double tunnel_exit_x, tunnel_exit_y, tunnel_exit_z;
} TvHudState;

void tv_hud_bind_actors(TvHudState *state, const TvFighter *fighters, const TvTank *tanks);

/* The original status bar from the startup archive. */
TvHud *tv_hud_load(const char *path, SDL_Renderer *renderer);
/* The flight HUD style: 0 = classic (the whole status bar centred in the
   4:3 region), 1 = wide (the gauges at the left edge, the radar at the
   right edge, the objective panel between them). */
void tv_hud_set_wide(TvHud *hud, int wide);
int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvHudState *state);
int tv_hud_draw_fps(SDL_Renderer *renderer, unsigned fps);
int tv_hud_draw_text(SDL_Renderer *renderer, float x, float y, float scale,
                      const char *label, SDL_Color color);
void tv_hud_free(TvHud *hud);

#endif
