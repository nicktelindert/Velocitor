#include "tunnel_flight.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.2831853071795864769

typedef struct { double x, y, z; } Vec;

static double wrap_delta(double x)
{
    return x - floor((x + 128.0) / 256.0) * 256.0;
}

static void frame(const TvTerrain *terrain, const int32_t position[3], int entering,
                  Vec *origin, Vec *right, Vec *up, Vec *forward)
{
    double x = tv_world_to_map(position[0]), z = tv_world_to_map(position[2]);
    double fx = x - floor(x), fz = z - floor(z);
    int ix = (int)floor(x), iz = (int)floor(z);
    double a = terrain->heights[(iz & 255) * 256 + (ix & 255)] / 32.0;
    double b = terrain->heights[(iz & 255) * 256 + ((ix + 1) & 255)] / 32.0;
    double c = terrain->heights[((iz + 1) & 255) * 256 + (ix & 255)] / 32.0;
    double d = terrain->heights[((iz + 1) & 255) * 256 + ((ix + 1) & 255)] / 32.0;
    double dx = fx + fz <= 1 ? b - a : d - c;
    double dz = fx + fz <= 1 ? c - a : d - b;
    double len = sqrt(dx * dx + dz * dz + 1), nx = -dx / len, ny = 1 / len, nz = -dz / len;
    double yaw = atan2(entering ? -nx : nx, entering ? -nz : nz);
    double pitch = asin(entering ? -ny : ny);
    *origin = (Vec){x, tv_terrain_height(terrain, x, z), z};
    *forward = (Vec){sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch)};
    *right = (Vec){cos(yaw), 0, -sin(yaw)};
    *up = (Vec){-sin(yaw) * sin(pitch), cos(pitch), -cos(yaw) * sin(pitch)};
}

static double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

static Vec subtract(Vec a, Vec b)
{
    return (Vec){a.x - b.x, a.y - b.y, a.z - b.z};
}

static Vec cross(Vec a, Vec b)
{
    return (Vec){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                 a.x * b.y - a.y * b.x};
}

static SDL_Texture *load_texture(const char *path, const TvPod *pod, SDL_Renderer *renderer,
                                 const char *name, const unsigned char palette[768], int masked)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    unsigned char *data = NULL;
    SDL_Surface *surface = NULL;
    SDL_Texture *texture = NULL;
    int side, x, y;
    if (!entry || (entry->size != 4096 && entry->size != 65536)) {
        fprintf(stderr, "Missing or invalid tunnel texture %s\n", name);
        return NULL;
    }
    data = malloc(entry->size);
    if (!data || !tv_pod_read_entry(path, entry, data, entry->size)) {
        fprintf(stderr, "Cannot read tunnel texture %s\n", name);
        goto done;
    }
    side = entry->size == 4096 ? 64 : 256;
    surface = SDL_CreateRGBSurfaceWithFormat(0, side, side, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) goto sdl_error;
    for (y = 0; y < side; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < side; ++x) {
            unsigned index = data[y * side + x];
            memcpy(row + 4 * x, palette + index * 3, 3);
            row[4 * x + 3] = masked && index == 0 ? 0 : 255;
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (!texture) goto sdl_error;
    if (SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest)
        || (masked && SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND))) {
        SDL_DestroyTexture(texture);
        texture = NULL;
        goto sdl_error;
    }
    goto done;
sdl_error:
    fprintf(stderr, "Cannot create tunnel texture %s: %s\n", name, SDL_GetError());
done:
    if (surface) SDL_FreeSurface(surface);
    free(data);
    return texture;
}

