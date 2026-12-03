#ifndef TV_PLAYER_COLLISION_H
#define TV_PLAYER_COLLISION_H

#include "weapon.h"

#define TV_PLAYER_COLLISION_RADIUS .03

int tv_player_collision_damage(TvPlayerHealth *health, double impact_speed);
int tv_player_collide_world(const TvTerrain *terrain, int cave, double clearance,
                             const TvObjects *objects, const TvWeaponTarget *targets,
                             const TvFlightCamera *previous, TvFlightCamera *camera,
                             TvPlayerHealth *health, double speed);

#endif
