#ifndef TV_PLAYER_COLLISION_H
#define TV_PLAYER_COLLISION_H

#include "weapon.h"

#define TV_PLAYER_COLLISION_RADIUS .03

typedef struct {
    double origin[3], right[3], up[3];
    double half_width, half_height;
} TvPlayerOpening;

int tv_player_collision_damage(TvPlayerHealth *health, double impact_speed);
int tv_player_object_contact(const TvWeaponTarget *target, const TvPlayerOpening *opening,
                              const TvFlightCamera *previous, const TvFlightCamera *camera,
                              double margin, TvTargetContact *contact);
int tv_player_collide_world(const TvTerrain *terrain, int cave, double clearance,
                             const TvPlayerOpening *opening,
                             const TvObjects *objects, const TvWeaponTarget *targets,
                             const TvFlightCamera *previous, TvFlightCamera *camera,
                             TvPlayerHealth *health, double speed);

#endif
