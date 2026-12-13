#include "fighter.h"
#include "model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static int terrain_avoidance(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjectDefinition def = {.radius = 209715, .motion_weapon = {.speed = 1048576, .turn = 32768},
        .attack_retreat = {32, 16}};
    CHECK(terrain);
    for (int ridge = 0; ridge < 2; ++ridge) {
        if (ridge)
            for (int z = 0; z < 2; ++z)
                for (int x = 0; x < 256; ++x) terrain->heights[z * 256 + x] = 64;
        TvFighter fighter = {.enabled = 1, .y = 2, .z = ridge ? 254.5 : 0,
            .pitch = -.8, .clearance = 1.1};
        TvFlightCamera player = {.y = .03, .z = ridge ? 2.5 : 3};
        double distance = 0;
        for (int frame = 0; frame < 1800; ++frame) {
            double old_x = fighter.x, old_z = fighter.z;
            tv_fighter_step(&fighter, &def, 0, terrain, &player, 1.0 / 60);
            distance += hypot(remainder(fighter.x - old_x, 256), remainder(fighter.z - old_z, 256));
            const double vertices[][3] = {{0, 0, -1}, {0, 0, 1}, {-.5, 0, 0}, {.5, 0, 0}};
            for (size_t i = 0; i < sizeof(vertices) / sizeof(*vertices); ++i) {
                double forward = vertices[i][2] * cos(fighter.pitch);
                double x = fighter.x + vertices[i][0] * cos(fighter.yaw) + forward * sin(fighter.yaw);
                double y = fighter.y + vertices[i][2] * sin(fighter.pitch);
                double z = fighter.z - vertices[i][0] * sin(fighter.yaw) + forward * cos(fighter.yaw);
                CHECK(y > tv_terrain_height(terrain, x, z) + .05);
            }
        }
        CHECK(distance > 2);
    }
    free(terrain);
    return 0;
}

