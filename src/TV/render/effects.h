#ifndef TV_EFFECTS_H
#define TV_EFFECTS_H

#include "weapon.h"

typedef struct TvEffects TvEffects;

/* The explosion frames live in the startup archive, the cloud layer texture
   in the mission archive. */
TvEffects *tv_effects_load(const char *startup, const char *archive,
                           SDL_Renderer *renderer, const TvTerrain *terrain);
void tv_effects_add(TvEffects *effects, const TvWeaponImpact *impact);
void tv_effects_step(TvEffects *effects, double dt);
void tv_effects_clear(TvEffects *effects);
void tv_effects_projectiles(TvEffects *effects, const TvPlayerWeapon *weapon,
                            const TvFighterShot *shots, size_t count, const TvTerrain *terrain);
/* The cloud layer only exists outdoors; tunnel rendering passes zero. */
int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer,
                    const TvFlightCamera *camera, int clouds);
int tv_effects_draw_enemy(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera,
                          const TvFighterShot *shot, const TvTerrain *terrain);
/* True when the level's game data provides a cloud deck: space levels with a
   star sky have none. */
int tv_effects_has_clouds(const TvEffects *effects);
/* Re-enhance the cloud deck at the current upscale factor (an F5/F6
   change); returns 0 when the rebuild failed and the previous deck is
   kept. */
int tv_effects_reenhance(TvEffects *effects, SDL_Renderer *renderer);
void tv_effects_free(TvEffects *effects);

#endif
