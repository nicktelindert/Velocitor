#ifndef TV_TUNNEL_H
#define TV_TUNNEL_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char level[33], entrance_texture[33], entrance_mouth[33];
    char exit_texture[33], exit_mouth[33];
    int32_t entrance[3], exit[3], entrance_mode, exit_mode, cave_flag;
} TvTunnelPortal;

typedef struct {
    TvTunnelPortal *portals;
    size_t count;
} TvTunnelPortals;

typedef struct {
    int32_t x0, y0, x1, y1, face_count;
    int32_t start_angle, end_angle, rotation, start_rx, start_ry;
    int32_t exit_start_angle, exit_end_angle, end_rx, end_ry;
    int32_t health, light_face, missing, obstacle, obstacle_texture;
    int32_t faces[8], light_mode, light_intensity, ambient;
} TvTunnelSegment;

typedef struct {
    TvTunnelSegment *segments;
    size_t count;
} TvTunnel;

int tv_tunnel_portals_load(const char *path, const char *level, TvTunnelPortals *portals);
void tv_tunnel_portals_free(TvTunnelPortals *portals);
int tv_tunnel_load(const char *path, const char *level, TvTunnel *tunnel);
void tv_tunnel_free(TvTunnel *tunnel);
int tv_tunnel_center_at(const TvTunnel *tunnel, double z,
                        double *x, double *y, double *dx, double *dy);

#endif
