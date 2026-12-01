#include "pickup.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int tv_pickups_load(const char *path, const char *level, TvPickups *pickups)
{
    TvPod pod = {0};
    TextFile descriptor = {0}, data = {0};
    char name[33], line[256];
    int32_t count;
    size_t i;
    int ok = 0;
    *pickups = (TvPickups){0};
    if (!tv_pod_read(path, &pod)
        || !tv_resource_name(name, "LEVELS\\", level)
        || !tv_read_text(path, &pod, name, &descriptor)) goto done;
    for (i = 0; i <= 7; ++i)
        if (!tv_next_line(&descriptor, line, sizeof(line))) goto invalid;
    if (!tv_resource_name(name, "DATA\\", line) || !tv_read_text(path, &pod, name, &data))
        goto done;
    if (!tv_next_line(&data, line, sizeof(line)) || !tv_parse_int32(line, &count)
        || count < 0 || count > 99) goto invalid;
    if (count) {
        pickups->items = calloc((size_t)count, sizeof(*pickups->items));
        if (!pickups->items) {
            fprintf(stderr, "Cannot allocate pickups\n");
            goto done;
        }
    }
    pickups->count = (size_t)count;
    for (i = 0; i < pickups->count; ++i) {
        char *cursor, *comma;
        int32_t values[4];
        size_t j;
        if (!tv_next_line(&data, line, sizeof(line))) goto invalid;
        cursor = line;
        for (j = 0; j < 4; ++j) {
            comma = strchr(cursor, ',');
            if ((j < 3) != (comma != NULL)) goto invalid;
            if (comma) *comma = '\0';
            if (!tv_parse_int32(cursor, &values[j])) goto invalid;
            if (comma) cursor = comma + 1;
        }
        if (values[3] != 2 && values[3] != 6 && values[3] != 10 && values[3] != 11) {
            fprintf(stderr, "Unsupported pickup type %d in %s\n", values[3], level);
            goto done;
        }
        pickups->items[i] = (TvPickup){values[0] / 1048576.0, values[1] / 1048576.0,
                                       values[2] / 1048576.0, 0, values[3], 1};
    }
    ok = 1;
    goto done;
invalid:
    fprintf(stderr, "Invalid pickup data for %s\n", level);
done:
    free(descriptor.data);
    free(data.data);
    tv_pod_free(&pod);
    if (!ok) tv_pickups_free(pickups);
    return ok;
}

void tv_pickups_free(TvPickups *pickups)
{
    free(pickups->items);
    *pickups = (TvPickups){0};
}

static double wrap_delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

int tv_pickups_collect_path(TvPickups *pickups, const TvFlightCamera *previous,
                            const TvFlightCamera *player, int surface,
                            TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner)
{
    size_t i;
    for (i = 0; i < pickups->count; ++i) {
        TvPickup *p = &pickups->items[i];
        double start[3] = {previous->x - p->x, previous->y - p->y, previous->z - p->z};
        double move[3] = {player->x - previous->x, player->y - previous->y, player->z - previous->z};
        double lo = 0, hi = 1;
        int axis;
        if (!p->active) continue;
        if (surface) {
            start[0] = wrap_delta(start[0]); start[2] = wrap_delta(start[2]);
            move[0] = wrap_delta(move[0]); move[2] = wrap_delta(move[2]);
        }
        for (axis = 0; axis < 3; ++axis) {
            double a, b;
            if (fabs(move[axis]) < 1e-12) {
                if (fabs(start[axis]) >= p->radius) break;
                continue;
            }
            a = (-p->radius - start[axis]) / move[axis];
            b = (p->radius - start[axis]) / move[axis];
            if (a > b) { double t = a; a = b; b = t; }
            lo = fmax(lo, a); hi = fmin(hi, b);
            if (lo >= hi) break;
        }
        if (axis != 3) continue;
        if (p->type == 6) {
            if (health->shields >= 60000 && !health->invulnerable) continue;
            health->shields = 65535;
        } else if (p->type == 2) {
            if (weapon->ion_ammo > INT32_MAX - 100) weapon->ion_ammo = INT32_MAX;
            else weapon->ion_ammo += 100;
        } else if (p->type == 10) {
            if (burner->fuel > INT32_MAX - 120) burner->fuel = INT32_MAX;
            else burner->fuel += 120;
        } else if (p->type == 11) {
            if (health->shields == 65535) continue;
            health->shields = health->shields > 65535 - 16384 ? 65535 : health->shields + 16384;
        } else {
            fprintf(stderr, "Unsupported pickup type %d\n", p->type);
            return -1;
        }

        p->active = 0;
        return p->type + 1;
    }
    return 0;
}

int tv_pickups_collect(TvPickups *pickups, const TvFlightCamera *player,
                       TvPlayerHealth *health, TvPlayerWeapon *weapon, TvAfterburner *burner)
{
    return tv_pickups_collect_path(pickups, player, player, 0, health, weapon, burner);
}

int tv_pickups_drop(TvPickups *pickups, const TvObjectDefinition *def,
                    double x, double y, double z, double radius, int surface,
                    const TvTerrain *terrain, unsigned roll)
{
    int type = def->attributes[3];
    TvPickup *grown;
    size_t i;
    if (def->attributes[2] <= 0 || roll % 32768 * 100 / 32767 > (unsigned)def->attributes[2])
        return 1;
    if (type != 2 && type != 6 && type != 10 && type != 11) {
        fprintf(stderr, "Pickup drop type %d is not yet supported\n", type);
        return 1;
    }
    if (surface) {
        double clearance = fmax(2 * radius, TV_FLIGHT_SURFACE_CLEARANCE + radius * 0.5);
        y = fmax(y, tv_terrain_height(terrain, x, z) + clearance);
    }
    for (i = 0; i < pickups->count && pickups->items[i].active; ++i) {}
    if (i == pickups->count) {
        if (pickups->count == 99) return 1;
        grown = realloc(pickups->items, (pickups->count + 1) * sizeof(*grown));
        if (!grown) {
            fprintf(stderr, "Cannot allocate dropped pickup\n");
            return 0;
        }
        pickups->items = grown;
        ++pickups->count;
    }
    pickups->items[i] = (TvPickup){x, y, z, radius, type, 1};
    return 1;
}
