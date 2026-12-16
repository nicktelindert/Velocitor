#ifndef TV_GAME_COMBAT_H
#define TV_GAME_COMBAT_H

#include "audio.h"
#include "effects.h"
#include "game_pickup.h"

enum {
    TV_PROJECTILE_MISSILE,
    TV_PROJECTILE_FRAG1,
    TV_PROJECTILE_FRAG2,
    TV_PROJECTILE_FRAG3,
    TV_PROJECTILE_CHUNK,
    TV_PROJECTILE_MODELS
};
extern const char *const tv_game_projectile_models[TV_PROJECTILE_MODELS];

void tv_game_apply_difficulty(TvObjects *objects, TvDifficulty difficulty);
void tv_game_fire_weapon(TvPlayerWeapon *weapon, const TvFlightCamera *camera,
                         double speed, int firing, int alive, double dt, TvAudio *audio);
int tv_game_process_impacts(TvPlayerWeapon *weapon, TvPlayerHealth *health, TvPickups *pickups,
                            TvObjects *objects, TvFighter *fighters, TvTank *tanks,
                            const TvWeaponTarget *targets, const double radii[TV_PICKUP_TYPES],
                            const TvTerrain *terrain, const TvFlightCamera *camera,
                            TvEffects *effects, double dt, double *bomb_flash);

#endif
