#ifndef TV_PLAYER_WEAPON_RENDER_H
#define TV_PLAYER_WEAPON_RENDER_H

#include "model_render.h"
#include "weapon.h"

int tv_draw_player_projectiles(SDL_Renderer *renderer, TvModelScene *models,
                               const TvTerrain *terrain, const TvFlightCamera *view,
                               const TvPlayerWeapon *weapon);
int tv_draw_player_sight(SDL_Renderer *renderer, const TvFlightCamera *player,
                         const TvFlightCamera *eye, const TvModel *sight,
                         const unsigned char palette[768], int sight_enabled, double time);
int tv_draw_player_weapon(SDL_Renderer *renderer, TvModelScene *models, const TvTerrain *terrain,
                          const TvFlightCamera *player, int third_person,
                          const TvPlayerWeapon *weapon, const TvModel *sight,
                          const unsigned char palette[768], int sight_enabled, double time);

#endif
