#include "tank.h"

#include <math.h>
#include <stdio.h>

static const double tile = 1048576.0;
static const double tau = 6.28318530717958647692;

static double delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

int tv_tank_init(TvTank *tank, const TvObject *object, const TvObjectDefinition *def,
                 const TvTerrain *terrain, const TvModel *model)
{
    size_t i;
    *tank = (TvTank){0};
    if (def->logic != 10 || object->strength <= 0) return 1;
    if (def->firing_vertices[0] < 0 || def->firing_vertices[0] > 8 || model->scale <= 0) {
        fprintf(stderr, "Invalid tank firing vertices or model scale: %s\n", def->model);
        return 0;
    }
    tank->muzzle_count = (size_t)def->firing_vertices[0];
    for (i = 0; i < tank->muzzle_count; ++i) {
        int32_t index = def->firing_vertices[i + 1];
        const TvModelVertex *vertex;
        if (index < 0 || (size_t)index >= model->vertex_count) {
            fprintf(stderr, "Invalid tank firing vertex %d in %s\n", index, def->model);
            return 0;
        }
        vertex = &model->vertices[index];
        tank->muzzle[i][0] = (double)vertex->x / model->scale / 16.0;
        tank->muzzle[i][1] = (double)vertex->y / model->scale / 16.0;
        tank->muzzle[i][2] = (double)vertex->z / model->scale / 16.0;
    }
    tank->pose.enabled = 1;
    tank->pose.x = tv_world_offset_to_map(object->x, def->offset_x);
    tank->pose.z = tv_world_offset_to_map(object->z, def->offset_z);
    tank->pose.y = tv_terrain_height(terrain, tv_world_to_map(object->x), tv_world_to_map(object->z))
                 + def->offset_y / tile;
    tank->pose.yaw = object->yaw * (tau / 65536.0);
    return 1;
}

int tv_tank_step(TvTank *tank, const TvObjectDefinition *def,
                 const TvFlightCamera *player, double player_speed, double dt)
{
    TvFighter *pose = &tank->pose;
    double dx, dy, dz, distance, travel, turn, yaw;
    if (!pose->enabled || dt <= 0) return 0;
    dx = delta(player->x - pose->x);
    dy = player->y - pose->y;
    dz = delta(player->z - pose->z);
    if (fabs(floor(player->x - dx) - floor(player->x)) > 5
        || fabs(floor(player->z - dz) - floor(player->z)) > 5) return 0;
    distance = hypot(hypot(dx, dz), dy);
    travel = def->second_weapon[3] > 0 ? distance / (def->second_weapon[3] / tile) : 0;
    dx += sin(player->yaw) * cos(player->pitch) * player_speed * travel;
    dz += cos(player->yaw) * cos(player->pitch) * player_speed * travel;
    yaw = atan2(dx, dz);
    turn = fmin(1.0, fmax(0.0, def->motion_weapon.turn / 65536.0 * dt));
    pose->yaw += remainder(yaw - pose->yaw, tau) * turn;
    if (def->motion_weapon.fire_interval <= 0) return 0;
    pose->fire_clock += dt;
    if (pose->fire_clock > def->motion_weapon.fire_interval / 65536.0) {
        pose->fire_clock -= def->motion_weapon.fire_interval / 65536.0;
        return hypot(dx, dz) < 5.0;
    }
    return 0;
}

void tv_tank_shot_init(TvFighterShot *shot, TvTank *tank, const TvObjectDefinition *def)
{
    tv_fighter_shot_init(shot, &tank->pose, def);
    if (tank->muzzle_count) {
        const double *v = tank->muzzle[tank->next_muzzle];
        double c = cos(tank->pose.yaw), s = sin(tank->pose.yaw);
        shot->x += v[0] * c + v[2] * s;
        shot->y += v[1];
        shot->z += -v[0] * s + v[2] * c;
        shot->x -= floor(shot->x / 256.0) * 256.0;
        shot->z -= floor(shot->z / 256.0) * 256.0;
        tank->next_muzzle = (tank->next_muzzle + 1) % tank->muzzle_count;
    }
}
