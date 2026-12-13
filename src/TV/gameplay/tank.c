#include "tank.h"
#include "cave.h"

#include <math.h>
#include <stdio.h>

static const double tile = 1048576.0;
static const double tau = 6.28318530717958647692;

static double delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

static int gun_mount(int32_t logic)
{
    return logic == 12 || logic == 13 || logic == 14 || logic == 23
        || logic == 27 || logic == 30 || logic == 31 || logic == 35;
}

static void muzzle_position(const TvTank *tank, size_t index, double *x, double *y, double *z)
{
    const double *v = tank->muzzle[index];
    double c = cos(tank->pose.yaw), s = sin(tank->pose.yaw);
    double cp = cos(tank->pose.pitch), sp = sin(tank->pose.pitch);
    double forward = v[2] * cp - v[1] * sp;
    *x += v[0] * c + forward * s;
    *y += v[1] * cp + v[2] * sp;
    *z += -v[0] * s + forward * c;
}

static double tank_model_min_y(const TvModel *model)
{
    double min_y;
    size_t i;
    if (!model || !model->vertex_count || model->scale <= 0) return 0.0;
    min_y = (double)model->vertices[0].y / model->scale / 16.0;
    for (i = 1; i < model->vertex_count; ++i) {
        double vy = (double)model->vertices[i].y / model->scale / 16.0;
        if (vy < min_y) min_y = vy;
    }
    return min_y;
}

static double tank_surface_y(const TvObject *object, const TvObjectDefinition *def,
                             const TvTerrain *terrain, const TvModel *model)
{
    double mx = tv_world_to_map(object->x), mz = tv_world_to_map(object->z);
    double offset_y;
    if (def->logic == 31) return tv_cave_ceiling(terrain, mx, mz);
    offset_y = def->offset_y / tile;
    /* DESERT.DEF grndgun.bin (logic 3) carries a +0.049 offset_y even though
       its base already starts at y = 0, lifting all desert turrets off the sand. */
    if (def->logic == 3 && offset_y > 0.0 && model && tank_model_min_y(model) >= -1e-4)
        offset_y = 0.0;
    return tv_terrain_height(terrain, mx, mz) + offset_y;
}

void tv_tank_reseat(TvTank *tank, const TvObject *object, const TvObjectDefinition *def,
                    const TvTerrain *terrain, const TvModel *model)
{
    if (!tank || !tank->pose.enabled || !tank->surface || !terrain) return;
    tank->pose.y = tank_surface_y(object, def, terrain, model);
    tank->pose.home_y = tank->pose.y;
}

int tv_tank_init(TvTank *tank, const TvObject *object, const TvObjectDefinition *def,
                 const TvTerrain *terrain, const TvModel *model)
{
    size_t i;
    *tank = (TvTank){0};
    if (object->strength <= 0 || !(gun_mount(def->logic) || def->logic == 1 || def->logic == 3
        || def->logic == 6 || def->logic == 10 || def->logic == 11 || def->logic == 22
        || def->logic == 26)) return 1;
    if (def->firing_vertices[0] < 0 || def->firing_vertices[0] > 8 || model->scale <= 0) {
        fprintf(stderr, "Invalid stationary weapon firing vertices or model scale: %s\n", def->model);
        return 0;
    }
    tank->muzzle_count = (size_t)def->firing_vertices[0];
    for (i = 0; i < tank->muzzle_count; ++i) {
        int32_t index = def->firing_vertices[i + 1];
        const TvModelVertex *vertex;
        if (index < 0 || (size_t)index >= model->vertex_count) {
            fprintf(stderr, "Invalid stationary weapon firing vertex %d in %s\n", index, def->model);
            return 0;
        }
        vertex = &model->vertices[index];
        tank->muzzle[i][0] = (double)vertex->x / model->scale / 16.0;
        tank->muzzle[i][1] = (double)vertex->y / model->scale / 16.0;
        tank->muzzle[i][2] = (double)vertex->z / model->scale / 16.0;
    }
    tank->pose.enabled = 1;
    tank->surface = terrain != NULL;
    if (terrain) {
        tank->pose.x = tv_world_offset_to_map(object->x, def->offset_x);
        tank->pose.z = tv_world_offset_to_map(object->z, def->offset_z);
        tank->pose.y = tank_surface_y(object, def, terrain, model);
    } else {
        tank->pose.x = (object->x + (double)def->offset_x) / tile;
        tank->pose.y = (object->y + (double)def->offset_y) / tile;
        tank->pose.z = (object->z + (double)def->offset_z) / tile;
    }
    tank->pose.yaw = object->yaw * (tau / 65536.0);
    tank->pose.pitch = -object->pitch * (tau / 65536.0);
    tank->pose.home_x = tank->pose.x;
    tank->pose.home_y = tank->pose.y;
    tank->pose.home_z = tank->pose.z;
    tank->gun_yaw = tank->pose.yaw;
    tank->gun_pitch = tank->pose.pitch;
    return 1;
}

