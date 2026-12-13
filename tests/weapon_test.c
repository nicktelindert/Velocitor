#include "weapon.h"
#include "cave.h"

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
        TvPlayerWeapon ion_weapon = {.ion_ammo = 2, .selected = TV_GUN_ION};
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
        CHECK(ion_weapon.ion_ammo == 1 && ion_weapon.selected == TV_GUN_ION);
        CHECK(tv_weapon_fire(&ion_weapon, &ion_player, 0.5, 1, 1, 0.2));
        CHECK(ion_weapon.ion_ammo == 0 && ion_weapon.selected == TV_GUN_PAC);
    }
    {
        TvPlayerWeapon arsenal = {.rtl_mode = 2, .rtl_ammo = 1, .pac_mode = 4, .pac_ammo = 1,
                                  .mam_ammo = 1, .sad_ammo = 1, .swt_ammo = 1, .dam_ammo = 1};
        TvFlightCamera origin = {0};
        tv_weapon_select(&arsenal, TV_GUN_RTL);
        CHECK(tv_weapon_fire(&arsenal, &origin, 0, 1, 1, 0.1));
        CHECK(arsenal.shots[0].gun == TV_GUN_RTL && arsenal.shots[1].gun == TV_GUN_RTL);
        CHECK(arsenal.rtl_mode == 1 && arsenal.rtl_ammo == -1 && arsenal.selected == TV_GUN_RTL);
        tv_weapon_clear_projectiles(&arsenal);
        tv_weapon_select(&arsenal, TV_GUN_PAC);
        CHECK(tv_weapon_fire(&arsenal, &origin, 0, 1, 1, 0.1));
        CHECK(arsenal.shots[3].active && arsenal.pac_mode == 1 && tv_weapon_ammo(&arsenal, TV_GUN_PAC) == -1);
        for (TvGun gun = TV_GUN_MAM; gun <= TV_GUN_SWT; ++gun) {
            TvObject enemy = {.strength = 0x10000};
            TvObjects group = {.definitions = &definition, .objects = &enemy, .object_count = 1};
            TvWeaponTarget box = {.z = 1, .half_x = 1, .half_y = 1, .half_z = 0.1};
            int damage = gun == TV_GUN_MAM ? 0x4000 : gun == TV_GUN_SAD ? 0x8000 : 0x10000;
            tv_weapon_clear_projectiles(&arsenal);
            tv_weapon_select(&arsenal, gun);
            CHECK(arsenal.selected == gun);
            CHECK(tv_weapon_fire(&arsenal, &origin, 0.5, 1, 1, 0.1));
            CHECK(arsenal.selected == TV_GUN_PAC && tv_weapon_ammo(&arsenal, gun) == 0);
            CHECK(tv_weapon_step(&arsenal, &group, NULL, NULL, &box, NULL, 0.7) == 1);
            CHECK(enemy.strength == 0x10000 - damage);
        }
        tv_weapon_clear_projectiles(&arsenal);
        tv_weapon_select(&arsenal, TV_GUN_DAM);
        CHECK(tv_weapon_fire(&arsenal, &origin, 0, 1, 1, 0.1));
        CHECK(arsenal.bomb_pending && !arsenal.dam_ammo && arsenal.selected == TV_GUN_PAC);
    }
    {
        TvPlayerWeapon bomb = {0};
        TvObject victims[130] = {0};
        TvWeaponTarget boxes[130] = {0};
        TvObjects group = {.definitions = &definition, .objects = victims, .object_count = 130};
        TvFlightCamera origin = {0};
        TvPlayerHealth shields = {.shields = 123};
        for (int j = 0; j < 130; ++j) victims[j].strength = 0x10000;
        boxes[1].invulnerable = 1;
        boxes[2].x = 6;
        CHECK(tv_weapon_bomb(&bomb, &shields, &group, NULL, NULL, boxes, NULL, &origin, 0) == 129);
        CHECK(shields.shields == 65535);
        CHECK(bomb.impact_count == 128 && victims[0].strength == 0 && victims[1].strength == 0x10000
              && victims[2].strength == 0x10000 && victims[129].strength == 0x10000);
        CHECK(tv_weapon_bomb(&bomb, &shields, &group, NULL, NULL, boxes, NULL, &origin, 129) == 130);
        CHECK(bomb.impact_count == 1 && victims[129].strength == 0);
    }
    {
        TvPlayerWeapon guided = {.sad_ammo = 1, .selected = TV_GUN_SAD};
        TvFlightCamera origin = {0};
        TvObject enemy = {.strength = 0x10000};
        TvObjects group = {.definitions = &definition, .objects = &enemy, .object_count = 1};
        TvWeaponTarget box = {.x = 1, .z = 3, .half_x = 0.1, .half_y = 0.1, .half_z = 0.1};
        CHECK(tv_weapon_fire(&guided, &origin, 0, 1, 1, 1.0 / 60));
        for (int j = 0; j < 180 && guided.shots[0].active; ++j)
            tv_weapon_step(&guided, &group, NULL, NULL, &box, NULL, 1.0 / 60);
        CHECK(enemy.strength == 0x8000);
    }
    {
        TvPlayerWeapon tunnel_weapon = {0};
        TvObject enemy = {.strength = 0x10000};
        TvObjects group = {.definitions = &definition, .objects = &enemy, .object_count = 1};
        TvWeaponTarget box = {.x = 0.1, .half_x = 0.05, .half_y = 0.1, .half_z = 0.1};
        tunnel_weapon.shots[0] = (TvPlayerShot){.x = 255.9, .vx = 1, .active = 1,
                                                .gun = TV_GUN_MAM};
        CHECK(tv_weapon_step(&tunnel_weapon, &group, NULL, NULL, &box, NULL, 0.3) == 0);
        CHECK(enemy.strength == 0x10000 && tunnel_weapon.shots[0].active);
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
    target.invulnerable = 1;
    weapon.shots[0] = (TvPlayerShot){.x = target.x, .y = target.y, .z = target.z, .active = 1};
    CHECK(tv_weapon_step(&weapon, &objects, &fighter, &tank, &target, NULL, 0.1) == 1);
    CHECK(object.strength == 4096 && !weapon.impacts[0].destroyed && fighter.enabled);
    target.invulnerable = 0;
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
    /* Regression: centered & rotated OBB hit detection for asymmetric models
       (e.g. hanging bosses) without ;NewHit spheres. */
    {
        TvModelVertex hanging_verts[] = {{-16, -32, -2}, {16, 0, 2}};
        TvModel hanging = {.scale = 1, .vertices = hanging_verts, .vertex_count = 2};
        TvObject boss = {.strength = 8192, .initial_strength = 8192};
        TvObjectDefinition boss_def = {.logic = 22};
        TvObjects group = {.definitions = &boss_def, .definition_count = 1,
                           .objects = &boss, .object_count = 1};
        TvWeaponTarget tgt = {.x = 0, .y = 5, .z = 2};
        tv_weapon_target_bounds(&tgt, &hanging, boss_def.logic);
        weapon = (TvPlayerWeapon){0};
        /* Shot above hanging model (y = 5.5) misses even though old uncentered
           half_y = 2.0 would have hit. */
        weapon.shots[0] = (TvPlayerShot){.x = 0, .y = 5.5, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.0) == 0);
        /* Shot outside thin Z thickness (z = 2.5) misses even though old cube
           radius was 2.0. */
        weapon.shots[0] = (TvPlayerShot){.x = -2, .y = 4.0, .z = 2.5, .vx = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.0) == 0);
        /* Shot through actual centered body hits. */
        weapon.shots[0] = (TvPlayerShot){.x = 0, .y = 4.0, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.0) == 1);
        CHECK(boss.strength == 4096);
        /* Rotate yaw by 90 deg so the thin axis is now X: shot at x = 0.5 misses,
           shot at x = 0 hits and marks destroyed. */
        tgt.yaw = 1.5707963267948966;
        weapon.shots[0] = (TvPlayerShot){.x = 0.5, .y = 4.0, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.0) == 0);
        weapon.shots[0] = (TvPlayerShot){.x = 0, .y = 4.0, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.0) == 1);
        CHECK(boss.strength == 0 && boss.destroyed == 1);
    }
    /* Regression: ;NewHit vertex-attached spheres and homing missile targeting
       toward the nearest valid weak-point sphere. */
    {
        TvModelVertex sphere_verts[] = {{-16, -16, 0}, {16, -16, 0}, {0, 0, 0}};
        TvModel boss_model = {.scale = 1, .vertices = sphere_verts, .vertex_count = 3};
        TvObject boss = {.strength = 65536, .initial_strength = 65536};
        TvObjectDefinition boss_def = {.logic = 31,
            .hit_parameters = {2, 0, 262144, 1, 262144}};
        TvObjects group = {.definitions = &boss_def, .definition_count = 1,
                           .objects = &boss, .object_count = 1};
        TvWeaponTarget tgt = {.x = 0, .y = 5, .z = 3};
        tv_weapon_target_bounds(&tgt, &boss_model, boss_def.logic);
        weapon = (TvPlayerWeapon){0};
        /* Shot through empty center between the two spheres misses. */
        weapon.shots[0] = (TvPlayerShot){.x = 0, .y = 4.0, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.5) == 0);
        /* Shot through right weak-point sphere (x = 1, y = 4, z = 3) hits. */
        weapon.shots[0] = (TvPlayerShot){.x = 1.0, .y = 4.0, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.5) == 1);
        CHECK(boss.strength == 65536 - 4096);
        /* Rotating yaw by 90 deg moves vertex 1 from (+1,-1,0) to (0,-1,-1). */
        tgt.yaw = 1.5707963267948966;
        weapon.shots[0] = (TvPlayerShot){.x = 1.0, .y = 4.0, .z = 0, .vz = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.5) == 0);
        weapon.shots[0] = (TvPlayerShot){.x = -2.0, .y = 4.0, .z = 2.0, .vx = 4, .active = 1};
        CHECK(tv_weapon_step(&weapon, &group, NULL, NULL, &tgt, terrain, 1.5) == 1);
        CHECK(boss.strength == 65536 - 8192);
        /* Homing SAD missile aims at nearest ;NewHit sphere rather than the empty
           centroid between symmetric spheres. */
        tgt.yaw = 0;
        TvPlayerWeapon homing = {.sad_ammo = 1, .selected = TV_GUN_SAD};
        TvFlightCamera shooter = {.x = 0.4, .y = 5.0, .z = 0};
        CHECK(tv_weapon_fire(&homing, &shooter, 0, 1, 1, 1.0 / 60));
        for (int j = 0; j < 240 && homing.shots[0].active; ++j)
            tv_weapon_step(&homing, &group, NULL, NULL, &tgt, terrain, 1.0 / 60);
        CHECK(!homing.shots[0].active && boss.strength == 65536 - 8192 - 0x8000);
    }
    /* Regression: MCORE ceiling hitzones (logic 34, hitzo1.bin) hang upside
       down at pitch = -pi from tv_cave_ceiling so player shots hit them cleanly
       before tv_cave_projectile_hit rejects shots above the cave ceiling. */
    {
        TvModelVertex hitzo_verts[] = {{-2, 0, -2}, {2, 3, 2}};
        TvModel hitzo_model = {.scale = 1, .vertices = hitzo_verts, .vertex_count = 2};
        TvObject node = {.strength = 65536, .initial_strength = 65536};
        TvObjectDefinition node_def = {.logic = 34};
        TvObjects group = {.definitions = &node_def, .definition_count = 1,
                           .objects = &node, .object_count = 1};
        double ceiling = tv_cave_ceiling(terrain, 0, 2);
        TvWeaponTarget tgt = {.x = 0, .y = ceiling, .z = 2, .pitch = -3.141592653589793};
        tv_weapon_target_bounds(&tgt, &hitzo_model, node_def.logic);
        weapon = (TvPlayerWeapon){0};
        /* Direct shot upward from inside cave hits hanging [ceiling - 0.1875, ceiling] mesh. */
        weapon.shots[0] = (TvPlayerShot){.x = 0, .y = ceiling - 1.0, .z = 2, .vy = 4, .active = 1};
        CHECK(tv_weapon_step_collide(&weapon, &group, NULL, NULL, &tgt, terrain, 0.5,
                                     tv_cave_projectile_hit, terrain) == 1);
        CHECK(node.strength == 65536 - 4096);
        /* Homing SAD missile aims below ceiling and hits the upside-down node. */
        TvPlayerWeapon homing = {.sad_ammo = 1, .selected = TV_GUN_SAD};
        TvFlightCamera shooter = {.x = 0, .y = ceiling - 1.5, .z = 0};
        CHECK(tv_weapon_fire(&homing, &shooter, 0, 1, 1, 1.0 / 60));
        for (int j = 0; j < 240 && homing.shots[0].active; ++j)
            tv_weapon_step_collide(&homing, &group, NULL, NULL, &tgt, terrain, 1.0 / 60,
                                   tv_cave_projectile_hit, terrain);
        CHECK(!homing.shots[0].active && node.strength == 65536 - 4096 - 0x8000);
    }
    free(terrain);
    return 0;
}
