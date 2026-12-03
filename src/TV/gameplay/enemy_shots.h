#ifndef TV_ENEMY_SHOTS_H
#define TV_ENEMY_SHOTS_H

#include "audio.h"
#include "tank.h"

typedef struct {
    TvFighterShot *shots;
    size_t count;
} TvEnemyShots;

int tv_game_add_enemy_shot(TvEnemyShots *list, const TvFighter *fighter, TvTank *tank,
                           const TvObjectDefinition *def);

int tv_game_step_fighters(TvFighter *fighters, TvTank *tanks, const TvObjects *objects,
                          const TvTerrain *terrain, const TvFlightCamera *camera,
                          double player_speed, TvEnemyShots *shots, TvPlayerHealth *health,
                          TvAudio *audio, double dt, TvFlightCollision collision, void *collision_context,
                          int boss_active);

#endif