int tv_tunnel_flight_load(TvTunnelFlight *flight, const char *path, SDL_Renderer *renderer,
                          const TvTerrain *terrain)
{
    TvPod pod = {0};
    TextFile descriptor = {0}, list = {0};
    char name[33], line[256], palette_name[33] = {0}, list_name[33] = {0};
    unsigned char palette[768];
    const TvPodEntry *entry;
    int32_t count;
    size_t i;
    int ok = 0;
    memset(flight, 0, sizeof(*flight));
    if (!tv_tunnel_portals_load(path, "ARTIC.LVL", &flight->portals)) goto done;
    if (flight->portals.count != 1) {
        fprintf(stderr, "Expected one Arctic tunnel, found %zu\n", flight->portals.count);
        goto done;
    }
    if (!tv_tunnel_load(path, flight->portals.portals[0].level, &flight->tunnel)
        || !flight->tunnel.count) {
        fprintf(stderr, "Cannot load Arctic tunnel geometry\n");
        goto done;
    }
    if (!tv_pod_read(path, &pod)
        || !tv_resource_name(name, "LEVELS\\", flight->portals.portals[0].level)
        || !tv_read_text(path, &pod, name, &descriptor)) goto done;
    for (i = 0; i <= 5; ++i) {
        if (!tv_next_line(&descriptor, line, sizeof(line))) {
            fprintf(stderr, "Invalid tunnel level descriptor\n");
            goto done;
        }
        if (i == 4 && !tv_resource_name(palette_name, "ART\\", line)) goto done;
        if (i == 5 && !tv_resource_name(list_name, "DATA\\", line)) goto done;
    }
    entry = tv_pod_find(&pod, palette_name);
    if (!entry || entry->size != sizeof(palette)
        || !tv_pod_read_entry(path, entry, palette, sizeof(palette))
        || !tv_read_text(path, &pod, list_name, &list)
        || !tv_next_line(&list, line, sizeof(line)) || !tv_parse_int32(line, &count)
        || count <= 0 || count > TV_MAX_TEXTURES) {
        fprintf(stderr, "Invalid tunnel palette or texture list\n");
        goto done;
    }
    flight->texture_count = (size_t)count;
    for (i = 0; i < flight->texture_count; ++i) {
        if (!tv_next_line(&list, line, sizeof(line))
            || !tv_resource_name(name, "ART\\", line)
            || !(flight->textures[i] = load_texture(path, &pod, renderer, name, palette, 0))) goto done;
    }
    for (i = 0; i < flight->tunnel.count; ++i) {
        const TvTunnelSegment *s = &flight->tunnel.segments[i];
        int j;
        for (j = 0; j < s->face_count; ++j)
            if (s->faces[j] < 0 || (size_t)s->faces[j] >= flight->texture_count) {
                fprintf(stderr, "Invalid tunnel texture index in segment %zu\n", i);
                goto done;
            }
        if (s->obstacle && (s->obstacle_texture < 0
                            || (size_t)s->obstacle_texture >= flight->texture_count)) {
            fprintf(stderr, "Invalid obstacle texture index in segment %zu\n", i);
            goto done;
        }
    }
    if (!tv_resource_name(name, "ART\\", flight->portals.portals[0].entrance_mouth)
        || !(flight->mouth = load_texture(path, &pod, renderer, name, terrain->palette, 1))) goto done;
    if (!tv_resource_name(name, "ART\\", flight->portals.portals[0].exit_mouth)
        || !(flight->exit_mouth = load_texture(path, &pod, renderer, name, terrain->palette, 0))) goto done;
    ok = 1;
done:
    free(descriptor.data);
    free(list.data);
    tv_pod_free(&pod);
    if (!ok) tv_tunnel_flight_free(flight);
    return ok;
}

void tv_tunnel_flight_free(TvTunnelFlight *flight)
{
    size_t i;
    for (i = 0; i < flight->texture_count; ++i)
        if (flight->textures[i]) SDL_DestroyTexture(flight->textures[i]);
    if (flight->mouth) SDL_DestroyTexture(flight->mouth);
    if (flight->exit_mouth) SDL_DestroyTexture(flight->exit_mouth);
    tv_tunnel_free(&flight->tunnel);
    tv_tunnel_portals_free(&flight->portals);
    memset(flight, 0, sizeof(*flight));
}

