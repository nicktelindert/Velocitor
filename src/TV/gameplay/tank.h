#ifndef TV_TANK_H
#define TV_TANK_H

#include "fighter.h"
#include "model.h"

typedef struct {
    TvFighter pose;
    double muzzle[8][3];
    size_t muzzle_count, next_muzzle;
    double gun_yaw, gun_pitch;
    int surface;
} TvTank;

int tv_tank_init(TvTank *tank, const TvObject *object, const TvObjectDefinition *definition,
                 const TvTerrain *terrain, const TvModel *model);
void tv_tank_reseat(TvTank *tank, const TvObject *object, const TvObjectDefinition *definition,
                    const TvTerrain *terrain, const TvModel *model);
int tv_tank_step(TvTank *tank, const TvObjectDefinition *definition,
                 const TvFlightCamera *player, double player_speed, double dt);
void tv_tank_shot_init(TvFighterShot *shot, TvTank *tank, const TvObjectDefinition *definition);

#endif
