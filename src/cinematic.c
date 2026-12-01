#include "cinematic.h"

#include <math.h>

#define TAU 6.283185307179586
#define RISE (0x3f00 * TAU / 65536.0)
#define ORBIT_RADIUS (0x20000 / 1048576.0)

static void orbit(TvCinematic *cinema, const TvFlightCamera *ship, const TvTerrain *terrain)
{
    double yaw = ship->yaw + cinema->time * TAU / 4;
    double pitch = cinema->elevation;
    cinema->eye = *ship;
    cinema->eye.x -= ORBIT_RADIUS * cos(pitch) * sin(yaw);
    cinema->eye.z -= ORBIT_RADIUS * cos(pitch) * cos(yaw);
    cinema->eye.y += ORBIT_RADIUS * sin(pitch);
    cinema->eye.y = fmax(cinema->eye.y,
        tv_terrain_height(terrain, cinema->eye.x, cinema->eye.z) + 1.0 / 16);
    cinema->eye.yaw = yaw;
    cinema->eye.pitch = -pitch;
    cinema->eye.roll = 0;
    cinema->eye.near_clip = .002;
}

void tv_cinematic_arrive(TvCinematic *cinema, const TvFlightCamera *ship, const TvTerrain *terrain)
{
    *cinema = (TvCinematic){.phase = TV_CINEMATIC_ARRIVAL, .eye = *ship, .ship_visible = 1};
    cinema->eye.y = tv_terrain_height(terrain, ship->x, ship->z) + 4;
    cinema->eye.pitch = -0x3fff * TAU / 65536.0;
    cinema->eye.yaw = cinema->eye.roll = 0;
    cinema->eye.near_clip = .002;
}

void tv_cinematic_depart(TvCinematic *cinema, TvFlightCamera *ship, double speed,
                          const TvTerrain *terrain)
{
    *cinema = (TvCinematic){.phase = TV_CINEMATIC_DEPARTURE, .speed = speed, .ship_visible = 1};
    ship->roll = 0;
    ship->pitch = fmax(0, ship->pitch);
    orbit(cinema, ship, terrain);
}

void tv_cinematic_skip(TvCinematic *cinema)
{
    if (cinema->phase == TV_CINEMATIC_ARRIVAL) cinema->phase = TV_CINEMATIC_FLIGHT;
    else if (cinema->phase == TV_CINEMATIC_DEPARTURE) cinema->phase = TV_CINEMATIC_COMPLETE;
    cinema->flash = 0;
    cinema->ship_visible = 0;
}

unsigned tv_cinematic_step(TvCinematic *cinema, TvFlightCamera *ship,
                            const TvTerrain *terrain, double dt)
{
    unsigned events = 0;
    while (dt > 1e-10 && (cinema->phase == TV_CINEMATIC_ARRIVAL
                          || cinema->phase == TV_CINEMATIC_DEPARTURE)) {
        double step = fmin(dt, TV_GAME_SECOND / 120);
        double g = step / TV_GAME_SECOND, before = cinema->time;
        dt -= step;
        cinema->time += g;
        cinema->eye.width = ship->width;
        cinema->eye.height = ship->height;
        if (cinema->phase == TV_CINEMATIC_ARRIVAL) {
            cinema->eye.yaw = cinema->time * TAU / 4;
            cinema->eye.y -= g;
            if (cinema->eye.y <= ship->y + 1.0 / 16) tv_cinematic_skip(cinema);
            continue;
        }
        ship->pitch = fmin(RISE, ship->pitch + g * TAU / 4);
        cinema->speed = fmin(TV_FLIGHT_MAX_SPEED, cinema->speed + step);
        tv_flight_advance(ship, terrain, step, 0, 0, cinema->speed);
        ship->y = fmin(ship->y, 255.0 / 16);
        if (cinema->time <= 8) {
            cinema->elevation = cinema->time < 4
                ? fmin(RISE, cinema->elevation + g * TAU / 8)
                : fmax(-RISE, cinema->elevation - g * TAU / 4);
            orbit(cinema, ship, terrain);
        } else if (cinema->time > 8.5) {
            cinema->eye.yaw += g * TAU / 4;
        }
        cinema->flash = fmax(0, cinema->flash - step);
        if (before < 7 && cinema->time >= 7) events |= TV_CINEMATIC_BLAST;
        if (before < 8.5 && cinema->time >= 8.5) {
            events |= TV_CINEMATIC_JUMP;
            cinema->flash = .25;
        }
        cinema->ship_visible = cinema->time < 9;
        if (cinema->time >= 11) tv_cinematic_skip(cinema);
    }
    return events;
}
