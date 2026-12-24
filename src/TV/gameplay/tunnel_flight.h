#ifndef TV_TUNNEL_FLIGHT_H
#define TV_TUNNEL_FLIGHT_H

#include "flight.h"
#include "tunnel.h"
#include "texture_warmup.h"
void tv_warm_tunnels(const TvTerrain *terrain, const char *level, TvWarmup *job);
#include "model.h"
#include "weapon.h"

#define TV_TUNNEL_GAME_SECOND TV_GAME_SECOND
enum { TV_TUNNEL_MAX_SEGMENTS = 512, TV_TUNNEL_EVENT_LIMIT = 256 };

typedef struct {
    TvTunnelPortals portals;
    size_t portal_index;
    TvTunnel tunnel;
    SDL_Texture *textures[TV_MAX_TEXTURES];
    unsigned char texture_steady_light[TV_MAX_TEXTURES];
    size_t texture_count;
    SDL_Texture *mouth, *exit_mouth;
    TvModel jaw[2], iris[2];
    TvModel fan[2], beam;
    SDL_Texture *electric[4];
    unsigned char palette[768];
    double phase[TV_TUNNEL_MAX_SEGMENTS];
    TvWeaponImpact impacts[TV_TUNNEL_EVENT_LIMIT];
    size_t impact_count;
    int contact, electric_sounds;
    int active;
    double time;
} TvTunnelFlight;

int tv_tunnel_flight_load(TvTunnelFlight *flight, const char *path, SDL_Renderer *renderer,
                          const TvTerrain *terrain);
int tv_tunnel_flight_load_level(TvTunnelFlight *flight, const char *path, const char *level,
                                size_t portal, SDL_Renderer *renderer, const TvTerrain *terrain);
void tv_tunnel_flight_free(TvTunnelFlight *flight);
int tv_tunnel_advance(TvTunnelFlight *flight, TvFlightCamera *camera,
                      TvFlightControls *controls, double dt, double turn, double pitch, double speed);
int tv_tunnel_contains(const TvTunnelFlight *flight, double x, double y, double z);
int tv_tunnel_path_clear(const TvTunnelFlight *flight, const TvFlightCamera *previous,
                          const TvFlightCamera *position, double seconds, double dt);
void tv_tunnel_constrain_position(const TvTunnelFlight *flight, TvFlightCamera *camera);
void tv_tunnel_constrain_camera(const TvTunnelFlight *flight, TvFlightCamera *camera);
int tv_tunnel_obstacle_hit(TvTunnelFlight *flight, size_t segment, TvFlightCamera *position,
                           int32_t damage);
int tv_tunnel_projectile_hit(TvTunnelFlight *flight, const TvFlightCamera *previous,
                             TvFlightCamera *position, int32_t damage);
int tv_tunnel_player_damage(const TvTunnelFlight *flight, TvPlayerHealth *health);
typedef int (*TvTunnelDrawContents)(void *context, SDL_Renderer *renderer,
                                    const TvFlightCamera *slice);
int tv_tunnel_draw_contents(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                            const TvFlightCamera *camera, TvTunnelDrawContents draw, void *context);
int tv_tunnel_draw(const TvTunnelFlight *flight, SDL_Renderer *renderer, const TvFlightCamera *camera);
int tv_tunnel_draw_mouth(const TvTunnelFlight *flight, SDL_Renderer *renderer,
                         const TvTerrain *terrain, const TvFlightCamera *camera);

#endif
