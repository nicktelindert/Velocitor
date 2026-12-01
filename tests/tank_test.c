#include "tank.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjectDefinition def = {0};
    TvObject object = {0};
    TvModelVertex vertices[] = {{16, 32, 48}, {-16, 32, 48}};
    TvModel model = {.scale = 1, .vertices = vertices, .vertex_count = 2};
    TvTank tank;
    TvFighterShot shot;
    TvFlightCamera player = {.y = 2, .z = 2};
    TvPlayerHealth health = {.shields = 65535};
    CHECK(terrain != NULL);
    def.logic = 10;
    def.motion_weapon.turn = 65536;
    def.motion_weapon.fire_interval = 65536;
    def.motion_weapon.shot_damage = 4096;
    def.second_weapon[3] = 2097152;
    def.firing_vertices[0] = 2;
    def.firing_vertices[1] = 0;
    def.firing_vertices[2] = 1;
    object.strength = 1;
    CHECK(tv_tank_init(&tank, &object, &def, terrain, &model));
    CHECK(tank.pose.enabled && tank.muzzle_count == 2 && tank.pose.y == 0);
    CHECK(!tv_tank_step(&tank, &def, &player, 0, 1));
    CHECK(tv_tank_step(&tank, &def, &player, 0, 0.01));
    CHECK(tank.pose.x == 0 && tank.pose.z == 0 && tank.pose.pitch == 0);
    tv_tank_shot_init(&shot, &tank, &def);
    CHECK(shot.x == 1 && shot.y == 2 && shot.z == 3 && shot.vz == 2);
    CHECK(shot.type == 0 && shot.damage == 4096);
    tv_tank_shot_init(&shot, &tank, &def);
    CHECK(shot.x == 255 && shot.y == 2 && shot.z == 3);
    tank.pose.yaw = 1.5707963267948966;
    tv_tank_shot_init(&shot, &tank, &def);
    CHECK(fabs(shot.x - 3) < 1e-10 && fabs(shot.z - 255) < 1e-10);
    CHECK(fabs(shot.vx - 2) < 1e-10);
    tank.pose.yaw = 0;
    tank.pose.fire_clock = 0;
    player.x = 2; player.z = 0;
    CHECK(!tv_tank_step(&tank, &def, &player, 0, 0.5));
    CHECK(fabs(tank.pose.yaw - 0.7853981633974483) < 1e-10);
    tank.pose.yaw = 0;
    player = (TvFlightCamera){.y = 2, .z = 2, .yaw = 1.5707963267948966};
    CHECK(!tv_tank_step(&tank, &def, &player, 1, 0.1));
    CHECK(tank.pose.yaw > 0);
    player.x = 10;
    tank.pose.fire_clock = 0;
    CHECK(!tv_tank_step(&tank, &def, &player, 0, 2));
    CHECK(tank.pose.fire_clock == 0);
    player.x = 255.9; player.z = 0; player.y = 2;
    tank.pose.x = 0.1; tank.pose.z = 0; tank.pose.y = 2;
    tank.pose.fire_clock = 1;
    CHECK(tv_tank_step(&tank, &def, &player, 0, 0.01));
    tank.muzzle_count = 0;
    tv_tank_shot_init(&shot, &tank, &def);
    shot.x = player.x; shot.z = player.z;
    CHECK(tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.001));
    CHECK(health.shields == 61439);
    object.strength = 0;
    CHECK(tv_tank_init(&tank, &object, &def, terrain, &model) && !tank.pose.enabled);
    object.strength = 1;
    def.logic = 7;
    CHECK(tv_tank_init(&tank, &object, &def, terrain, &model) && !tank.pose.enabled);
    def.logic = 10;
    def.firing_vertices[2] = 2;
    CHECK(!tv_tank_init(&tank, &object, &def, terrain, &model));
    free(terrain);
    return 0;
}
