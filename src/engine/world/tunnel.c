#include "tunnel.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_values(TextFile *file, int32_t *values, size_t count)
{
    char line[256], *current, *comma;
    size_t i;
    if (!tv_next_line(file, line, sizeof(line))) return 0;
    current = line;
    for (i = 0; i < count; ++i) {
        comma = strchr(current, ',');
        if ((i + 1 < count) != (comma != NULL)) return 0;
        if (comma) *comma = '\0';
        if (!tv_parse_int32(current, &values[i])) return 0;
        if (comma) current = comma + 1;
    }
    return 1;
}

static int open_data(const char *path, const char *level, size_t data_line,
                     TextFile *data)
{
    TvPod pod = {0};
    TextFile descriptor = {0};
    char name[33], line[256];
    size_t i;
    int ok = 0;
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot read tunnel archive: %s\n", path);
        goto done;
    }
    if (!tv_resource_name(name, "LEVELS\\", level)
        || !tv_read_text(path, &pod, name, &descriptor)) goto done;
    for (i = 0; i <= data_line; ++i) {
        if (!tv_next_line(&descriptor, line, sizeof(line))) {
            fprintf(stderr, "Invalid tunnel level descriptor at line %zu\n", i + 1);
            goto done;
        }
    }
    if (!tv_resource_name(name, "DATA\\", line) || !tv_read_text(path, &pod, name, data))
        goto done;
    ok = 1;
done:
    free(descriptor.data);
    tv_pod_free(&pod);
    return ok;
}

static int resource_line(TextFile *data, char out[33], const char *directory)
{
    char line[256], resource[33];
    if (!tv_next_line(data, line, sizeof(line))
        || !tv_resource_name(resource, directory, line)) return 0;
    strcpy(out, line);
    return 1;
}

int tv_tunnel_portals_load(const char *path, const char *level, TvTunnelPortals *portals)
{
    TextFile data = {0};
    int32_t count;
    size_t i = 0;
    int ok = 0;
    memset(portals, 0, sizeof(*portals));
    if (!open_data(path, level, 9, &data)) goto done;
    if (!read_values(&data, &count, 1) || count < 0 || count > 4096) goto invalid;
    portals->count = (size_t)count;
    if (count && !(portals->portals = calloc((size_t)count, sizeof(*portals->portals)))) {
        fprintf(stderr, "Cannot allocate tunnel portals\n");
        goto done;
    }
    for (i = 0; i < portals->count; ++i) {
        TvTunnelPortal *p = &portals->portals[i];
        if (!resource_line(&data, p->level, "LEVELS\\")
            || !read_values(&data, p->entrance, 3) || !read_values(&data, p->exit, 3)
            || !read_values(&data, &p->entrance_mode, 1)
            || !resource_line(&data, p->entrance_texture, "ART\\")
            || !resource_line(&data, p->entrance_mouth, "ART\\")
            || !read_values(&data, &p->exit_mode, 1)
            || !resource_line(&data, p->exit_texture, "ART\\")
            || !resource_line(&data, p->exit_mouth, "ART\\")
            || !read_values(&data, &p->cave_flag, 1)) goto invalid;
    }
    ok = 1;
    goto done;
invalid:
    fprintf(stderr, "Invalid tunnel portal data at record %zu\n", i);
done:
    free(data.data);
    if (!ok) tv_tunnel_portals_free(portals);
    return ok;
}

