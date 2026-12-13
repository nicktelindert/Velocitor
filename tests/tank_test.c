#include "tank.h"
#include "cave.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static int stationary_weapons(const TvTerrain *terrain, const TvModel *model)
{
    const int logics[] = {1, 3, 6, 11, 12, 13, 14, 22, 27, 30, 31, 35};
    for (size_t i = 0; i < sizeof(logics) / sizeof(*logics); ++i) {
        TvObjectDefinition def = {.logic = logics[i],
            .motion_weapon = {.turn = 65536, .fire_interval = 32768, .shot_damage = 8192},
            .second_weapon = {0, 0, 0, 2097152}};
        TvObject object = {.strength = 1};
        TvTank tank;
        TvFighterShot shot;
        CHECK(tv_tank_init(&tank, &object, &def, terrain, model) && tank.pose.enabled);
        TvFlightCamera player = {.y = tank.pose.y + 1, .z = 1};
        CHECK(tv_tank_step(&tank, &def, &player, 0, 1));
        CHECK(tank.pose.x == 0 && tank.pose.z == 0);
        tv_tank_shot_init(&shot, &tank, &def);
        CHECK(shot.active && shot.damage == 8192 && shot.vy > 0 && shot.vz > 0);
        CHECK(fabs(shot.vy - shot.vz) < 1e-10);
        if (def.logic >= 12 && def.logic != 22) {
            CHECK(tank.pose.pitch == 0);
            if (def.logic == 31) {
                CHECK(tank.pose.y == tv_cave_ceiling(terrain, 0, 0));
                CHECK(tank.pose.yaw > 0);
            }
        }
        player.z = 2;
        if (def.logic == 3) CHECK(!tv_tank_step(&tank, &def, &player, 0, 1));
    }
    {
        TvObjectDefinition def = {.logic = 1,
            .motion_weapon = {.turn = 65536, .fire_interval = 32768},
            .second_weapon = {0, 0, 0, 2097152}};
        TvObject object = {.strength = 1, .x = -1048576, .y = 2097152, .z = 314572800};
        TvTank tank;
        TvFighterShot shot;
        CHECK(tv_tank_init(&tank, &object, &def, NULL, model) && tank.pose.enabled);
        CHECK(tank.pose.x == -1 && tank.pose.y == 2 && tank.pose.z == 300);
        TvFlightCamera player = {.x = -1, .y = 2, .z = 301};
        CHECK(tv_tank_step(&tank, &def, &player, 0, 1));
        tv_tank_shot_init(&shot, &tank, &def);
        CHECK(shot.x == -1 && shot.z == 300 && shot.vz == 2);
    }
    /* Logic 23 (volcano) erupts upward when player is within 5 tiles. */
    {
        TvObjectDefinition vdef = {.logic = 23,
            .motion_weapon = {.turn = 65536, .fire_interval = 32768, .shot_damage = 16378, .shot_type = 4},
            .second_weapon = {0, 0, 0, 1048576}};
        TvObject vobj = {.strength = 65535};
        TvTank vtank;
        TvFighterShot vshot;
        TvFlightCamera near_player = {.y = 1, .z = 2};
        CHECK(tv_tank_init(&vtank, &vobj, &vdef, terrain, model) && vtank.pose.enabled);
        CHECK(tv_tank_step(&vtank, &vdef, &near_player, 0, 1));
        tv_tank_shot_init(&vshot, &vtank, &vdef);
        CHECK(vshot.active && vshot.vy > 0.5 && vshot.damage == 16378);
    }
    /* Logic 26 (shield generator) spins continuously and hovers gently. */
    {
        TvObjectDefinition gdef = {.logic = 26, .offset_y = 1048576};
        TvObject gobj = {.strength = 65535};
        TvTank gtank;
        TvFlightCamera near_player = {.y = 1, .z = 2};
        CHECK(tv_tank_init(&gtank, &gobj, &gdef, terrain, model) && gtank.pose.enabled);
        CHECK(!tv_tank_step(&gtank, &gdef, &near_player, 0, 0.25));
        CHECK(fabs(gtank.pose.yaw) > 0.5 && fabs(gtank.pose.y - 1.0) > 0.01);
    }
    return 0;
}

