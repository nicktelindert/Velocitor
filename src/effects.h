#ifndef TV_EFFECTS_H
#define TV_EFFECTS_H

#include "weapon.h"

typedef struct TvEffects TvEffects;

TvEffects *tv_effects_load(const char *path, SDL_Renderer *renderer, const TvTerrain *terrain);
void tv_effects_add(TvEffects *effects, const TvWeaponImpact *impact);
void tv_effects_step(TvEffects *effects, double dt);
void tv_effects_clear(TvEffects *effects);
int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera);
void tv_effects_free(TvEffects *effects);

#endif