static Vec relative_to_portal(const TvFlightCamera *camera, Vec origin)
{
    return (Vec){wrap_delta(camera->x - origin.x), camera->y - origin.y,
                 wrap_delta(camera->z - origin.z)};
}

double tv_tunnel_surface_clearance(const TvTunnelFlight *flight, const TvTerrain *terrain,
                                   const TvFlightCamera *camera)
{
    Vec origin, right, up, forward, p, direction;
    const TvTunnelSegment *s = &flight->tunnel.segments[0];
    frame(terrain, flight->portals.portals[0].entrance, 1, &origin, &right, &up, &forward);
    p = relative_to_portal(camera, origin);
    direction = (Vec){sin(camera->yaw) * cos(camera->pitch), sin(camera->pitch),
                      cos(camera->yaw) * cos(camera->pitch)};
    if (fabs(dot(p, right)) <= s->start_rx / 4096.0
        && fabs(dot(p, up)) <= s->start_ry / 4096.0 && dot(direction, forward) > 0)
        return -0.1;
    return TV_FLIGHT_SURFACE_CLEARANCE;
}

int tv_tunnel_try_enter(TvTunnelFlight *flight, const TvTerrain *terrain,
                        const TvFlightCamera *previous, TvFlightCamera *camera)
{
    Vec origin, right, up, forward, p, old, hit, direction;
    double before, after, t;
    const TvTunnelSegment *s = &flight->tunnel.segments[0];
    frame(terrain, flight->portals.portals[0].entrance, 1, &origin, &right, &up, &forward);
    p = relative_to_portal(camera, origin);
    old = relative_to_portal(previous, origin);
    direction = (Vec){sin(camera->yaw) * cos(camera->pitch), sin(camera->pitch),
                      cos(camera->yaw) * cos(camera->pitch)};
    before = dot(old, forward) + 0.01;
    after = dot(p, forward) + 0.01;
    if (before >= 0 || after < 0 || dot(direction, forward) <= 0) return 0;
    t = -before / (after - before);
    hit = (Vec){old.x + t * (p.x - old.x), old.y + t * (p.y - old.y),
                old.z + t * (p.z - old.z)};
    if (fabs(dot(hit, right)) > s->start_rx / 4096.0
        || fabs(dot(hit, up)) > s->start_ry / 4096.0) return 0;
    camera->x = s->x0 / 4096.0 + dot(hit, right);
    camera->y = s->y0 / 4096.0 + dot(hit, up);
    camera->z = 0.08;
    camera->yaw = camera->pitch = camera->roll = 0;
    flight->active = 1;
    tv_tunnel_constrain_position(flight, camera);
    return 1;
}

static void ring_vertex(const TvTunnelSegment *s, int end, int vertex, double *x, double *y)
{
    int count = s->face_count - s->missing;
    double angle = ((end ? s->exit_start_angle : s->start_angle)
                  + (double)vertex * ((end ? s->exit_end_angle : s->end_angle)
                    - (end ? s->exit_start_angle : s->start_angle)) / count) * TAU / 65536.0;
    double cx = (end ? s->x1 : s->x0) / 4096.0;
    double cy = (end ? s->y1 : s->y0) / 4096.0;
    if (vertex >= count) { *x = cx; *y = cy; return; }
    *x = cx + (end ? s->end_rx : s->start_rx) / 4096.0 * cos(angle);
    *y = cy + (end ? s->end_ry : s->start_ry) / 4096.0 * sin(angle);
}

