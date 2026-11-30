#ifndef TV_PICKUP_H
#define TV_PICKUP_H

#include "flight.h"
#include "fighter.h"
#include "weapon.h"

typedef struct {
    double x, y, z, radius;
    int type, active;
} TvPickup;

typedef struct {
    TvPickup *items;
    size_t count;
} TvPickups;

int tv_pickups_load(const char *path, const char *level, TvPickups *pickups);
void tv_pickups_free(TvPickups *pickups);
int tv_pickups_collect(TvPickups *pickups, const TvFlightCamera *player,
                       TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner);
int tv_pickups_collect_path(TvPickups *pickups, const TvFlightCamera *previous,
                            const TvFlightCamera *player, int surface,
                            TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner);
int tv_pickups_drop(TvPickups *pickups, const TvObjectDefinition *def,
                    double x, double y, double z, double radius, int surface,
                    const TvTerrain *terrain, unsigned roll);

#endif
