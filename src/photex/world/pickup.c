#include "pickup.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int photex_pickups_load(const char *path, const char *level, size_t type_count, TvPickups *pickups)
{
    TvPod pod = {0};
    TextFile descriptor = {0}, data = {0};
    char name[33], line[256];
    int32_t count;
    size_t i;
    int ok = 0;
    *pickups = (TvPickups){0};
    if (!type_count || type_count > INT32_MAX) {
        fprintf(stderr, "Invalid pickup type count: %zu\n", type_count);
        return 0;
    }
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
        if (values[3] < 0 || (size_t)values[3] >= type_count) {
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

int photex_pickups_collect_path(TvPickups *pickups, const TvFlightCamera *previous,
                                const TvFlightCamera *player, int surface,
                                TvPickupApply apply, void *context)
{
    size_t i;
    if (!apply) {
        fprintf(stderr, "Missing pickup effect handler\n");
        return -1;
    }
    for (i = 0; i < pickups->count; ++i) {
        TvPickup *p = &pickups->items[i];
        double start[3] = {previous->x - p->x, previous->y - p->y, previous->z - p->z};
        double move[3] = {player->x - previous->x, player->y - previous->y, player->z - previous->z};
        double lo = 0, hi = 1;
        int axis, accepted;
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
        if (p->type < 0 || p->type == INT32_MAX) {
            fprintf(stderr, "Invalid pickup type %d\n", p->type);
            return -1;
        }
        accepted = apply(context, p->type);
        if (accepted < 0) {
            fprintf(stderr, "Pickup effect failed for type %d\n", p->type);
            return -1;
        }
        if (!accepted) continue;
        p->active = 0;
        return p->type + 1;
    }
    return 0;
}

int photex_pickups_insert(TvPickups *pickups, const TvPickup *pickup)
{
    TvPickup *grown;
    size_t i;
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
    pickups->items[i] = *pickup;
    return 1;
}