int tv_tank_step(TvTank *tank, const TvObjectDefinition *def,
                 const TvFlightCamera *player, double player_speed, double dt)
{
    TvFighter *pose = &tank->pose;
    double dx, dy, dz, distance, travel, turn, yaw, pitch;
    double x = pose->x, y = pose->y, z = pose->z;
    int mounted = gun_mount(def->logic);
    if (!pose->enabled || dt <= 0) return 0;
    /* Logic 26 (shield generator fild.bin, GAME.EXE 0x27980): stationary
       spinner with a gentle vertical hover pulse. */
    if (def->logic == 26) {
        pose->aux_timer += dt;
        pose->yaw = remainder(pose->yaw + tau * 0.5 * dt, tau);
        pose->y = pose->home_y + 0.06 * sin(pose->aux_timer * 2.0);
        return 0;
    }
    dx = tank->surface ? delta(player->x - x) : player->x - x;
    dz = tank->surface ? delta(player->z - z) : player->z - z;
    double body_yaw = atan2(dx, dz);
    if (tank->surface && (fabs(floor(player->x - dx) - floor(player->x)) > 5
        || fabs(floor(player->z - dz) - floor(player->z)) > 5)) return 0;
    if (mounted && tank->muzzle_count && def->logic != 12 && def->logic != 13)
        muzzle_position(tank, 0, &x, &y, &z);
    dx = tank->surface ? delta(player->x - x) : player->x - x;
    dy = player->y - y;
    dz = tank->surface ? delta(player->z - z) : player->z - z;
    distance = hypot(hypot(dx, dz), dy);
    double speed = def->logic == 12 || def->logic == 13
        ? 2.0 * def->motion_weapon.speed / tile : def->second_weapon[3] / tile;
    travel = def->logic != 3 && speed > 0 ? distance / speed : 0;
    dx += sin(player->yaw) * cos(player->pitch) * player_speed * travel;
    dy += sin(player->pitch) * player_speed * travel;
    dz += cos(player->yaw) * cos(player->pitch) * player_speed * travel;
    yaw = atan2(dx, dz);
    pitch = atan2(dy, hypot(dx, dz));
    turn = fmin(1.0, fmax(0.0, def->motion_weapon.turn / 65536.0 * dt));
    if (mounted) {
        if (def->logic == 23) {
            /* Logic 23 (volcano, GAME.EXE 0x27700): erupts upward at varying angles. */
            pose->aux_timer += dt;
            tank->gun_yaw = remainder(pose->aux_timer * 2.3 + pose->x * 3.1, tau);
            tank->gun_pitch = 1.05 + 0.35 * sin(pose->aux_timer * 1.7);
        } else {
            tank->gun_yaw += remainder(yaw - tank->gun_yaw, tau) * turn;
            tank->gun_pitch += (pitch - tank->gun_pitch) * turn;
            if (def->logic == 31 || def->logic == 35) pose->yaw += tau / 8 * dt;
            else if (def->logic == 27 || def->logic == 30)
                pose->yaw += remainder(body_yaw - pose->yaw, tau) * turn;
        }
    } else {
        if (def->logic != 11) pose->yaw += remainder(yaw - pose->yaw, tau) * turn;
        if (def->logic != 10) pose->pitch += (pitch - pose->pitch) * turn;
    }
    if (def->motion_weapon.fire_interval <= 0) return 0;
    pose->fire_clock += dt;
    if (pose->fire_clock > def->motion_weapon.fire_interval / 65536.0) {
        pose->fire_clock -= def->motion_weapon.fire_interval / 65536.0;
        return mounted || hypot(dx, dz) < (def->logic == 3 ? 1.25 : 5.0);
    }
    return 0;
}

void tv_tank_shot_init(TvFighterShot *shot, TvTank *tank, const TvObjectDefinition *def)
{
    TvFighter gun = tank->pose;
    if (gun_mount(def->logic)) {
        gun.yaw = tank->gun_yaw;
        gun.pitch = tank->gun_pitch;
    }
    tv_fighter_shot_init(shot, &gun, def);
    if (tank->muzzle_count) {
        muzzle_position(tank, tank->next_muzzle, &shot->x, &shot->y, &shot->z);
        tank->next_muzzle = (tank->next_muzzle + 1) % tank->muzzle_count;
    }
    if (tank->surface) {
        shot->x -= floor(shot->x / 256.0) * 256.0;
        shot->z -= floor(shot->z / 256.0) * 256.0;
    }
}
