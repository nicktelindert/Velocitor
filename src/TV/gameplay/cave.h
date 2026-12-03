#ifndef TV_CAVE_H
#define TV_CAVE_H

#include "flight.h"

#define TV_CAVE_CLEARANCE (1.0 / 256.0)

typedef enum {
    TV_CAVE_NO_CONTACT,
    TV_CAVE_FLOOR,
    TV_CAVE_CEILING,
    TV_CAVE_ROCK
} TvCaveContact;

double tv_cave_ceiling(const TvTerrain *terrain, double x, double z);
int tv_cave_solid_tile(const TvTerrain *terrain, int x, int z);
TvCaveContact tv_cave_constrain(const TvTerrain *terrain, const TvFlightCamera *previous,
                                TvFlightCamera *camera);
int tv_cave_projectile_hit(void *context, const TvFlightCamera *previous,
                           TvFlightCamera *position, int32_t damage);

#endif
