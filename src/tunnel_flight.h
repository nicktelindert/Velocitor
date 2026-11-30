#ifndef TV_TUNNEL_FLIGHT_H
#define TV_TUNNEL_FLIGHT_H

#include "flight.h"
#include "tunnel.h"

typedef struct {
    TvTunnelPortals portals;
    TvTunnel tunnel;
    SDL_Texture *textures[TV_MAX_TEXTURES];
    size_t texture_count;
    SDL_Texture *mouth, *exit_mouth;
    int active;
    double time;
} TvTunnelFlight;

int tv_tunnel_flight_load(TvTunnelFlight *flight, const char *path, SDL_Renderer *renderer,
                          const TvTerrain *terrain);
void tv_tunnel_flight_free(TvTunnelFlight *flight);
double tv_tunnel_surface_clearance(const TvTunnelFlight *flight, const TvTerrain *terrain,
                                   const TvFlightCamera *camera);
int tv_tunnel_try_enter(TvTunnelFlight *flight, const TvTerrain *terrain,
                        const TvFlightCamera *previous, TvFlightCamera *camera);
int tv_tunnel_advance(TvTunnelFlight *flight, const TvTerrain *terrain, TvFlightCamera *camera,
                      TvFlightControls *controls, double dt, double turn, double pitch, double speed);
int tv_tunnel_contains(const TvTunnelFlight *flight, double x, double y, double z);
void tv_tunnel_constrain_position(const TvTunnelFlight *flight, TvFlightCamera *camera);
int tv_tunnel_draw(const TvTunnelFlight *flight, SDL_Renderer *renderer, const TvFlightCamera *camera);
int tv_tunnel_draw_mouth(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvTerrain *terrain, const TvFlightCamera *camera);

#endif