static int real_terrain_avoidance(void)
{
    const char *levels[] = {"ARTIC.LVL", "CANYON6.LVL", "MINE6.LVL", "LAVA6.LVL"};
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvPod pod = {0};
    int tested = 0;
    CHECK(terrain && tv_pod_read("TV/CDROM.POD", &pod));
    for (size_t level = 0; level < sizeof(levels) / sizeof(*levels); ++level) {
        TvObjects objects = {0};
        CHECK(tv_terrain_load_level("TV/CDROM.POD", levels[level], terrain));
        CHECK(tv_objects_load("TV/CDROM.POD", levels[level], &objects));
        for (size_t n = 0; n < objects.definition_count; ++n) {
            const TvObjectDefinition *def = &objects.definitions[n];
            TvObject object = {.strength = 65535, .x = 134217728, .z = 134217728};
            TvFighter fighter;
            TvModel model = {0};
            double radius = 0;
            tv_fighter_init(&fighter, &object, def, terrain);
            if (!fighter.enabled || fighter.walker) continue;
            CHECK(tv_model_load("TV/CDROM.POD", &pod, def->model, &model));
            for (size_t v = 0; v < model.vertex_count; ++v)
                radius = fmax(radius, hypot(hypot(model.vertices[v].x, model.vertices[v].y),
                                           model.vertices[v].z) / model.scale / 16);
            fighter.state = TV_FIGHTER_ATTACK;
            tv_fighter_set_radius(&fighter, terrain, radius);
            for (int frame = 0; frame < 600; ++frame) {
                TvFlightCamera player = {.x = fighter.x + .5, .z = fighter.z + 1};
                player.y = tv_terrain_height(terrain, player.x, player.z) + .03;
                tv_fighter_step(&fighter, def, n, terrain, &player, 1.0 / 60);
                for (size_t v = 0; v < model.vertex_count; ++v) {
                    double x = model.vertices[v].x / (16.0 * model.scale);
                    double y = model.vertices[v].y / (16.0 * model.scale);
                    double z = model.vertices[v].z / (16.0 * model.scale);
                    double forward = z * cos(fighter.pitch) - y * sin(fighter.pitch);
                    double wx = fighter.x + x * cos(fighter.yaw) + forward * sin(fighter.yaw);
                    double wy = fighter.y + y * cos(fighter.pitch) + z * sin(fighter.pitch);
                    double wz = fighter.z - x * sin(fighter.yaw) + forward * cos(fighter.yaw);
                    CHECK(wy > tv_terrain_height(terrain, wx, wz) + .05);
                }
            }
            printf("%s: %s stayed above terrain\n", levels[level], def->model);
            ++tested;
            tv_model_free(&model);
        }
        tv_objects_free(&objects);
        tv_terrain_free(terrain);
    }
    CHECK(tested > 0);
    tv_pod_free(&pod);
    free(terrain);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--real-data")) return real_terrain_avoidance();
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjectDefinition def = {0};
    TvObject object = {0};
    TvFighter fighter;
    TvFlightCamera player = {.y = 4};
    CHECK(terrain != NULL);
    def.logic = 7;
    def.radius = 524288;
    def.motion_weapon.turn = 65536;
    def.attack_retreat[0] = 32;
    def.attack_retreat[1] = 16;
    object.strength = 1;
    object.x = -1048576;
    object.z = 1048576;
    tv_fighter_init(&fighter, &object, &def, terrain);
    CHECK(fighter.enabled && fighter.x == 255 && fighter.z == 1);
    CHECK(fabs(fighter.y - 0.6) < 1e-12);
    def.logic = 10;
    tv_fighter_init(&fighter, &object, &def, terrain);
    CHECK(!fighter.enabled);
    def.logic = 7;
    object.strength = 0;
    tv_fighter_init(&fighter, &object, &def, terrain);
    CHECK(!fighter.enabled);

    /* The C-Nome ground robots (logic 19, episode three) walk toward the
       player instead of standing still. */
    def.logic = 19;
    def.radius = 214232;
    def.motion_weapon.speed = 250000;
    object.strength = 1;
    tv_fighter_init(&fighter, &object, &def, terrain);
    CHECK(fighter.enabled && fighter.state == TV_FIGHTER_ATTACK);
    {
        TvFlightCamera nearby = {.y = .5, .x = fighter.x, .z = fighter.z + 2};
        double x = fighter.x, z = fighter.z;
        for (int frame = 0; frame < 120; ++frame)
            tv_fighter_step(&fighter, &def, 0, terrain, &nearby, 1.0 / 60);
        CHECK(hypot(remainder(fighter.x - x, 256), remainder(fighter.z - z, 256)) > .1);
        /* The walker stays glued to the surface instead of flying. */
        CHECK(fabs(fighter.y) < 1e-12);
        CHECK(fighter.pitch == 0);
    }
    def.logic = 7;
    def.radius = 524288;
    def.motion_weapon.speed = 0;

    {
        TvObjectDefinition mothership = {.logic = 28, .motion_weapon = {.fire_interval = 32768}};
        TvObject boss = {.strength = 65535};
        TvFlightCamera nearby = {.y = 4, .z = 1.5};
        tv_fighter_init(&fighter, &boss, &mothership, terrain);
        CHECK(fighter.enabled && fighter.state == TV_FIGHTER_TAKEOFF);
        CHECK(!tv_fighter_step(&fighter, &mothership, 0, terrain, &nearby, 8));
        CHECK(fighter.state == TV_FIGHTER_TAKEOFF && fighter.y == 2 && fighter.fire_clock == 0);
        CHECK(!tv_fighter_step(&fighter, &mothership, 0, terrain, &nearby, 8));
        CHECK(fighter.state == TV_FIGHTER_ATTACK && fighter.y == 4);
        CHECK(tv_fighter_step(&fighter, &mothership, 0, terrain, &nearby, .51));
    }

    fighter = (TvFighter){1, 0, 4, 1.5, 0, 0, TV_FIGHTER_ATTACK, 0, 0};
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fighter.state == TV_FIGHTER_ATTACK);
    fighter.z = 1.49;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fighter.state == TV_FIGHTER_BREAK_OFF);
    fighter.z = 2.5;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fighter.state == TV_FIGHTER_BREAK_OFF);
    fighter.z = 2.51;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fighter.state == TV_FIGHTER_ATTACK);

    fighter = (TvFighter){1, 0, 4, 6, 0, 0, TV_FIGHTER_ATTACK, 0, 0};
    def.motion_weapon.speed = 1048576;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 1);
    CHECK(fighter.z == 6 && fighter.state == TV_FIGHTER_ATTACK);
    fighter = (TvFighter){1, 0, 4, 3.5, 0, 0, TV_FIGHTER_ATTACK, 0, 0};
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 1);
    CHECK(fabs(fighter.z - 2.5) < 1e-10);
    CHECK(fabs(fabs(fighter.yaw) - 3.14159265358979323846) < 1e-10);
    {
        TvFighter scout = {1, 0, 4, 3.5, 3.14159265358979323846, 0, TV_FIGHTER_ATTACK, 0, 0};
        TvFighter rider = scout;
        def.motion_weapon.speed = 1000000;
        tv_fighter_step(&scout, &def, 0, terrain, &player, 0.5);
        def.motion_weapon.speed = 1200000;
        tv_fighter_step(&rider, &def, 0, terrain, &player, 0.5);
        CHECK(rider.z < scout.z);
        CHECK(fabs((scout.z - rider.z) - 100000.0 / 1048576.0) < 1e-10);
    }

    player.x = 255.9;
    player.z = 0;
    fighter = (TvFighter){1, 0.1, 4, 0.5, 0, 0, TV_FIGHTER_ATTACK, 0, 0};
    def.motion_weapon.speed = 0;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fighter.state == TV_FIGHTER_BREAK_OFF);
    fighter.y = -1;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fabs(fighter.y - 0.6) < 1e-10 && fighter.pitch > 0);
    {
        TvFighterShot shot;
        player = (TvFlightCamera){.y = 4};
        def.motion_weapon.speed = 0;
        def.motion_weapon.turn = 0;
        def.motion_weapon.fire_interval = 32768;
        def.motion_weapon.shot_type = 6;
        def.motion_weapon.shot_damage = 8192;
        def.second_weapon[3] = 2097152;
        fighter = (TvFighter){1, 0, 4, 2.5, 3.14159265358979323846,
                              0, TV_FIGHTER_ATTACK, 0, 0};
        CHECK(!tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.5));
        CHECK(tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.01));
        CHECK(fabs(fighter.fire_clock - 0.01) < 1e-10);
        tv_fighter_shot_init(&shot, &fighter, &def);
        CHECK(shot.active && shot.type == 6 && shot.damage == 8192);
        CHECK(fabs(shot.vz + 2.0) < 1e-10 && fabs(shot.vy) < 1e-10);
        tv_fighter_shot_step(&shot, terrain, 0.5);
        CHECK(shot.active && fabs(shot.z - 1.5) < 1e-10);
        tv_fighter_shot_step(&shot, terrain, 1.5);
        CHECK(!shot.active);
        fighter.z = 3.0;
        fighter.fire_clock = 0;
        CHECK(!tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.51));
        CHECK(fabs(fighter.fire_clock - 0.01) < 1e-10);
        fighter.state = TV_FIGHTER_BREAK_OFF;
        fighter.z = 1.5;
        fighter.fire_clock = 0;
        CHECK(!tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.6));
        CHECK(fighter.fire_clock == 0);
        fighter.state = TV_FIGHTER_ATTACK;
        fighter.z = 6;
        CHECK(!tv_fighter_step(&fighter, &def, 0, terrain, &player, 1));
        CHECK(fighter.fire_clock == 0);
        shot = (TvFighterShot){255.9, 1, 0, 2, 0, 0, 0, 6, 8192, 1, 0, 0};
        tv_fighter_shot_step(&shot, terrain, 0.1);
        CHECK(shot.active && fabs(shot.x - 0.1) < 1e-10);
        shot = (TvFighterShot){0, 0.1, 0, 0, -2, 0, 0, 6, 8192, 1, 0, 0};
        tv_fighter_shot_step(&shot, terrain, 0.1);
        CHECK(!shot.active);
        {
            TvPlayerHealth health = {.shields = 65535};
            shot = (TvFighterShot){0, 4, 0.1, 0, 0, -1, 0, 6, 8192, 1, 0, 0};
            CHECK(tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.1));
            CHECK(!shot.active && health.shields == 57343 && health.grace == 1);
            shot = (TvFighterShot){0, 4, 0, 0, 0, 0, 0, 6, 8192, 1, 0, 0};
            CHECK(!tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.01));
            CHECK(shot.active && health.shields == 57343);
            tv_player_health_step(&health, 1);
            CHECK(tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.01));
            CHECK(health.shields == 49151);
            tv_player_health_step(&health, 1);
            shot = (TvFighterShot){0.0625, 4, 0, 0, 0, 0, 0, 6, 8192, 1, 0, 0};
            CHECK(!tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.01));
            CHECK(shot.active && health.shields == 49151);
            player.x = 255.99;
            shot.x = 0.01; shot.damage = 60000;
            CHECK(tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.01));
            CHECK(health.shields == 0 && !shot.active);
            tv_player_health_step(&health, 2);
            shot.active = 1;
            CHECK(!tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.01));
            CHECK(health.shields == 0 && shot.active);
        }
        {
            TvPlayerHealth health = {.shields = 65535};
            int tunnel;
            player = (TvFlightCamera){.y = 4};
            health.invulnerable = 1;
            for (tunnel = 0; tunnel <= 1; ++tunnel) {
                shot = (TvFighterShot){0, 4, 0.1, 0, 0, -1, 0, 6, 8192, 1, 0, 0};
                CHECK(tv_fighter_shot_step_player(&shot, tunnel ? NULL : terrain, &player, &health, 0.1));
                CHECK(!shot.active && health.shields == 65535 && health.grace == 1);
                tv_player_health_step(&health, 1);
            }
            health.invulnerable = 0;
            shot = (TvFighterShot){0, 4, 0.1, 0, 0, -1, 0, 6, 8192, 1, 0, 0};
            CHECK(tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.1));
            CHECK(!shot.active && health.shields == 57343);
            health.grace = 0;
            health.invisibility_time = 2;
            health.invincibility_time = 3;
            shot = (TvFighterShot){.x = player.x, .y = player.y, .z = player.z,
                                   .active = 1, .damage = 8192};
            CHECK(tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.1));
            CHECK(health.shields == 57343);
            tv_player_health_step(&health, 2);
            CHECK(health.invisibility_time == 0 && health.invincibility_time == 1);
            tv_player_health_step(&health, 1);
            CHECK(!tv_player_health_protected(&health));
            shot = (TvFighterShot){.x = player.x, .y = player.y, .z = player.z,
                                   .active = 1, .damage = 8192};
            CHECK(tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.1));
            CHECK(health.shields == 49151);
        }
        {
            TvPlayerHealth health = {.shields = 65535};
            player = (TvFlightCamera){.x = 255.9, .y = 4};
            TvFighterShot shot = {1.1, 4, 0, -2, 0, 0, 0, 6, 8192, 1, 0, 0};
            CHECK(!tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.15));
            CHECK(shot.proximity_played && shot.proximity_pending);
            shot.proximity_pending = 0;
            CHECK(!tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.1));
            CHECK(!shot.proximity_pending);
            shot = (TvFighterShot){0.1, 4, 0, 1, 0, 0, 0, 6, 8192, 1, 0, 0};
            CHECK(!tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.1));
            CHECK(!shot.proximity_played && !shot.proximity_pending);
            shot = (TvFighterShot){0.1, 0.01, 0, 0, -1, 0, 0, 6, 8192, 1, 0, 0};
            CHECK(!tv_fighter_shot_step_player(&shot, terrain, &player, &health, 0.1));
            CHECK(!shot.active && !shot.proximity_pending);
        }
    }
    free(terrain);
    CHECK(!terrain_avoidance());
    /* Regression: chaser (logic 2/4) climbs when player is above it, fighter
       banks into turns, and special logics (17, 18, 25, 26, 32) run cleanly. */
    {
        TvTerrain *flat = calloc(1, sizeof(*flat));
        TvFlightCamera high_player = {.x = 0, .y = 5, .z = 2};
        TvObjectDefinition chaser_def = {.logic = 4, .radius = 131072,
            .motion_weapon = {.speed = 1048576, .turn = 65536}};
        TvObject obj = {.strength = 65535};
        TvFighter f;
        CHECK(flat);
        tv_fighter_init(&f, &obj, &chaser_def, flat);
        f.y = 1.0; f.z = 0; f.pitch = 0;
        for (int s = 0; s < 30; ++s)
            tv_fighter_step(&f, &chaser_def, 0, flat, &high_player, 1.0 / 60);
        CHECK(f.pitch > 0.1 && f.y > 1.1);

        /* Fighter banking into a turn. */
        TvObjectDefinition ftr_def = {.logic = 7, .radius = 131072,
            .motion_weapon = {.speed = 1048576, .turn = 65536},
            .attack_retreat = {32, 16}};
        TvFlightCamera side_player = {.x = 2, .y = 4, .z = 0};
        tv_fighter_init(&f, &obj, &ftr_def, flat);
        f.x = 0; f.y = 4; f.z = 0; f.yaw = 0;
        for (int s = 0; s < 20; ++s)
            tv_fighter_step(&f, &ftr_def, 0, flat, &side_player, 1.0 / 60);
        CHECK(fabs(f.roll) > 0.05);

        /* Logic 18: tumbling falling asteroid. */
        TvObjectDefinition ast_def = {.logic = 18};
        tv_fighter_init(&f, &obj, &ast_def, flat);
        CHECK(f.enabled);
        tv_fighter_step(&f, &ast_def, 0, flat, &high_player, 0.1);
        CHECK(f.y > 3.0 && fabs(f.pitch) > 0.1 && fabs(f.yaw) > 0.05 && fabs(f.roll) > 0.05);

        /* Logic 25 (amissile.bin): stays seated on terrain even after radius setup. */
        {
            TvObjectDefinition mis_def = {.logic = 25, .radius = 1129000};
            tv_fighter_init(&f, &obj, &mis_def, flat);
            tv_fighter_set_radius(&f, flat, 1.08);
            CHECK(f.enabled && f.grounded && fabs(f.y) < 1e-9);
        }

        /* Logic 32: helicopter takes off, hovers and fires. */
        TvObjectDefinition heli_def = {.logic = 32, .radius = 131072,
            .motion_weapon = {.speed = 1048576, .turn = 65536, .fire_interval = 32768},
            .attack_retreat = {32, 16}};
        tv_fighter_init(&f, &obj, &heli_def, flat);
        CHECK(f.enabled && f.state == TV_FIGHTER_TAKEOFF);
        for (int s = 0; s < 300 && f.state == TV_FIGHTER_TAKEOFF; ++s)
            tv_fighter_step(&f, &heli_def, 0, flat, &high_player, 1.0 / 60);
        CHECK(f.state == TV_FIGHTER_ATTACK);
        f.substate = 0x384;
        int heli_fired = 0;
        for (int s = 0; s < 60; ++s)
            heli_fired += tv_fighter_step(&f, &heli_def, 0, flat, &high_player, 1.0 / 60);
        CHECK(heli_fired > 0);
        free(flat);
    }
    return 0;
}
