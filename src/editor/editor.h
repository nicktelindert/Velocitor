#ifndef TV_EDITOR_H
#define TV_EDITOR_H

#include "flight.h"
#include "mission.h"
#include "objects.h"
#include "terrain.h"
#include "terrain_atlas.h"
#include "tunnel.h"
#include <SDL3/SDL.h>

typedef struct TvEditor TvEditor;

typedef enum {
    TV_EDITOR_MODE_TERRAIN = 0,
    TV_EDITOR_MODE_TEXTURE,
    TV_EDITOR_MODE_ENTITIES,
    TV_EDITOR_MODE_TARGETS,
    TV_EDITOR_MODE_TUNNEL,
    TV_EDITOR_MODE_EPISODE,
    TV_EDITOR_MODE_LOAD
} TvEditorMode;

typedef enum {
    TV_SCULPT_RAISE = 0,
    TV_SCULPT_LOWER,
    TV_SCULPT_SMOOTH,
    TV_SCULPT_FLATTEN
} TvSculptTool;

typedef enum {
    TV_EDITOR_NONE = 0,
    TV_EDITOR_PLAYTEST,
    TV_EDITOR_EXIT,
    TV_EDITOR_SWITCH_THEME,
    TV_EDITOR_REBUILD_ATLAS,
    TV_EDITOR_LOAD_MOD
} TvEditorAction;

TvEditor *tv_editor_create(SDL_Window *window, SDL_Renderer *renderer,
                           const char *pod_path, const char *mods_dir);
void tv_editor_destroy(TvEditor *ed);

/* Binds the active level state so the editor can sculpt, paint, and place
   entities/waypoints with live GPU updates. Pass `reset_camera = 1` when
   loading a new level or theme. */
void tv_editor_bind_level(TvEditor *ed, TvTerrain *terrain, const TvTerrainAtlas *atlas,
                          TvGpuScene *gpu_scene, TvObjects *objects, TvMission *mission,
                          const char *level_name, int reset_camera);

void tv_editor_set_gamepad(TvEditor *ed, int active);
void tv_editor_update_gamepad(TvEditor *ed, SDL_Gamepad *pad, double dt);
void tv_editor_input_begin(TvEditor *ed);
int tv_editor_handle_event(TvEditor *ed, const SDL_Event *ev);
void tv_editor_input_end(TvEditor *ed);

TvEditorAction tv_editor_step(TvEditor *ed, double dt, int width, int height);
void tv_editor_draw_overlay(const TvEditor *ed, SDL_Renderer *renderer,
                            const TvFlightCamera *camera);
void tv_editor_draw_ui(TvEditor *ed, SDL_Renderer *renderer);

const TvFlightCamera *tv_editor_camera(const TvEditor *ed);
const char *tv_editor_requested_theme_level(const TvEditor *ed);
const char *tv_editor_requested_mod_path(const TvEditor *ed);
const char *tv_editor_requested_mod_level(const TvEditor *ed);
const TvTunnelPortals *tv_editor_tunnels(const TvEditor *ed);
void tv_editor_bind_tunnels(TvEditor *ed, const TvTunnelPortals *portals);
int tv_editor_has_loaded_mod(const TvEditor *ed);
int tv_editor_draw_tunnel(TvEditor *ed);
void tv_editor_begin_playtest(TvEditor *ed, const TvTunnelPortals *portals);
void tv_editor_end_playtest(TvEditor *ed);
int tv_editor_build_tunnel(const TvEditor *ed, size_t index, TvTunnel *out_tunnel);

/* Writes a native Terminal Velocity .pod archive containing the current
   custom episode and level data. */
int tv_editor_write_pod(const TvEditor *ed, const char *out_path);

#endif
