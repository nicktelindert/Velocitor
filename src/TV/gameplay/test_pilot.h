#ifndef TV_TEST_PILOT_H
#define TV_TEST_PILOT_H

#include "cave.h"
#include "route.h"
#include "transition.h"

typedef struct {
    double turn, pitch, throttle;
    int fire;
} TvPilotInput;

typedef struct {
    size_t waypoint;
    size_t portal_index;
    int32_t target;
    int32_t fighter_target;
    int tunnel_active;
    int portal_approach;
    double best_distance, no_progress;
    double fighter_time, fighter_cooldown;
    double avoidance_time, avoidance_yaw, avoidance_pitch;
    int avoiding;
    int initialized;
} TvTestPilot;

int tv_test_pilot_step(TvTestPilot *pilot, const TvMission *mission, const TvRoute *route,
                       const TvObjects *objects, const TvWeaponTarget *targets, const TvFighter *fighters,
                       const TvTerrain *terrain, const TvTunnelFlight *tunnel,
                       TvWorldSpace space, const TvFlightCamera *camera,
                       const TvFlightControls *controls, double speed, double dt, TvPilotInput *input);

#endif
