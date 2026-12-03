#include "cave.h"

#include <math.h>

double tv_cave_ceiling(const TvTerrain *terrain, double x, double z)
{
    return 510.0 / 32.0 - tv_terrain_height(terrain, x, z);
}

int tv_cave_solid_tile(const TvTerrain *terrain, int x, int z)
{
    unsigned x0 = (unsigned)x & 255, z0 = (unsigned)z & 255;
    unsigned x1 = (x0 + 1) & 255, z1 = (z0 + 1) & 255;
    return terrain->heights[z0 * 256 + x0] == 255
        && terrain->heights[z0 * 256 + x1] == 255
        && terrain->heights[z1 * 256 + x0] == 255
        && terrain->heights[z1 * 256 + x1] == 255;
}

TvCaveContact tv_cave_constrain(const TvTerrain *terrain, const TvFlightCamera *previous,
                                TvFlightCamera *camera)
{
    double ground = tv_terrain_height(terrain, camera->x, camera->z);
    double floor_y = ground + TV_CAVE_CLEARANCE;
    double roof_y = tv_cave_ceiling(terrain, camera->x, camera->z) - TV_CAVE_CLEARANCE;
    if (roof_y <= floor_y) {
        camera->x = previous->x;
        camera->y = previous->y;
        camera->z = previous->z;
        camera->yaw += 3.141592653589793;
        return TV_CAVE_ROCK;
    }
    if (camera->y < floor_y) {
        camera->y = floor_y;
        camera->pitch = camera->pitch < 0 ? -camera->pitch : fmin(camera->pitch * 2, 1.5707);
        return TV_CAVE_FLOOR;
    }
    if (camera->y > roof_y) {
        camera->y = roof_y;
        camera->pitch = camera->pitch > 0 ? -camera->pitch : fmax(camera->pitch * 2, -1.5707);
        return TV_CAVE_CEILING;
    }
    return TV_CAVE_NO_CONTACT;
}

int tv_cave_projectile_hit(void *context, const TvFlightCamera *previous,
                           TvFlightCamera *position, int32_t damage)
{
    const TvTerrain *terrain = context;
    double dx = position->x - previous->x, dy = position->y - previous->y;
    double dz = position->z - previous->z;
    double length = hypot(hypot(dx, dy), dz);
    int samples = (int)ceil(length * 32.0);
    (void)damage;
    if (samples < 1) samples = 1;
    for (int i = 0; i <= samples; ++i) {
        double t = (double)i / samples;
        double x = previous->x + t * dx, y = previous->y + t * dy, z = previous->z + t * dz;
        if (y >= tv_cave_ceiling(terrain, x, z)) {
            position->x = x;
            position->y = y;
            position->z = z;
            return 1;
        }
    }
    return 0;
}