static int real_data(TvTerrain *terrain)
{
    const char *levels[] = {"ARTIC6.LVL", "CANYON6.LVL", "MINE6.LVL", "LAVA6.LVL", "ALIEN6.LVL"};
    for (size_t i = 0; i < sizeof(levels) / sizeof(*levels); ++i) {
        TvObjects objects = {0};
        TvMission mission = {0};
        TvPod pod = {0};
        int tested = 0;
        CHECK(tv_terrain_load_level("TV/CDROM.POD", levels[i], terrain));
        CHECK(tv_objects_load("TV/CDROM.POD", levels[i], &objects));
        CHECK(tv_mission_load("TV/CDROM.POD", levels[i], &mission));
        CHECK(tv_pod_read("TV/CDROM.POD", &pod));
        for (size_t n = 0; n < objects.object_count; ++n) {
            const TvObject *object = &objects.objects[n];
            const TvObjectDefinition *def = &objects.definitions[object->definition];
            int boss = def->logic == 12 && object->strength > 0;
            for (size_t w = 0; w < mission.waypoint_count; ++w)
                if (mission.waypoints[w].type == 5 && mission.waypoints[w].boss_id == (int32_t)n)
                    boss = 1;
            if (!boss) continue;
            TvModel model = {0};
            TvTank tank;
            TvFighter fighter;
            TvFighterShot shot;
            CHECK(tv_model_load("TV/CDROM.POD", &pod, def->model, &model));
            printf("%s: testing boss %s (logic %d, strength %d)\n",
                   levels[i], def->model, def->logic, object->strength);
            CHECK(tv_tank_init(&tank, object, def, terrain, &model));
            tv_fighter_init(&fighter, object, def, terrain);
            CHECK(tank.pose.enabled || fighter.enabled);
            int fired = 0;
            for (int step = 0; step < 1800; ++step) {
                TvFighter *pose = tank.pose.enabled ? &tank.pose : &fighter;
                TvFlightCamera player = {.x = pose->x, .y = pose->y - .5, .z = pose->z + 1.5};
                if (tank.pose.enabled) {
                    if (!tv_tank_step(&tank, def, &player, 0, 1.0 / 60)) continue;
                    tv_tank_shot_init(&shot, &tank, def);
                } else {
                    if (!tv_fighter_step(&fighter, def, 0, terrain, &player, 1.0 / 60)) continue;
                    tv_fighter_shot_init(&shot, &fighter, def);
                }
                CHECK(shot.active && shot.damage > 0 && hypot(hypot(shot.vx, shot.vz), shot.vy) > 0);
                ++fired;
            }
            CHECK(fired > 0);
            printf("%s: boss %s fired %d shots\n", levels[i], def->model, fired);
            ++tested;
            tv_model_free(&model);
        }
        CHECK(tested > 0);
        tv_pod_free(&pod);
        tv_mission_free(&mission);
        tv_objects_free(&objects);
        tv_terrain_free(terrain);
    }
    return 0;
}

int main(int argc, char **argv)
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
    CHECK(argc == 1 || (argc == 2 && !strcmp(argv[1], "--real-data")));
    CHECK(stationary_weapons(terrain, &model) == 0);
    if (argc == 2) {
        CHECK(real_data(terrain) == 0);
        free(terrain);
        return 0;
    }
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
    /* Regression: flat-based logic-3 turret (DESERT grndgun.bin) ignores bogus
       positive offset_y so it sits on the terrain, while centered logic-1
       radar.bin keeps its offset; tv_tank_reseat updates height on terrain change. */
    {
        TvModelVertex flat_verts[] = {{0, 0, 0}, {0, 16, 0}};
        TvModel flat_model = {.scale = 1, .vertices = flat_verts, .vertex_count = 2};
        TvModelVertex centered_verts[] = {{0, -16, 0}, {0, 16, 0}};
        TvModel centered_model = {.scale = 1, .vertices = centered_verts, .vertex_count = 2};
        TvObjectDefinition grnd_def = {.logic = 3, .offset_y = 51200};
        TvObjectDefinition rad_def = {.logic = 1, .offset_y = 51200};
        TvObject tobj = {.strength = 65535};
        TvTank grnd, rad;
        CHECK(tv_tank_init(&grnd, &tobj, &grnd_def, terrain, &flat_model));
        CHECK(fabs(grnd.pose.y) < 1e-9);
        CHECK(tv_tank_init(&rad, &tobj, &rad_def, terrain, &centered_model));
        CHECK(fabs(rad.pose.y - 51200.0 / 1048576.0) < 1e-9);
        terrain->heights[0] = 64;
        tv_tank_reseat(&grnd, &tobj, &grnd_def, terrain, &flat_model);
        CHECK(fabs(grnd.pose.y - 2.0) < 1e-9);
        terrain->heights[0] = 0;
    }
    free(terrain);
    return 0;
}
