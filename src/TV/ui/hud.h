#ifndef TV_HUD_H
#define TV_HUD_H

#include "fighter.h"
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
    const TvFighter *fighters;
    const TvTank *tanks;
    const TvPlayerWeapon *weapon;
    const TvAfterburner *afterburner;
    size_t waypoint;
    double speed;
    int tunnel_active;
    double tunnel_exit_x, tunnel_exit_y, tunnel_exit_z;
} TvHudState;

/* The original status bar from the startup archive. */
TvHud *tv_hud_load(const char *path, SDL_Renderer *renderer);
/* The flight UI presentation: 0 = original (the centred 4:3 region),
   1 = stretch (the full window). */
void tv_hud_set_ui_stretch(TvHud *hud, int stretch);
int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvHudState *state);
int tv_hud_draw_fps(SDL_Renderer *renderer, unsigned fps);
int tv_hud_draw_text(SDL_Renderer *renderer, float x, float y, float scale,
                      const char *label, SDL_Color color);
void tv_hud_free(TvHud *hud);

#endif