static void constrain(const TvTunnel *tunnel, TvFlightCamera *camera)
{
    size_t index = (size_t)fmax(0, fmin((double)tunnel->count - 1, floor(camera->z)));
    const TvTunnelSegment *s = &tunnel->segments[index];
    double t = fmax(0, fmin(1, camera->z - index));
    double cx = (s->x0 * (1 - t) + s->x1 * t) / 4096.0;
    double cy = (s->y0 * (1 - t) + s->y1 * t) / 4096.0;
    int pass, i;
    for (pass = 0; pass < 3; ++pass) {
        for (i = 0; i < s->face_count; ++i) {
            double ax0, ay0, ax1, ay1, bx0, by0, bx1, by1, ax, ay, bx, by, nx, ny, length, dist;
            ring_vertex(s, 0, i, &ax0, &ay0); ring_vertex(s, 1, i, &ax1, &ay1);
            ring_vertex(s, 0, (i + 1) % s->face_count, &bx0, &by0);
            ring_vertex(s, 1, (i + 1) % s->face_count, &bx1, &by1);
            ax = ax0 * (1 - t) + ax1 * t; ay = ay0 * (1 - t) + ay1 * t;
            bx = bx0 * (1 - t) + bx1 * t; by = by0 * (1 - t) + by1 * t;
            nx = -(by - ay); ny = bx - ax; length = hypot(nx, ny);
            if (length < 1e-9) continue;
            nx /= length; ny /= length;
            if ((cx - ax) * nx + (cy - ay) * ny < 0) { nx = -nx; ny = -ny; }
            dist = (camera->x - ax) * nx + (camera->y - ay) * ny;
            if (dist < 0.03) {
                camera->x += (0.03 - dist) * nx;
                camera->y += (0.03 - dist) * ny;
            }
        }
    }
}

int tv_tunnel_contains(const TvTunnelFlight *flight, double x, double y, double z)
{
    TvFlightCamera p = {.x = x, .y = y, .z = z};
    if (z < 0 || z >= (double)flight->tunnel.count) return 0;
    constrain(&flight->tunnel, &p);
    return hypot(p.x - x, p.y - y) < 1e-8;
}

void tv_tunnel_constrain_position(const TvTunnelFlight *flight, TvFlightCamera *camera)
{
    if (camera->z >= 0 && camera->z < (double)flight->tunnel.count)
        constrain(&flight->tunnel, camera);
}

static double obstacle_wave(double time)
{
    double p = fmod(time / 4.0, 1.0);
    return p < 0.5 ? p * 2 : 2 - p * 2;
}

static void constrain_obstacle(const TvTunnelSegment *s, double time, TvFlightCamera *camera)
{
    double cx = s->x0 / 4096.0, cy = s->y0 / 4096.0;
    double rx = s->start_rx / 4096.0, ry = s->start_ry / 4096.0;
    double x = camera->x - cx, y = camera->y - cy, wave = obstacle_wave(time);
    switch (s->obstacle) {
    case 12: y = fmin(y, 0); break;
    case 13: y = fmax(y, 0); break;
    case 14: x = fmax(x, 0); break;
    case 15: x = fmin(x, 0); break;
    case 8: x = fmax(x, rx * (1 - 2 * wave)); break;
    case 9: x = fmin(x, rx * (2 * wave - 1)); break;
    case 10: y = fmax(y, ry * (1 - 2 * wave)); break;
    case 11: y = fmin(y, ry * (2 * wave - 1)); break;
    case 19: y = fmax(-ry * wave, fmin(ry * wave, y)); break;
    case 20: x = fmax(-rx * wave, fmin(rx * wave, x)); break;
    case 30: {
        double r = rx * wave * 0.5, d = hypot(x, y);
        if (d > r && d > 0) { x *= r / d; y *= r / d; }
        break;
    }
    default: break;
    }
    camera->x = cx + x;
    camera->y = cy + y;
}

