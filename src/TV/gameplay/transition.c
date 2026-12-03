#include "transition.h"

#include <math.h>

typedef TvTransitionVector Vec;

static double wrap_delta(double x)
{
    return x - floor((x + 128.0) / 256.0) * 256.0;
}

void tv_transition_frame(const TvTerrain *terrain, const int32_t position[3], int entering,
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

static Vec relative_to_portal(const TvFlightCamera *camera, Vec origin)
{
    return (Vec){wrap_delta(camera->x - origin.x), camera->y - origin.y,
                 wrap_delta(camera->z - origin.z)};
}

int tv_transition_opening(const TvTunnelFlight *flight, const TvTerrain *terrain, TvPlayerOpening *opening)
{
    Vec origin, right, up, forward;
    if (!flight->tunnel.count) return 0;
    tv_transition_frame(terrain, flight->portals.portals[flight->portal_index].entrance, 1,
                        &origin, &right, &up, &forward);
    const TvTunnelSegment *s = &flight->tunnel.segments[0];
    *opening = (TvPlayerOpening){.origin = {origin.x, origin.y, origin.z},
        .right = {right.x, right.y, right.z}, .up = {up.x, up.y, up.z},
        .half_width = s->start_rx / 4096.0, .half_height = s->start_ry / 4096.0};
    return 1;
}

double tv_transition_clearance(const TvTunnelFlight *flight, const TvTerrain *terrain,
                               const TvFlightCamera *camera, double normal_clearance)
{
    Vec origin, right, up, forward, p, direction;
    const TvTunnelSegment *s;
    if (!flight->tunnel.count) return normal_clearance;
    s = &flight->tunnel.segments[0];
    tv_transition_frame(terrain, flight->portals.portals[flight->portal_index].entrance, 1,
                        &origin, &right, &up, &forward);
    p = relative_to_portal(camera, origin);
    direction = (Vec){sin(camera->yaw) * cos(camera->pitch), sin(camera->pitch),
                      cos(camera->yaw) * cos(camera->pitch)};
    if (fabs(dot(p, right)) <= s->start_rx / 4096.0
        && fabs(dot(p, up)) <= s->start_ry / 4096.0 && dot(direction, forward) > 0)
        return -0.1;
    return normal_clearance;
}

int tv_transition_enter(TvTunnelFlight *flight, const TvTerrain *terrain,
                        const TvFlightCamera *previous, TvFlightCamera *camera)
{
    Vec origin, right, up, forward, p, old, hit, direction;
    double before, after, t;
    const TvTunnelSegment *s;
    if (!flight->tunnel.count) return 0;
    s = &flight->tunnel.segments[0];
    tv_transition_frame(terrain, flight->portals.portals[flight->portal_index].entrance, 1,
                        &origin, &right, &up, &forward);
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

TvWorldSpace tv_transition_exit(TvTunnelFlight *flight, const TvTerrain *terrain,
                                TvFlightCamera *camera)
{
    const TvTunnelSegment *last = &flight->tunnel.segments[flight->tunnel.count - 1];
    const TvTunnelPortal *portal = &flight->portals.portals[flight->portal_index];
    Vec origin, right, up, forward, dir;
    double lx, ly, local_x, local_y, local_z;
    TvWorldSpace destination = portal->cave_flag ? TV_SPACE_CAVE : TV_SPACE_SURFACE;
    tv_transition_frame(terrain, portal->exit, 0, &origin, &right, &up, &forward);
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
    if (destination == TV_SPACE_SURFACE)
        camera->y = fmax(camera->y, tv_terrain_height(terrain, camera->x, camera->z) + TV_FLIGHT_SURFACE_CLEARANCE);
    camera->yaw = atan2(dir.x, dir.z);
    camera->pitch = atan2(dir.y, hypot(dir.x, dir.z));
    flight->active = 0;
    return destination;
}
