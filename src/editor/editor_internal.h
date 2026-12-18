#ifndef TV_EDITOR_INTERNAL_H
#define TV_EDITOR_INTERNAL_H
#include "editor.h"
#include "mods.h"
#include "osk.h"
#include "nk_sdl3.h"
#include "tunnel.h"
#include "tv_data.h"

#include <math.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { EDITOR_UNDO_MAX = 16, TV_TERRAIN_SIZE = 256, MAX_CUSTOM_TEX = 64 };

#include "flight_view.h"

enum { EDITOR_SEGMENTS = 90, EDITOR_ANCHORS = 91 };
typedef struct {
    double x, y, z;
    int cave, walls_closed, wall_group, floor_group;
    int entity; /* Definition in the tunnel's own DEF, -1 for none. */
} EdAnchor;

typedef struct {
    EdAnchor pins[EDITOR_ANCHORS];
    int count;
    unsigned char underlay[2];
    int native; /* Preserve imported geometry without editor metadata until edited. */
    char reference[33];
} EdPath;

typedef struct {
    unsigned char heights[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
    unsigned char tiles[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
    TvObjects objects;
    TvMission mission;
    TvTunnelPortals tunnels;
    EdPath *paths;
} EditorSnapshot;

typedef struct {
    char name[33];
    char label[64];
    unsigned char pixels[4096];
} CustomTexEntry;

typedef struct {
    const char *label;
    const char *base_level;
    const char *tunnel_level;
    const char *mouth_tex;
} ThemePreset;

extern const ThemePreset kThemes[6];
typedef enum {
    ENT_CAT_ALL = 0,
    ENT_CAT_TARGETS,
    ENT_CAT_POWERUPS,
    ENT_CAT_ENEMIES,
    ENT_CAT_PROPS
} EntityCategory;

struct TvEditor {
    SDL_Window *window;
    SDL_Renderer *renderer;
    TvNkSdl3 *nk;
    char pod_path[512];
    char mods_dir[512];
    char active_level[64];

    TvTerrain *terrain;
    const TvTerrainAtlas *atlas;
    TvGpuScene *gpu_scene;
    TvObjects *objects;
    TvMission *mission;

    TvEditorMode mode;
    TvSculptTool sculpt_tool;
    EntityCategory entity_cat;
    int auto_target;
    int brush_radius;
    int brush_strength;
    int flatten_target;
    int struct_paint_height;
    int selected_texture;
    int selected_def;
    int theme_index;

    char episode_title[64];
    char mod_filename[64];
    char briefing_text[512];
    char status_msg[128];
    double status_timer;

    TvModList existing_mods;
    int append_existing;
    int selected_mod;
    int load_selected_mod;
    int load_selected_level;
    int loading_custom;
    int custom_mod_loaded;
    int loaded_mod_index;
    size_t loaded_slot;
    int confirm_theme_index;
    uint32_t gen_seed;
    char requested_mod_path[512];
    char requested_mod_level[64];

    TvTunnelPortals tunnels;
    int placing_tunnel; /* 0 = off, 1 = place entrance, 2 = place exit */
    int placing_dun;    /* 0 = off, 1 = click map to place DUN endpoint */
    double pending_tunnel_in[3];

    TvFlightCamera camera;
    int turns;
    int texture_radius;
    char transmission[512];
    EdPath *paths;
    int path_index, anchor, dragging, drag_height, drag_y, tunnel_tool;
    double zoom, center_x, center_z;
    EdAnchor drag_origin;
    int drag_inserted;
    SDL_Texture **entity_images;
    size_t entity_count;
    int texture_dirty;
    int structure_dominant;
    int paint_dragging;
    int paint_button;
    TvOsk osk;
    char *osk_text;
    size_t osk_capacity;
    int osk_stick_x, osk_stick_y;
    int gamepad_active, pad_left, pad_right, pad_depth;
    double cursor_x, cursor_y, pad_pan_x, pad_pan_y, pad_height;
    int last_mouse_x, last_mouse_y;

    int has_hit;
    int hit_tx, hit_tz;

    int move_fwd, move_back, move_left, move_right, move_up, move_down, move_fast;

    EditorSnapshot *undo_stack[EDITOR_UNDO_MAX];
    int undo_count;
    int undo_pos;
    int stroke_dirty;

    CustomTexEntry custom_tex[MAX_CUSTOM_TEX];
    int custom_tex_count;
    SDL_Texture *tex_previews[TV_MAX_TEXTURES];
    size_t tex_preview_count;
    struct EditorDialog *dialog;
    double drag_timer;

    TvEditorAction pending_action;
};

void set_status(TvEditor *ed, const char *msg);
void push_undo(TvEditor *ed);
void sync_terrain_gpu(TvEditor *ed);
void apply_undo(TvEditor *ed);
void apply_redo(TvEditor *ed);
void clear_undo(TvEditor *ed);
void refresh_existing_mods(TvEditor *ed);
uint32_t hash2i(int x, int z, uint32_t seed);
int is_tunnel_mouth_texture(const char *name);
const char *tex_base_name(const char *name);
void flatten_ground_under(TvTerrain *t, double wx, double wz, int radius);
int find_texture_index(const TvTerrain *t, const char *name);
void generate_theme_terrain(TvEditor *ed);
void reset_flat_terrain(TvEditor *ed);
void apply_brush(TvEditor *ed, int tx, int tz, int right_click);
void clear_mission_waypoints(TvMission *m);
int is_dun_model(const char *model_name);
int add_waypoint(TvMission *m, int type, double mx, double my, double mz, const char *desc,
                 int32_t target_obj_id);
void remove_waypoint_at(TvMission *m, size_t idx);
void remove_object_from_mission(TvMission *m, int32_t obj_id);
int object_is_target(const TvMission *m, int32_t obj_id);
int is_flying_enemy_logic(int32_t logic);
int is_boss_definition(const TvObjectDefinition *def);
EntityCategory classify_definition(const TvObjectDefinition *def);
int append_object_at(TvObjects *objs, TvTerrain *terrain, size_t def_idx, double wx, double wz);
void place_entity_at(TvEditor *ed, int tx, int tz);
void editor_finish_placements(TvEditor *ed);
void generate_mission_route(TvEditor *ed);
void remove_entity_near(TvEditor *ed, double wx, double wz);
int raycast_terrain(const TvEditor *ed, int mx, int my, int *out_tx, int *out_tz);
int project_world_point(const TvFlightCamera *cam, const TvFlightProjection *view, double wx, double wy,
                        double wz, float *sx, float *sy);
void editor_stamp_portals(TvEditor *ed, size_t index);
void editor_unstamp_portals(TvEditor *ed, size_t index);
void apply_theme_to_portal(const TvEditor *ed, TvTunnelPortal *p);
int editor_append_tunnel(TvEditor *ed, double in_x, double in_z, double out_x, double out_z);
int add_linked_tunnel(TvEditor *ed, double in_x, double in_y, double in_z, double out_x, double out_y,
                      double out_z);
void destroy_tex_previews(TvEditor *ed);
void rebuild_tex_previews(TvEditor *ed);
int load_textures_from_folder(TvEditor *ed, const char *folder, int replace_existing);
void editor_dialog(TvEditor *ed, int exporting);
void editor_finish_dialog(TvEditor *ed, int cancel);
int write_episode_pod(const TvEditor *ed, const char *out_path, const TvModEpisode *append_mod,
                      size_t overwrite_slot);
void editor_turn(TvEditor *ed, int delta);
void editor_clear_portals(TvEditor *ed);
void editor_tunnels_clear(TvEditor *ed);
int editor_change_mode(TvEditor *ed, TvEditorMode mode);
int editor_tunnels_valid(const TvEditor *ed);
int editor_steps(const EdAnchor *a, const EdAnchor *b);
unsigned char *editor_read_resource(const char *path, const char *name, size_t *size);
void editor_tunnel_panel(TvEditor *ed, struct nk_context *ctx);
void editor_finish_drag(TvEditor *ed);
void editor_tunnel_event(TvEditor *ed, const SDL_Event *ev, int hovered);
void editor_remove_last(TvEditor *ed);
void editor_clear_entities(TvEditor *ed);
void editor_set_spawn(TvEditor *ed);
void editor_add_nav(TvEditor *ed);
void editor_promote(TvEditor *ed, size_t i);
void editor_remove_route(TvEditor *ed, size_t index);
void editor_entity_previews(TvEditor *ed);
void editor_free_entities(TvEditor *ed);
void editor_restore_snapshot(TvEditor *ed);
#endif