int tv_tunnel_advance(TvTunnelFlight *flight, const TvTerrain *terrain, TvFlightCamera *camera,
                      TvFlightControls *controls, double dt, double turn, double pitch, double speed)
{
    const TvTunnelSegment *last = &flight->tunnel.segments[flight->tunnel.count - 1];
    Vec origin, right, up, forward, dir;
    double lx, ly, local_x, local_y, local_z;
    double previous_z = camera->z;
    flight->time += fmax(0, dt);
    tv_flight_controlled_advance_tunnel(camera, controls, dt, turn, pitch, speed);
    if (camera->z < flight->tunnel.count) {
        int first = (int)floor(previous_z), last_index = (int)floor(camera->z), k;
        if (first < 0) first = 0;
        for (k = first; k <= last_index; ++k)
            if (camera->z >= k && previous_z < k + 0.125)
                constrain_obstacle(&flight->tunnel.segments[k], flight->time, camera);
        constrain(&flight->tunnel, camera);
        return 0;
    }
    frame(terrain, flight->portals.portals[0].exit, 0, &origin, &right, &up, &forward);
    lx = camera->x - last->x1 / 4096.0;
    ly = camera->y - last->y1 / 4096.0;
    local_x = sin(camera->yaw) * cos(camera->pitch);
    local_y = sin(camera->pitch);
    local_z = cos(camera->yaw) * cos(camera->pitch);
    dir = (Vec){right.x * local_x + up.x * local_y + forward.x * local_z,
                right.y * local_x + up.y * local_y + forward.y * local_z,
                right.z * local_x + up.z * local_y + forward.z * local_z};
    camera->x = origin.x + right.x * lx + up.x * ly + forward.x * 0.45;
    camera->y = origin.y + right.y * lx + up.y * ly + forward.y * 0.45;
    camera->z = origin.z + right.z * lx + up.z * ly + forward.z * 0.45;
    camera->x -= floor(camera->x / 256.0) * 256.0;
    camera->z -= floor(camera->z / 256.0) * 256.0;
    camera->y = fmax(camera->y, tv_terrain_height(terrain, camera->x, camera->z) + TV_FLIGHT_SURFACE_CLEARANCE);
    camera->yaw = atan2(dir.x, dir.z);
    camera->pitch = atan2(dir.y, hypot(dir.x, dir.z));
    flight->active = 0;
    return 1;
}

static int obstacle_rect(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvFlightCamera *camera, const TvTunnelSegment *s, int k,
                         double x0, double y0, double x1, double y1, double angle)
{
    TvFlightVertex v[4];
    double x[4] = {x0, x1, x1, x0}, y[4] = {y0, y0, y1, y1};
    double c = cos(angle), sn = sin(angle);
    int i;
    if (x1 <= x0 || y1 <= y0) return 1;
    for (i = 0; i < 4; ++i)
        v[i] = (TvFlightVertex){s->x0 / 4096.0 + x[i] * c - y[i] * sn,
            s->y0 / 4096.0 + x[i] * sn + y[i] * c, k + 0.01,
            (x[i] + s->start_rx / 4096.0) / (2 * s->start_rx / 4096.0),
            (y[i] + s->start_ry / 4096.0) / (2 * s->start_ry / 4096.0)};
    return tv_flight_tunnel_polygon(renderer, flight->textures[s->obstacle_texture],
                                         camera, v, 4, (SDL_Color){255,255,255,255});
}

static int draw_obstacle(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvFlightCamera *camera, const TvTunnelSegment *s, int k)
{
    double rx = s->start_rx / 4096.0, ry = s->start_ry / 4096.0;
    double wave = obstacle_wave(flight->time), angle = 0;
#define RECT(a,b,c,d) do { if (!obstacle_rect(flight, renderer, camera, s, k, a,b,c,d,angle)) return 0; } while (0)
    switch (s->obstacle) {
    case 12: RECT(-rx, 0, rx, ry); break;
    case 13: RECT(-rx, -ry, rx, 0); break;
    case 14: RECT(-rx, -ry, 0, ry); break;
    case 15: RECT(0, -ry, rx, ry); break;
    case 8: RECT(-rx, -ry, rx * (1 - 2 * wave), ry); break;
    case 9: RECT(rx * (2 * wave - 1), -ry, rx, ry); break;
    case 10: RECT(-rx, -ry, rx, ry * (1 - 2 * wave)); break;
    case 11: RECT(-rx, ry * (2 * wave - 1), rx, ry); break;
    case 19: RECT(-rx, -ry, rx, -ry * wave); RECT(-rx, ry * wave, rx, ry); break;
    case 20: RECT(-rx, -ry, -rx * wave, ry); RECT(rx * wave, -ry, rx, ry); break;
    case 30: {
        double gap = rx * wave * 0.5;
        RECT(-rx, -ry, -gap, ry); RECT(gap, -ry, rx, ry);
        RECT(-gap, -ry, gap, -gap); RECT(-gap, gap, gap, ry);
        break;
    }
    case 16: case 17:
        angle = (s->start_angle + s->rotation * flight->time) * TAU / 65536.0;
        RECT(-rx, -ry, rx, 0);
        if (s->obstacle == 17) RECT(-rx, 0, 0, ry);
        break;
    default: break;
    }
#undef RECT
    return 1;
}

