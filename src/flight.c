#include "flight.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { double x, y, z, u, v; } CameraVertex;

static int compare_items(const void *a, const void *b)
{
    const TvFlightDrawItem *left = a, *right = b;
    if (left->distance_squared > right->distance_squared) return -1;
    if (left->distance_squared < right->distance_squared) return 1;
    return left->is_object - right->is_object;
}

void tv_flight_sort_items(TvFlightDrawItem *items, size_t count)
{
    if (count > 1) qsort(items, count, sizeof(*items), compare_items);
}

TvFlightCamera tv_flight_chase_camera(const TvFlightCamera *player)
{
    TvFlightCamera camera = *player;
    camera.x -= 0.24 * sin(player->yaw) * cos(player->pitch);
    camera.z -= 0.24 * cos(player->yaw) * cos(player->pitch);
    camera.y -= 0.24 * sin(player->pitch);
    camera.y += 0.06;
    return camera;
}

void tv_flight_advance(TvFlightCamera *camera, const TvTerrain *terrain,
                       double dt, double turn, double pitch, double speed)
{
    double ground;
    camera->yaw += turn * dt;
    camera->pitch += pitch * dt;
    if (camera->pitch > 1.0) camera->pitch = 1.0;
    if (camera->pitch < -1.0) camera->pitch = -1.0;
    camera->x += sin(camera->yaw) * cos(camera->pitch) * speed * dt;
    camera->z += cos(camera->yaw) * cos(camera->pitch) * speed * dt;
    camera->y += sin(camera->pitch) * speed * dt;
    camera->x -= floor(camera->x / 256.0) * 256.0;
    camera->z -= floor(camera->z / 256.0) * 256.0;
    ground = tv_terrain_height(terrain, camera->x, camera->z);
    if (camera->y < ground + 0.4) camera->y = ground + 0.4;
}

int tv_flight_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                      const TvFlightCamera *camera, const TvFlightVertex *points,
                      size_t count, SDL_Color color)
{
    CameraVertex input[8], clipped[16];
    SDL_Vertex triangles[42];
    size_t i, n = 0, t = 0;
    const double near_plane = 0.15, focal = 330.0;
    double sy = sin(camera->yaw), cy = cos(camera->yaw);
    double sp = sin(camera->pitch), cp = cos(camera->pitch);
    if (count < 3 || count > 8) return 0;
    for (i = 0; i < count; ++i) {
        double dx = points[i].x - camera->x, dy = points[i].y - camera->y;
        double dz = points[i].z - camera->z;
        double forward = dx * sy + dz * cy;
        input[i] = (CameraVertex){dx * cy - dz * sy, dy * cp - forward * sp,
                                  dy * sp + forward * cp, points[i].u, points[i].v};
    }
    for (i = 0; i < count; ++i) {
        CameraVertex a = input[i], b = input[(i + 1) % count];
        int inside_a = a.z >= near_plane, inside_b = b.z >= near_plane;
        if (inside_a) clipped[n++] = a;
        if (inside_a != inside_b) {
            double f = (near_plane - a.z) / (b.z - a.z);
            clipped[n++] = (CameraVertex){a.x + f * (b.x - a.x), a.y + f * (b.y - a.y),
                near_plane, a.u + f * (b.u - a.u), a.v + f * (b.v - a.v)};
        }
    }
    if (n < 3) return 1;
    for (i = 1; i + 1 < n; ++i) {
        size_t ids[3] = {0, i, i + 1}, j;
        for (j = 0; j < 3; ++j) {
            CameraVertex p = clipped[ids[j]];
            triangles[t++] = (SDL_Vertex){{(float)(512 + focal * p.x / p.z),
                                           (float)(384 - focal * p.y / p.z)},
                                          color, {(float)p.u, (float)p.v}};
        }
    }
    if (SDL_RenderGeometry(renderer, texture, triangles, (int)t, NULL, 0) != 0) {
        fprintf(stderr, "Flight geometry failed: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}