int tv_tunnel_load(const char *path, const char *level, TvTunnel *tunnel)
{
    TextFile data = {0};
    int32_t count, a[5], b[3];
    size_t i = 0, j;
    int ok = 0;
    memset(tunnel, 0, sizeof(*tunnel));
    if (!open_data(path, level, 2, &data)) goto done;
    if (!read_values(&data, &count, 1) || count < 0 || count > 512) goto invalid;
    tunnel->count = (size_t)count;
    if (count && !(tunnel->segments = calloc((size_t)count, sizeof(*tunnel->segments)))) {
        fprintf(stderr, "Cannot allocate tunnel segments\n");
        goto done;
    }
    for (i = 0; i < tunnel->count; ++i) {
        TvTunnelSegment *s = &tunnel->segments[i];
        if (!read_values(&data, a, 5) || a[4] < 3 || a[4] > 8) goto invalid;
        s->x0 = a[0]; s->y0 = a[1]; s->x1 = a[2]; s->y1 = a[3]; s->face_count = a[4];
        if (!read_values(&data, b, 3)) goto invalid;
        s->start_angle = b[0]; s->end_angle = b[1]; s->rotation = b[2];
        if (!read_values(&data, b, 2)) goto invalid;
        s->start_rx = b[0]; s->start_ry = b[1];
        if (!read_values(&data, b, 2)) goto invalid;
        s->exit_start_angle = b[0]; s->exit_end_angle = b[1];
        if (!read_values(&data, b, 2)) goto invalid;
        s->end_rx = b[0]; s->end_ry = b[1];
        if (!read_values(&data, &s->health, 1) || !read_values(&data, &s->light_face, 1)
            || !read_values(&data, &s->missing, 1) || s->missing < 0 || s->missing >= s->face_count
            || !read_values(&data, &s->obstacle, 1)
            || !read_values(&data, &s->obstacle_texture, 1)) goto invalid;
        for (j = 0; j < (size_t)s->face_count; ++j)
            if (!read_values(&data, &s->faces[j], 1)) goto invalid;
        if (!read_values(&data, &s->light_mode, 1)
            || !read_values(&data, &s->light_intensity, 1)
            || !read_values(&data, &s->ambient, 1)) goto invalid;
    }
    ok = 1;
    goto done;
invalid:
    fprintf(stderr, "Invalid tunnel geometry at segment %zu\n", i);
done:
    free(data.data);
    if (!ok) tv_tunnel_free(tunnel);
    return ok;
}

void tv_tunnel_portals_free(TvTunnelPortals *portals)
{
    free(portals->portals);
    memset(portals, 0, sizeof(*portals));
}

void tv_tunnel_free(TvTunnel *tunnel)
{
    free(tunnel->segments);
    memset(tunnel, 0, sizeof(*tunnel));
}

static void tunnel_ring_centroid(const TvTunnelSegment *s, int end, double *ox, double *oy)
{
    const double tau = 6.28318530717958647692;
    int count = s->face_count - s->missing;
    double cx = (end ? s->x1 : s->x0) / 4096.0;
    double cy = (end ? s->y1 : s->y0) / 4096.0;
    double a0 = end ? s->exit_start_angle : s->start_angle;
    double a1 = end ? s->exit_end_angle : s->end_angle;
    double rx = (end ? s->end_rx : s->start_rx) / 4096.0;
    double ry = (end ? s->end_ry : s->start_ry) / 4096.0;
    double sx = 0.0, sy = 0.0;
    for (int i = 0; i < s->face_count; ++i) {
        if (i >= count) {
            sx += cx;
            sy += cy;
        } else {
            double angle = (a0 + (double)i * (a1 - a0) / count) * tau / 65536.0;
            sx += cx + rx * cos(angle);
            sy += cy + ry * sin(angle);
        }
    }
    *ox = sx / s->face_count;
    *oy = sy / s->face_count;
}

/* Interpolated tunnel centerline matching GAME.EXE 0x34ee0 / 0x26f79:
   averages each ring's vertices so partial-arc tunnels stay centered inside
   the open cross-section rather than hugging an asymmetric wall. */
int tv_tunnel_center_at(const TvTunnel *tunnel, double z,
                        double *x, double *y, double *dx, double *dy)
{
    size_t index;
    double t, x0, y0, x1, y1;
    if (!tunnel || !tunnel->count || !tunnel->segments) return 0;
    index = (size_t)fmax(0.0, fmin((double)tunnel->count - 1.0, floor(z)));
    t = fmax(0.0, fmin(1.0, z - (double)index));
    tunnel_ring_centroid(&tunnel->segments[index], 0, &x0, &y0);
    tunnel_ring_centroid(&tunnel->segments[index], 1, &x1, &y1);
    if (x) *x = x0 + (x1 - x0) * t;
    if (y) *y = y0 + (y1 - y0) * t;
    if (dx) *dx = x0 - x1;
    if (dy) *dy = y0 - y1;
    return 1;
}