int tv_tunnel_draw(const TvTunnelFlight *flight, SDL_Renderer *renderer, const TvFlightCamera *camera)
{
    int first = (int)floor(camera->z) - 1, last = (int)floor(camera->z) + 5, k;
    if (first < 0) first = 0;
    if (last >= (int)flight->tunnel.count) last = (int)flight->tunnel.count - 1;
    if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || SDL_RenderClear(renderer)) goto error;
    if (last == (int)flight->tunnel.count - 1) {
        const TvTunnelSegment *s = &flight->tunnel.segments[last];
        TvFlightVertex end[8];
        int i;
        for (i = 0; i < s->face_count; ++i) {
            double x, y;
            ring_vertex(s, 1, i, &x, &y);
            end[i] = (TvFlightVertex){x, y, (double)flight->tunnel.count, 0, 0};
        }
        if (!tv_flight_polygon(renderer, NULL, camera, end, (size_t)s->face_count,
                               (SDL_Color){143, 169, 193, 255})) goto error;
    }
    for (k = last; k >= first; --k) {
        const TvTunnelSegment *s = &flight->tunnel.segments[k];
        int i;
        for (i = 0; i < s->face_count; ++i) {
            double ax, ay, bx, by, cx, cy, dx, dy;
            TvFlightVertex vertices[4];
            ring_vertex(s, 0, i, &ax, &ay);
            ring_vertex(s, 0, (i + 1) % s->face_count, &bx, &by);
            ring_vertex(s, 1, (i + 1) % s->face_count, &cx, &cy);
            ring_vertex(s, 1, i, &dx, &dy);
            vertices[0] = (TvFlightVertex){ax, ay, k, 0, 0};
            vertices[1] = (TvFlightVertex){bx, by, k, 1, 0};
            vertices[2] = (TvFlightVertex){cx, cy, k + 1, 1, 1};
            vertices[3] = (TvFlightVertex){dx, dy, k + 1, 0, 1};
            if (!tv_flight_tunnel_polygon(renderer, flight->textures[s->faces[i]], camera, vertices, 4,
                                   (SDL_Color){255, 255, 255, 255})) goto error;
        }
        if (!draw_obstacle(flight, renderer, camera, s, k)) goto error;
    }
    return 1;
error:
    fprintf(stderr, "Cannot draw tunnel: %s\n", SDL_GetError());
    return 0;
}

