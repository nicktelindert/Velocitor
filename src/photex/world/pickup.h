#ifndef TV_PICKUP_H
#define TV_PICKUP_H

#include "camera.h"

typedef struct {
    double x, y, z, radius;
    int type, active;
} TvPickup;

typedef struct {
    TvPickup *items;
    size_t count;
} TvPickups;

typedef int (*TvPickupApply)(void *context, int type);

int photex_pickups_load(const char *path, const char *level, size_t type_count, TvPickups *pickups);
void tv_pickups_free(TvPickups *pickups);
int photex_pickups_collect_path(TvPickups *pickups, const TvFlightCamera *previous,
                                const TvFlightCamera *player, int surface,
                                TvPickupApply apply, void *context);
int photex_pickups_insert(TvPickups *pickups, const TvPickup *pickup);

#endif
