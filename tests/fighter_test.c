#include "fighter.h"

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
    CHECK(fabs(fighter.y - 0.25) < 1e-12);
    def.logic = 10;
    tv_fighter_init(&fighter, &object, &def, terrain);
    CHECK(!fighter.enabled);
    def.logic = 7;
    object.strength = 0;
    tv_fighter_init(&fighter, &object, &def, terrain);
    CHECK(!fighter.enabled);

    fighter = (TvFighter){1, 0, 4, 1.5, 0, 0, TV_FIGHTER_ATTACK, 0};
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

    fighter = (TvFighter){1, 0, 4, 6, 0, 0, TV_FIGHTER_ATTACK, 0};
    def.motion_weapon.speed = 1048576;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 1);
    CHECK(fighter.z == 6 && fighter.state == TV_FIGHTER_ATTACK);
    fighter = (TvFighter){1, 0, 4, 3.5, 0, 0, TV_FIGHTER_ATTACK, 0};
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 1);
    CHECK(fabs(fighter.z - 2.5) < 1e-10);
    CHECK(fabs(fabs(fighter.yaw) - 3.14159265358979323846) < 1e-10);
    {
        TvFighter scout = {1, 0, 4, 3.5, 3.14159265358979323846, 0, TV_FIGHTER_ATTACK, 0};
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
    fighter = (TvFighter){1, 0.1, 4, 0.5, 0, 0, TV_FIGHTER_ATTACK, 0};
    def.motion_weapon.speed = 0;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fighter.state == TV_FIGHTER_BREAK_OFF);
    fighter.y = -1;
    tv_fighter_step(&fighter, &def, 0, terrain, &player, 0.1);
    CHECK(fabs(fighter.y - 0.5) < 1e-10);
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
                              0, TV_FIGHTER_ATTACK, 0};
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
    return 0;
}
