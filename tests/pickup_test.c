#include "game_pickup.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    TvPickup items[] = {{.x = 1, .y = 2, .z = 3, .radius = 0.1, .type = 6, .active = 1},
                        {.x = 2, .y = 2, .z = 3, .radius = 0.1, .type = 2, .active = 1}};
    TvPickups pickups = {items, 2};
    TvFlightCamera player = {.x = 1, .y = 2, .z = 3};
    TvPlayerHealth health = {.shields = 60000};
    TvPlayerWeapon weapon = {0};
    TvAfterburner burner = {0};
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon, &burner) == 0 && items[0].active);
    health.shields = 59999;
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon, &burner) == 7);
    CHECK(health.shields == 65535 && !items[0].active);
    player.x = 2;
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon, &burner) == 3);
    CHECK(weapon.ion_ammo == 100 && weapon.selected == TV_GUN_PAC && !items[1].active);
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon, &burner) == 0);
    {
        TvPickup shield = {.x = 2, .y = 2, .z = 3, .radius = 0.1, .type = 6, .active = 1};
        TvPickups full = {&shield, 1};
        health.invulnerable = 1;
        CHECK(tv_pickups_collect(&full, &player, &health, &weapon, &burner) == 7);
        CHECK(health.shields == 65535 && !shield.active);
        health.invulnerable = 0;
    }
    {
        TvPickup core = {.x = 2, .y = 2, .z = 3, .radius = 0.1, .type = 11, .active = 1};
        TvPickups power = {&core, 1};
        health.shields = 65535;
        CHECK(tv_pickups_collect(&power, &player, &health, &weapon, &burner) == 0 && core.active);
        health.shields = 1;
        CHECK(tv_pickups_collect(&power, &player, &health, &weapon, &burner) == 12 && !core.active);
        CHECK(health.shields == 16385);
        core.active = 1; health.shields = 60000;
        CHECK(tv_pickups_collect(&power, &player, &health, &weapon, &burner) == 12);
        CHECK(health.shields == 65535);
        core.active = 1; health.invulnerable = 1;
        CHECK(tv_pickups_collect(&power, &player, &health, &weapon, &burner) == 12 && !core.active);
        CHECK(health.shields == 65535);
        health.invulnerable = 0;
    }
    {
        TvPickup item = {.x = 2, .y = 2, .z = 3, .radius = 0.1, .active = 1};
        TvPickups single = {&item, 1};
        TvPlayerWeapon arsenal = {0};
        const int types[] = {0, 0, 1, 3, 4, 5, 7, 8, 9};
        for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
            item.type = types[i]; item.active = 1;
            CHECK(tv_pickups_collect(&single, &player, &health, &arsenal, &burner) == types[i] + 1);
        }
        CHECK(arsenal.rtl_mode == 2 && arsenal.rtl_ammo == 99);
        CHECK(arsenal.pac_mode == 2 && arsenal.pac_ammo == 99);
        CHECK(arsenal.mam_ammo == 40 && arsenal.sad_ammo == 20 && arsenal.swt_ammo == 20);
        CHECK(health.invisibility_time == 30 * TV_GAME_SECOND
              && health.invincibility_time == 30 * TV_GAME_SECOND && arsenal.dam_ammo == 1);
        item.type = 9; item.active = 1;
        CHECK(tv_pickups_collect(&single, &player, &health, &arsenal, &burner) == 0 && item.active);
        item.type = 5; arsenal.swt_ammo = INT32_MAX - 10;
        CHECK(tv_pickups_collect(&single, &player, &health, &arsenal, &burner) == 6);
        CHECK(arsenal.swt_ammo == INT32_MAX);
        tv_weapon_select(&arsenal, TV_GUN_SWT);
        CHECK(tv_weapon_fire(&arsenal, &player, 0, 1, 1, 0.1));
        CHECK(arsenal.shots[0].gun == TV_GUN_SWT && arsenal.swt_ammo == INT32_MAX - 1);
        tv_weapon_clear_projectiles(&arsenal);
        tv_weapon_select(&arsenal, TV_GUN_DAM);
        CHECK(tv_weapon_fire(&arsenal, &player, 0, 1, 1, 0.1));
        CHECK(arsenal.bomb_pending && !arsenal.dam_ammo);
        item.type = 9; item.active = 1;
        CHECK(tv_pickups_collect(&single, &player, &health, &arsenal, &burner) == 10);
    }
    {
        TvPickup fuel = {.x = 0, .y = 2, .z = 3, .radius = 0.1, .type = 10, .active = 1};
        TvPickups dropped = {&fuel, 1};
        TvFlightCamera start = {.x = 255.8, .y = 2, .z = 3};
        TvFlightCamera end = {.x = 0.2, .y = 2, .z = 3};
        CHECK(tv_pickups_collect_path(&dropped, &start, &end, 1, &health, &weapon, &burner) == 11);
        CHECK(burner.fuel == 120 && !fuel.active);
    }
    {
        TvPickups dropped = {0};
        TvTerrain terrain = {0};
        TvObjectDefinition def = {.attributes = {0, 0, 100, 10}};
        double radii[TV_PICKUP_TYPES] = {[0] = 0.1, [10] = 0.2, [11] = 0.3};
        CHECK(tv_pickups_drop(&dropped, &def, 1, 0, 2, radii, 1, &terrain, 32767, 0));
        CHECK(dropped.count == 1 && dropped.items[0].type == 10);
        CHECK(fabs(dropped.items[0].y - 0.5) < 1e-10);
        def.attributes[2] = 20;
        CHECK(tv_pickups_drop(&dropped, &def, 1, 0, 2, radii, 1, &terrain, 32767, 0));
        CHECK(dropped.count == 1);
        def.attributes[2] = 100; def.attributes[3] = -1;
        CHECK(tv_pickups_drop(&dropped, &def, 1, 0, 2, radii, 1, &terrain, 0, 32767));
        CHECK(dropped.count == 2 && dropped.items[1].type == 11 && dropped.items[1].radius == 0.3);
        CHECK(tv_pickups_drop(&dropped, &def, 1, 0, 2, radii, 1, &terrain, 0, 0));
        CHECK(dropped.count == 3 && dropped.items[2].type == 0 && dropped.items[2].radius == 0.1);
        tv_pickups_free(&dropped);
    }
    {
        TvPickups dropped = {0};
        TvTerrain terrain = {0};
        TvObjectDefinition def = {.attributes = {0, 0, 100, 10}};
        TvFlightCamera start = {.x = 5.5, .z = 5.0}, end = {.x = 5.5, .z = 6.0};
        TvAfterburner fuel = {0};
        double radii[TV_PICKUP_TYPES] = {[10] = 0.162495};
        double ground;
        terrain.heights[6 * TV_MAP_SIZE + 5] = 1;
        terrain.heights[6 * TV_MAP_SIZE + 6] = 1;
        ground = tv_terrain_height(&terrain, 5.5, 5.5);
        CHECK(tv_pickups_drop(&dropped, &def, 5.5, ground, 5.5, radii, 1, &terrain, 0, 0));
        CHECK(fabs(dropped.items[0].y - ground
                   - (TV_FLIGHT_SURFACE_CLEARANCE + 0.162495 * 0.5)) < 1e-10);
        start.y = tv_terrain_height(&terrain, start.x, start.z) + 0.5;
        end.y = tv_terrain_height(&terrain, end.x, end.z) + 0.5;
        CHECK(tv_pickups_collect_path(&dropped, &start, &end, 1, &health, &weapon, &fuel) == 11);
        CHECK(fuel.fuel == 120 && !dropped.items[0].active);
        CHECK(tv_pickups_drop(&dropped, &def, 5.5, ground + 2, 5.5, radii, 1, &terrain, 0, 0));
        CHECK(dropped.items[0].y == ground + 2);
        tv_pickups_free(&dropped);
    }
    if (argc > 1 && !strcmp(argv[1], "--real-data")) {
        TvPickups real = {0}, surface = {0};
        CHECK(tv_pickups_load("TV/CDROM.POD", "ARTIC-T1.LVL", &real));
        CHECK(real.count == 2 && real.items[0].type == 6 && real.items[1].type == 2);
        CHECK(fabs(real.items[0].z - 31323274.0 / 1048576.0) < 1e-10);
        CHECK(tv_pickups_load("TV/CDROM.POD", "ARTIC.LVL", &surface));
        CHECK(surface.count == 0);
        tv_pickups_free(&real);
        tv_pickups_free(&surface);
    }
    return 0;
}
