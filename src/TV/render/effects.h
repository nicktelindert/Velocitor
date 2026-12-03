#ifndef TV_EFFECTS_H
#define TV_EFFECTS_H

#include "weapon.h"

typedef struct TvEffects TvEffects;

TvEffects *tv_effects_load(const char *path, SDL_Renderer *renderer, const TvTerrain *terrain);
void tv_effects_add(TvEffects *effects, const TvWeaponImpact *impact);
void tv_effects_step(TvEffects *effects, double dt);
void tv_effects_clear(TvEffects *effects);
void tv_effects_projectiles(TvEffects *effects, const TvPlayerWeapon *weapon,
                            const TvFighterShot *shots, size_t count, const TvTerrain *terrain);
int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera);
int tv_effects_draw_enemy(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera,
                          const TvFighterShot *shot, const TvTerrain *terrain);
void tv_effects_free(TvEffects *effects);

#endif