static int draw_through_opening(SDL_Renderer *renderer, SDL_Texture *texture,
                                const TvFlightCamera *camera, const TvFlightVertex *opening, size_t edges,
                                Vec center, const TvFlightVertex triangle[3])
{
    TvFlightVertex a[16], b[16], *input = a, *output = b;
    Vec eye = {camera->x, camera->y, camera->z};
    size_t count = 3, edge, i;
    memcpy(input, triangle, 3 * sizeof(*input));
    for (edge = 0; edge < edges && count; ++edge) {
        Vec p = {opening[edge].x, opening[edge].y, opening[edge].z};
        Vec q = {opening[(edge + 1) % edges].x, opening[(edge + 1) % edges].y,
                 opening[(edge + 1) % edges].z};
        Vec normal = cross(subtract(p, eye), subtract(q, eye));
        size_t n = 0;
        if (dot(normal, subtract(center, eye)) < 0)
            normal = (Vec){-normal.x, -normal.y, -normal.z};
        for (i = 0; i < count; ++i) {
            TvFlightVertex v = input[i], w = input[(i + 1) % count];
            double dv = dot(normal, subtract((Vec){v.x, v.y, v.z}, eye));
            double dw = dot(normal, subtract((Vec){w.x, w.y, w.z}, eye));
            if (dv >= 0) output[n++] = v;
            if ((dv < 0 && dw > 0) || (dv > 0 && dw < 0)) {
                double t = dv / (dv - dw);
                output[n++] = (TvFlightVertex){v.x + t * (w.x - v.x),
                    v.y + t * (w.y - v.y), v.z + t * (w.z - v.z),
                    v.u + t * (w.u - v.u), v.v + t * (w.v - v.v)};
            }
        }
        count = n;
        { TvFlightVertex *tmp = input; input = output; output = tmp; }
    }
    for (i = 1; i + 1 < count; ++i) {
        TvFlightVertex clipped[3] = {input[0], input[i], input[i + 1]};
        if (!tv_flight_perspective_polygon(renderer, texture, camera, clipped, 3,
                                           (SDL_Color){255, 255, 255, 255})) return 0;
    }
    return 1;
}

