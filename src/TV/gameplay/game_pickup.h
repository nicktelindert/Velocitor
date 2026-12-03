#ifndef TV_GAME_PICKUP_H
#define TV_GAME_PICKUP_H

#include "pickup.h"
#include "weapon.h"
#include "route.h"

enum { TV_PICKUP_TYPES = 12 };

typedef struct {
    const char *model;
    TvRouteNotice notice;
} TvGamePickupDefinition;

extern const TvGamePickupDefinition tv_game_pickups[TV_PICKUP_TYPES];

int tv_pickups_load(const char *path, const char *level, TvPickups *pickups);
int tv_pickups_collect(TvPickups *pickups, const TvFlightCamera *player,
                       TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner);
int tv_pickups_collect_path(TvPickups *pickups, const TvFlightCamera *previous,
                            const TvFlightCamera *player, int surface,
                            TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner);
int tv_pickups_drop(TvPickups *pickups, const TvObjectDefinition *def,
                    double x, double y, double z, const double radii[TV_PICKUP_TYPES], int surface,
                    const TvTerrain *terrain, unsigned roll, unsigned type_roll);

#endif
