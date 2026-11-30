#ifndef TV_FLIGHT_H
#define TV_FLIGHT_H

#include <SDL.h>
#include "terrain.h"

typedef struct {
    double x, y, z, yaw, pitch;
} TvFlightCamera;

typedef struct {
    double x, y, z;
    float u, v;
} TvFlightVertex;

int tv_flight_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                      const TvFlightCamera *camera, const TvFlightVertex *points,
                      size_t count, SDL_Color color);
void tv_flight_advance(TvFlightCamera *camera, const TvTerrain *terrain,
                       double dt, double turn, double pitch, double speed);

#endif