static int draw_mouth(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                      const TvTerrain *terrain, const TvFlightCamera *camera, int exit)
{
    Vec origin, right, up, forward;
    TvFlightVertex quad[4], opening[8];
    const TvTunnelSegment *s = exit ? &flight->tunnel.segments[flight->tunnel.count - 1]
                                    : &flight->tunnel.segments[0];
    double rx = (exit ? s->end_rx : s->start_rx) / 4096.0;
    double ry = (exit ? s->end_ry : s->start_ry) / 4096.0;
    int i;
    const double corners[4][2] = {{-1,-1},{1,-1},{1,1},{-1,1}};
    const TvTunnelPortal *portal = &flight->portals.portals[0];
    if (!(exit ? portal->exit_mode : portal->entrance_mode)) return 1;
    frame(terrain, exit ? portal->exit : portal->entrance, 1, &origin, &right, &up, &forward);
    origin.x = camera->x + wrap_delta(origin.x - camera->x);
    origin.z = camera->z + wrap_delta(origin.z - camera->z);
    if (hypot(origin.x - camera->x, origin.z - camera->z) > 5) return 1;
    for (i = 0; i < 4; ++i) {
        double x = corners[i][0] * rx, y = corners[i][1] * ry;
        quad[i] = (TvFlightVertex){origin.x + right.x * x + up.x * y - forward.x * 0.01,
            origin.y + right.y * x + up.y * y - forward.y * 0.01,
            origin.z + right.z * x + up.z * y - forward.z * 0.01,
            (float)((corners[i][0] + 1) / 2), (float)((corners[i][1] + 1) / 2)};
    }
    if (!exit) {
        Vec center = {origin.x - forward.x * 0.01, origin.y - forward.y * 0.01,
                      origin.z - forward.z * 0.01};
        int k, last = (int)flight->tunnel.count < 5 ? (int)flight->tunnel.count : 5;
        if (!tv_flight_polygon(renderer, NULL, camera, quad, 4, (SDL_Color){0, 0, 0, 255}))
            return 0;
        if (dot(subtract((Vec){camera->x, camera->y, camera->z}, center), forward) < 0) {
            for (k = last - 1; k >= 0; --k) {
                const TvTunnelSegment *part = &flight->tunnel.segments[k];
                int face;
                for (face = 0; face < part->face_count; ++face) {
                    TvFlightVertex v[4], first[3], second[3];
                    int corner;
                    for (corner = 0; corner < 4; ++corner) {
                        int end = corner >= 2;
                        int vertex = (face + (corner == 1 || corner == 2)) % part->face_count;
                        double x, y, depth = k + end;
                        ring_vertex(part, end, vertex, &x, &y);
                        x -= s->x0 / 4096.0;
                        y -= s->y0 / 4096.0;
                        v[corner] = (TvFlightVertex){
                            origin.x + right.x * x + up.x * y + forward.x * depth,
                            origin.y + right.y * x + up.y * y + forward.y * depth,
                            origin.z + right.z * x + up.z * y + forward.z * depth,
                            (corner == 1 || corner == 2) ? 1.0f : 0.0f,
                            end ? 1.0f : 0.0f};
                    }
                    first[0] = v[0]; first[1] = v[1]; first[2] = v[2];
                    second[0] = v[0]; second[1] = v[2]; second[2] = v[3];
                    if (!draw_through_opening(renderer, flight->textures[part->faces[face]],
                                              camera, quad, 4, center, first)
                        || !draw_through_opening(renderer, flight->textures[part->faces[face]],
                                                 camera, quad, 4, center, second)) return 0;
                }
            }
        }
        return tv_flight_perspective_polygon(renderer, flight->mouth, camera, quad, 4,
                                             (SDL_Color){255, 255, 255, 255});
    }
    if (!tv_flight_perspective_polygon(renderer, flight->exit_mouth,
                                        camera, quad, 4, (SDL_Color){255, 255, 255, 255})) return 0;
    for (i = 0; i < 8; ++i) {
        double angle = i * TAU / 8;
        double x = cos(angle) * rx * 0.6, y = sin(angle) * ry * 0.6;
        opening[i] = (TvFlightVertex){origin.x + right.x * x + up.x * y - forward.x * 0.02,
            origin.y + right.y * x + up.y * y - forward.y * 0.02,
            origin.z + right.z * x + up.z * y - forward.z * 0.02, 0, 0};
    }
    if (!tv_flight_polygon(renderer, NULL, camera, opening, 8, (SDL_Color){0, 0, 0, 255})) return 0;
    if (dot(subtract((Vec){camera->x, camera->y, camera->z}, origin), forward) >= -0.02)
        return 1;
    {
        int k, last = (int)flight->tunnel.count < 5 ? (int)flight->tunnel.count : 5;
        double bx = s->x1 / 4096.0, by = s->y1 / 4096.0;
        Vec center = {origin.x - forward.x * 0.02, origin.y - forward.y * 0.02,
                      origin.z - forward.z * 0.02};
        for (k = last - 1; k >= 0; --k) {
            const TvTunnelSegment *part = &flight->tunnel.segments[flight->tunnel.count - 1 - (size_t)k];
            int face;
            for (face = 0; face < part->face_count; ++face) {
                TvFlightVertex vertices[4], first[3], second[3];
                int corner;
                for (corner = 0; corner < 4; ++corner) {
                    int end = corner < 2;
                    int vertex = (face + (corner == 1 || corner == 2)) % part->face_count;
                    double x, y, depth = k + (corner >= 2 ? 1 : 0);
                    ring_vertex(part, end, vertex, &x, &y);
                    x = (x - bx) * 0.6;
                    y = (y - by) * 0.6;
                    vertices[corner] = (TvFlightVertex){
                        origin.x + right.x * x + up.x * y + forward.x * (depth + 0.02),
                        origin.y + right.y * x + up.y * y + forward.y * (depth + 0.02),
                        origin.z + right.z * x + up.z * y + forward.z * (depth + 0.02),
                        (corner == 1 || corner == 2) ? 1.0f : 0.0f,
                        corner >= 2 ? 1.0f : 0.0f};
                }
                first[0] = vertices[0]; first[1] = vertices[1]; first[2] = vertices[2];
                second[0] = vertices[0]; second[1] = vertices[2]; second[2] = vertices[3];
                if (!draw_through_opening(renderer, flight->textures[part->faces[face]],
                                          camera, opening, 8, center, first)
                    || !draw_through_opening(renderer, flight->textures[part->faces[face]],
                                             camera, opening, 8, center, second)) return 0;
            }
        }
    }
    return 1;
}

int tv_tunnel_draw_mouth(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvTerrain *terrain, const TvFlightCamera *camera)
{
    return draw_mouth(flight, renderer, terrain, camera, 0)
        && draw_mouth(flight, renderer, terrain, camera, 1);
}
