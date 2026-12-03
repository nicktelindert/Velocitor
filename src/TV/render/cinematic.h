#ifndef TV_CINEMATIC_H
#define TV_CINEMATIC_H

#include "flight.h"

typedef enum {
    TV_CINEMATIC_FLIGHT,
    TV_CINEMATIC_ARRIVAL,
    TV_CINEMATIC_DEPARTURE,
    TV_CINEMATIC_COMPLETE
} TvCinematicPhase;

enum { TV_CINEMATIC_BLAST = 1, TV_CINEMATIC_JUMP = 2 };

typedef struct {
    TvCinematicPhase phase;
    TvFlightCamera eye;
    double time, elevation, speed, flash;
    int ship_visible;
} TvCinematic;

void tv_cinematic_arrive(TvCinematic *cinema, const TvFlightCamera *ship, const TvTerrain *terrain);
void tv_cinematic_depart(TvCinematic *cinema, TvFlightCamera *ship, double speed,
                          const TvTerrain *terrain);
unsigned tv_cinematic_step(TvCinematic *cinema, TvFlightCamera *ship,
                            const TvTerrain *terrain, double dt);
void tv_cinematic_skip(TvCinematic *cinema);

#endif
