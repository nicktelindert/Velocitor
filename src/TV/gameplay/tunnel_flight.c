#include "tunnel_flight.h"
#include "transition.h"
#include "text_resource.h"
#include "texture.h"
#include "gpu_scene.h"
#include "model_render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.2831853071795864769

typedef TvTransitionVector Vec;

static double wrap_delta(double x)
{
    return x - floor((x + 128.0) / 256.0) * 256.0;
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
    SDL_Texture *texture = NULL;
    int side;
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
    texture = tv_model_build_pbr_texture(renderer, name, data, side, palette, masked);
    if (!texture)
        texture = tv_texture_indexed(renderer, data, side, side, palette, masked, 1);
    if (!texture) goto sdl_error;
    goto done;
sdl_error:
    fprintf(stderr, "Cannot create tunnel texture %s: %s\n", name, SDL_GetError());
done:
    free(data);
    return texture;
}

static int load_obstacle_models(TvTunnelFlight *flight, const char *path, SDL_Renderer *renderer)
{
    TvPod pod = {0};
    /* Either path separator style, so a Windows archive path also resolves. */
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
    size_t prefix = slash ? (size_t)(slash - path + 1) : 0, i, j;
    char *startup = malloc(prefix + sizeof("STARTUP.POD"));
    int ok = 0;
    if (!startup) {
        fprintf(stderr, "Cannot allocate tunnel model archive path\n");
        return 0;
    }
    memcpy(startup, path, prefix);
    memcpy(startup + prefix, "STARTUP.POD", sizeof("STARTUP.POD"));
    if (!tv_pod_read(startup, &pod)) {
        fprintf(stderr, "Cannot open tunnel model archive: %s\n", startup);
        goto done;
    }
    if (!tv_model_load(startup, &pod, "JAW1.BIN", &flight->jaw[0])
        || !tv_model_load(startup, &pod, "JAW2.BIN", &flight->jaw[1])
        || !tv_model_load(startup, &pod, "FANBODY.BIN", &flight->fan[0])
        || !tv_model_load(startup, &pod, "BLADE.BIN", &flight->fan[1])
        || !tv_model_load(startup, &pod, "BEAM.BIN", &flight->beam)) goto done;
    {
        if (!tv_model_load(startup, &pod, "IRIS1.BIN", &flight->iris[0])
            || !tv_model_load(startup, &pod, "IRIS4.BIN", &flight->iris[1])) goto done;
        if (flight->iris[0].vertex_count != flight->iris[1].vertex_count
            || flight->iris[0].face_count != flight->iris[1].face_count) goto incompatible;
        for (i = 0; i < flight->iris[0].face_count; ++i) {
            const TvModelFace *a = &flight->iris[0].faces[i], *b = &flight->iris[1].faces[i];
            if (a->corner_count != b->corner_count) goto incompatible;
            for (j = 0; j < a->corner_count; ++j)
                if (a->corners[j].vertex != b->corners[j].vertex) goto incompatible;
        }
    }
    {
        static const char *frames[] = {"ART\\ELECTRI3.RAW", "ART\\ELECTRI2.RAW",
                                       "ART\\ELECTRI1.RAW", "ART\\ELECTRI0.RAW"};
        for (i = 0; i < 4; ++i)
            if (!(flight->electric[i] = load_texture(startup, &pod, renderer, frames[i], flight->palette, 1)))
                goto done;
    }
    ok = 1;
    goto done;
incompatible:
    fprintf(stderr, "Incompatible tunnel iris morph models\n");
done:
    tv_pod_free(&pod);
    free(startup);
    return ok;
}

int tv_tunnel_flight_load(TvTunnelFlight *flight, const char *path, SDL_Renderer *renderer,
                          const TvTerrain *terrain)
{
    return tv_tunnel_flight_load_level(flight, path, "ARTIC.LVL", 0, renderer, terrain);
}

static int resolve_tunnel_texture(const char *path, const TvPod *pod, SDL_Renderer *renderer,
                                  const char *name, const unsigned char *palette, int masked,
                                  TvWarmup *job, SDL_Texture **out)
{
    if (!job) {
        *out = load_texture(path, pod, renderer, name, palette, masked);
        return *out != NULL;
    }
    if (!tv_warm_next(job)) return 0;
    return tv_warm_model_resource(job, pod, name, palette, masked);
}

