#include "cave.h"
#include "fighter.h"
#include "weapon.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(void)
{
    TvTerrain terrain = {0};
    TvFlightCamera previous = {.x = 0.5, .y = 7.9, .z = 0.5};
    TvFlightCamera player = previous, end;
    memset(terrain.heights, 220, sizeof(terrain.heights));
    CHECK(fabs(tv_cave_ceiling(&terrain, 0.5, 0.5) - 290.0 / 32.0) < 1e-9);
    CHECK(!tv_cave_solid_tile(&terrain, 0, 0));
    player.y = 5; player.pitch = -0.5;
    CHECK(tv_cave_constrain(&terrain, &previous, &player) == TV_CAVE_FLOOR);
    CHECK(fabs(player.y - (220.0 / 32.0 + TV_CAVE_CLEARANCE)) < 1e-9 && player.pitch > 0);
    player = previous; player.y = 10; player.pitch = 0.5;
    CHECK(tv_cave_constrain(&terrain, &previous, &player) == TV_CAVE_CEILING);
    CHECK(fabs(player.y - (290.0 / 32.0 - TV_CAVE_CLEARANCE)) < 1e-9 && player.pitch < 0);
    end = previous; end.y = 10;
    CHECK(tv_cave_projectile_hit(&terrain, &previous, &end, 0));
    CHECK(end.y >= tv_cave_ceiling(&terrain, end.x, end.z));
    {
        TvObjects objects = {0};
        TvPlayerWeapon weapon = {0};
        TvFighterShot enemy = {.x = 255.95, .y = 8, .z = .5,
                               .vx = .2, .vy = 3, .active = 1};
        weapon.shots[0] = (TvPlayerShot){.x = 255.95, .y = 8, .z = .5,
                                         .vx = .2, .vy = 3, .active = 1};
        CHECK(!tv_weapon_step_collide(&weapon, &objects, NULL, NULL, NULL, &terrain, .5,
                                       tv_cave_projectile_hit, &terrain));
        CHECK(!weapon.shots[0].active);
        CHECK(!tv_fighter_shot_step_collide(&enemy, &terrain, NULL, NULL, .5,
                                            tv_cave_projectile_hit, &terrain));
        CHECK(!enemy.active);
        weapon.shots[0] = (TvPlayerShot){.x = 255.95, .y = 8, .z = .5,
                                         .vx = .2, .active = 1};
        CHECK(!tv_weapon_step_collide(&weapon, &objects, NULL, NULL, NULL, &terrain, .5,
                                       tv_cave_projectile_hit, &terrain));
        CHECK(weapon.shots[0].active && weapon.shots[0].x < .1);
    }
    memset(terrain.heights, 255, sizeof(terrain.heights));
    CHECK(tv_cave_solid_tile(&terrain, -1, 255));
    player = previous; player.x += 1;
    CHECK(tv_cave_constrain(&terrain, &previous, &player) == TV_CAVE_ROCK);
    CHECK(player.x == previous.x && fabs(player.yaw - 3.141592653589793) < 1e-9);
    return 0;
}
