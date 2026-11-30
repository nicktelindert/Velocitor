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
        if (values[3] != 2 && values[3] != 6) {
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

int tv_pickups_collect(TvPickups *pickups, const TvFlightCamera *player,
                       TvPlayerHealth *health, TvPlayerWeapon *weapon)
{
    size_t i;
    for (i = 0; i < pickups->count; ++i) {
        TvPickup *p = &pickups->items[i];
        if (!p->active || fabs(player->x - p->x) >= p->radius
            || fabs(player->y - p->y) >= p->radius
            || fabs(player->z - p->z) >= p->radius) continue;
        if (p->type == 6) {
            if (health->shields >= 60000) continue;
            health->shields = 65535;
        } else if (p->type == 2) {
            if (weapon->ion_ammo > INT32_MAX - 100) weapon->ion_ammo = INT32_MAX;
            else weapon->ion_ammo += 100;
        } else {
            fprintf(stderr, "Unsupported pickup type %d\n", p->type);
            return -1;
        }
        p->active = 0;
        return p->type + 1;
    }
    return 0;
}