static int resolve_tunnel_materials(TvTunnelFlight *flight, const char *path, const TvTunnelPortal *portal,
                                     SDL_Renderer *renderer, const TvTerrain *terrain, TvWarmup *job)
{
    TvPod pod = {0};
    TextFile descriptor = {0}, list = {0};
    char name[33], line[256], palette_name[33] = {0}, list_name[33] = {0};
    unsigned char palette[768];
    const TvPodEntry *entry;
    int32_t count;
    size_t i;
    int ok = 0;
    if (!tv_pod_read(path, &pod)
        || !tv_resource_name(name, "LEVELS\\", portal->level)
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
    memcpy(flight->palette, palette, sizeof(palette));
    for (i = 0; i < flight->texture_count; ++i) {
        if (!tv_next_line(&list, line, sizeof(line))
            || !tv_resource_name(name, "ART\\", line)
            || !resolve_tunnel_texture(path, &pod, renderer, name, palette, 0, job,
                                       &flight->textures[i])) goto done;
        /* 1 = regular wall texture on light_face (keep full 0..1 UVs matching adjacent walls);
           2 = light-fixture atlas (*LIT*, *LTE*, *LIGHT*): pin to top-left fixture quadrant
               and let modern tunnel shading handle the ON/OFF glow so fixtures never vanish
               or shift when blinking. (0 = legacy test-harness default.) */
        flight->texture_steady_light[i] =
            (SDL_strcasestr(name, "LIT") != NULL
             || SDL_strcasestr(name, "LTE") != NULL
             || SDL_strcasestr(name, "LIGHT") != NULL) ? 2 : 1;
    }
    if (!tv_resource_name(name, "ART\\", portal->entrance_mouth)
        || !resolve_tunnel_texture(path, &pod, renderer, name, terrain->palette, 1, job, &flight->mouth)) goto done;
    if (!tv_resource_name(name, "ART\\", portal->exit_mouth)
        || !resolve_tunnel_texture(path, &pod, renderer, name, terrain->palette, 0, job, &flight->exit_mouth)) goto done;
    ok = 1;
done:
    free(descriptor.data);
    free(list.data);
    tv_pod_free(&pod);
    return ok;
}

void tv_warm_tunnels(const TvTerrain *terrain, const char *level, TvWarmup *job)
{
    TvTunnelPortals portals = {0};
    if (!tv_tunnel_portals_load(job->path, level, &portals)) return;
    for (size_t i = 0; i < portals.count && tv_warm_next(job); ++i) {
        TvTunnelFlight materials = {0};
        TvObjects objects = {0};
        resolve_tunnel_materials(&materials, job->path, &portals.portals[i], NULL, terrain, job);
        if (tv_warm_next(job) && tv_objects_load(job->path, portals.portals[i].level, &objects))
            tv_warm_models(terrain, &objects, job);
        tv_objects_free(&objects);
    }
    tv_tunnel_portals_free(&portals);
}

int tv_tunnel_flight_load_level(TvTunnelFlight *flight, const char *path, const char *level,
                                size_t portal, SDL_Renderer *renderer, const TvTerrain *terrain)
{
    size_t i;
    int ok = 0;
    memset(flight, 0, sizeof(*flight));
    if (!tv_tunnel_portals_load(path, level, &flight->portals)) goto done;
    if (!flight->portals.count && !portal) { ok = 1; goto done; }
    if (portal >= flight->portals.count) {
        fprintf(stderr, "Invalid tunnel index %zu for %s\n", portal, level);
        goto done;
    }
    flight->portal_index = portal;
    if (!tv_tunnel_load(path, flight->portals.portals[portal].level, &flight->tunnel)
        || !flight->tunnel.count) {
        fprintf(stderr, "Cannot load tunnel geometry for %s\n", level);
        goto done;
    }
    if (!resolve_tunnel_materials(flight, path, &flight->portals.portals[portal],
                                  renderer, terrain, NULL)) goto done;
    for (i = 0; i < flight->tunnel.count; ++i) {
        const TvTunnelSegment *s = &flight->tunnel.segments[i];
        int j;
        if (s->obstacle < 0 || s->obstacle > 30 || s->start_rx <= 0 || s->start_ry <= 0) {
            fprintf(stderr, "Unsupported obstacle or invalid radii in segment %zu\n", i);
            goto done;
        }
        flight->phase[i] = (rand() % 65536) / 65536.0;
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
    if (!load_obstacle_models(flight, path, renderer)) goto done;
    ok = 1;
done:
    if (!ok) tv_tunnel_flight_free(flight);
    return ok;
}

void tv_tunnel_flight_free(TvTunnelFlight *flight)
{
    size_t i;
    for (i = 0; i < flight->texture_count; ++i) {
        if (flight->textures[i]) tv_texture_destroy(flight->textures[i]);
    }
    for (i = 0; i < 4; ++i)
        if (flight->electric[i]) tv_texture_destroy(flight->electric[i]);
    if (flight->mouth) tv_texture_destroy(flight->mouth);
    if (flight->exit_mouth) tv_texture_destroy(flight->exit_mouth);
    for (i = 0; i < 2; ++i) {
        tv_model_free(&flight->jaw[i]);
        tv_model_free(&flight->iris[i]);
        tv_model_free(&flight->fan[i]);
    }
    tv_model_free(&flight->beam);
    tv_tunnel_free(&flight->tunnel);
    tv_tunnel_portals_free(&flight->portals);
    memset(flight, 0, sizeof(*flight));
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

static int inside_section(const Vec *planes, int count, double x, double y)
{
    for (int i = 0; i < count; ++i)
        if (planes[i].x * x + planes[i].y * y < planes[i].z - 1e-10) return 0;
    return 1;
}

static int constrain(const TvTunnel *tunnel, TvFlightCamera *camera)
{
    size_t index = (size_t)fmax(0, fmin((double)tunnel->count - 1, floor(camera->z)));
    const TvTunnelSegment *s = &tunnel->segments[index];
    double t = fmax(0, fmin(1, camera->z - index));
    Vec vertices[8], planes[8];
    double area = 0, best = INFINITY, x = camera->x, y = camera->y;
    int count = 0;
    for (int i = 0; i < s->face_count; ++i) {
        double ax, ay, bx, by;
        ring_vertex(s, 0, i, &ax, &ay); ring_vertex(s, 1, i, &bx, &by);
        vertices[i] = (Vec){ax * (1 - t) + bx * t, ay * (1 - t) + by * t, 0};
    }
    for (int i = 0; i < s->face_count; ++i) {
        Vec a = vertices[i], b = vertices[(i + 1) % s->face_count];
        area += a.x * b.y - a.y * b.x;
    }
    for (int i = 0; i < s->face_count; ++i) {
        Vec a = vertices[i], b = vertices[(i + 1) % s->face_count];
        double nx = a.y - b.y, ny = b.x - a.x, length = hypot(nx, ny);
        if (length < 1e-9) continue;
        double sign = area < 0 ? -1 : 1;
        nx *= sign / length; ny *= sign / length;
        planes[count++] = (Vec){nx, ny, nx * a.x + ny * a.y + .03};
    }
    if (count >= 3 && inside_section(planes, count, x, y)) return 1;
    /* The closest point of the inset section is on an edge or at a vertex. */
    for (int i = 0; i < count; ++i) {
        double distance = planes[i].z - planes[i].x * x - planes[i].y * y;
        for (int j = i; j < count; ++j) {
            double px = x + distance * planes[i].x, py = y + distance * planes[i].y;
            if (j != i) {
                double det = planes[i].x * planes[j].y - planes[j].x * planes[i].y;
                if (fabs(det) < 1e-12) continue;
                px = (planes[i].z * planes[j].y - planes[j].z * planes[i].y) / det;
                py = (planes[i].x * planes[j].z - planes[j].x * planes[i].z) / det;
            }
            double d = (px - x) * (px - x) + (py - y) * (py - y);
            if (d >= best || !inside_section(planes, count, px, py)) continue;
            best = d;
            camera->x = px; camera->y = py;
        }
    }
    if (count < 3 || !isfinite(best)) {
        fprintf(stderr, "Tunnel section %zu has no ship-sized interior at %.6f\n", index, t);
        return 0;
    }
    return 1;
}

int tv_tunnel_contains(const TvTunnelFlight *flight, double x, double y, double z)
{
    TvFlightCamera p = {.x = x, .y = y, .z = z};
    if (z < 0 || z >= (double)flight->tunnel.count) return 0;
    if (!constrain(&flight->tunnel, &p)) return 0;
    return hypot(p.x - x, p.y - y) < 1e-8;
}

void tv_tunnel_constrain_position(const TvTunnelFlight *flight, TvFlightCamera *camera)
{
    if (camera->z >= 0 && camera->z < (double)flight->tunnel.count)
        constrain(&flight->tunnel, camera);
}

void tv_tunnel_constrain_camera(const TvTunnelFlight *flight, TvFlightCamera *camera)
{
    if (!flight->tunnel.count) return;
    camera->z = fmax(.001, fmin(flight->tunnel.count - .001, camera->z));
    if (camera->near_clip <= 0 || camera->near_clip > .01) camera->near_clip = .01;
    constrain(&flight->tunnel, camera);
}

static double obstacle_phase_at(const TvTunnelFlight *flight, size_t segment, double period, double seconds)
{
    return flight->phase[segment] + (flight->time + seconds) / (TV_TUNNEL_GAME_SECOND * period);
}

static double obstacle_phase(const TvTunnelFlight *flight, size_t segment, double period)
{
    return obstacle_phase_at(flight, segment, period, 0);
}

static double obstacle_wave_at(const TvTunnelFlight *flight, size_t segment, double seconds)
{
    double p = obstacle_phase_at(flight, segment, 4, seconds);
    p -= floor(p);
    return p < 0.5 ? p * 2 : 2 - p * 2;
}

static double obstacle_wave(const TvTunnelFlight *flight, size_t segment)
{
    return obstacle_wave_at(flight, segment, 0);
}

static double obstacle_model_scale(const TvModel *model, const TvTunnelSegment *s)
{
    double extent = 0;
    int x_axis = s->obstacle == 30 || (s->obstacle >= 21 && s->obstacle <= 24);
    double radius = (s->obstacle == 19 || s->obstacle == 18 || s->obstacle == 23
                     || s->obstacle == 24 ? s->start_ry : s->start_rx) / 4096.0;
    size_t i;
    for (i = 0; i < model->vertex_count; ++i)
        extent = fmax(extent, fabs((double)(x_axis ? model->vertices[i].x : model->vertices[i].y)));
    if (s->obstacle == 18) radius /= 1.125;
    return radius / extent;
}

static Vec obstacle_model_vertex(const TvModel *model, const TvModel *morph, size_t index,
                                 const TvTunnelSegment *s, int part, double wave, double scale)
{
    const TvModelVertex *v = &model->vertices[index];
    double rx = s->start_rx / 4096.0, ry = s->start_ry / 4096.0;
    double x = v->x, y = v->y, z = v->z;
    if (morph) {
        x += (morph->vertices[index].x - x) * wave;
        y += (morph->vertices[index].y - y) * wave;
        z += (morph->vertices[index].z - z) * wave;
    }
    x *= scale; y *= scale; z *= scale;
    if (s->obstacle == 19) {
        double tmp = x;
        x = -y;
        y = tmp + (part ? -1 : 1) * ry * wave;
    } else if (s->obstacle == 20) {
        x += (part ? -1 : 1) * rx * wave;
    }
    return (Vec){x, y, z};
}

static void tunnel_impact(TvTunnelFlight *flight, const TvFlightCamera *p, double size, int destroyed)
{
    if (flight->impact_count == TV_TUNNEL_EVENT_LIMIT) {
        fprintf(stderr, "Tunnel impact event limit reached\n");
        return;
    }
    flight->impacts[flight->impact_count++] = (TvWeaponImpact){.x = p->x, .y = p->y, .z = p->z,
        .size = size, .destroyed = destroyed, .type = destroyed ? TV_IMPACT_AIR : TV_IMPACT_HIT,
        .object_index = SIZE_MAX};
}

static int obstacle_constrain(const TvTunnelFlight *flight, size_t segment, TvFlightCamera *camera,
                               double seconds)
{
    const TvTunnelSegment *s = &flight->tunnel.segments[segment];
    double cx = s->x0 / 4096.0, cy = s->y0 / 4096.0;
    double rx = s->start_rx / 4096.0, ry = s->start_ry / 4096.0;
    double x = camera->x - cx, y = camera->y - cy, wave = obstacle_wave_at(flight, segment, seconds);
    double depth = camera->z - segment;
    if (depth <= 0 || depth >= 0.125) return 0;
    switch (s->obstacle) {
    case 2: return 1;
    case 4: case 21: case 26: if (y > ry / 8) y = 0; break;
    case 5: case 22: case 27: if (y < -ry / 8) y = 0; break;
    case 6: case 23: case 28: if (x < -rx / 8) x = 0; break;
    case 7: case 24: case 29: if (x > rx / 8) x = 0; break;
    case 12: y = fmin(y, 0); break;
    case 13: y = fmax(y, 0); break;
    case 14: x = fmax(x, 0); break;
    case 15: x = fmin(x, 0); break;
    case 8: x = fmax(x, rx * (1 - 2 * wave)); break;
    case 9: x = fmin(x, rx * (2 * wave - 1)); break;
    case 10: y = fmax(y, ry * (1 - 2 * wave)); break;
    case 11: y = fmin(y, ry * (2 * wave - 1)); break;
    case 18: {
        double angle = obstacle_phase_at(flight, segment, 4, seconds) * TAU, c = cos(angle), sn = sin(angle);
        double u = fmax(-rx / 8, fmin(rx / 8, x * c + y * sn));
        double v = -x * sn + y * c;
        x = u * c - v * sn;
        y = u * sn + v * c;
        break;
    }
    case 19: y = fmax(-ry * wave, fmin(ry * wave, y)); break;
    case 20: x = fmax(-rx * wave, fmin(rx * wave, x)); break;
    case 25:
        if (fmod(obstacle_phase_at(flight, segment, 1, seconds), 1.0) < 0.5) x = y = 0;
        break;
    case 30: {
        double r = rx * wave * 0.5, d = hypot(x, y);
        if (d > r && d > 0) { x *= r / d; y *= r / d; }
        break;
    }
    default: return 0;
    }
    if (fabs(camera->x - cx - x) + fabs(camera->y - cy - y) < 1e-9) return 0;
    camera->x = cx + x;
    camera->y = cy + y;
    return 1;
}

int tv_tunnel_obstacle_hit(TvTunnelFlight *flight, size_t segment, TvFlightCamera *camera,
                           int32_t damage)
{
    TvTunnelSegment *s = &flight->tunnel.segments[segment];
    int hit = obstacle_constrain(flight, segment, camera, 0);
    if (hit && s->obstacle == 2 && damage > 0) {
        int64_t hp = (int64_t)s->health - 4LL * damage;
        s->health = hp < 0 ? 0 : (int32_t)hp;
        if (!s->health) {
            s->obstacle = 3;
            tunnel_impact(flight, camera, s->start_rx / 4096.0, 1);
        }
    }
    return hit;
}

static int obstacle_probe(int index, const TvFlightCamera *previous, const TvFlightCamera *position,
                           int projectile, TvFlightCamera *probe, double *fraction)
{
    double dz = position->z - previous->z, lo = 0, hi = 1;
    if (fabs(dz) > 1e-12) {
        double a = (index - previous->z) / dz, b = (index + .125 - previous->z) / dz;
        lo = fmax(0, fmin(a, b)); hi = fmin(1, fmax(a, b));
    } else if (position->z <= index || position->z >= index + .125) return 0;
    if (lo >= hi) return 0;
    *fraction = projectile ? lo + (hi - lo) * 1e-6 : hi == 1 ? 1 : hi - (hi - lo) * 1e-6;
    *probe = *position;
    probe->x = previous->x + *fraction * (position->x - previous->x);
    probe->y = previous->y + *fraction * (position->y - previous->y);
    probe->z = previous->z + *fraction * dz;
    return 1;
}

int tv_tunnel_path_clear(const TvTunnelFlight *flight, const TvFlightCamera *previous,
                          const TvFlightCamera *position, double seconds, double dt)
{
    if (!flight->tunnel.count) {
        fprintf(stderr, "Cannot query a flight path through an empty tunnel\n");
        return 0;
    }
    double length = hypot(hypot(position->x - previous->x, position->y - previous->y),
                           position->z - previous->z);
    int samples = (int)ceil(length * 64);
    if (samples < 1) samples = 1;
    for (int i = 0; i <= samples; ++i) {
        double t = (double)i / samples;
        TvFlightCamera p = {.x = previous->x + t * (position->x - previous->x),
            .y = previous->y + t * (position->y - previous->y),
            .z = previous->z + t * (position->z - previous->z)};
        if (p.z >= flight->tunnel.count) continue;
        if (!tv_tunnel_contains(flight, p.x, p.y, p.z)) return 0;
    }
    int first = (int)floor(fmax(0, fmin((double)flight->tunnel.count - 1, fmin(previous->z, position->z))));
    int last = (int)floor(fmax(0, fmin((double)flight->tunnel.count - 1, fmax(previous->z, position->z))));
    /* Player collisions use the obstacle phase at the end of the physics tick. */
    for (int index = first; index <= last; ++index) {
        TvFlightCamera probe;
        double fraction;
        if (!obstacle_probe(index, previous, position, 0, &probe, &fraction)) continue;
        if (flight->tunnel.segments[index].obstacle == 25
            && fmod(obstacle_phase_at(flight, (size_t)index, 1, seconds + dt), 1.0) < .5) return 0;
        if (obstacle_constrain(flight, (size_t)index, &probe, seconds + dt)) return 0;
    }
    return 1;
}

static int obstacle_path(TvTunnelFlight *flight, const TvFlightCamera *previous,
                         TvFlightCamera *position, int32_t damage, int projectile)
{
    int direction = position->z < previous->z ? -1 : 1, index;
    int first = (int)floor(fmax(0, fmin((double)flight->tunnel.count - 1, previous->z)));
    int last = (int)floor(fmax(0, fmin((double)flight->tunnel.count - 1, position->z)));
    int hit = 0;
    for (index = first;; index += direction) {
        double t;
        TvFlightCamera probe;
        if (obstacle_probe(index, previous, position, projectile, &probe, &t)) {
            if (tv_tunnel_obstacle_hit(flight, (size_t)index, &probe, damage)) {
                hit = 1;
                if (projectile) {
                    *position = probe;
                    return 1;
                }
                position->x += probe.x - (previous->x + t * (position->x - previous->x));
                position->y += probe.y - (previous->y + t * (position->y - previous->y));
            }
        }
        if (index == last) break;
    }
    return hit;
}

int tv_tunnel_projectile_hit(TvTunnelFlight *flight, const TvFlightCamera *previous,
                             TvFlightCamera *position, int32_t damage)
{
    TvFlightCamera start = *previous, end = *position;
    int samples = (int)ceil(hypot(hypot(end.x - start.x, end.y - start.y), end.z - start.z) * 32), i;
    if (samples < 1) samples = 1;
    for (i = 1; i <= samples; ++i) {
        double t = (double)i / samples;
        TvFlightCamera probe = {.x = previous->x + t * (end.x - previous->x),
            .y = previous->y + t * (end.y - previous->y), .z = previous->z + t * (end.z - previous->z)};
        if (obstacle_path(flight, &start, &probe, damage, 1)
            || !tv_tunnel_contains(flight, probe.x, probe.y, probe.z)) {
            *position = probe;
            tunnel_impact(flight, position, 1.0 / 16.0, 0);
            return 1;
        }
        start = probe;
    }
    return 0;
}

int tv_tunnel_player_damage(const TvTunnelFlight *flight, TvPlayerHealth *health)
{
    if (!flight->contact || health->shields <= 0 || health->grace > 0) return 0;
    int32_t damage = tv_player_damage_amount(health, 0x800);
    if (!tv_player_health_protected(health)) health->shields = health->shields <= damage ? 0 : health->shields - damage;
    health->grace = 1;
    /* Scraping the tunnel wall jolts the view like a shot hit. */
    health->shake_time = TV_PLAYER_HIT_SHAKE;
    return 1;
}

int tv_tunnel_advance(TvTunnelFlight *flight, TvFlightCamera *camera,
                      TvFlightControls *controls, double dt, double turn, double pitch, double speed)
{
    TvFlightCamera previous = *camera;
    double previous_time = flight->time;
    flight->contact = 0;
    flight->time += fmax(0, dt);
    tv_flight_controlled_advance_tunnel(camera, controls, dt, turn, pitch, speed);
    flight->contact = obstacle_path(flight, &previous, camera, 0x10000, 0);
    if (camera->z < flight->tunnel.count) {
        size_t k;
        TvFlightCamera before_wall;
        before_wall = *camera;
        constrain(&flight->tunnel, camera);
        if (hypot(camera->x - before_wall.x, camera->y - before_wall.y) > 1e-9) flight->contact = 1;
        for (k = 0; k < flight->tunnel.count; ++k) {
            if (flight->tunnel.segments[k].obstacle == 25
                && (int)k >= (int)floor(camera->z) && (int)k < (int)floor(camera->z) + 5
                && floor(flight->phase[k] + previous_time / TV_TUNNEL_GAME_SECOND)
                   < floor(obstacle_phase(flight, k, 1)))
                ++flight->electric_sounds;
        }
        return 0;
    }
    return 1;
}

/* Authentic GAME.EXE 0x37bd0..0x37fef tunnel segment lighting:
   - Synthetic test segments with ambient==0, light_intensity==0, light_mode==0
     keep full unmodulated brightness (255) so synthetic UV tests stay exact.
   - Real tunnel segments use ambient (0..65535), light_intensity (0..65535),
     light_face (-1 or wall index), and light_mode:
       0 = steady ON
       1 = 50% duty blink (1.0 game sec ON / 1.0 game sec OFF)
       2 = 75% ON / 25% OFF dying-fluorescent blink (2.0 game sec cycle)
       3 = 25% ON / 75% OFF strobe flash (2.0 game sec cycle)
       4 = rapid electrical flicker (~15 Hz buzz) */
static int tunnel_segment_has_lighting(const TvTunnelSegment *s)
{
    return s && (s->ambient > 0 || s->light_intensity > 0 || s->light_mode > 0);
}

static int tunnel_light_is_on(const TvTunnelFlight *flight, const TvTunnelSegment *s, int k)
{
    double t;
    if (!s || s->light_face < 0 || s->light_face >= s->face_count) return 0;
    if (s->light_mode <= 0) return 1;
    t = flight->time / TV_TUNNEL_GAME_SECOND;
    switch (s->light_mode) {
    case 1:
        /* GAME.EXE 0x37d57: bit 16 of fixed-point timer (1s ON, 1s OFF). */
        return (((int)floor(t)) & 1) == 0;
    case 2:
        /* GAME.EXE 0x37d86: (timer & 0x18000) != 0 -> 75% ON, 25% OFF. */
        return (((int)floor(t * 2.0)) & 3) != 0;
    case 3:
        /* GAME.EXE 0x37db1: (timer & 0x18000) == 0 -> 25% ON, 75% OFF. */
        return (((int)floor(t * 2.0)) & 3) == 0;
    case 4: {
        /* GAME.EXE 0x37dd8: rapid electrical flicker with per-segment phase. */
        int tick = (int)floor(t * 15.0 + (double)k * 2.3);
        unsigned h = (unsigned)tick * 2654435761u ^ ((unsigned)k * 40503u);
        return ((tick & 1) == 0) && ((h >> 28) != 0u);
    }
    default:
        return 1;
    }
}

static double tunnel_electric_flash(const TvTunnelFlight *flight, int k)
{
    double flash = 0.0;
    for (int j = k; j <= k + 1; ++j) {
        if (j < 0 || (size_t)j >= flight->tunnel.count) continue;
        if (flight->tunnel.segments[j].obstacle == 25
            && fmod(obstacle_phase(flight, (size_t)j, 1), 1.0) < 0.5) {
            int tick = (int)floor(flight->time * 24.0) + j * 13;
            unsigned h = (unsigned)tick * 1103515245u + 12345u;
            flash += 0.08 + 0.12 * (((h >> 16) & 255u) / 255.0);
        }
    }
    return fmin(0.25, flash);
}

static double tunnel_segment_ambient(const TvTunnelFlight *flight, const TvTunnelSegment *s, int k)
{
    if (!tunnel_segment_has_lighting(s)) return 1.0;
    /* Keep dark sections atmospheric & moody without pitch-black clipping. */
    double raw = fmax(0.0, fmin(1.0, s->ambient / 65535.0));
    double amb = 0.08 + raw * 0.88 + tunnel_electric_flash(flight, k);
    return fmin(1.0, amb);
}

static double tunnel_segment_brightness(const TvTunnelFlight *flight, const TvTunnelSegment *s, int k)
{
    double amb = tunnel_segment_ambient(flight, s, k);
    if (!tunnel_segment_has_lighting(s)) return 1.0;
    if (tunnel_light_is_on(flight, s, k)) {
        double li = fmax(0.0, fmin(1.0, s->light_intensity / 65535.0));
        return fmin(1.0, amb + (1.0 - amb) * li * 0.65);
    }
    return amb;
}

static void ring_face_inward_normal(const TvTunnelSegment *s, int face, double *nx, double *ny)
{
    double ax, ay, bx, by, mx, my, cx = s->x0 / 4096.0, cy = s->y0 / 4096.0;
    double ex, ey, px, py, len;
    ring_vertex(s, 0, face, &ax, &ay);
    ring_vertex(s, 0, (face + 1) % s->face_count, &bx, &by);
    ex = bx - ax; ey = by - ay;
    px = -ey; py = ex;
    mx = 0.5 * (ax + bx); my = 0.5 * (ay + by);
    if (px * (cx - mx) + py * (cy - my) < 0.0) { px = -px; py = -py; }
    len = hypot(px, py);
    if (len > 1e-9) { *nx = px / len; *ny = py / len; }
    else { *nx = 0.0; *ny = 1.0; }
}

static SDL_Color tunnel_shade_color(SDL_Color base, double factor)
{
    double f = fmax(0.0, fmin(1.0, factor));
    return (SDL_Color){
        (Uint8)lround(base.r * f),
        (Uint8)lround(base.g * f),
        (Uint8)lround(base.b * f),
        base.a
    };
}

static int obstacle_quad_lit(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                             const TvFlightCamera *camera, const TvTunnelSegment *s, int k,
                             const double points[4][3], const float uv[4][2], double angle,
                             SDL_Texture *texture, int emissive)
{
    TvFlightVertex v[4];
    double c = cos(angle), sn = sin(angle);
    SDL_Color col = emissive
        ? (SDL_Color){255, 255, 255, 255}
        : tunnel_shade_color((SDL_Color){255, 255, 255, 255},
                             fmax(0.22, tunnel_segment_brightness(flight, s, k)));
    int i;
    for (i = 0; i < 4; ++i)
        v[i] = (TvFlightVertex){s->x0 / 4096.0 + points[i][0] * c - points[i][1] * sn,
            s->y0 / 4096.0 + points[i][0] * sn + points[i][1] * c, k + points[i][2],
            uv[i][0] / 256, uv[i][1] / 256};
    return tv_flight_tunnel_polygon(renderer, texture, camera, v, 4, col);
}

static int obstacle_quad(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvFlightCamera *camera, const TvTunnelSegment *s, int k,
                         const double points[4][3], const float uv[4][2], double angle,
                         SDL_Texture *texture)
{
    return obstacle_quad_lit(flight, renderer, camera, s, k, points, uv, angle, texture, 0);
}

static int obstacle_rect(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvFlightCamera *camera, const TvTunnelSegment *s, int k,
                         double x0, double y0, double x1, double y1, double angle)
{
    TvFlightVertex v[4];
    double x[4] = {x0, x1, x1, x0}, y[4] = {y0, y0, y1, y1};
    double c = cos(angle), sn = sin(angle);
    SDL_Color col = tunnel_shade_color((SDL_Color){255, 255, 255, 255},
                                       fmax(0.22, tunnel_segment_brightness(flight, s, k)));
    int i;
    if (x1 <= x0 || y1 <= y0) return 1;
    for (i = 0; i < 4; ++i)
        v[i] = (TvFlightVertex){s->x0 / 4096.0 + x[i] * c - y[i] * sn,
            s->y0 / 4096.0 + x[i] * sn + y[i] * c, k + 0.01,
            (x[i] + s->start_rx / 4096.0) / (2 * s->start_rx / 4096.0),
            (y[i] + s->start_ry / 4096.0) / (2 * s->start_ry / 4096.0)};
    return tv_flight_tunnel_polygon(renderer, flight->textures[s->obstacle_texture],
                                         camera, v, 4, col);
}

static int obstacle_plate(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                           const TvFlightCamera *camera, const TvTunnelSegment *s, int k,
                           const Vec front[4], const float uv[4][2], double angle)
{
    double faces[6][4][3];
    float mapping[6][4][2];
    double coordinates[4][3];
    TvFlightDrawItem order[6] = {0};
    double c = cos(angle), sn = sin(angle);
    int i, j;
    for (i = 0; i < 4; ++i) {
        coordinates[i][0] = front[i].x;
        coordinates[i][1] = front[i].y;
        coordinates[i][2] = front[i].z;
    }
    for (i = 0; i < 4; ++i) {
        int next = (i + 1) % 4;
        for (j = 0; j < 3; ++j) {
            faces[0][i][j] = coordinates[i][j];
            faces[1][i][j] = coordinates[i][j] + (j == 2 ? .125 : 0);
            faces[i + 2][0][j] = coordinates[i][j];
            faces[i + 2][1][j] = coordinates[next][j];
            faces[i + 2][2][j] = coordinates[next][j] + (j == 2 ? .125 : 0);
            faces[i + 2][3][j] = coordinates[i][j] + (j == 2 ? .125 : 0);
        }
        memcpy(mapping[0][i], uv[i], sizeof(mapping[0][i]));
        memcpy(mapping[1][i], uv[i], sizeof(mapping[1][i]));
        memcpy(mapping[i + 2], (const float[4][2]){{1,1},{255,1},{255,16},{1,16}},
               sizeof(mapping[i + 2]));
    }
    for (i = 0; i < 6; ++i) {
        order[i].object_index = (size_t)i;
        for (j = 0; j < 4; ++j) {
            TvFlightVertex p = {
                s->x0 / 4096.0 + faces[i][j][0] * c - faces[i][j][1] * sn,
                s->y0 / 4096.0 + faces[i][j][0] * sn + faces[i][j][1] * c,
                k + faces[i][j][2], 0, 0
            };
            order[i].distance_squared += tv_flight_depth(camera, &p) / 4;
        }
    }
    tv_flight_sort_items(order, 6);
    double seg_bright = fmax(0.22, tunnel_segment_brightness(flight, s, k));
    for (i = 0; i < 6; ++i) {
        size_t face = order[i].object_index;
        TvFlightVertex vertices[4];
        Uint8 shade = (Uint8)lround((face < 2 ? 255 : 192) * seg_bright);
        for (j = 0; j < 4; ++j)
            vertices[j] = (TvFlightVertex){
                s->x0 / 4096.0 + faces[face][j][0] * c - faces[face][j][1] * sn,
                s->y0 / 4096.0 + faces[face][j][0] * sn + faces[face][j][1] * c,
                k + faces[face][j][2], mapping[face][j][0] / 256, mapping[face][j][1] / 256
            };
        if (!tv_flight_tunnel_polygon(renderer, flight->textures[s->obstacle_texture], camera,
                                      vertices, 4, (SDL_Color){shade, shade, shade, 255})) return 0;
    }
    return 1;
}

static int obstacle_half(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                          const TvFlightCamera *camera, const TvTunnelSegment *s, int k,
                          int axis, int sign, double edge)
{
    double across = (axis ? s->start_ry : s->start_rx) / 4096.0;
    double out = (axis ? s->start_rx : s->start_ry) / 4096.0;
    double a[4] = {across, across, -across, -across}, b[4] = {edge, out, out, edge};
    Vec front[4];
    const float uv[4][2] = {{1,1},{1,128},{255,128},{255,1}};
    int i;
    for (i = 0; i < 4; ++i) {
        front[i] = (Vec){axis ? sign * b[i] : a[i], axis ? a[i] : sign * b[i], 0};
    }
    return obstacle_plate(flight, renderer, camera, s, k, front, uv, 0);
}

static int draw_iris_housing(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                             const TvFlightCamera *camera, const TvTunnelSegment *s, int k)
{
    const TvModel *model = &flight->iris[0];
    double scale = obstacle_model_scale(model, s), depth = .01;
    double radius = s->start_rx / 8192.0;
    int face, step;
    size_t i;
    for (i = 0; i < model->vertex_count; ++i)
        depth = fmax(depth, .01 + scale * fmax(model->vertices[i].z, flight->iris[1].vertices[i].z));
    /* A fixed backing joins the moving blades to the tunnel, outside the collision aperture. */
    for (face = 0; face < s->face_count; ++face) {
        double ax0, ay0, bx0, by0, ax1, ay1, bx1, by1;
        ring_vertex(s, 0, face, &ax0, &ay0);
        ring_vertex(s, 0, (face + 1) % s->face_count, &bx0, &by0);
        ring_vertex(s, 1, face, &ax1, &ay1);
        ring_vertex(s, 1, (face + 1) % s->face_count, &bx1, &by1);
        for (step = 0; step < 12; ++step) {
            TvFlightVertex v[4];
            int end;
            for (end = 0; end < 2; ++end) {
                double t = (step + end) / 12.0;
                double angle = (s->start_angle + (face + t)
                    * (s->end_angle - (double)s->start_angle) / s->face_count) * TAU / 65536.0;
                double x = (ax0 + (bx0 - ax0) * t) * (1 - depth)
                         + (ax1 + (bx1 - ax1) * t) * depth;
                double y = (ay0 + (by0 - ay0) * t) * (1 - depth)
                         + (ay1 + (by1 - ay1) * t) * depth;
                v[end] = (TvFlightVertex){x, y, k + depth, t, 0};
                v[3 - end] = (TvFlightVertex){s->x0 / 4096.0 + radius * cos(angle),
                    s->y0 / 4096.0 + radius * sin(angle), k + depth, t, 1};
            }
            SDL_Color hcol = tunnel_shade_color((SDL_Color){192, 192, 192, 255},
                                                fmax(0.22, tunnel_segment_brightness(flight, s, k)));
            if (!tv_flight_tunnel_polygon(renderer, flight->textures[s->obstacle_texture],
                    camera, v, 4, hcol)) return 0;
        }
    }
    return 1;
}

static int draw_obstacle_model(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                               const TvFlightCamera *camera, const TvTunnelSegment *s, int k,
                               int part, double wave)
{
    const TvModel *model = s->obstacle == 30 ? &flight->iris[0]
                        : s->obstacle == 18 ? &flight->fan[part]
                        : s->obstacle >= 21 && s->obstacle <= 24 ? &flight->beam : &flight->jaw[part];
    const TvModel *morph = s->obstacle == 30 ? &flight->iris[1] : NULL;
    TvFlightVertex *vertices = NULL;
    TvFlightDrawItem *order = NULL;
    double scale;
    size_t i, j;
    int ok = 0;
    if (!model->vertex_count || !model->face_count) {
        fprintf(stderr, "Missing model for tunnel obstacle %d\n", s->obstacle);
        return 0;
    }
    if (s->obstacle == 30 && !draw_iris_housing(flight, renderer, camera, s, k)) return 0;
    scale = obstacle_model_scale(model, s);
    if (s->obstacle == 18 && part) scale /= 1.25;
    vertices = malloc(model->vertex_count * sizeof(*vertices));
    order = calloc(model->face_count, sizeof(*order));
    if (!vertices || !order) {
        fprintf(stderr, "Cannot allocate tunnel obstacle geometry\n");
        goto done;
    }
    for (i = 0; i < model->vertex_count; ++i) {
        Vec v = obstacle_model_vertex(model, morph, i, s, part, wave, scale);
        if ((s->obstacle == 18 && part) || (s->obstacle >= 21 && s->obstacle <= 24)) {
            double angle = s->obstacle == 18 ? obstacle_phase(flight, (size_t)k, 4) * TAU
                         : (double[]){0, TAU / 2, TAU / 4, -TAU / 4}[s->obstacle - 21];
            double x = v.x * cos(angle) - v.y * sin(angle);
            v.y = v.x * sin(angle) + v.y * cos(angle);
            v.x = x;
        }
        vertices[i] = (TvFlightVertex){s->x0 / 4096.0 + v.x, s->y0 / 4096.0 + v.y,
                                       k + 0.01 + v.z, 0, 0};
    }
    for (i = 0; i < model->face_count; ++i) {
        const TvModelFace *face = &model->faces[i];
        order[i].object_index = i;
        for (j = 0; j < face->corner_count; ++j)
            order[i].distance_squared += tv_flight_depth(camera, &vertices[face->corners[j].vertex]);
        order[i].distance_squared /= face->corner_count;
    }
    tv_flight_sort_items(order, model->face_count);
    double obs_bright = fmax(0.22, tunnel_segment_brightness(flight, s, k));
    for (i = 0; i < model->face_count; ++i) {
        const TvModelFace *face = &model->faces[order[i].object_index];
        TvFlightVertex polygon[8];
        SDL_Color color = tunnel_shade_color((SDL_Color){255, 255, 255, 255}, obs_bright);
        SDL_Texture *texture = face->textured ? flight->textures[s->obstacle_texture] : NULL;
        if (!face->textured) {
            unsigned index = face->color < 0 ? (unsigned)(-(int64_t)face->color & 255) : 16;
            color = tunnel_shade_color((SDL_Color){flight->palette[index * 3],
                                                   flight->palette[index * 3 + 1],
                                                   flight->palette[index * 3 + 2], 255}, obs_bright);
        }
        for (j = 0; j < face->corner_count; ++j) {
            polygon[j] = vertices[face->corners[j].vertex];
            polygon[j].u = face->corners[j].u / 16777216.0f;
            polygon[j].v = face->corners[j].v / 16777216.0f;
        }
        if (!tv_flight_tunnel_polygon(renderer, texture, camera, polygon, face->corner_count, color))
            goto done;
    }
    ok = 1;
done:
    free(order);
    free(vertices);
    return ok;
}

static int draw_obstacle(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvFlightCamera *camera, const TvTunnelSegment *s, int k)
{
    double rx = s->start_rx / 4096.0, ry = s->start_ry / 4096.0;
    double wave = obstacle_wave(flight, (size_t)k), angle = 0;
#define RECT(a,b,c,d) do { if (!obstacle_rect(flight, renderer, camera, s, k, a,b,c,d,angle)) return 0; } while (0)
    switch (s->obstacle) {
    case 1:
        RECT(-rx, -ry, -rx / 2, ry); RECT(rx / 2, -ry, rx, ry);
        RECT(-rx / 2, -ry, rx / 2, -ry / 2); RECT(-rx / 2, ry / 2, rx / 2, ry);
        break;
    case 2: {
        const double points[4][3] = {{rx,ry,0},{-rx,ry,0},{-rx,-ry,0},{rx,-ry,0}};
        const float uv[4][2] = {{1,1},{127,1},{127,127},{1,127}};
        if (!obstacle_quad(flight, renderer, camera, s, k, points, uv, 0,
                           flight->textures[s->obstacle_texture])) return 0;
        break;
    }
    case 4: case 5: case 6: case 7:
    case 12: case 13: case 14: case 15: {
        int type = s->obstacle, axis = type == 6 || type == 7 || type == 14 || type == 15;
        int sign = type == 5 || type == 6 || type == 13 || type == 14 ? -1 : 1;
        double edge = type < 8 ? (axis ? rx : ry) / 8 : 0;
        if (!obstacle_half(flight, renderer, camera, s, k, axis, sign, edge)) return 0;
        break;
    }
    case 8: case 9: case 10: case 11: {
        double shift = (s->obstacle < 10 ? rx : ry) * 2 * wave;
        double x = 0, y = 0;
        const float uv[4][2] = {{1,1},{255,1},{255,255},{1,255}};
        if (s->obstacle == 8 || s->obstacle == 10) shift = -shift;
        if (s->obstacle < 10) x = shift; else y = shift;
        {
            const double points[4][3] = {{rx+x,ry+y,0},{-rx+x,ry+y,0},
                                         {-rx+x,-ry+y,0},{rx+x,-ry+y,0}};
            if (!obstacle_quad(flight, renderer, camera, s, k, points, uv, 0,
                               flight->textures[s->obstacle_texture])) return 0;
        }
        break;
    }
    case 18:
    case 19: case 20:
        if (!draw_obstacle_model(flight, renderer, camera, s, k, 0, wave)
            || !draw_obstacle_model(flight, renderer, camera, s, k, 1, wave)) return 0;
        break;
    case 30:
    case 21: case 22: case 23: case 24:
        if (!draw_obstacle_model(flight, renderer, camera, s, k, 0, wave)) return 0;
        break;
    case 16: case 17: {
        const Vec lower[4] = {{rx,0,0},{rx,-ry,0},{-rx,-ry,0},{-rx,0,0}};
        const float uv[4][2] = {{1,1},{1,128},{255,128},{255,1}};
        angle = (s->start_angle + s->rotation * flight->time / TV_TUNNEL_GAME_SECOND) * TAU / 65536.0;
        if (!obstacle_plate(flight, renderer, camera, s, k, lower, uv, angle)) return 0;
        if (s->obstacle == 17) {
            const Vec upper[4] = {{0,0,0},{0,ry,0},{-rx,ry,0},{-rx,0,0}};
            const float upper_uv[4][2] = {{127,127},{127,255},{1,255},{1,127}};
            if (!obstacle_plate(flight, renderer, camera, s, k, upper, upper_uv, angle)) return 0;
        }
        break;
    }
    case 25: {
        double p = fmod(obstacle_phase(flight, (size_t)k, 1), 1.0);
        if (p < 0.5) {
            const double points[4][3] = {{rx,ry,0},{-rx,ry,0},{-rx,-ry,0},{rx,-ry,0}};
            const float uv[4][2] = {{1,1},{255,1},{255,255},{1,255}};
            if (!obstacle_quad_lit(flight, renderer, camera, s, k, points, uv, 0,
                                   flight->electric[(int)(p * 8)], 1)) return 0;
        }
        break;
    }
    default: break;
    }
#undef RECT
    return 1;
}

static void wall_texture_coordinates(const TvTunnelFlight *flight, const TvTunnelSegment *segment,
                                     int face, int light_on, TvFlightVertex vertices[4])
{
    if (face != segment->light_face) return;
    int tex_idx = segment->faces[face];
    unsigned char mode = (flight && tex_idx >= 0 && tex_idx < TV_MAX_TEXTURES)
                       ? flight->texture_steady_light[tex_idx] : 0;
    if (mode == 1) return;
    /* mode == 2: always keep the fixture quadrant (1..127) steady and blink via shade;
       mode == 0 (legacy unit test): swap between 1..127 (ON) and 129..255 (OFF). */
    float u_base = (mode == 2 || light_on) ? 1.0f : 129.0f;
    for (int i = 0; i < 4; ++i) {
        vertices[i].u = (u_base + 126.0f * vertices[i].u) / 256.0f;
        vertices[i].v = (1.0f + 126.0f * vertices[i].v) / 256.0f;
    }
}

static int draw_tunnel_walls(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                             const TvFlightCamera *camera, const TvTunnelSegment *s, int k)
{
    int has_lighting = tunnel_segment_has_lighting(s);
    int light_on = tunnel_light_is_on(flight, s, k);
    double amb = tunnel_segment_ambient(flight, s, k);
    double light_int = has_lighting ? fmax(0.0, fmin(1.0, s->light_intensity / 65535.0)) : 0.0;
    double lnx = 0.0, lny = 1.0;
    int i;
    if (light_on && s->light_face >= 0 && s->light_face < s->face_count)
        ring_face_inward_normal(s, s->light_face, &lnx, &lny);
    for (i = 0; i < s->face_count; ++i) {
        double ax, ay, bx, by, cx, cy, dx, dy;
        TvFlightVertex vertices[4];
        SDL_Color color = {255, 255, 255, 255};
        TvFlightCamera wall_cam = *camera;
        ring_vertex(s, 0, i, &ax, &ay);
        ring_vertex(s, 0, (i + 1) % s->face_count, &bx, &by);
        ring_vertex(s, 1, (i + 1) % s->face_count, &cx, &cy);
        ring_vertex(s, 1, i, &dx, &dy);
        vertices[0] = (TvFlightVertex){ax, ay, k, 0, 0};
        vertices[1] = (TvFlightVertex){bx, by, k, 1, 0};
        vertices[2] = (TvFlightVertex){cx, cy, k + 1, 1, 1};
        vertices[3] = (TvFlightVertex){dx, dy, k + 1, 0, 1};
        wall_texture_coordinates(flight, s, i, light_on, vertices);
        if (has_lighting) {
            double shade = amb;
            if (light_on && s->light_face >= 0 && s->light_face < s->face_count) {
                if (i == s->light_face) {
                    /* Lit fixture panel glows bright while keeping wall_cam.light
                       so PBR normal/height depth stays consistent between ON and OFF. */
                    shade = 0.82 + 0.18 * light_int;
                } else {
                    double fnx, fny, ndotl;
                    ring_face_inward_normal(s, i, &fnx, &fny);
                    ndotl = fmax(0.0, -(fnx * lnx + fny * lny));
                    shade = amb + (1.0 - amb) * light_int * (0.20 + 0.80 * ndotl);
                }
            }
            color = tunnel_shade_color(color, shade);
        }
        if (!tv_flight_tunnel_polygon(renderer, flight->textures[s->faces[i]], &wall_cam, vertices, 4,
                                       color)) return 0;
    }
    return 1;
}

int tv_tunnel_draw_contents(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                            const TvFlightCamera *camera, TvTunnelDrawContents draw, void *context)
{
    int first = (int)floor(camera->z) - 1, last = (int)floor(camera->z) + 5, k;
    int backwards = cos(camera->yaw) * cos(camera->pitch) < 0;
    TvFlightCamera active_cam = *camera;
    TvOutdoorLight tunnel_light = {0};
    TvGpuScene *gpu = camera->gpu ? camera->gpu : tv_gpu_scene_get(renderer);
    int started_gpu = 0;
    if (first < 0) first = 0;
    if (last >= (int)flight->tunnel.count) last = (int)flight->tunnel.count - 1;
    for (k = first; k <= last; ++k)
        if (flight->tunnel.segments[k].obstacle == 2 && camera->z < k) {
            last = k;
            break;
        }
    if (gpu && !camera->gpu) {
        int out_w = (int)camera->width, out_h = (int)camera->height;
        if (out_w <= 0 || out_h <= 0) SDL_GetRenderOutputSize(renderer, &out_w, &out_h);
        if (!tv_gpu_scene_begin(gpu, out_w, out_h)) goto error;
        started_gpu = 1;
        active_cam.gpu = gpu;
        /* enabled=0 leaves CPU vertex colors untouched while flagging ao_receiver=1
           so flight.frag applies PBR maps and dynamic lights to tunnel geometry. */
        active_cam.light = &tunnel_light;
        {
            const char *flip_env = getenv("TV_PBR_NORMAL_FLIP_Y");
            float normal_y_sign = (flip_env && !strcmp(flip_env, "1")) ? -1.0f : 1.0f;
            TvGpuPbrLight pbr_light = {
                .sun_view = {0.f, 0.f, -1.f, 0.f},
                .up_view = {0.f, 1.f, 0.f, 0.f},
                .sky_color = {0.75f, 0.85f, 1.f, normal_y_sign},
                .ground_color = {0.35f, 0.35f, 0.4f, 0.f}
            };
            if (!tv_gpu_scene_pbr(gpu, NULL, &pbr_light)) goto error;
        }
        {
            /* Ship searchlight + nearby tunnel wall light fixtures in view space. */
            double cy = cos(camera->yaw), sy = sin(camera->yaw);
            double cp = cos(camera->pitch), sp = sin(camera->pitch);
            double cr = cos(camera->roll), sr = sin(camera->roll);
            float rx = (float)(cy * cr - sy * sp * sr), ry = (float)(cp * sr),
                  rz = (float)(-sy * cr - cy * sp * sr);
            float ux = (float)(-sy * sp * cr - cy * sr), uy = (float)(cp * cr),
                  uz = (float)(-cy * sp * cr + sy * sr);
            float fx = (float)(sy * cp), fy = (float)sp, fz = (float)(cy * cp);
            TvGpuPointLight lights[TV_GPU_MAX_LIGHTS];
            size_t light_count = 0;
            /* Atmospheric forward ship searchlight inside tunnel: illuminates dark
               stretches and obstacles ahead without washing out low-ambient mood. */
            lights[light_count++] = (TvGpuPointLight){
                {0.f, 0.08f, 0.55f, 5.2f}, {1.0f, 0.94f, 0.84f, 0.95f}
            };
            for (k = first; k <= last && light_count < TV_GPU_MAX_LIGHTS; ++k) {
                const TvTunnelSegment *seg = &flight->tunnel.segments[k];
                if (seg->light_face >= 0 && seg->light_face < seg->face_count
                    && tunnel_light_is_on(flight, seg, k)) {
                    double ax, ay, bx, by;
                    float li = tunnel_segment_has_lighting(seg)
                        ? (float)fmax(0.25, fmin(1.0, seg->light_intensity / 65535.0))
                        : 1.0f;
                    ring_vertex(seg, 0, seg->light_face, &ax, &ay);
                    ring_vertex(seg, 0, (seg->light_face + 1) % seg->face_count, &bx, &by);
                    double lx = 0.5 * (ax + bx) - camera->x;
                    double ly = 0.5 * (ay + by) - camera->y;
                    double lz = (k + 0.5) - camera->z;
                    lights[light_count++] = (TvGpuPointLight){
                        {(float)(lx * rx + ly * ry + lz * rz),
                         (float)(lx * ux + ly * uy + lz * uz),
                         (float)(lx * fx + ly * fy + lz * fz), 4.0f},
                        {1.0f, 0.92f, 0.78f, 1.50f * li}
                    };
                }
                if (seg->obstacle == 25 && light_count < TV_GPU_MAX_LIGHTS
                    && fmod(obstacle_phase(flight, (size_t)k, 1), 1.0) < 0.5) {
                    double lx = seg->x0 / 4096.0 - camera->x;
                    double ly = seg->y0 / 4096.0 - camera->y;
                    double lz = (k + 0.05) - camera->z;
                    lights[light_count++] = (TvGpuPointLight){
                        {(float)(lx * rx + ly * ry + lz * rz),
                         (float)(lx * ux + ly * uy + lz * uz),
                         (float)(lx * fx + ly * fy + lz * fz), 3.6f},
                        {0.42f, 0.78f, 1.0f, 1.85f}
                    };
                }
            }
            if (!tv_gpu_scene_lights(gpu, lights, light_count)) goto error;
            {
                int rt_quality = tv_gpu_scene_raytracing();
                if (rt_quality > 0) {
                    int cur_seg = (int)floor(camera->z);
                    if (cur_seg < 0) cur_seg = 0;
                    if (cur_seg >= (int)flight->tunnel.count) cur_seg = (int)flight->tunnel.count - 1;
                    float seg_b = (float)tunnel_segment_brightness(flight, &flight->tunnel.segments[cur_seg], cur_seg);
                    TvFlightProjection proj = tv_flight_projection(&active_cam);
                    TvGpuHybridRt rt = {
                        .quality = rt_quality,
                        .space_mode = 2,
                        .focal = (float)proj.focal,
                        .camera_pos = {(float)camera->x, (float)camera->y, (float)camera->z},
                        .right = {rx, ry, rz},
                        .up = {ux, uy, uz},
                        .forward = {fx, fy, fz},
                        .sun_world = {0.f, 1.f, 0.f},
                        .sun_weight = 0.f,
                        .sky_horizon = {0.55f * seg_b, 0.65f * seg_b, 0.78f * seg_b},
                        .sky_zenith = {0.55f * seg_b, 0.65f * seg_b, 0.78f * seg_b},
                        .ground_tint = {0.28f * seg_b, 0.30f * seg_b, 0.36f * seg_b}
                    };
                    if (!tv_gpu_scene_hybrid_rt(gpu, &rt)) goto error;
                }
            }
        }
    }
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) goto error;
    if (last == (int)flight->tunnel.count - 1) {
        const TvTunnelSegment *s = &flight->tunnel.segments[last];
        TvFlightVertex end[8];
        int i;
        for (i = 0; i < s->face_count; ++i) {
            double x, y;
            ring_vertex(s, 1, i, &x, &y);
            end[i] = (TvFlightVertex){x, y, (double)flight->tunnel.count, 0, 0};
        }
        if (!tv_flight_polygon(renderer, NULL, &active_cam, end, (size_t)s->face_count,
                               (SDL_Color){143, 169, 193, 255})) goto error;
    }
    for (k = backwards ? first : last; backwards ? k <= last : k >= first; k += backwards ? 1 : -1) {
        const TvTunnelSegment *s = &flight->tunnel.segments[k];
        if (backwards && !draw_obstacle(flight, renderer, &active_cam, s, k)) goto error;
        if (!backwards && !draw_tunnel_walls(flight, renderer, &active_cam, s, k)) goto error;
        if (draw) {
            TvFlightCamera slice = active_cam;
            slice.clip_z_min = k;
            slice.clip_z_max = k + 1;
            if (!draw(context, renderer, &slice)) goto error;
        }
        if (backwards && !draw_tunnel_walls(flight, renderer, &active_cam, s, k)) goto error;
        if (!backwards && !draw_obstacle(flight, renderer, &active_cam, s, k)) goto error;
    }
    if (started_gpu && !tv_gpu_scene_end(gpu)) goto error;
    return 1;
error:
    if (started_gpu) tv_gpu_scene_end(gpu);
    fprintf(stderr, "Cannot draw tunnel: %s\n", SDL_GetError());
    return 0;
}

int tv_tunnel_draw(const TvTunnelFlight *flight, SDL_Renderer *renderer, const TvFlightCamera *camera)
{
    return tv_tunnel_draw_contents(flight, renderer, camera, NULL, NULL);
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
    TvFlightCamera mouth_camera;
    double depth_plane[4];
    const TvTunnelSegment *s = exit ? &flight->tunnel.segments[flight->tunnel.count - 1]
                                    : &flight->tunnel.segments[0];
    double rx = (exit ? s->end_rx : s->start_rx) / 4096.0;
    double ry = (exit ? s->end_ry : s->start_ry) / 4096.0;
    int i;
    const double corners[4][2] = {{-1,-1},{1,-1},{1,1},{-1,1}};
    const TvTunnelPortal *portal = &flight->portals.portals[flight->portal_index];
    if (!(exit ? portal->exit_mode : portal->entrance_mode)) return 1;
    tv_transition_frame(terrain, exit ? portal->exit : portal->entrance, 1, &origin, &right, &up, &forward);
    origin.x = camera->x + wrap_delta(origin.x - camera->x);
    origin.z = camera->z + wrap_delta(origin.z - camera->z);
    if (hypot(origin.x - camera->x, origin.z - camera->z) > tv_flight_draw_distance()) return 1;
    for (i = 0; i < 4; ++i) {
        double x = corners[i][0] * rx, y = corners[i][1] * ry;
        quad[i] = (TvFlightVertex){origin.x + right.x * x + up.x * y - forward.x * 0.01,
            origin.y + right.y * x + up.y * y - forward.y * 0.01,
            origin.z + right.z * x + up.z * y - forward.z * 0.01,
            (float)((corners[i][0] + 1) / 2), (float)((corners[i][1] + 1) / 2)};
    }
    if (camera->clip_x_max > camera->clip_x_min && camera->clip_z_max > camera->clip_z_min) {
        double min_x = quad[0].x, max_x = min_x, min_z = quad[0].z, max_z = min_z;
        for (i = 1; i < 4; ++i) {
            min_x = fmin(min_x, quad[i].x); max_x = fmax(max_x, quad[i].x);
            min_z = fmin(min_z, quad[i].z); max_z = fmax(max_z, quad[i].z);
        }
        if (max_x <= camera->clip_x_min || min_x >= camera->clip_x_max
            || max_z <= camera->clip_z_min || min_z >= camera->clip_z_max) return 1;
    }
    if (camera->gpu) {
        /* Composite the existing mouth imagery at its aperture, not at the
           depth of the preview walls behind the uncut surface terrain. */
        depth_plane[0] = forward.x;
        depth_plane[1] = forward.y;
        depth_plane[2] = forward.z;
        depth_plane[3] = forward.x * quad[0].x + forward.y * quad[0].y + forward.z * quad[0].z;
        if (fabs(depth_plane[3] - forward.x * camera->x - forward.y * camera->y
                 - forward.z * camera->z) < 1e-9) return 1;
        mouth_camera = *camera;
        mouth_camera.depth_plane = depth_plane;
        camera = &mouth_camera;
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
                    wall_texture_coordinates(flight, part, face, tunnel_light_is_on(flight, part, k), v);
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
                wall_texture_coordinates(flight, part, face,
                    tunnel_light_is_on(flight, part, (int)flight->tunnel.count - 1 - k), vertices);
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
    if (!flight->tunnel.count) return 1;
    return draw_mouth(flight, renderer, terrain, camera, 0)
        && draw_mouth(flight, renderer, terrain, camera, 1);
}
