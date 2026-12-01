#include "weapon.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvPlayerWeapon weapon = {0};
    TvFlightCamera player = {.y = 5};
    TvObject object = {.strength = 8192};
    TvObjectDefinition definition = {0};
    TvObjects objects = {.definitions = &definition, .definition_count = 1, .objects = &object, .object_count = 1};
    TvFighter fighter = {.enabled = 1};
    TvTank tank = {.pose = {.enabled = 1}};
    TvWeaponTarget target = {.y = 5, .z = 1, .half_x = 0.1, .half_y = 0.1, .half_z = 0.1};
    TvModelVertex vertices[] = {{-65536, 0, 0}, {0, 131072, 0}, {0, 0, 65536}};
    TvModel model = {.scale = 65536, .vertices = vertices, .vertex_count = 3};
    TvWeaponTarget bounds = {0};
    int shots = 0, i;
    CHECK(terrain != NULL);
    CHECK(tv_weapon_impact_type(33) == TV_IMPACT_BILLOW);
    CHECK(tv_weapon_impact_type(19) == TV_IMPACT_GROUND);
    CHECK(tv_weapon_impact_type(9) == TV_IMPACT_GROUND);
    CHECK(tv_weapon_impact_type(4) == TV_IMPACT_AIR);
    {
        TvPlayerWeapon ion_weapon = {.ion_ammo = 2, .selected_ion = 1};
        TvFlightCamera ion_player = {0};
        TvObject enemy = {.strength = 8192};
        TvObjects enemy_list = {.definitions = &definition, .objects = &enemy, .object_count = 1};
        TvWeaponTarget box = {.z = 1, .half_x = 1, .half_y = 1, .half_z = 0.1};
        CHECK(tv_weapon_fire(&ion_weapon, &ion_player, 0.5, 1, 1, 1.0 / 60));
        CHECK(ion_weapon.ion_ammo == 1 && ion_weapon.shots[0].ion);
        CHECK(fabs(hypot(hypot(ion_weapon.shots[0].vx, ion_weapon.shots[0].vy),
                         ion_weapon.shots[0].vz) - 2.0) < 1e-10);
        CHECK(tv_weapon_step(&ion_weapon, &enemy_list, NULL, NULL, &box, NULL, 0.5) == 1);
        CHECK(enemy.strength == 0);
        tv_weapon_clear_projectiles(&ion_weapon);
        CHECK(ion_weapon.ion_ammo == 1 && ion_weapon.selected_ion);
        CHECK(tv_weapon_fire(&ion_weapon, &ion_player, 0.5, 1, 1, 0.2));
        CHECK(ion_weapon.ion_ammo == 0 && !ion_weapon.selected_ion);
    }
    tv_weapon_target_bounds(&bounds, &model, 0);
    CHECK(fabs(bounds.half_x - 1.0 / 16) < 1e-10);
    CHECK(fabs(bounds.half_y - 2.0 / 16) < 1e-10);
    tv_weapon_target_bounds(&bounds, &model, 7);
    CHECK(fabs(bounds.half_x - 2.0 / 16) < 1e-10 && bounds.half_x == bounds.half_z);
    CHECK(tv_weapon_fire(&weapon, &player, 0.5, 1, 1, 1.0 / 60));
    CHECK(weapon.shots[0].x > 0 && weapon.shots[0].y < player.y);
    CHECK(fabs(weapon.shots[0].vz - 2.5) < 1e-10);
    CHECK(tv_weapon_step(&weapon, &objects, &fighter, &tank, &target, terrain, 0.5) == 1);
    CHECK(object.strength == 4096 && fighter.enabled && tank.pose.enabled && !weapon.shots[0].active);
    CHECK(weapon.impacts[0].type == TV_IMPACT_HIT && fabs(weapon.impacts[0].z - 0.9) < 1e-10);
    CHECK(!tv_weapon_fire(&weapon, &player, 0.5, 1, 1, 1.0 / 60));
    CHECK(!tv_weapon_fire(&weapon, &player, 0.5, 0, 1, 1.0 / 60));
    CHECK(tv_weapon_fire(&weapon, &player, 0.5, 1, 1, 1.0 / 60));
    CHECK(weapon.shots[0].x < 0);
    CHECK(tv_weapon_step(&weapon, &objects, &fighter, &tank, &target, terrain, 0.5) == 1);
    CHECK(object.strength == 0 && !fighter.enabled && !tank.pose.enabled);
    CHECK(!tv_weapon_fire(&weapon, &player, 0.5, 1, 0, 1.0 / 60));
    weapon = (TvPlayerWeapon){0};
    for (i = 0; i < 60; ++i)
        shots += tv_weapon_fire(&weapon, &player, 0.5, 1, 1, 1.0 / 60);
    CHECK(shots == 6);
    weapon = (TvPlayerWeapon){0};
    player.pitch = 3.141592653589793;
    CHECK(tv_weapon_fire(&weapon, &player, 0.5, 1, 1, 1.0 / 60));
    CHECK(weapon.shots[0].vz < 0 && weapon.shots[0].y > player.y);
    CHECK(fabs(weapon.shots[0].pitch - player.pitch) < 1e-10);
    CHECK(tv_weapon_step(&weapon, &objects, NULL, NULL, &target, terrain, 2.0) == 0);
    CHECK(!weapon.shots[0].active);
    {
        TvObjects empty = {0};
        weapon = (TvPlayerWeapon){0};
        player.yaw = 0.7; player.pitch = 0.3; player.roll = -0.5;
        CHECK(tv_weapon_fire(&weapon, &player, 0.5, 1, 1, 1.0 / 60));
        CHECK(weapon.shots[0].yaw == player.yaw && weapon.shots[0].pitch == player.pitch
              && weapon.shots[0].roll == player.roll);
        player.yaw = -1; player.pitch = -0.4; player.roll = 0.8;
        CHECK(tv_weapon_step(&weapon, &empty, NULL, NULL, NULL, terrain, 0.1) == 0);
        CHECK(weapon.shots[0].active && weapon.shots[0].yaw == 0.7
              && weapon.shots[0].pitch == 0.3 && weapon.shots[0].roll == -0.5);
    }
    {
        TvObjects empty = {0};
        weapon = (TvPlayerWeapon){0};
        weapon.shots[0] = (TvPlayerShot){.x = 1, .y = 0, .z = 2, .vz = 2, .active = 1};
        CHECK(tv_weapon_step(&weapon, &empty, NULL, NULL, NULL, NULL, 0.1) == 0);
        CHECK(weapon.shots[0].active && fabs(weapon.shots[0].z - 2.2) < 1e-10);
        CHECK(tv_weapon_step(&weapon, &empty, NULL, NULL, NULL, NULL, 2.0) == 0);
        CHECK(!weapon.shots[0].active);
    }
    {
        TvObject pair[] = {{.strength = 8192}, {.strength = 8192}};
        TvWeaponTarget boxes[] = {
            {.y = 5, .z = 2, .half_x = 0.1, .half_y = 0.1, .half_z = 0.1},
            {.y = 5, .z = 1, .half_x = 0.1, .half_y = 0.1, .half_z = 0.1}};
        TvObjects two = {.definitions = &definition, .definition_count = 1, .objects = pair, .object_count = 2};
        weapon = (TvPlayerWeapon){0};
        weapon.shots[0] = (TvPlayerShot){.x = 0, .y = 5, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &two, NULL, NULL, boxes, terrain, 0.6) == 1);
        CHECK(pair[0].strength == 8192 && pair[1].strength == 4096);
        weapon.shots[0] = (TvPlayerShot){.x = 0, .y = 0.1, .z = 0, .vy = -1, .vz = 4, .active = 1};
        boxes[1] = (TvWeaponTarget){.y = -0.5, .z = 2, .half_x = 0.1, .half_y = 0.1, .half_z = 0.1};
        CHECK(tv_weapon_step(&weapon, &two, NULL, NULL, boxes, terrain, 0.6) == 0);
        CHECK(!weapon.shots[0].active && pair[1].strength == 4096);
        weapon.shots[0] = (TvPlayerShot){.x = 255.9, .y = 5, .z = 0, .vx = 1, .active = 1};
        boxes[1] = (TvWeaponTarget){.x = 0.1, .y = 5, .half_x = 0.05, .half_y = 0.1, .half_z = 0.1};
        CHECK(tv_weapon_step(&weapon, &two, NULL, NULL, boxes, terrain, 0.3) == 1);
        CHECK(pair[1].strength == 0);
    }
    {
        TvObject building = {.strength = 4096, .initial_strength = 8192};
        TvObjectDefinition building_def = {.logic = 9, .radius = 1048576};
        TvObjects buildings = {.definitions = &building_def, .definition_count = 1,
                               .objects = &building, .object_count = 1};
        TvWeaponTarget box = {.y = 5, .z = 1, .half_x = 0.1, .half_y = 0.1, .half_z = 0.1};
        weapon = (TvPlayerWeapon){0};
        weapon.shots[0] = (TvPlayerShot){.y = 5, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &buildings, NULL, NULL, &box, terrain, 0.5) == 1);
        CHECK(building.destroyed && building.strength == 16384);
        CHECK(weapon.impact_count == 1 && weapon.impacts[0].destroyed);
        CHECK(weapon.impacts[0].type == TV_IMPACT_GROUND && weapon.impacts[0].y == 0
              && weapon.impacts[0].z == 1);
        weapon.shots[0] = (TvPlayerShot){.y = 5, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &buildings, NULL, NULL, &box, terrain, 0.5) == 1);
        CHECK(building.strength == 12288 && !weapon.impacts[0].destroyed);
        building.strength = 4096;
        weapon.shots[0] = (TvPlayerShot){.y = 5, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &buildings, NULL, NULL, &box, terrain, 0.5) == 1);
        CHECK(building.strength == 0 && weapon.impacts[0].destroyed);
    }
    {
        TvObject plane = {.strength = 4096};
        TvObjectDefinition plane_def = {.logic = 7, .radius = 262144};
        TvObjects aircraft = {.definitions = &plane_def, .objects = &plane, .object_count = 1};
        TvWeaponTarget box = {.x = 1, .y = 5, .z = 2, .half_x = 0.2, .half_y = 0.2,
                              .half_z = 0.2, .center_x = 0.1, .center_y = 0.2,
                              .center_z = 0.3, .yaw = 1.5707963267948966};
        weapon = (TvPlayerWeapon){0};
        weapon.shots[0] = (TvPlayerShot){.x = 1, .y = 5, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &aircraft, NULL, NULL, &box, terrain, 0.6) == 1);
        CHECK(weapon.impacts[0].type == TV_IMPACT_AIR);
        CHECK(fabs(weapon.impacts[0].x - 1.3) < 1e-10
              && fabs(weapon.impacts[0].y - 5.2) < 1e-10
              && fabs(weapon.impacts[0].z - 1.9) < 1e-10);
    }
    free(terrain);
    return 0;
}
