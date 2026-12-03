#ifndef TV_TEST_PILOT_H
#define TV_TEST_PILOT_H

#include "cave.h"
#include "frontend.h"
#include "route.h"
#include "transition.h"

typedef struct {
    double turn, pitch, throttle;
    int fire, afterburner;
} TvPilotInput;

typedef struct {
    size_t waypoint;
    size_t portal_index;
    int32_t target;
    int32_t target_strength;
    int tunnel_active;
    int portal_approach;
    int attack_retreat;
    double best_distance, no_progress;
    double avoidance_time, avoidance_yaw, avoidance_pitch;
    int avoiding;
    int tunnel_path_warning;
    int initialized;
} TvTestPilot;

SDL_Keycode tv_test_pilot_frontend_key(const TvFrontend *front, size_t episode, int finishing);
int tv_test_pilot_step(TvTestPilot *pilot, const TvMission *mission, const TvRoute *route,
                       const TvObjects *objects, const TvWeaponTarget *targets, const TvFighter *fighters, const TvTank *tanks,
                       const TvTerrain *terrain, const TvTunnelFlight *tunnel,
                       TvWorldSpace space, const TvFlightCamera *camera,
                       const TvFlightControls *controls, double speed, double dt, TvPilotInput *input);

#endif
