#ifndef TV_TRANSITION_H
#define TV_TRANSITION_H

#include "tunnel_flight.h"
#include "player_collision.h"

typedef enum {
    TV_SPACE_SURFACE,
    TV_SPACE_CAVE
} TvWorldSpace;

typedef struct { double x, y, z; } TvTransitionVector;

void tv_transition_frame(const TvTerrain *terrain, const int32_t position[3], int entering,
                         TvTransitionVector *origin, TvTransitionVector *right,
                         TvTransitionVector *up, TvTransitionVector *forward);
double tv_transition_clearance(const TvTunnelFlight *flight, const TvTerrain *terrain,
                               const TvFlightCamera *camera, double normal_clearance);
int tv_transition_opening(const TvTunnelFlight *flight, const TvTerrain *terrain, TvPlayerOpening *opening);
int tv_transition_enter(TvTunnelFlight *flight, const TvTerrain *terrain,
                        const TvFlightCamera *previous, TvFlightCamera *camera);
TvWorldSpace tv_transition_exit(TvTunnelFlight *flight, const TvTerrain *terrain,
                                TvFlightCamera *camera);

#endif
