#ifndef TV_ROUTE_H
#define TV_ROUTE_H

#include "fighter.h"
#include "tank.h"

typedef enum {
    TV_ROUTE_NO_NOTICE,
    TV_ROUTE_TARGET_DESTROYED,
    TV_ROUTE_CHECKPOINT,
    TV_ROUTE_SHIELD_RESTORE,
    TV_ROUTE_ION,
    TV_ROUTE_AFTERBURNER,
    TV_ROUTE_MISSION_COMPLETE,
    TV_ROUTE_POWER_CORE,
    TV_ROUTE_BOSS_DESTROYED,
    TV_ROUTE_BOSS_AHEAD,
    TV_ROUTE_RTL,
    TV_ROUTE_PAC,
    TV_ROUTE_MAM,
    TV_ROUTE_SAD,
    TV_ROUTE_SWT,
    TV_ROUTE_INVISIBILITY,
    TV_ROUTE_INVINCIBILITY,
    TV_ROUTE_DAM
} TvRouteNotice;

typedef struct {
    size_t waypoint;
    TvRouteNotice notice;
    double notice_time;
    unsigned char *completed;
    int finished;
} TvRoute;

int tv_route_init(TvRoute *route, const TvMission *mission);
void tv_route_free(TvRoute *route);
int32_t tv_route_target_object(const TvWaypoint *waypoint, const TvObjects *objects);
int tv_route_boss_protected(const TvWaypoint *waypoint, const TvObjects *objects);
int tv_route_target_position(const TvWaypoint *waypoint, const TvObjects *objects,
                             const TvFighter *fighters, const TvTank *tanks,
                             double *x, double *y, double *z);
void tv_route_step(TvRoute *route, const TvMission *mission, const TvObjects *objects,
                   const TvFlightCamera *player, double dt);
int tv_route_tunnel_blocked(const TvRoute *route, const TvMission *mission,
                            const TvObjects *objects, const char *level);
void tv_route_enter_tunnel(TvRoute *route, const TvMission *mission,
                           const TvObjects *objects, const char *level);
void tv_route_exit_tunnel(TvRoute *route, const TvMission *mission);

#endif
