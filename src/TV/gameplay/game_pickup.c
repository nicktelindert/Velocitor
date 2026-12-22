#include "game_pickup.h"

#include <math.h>
#include <stdio.h>

const TvGamePickupDefinition tv_game_pickups[TV_PICKUP_TYPES] = {
    {"POWERLAS.BIN", TV_ROUTE_RTL}, {"POWERPLA.BIN", TV_ROUTE_PAC},
    {"POWERANT.BIN", TV_ROUTE_ION}, {"POWERMIS.BIN", TV_ROUTE_MAM},
    {"POWERGMI.BIN", TV_ROUTE_SAD}, {"POWERSUP.BIN", TV_ROUTE_SWT},
    {"POWERSHE.BIN", TV_ROUTE_SHIELD_RESTORE}, {"POWERVIS.BIN", TV_ROUTE_INVISIBILITY},
    {"POWERINV.BIN", TV_ROUTE_INVINCIBILITY}, {"POWERFIR.BIN", TV_ROUTE_DAM},
    {"POWERZAP.BIN", TV_ROUTE_AFTERBURNER}, {"POWERCAN.BIN", TV_ROUTE_POWER_CORE}
};

typedef struct {
    TvPlayerHealth *health;
    TvPlayerWeapon *weapon;
    TvAfterburner *burner;
} PickupPlayer;

static int apply_pickup(void *context, int type)
{
    PickupPlayer *player = context;
    TvPlayerHealth *health = player->health;
    TvPlayerWeapon *weapon = player->weapon;
    TvAfterburner *burner = player->burner;
    if (type == 0 || type == 1) {
        int *ammo = type == 0 ? &weapon->rtl_ammo : &weapon->pac_ammo;
        int *mode = type == 0 ? &weapon->rtl_mode : &weapon->pac_mode;
        if (type == 0 && !*mode) {
            *mode = 1;
            *ammo = -1;
        } else {
            *mode = *mode < 2 ? 2 : 4;
            if (*ammo > INT32_MAX - 100) *ammo = INT32_MAX;
            else *ammo += type == 1 && *ammo == 0 ? 99 : 100;
        }
    } else if (type == 3 || type == 4 || type == 5) {
        int *ammo = type == 3 ? &weapon->mam_ammo
                  : type == 4 ? &weapon->sad_ammo : &weapon->swt_ammo;
        int amount = type == 3 ? 40 : 20;
        *ammo = *ammo > INT32_MAX - amount ? INT32_MAX : *ammo + amount;
    } else if (type == 7 || type == 8) {
        double *timer = type == 7 ? &health->invisibility_time : &health->invincibility_time;
        *timer = 30 * TV_GAME_SECOND;
    } else if (type == 9) {
        if (weapon->dam_ammo) return 0;
        weapon->dam_ammo = 1;
    } else if (type == 6) {
        if (health->shields >= 60000 && !health->invulnerable) return 0;
        health->shields = 65535;
    } else if (type == 2) {
        if (weapon->ion_ammo > INT32_MAX - 100) weapon->ion_ammo = INT32_MAX;
        else weapon->ion_ammo += 100;
    } else if (type == 10) {
        if (burner->fuel > INT32_MAX - 120) burner->fuel = INT32_MAX;
        else burner->fuel += 120;
    } else if (type == 11) {
        if (health->shields == 65535 && !health->invulnerable) return 0;
        health->shields = health->shields > 65535 - 16384 ? 65535 : health->shields + 16384;
    } else {
        fprintf(stderr, "Unsupported pickup type %d\n", type);
        return -1;
    }
    return 1;
}

int tv_pickups_load(const char *path, const char *level, TvPickups *pickups)
{
    return engine_pickups_load(path, level, TV_PICKUP_TYPES, pickups);
}

int tv_pickups_collect_path(TvPickups *pickups, const TvFlightCamera *previous,
                            const TvFlightCamera *player, int surface,
                            TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner)
{
    PickupPlayer context = {health, weapon, burner};
    return engine_pickups_collect_path(pickups, previous, player, surface, apply_pickup, &context);
}

int tv_pickups_collect(TvPickups *pickups, const TvFlightCamera *player,
                       TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner)
{
    return tv_pickups_collect_path(pickups, player, player, 0, health, weapon, burner);
}

int tv_pickups_drop(TvPickups *pickups, const TvObjectDefinition *def,
                    double x, double y, double z, const double radii[TV_PICKUP_TYPES], int surface,
                    const TvTerrain *terrain, unsigned roll, unsigned type_roll)
{
    int type = def->attributes[3];
    double radius;
    TvPickup pickup;
    if (def->attributes[2] <= 0 || roll % 32768 * 100 / 32767 > (unsigned)def->attributes[2])
        return 1;
    if (type == -1) type = (int)((type_roll % 32768) * TV_PICKUP_TYPES / 32768);
    if (type < 0 || type >= TV_PICKUP_TYPES) {
        fprintf(stderr, "Invalid pickup drop type %d\n", type);
        return 0;
    }
    radius = radii[type];
    if (surface) {
        double clearance = fmax(2 * radius, TV_FLIGHT_SURFACE_CLEARANCE + radius * 0.5);
        y = fmax(y, tv_terrain_height(terrain, x, z) + clearance);
    }
    pickup = (TvPickup){x, y, z, radius, type, 1};
    return engine_pickups_insert(pickups, &pickup);
}
