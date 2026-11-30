#include "pickup.h"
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
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon) == 0 && items[0].active);
    health.shields = 59999;
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon) == 7);
    CHECK(health.shields == 65535 && !items[0].active);
    player.x = 2;
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon) == 3);
    CHECK(weapon.ion_ammo == 100 && !weapon.selected_ion && !items[1].active);
    CHECK(tv_pickups_collect(&pickups, &player, &health, &weapon) == 0);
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
