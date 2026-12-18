#include "editor.h"
#include "mods.h"
#include "nk_sdl3.h"
#include "tunnel.h"
#include "tv_data.h"

#include <math.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { EDITOR_UNDO_MAX = 16, TV_TERRAIN_SIZE = 256, MAX_CUSTOM_TEX = 64 };

extern int tv_upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain,
                                 const TvTerrainAtlas *atlas);

typedef struct {
    unsigned char heights[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
    unsigned char tiles[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
} TerrainSnapshot;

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

static const ThemePreset kThemes[] = {
    {"Arctic",   "ARTIC.LVL",   "ARTIC-T1.LVL", "icehole.raw"},
    {"Lava",     "LAVA.LVL",    "LAVA-T1.LVL",  "lavaho16.raw"},
    {"Desert",   "DESERT.LVL",  "DESRT-T1.LVL", "hole.raw"},
    {"Canyon",   "CANYON.LVL",  "CANYN-T1.LVL", "canhole.raw"},
    {"Alien",    "ALIEN.LVL",   "ALIEN-T1.LVL", "hole.raw"},
    {"Asteroid", "ASTROID.LVL", "ASTRO-T1.LVL", "astdhle.raw"}
};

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
    int selected_wp_type;
    int theme_index;
    int pending_theme_switch;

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
    int pending_flat_after_theme;
    uint32_t gen_seed;
    char requested_mod_path[512];
    char requested_mod_level[64];

    TvTunnelPortals tunnels;
    int placing_tunnel; /* 0 = off, 1 = place entrance, 2 = place exit */
    int placing_dun;    /* 0 = off, 1 = click map to place DUN endpoint */
    double pending_tunnel_in[3];

    TvFlightCamera camera;
    int look_dragging;
    int paint_dragging;
    int paint_button;
    int last_mouse_x, last_mouse_y;
    int rmb_down_x, rmb_down_y;
    int has_hit;
    int hit_tx, hit_tz;

    int move_fwd, move_back, move_left, move_right, move_up, move_down, move_fast;

    TerrainSnapshot *undo_stack[EDITOR_UNDO_MAX];
    int undo_count;
    int undo_pos;
    int stroke_dirty;

    CustomTexEntry custom_tex[MAX_CUSTOM_TEX];
    int custom_tex_count;
    SDL_Texture *tex_previews[TV_MAX_TEXTURES];
    size_t tex_preview_count;
    int initialized_flat;
    double drag_timer;

    TvEditorAction pending_action;
};

static void set_status(TvEditor *ed, const char *msg)
{
    SDL_strlcpy(ed->status_msg, msg, sizeof(ed->status_msg));
    ed->status_timer = 4.0;
}

static void push_undo(TvEditor *ed)
{
    TerrainSnapshot *snap;
    if (!ed || !ed->terrain) return;
    while (ed->undo_count > ed->undo_pos) {
        free(ed->undo_stack[--ed->undo_count]);
        ed->undo_stack[ed->undo_count] = NULL;
    }
    if (ed->undo_count == EDITOR_UNDO_MAX) {
        free(ed->undo_stack[0]);
        memmove(&ed->undo_stack[0], &ed->undo_stack[1],
                (EDITOR_UNDO_MAX - 1) * sizeof(ed->undo_stack[0]));
        --ed->undo_count;
        --ed->undo_pos;
    }
    snap = malloc(sizeof(*snap));
    if (!snap) return;
    memcpy(snap->heights, ed->terrain->heights, sizeof(snap->heights));
    memcpy(snap->tiles, ed->terrain->tiles, sizeof(snap->tiles));
    ed->undo_stack[ed->undo_count++] = snap;
    ed->undo_pos = ed->undo_count;
}

static void sync_terrain_gpu(TvEditor *ed)
{
    if (!ed || !ed->terrain) return;
    free(ed->terrain->smooth_heights);
    ed->terrain->smooth_heights = NULL;
    tv_terrain_smooth(ed->terrain);
    if (ed->gpu_scene && ed->atlas)
        tv_upload_gpu_terrain(ed->gpu_scene, ed->terrain, ed->atlas);
}

static void apply_undo(TvEditor *ed)
{
    if (!ed || !ed->terrain || ed->undo_pos <= 1) return;
    --ed->undo_pos;
    const TerrainSnapshot *snap = ed->undo_stack[ed->undo_pos - 1];
    memcpy(ed->terrain->heights, snap->heights, sizeof(snap->heights));
    memcpy(ed->terrain->tiles, snap->tiles, sizeof(snap->tiles));
    sync_terrain_gpu(ed);
    set_status(ed, "Undo");
}

static void apply_redo(TvEditor *ed)
{
    if (!ed || !ed->terrain || ed->undo_pos >= ed->undo_count) return;
    const TerrainSnapshot *snap = ed->undo_stack[ed->undo_pos++];
    memcpy(ed->terrain->heights, snap->heights, sizeof(snap->heights));
    memcpy(ed->terrain->tiles, snap->tiles, sizeof(snap->tiles));
    sync_terrain_gpu(ed);
    set_status(ed, "Redo");
}

static void clear_undo(TvEditor *ed)
{
    for (int i = 0; i < ed->undo_count; ++i) {
        free(ed->undo_stack[i]);
        ed->undo_stack[i] = NULL;
    }
    ed->undo_count = ed->undo_pos = 0;
}

static void refresh_existing_mods(TvEditor *ed)
{
    if (!ed) return;
    tv_mods_free(&ed->existing_mods);
    if (ed->mods_dir[0])
        tv_mods_scan(ed->mods_dir, &ed->existing_mods);
    if (ed->selected_mod < 0) ed->selected_mod = 0;
    if (ed->selected_mod >= (int)ed->existing_mods.count)
        ed->selected_mod = ed->existing_mods.count > 0 ? (int)ed->existing_mods.count - 1 : 0;
}

TvEditor *tv_editor_create(SDL_Window *window, SDL_Renderer *renderer,
                           const char *pod_path, const char *mods_dir)
{
    TvEditor *ed = calloc(1, sizeof(*ed));
    if (!ed) return NULL;
    ed->window = window;
    ed->renderer = renderer;
    ed->nk = tv_nk_sdl3_init(window, renderer);
    if (!ed->nk) {
        free(ed);
        return NULL;
    }
    if (pod_path) SDL_strlcpy(ed->pod_path, pod_path, sizeof(ed->pod_path));
    if (mods_dir) SDL_strlcpy(ed->mods_dir, mods_dir, sizeof(ed->mods_dir));
    refresh_existing_mods(ed);
    ed->brush_radius = 5;
    ed->brush_strength = 8;
    ed->flatten_target = 64;
    ed->entity_cat = ENT_CAT_TARGETS;
    ed->auto_target = 1;
    ed->confirm_theme_index = -1;
    SDL_strlcpy(ed->episode_title, "My Custom Episode", sizeof(ed->episode_title));
    SDL_strlcpy(ed->mod_filename, "custom", sizeof(ed->mod_filename));
    SDL_strlcpy(ed->briefing_text,
                "DESTROY ALL TARGETS AND SECURE THE SECTOR.",
                sizeof(ed->briefing_text));
    ed->camera = (TvFlightCamera){.x = 128.0, .y = 18.0, .z = 128.0, .pitch = -0.45};
    return ed;
}

static void destroy_tex_previews(TvEditor *ed)
{
    if (!ed) return;
    for (size_t i = 0; i < ed->tex_preview_count; ++i) {
        if (ed->tex_previews[i]) {
            SDL_DestroyTexture(ed->tex_previews[i]);
            ed->tex_previews[i] = NULL;
        }
    }
    ed->tex_preview_count = 0;
}

static void rebuild_tex_previews(TvEditor *ed)
{
    if (!ed || !ed->renderer || !ed->terrain || !ed->terrain->textures) return;
    destroy_tex_previews(ed);
    size_t count = ed->terrain->texture_count;
    if (count > TV_MAX_TEXTURES) count = TV_MAX_TEXTURES;
    for (size_t i = 0; i < count; ++i) {
        SDL_Surface *surf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
        if (!surf) break;
        const unsigned char *src = ed->terrain->textures + i * 4096;
        for (int y = 0; y < 64; ++y) {
            unsigned char *row = (unsigned char *)surf->pixels + (size_t)y * surf->pitch;
            int u = 63 - y;
            for (int x = 0; x < 64; ++x) {
                /* Terrain UVs map u along +z (bottom->top) and v along +x (left->right). */
                unsigned idx = src[x * 64 + u];
                memcpy(row + x * 4, ed->terrain->palette + idx * 3, 3);
                row[x * 4 + 3] = 255;
            }
        }
        SDL_Texture *tex = SDL_CreateTextureFromSurface(ed->renderer, surf);
        SDL_DestroySurface(surf);
        if (tex) {
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
            SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
        }
        ed->tex_previews[ed->tex_preview_count++] = tex;
    }
}

void tv_editor_destroy(TvEditor *ed)
{
    if (!ed) return;
    tv_tunnel_portals_free(&ed->tunnels);
    tv_mods_free(&ed->existing_mods);
    destroy_tex_previews(ed);
    clear_undo(ed);
    tv_nk_sdl3_shutdown(ed->nk);
    free(ed);
}

static SDL_EnumerationResult SDLCALL load_custom_tex_cb(void *userdata, const char *dirname,
                                                        const char *fname);

static int load_textures_from_folder(TvEditor *ed, const char *folder, int replace_existing)
{
    size_t saved_count;
    int saved_custom, added;
    if (!ed || !ed->terrain || !folder || !folder[0]) return 0;
    saved_count = ed->terrain->texture_count;
    saved_custom = ed->custom_tex_count;
    if (replace_existing) {
        ed->terrain->texture_count = 0;
        ed->custom_tex_count = 0;
    }
    added = 0;
    {
        int before = ed->custom_tex_count;
        SDL_EnumerateDirectory(folder, load_custom_tex_cb, ed);
        added = ed->custom_tex_count - before;
    }
    if (replace_existing && added == 0) {
        ed->terrain->texture_count = saved_count;
        ed->custom_tex_count = saved_custom;
    }
    return added;
}

static void clear_mission_waypoints(TvMission *m)
{
    if (!m) return;
    for (size_t i = 0; i < m->waypoint_count; ++i)
        free(m->waypoints[i].target_ids);
    free(m->waypoints);
    m->waypoints = NULL;
    m->waypoint_count = 0;
}

static int is_dun_model(const char *model_name)
{
    return model_name && SDL_strcasecmp(model_name, "JUMP-PNT.BIN") == 0;
}

static int add_waypoint(TvMission *m, int type, double mx, double my, double mz,
                        const char *desc, int32_t target_obj_id)
{
    size_t insert_pos;
    if (!m) return 0;
    if (type == 3) {
        /* A DUN is always the unique mission endpoint at the end of the route. */
        for (size_t i = 0; i < m->waypoint_count; ) {
            if (m->waypoints[i].type == 3) {
                free(m->waypoints[i].target_ids);
                if (i + 1 < m->waypoint_count)
                    memmove(&m->waypoints[i], &m->waypoints[i + 1],
                            (m->waypoint_count - i - 1) * sizeof(m->waypoints[0]));
                --m->waypoint_count;
            } else {
                ++i;
            }
        }
    }
    TvWaypoint *grown = realloc(m->waypoints, (m->waypoint_count + 1) * sizeof(*grown));
    if (!grown) return 0;
    m->waypoints = grown;
    insert_pos = m->waypoint_count++;
    if (type != 3) {
        /* Keep any existing DUN (type 3) at the very end of the mission route. */
        while (insert_pos > 0 && m->waypoints[insert_pos - 1].type == 3) {
            m->waypoints[insert_pos] = m->waypoints[insert_pos - 1];
            --insert_pos;
        }
    }
    TvWaypoint *w = &m->waypoints[insert_pos];
    memset(w, 0, sizeof(*w));
    w->type = type;
    w->x = (int32_t)(mx * 1048576.0);
    w->y = (int32_t)(my * 1048576.0);
    w->z = (int32_t)(mz * 1048576.0);
    SDL_strlcpy(w->description, desc ? desc : "WAYPOINT", sizeof(w->description));
    if (type == 0 && target_obj_id >= 0) {
        w->target_ids = malloc(sizeof(*w->target_ids));
        if (!w->target_ids) return 0;
        w->target_ids[0] = target_obj_id;
        w->target_count = 1;
    }
    return 1;
}

static void remove_waypoint_at(TvMission *m, size_t idx)
{
    if (!m || idx >= m->waypoint_count) return;
    free(m->waypoints[idx].target_ids);
    if (idx + 1 < m->waypoint_count)
        memmove(&m->waypoints[idx], &m->waypoints[idx + 1],
                (m->waypoint_count - idx - 1) * sizeof(m->waypoints[0]));
    --m->waypoint_count;
}

static void remove_object_from_mission(TvMission *m, int32_t obj_id)
{
    if (!m) return;
    for (size_t i = 0; i < m->waypoint_count; ) {
        TvWaypoint *w = &m->waypoints[i];
        if (w->type == 0) {
            for (size_t j = 0; j < w->target_count; ) {
                if (w->target_ids[j] == obj_id) {
                    if (j + 1 < w->target_count)
                        memmove(&w->target_ids[j], &w->target_ids[j + 1],
                                (w->target_count - j - 1) * sizeof(w->target_ids[0]));
                    --w->target_count;
                } else {
                    if (w->target_ids[j] > obj_id) --w->target_ids[j];
                    ++j;
                }
            }
            if (w->target_count == 0) {
                remove_waypoint_at(m, i);
                continue;
            }
        }
        ++i;
    }
}

static int object_is_target(const TvMission *m, int32_t obj_id)
{
    if (!m) return 0;
    for (size_t i = 0; i < m->waypoint_count; ++i) {
        const TvWaypoint *w = &m->waypoints[i];
        if (w->type == 0 || w->type == 5) {
            for (size_t j = 0; j < w->target_count; ++j)
                if (w->target_ids[j] == obj_id) return 1;
        }
    }
    return 0;
}

static int is_enemy_logic(int32_t logic)
{
    return logic == 1 || logic == 2 || logic == 3 || logic == 4 || logic == 6
        || logic == 7 || logic == 8 || logic == 10 || logic == 11 || logic == 12
        || logic == 13 || logic == 14 || logic == 17 || logic == 19 || logic == 22
        || logic == 25 || logic == 29 || logic == 32 || logic == 35 || logic == 38
        || logic == 39;
}

static int is_flying_enemy_logic(int32_t logic)
{
    return logic == 2 || logic == 4 || logic == 7 || logic == 14 || logic == 15
        || logic == 17 || logic == 19 || logic == 29 || logic == 32;
}

static int is_boss_definition(const TvObjectDefinition *def)
{
    static const char *const kBossModels[] = {
        "ARCANI.BIN", "LAVAKNG.BIN", "DBOSS.BIN", "MOTHER.BIN",
        "ALIENB.BIN", "NAVICOMP.BIN", "HITZO1.BIN", "CGNOMFAC.BIN",
        "CBOSS.BIN", "MINBOSS.BIN", "CRITR.BIN", "SPI.BIN"
    };
    if (!def) return 0;
    if (def->logic == 27 || def->logic == 28 || def->logic == 30
        || def->logic == 31 || def->logic == 34)
        return 1;
    for (size_t i = 0; i < SDL_arraysize(kBossModels); ++i) {
        if (SDL_strcasecmp(def->model, kBossModels[i]) == 0) return 1;
    }
    return 0;
}

static int is_prop_definition(const TvObjectDefinition *def)
{
    static const char *const kPropModels[] = {
        "FIRSMALL.BIN", "FIRLARGE.BIN", "SKULL.BIN", "VOLTOW.BIN",
        "VOLLY.BIN", "COM.BIN", "SUP1.BIN", "TO.BIN",
        "CANN.BIN", "STROID.BIN", "STROID2.BIN", "CUBE.BIN"
    };
    if (!def) return 0;
    if (def->logic == 18 || def->logic == 23 || def->logic == 33) return 1;
    if (SDL_strncasecmp(def->model, "VOLROC", 6) == 0
        || SDL_strncasecmp(def->model, "PBASE", 5) == 0)
        return 1;
    for (size_t i = 0; i < SDL_arraysize(kPropModels); ++i) {
        if (SDL_strcasecmp(def->model, kPropModels[i]) == 0) return 1;
    }
    return 0;
}

static int is_powerup_definition(const TvObjectDefinition *def)
{
    if (!def) return 0;
    return SDL_strcasecmp(def->model, "BUNKER.BIN") == 0
        || (def->logic == 9 && def->attributes[2] >= 100);
}

static int is_theme_standard_target(int theme, const TvObjectDefinition *def)
{
    if (!def || is_dun_model(def->model) || is_boss_definition(def)
        || is_prop_definition(def) || is_powerup_definition(def))
        return 0;
    switch (theme) {
    case 0: /* Arctic */
        return SDL_strcasecmp(def->model, "COMMLOWA.BIN") == 0
            || SDL_strcasecmp(def->model, "ICEBASEE.BIN") == 0;
    case 1: /* Lava */
        return SDL_strcasecmp(def->model, "LAVOH.BIN") == 0
            || SDL_strcasecmp(def->model, "VOLTOWR.BIN") == 0
            || SDL_strcasecmp(def->model, "REFINE.BIN") == 0;
    case 2: /* Desert */
        return (SDL_strcasecmp(def->model, "HELICOPT.BIN") == 0 && def->logic == 15);
    case 3: /* Canyon */
        return SDL_strcasecmp(def->model, "FILD.BIN") == 0;
    case 4: /* Alien */
        return SDL_strcasecmp(def->model, "DISHGUN2.BIN") == 0
            || SDL_strcasecmp(def->model, "DISHGUN.BIN") == 0;
    case 5: /* Asteroid */
        return SDL_strcasecmp(def->model, "ASSTWR.BIN") == 0;
    default:
        return 0;
    }
}

static EntityCategory classify_definition(const TvObjectDefinition *def)
{
    if (!def) return ENT_CAT_TARGETS;
    if (SDL_strcasecmp(def->model, "FILD.BIN") == 0) return ENT_CAT_TARGETS;
    if (is_powerup_definition(def)) return ENT_CAT_POWERUPS;
    if (is_prop_definition(def)) return ENT_CAT_PROPS;
    if (is_enemy_logic(def->logic)) return ENT_CAT_ENEMIES;
    return ENT_CAT_TARGETS;
}

static uint32_t hash2i(int x, int z, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static double periodic_noise(double x, double z, int period, uint32_t seed)
{
    double sx = x * ((double)period / (double)TV_TERRAIN_SIZE);
    double sz = z * ((double)period / (double)TV_TERRAIN_SIZE);
    int ix = (int)floor(sx), iz = (int)floor(sz);
    double fx = sx - ix, fz = sz - iz;
    double ux = fx * fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0);
    double uz = fz * fz * fz * (fz * (fz * 6.0 - 15.0) + 10.0);
    int x0 = ((ix % period) + period) % period;
    int z0 = ((iz % period) + period) % period;
    int x1 = (x0 + 1) % period;
    int z1 = (z0 + 1) % period;
    double v00 = (double)(hash2i(x0, z0, seed) & 0xffffu) / 65535.0;
    double v10 = (double)(hash2i(x1, z0, seed) & 0xffffu) / 65535.0;
    double v01 = (double)(hash2i(x0, z1, seed) & 0xffffu) / 65535.0;
    double v11 = (double)(hash2i(x1, z1, seed) & 0xffffu) / 65535.0;
    double a = v00 + ux * (v10 - v00);
    double b = v01 + ux * (v11 - v01);
    return a + uz * (b - a);
}

static double periodic_fbm(double x, double z, int base_period, int octaves, uint32_t seed)
{
    double sum = 0.0, amp = 1.0, norm = 0.0;
    int p = base_period;
    for (int o = 0; o < octaves; ++o) {
        sum += amp * periodic_noise(x, z, p, seed + (uint32_t)o * 97u);
        norm += amp;
        amp *= 0.5;
        p *= 2;
    }
    return norm > 0.0 ? sum / norm : 0.5;
}

static int str_contains_ci(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);
    if (!haystack || !nlen) return 0;
    for (const char *p = haystack; *p; ++p) {
        if (SDL_strncasecmp(p, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int is_tunnel_mouth_texture(const char *name)
{
    return name && (str_contains_ci(name, "HOLE")
                    || str_contains_ci(name, "ICEHO")
                    || str_contains_ci(name, "LAVAHO")
                    || str_contains_ci(name, "ASTDHLE")
                    || str_contains_ci(name, "DRIHO")
                    || str_contains_ci(name, "TUNM")
                    || str_contains_ci(name, "TUNNEL")
                    || str_contains_ci(name, "APANENT")
                    || str_contains_ci(name, "DENTER")
                    || str_contains_ci(name, "CNOMTNL")
                    || str_contains_ci(name, "GBRCKCVR")
                    || str_contains_ci(name, "GBUBCOVR")
                    || str_contains_ci(name, "GIGFANG")
                    || str_contains_ci(name, "ABSBOT10")
                    || str_contains_ci(name, "CANYN-T"));
}

static const char *tex_base_name(const char *name)
{
    if (!name) return "";
    if (SDL_strncasecmp(name, "ART\\", 4) == 0 || SDL_strncasecmp(name, "ART/", 4) == 0)
        return name + 4;
    return name;
}

static int is_structure_texture(const char *name)
{
    const char *base = tex_base_name(name);
    return is_tunnel_mouth_texture(name)
        || (SDL_strncasecmp(base, "DESERT", 6) == 0 && base[6] >= '1' && base[6] <= '9')
        || str_contains_ci(name, "BASE")
        || str_contains_ci(name, "COMP")
        || str_contains_ci(name, "DOOR")
        || str_contains_ci(name, "JOE")
        || str_contains_ci(name, "LIT")
        || str_contains_ci(name, "SNOR")
        || str_contains_ci(name, "PAD")
        || str_contains_ci(name, "WALL")
        || str_contains_ci(name, "FORT")
        || str_contains_ci(name, "FLOOR")
        || str_contains_ci(name, "ASTRAN")
        || str_contains_ci(name, "ABSMET")
        || str_contains_ci(name, "REFINE")
        || str_contains_ci(name, "SKELETN")
        || str_contains_ci(name, "SPINE")
        || str_contains_ci(name, "GRAVE")
        || str_contains_ci(name, "BOSS")
        || str_contains_ci(name, "ABSBOT")
        || str_contains_ci(name, "ABSTOP")
        || str_contains_ci(name, "ATBASE")
        || str_contains_ci(name, "ICEG")
        || str_contains_ci(name, "ICEDO")
        || str_contains_ci(name, "ICELIT")
        || str_contains_ci(name, "ICEJOE")
        || str_contains_ci(name, "RUSTPLAT")
        || str_contains_ci(name, "ICESTCK")
        || str_contains_ci(name, "IRIS")
        || str_contains_ci(name, "TRI");
}

static void flatten_ground_under(TvTerrain *t, double wx, double wz, int radius)
{
    int cx, cz;
    unsigned char h;
    if (!t) return;
    cx = ((int)floor(wx)) & (TV_TERRAIN_SIZE - 1);
    cz = ((int)floor(wz)) & (TV_TERRAIN_SIZE - 1);
    h = t->heights[cz * TV_TERRAIN_SIZE + cx];
    for (int dz = -radius; dz <= radius + 1; ++dz) {
        for (int dx = -radius; dx <= radius + 1; ++dx) {
            int px = (cx + dx) & (TV_TERRAIN_SIZE - 1);
            int pz = (cz + dz) & (TV_TERRAIN_SIZE - 1);
            t->heights[pz * TV_TERRAIN_SIZE + px] = h;
        }
    }
}

static void smooth_level_grid(unsigned char *lvl, int passes)
{
    unsigned char tmp[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
    for (int pass = 0; pass < passes; ++pass) {
        memcpy(tmp, lvl, sizeof(tmp));
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                int cnt[3] = {0, 0, 0};
                unsigned char n0 = tmp[((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x];
                unsigned char n1 = tmp[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x];
                unsigned char n2 = tmp[z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1))];
                unsigned char n3 = tmp[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))];
                if (n0 < 3) ++cnt[n0];
                if (n1 < 3) ++cnt[n1];
                if (n2 < 3) ++cnt[n2];
                if (n3 < 3) ++cnt[n3];
                for (int c = 0; c < 3; ++c) {
                    if (cnt[c] >= 3) {
                        lvl[idx] = (unsigned char)c;
                        break;
                    }
                }
            }
        }
    }
}

static int find_texture_index(const TvTerrain *t, const char *name)
{
    const char *target = tex_base_name(name);
    if (!t || !target[0]) return -1;
    for (size_t i = 0; i < t->texture_count; ++i) {
        if (SDL_strcasecmp(tex_base_name(t->texture_names[i]), target) == 0)
            return (int)i;
    }
    return -1;
}

typedef struct {
    const char *flat_tex;
    const char *mid_tex;
    const char *slope_tex;
    int use_marching_32;
    int use_mosaic_3x3;
} ThemeTexGuardrail;

static const ThemeTexGuardrail kThemeGuardrails[] = {
    /* Arctic   */ {"MARK0.RAW",    "MARK16.RAW",   "MARK32.RAW",  1, 0},
    /* Lava     */ {"LAVA0.RAW",    "LAVA16.RAW",   "LAVA32.RAW",  1, 0},
    /* Desert   */ {"DESERT5.RAW",  "GOODSAND.RAW", "DESERT9.RAW", 0, 0},
    /* Canyon   */ {"CANYON16.RAW", "CANYON0.RAW",  "CANYON6.RAW", 0, 0},
    /* Alien    */ {"APANEL1.RAW",  "APANEL5.RAW",  "APANEL9.RAW", 0, 1},
    /* Asteroid */ {"ASTRO4.RAW",   "ASTRO4.RAW",   "ASTRO4.RAW",  0, 0}
};

static void assign_theme_textures(TvTerrain *t, int theme, uint32_t seed)
{
    size_t count;
    const ThemeTexGuardrail *gr;
    if (!t || !t->textures || t->texture_count == 0) return;
    count = t->texture_count > TV_MAX_TEXTURES ? TV_MAX_TEXTURES : t->texture_count;
    gr = (theme >= 0 && theme < (int)SDL_arraysize(kThemeGuardrails))
        ? &kThemeGuardrails[theme] : &kThemeGuardrails[0];

    /* 1. Auto-tiling transition sets (Arctic MARK0..32, Lava LAVA0..32). */
    const char *nm0 = tex_base_name(t->texture_names[0]);
    if (gr->use_marching_32 && count >= 33
        && (SDL_strncasecmp(nm0, "MARK", 4) == 0
            || SDL_strncasecmp(nm0, "LAVA", 4) == 0)) {
        unsigned char lvl[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
        static const int edge_bit[4] = {8, 4, 2, 1}; /* (-z, +z, -x, +x) from ARTIC/LAVA.CLR */
        int hist[256] = {0}, sum = 0, t1 = 80, t2 = 155;
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i)
            ++hist[t->heights[i]];
        for (int b = 0; b < 256; ++b) {
            sum += hist[b];
            if (sum <= (TV_TERRAIN_SIZE * TV_TERRAIN_SIZE * 28) / 100) t1 = b + 1;
            if (sum <= (TV_TERRAIN_SIZE * TV_TERRAIN_SIZE * 66) / 100) t2 = b + 1;
        }
        if (t2 <= t1 + 10) t2 = t1 + 10;
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) {
            int h = t->heights[i];
            lvl[i] = (unsigned char)(h < t1 ? 0 : h <= t2 ? 1 : 2);
        }
        smooth_level_grid(lvl, 2);
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                if (lvl[idx] != 0) continue;
                int zn = ((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x;
                int zp = ((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x;
                int xn = z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1));
                int xp = z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1));
                if (lvl[zn] == 2 || lvl[zp] == 2 || lvl[xn] == 2 || lvl[xp] == 2)
                    lvl[idx] = 1;
            }
        }
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                unsigned char m = lvl[idx];
                if (m == 2) { t->tiles[idx] = 32; continue; }
                unsigned char target = (unsigned char)(m + 1);
                int mask = 0;
                if (lvl[((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == target) mask |= edge_bit[0];
                if (lvl[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == target) mask |= edge_bit[1];
                if (lvl[z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1))] == target) mask |= edge_bit[2];
                if (lvl[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))] == target) mask |= edge_bit[3];
                t->tiles[idx] = (unsigned char)((m == 0 ? 0 : 16) + mask);
            }
        }
        return;
    }

    /* 2. Exact 3x3 mosaic pattern from ALIEN.CLR: col = x%3 * 3 + (z+2)%3. */
    if (gr->use_mosaic_3x3 && count >= 9
        && SDL_strncasecmp(nm0, "APANEL", 6) == 0) {
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z)
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x)
                t->tiles[z * TV_TERRAIN_SIZE + x] = (unsigned char)((x % 3) * 3 + ((z + 2) % 3));
        return;
    }

    /* 3. Canyon auto-tiling group (CANYON0..16 from CANYON.CLR). */
    if (theme == 3 && find_texture_index(t, "CANYON16.RAW") >= 0) {
        int map17[17];
        unsigned char lvl[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
        static const int edge_bit[4] = {8, 4, 2, 1};
        int hist[256] = {0}, sum = 0, t_mid = 110;
        for (int m = 0; m <= 16; ++m) {
            char nm[32];
            snprintf(nm, sizeof(nm), "CANYON%d.RAW", m);
            map17[m] = find_texture_index(t, nm);
        }
        if (map17[12] < 0) map17[12] = map17[4] >= 0 ? map17[4] : 0;
        for (int m = 0; m <= 16; ++m)
            if (map17[m] < 0) map17[m] = 0;

        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) ++hist[t->heights[i]];
        for (int b = 0; b < 256; ++b) {
            sum += hist[b];
            if (sum <= (TV_TERRAIN_SIZE * TV_TERRAIN_SIZE) / 3) t_mid = b + 1;
        }
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i)
            lvl[i] = (unsigned char)(t->heights[i] < t_mid ? 0 : 1);
        smooth_level_grid(lvl, 2);
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                if (lvl[idx] == 1) {
                    t->tiles[idx] = (unsigned char)map17[16];
                } else {
                    int mask = 0;
                    if (lvl[((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == 1) mask |= edge_bit[0];
                    if (lvl[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == 1) mask |= edge_bit[1];
                    if (lvl[z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1))] == 1) mask |= edge_bit[2];
                    if (lvl[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))] == 1) mask |= edge_bit[3];
                    t->tiles[idx] = (unsigned char)map17[mask];
                }
            }
        }
        return;
    }

    /* 4. Desert & Asteroid grouped natural zones with flat-ground guardrails. */
    {
        unsigned char flat_pool[8], patch_pool[16];
        size_t n_flat = 0, n_patch = 0;
        for (size_t i = 0; i < count; ++i) {
            const char *nm = tex_base_name(t->texture_names[i]);
            if (is_structure_texture(nm)) continue;
            if (theme == 2) { /* Desert: GOODSAND main dunes (DESERT1..9 are base structures) */
                if (SDL_strcasecmp(nm, "GOODSAND.RAW") == 0 && n_flat < 8)
                    flat_pool[n_flat++] = (unsigned char)i;
            } else if (theme == 5) { /* Asteroid: ASTRO4 natural asteroid rock */
                if (SDL_strcasecmp(nm, "ASTRO4.RAW") == 0 && n_flat < 8)
                    flat_pool[n_flat++] = (unsigned char)i;
            }
        }
        if (n_flat > 0) {
            for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
                for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                    int idx = z * TV_TERRAIN_SIZE + x;
                    double zone = periodic_fbm((double)x, (double)z, 8, 2, seed + 313u);
                    if (n_patch > 0 && zone < 0.34) {
                        double sub = periodic_fbm((double)x, (double)z, 16, 2, seed + 777u);
                        size_t pi = (size_t)(sub * (double)n_patch);
                        if (pi >= n_patch) pi = n_patch - 1;
                        t->tiles[idx] = patch_pool[pi];
                    } else {
                        t->tiles[idx] = flat_pool[0];
                    }
                }
            }
            return;
        }
    }

    /* 4. Fallback: color-coherent selection for custom texture sets. */
    double mr[TV_MAX_TEXTURES] = {0}, mg[TV_MAX_TEXTURES] = {0}, mb[TV_MAX_TEXTURES] = {0};
    double luma[TV_MAX_TEXTURES] = {0}, rough[TV_MAX_TEXTURES] = {0}, seam[TV_MAX_TEXTURES] = {0};
    int valid[TV_MAX_TEXTURES] = {0};
    double best_mid = 1e18;
    unsigned char idx_mid = 0;

    for (size_t i = 0; i < count; ++i) {
        if (is_structure_texture(t->texture_names[i])) continue;
        const unsigned char *px = t->textures + i * 4096;
        double sr = 0, sg = 0, sb = 0;
        for (int p = 0; p < 4096; p += 4) {
            unsigned c = px[p];
            sr += t->palette[c * 3 + 0];
            sg += t->palette[c * 3 + 1];
            sb += t->palette[c * 3 + 2];
        }
        mr[i] = sr / 1024.0; mg[i] = sg / 1024.0; mb[i] = sb / 1024.0;
        luma[i] = 0.299 * mr[i] + 0.587 * mg[i] + 0.114 * mb[i];
        for (int p = 0; p < 4096; p += 4) {
            unsigned c = px[p];
            rough[i] += fabs(t->palette[c * 3 + 0] - mr[i])
                      + fabs(t->palette[c * 3 + 1] - mg[i])
                      + fabs(t->palette[c * 3 + 2] - mb[i]);
        }
        rough[i] /= (1024.0 * 3.0);
        for (int k = 0; k < 64; ++k) {
            unsigned cL = px[k * 64 + 0], cR = px[k * 64 + 63];
            unsigned cT = px[0 * 64 + k], cB = px[63 * 64 + k];
            seam[i] += fabs((double)t->palette[cL * 3 + 0] - t->palette[cR * 3 + 0])
                     + fabs((double)t->palette[cL * 3 + 1] - t->palette[cR * 3 + 1])
                     + fabs((double)t->palette[cL * 3 + 2] - t->palette[cR * 3 + 2])
                     + fabs((double)t->palette[cT * 3 + 0] - t->palette[cB * 3 + 0])
                     + fabs((double)t->palette[cT * 3 + 1] - t->palette[cB * 3 + 1])
                     + fabs((double)t->palette[cT * 3 + 2] - t->palette[cB * 3 + 2]);
        }
        seam[i] /= (64.0 * 6.0);
        valid[i] = 1;
        double mid_score = seam[i] * 1.6 + rough[i] * 0.5;
        if (mid_score < best_mid) { best_mid = mid_score; idx_mid = (unsigned char)i; }
    }

    unsigned char idx_low = idx_mid, idx_cliff = idx_mid;
    double best_low = luma[idx_mid], best_cliff = rough[idx_mid];
    for (size_t i = 0; i < count; ++i) {
        if (!valid[i] || i == idx_mid) continue;
        double cdist = (fabs(mr[i] - mr[idx_mid]) + fabs(mg[i] - mg[idx_mid]) + fabs(mb[i] - mb[idx_mid])) / 3.0;
        if (cdist > 36.0 || seam[i] > 28.0) continue;
        if (luma[i] < best_low) { best_low = luma[i]; idx_low = (unsigned char)i; }
        if (rough[i] > best_cliff) { best_cliff = rough[i]; idx_cliff = (unsigned char)i; }
    }

    for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
        for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
            int h = t->heights[z * TV_TERRAIN_SIZE + x];
            int hx = t->heights[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))];
            int hz = t->heights[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x];
            int slope = abs(hx - h) + abs(hz - h);
            t->tiles[z * TV_TERRAIN_SIZE + x] = slope > 16 ? idx_cliff : (h < 54 ? idx_low : idx_mid);
        }
    }
}

static void flatten_rect_plateau(TvTerrain *t, int cx, int cz, int w, int h)
{
    unsigned char base_h;
    if (!t || w <= 0 || h <= 0) return;
    base_h = t->heights[(((cz + h / 2) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE)
                        + ((cx + w / 2) & (TV_TERRAIN_SIZE - 1))];
    for (int dz = 0; dz <= h; ++dz) {
        int pz = (cz + dz) & (TV_TERRAIN_SIZE - 1);
        for (int dx = 0; dx <= w; ++dx) {
            int px = (cx + dx) & (TV_TERRAIN_SIZE - 1);
            t->heights[pz * TV_TERRAIN_SIZE + px] = base_h;
        }
    }
}

static int stamp_grid_structure(TvTerrain *t, int cx, int cz, int w, int h,
                                const char *const *names)
{
    int ids[16];
    if (!t || !names || w <= 0 || h <= 0 || w * h > 16) return 0;
    for (int i = 0; i < w * h; ++i) {
        ids[i] = find_texture_index(t, names[i]);
        if (ids[i] < 0) return 0;
    }
    flatten_rect_plateau(t, cx, cz, w, h);
    for (int dz = 0; dz < h; ++dz) {
        int pz = (cz + dz) & (TV_TERRAIN_SIZE - 1);
        for (int dx = 0; dx < w; ++dx) {
            int px = (cx + dx) & (TV_TERRAIN_SIZE - 1);
            t->tiles[pz * TV_TERRAIN_SIZE + px] = (unsigned char)ids[dz * w + dx];
        }
    }
    return 1;
}

static void stamp_themed_structures(TvTerrain *t, int theme, uint32_t seed)
{
    static const char *const kArcticBase[9] = {
        "ICEBASE1.RAW", "ICEBASE4.RAW", "ICEBASE7.RAW",
        "ICEBASE2.RAW", "ICEBASE5.RAW", "ICEBASE8.RAW",
        "ICEBASE3.RAW", "ICEBASE6.RAW", "ICEBASE9.RAW"
    };
    static const char *const kArcticComp[4] = {
        "COMPAN2.RAW", "COMPAN3.RAW", "COMPAN4.RAW", "COMPAN5.RAW"
    };
    static const char *const kLavaRefine[4] = {
        "REFINE.RAW", "REFINE.RAW", "REFINE.RAW", "REFINE.RAW"
    };
    static const char *const kDesertFort[9] = {
        "FORT-UL.RAW", "FORT-FL1.RAW", "FORT-LL.RAW",
        "FORT-FL3.RAW", "FORT-FL.RAW",  "FORT-FL2.RAW",
        "FORT-UR.RAW", "FORT-FL5.RAW", "FORT-LR.RAW"
    };
    static const char *const kDesertBase[9] = {
        "DESERT1.RAW", "DESERT4.RAW", "DESERT7.RAW",
        "DESERT2.RAW", "DESERT5.RAW", "DESERT8.RAW",
        "DESERT3.RAW", "DESERT6.RAW", "DESERT9.RAW"
    };
    static const char *const kDesertPad[4] = {
        "DESERT5.RAW", "DESERT5.RAW", "DESERT5.RAW", "DESERT5.RAW"
    };
    static const char *const kCanyonBase[9] = {
        "CANBASE0.RAW", "CANBASE3.RAW", "CANBASE6.RAW",
        "CANBASE1.RAW", "CANBASE4.RAW", "CANBASE7.RAW",
        "CANBASE2.RAW", "CANBASE5.RAW", "CANBASE8.RAW"
    };
    static const char *const kCanyonPad[4] = {
        "CANPAD.RAW", "CANPAD.RAW", "CANPAD.RAW", "CANPAD.RAW"
    };
    static const char *const kAlienPad[4] = {
        "AMPAD.RAW", "AMPAD.RAW", "AMPAD.RAW", "AMPAD.RAW"
    };
    static const char *const kAstroBase[4] = {
        "ATBASET1.RAW", "ATBASEB1.RAW", "ATBASET2.RAW", "ATBASEB2.RAW"
    };
    static const char *const kAstroTech[4] = {
        "ASTRAN2.RAW", "ASTRAN2.RAW", "ASTRAN2.RAW", "ASTRAN2.RAW"
    };
    if (!t) return;
    double base_ang = (double)(hash2i(3, 7, seed) % 360) * 0.017453292519943295;
    for (int k = 0; k < 6; ++k) {
        double a = base_ang + (double)k * (6.283185307179586 / 6.0);
        double r = 26.0 + (double)(hash2i(k, 11, seed) % 62);
        int cx = ((int)llround(128.0 + cos(a) * r)) & (TV_TERRAIN_SIZE - 1);
        int cz = ((int)llround(128.0 + sin(a) * r)) & (TV_TERRAIN_SIZE - 1);
        if (theme == 0) {
            if ((k & 1) == 0) stamp_grid_structure(t, cx, cz, 3, 3, kArcticBase);
            else stamp_grid_structure(t, cx, cz, 2, 2, kArcticComp);
        } else if (theme == 1) {
            stamp_grid_structure(t, cx, cz, 2, 2, kLavaRefine);
        } else if (theme == 2) {
            int variant = k % 3;
            if (variant == 0) stamp_grid_structure(t, cx, cz, 3, 3, kDesertFort);
            else if (variant == 1) stamp_grid_structure(t, cx, cz, 3, 3, kDesertBase);
            else stamp_grid_structure(t, cx, cz, 2, 2, kDesertPad);
        } else if (theme == 3) {
            if ((k & 1) == 0) stamp_grid_structure(t, cx, cz, 3, 3, kCanyonBase);
            else stamp_grid_structure(t, cx, cz, 2, 2, kCanyonPad);
        } else if (theme == 4) {
            stamp_grid_structure(t, cx, cz, 2, 2, kAlienPad);
        } else if (theme == 5) {
            if ((k & 1) == 0) stamp_grid_structure(t, cx, cz, 2, 2, kAstroBase);
            else stamp_grid_structure(t, cx, cz, 2, 2, kAstroTech);
        }
    }
}

static void generate_theme_terrain(TvEditor *ed)
{
    uint32_t seed;
    int theme;
    struct { double x, z, r, depth; } craters[8];
    if (!ed || !ed->terrain) return;
    seed = ++ed->gen_seed * 2654435761u + 1337u;
    theme = (ed->theme_index >= 0 && ed->theme_index < (int)SDL_arraysize(kThemes))
        ? ed->theme_index : 0;

    for (int i = 0; i < 8; ++i) {
        craters[i].x = (double)(hash2i(i, 1, seed) % TV_TERRAIN_SIZE);
        craters[i].z = (double)(hash2i(i, 2, seed) % TV_TERRAIN_SIZE);
        craters[i].r = 10.0 + (double)(hash2i(i, 3, seed) % 18);
        craters[i].depth = 0.35 + (double)(hash2i(i, 4, seed) % 45) / 100.0;
    }

    for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
        for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
            double f = periodic_fbm((double)x, (double)z, 20, 4, seed);
            double detail = periodic_fbm((double)x, (double)z, 32, 3, seed + 555u);
            double h_norm = 0.3;

            if (theme == 0) { /* Arctic: smooth plains + sharp icy ridges */
                double ridge = 1.0 - fabs(2.0 * detail - 1.0);
                h_norm = 0.18 + 0.35 * pow(f, 1.5) + 0.42 * ridge * ridge;
            } else if (theme == 1) { /* Lava: volcanic peaks + caldera basins */
                double ridge = 1.0 - fabs(2.0 * f - 1.0);
                h_norm = 0.12 + 0.55 * pow(ridge, 1.8) + 0.25 * detail;
            } else if (theme == 2) { /* Desert: wind-swept dunes */
                double phase = 6.283185307179586 * ((double)x * 8.0 + (double)z * 4.0) / 256.0
                             + f * 3.2;
                double dune = 0.5 + 0.5 * sin(phase);
                h_norm = 0.20 + 0.42 * dune + 0.20 * detail;
            } else if (theme == 3) { /* Canyon: high plateaus + carved gorges */
                double gorge = fabs(2.0 * f - 1.0);
                double plateau = gorge < 0.22 ? (gorge / 0.22) * 0.35 : (0.55 + 0.35 * detail);
                h_norm = 0.12 + 0.78 * plateau;
            } else if (theme == 4) { /* Alien: organic mounds & craters */
                double swirl = 0.5 + 0.5 * sin(f * 9.0 + detail * 4.0);
                h_norm = 0.18 + 0.45 * swirl + 0.28 * detail;
            } else { /* Asteroid: cratered rock */
                h_norm = 0.22 + 0.35 * f + 0.22 * detail;
                for (int c = 0; c < 8; ++c) {
                    double dx = (double)x - craters[c].x;
                    double dz = (double)z - craters[c].z;
                    dx -= floor((dx + 128.0) / 256.0) * 256.0;
                    dz -= floor((dz + 128.0) / 256.0) * 256.0;
                    double d = hypot(dx, dz) / craters[c].r;
                    if (d < 1.35) {
                        if (d < 0.85) h_norm -= craters[c].depth * (1.0 - (d / 0.85) * (d / 0.85));
                        else h_norm += craters[c].depth * 0.35 * (1.0 - fabs(d - 1.0) / 0.35);
                    }
                }
            }
            if (h_norm < 0.06) h_norm = 0.06;
            if (h_norm > 0.92) h_norm = 0.92;
            ed->terrain->heights[z * TV_TERRAIN_SIZE + x] = (unsigned char)llround(h_norm * 240.0);
        }
    }
    {
        int h_min = 255, h_max = 0;
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) {
            int v = ed->terrain->heights[i];
            if (v < h_min) h_min = v;
            if (v > h_max) h_max = v;
        }
        if (h_max > h_min) {
            for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) {
                int v = ed->terrain->heights[i];
                ed->terrain->heights[i] = (unsigned char)(18 + (v - h_min) * (224 - 18) / (h_max - h_min));
            }
        }
    }

    assign_theme_textures(ed->terrain, theme, seed);
    stamp_themed_structures(ed->terrain, theme, seed);
    if (ed->objects) {
        for (size_t i = 0; i < ed->objects->object_count; ++i) {
            TvObject *o = &ed->objects->objects[i];
            const TvObjectDefinition *def = &ed->objects->definitions[o->definition];
            if (!is_flying_enemy_logic(def->logic)) {
                double ox = tv_world_to_map(o->x), oz = tv_world_to_map(o->z);
                flatten_ground_under(ed->terrain, ox, oz, 1);
                o->y = (int32_t)(tv_terrain_height(ed->terrain, ox, oz) * 32.0);
            }
        }
    }
    if (ed->mission) {
        for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
            TvWaypoint *w = &ed->mission->waypoints[i];
            if (w->type == 3) {
                double wx = tv_world_to_map(w->x), wz = tv_world_to_map(w->z);
                flatten_ground_under(ed->terrain, wx, wz, 2);
                w->y = (int32_t)((tv_terrain_height(ed->terrain, wx, wz) + 2.0) * 1048576.0);
            }
        }
    }
    sync_terrain_gpu(ed);
    {
        double min_y = tv_terrain_height(ed->terrain, ed->camera.x, ed->camera.z) + 3.0;
        if (ed->camera.y < min_y) ed->camera.y = min_y;
    }
    push_undo(ed);
    set_status(ed, "Generated themed terrain!");
}

static void reset_flat_terrain(TvEditor *ed)
{
    if (!ed || !ed->terrain) return;
    memset(ed->terrain->heights, 64, TV_TERRAIN_SIZE * TV_TERRAIN_SIZE);
    memset(ed->terrain->tiles, 0, TV_TERRAIN_SIZE * TV_TERRAIN_SIZE);
    if (ed->objects) ed->objects->object_count = 0;
    if (ed->mission) {
        clear_mission_waypoints(ed->mission);
        add_waypoint(ed->mission, 6, 128.0, 2.5, 128.0, "START", -1);
    }
    sync_terrain_gpu(ed);
    clear_undo(ed);
    push_undo(ed);
    set_status(ed, "Flat terrain ready");
}

void tv_editor_bind_level(TvEditor *ed, TvTerrain *terrain, const TvTerrainAtlas *atlas,
                          TvGpuScene *gpu_scene, TvObjects *objects, TvMission *mission,
                          const char *level_name, int reset_camera)
{
    if (!ed) return;
    ed->terrain = terrain;
    ed->atlas = atlas;
    ed->gpu_scene = gpu_scene;
    ed->objects = objects;
    ed->mission = mission;
    if (ed->objects && ed->selected_def >= 0
        && (size_t)ed->selected_def < ed->objects->definition_count
        && (is_dun_model(ed->objects->definitions[ed->selected_def].model)
            || is_boss_definition(&ed->objects->definitions[ed->selected_def])
            || SDL_strcasecmp(ed->objects->definitions[ed->selected_def].model, "CUBE.BIN") == 0)) {
        for (size_t i = 0; i < ed->objects->definition_count; ++i) {
            const TvObjectDefinition *d = &ed->objects->definitions[i];
            if (!is_dun_model(d->model) && !is_boss_definition(d)
                && SDL_strcasecmp(d->model, "CUBE.BIN") != 0) {
                ed->selected_def = (int)i;
                break;
            }
        }
    }
    if (level_name) SDL_strlcpy(ed->active_level, level_name, sizeof(ed->active_level));
    if (ed->loading_custom) {
        ed->loading_custom = 0;
        ed->custom_mod_loaded = 1;
        ed->initialized_flat = 1;
        if (mission && mission->briefing) {
            SDL_strlcpy(ed->briefing_text, mission->briefing, sizeof(ed->briefing_text));
            size_t blen = strlen(ed->briefing_text);
            while (blen > 0 && (ed->briefing_text[blen - 1] == '\n'
                                || ed->briefing_text[blen - 1] == '\r'))
                ed->briefing_text[--blen] = '\0';
        }
        ed->custom_tex_count = 0;
        if (terrain && terrain->textures) {
            for (size_t i = 0; i < terrain->texture_count && ed->custom_tex_count < MAX_CUSTOM_TEX; ++i) {
                const char *tn = tex_base_name(terrain->texture_names[i]);
                if (SDL_strncasecmp(tn, "CUST", 4) == 0
                    || ((tn[0] == 'L' || tn[0] == 'l') && tn[1] >= '0' && tn[1] <= '9'
                        && (strchr(tn, 'C') != NULL || strchr(tn, 'c') != NULL))) {
                    CustomTexEntry *ce = &ed->custom_tex[ed->custom_tex_count++];
                    SDL_strlcpy(ce->name, tn, sizeof(ce->name));
                    SDL_strlcpy(ce->label, tn, sizeof(ce->label));
                    memcpy(ce->pixels, terrain->textures + i * 4096, 4096);
                }
            }
        }
        if (reset_camera && terrain) {
            clear_undo(ed);
            push_undo(ed);
            if (mission && mission->waypoint_count > 0 && mission->waypoints[0].type == 6) {
                ed->camera.x = tv_world_to_map(mission->waypoints[0].x);
                ed->camera.z = tv_world_to_map(mission->waypoints[0].z);
                ed->camera.y = tv_terrain_height(terrain, ed->camera.x, ed->camera.z) + 4.5;
            } else {
                ed->camera.x = 128.0;
                ed->camera.z = 128.0;
                ed->camera.y = tv_terrain_height(terrain, 128.0, 128.0) + 4.5;
            }
            ed->camera.pitch = -0.35;
            ed->camera.near_clip = 0.05;
        }
    } else {
        if (reset_camera) {
            ed->custom_mod_loaded = 0;
            ed->loaded_slot = 0;
            clear_undo(ed);
            push_undo(ed);
            if (terrain) {
                double gh = tv_terrain_height(terrain, 128.0, 128.0);
                ed->camera.x = 128.0;
                ed->camera.z = 128.0;
                ed->camera.y = gh + 4.5;
                if (gh < 5.5 && ed->camera.y > 8.5) ed->camera.y = 8.5;
                ed->camera.pitch = -0.35;
                ed->camera.near_clip = 0.05;
            }
            if ((!ed->initialized_flat || ed->pending_flat_after_theme) && terrain && atlas) {
                ed->initialized_flat = 1;
                ed->pending_flat_after_theme = 0;
                reset_flat_terrain(ed);
                clear_undo(ed);
                push_undo(ed);
                if (terrain) {
                    ed->camera.y = tv_terrain_height(terrain, 128.0, 128.0) + 4.5;
                }
            }
        }
    }
    rebuild_tex_previews(ed);
}

void tv_editor_input_begin(TvEditor *ed)
{
    if (ed) tv_nk_sdl3_input_begin(ed->nk);
}

void tv_editor_input_end(TvEditor *ed)
{
    if (ed) tv_nk_sdl3_input_end(ed->nk);
}

static void mouse_to_drawable(const TvEditor *ed, int mx, int my,
                              double *out_x, double *out_y)
{
    int ww = 0, wh = 0, rw = 0, rh = 0;
    SDL_GetWindowSize(ed->window, &ww, &wh);
    SDL_GetCurrentRenderOutputSize(ed->renderer, &rw, &rh);
    if (ww > 0 && wh > 0 && rw > 0 && rh > 0) {
        *out_x = (double)mx * ((double)rw / (double)ww);
        *out_y = (double)my * ((double)rh / (double)wh);
    } else {
        *out_x = (double)mx;
        *out_y = (double)my;
    }
}

static int raycast_terrain(const TvEditor *ed, int mx, int my,
                           int *out_tx, int *out_tz)
{
    TvFlightProjection view;
    double sx, sy_px;
    double right_d, up_d, forward_d;
    double cy, sy, cp, sp;
    double dx, dy, dz, len, prev_t;
    if (!ed || !ed->terrain) return 0;
    view = tv_flight_projection(&ed->camera);
    if (view.width <= 0 || view.height <= 0 || view.focal <= 0) return 0;
    mouse_to_drawable(ed, mx, my, &sx, &sy_px);

    right_d = (sx - view.width * 0.5) / view.focal;
    up_d = (view.height * 0.5 - sy_px) / view.focal;
    forward_d = 1.0;

    cy = cos(ed->camera.yaw); sy = sin(ed->camera.yaw);
    cp = cos(ed->camera.pitch); sp = sin(ed->camera.pitch);
    /* Inverse of flight.c camera basis:
       forward_horiz = depth * cp - up * sp; dy = depth * sp + up * cp; */
    {
        double f_horiz = forward_d * cp - up_d * sp;
        dy = forward_d * sp + up_d * cp;
        dx = right_d * cy + f_horiz * sy;
        dz = -right_d * sy + f_horiz * cy;
    }
    len = sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-6) return 0;
    dx /= len; dy /= len; dz /= len;

    prev_t = 0.0;
    for (double t = 0.4; t <= 160.0; t += 0.4) {
        double wx = ed->camera.x + dx * t;
        double wy = ed->camera.y + dy * t;
        double wz = ed->camera.z + dz * t;
        double th = tv_terrain_height(ed->terrain, wx, wz);
        if (wy <= th) {
            double mid = 0.5 * (prev_t + t);
            double hx = ed->camera.x + dx * mid;
            double hz = ed->camera.z + dz * mid;
            *out_tx = ((int)floor(hx)) & (TV_TERRAIN_SIZE - 1);
            *out_tz = ((int)floor(hz)) & (TV_TERRAIN_SIZE - 1);
            return 1;
        }
        prev_t = t;
    }
    return 0;
}

static void apply_brush(TvEditor *ed, int tx, int tz, int right_click)
{
    if (!ed || !ed->terrain) return;
    if (ed->mode == TV_EDITOR_MODE_TERRAIN) {
        int r = ed->brush_radius;
        int sum = 0, count = 0;
        if (ed->sculpt_tool == TV_SCULPT_SMOOTH) {
            for (int dz = -r; dz <= r; ++dz) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx * dx + dz * dz > r * r) continue;
                    int px = (tx + dx) & (TV_TERRAIN_SIZE - 1);
                    int pz = (tz + dz) & (TV_TERRAIN_SIZE - 1);
                    sum += ed->terrain->heights[pz * TV_TERRAIN_SIZE + px];
                    ++count;
                }
            }
        }
        int avg = count > 0 ? sum / count : 0;
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                int d2 = dx * dx + dz * dz;
                if (d2 > r * r) continue;
                double falloff = 1.0 - sqrt((double)d2) / (double)(r + 1);
                int px = (tx + dx) & (TV_TERRAIN_SIZE - 1);
                int pz = (tz + dz) & (TV_TERRAIN_SIZE - 1);
                unsigned char *h = &ed->terrain->heights[pz * TV_TERRAIN_SIZE + px];
                int val = *h;
                int delta = (int)llround((double)ed->brush_strength * falloff);
                if (delta < 1) delta = 1;
                if (ed->sculpt_tool == TV_SCULPT_RAISE) val += delta;
                else if (ed->sculpt_tool == TV_SCULPT_LOWER) val -= delta;
                else if (ed->sculpt_tool == TV_SCULPT_SMOOTH) val += (int)((avg - val) * 0.35 * falloff);
                else if (ed->sculpt_tool == TV_SCULPT_FLATTEN) val = ed->flatten_target;
                if (val < 0) val = 0;
                if (val > 255) val = 255;
                *h = (unsigned char)val;
            }
        }
        ed->stroke_dirty = 1;
        sync_terrain_gpu(ed);
    } else if (ed->mode == TV_EDITOR_MODE_TEXTURE) {
        int r = ed->brush_radius / 2;
        unsigned char tile_idx = right_click ? 0 : (unsigned char)ed->selected_texture;
        int flat_struct = !right_click && ed->terrain && tile_idx < ed->terrain->texture_count
            && is_structure_texture(ed->terrain->texture_names[tile_idx])
            && !is_tunnel_mouth_texture(ed->terrain->texture_names[tile_idx]);
        if (flat_struct && !ed->stroke_dirty) {
            ed->struct_paint_height = ed->terrain->heights[(tz & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE
                                                           + (tx & (TV_TERRAIN_SIZE - 1))];
        }
        unsigned char flat_h = (unsigned char)ed->struct_paint_height;
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dz * dz > r * r + 1) continue;
                int px = (tx + dx) & (TV_TERRAIN_SIZE - 1);
                int pz = (tz + dz) & (TV_TERRAIN_SIZE - 1);
                ed->terrain->tiles[pz * TV_TERRAIN_SIZE + px] = tile_idx;
                if (flat_struct) {
                    int px1 = (px + 1) & (TV_TERRAIN_SIZE - 1);
                    int pz1 = (pz + 1) & (TV_TERRAIN_SIZE - 1);
                    ed->terrain->heights[pz * TV_TERRAIN_SIZE + px] = flat_h;
                    ed->terrain->heights[pz * TV_TERRAIN_SIZE + px1] = flat_h;
                    ed->terrain->heights[pz1 * TV_TERRAIN_SIZE + px] = flat_h;
                    ed->terrain->heights[pz1 * TV_TERRAIN_SIZE + px1] = flat_h;
                }
            }
        }
        ed->stroke_dirty = 1;
        sync_terrain_gpu(ed);
    }
}

static int append_object_at(TvObjects *objs, TvTerrain *terrain,
                            size_t def_idx, double wx, double wz)
{
    TvObject *grown, *obj;
    double h;
    if (!objs || !terrain || def_idx >= objs->definition_count) return -1;
    wx -= floor(wx / (double)TV_TERRAIN_SIZE) * (double)TV_TERRAIN_SIZE;
    wz -= floor(wz / (double)TV_TERRAIN_SIZE) * (double)TV_TERRAIN_SIZE;
    int32_t logic = objs->definitions[def_idx].logic;
    if (!is_enemy_logic(logic) || logic == 1 || logic == 3)
        flatten_ground_under(terrain, wx, wz, 1);
    grown = realloc(objs->objects, (objs->object_count + 1) * sizeof(*grown));
    if (!grown) return -1;
    objs->objects = grown;
    size_t obj_idx = objs->object_count++;
    obj = &objs->objects[obj_idx];
    memset(obj, 0, sizeof(*obj));
    obj->definition = (uint32_t)def_idx;
    obj->x = (int32_t)(wx * 1048576.0);
    obj->z = (int32_t)(wz * 1048576.0);
    h = tv_terrain_height(terrain, wx, wz);
    obj->y = (int32_t)(h * 32.0);
    obj->strength = obj->initial_strength = 40;
    return (int)obj_idx;
}

static void place_entity_at(TvEditor *ed, int tx, int tz)
{
    int obj_idx;
    if (!ed || !ed->objects || ed->selected_def < 0
        || (size_t)ed->selected_def >= ed->objects->definition_count
        || is_dun_model(ed->objects->definitions[ed->selected_def].model)) return;
    obj_idx = append_object_at(ed->objects, ed->terrain, (size_t)ed->selected_def,
                               tx + 0.5, tz + 0.5);
    if (obj_idx < 0) return;
    int32_t logic = ed->objects->definitions[ed->selected_def].logic;
    if (!is_enemy_logic(logic) || logic == 1 || logic == 3)
        sync_terrain_gpu(ed);
    if (ed->auto_target && ed->mission) {
        const TvObjectDefinition *def = &ed->objects->definitions[ed->selected_def];
        if (classify_definition(def) == ENT_CAT_TARGETS) {
            double h = tv_terrain_height(ed->terrain, tx + 0.5, tz + 0.5);
            add_waypoint(ed->mission, 0, tx + 0.5, h, tz + 0.5,
                         def->description[0] ? def->description : def->model, (int32_t)obj_idx);
        }
    }
    {
        char msg[64];
        snprintf(msg, sizeof(msg), "Placed %s (%zu total)",
                 ed->objects->definitions[ed->selected_def].model, ed->objects->object_count);
        set_status(ed, msg);
    }
}

static void generate_mission_route(TvEditor *ed)
{
    size_t tgt_defs[64], fallback_tgts[64], pwr_defs[64], enm_defs[64], prop_defs[64];
    size_t n_tgt = 0, n_fb_tgt = 0, n_pwr = 0, n_enm = 0, n_prop = 0;
    uint32_t s;
    double base_ang;
    int placed_tgt = 0, placed_pwr = 0, placed_enm = 0;
    if (!ed || !ed->terrain || !ed->objects || !ed->mission
        || ed->objects->definition_count == 0) return;

    for (size_t i = 0; i < ed->objects->definition_count; ++i) {
        const TvObjectDefinition *d = &ed->objects->definitions[i];
        if (is_dun_model(d->model) || is_boss_definition(d)) continue;
        if (SDL_strcasecmp(d->model, "CUBE.BIN") == 0) continue;
        if (is_theme_standard_target(ed->theme_index, d) && n_tgt < 64) {
            tgt_defs[n_tgt++] = i;
        }
        EntityCategory cat = classify_definition(d);
        if (cat == ENT_CAT_TARGETS && n_fb_tgt < 64) fallback_tgts[n_fb_tgt++] = i;
        else if (cat == ENT_CAT_POWERUPS && n_pwr < 64) pwr_defs[n_pwr++] = i;
        else if (cat == ENT_CAT_ENEMIES && n_enm < 64) enm_defs[n_enm++] = i;
        else if (cat == ENT_CAT_PROPS && n_prop < 64) prop_defs[n_prop++] = i;
    }
    if (n_tgt == 0) {
        for (size_t i = 0; i < n_fb_tgt; ++i) tgt_defs[n_tgt++] = fallback_tgts[i];
    }
    if (n_tgt == 0 && n_enm > 0) tgt_defs[n_tgt++] = enm_defs[0];
    if (n_tgt == 0) return;

    ed->objects->object_count = 0;
    clear_mission_waypoints(ed->mission);
    tv_tunnel_portals_free(&ed->tunnels);
    ed->placing_tunnel = 0;
    ed->placing_dun = 0;

    s = ++ed->gen_seed * 2654435761u + 4242u;
    base_ang = (double)(hash2i(1, 0, s) % 360) * 0.017453292519943295;
    {
        double sy = tv_terrain_height(ed->terrain, 128.0, 128.0) + 4.5;
        add_waypoint(ed->mission, 6, 128.0, sy, 128.0, "START", -1);
    }

    static const double radii[3] = {24.0, 52.0, 82.0};
    static const double ang_off[3] = {0.0, 0.35, -0.25};
    static const int sector_tgts[3] = {1, 2, 2};
    double last_x = 128.0, last_z = 128.0;

    for (int sec = 0; sec < 3; ++sec) {
        double a = base_ang + ang_off[sec];
        double cx = 128.0 + cos(a) * radii[sec];
        double cz = 128.0 + sin(a) * radii[sec];
        if (sec == 1) {
            double nx = 128.0 + cos(a - 0.18) * 38.0;
            double nz = 128.0 + sin(a - 0.18) * 38.0;
            add_waypoint(ed->mission, 2, nx, tv_terrain_height(ed->terrain, nx, nz), nz, "NAV", -1);
        }
        for (int t = 0; t < sector_tgts[sec]; ++t) {
            size_t def_i = tgt_defs[hash2i(sec, t + 10, s) % n_tgt];
            double tx = cx + (t == 0 ? 0.0 : 5.5);
            double tz = cz + (t == 0 ? 0.0 : -4.5);
            int oid = append_object_at(ed->objects, ed->terrain, def_i, tx, tz);
            if (oid >= 0) {
                const TvObjectDefinition *def = &ed->objects->definitions[def_i];
                add_waypoint(ed->mission, 0, tx, tv_terrain_height(ed->terrain, tx, tz), tz,
                             def->description[0] ? def->description : def->model, (int32_t)oid);
                ++placed_tgt;
            }
        }
        if (n_pwr > 0) {
            size_t pdef = pwr_defs[hash2i(sec, 20, s) % n_pwr];
            if (append_object_at(ed->objects, ed->terrain, pdef, cx - 5.0, cz + 4.0) >= 0)
                ++placed_pwr;
        }
        if (n_enm > 0) {
            /* 4 close-in guards inside radar (3.5) and AI wake-up (5.0) radius of the target. */
            for (int e = 0; e < 4; ++e) {
                size_t edef = enm_defs[hash2i(sec, 30 + e, s) % n_enm];
                double ea = a + (double)e * (6.283185307179586 / 4.0) + 0.4;
                double er = 2.6 + (double)(hash2i(sec, 50 + e, s) % 20) * 0.1;
                double ex = cx + cos(ea) * er;
                double ez = cz + sin(ea) * er;
                int oid = append_object_at(ed->objects, ed->terrain, edef, ex, ez);
                if (oid >= 0) {
                    ed->objects->objects[oid].yaw = (int32_t)(hash2i(sec * 7 + e, 91, s) % 65536);
                    ++placed_enm;
                }
            }
            /* 4 corridor patrol interceptors between previous point and this sector. */
            for (int c = 1; c <= 4; ++c) {
                double frac = (double)c / 5.0;
                double ix = last_x + (cx - last_x) * frac + (c & 1 ? 2.2 : -2.2);
                double iz = last_z + (cz - last_z) * frac + (c & 2 ? -2.0 : 2.0);
                if (hypot(ix - 128.0, iz - 128.0) < 8.0) continue;
                size_t edef = enm_defs[hash2i(sec * 5 + c, 61, s) % n_enm];
                int oid = append_object_at(ed->objects, ed->terrain, edef, ix, iz);
                if (oid >= 0) {
                    ed->objects->objects[oid].yaw = (int32_t)(hash2i(sec + c * 11, 77, s) % 65536);
                    ++placed_enm;
                }
            }
        }
        if (n_prop > 0) {
            size_t rdef = prop_defs[hash2i(sec, 40, s) % n_prop];
            append_object_at(ed->objects, ed->terrain, rdef, cx - 9.0, cz - 3.5);
        }
        last_x = cx;
        last_z = cz;
    }

    /* Populate patrolling aircraft & ground defenses densely across the entire 256x256 map (16x16 grid). */
    if (n_enm > 0) {
        for (int gz = 0; gz < 16; ++gz) {
            for (int gx = 0; gx < 16; ++gx) {
                int per_cell = ((gx + gz) & 1) ? 2 : 1;
                for (int k = 0; k < per_cell; ++k) {
                    if (ed->objects->object_count >= 455) break;
                    double ex = gx * 16.0 + 2.0 + (double)(hash2i(gx * 16 + gz, k * 2 + 100, s) % 12);
                    double ez = gz * 16.0 + 2.0 + (double)(hash2i(gx * 16 + gz, k * 2 + 101, s) % 12);
                    double d_spawn = hypot(ex - 128.0, ez - 128.0);
                    if (d_spawn < 8.0) continue;
                    size_t edef = enm_defs[hash2i(gx * 19 + k, gz * 23 + 7, s) % n_enm];
                    int oid = append_object_at(ed->objects, ed->terrain, edef, ex, ez);
                    if (oid >= 0) {
                        ed->objects->objects[oid].yaw =
                            (int32_t)(hash2i(gx + k * 31, gz + 53, s) % 65536);
                        ++placed_enm;
                    }
                }
            }
        }
    }
    if (n_pwr > 0) {
        for (int b = 0; b < 6 && ed->objects->object_count < 470; ++b) {
            double bx = 16.0 + (double)(hash2i(b, 200, s) % 224);
            double bz = 16.0 + (double)(hash2i(b, 201, s) % 224);
            size_t pdef = pwr_defs[hash2i(b, 202, s) % n_pwr];
            if (append_object_at(ed->objects, ed->terrain, pdef, bx, bz) >= 0)
                ++placed_pwr;
        }
    }
    if (n_prop > 0) {
        for (int p = 0; p < 14 && ed->objects->object_count < 485; ++p) {
            double px = 12.0 + (double)(hash2i(p, 300, s) % 232);
            double pz = 12.0 + (double)(hash2i(p, 301, s) % 232);
            size_t rdef = prop_defs[hash2i(p, 302, s) % n_prop];
            append_object_at(ed->objects, ed->terrain, rdef, px, pz);
        }
    }

    {
        double da = base_ang - 0.25;
        double dx = last_x + cos(da) * 20.0;
        double dz = last_z + sin(da) * 20.0;
        dx -= floor(dx / (double)TV_TERRAIN_SIZE) * (double)TV_TERRAIN_SIZE;
        dz -= floor(dz / (double)TV_TERRAIN_SIZE) * (double)TV_TERRAIN_SIZE;
        flatten_ground_under(ed->terrain, dx, dz, 2);
        add_waypoint(ed->mission, 3, dx, tv_terrain_height(ed->terrain, dx, dz) + 2.0, dz, "DUN", -1);
    }
    sync_terrain_gpu(ed);
    {
        char msg[96];
        snprintf(msg, sizeof(msg), "Mission: %d targets, %d powerups, %d enemies + DUN",
                 placed_tgt, placed_pwr, placed_enm);
        set_status(ed, msg);
    }
}

static void remove_entity_near(TvEditor *ed, double wx, double wz)
{
    int best = -1;
    double best_d2 = 2.5 * 2.5;
    if (!ed || !ed->objects || ed->objects->object_count == 0) return;
    for (size_t i = 0; i < ed->objects->object_count; ++i) {
        const TvObject *o = &ed->objects->objects[i];
        double dx = tv_world_to_map(o->x) - wx;
        double dz = tv_world_to_map(o->z) - wz;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        double d2 = dx * dx + dz * dz;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best = (int)i;
        }
    }
    if (best < 0) return;
    {
        const TvObjectDefinition *def = &ed->objects->definitions[ed->objects->objects[best].definition];
        char msg[64];
        snprintf(msg, sizeof(msg), "Removed %s", def->model);
        set_status(ed, msg);
    }
    if ((size_t)best + 1 < ed->objects->object_count) {
        memmove(&ed->objects->objects[best], &ed->objects->objects[best + 1],
                (ed->objects->object_count - (size_t)best - 1) * sizeof(ed->objects->objects[0]));
    }
    --ed->objects->object_count;
    remove_object_from_mission(ed->mission, best);
}

static void paint_tunnel_tile(TvEditor *ed, int tx, int tz, const char *mouth_name)
{
    int tex_idx = find_texture_index(ed ? ed->terrain : NULL, mouth_name);
    if (!ed || !ed->terrain) return;
    if (tex_idx < 0) {
        for (size_t i = 0; i < ed->terrain->texture_count; ++i) {
            if (is_tunnel_mouth_texture(ed->terrain->texture_names[i])) {
                tex_idx = (int)i;
                break;
            }
        }
    }
    if (tex_idx >= 0) {
        int px = tx & (TV_TERRAIN_SIZE - 1);
        int pz = tz & (TV_TERRAIN_SIZE - 1);
        ed->terrain->tiles[pz * TV_TERRAIN_SIZE + px] = (unsigned char)tex_idx;
        sync_terrain_gpu(ed);
    }
}

static void apply_theme_to_portal(const TvEditor *ed, TvTunnelPortal *p)
{
    int idx = (ed && ed->theme_index >= 0 && ed->theme_index < (int)SDL_arraysize(kThemes))
        ? ed->theme_index : 0;
    const ThemePreset *th = &kThemes[idx];
    if (!p) return;
    SDL_strlcpy(p->level, th->tunnel_level, sizeof(p->level));
    SDL_strlcpy(p->entrance_texture, "DBROWN.RAW", sizeof(p->entrance_texture));
    SDL_strlcpy(p->entrance_mouth, th->mouth_tex, sizeof(p->entrance_mouth));
    SDL_strlcpy(p->exit_texture, "DBROWN.RAW", sizeof(p->exit_texture));
    SDL_strlcpy(p->exit_mouth, th->mouth_tex, sizeof(p->exit_mouth));
    p->entrance_mode = 1;
    p->exit_mode = 1;
    p->cave_flag = 0;
}

static int add_linked_tunnel(TvEditor *ed, double in_x, double in_y, double in_z,
                             double out_x, double out_y, double out_z)
{
    TvTunnelPortal *grown;
    TvTunnelPortal *p;
    if (!ed || !ed->mission) return 0;
    in_y = tv_terrain_height(ed->terrain, in_x, in_z);
    out_y = tv_terrain_height(ed->terrain, out_x, out_z);
    grown = realloc(ed->tunnels.portals, (ed->tunnels.count + 1) * sizeof(*grown));
    if (!grown) return 0;
    ed->tunnels.portals = grown;
    p = &ed->tunnels.portals[ed->tunnels.count++];
    memset(p, 0, sizeof(*p));
    apply_theme_to_portal(ed, p);

    p->entrance[0] = (int32_t)(in_x * 1048576.0);
    p->entrance[1] = (int32_t)(in_y * 32.0);
    p->entrance[2] = (int32_t)(in_z * 1048576.0);
    p->exit[0] = (int32_t)(out_x * 1048576.0);
    p->exit[1] = (int32_t)(out_y * 32.0);
    p->exit[2] = (int32_t)(out_z * 1048576.0);

    add_waypoint(ed->mission, 1, in_x, in_y, in_z, "TUNNEL IN", -1);
    if (ed->mission->waypoint_count > 0) {
        TvWaypoint *win = &ed->mission->waypoints[ed->mission->waypoint_count - 1];
        SDL_strlcpy(win->destination, p->level, sizeof(win->destination));
    }
    add_waypoint(ed->mission, 4, out_x, out_y, out_z, "TUNNEL OUT", -1);
    paint_tunnel_tile(ed, (int)floor(in_x), (int)floor(in_z), p->entrance_mouth);
    paint_tunnel_tile(ed, (int)floor(out_x), (int)floor(out_z), p->exit_mouth);
    return 1;
}

int tv_editor_handle_event(TvEditor *ed, const SDL_Event *ev)
{
    struct nk_context *ctx;
    int ui_hovered;
    if (!ed || !ev) return 0;
    ctx = tv_nk_sdl3_context(ed->nk);
    ui_hovered = nk_window_is_any_hovered(ctx);

    tv_nk_sdl3_handle_event(ed->nk, ev);

    if (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP) {
        int down = (ev->type == SDL_EVENT_KEY_DOWN);
        SDL_Keycode key = ev->key.key;
        int ctrl = (ev->key.mod & SDL_KMOD_CTRL) != 0;
        if (down && ctrl && key == SDLK_Z) { apply_undo(ed); return 1; }
        if (down && ctrl && key == SDLK_Y) { apply_redo(ed); return 1; }
        if (down && key == SDLK_ESCAPE) { ed->pending_action = TV_EDITOR_EXIT; return 1; }
        if (!nk_item_is_any_active(ctx)) {
            if (key == SDLK_W || key == SDLK_UP) ed->move_fwd = down;
            else if (key == SDLK_S || key == SDLK_DOWN) ed->move_back = down;
            else if (key == SDLK_A || key == SDLK_LEFT) ed->move_left = down;
            else if (key == SDLK_D || key == SDLK_RIGHT) ed->move_right = down;
            else if (key == SDLK_E || key == SDLK_SPACE) ed->move_up = down;
            else if (key == SDLK_Q || key == SDLK_C) ed->move_down = down;
            else if (key == SDLK_LSHIFT || key == SDLK_RSHIFT) ed->move_fast = down;
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        ed->last_mouse_x = (int)ev->button.x;
        ed->last_mouse_y = (int)ev->button.y;
        ed->has_hit = raycast_terrain(ed, ed->last_mouse_x, ed->last_mouse_y,
                                      &ed->hit_tx, &ed->hit_tz);
        if (ev->button.button == SDL_BUTTON_RIGHT && !ui_hovered) {
            if (ed->mode == TV_EDITOR_MODE_TEXTURE && ed->has_hit) {
                ed->paint_dragging = 1;
                ed->paint_button = SDL_BUTTON_RIGHT;
                ed->stroke_dirty = 0;
                ed->drag_timer = 0.0;
                apply_brush(ed, ed->hit_tx, ed->hit_tz, 1);
            } else {
                ed->rmb_down_x = ed->last_mouse_x;
                ed->rmb_down_y = ed->last_mouse_y;
                ed->look_dragging = 1;
            }
        } else if (ev->button.button == SDL_BUTTON_LEFT && !ui_hovered) {
            if (ed->placing_dun && ed->has_hit && ed->terrain && ed->mission) {
                int had_dun = 0;
                for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
                    if (ed->mission->waypoints[i].type == 3) { had_dun = 1; break; }
                }
                double px = ed->hit_tx + 0.5, pz = ed->hit_tz + 0.5;
                flatten_ground_under(ed->terrain, px, pz, 2);
                sync_terrain_gpu(ed);
                double py = tv_terrain_height(ed->terrain, px, pz) + 2.0;
                add_waypoint(ed->mission, 3, px, py, pz, "DUN", -1);
                ed->placing_dun = 0;
                set_status(ed, had_dun ? "Replaced previous DUN endpoint!" : "DUN endpoint placed!");
            } else if (ed->placing_tunnel == 1 && ed->has_hit && ed->terrain) {
                double px = ed->hit_tx + 0.5, pz = ed->hit_tz + 0.5;
                ed->pending_tunnel_in[0] = px;
                ed->pending_tunnel_in[1] = tv_terrain_height(ed->terrain, px, pz);
                ed->pending_tunnel_in[2] = pz;
                ed->placing_tunnel = 2;
                set_status(ed, "Tunnel Entrance placed! Click map for Exit");
            } else if (ed->placing_tunnel == 2 && ed->has_hit && ed->terrain) {
                double px = ed->hit_tx + 0.5, pz = ed->hit_tz + 0.5;
                double py = tv_terrain_height(ed->terrain, px, pz);
                add_linked_tunnel(ed,
                                  ed->pending_tunnel_in[0], ed->pending_tunnel_in[1], ed->pending_tunnel_in[2],
                                  px, py, pz);
                ed->placing_tunnel = 0;
                set_status(ed, "Tunnel Entrance & Exit linked!");
            } else if (ed->mode == TV_EDITOR_MODE_ENTITIES && ed->has_hit) {
                place_entity_at(ed, ed->hit_tx, ed->hit_tz);
            } else if (ed->has_hit) {
                ed->paint_dragging = 1;
                ed->paint_button = SDL_BUTTON_LEFT;
                ed->stroke_dirty = 0;
                ed->drag_timer = 0.0;
                apply_brush(ed, ed->hit_tx, ed->hit_tz, 0);
            }
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (ev->button.button == SDL_BUTTON_RIGHT) {
            if (ed->look_dragging && ed->mode == TV_EDITOR_MODE_ENTITIES && !ui_hovered
                && abs((int)ev->button.x - ed->rmb_down_x) <= 4
                && abs((int)ev->button.y - ed->rmb_down_y) <= 4) {
                int tx, tz;
                if (raycast_terrain(ed, (int)ev->button.x, (int)ev->button.y, &tx, &tz))
                    remove_entity_near(ed, tx + 0.5, tz + 0.5);
            }
            ed->look_dragging = 0;
        }
        if (ev->button.button == ed->paint_button) {
            ed->paint_dragging = 0;
            if (ed->stroke_dirty) {
                push_undo(ed);
                ed->stroke_dirty = 0;
            }
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_MOTION) {
        int mx = (int)ev->motion.x, my = (int)ev->motion.y;
        if (ed->look_dragging) {
            ed->camera.yaw += (mx - ed->last_mouse_x) * 0.005;
            ed->camera.pitch -= (my - ed->last_mouse_y) * 0.005;
            if (ed->camera.pitch > 1.3) ed->camera.pitch = 1.3;
            if (ed->camera.pitch < -1.3) ed->camera.pitch = -1.3;
        }
        ed->last_mouse_x = mx;
        ed->last_mouse_y = my;
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_WHEEL && !ui_hovered) {
        double cy = cos(ed->camera.yaw), sy = sin(ed->camera.yaw);
        double cp = cos(ed->camera.pitch), sp = sin(ed->camera.pitch);
        double step = ev->wheel.y * 2.5;
        ed->camera.x += sy * cp * step;
        ed->camera.y += sp * step;
        ed->camera.z += cy * cp * step;
        if (ed->terrain) {
            double min_y = tv_terrain_height(ed->terrain, ed->camera.x, ed->camera.z) + 0.4;
            if (ed->camera.y < min_y) ed->camera.y = min_y;
        }
        return 1;
    }
    return 0;
}

TvEditorAction tv_editor_step(TvEditor *ed, double dt, int width, int height)
{
    TvEditorAction action;
    double speed;
    double cy, sy, cp, sp;
    if (!ed) return TV_EDITOR_NONE;
    ed->camera.width = width;
    ed->camera.height = height;
    if (ed->camera.near_clip <= 0.0) ed->camera.near_clip = 0.05;
    if (ed->status_timer > 0.0) {
        ed->status_timer -= dt;
        if (ed->status_timer < 0.0) ed->status_timer = 0.0;
    }
    speed = (ed->move_fast ? 54.0 : 20.0) * dt;
    cy = cos(ed->camera.yaw);
    sy = sin(ed->camera.yaw);
    cp = cos(ed->camera.pitch);
    sp = sin(ed->camera.pitch);
    if (ed->move_fwd) {
        ed->camera.x += sy * cp * speed;
        ed->camera.y += sp * speed;
        ed->camera.z += cy * cp * speed;
    }
    if (ed->move_back) {
        ed->camera.x -= sy * cp * speed;
        ed->camera.y -= sp * speed;
        ed->camera.z -= cy * cp * speed;
    }
    if (ed->move_right) { ed->camera.x += cy * speed; ed->camera.z -= sy * speed; }
    if (ed->move_left) { ed->camera.x -= cy * speed; ed->camera.z += sy * speed; }
    if (ed->move_up) ed->camera.y += speed;
    if (ed->move_down) ed->camera.y -= speed;
    if (ed->terrain) {
        double min_y = tv_terrain_height(ed->terrain, ed->camera.x, ed->camera.z) + 0.4;
        if (ed->camera.y < min_y) ed->camera.y = min_y;
    }

    ed->has_hit = raycast_terrain(ed, ed->last_mouse_x, ed->last_mouse_y,
                                  &ed->hit_tx, &ed->hit_tz);
    if (ed->paint_dragging && ed->has_hit) {
        ed->drag_timer += dt;
        if (ed->drag_timer >= 0.04) {
            ed->drag_timer = 0.0;
            apply_brush(ed, ed->hit_tx, ed->hit_tz, ed->paint_button == SDL_BUTTON_RIGHT);
        }
    }

    action = ed->pending_action;
    ed->pending_action = TV_EDITOR_NONE;
    return action;
}

static int project_world_point(const TvFlightCamera *cam, const TvFlightProjection *view,
                               double wx, double wy, double wz, float *sx, float *sy)
{
    double dx = wx - cam->x;
    double dz = wz - cam->z;
    double dy = wy - cam->y;
    double cy = cos(cam->yaw), s_y = sin(cam->yaw);
    double cp = cos(cam->pitch), sp = sin(cam->pitch);
    double right, forward, up, depth;
    dx -= floor((dx + 128.0) / 256.0) * 256.0;
    dz -= floor((dz + 128.0) / 256.0) * 256.0;
    right = dx * cy - dz * s_y;
    forward = dx * s_y + dz * cy;
    up = dy * cp - forward * sp;
    depth = dy * sp + forward * cp;
    if (depth <= 0.05) return 0;
    *sx = (float)(view->width * 0.5 + right * view->focal / depth);
    *sy = (float)(view->height * 0.5 - up * view->focal / depth);
    return 1;
}

void tv_editor_draw_overlay(const TvEditor *ed, SDL_Renderer *renderer,
                            const TvFlightCamera *camera)
{
    TvFlightProjection view;
    double cx, cz, radius;
    enum { SEGMENTS = 32 };
    float pts_x[SEGMENTS + 1], pts_y[SEGMENTS + 1];
    int pts_ok[SEGMENTS + 1];
    if (!ed || !ed->terrain || !ed->has_hit || !renderer || !camera) return;
    view = tv_flight_projection(camera);
    cx = ed->hit_tx + 0.5;
    cz = ed->hit_tz + 0.5;
    radius = ed->mode == TV_EDITOR_MODE_TERRAIN ? (double)ed->brush_radius
           : ed->mode == TV_EDITOR_MODE_TEXTURE ? (double)(ed->brush_radius / 2) + 0.5
           : 0.7;

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 255, 215, 64, 235);
    for (int i = 0; i <= SEGMENTS; ++i) {
        double a = (double)i * (6.283185307179586 / SEGMENTS);
        double wx = cx + cos(a) * radius;
        double wz = cz + sin(a) * radius;
        double wy = tv_terrain_height(ed->terrain, wx, wz) + 0.04;
        pts_ok[i] = project_world_point(camera, &view, wx, wy, wz, &pts_x[i], &pts_y[i]);
    }
    for (int i = 0; i < SEGMENTS; ++i) {
        if (pts_ok[i] && pts_ok[i + 1])
            SDL_RenderLine(renderer, pts_x[i], pts_y[i], pts_x[i + 1], pts_y[i + 1]);
    }
    /* Center crosshair on the targeted tile. */
    {
        double cy_h = tv_terrain_height(ed->terrain, cx, cz) + 0.05;
        float x0, y0, x1, y1;
        SDL_SetRenderDrawColor(renderer, 80, 240, 255, 240);
        if (project_world_point(camera, &view, cx - 0.35, cy_h, cz, &x0, &y0)
            && project_world_point(camera, &view, cx + 0.35, cy_h, cz, &x1, &y1))
            SDL_RenderLine(renderer, x0, y0, x1, y1);
        if (project_world_point(camera, &view, cx, cy_h, cz - 0.35, &x0, &y0)
            && project_world_point(camera, &view, cx, cy_h, cz + 0.35, &x1, &y1))
            SDL_RenderLine(renderer, x0, y0, x1, y1);
    }
    /* Draw 3D markers for mission targets and waypoints. */
    if (ed->mission) {
        for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
            const TvWaypoint *w = &ed->mission->waypoints[i];
            double wx = tv_world_to_map(w->x), wz = tv_world_to_map(w->z);
            if (w->type == 0 && w->target_count > 0 && ed->objects) {
                int32_t id = w->target_ids[0];
                if (id >= 0 && (size_t)id < ed->objects->object_count) {
                    wx = tv_world_to_map(ed->objects->objects[id].x);
                    wz = tv_world_to_map(ed->objects->objects[id].z);
                }
            }
            double wy = tv_terrain_height(ed->terrain, wx, wz) + 0.15;
            float sx0, sy0, sx1, sy1, sx2, sy2, sx3, sy3;
            if (w->type == 6) SDL_SetRenderDrawColor(renderer, 80, 255, 100, 230);
            else if (w->type == 0 || w->type == 5) SDL_SetRenderDrawColor(renderer, 255, 70, 70, 240);
            else SDL_SetRenderDrawColor(renderer, 80, 220, 255, 230);
            if (project_world_point(camera, &view, wx, wy + 0.6, wz, &sx0, &sy0)
                && project_world_point(camera, &view, wx - 0.35, wy, wz, &sx1, &sy1)
                && project_world_point(camera, &view, wx + 0.35, wy, wz, &sx2, &sy2)
                && project_world_point(camera, &view, wx, wy, wz + 0.35, &sx3, &sy3)) {
                SDL_RenderLine(renderer, sx0, sy0, sx1, sy1);
                SDL_RenderLine(renderer, sx0, sy0, sx2, sy2);
                SDL_RenderLine(renderer, sx0, sy0, sx3, sy3);
                SDL_RenderLine(renderer, sx1, sy1, sx2, sy2);
            }
        }
    }
    /* Draw linked tunnel connections and pending tunnel preview line. */
    SDL_SetRenderDrawColor(renderer, 0, 255, 220, 230);
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        const TvTunnelPortal *p = &ed->tunnels.portals[i];
        double x0 = tv_world_to_map(p->entrance[0]), z0 = tv_world_to_map(p->entrance[2]);
        double x1 = tv_world_to_map(p->exit[0]), z1 = tv_world_to_map(p->exit[2]);
        double y0 = tv_terrain_height(ed->terrain, x0, z0) + 0.35;
        double y1 = tv_terrain_height(ed->terrain, x1, z1) + 0.35;
        float sx0, sy0, sx1, sy1;
        if (project_world_point(camera, &view, x0, y0, z0, &sx0, &sy0)
            && project_world_point(camera, &view, x1, y1, z1, &sx1, &sy1)) {
            SDL_RenderLine(renderer, sx0, sy0, sx1, sy1);
        }
    }
    if (ed->placing_tunnel == 2) {
        double x0 = ed->pending_tunnel_in[0], y0 = ed->pending_tunnel_in[1] + 0.35, z0 = ed->pending_tunnel_in[2];
        double x1 = ed->hit_tx + 0.5, z1 = ed->hit_tz + 0.5;
        double y1 = tv_terrain_height(ed->terrain, x1, z1) + 0.35;
        float sx0, sy0, sx1, sy1;
        SDL_SetRenderDrawColor(renderer, 255, 140, 255, 240);
        if (project_world_point(camera, &view, x0, y0, z0, &sx0, &sy0)
            && project_world_point(camera, &view, x1, y1, z1, &sx1, &sy1)) {
            SDL_RenderLine(renderer, sx0, sy0, sx1, sy1);
        }
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

static void write_u32_le(unsigned char *dst, uint32_t v)
{
    dst[0] = (unsigned char)(v & 0xffu);
    dst[1] = (unsigned char)((v >> 8) & 0xffu);
    dst[2] = (unsigned char)((v >> 16) & 0xffu);
    dst[3] = (unsigned char)((v >> 24) & 0xffu);
}

typedef struct {
    char name[33];
    unsigned char *data;
    size_t size;
} PodWriteEntry;

static int write_pod_archive(const char *out_path, const char *title,
                             const PodWriteEntry *entries, size_t count)
{
    FILE *fp = fopen(out_path, "wb");
    unsigned char header[84];
    uint32_t offset = (uint32_t)(84 + count * 40);
    if (!fp) return 0;
    memset(header, 0, sizeof(header));
    write_u32_le(header, (uint32_t)count);
    SDL_strlcpy((char *)(header + 4), title ? title : "Custom Episode", 64);
    if (fwrite(header, 1, sizeof(header), fp) != sizeof(header)) { fclose(fp); return 0; }
    for (size_t i = 0; i < count; ++i) {
        unsigned char rec[40];
        memset(rec, 0, sizeof(rec));
        SDL_strlcpy((char *)rec, entries[i].name, 32);
        write_u32_le(rec + 32, (uint32_t)entries[i].size);
        write_u32_le(rec + 36, offset);
        if (fwrite(rec, 1, sizeof(rec), fp) != sizeof(rec)) { fclose(fp); return 0; }
        offset += (uint32_t)entries[i].size;
    }
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].size && fwrite(entries[i].data, 1, entries[i].size, fp) != entries[i].size) {
            fclose(fp);
            return 0;
        }
    }
    return fclose(fp) == 0;
}

static unsigned char *read_raw_pod_resource(const char *pod_path, const char *res_name,
                                             size_t *out_size)
{
    TvPod pod = {0};
    const TvPodEntry *entry;
    unsigned char *buf = NULL;
    if (!pod_path || !pod_path[0] || !res_name) return NULL;
    if (!tv_pod_read_raw(pod_path, &pod)) return NULL;
    entry = tv_pod_find(&pod, res_name);
    if (entry && entry->size > 0) {
        buf = malloc(entry->size + 1);
        if (buf && tv_pod_read_entry(pod_path, entry, buf, entry->size)) {
            buf[entry->size] = '\0';
            if (out_size) *out_size = entry->size;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    tv_pod_free(&pod);
    return buf;
}

static size_t split_text_lines(char *buf, char *lines[], size_t max_lines)
{
    size_t count = 0;
    char *p = buf;
    while (p && *p && count < max_lines) {
        lines[count++] = p;
        char *nl = strchr(p, '\n');
        if (!nl) break;
        *nl = '\0';
        size_t len = strlen(p);
        if (len > 0 && p[len - 1] == '\r') p[len - 1] = '\0';
        p = nl + 1;
    }
    return count;
}

/* Finds the byte offset of the `object_count` line in a .DEF file (so we can
   preserve all original definition blocks verbatim and replace only placements). */
static size_t find_def_objects_offset(const char *def_text, size_t size)
{
    /* Walk lines skipping comments/blank lines using the exact structure of objects.c:
       count, then `count` definitions, then `object_count`.
       Simpler & exact: find the last block of N `8-int` placement lines at the end! */
    const char *p = def_text;
    const char *end = def_text + size;
    const char *last_non_placement_end = def_text;
    /* Scan backwards from end across lines that contain 7 commas (8 ints),
       then one preceding integer count line. */
    const char *line_end = end;
    while (line_end > def_text) {
        if (line_end[-1] == '\n') {
            --line_end;
            continue;
        }
        const char *ls = line_end;
        while (ls > def_text && ls[-1] != '\n') --ls;
        size_t llen = (size_t)(line_end - ls);
        while (llen > 0 && (ls[llen - 1] == '\r' || ls[llen - 1] == '\n'
                            || ls[llen - 1] == ' ' || ls[llen - 1] == '\t'))
            --llen;
        if (llen == 0) {
            line_end = ls;
            continue;
        }
        int commas = 0;
        for (size_t i = 0; i < llen; ++i)
            if (ls[i] == ',') ++commas;
        if (commas == 7) {
            line_end = ls;
            continue;
        }
        /* This line should be the integer `object_count`. */
        int all_digits = 1;
        for (size_t i = 0; i < llen; ++i)
            if (ls[i] < '0' || ls[i] > '9') { all_digits = 0; break; }
        if (all_digits) {
            last_non_placement_end = ls;
        }
        break;
    }
    return (size_t)(last_non_placement_end - p);
}

static int entry_name_matches(const char *name, const PodWriteEntry *entries, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (SDL_strcasecmp(name, entries[i].name) == 0) return 1;
    }
    return 0;
}

int tv_editor_build_empty_tunnel(const TvEditor *ed, size_t index, TvTunnel *out_tunnel)
{
    const TvTunnelPortal *p;
    TvTunnel base_tun = {0};
    TvTunnelSegment seg;
    double dx, dz;
    int seg_count;
    if (!ed || !out_tunnel || index >= ed->tunnels.count) return 0;
    memset(out_tunnel, 0, sizeof(*out_tunnel));
    p = &ed->tunnels.portals[index];

    dx = tv_world_to_map(p->exit[0]) - tv_world_to_map(p->entrance[0]);
    dz = tv_world_to_map(p->exit[2]) - tv_world_to_map(p->entrance[2]);
    dx -= floor((dx + 128.0) / 256.0) * 256.0;
    dz -= floor((dz + 128.0) / 256.0) * 256.0;
    seg_count = (int)llround(hypot(dx, dz));
    if (seg_count < 4) seg_count = 4;
    if (seg_count > 90) seg_count = 90;

    if (tv_tunnel_load(ed->pod_path, p->level[0] ? p->level : "ARTIC-T1.LVL", &base_tun)
        && base_tun.count > 0) {
        seg = base_tun.segments[0];
    } else {
        memset(&seg, 0, sizeof(seg));
        seg.x0 = seg.y0 = 4096;
        seg.face_count = 6;
        seg.end_angle = seg.exit_end_angle = 65536;
        seg.start_rx = seg.start_ry = 2048;
        seg.health = 65535;
        seg.light_face = 0;
        seg.light_intensity = 40959;
        seg.ambient = 40960;
        for (int f = 0; f < 6; ++f) seg.faces[f] = 1;
    }
    tv_tunnel_free(&base_tun);

    seg.x1 = seg.x0;
    seg.y1 = seg.y0;
    seg.rotation = 0;
    seg.end_rx = seg.start_rx;
    seg.end_ry = seg.start_ry;
    seg.exit_start_angle = seg.start_angle;
    seg.exit_end_angle = seg.end_angle;
    seg.obstacle = 0;
    seg.obstacle_texture = 0;

    out_tunnel->segments = calloc((size_t)seg_count, sizeof(*out_tunnel->segments));
    if (!out_tunnel->segments) return 0;
    out_tunnel->count = (size_t)seg_count;
    for (int s = 0; s < seg_count; ++s) {
        out_tunnel->segments[s] = seg;
        out_tunnel->segments[s].light_face = (s % 2 == 0) ? seg.light_face : -1;
    }
    return 1;
}

static int build_empty_tunnel_files(const TvEditor *ed, size_t slot, size_t idx,
                                    const TvTunnelPortal *p,
                                    PodWriteEntry *files, size_t *file_count,
                                    unsigned char **owned_bufs, size_t *owned_count,
                                    char out_lvl_short[32])
{
    char tun_tnl_short[32], tun_pup_short[32], tun_def_short[32];
    char base_lvl_res[64], base_def_name[64] = "";
    unsigned char *base_lvl_raw = NULL, *base_def_raw = NULL;
    char *lvl_buf = NULL, *tnl_buf = NULL, *pup_buf = NULL, *def_buf = NULL;
    TvTunnel gen_tun = {0};
    size_t tnl_cap, tnl_pos = 0;

    snprintf(out_lvl_short, 32, "L%zuT%zu.LVL", slot, idx + 1);
    snprintf(tun_tnl_short, sizeof(tun_tnl_short), "L%zuT%zu.TNL", slot, idx + 1);
    snprintf(tun_pup_short, sizeof(tun_pup_short), "L%zuT%zu.PUP", slot, idx + 1);
    snprintf(tun_def_short, sizeof(tun_def_short), "L%zuT%zu.DEF", slot, idx + 1);

    snprintf(base_lvl_res, sizeof(base_lvl_res), "LEVELS\\%s",
             p->level[0] ? p->level : "ARTIC-T1.LVL");
    base_lvl_raw = read_raw_pod_resource(ed->pod_path, base_lvl_res, NULL);
    lvl_buf = malloc(2048);
    if (!lvl_buf) { free(base_lvl_raw); return 0; }
    if (base_lvl_raw) {
        char *lines[64];
        size_t nlines = split_text_lines((char *)base_lvl_raw, lines, 64);
        size_t lpos = 0;
        if (nlines > 12) SDL_strlcpy(base_def_name, lines[12], sizeof(base_def_name));
        for (size_t i = 0; i < nlines && lpos + 96 < 2048; ++i) {
            const char *val = lines[i];
            if (i == 2) val = tun_tnl_short;
            else if (i == 7) val = tun_pup_short;
            else if (i == 12) val = tun_def_short;
            lpos += (size_t)snprintf(lvl_buf + lpos, 2048 - lpos, "%s\r\n", val);
        }
    } else {
        snprintf(lvl_buf, 2048,
                 "1\r\nnull.txt\r\n%s\r\nnull.raw\r\nartic-t1.act\r\n"
                 "artic-t1.tex\r\nartic-t1.qke\r\n%s\r\nartic-t1.ani\r\nartic-t1.tdf\r\n"
                 "null.map\r\nnull.act\r\n%s\r\nnull.nav\r\ntame.mod\r\n"
                 "artic-t1.fog\r\nartic-t1.lte\r\n-46333,-46333,0\r\n32768\r\n"
                 "-46333,-46333,0\r\n32768\r\n255\r\n",
                 tun_tnl_short, tun_pup_short, tun_def_short);
    }
    free(base_lvl_raw);

    if (!tv_editor_build_empty_tunnel(ed, idx, &gen_tun)) {
        free(lvl_buf);
        return 0;
    }

    tnl_cap = 64 + gen_tun.count * 280;
    tnl_buf = malloc(tnl_cap);
    pup_buf = malloc(16);
    if (!tnl_buf || !pup_buf) {
        tv_tunnel_free(&gen_tun);
        free(lvl_buf); free(tnl_buf); free(pup_buf);
        return 0;
    }
    tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos, "%zu\r\n", gen_tun.count);
    for (size_t s = 0; s < gen_tun.count && tnl_pos + 240 < tnl_cap; ++s) {
        const TvTunnelSegment *seg = &gen_tun.segments[s];
        tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos,
                                    "%d,%d,%d,%d,%d\r\n%d,%d,%d\r\n%d,%d\r\n%d,%d\r\n%d,%d\r\n"
                                    "%d\r\n%d\r\n%d\r\n0\r\n0\r\n",
                                    seg->x0, seg->y0, seg->x1, seg->y1, seg->face_count,
                                    seg->start_angle, seg->end_angle, seg->rotation,
                                    seg->start_rx, seg->start_ry,
                                    seg->exit_start_angle, seg->exit_end_angle,
                                    seg->end_rx, seg->end_ry,
                                    seg->health, seg->light_face, seg->missing);
        for (int f = 0; f < seg->face_count; ++f) {
            tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos,
                                        "%d\r\n", seg->faces[f]);
        }
        tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos,
                                    "%d\r\n%d\r\n%d\r\n",
                                    seg->light_mode, seg->light_intensity, seg->ambient);
    }
    tv_tunnel_free(&gen_tun);
    snprintf(pup_buf, 16, "0\r\n");

    if (base_def_name[0]) {
        char def_res[80];
        size_t def_sz = 0;
        snprintf(def_res, sizeof(def_res), "DATA\\%s", base_def_name);
        base_def_raw = read_raw_pod_resource(ed->pod_path, def_res, &def_sz);
        if (base_def_raw && def_sz > 0) {
            size_t hdr_len = find_def_objects_offset((const char *)base_def_raw, def_sz);
            def_buf = malloc(hdr_len + 16);
            if (def_buf) {
                memcpy(def_buf, base_def_raw, hdr_len);
                snprintf(def_buf + hdr_len, 16, "0\r\n");
            }
        }
        free(base_def_raw);
    }
    if (!def_buf) {
        def_buf = malloc(16);
        if (def_buf) snprintf(def_buf, 16, "0\r\n0\r\n");
    }

    owned_bufs[(*owned_count)++] = (unsigned char *)lvl_buf;
    snprintf(files[*file_count].name, sizeof(files[*file_count].name), "LEVELS\\%s", out_lvl_short);
    files[*file_count].data = (unsigned char *)lvl_buf;
    files[(*file_count)++].size = strlen(lvl_buf);

    owned_bufs[(*owned_count)++] = (unsigned char *)tnl_buf;
    snprintf(files[*file_count].name, sizeof(files[*file_count].name), "DATA\\%s", tun_tnl_short);
    files[*file_count].data = (unsigned char *)tnl_buf;
    files[(*file_count)++].size = tnl_pos;

    owned_bufs[(*owned_count)++] = (unsigned char *)pup_buf;
    snprintf(files[*file_count].name, sizeof(files[*file_count].name), "DATA\\%s", tun_pup_short);
    files[*file_count].data = (unsigned char *)pup_buf;
    files[(*file_count)++].size = strlen(pup_buf);

    if (def_buf) {
        owned_bufs[(*owned_count)++] = (unsigned char *)def_buf;
        snprintf(files[*file_count].name, sizeof(files[*file_count].name), "DATA\\%s", tun_def_short);
        files[*file_count].data = (unsigned char *)def_buf;
        files[(*file_count)++].size = strlen(def_buf);
    }
    return 1;
}

static int write_episode_pod(const TvEditor *ed, const char *out_path,
                             const TvModEpisode *append_mod, size_t overwrite_slot)
{
    size_t slot = 1;
    const char *ep_title;
    char lvl_buf[2048], tex_buf[8192], brief_buf[768];
    char *vox_buf = NULL, *def_buf = NULL, *nav_buf = NULL, *tdf_buf = NULL;
    unsigned char *base_lvl_raw = NULL, *base_def_raw = NULL, *base_brief_raw = NULL;
    size_t vox_pos = 0, vox_cap = 0, tex_pos = 0, def_total = 0, nav_pos = 0, nav_cap = 0, tdf_pos = 0, tdf_cap = 0;
    char theme_lvl_res[48], theme_def_name[64] = "", theme_brief_name[64] = "";
    char brief_hdr1[64] = "globe.bin", brief_hdr2[64] = "mark32.raw";
    char brief_short[32], raw_short[32], clr_short[32], tex_short[32], tdf_short[32], def_short[32], nav_short[32], lvl_short[32];
    char res_brief[40], res_lvl[40], res_raw[40], res_clr[40], res_tex[40], res_tdf[40], res_nav[40], res_def[40];
    char custom_names[MAX_CUSTOM_TEX][33];
    PodWriteEntry *files = NULL;
    unsigned char **owned_bufs = NULL;
    size_t file_count = 0, owned_count = 0, new_count = 0;
    TvPod orig_pod = {0};
    int have_orig = 0, ok = 0;
    if (!ed || !ed->terrain || !out_path || !out_path[0]) return 0;

    if (append_mod && append_mod->vox.entry_count > 0) {
        slot = overwrite_slot > 0 ? overwrite_slot : (append_mod->vox.entry_count + 1);
        ep_title = append_mod->title[0] ? append_mod->title : append_mod->vox.title;
        have_orig = tv_pod_read_raw(append_mod->path, &orig_pod);
    } else {
        ep_title = ed->episode_title[0] ? ed->episode_title : "Custom Episode";
    }

    snprintf(lvl_short, sizeof(lvl_short), "LEVEL1-%zu.LVL", slot);
    snprintf(brief_short, sizeof(brief_short), "BRIEF1-%zu.TXT", slot);
    snprintf(raw_short, sizeof(raw_short), "LEVEL1-%zu.RAW", slot);
    snprintf(clr_short, sizeof(clr_short), "LEVEL1-%zu.CLR", slot);
    snprintf(tex_short, sizeof(tex_short), "LEVEL1-%zu.TEX", slot);
    snprintf(tdf_short, sizeof(tdf_short), "LEVEL1-%zu.TDF", slot);
    snprintf(def_short, sizeof(def_short), "LEVEL1-%zu.DEF", slot);
    snprintf(nav_short, sizeof(nav_short), "LEVEL1-%zu.NAV", slot);

    snprintf(res_brief, sizeof(res_brief), "DATA\\%s", brief_short);
    snprintf(res_lvl, sizeof(res_lvl), "LEVELS\\%s", lvl_short);
    snprintf(res_raw, sizeof(res_raw), "DATA\\%s", raw_short);
    snprintf(res_clr, sizeof(res_clr), "DATA\\%s", clr_short);
    snprintf(res_tex, sizeof(res_tex), "DATA\\%s", tex_short);
    snprintf(res_tdf, sizeof(res_tdf), "DATA\\%s", tdf_short);
    snprintf(res_nav, sizeof(res_nav), "DATA\\%s", nav_short);
    snprintf(res_def, sizeof(res_def), "DATA\\%s", def_short);

    snprintf(theme_lvl_res, sizeof(theme_lvl_res), "LEVELS\\%s",
             ed->active_level[0] ? ed->active_level : "ARTIC.LVL");
    base_lvl_raw = read_raw_pod_resource(ed->pod_path, theme_lvl_res, NULL);
    if (!base_lvl_raw && append_mod)
        base_lvl_raw = read_raw_pod_resource(append_mod->path, theme_lvl_res, NULL);
    if (!base_lvl_raw) {
        snprintf(theme_lvl_res, sizeof(theme_lvl_res), "LEVELS\\%s",
                 tv_editor_requested_theme_level(ed));
        base_lvl_raw = read_raw_pod_resource(ed->pod_path, theme_lvl_res, NULL);
    }
    if (base_lvl_raw) {
        char *lines[64];
        size_t nlines = split_text_lines((char *)base_lvl_raw, lines, 64);
        size_t lpos = 0;
        if (nlines > 1) SDL_strlcpy(theme_brief_name, lines[1], sizeof(theme_brief_name));
        if (nlines > 12) SDL_strlcpy(theme_def_name, lines[12], sizeof(theme_def_name));
        for (size_t i = 0; i < nlines && lpos + 96 < sizeof(lvl_buf); ++i) {
            const char *val = lines[i];
            if (i == 1) val = brief_short;
            else if (i == 2) val = raw_short;
            else if (i == 3) val = clr_short;
            else if (i == 5) val = tex_short;
            else if (i == 9 && ed->tunnels.count > 0) val = tdf_short;
            else if (i == 12) val = def_short;
            else if (i == 13) val = nav_short;
            lpos += (size_t)snprintf(lvl_buf + lpos, sizeof(lvl_buf) - lpos, "%s\r\n", val);
        }
    } else {
        snprintf(lvl_buf, sizeof(lvl_buf),
                 "1\r\n%s\r\n%s\r\n%s\r\nARTIC.ACT\r\n"
                 "%s\r\nARTIC.QKE\r\nARTIC.PUP\r\nARTIC.ANI\r\n%s\r\n"
                 "NEWSKY.RAW\r\nSUNSET.ACT\r\n%s\r\n%s\r\nTAME.MOD\r\n"
                 "ARTIC.FOG\r\nARTIC.LTE\r\n0,0,0\r\n32768\r\n0,0,0\r\n32768\r\n255\r\n",
                 brief_short, raw_short, clr_short, tex_short,
                 ed->tunnels.count > 0 ? tdf_short : "ARTIC.TDF",
                 def_short, nav_short);
    }

    if (theme_brief_name[0]) {
        char brief_res[80];
        snprintf(brief_res, sizeof(brief_res), "DATA\\%s", theme_brief_name);
        base_brief_raw = read_raw_pod_resource(ed->pod_path, brief_res, NULL);
        if (!base_brief_raw && append_mod)
            base_brief_raw = read_raw_pod_resource(append_mod->path, brief_res, NULL);
        if (base_brief_raw) {
            char *blines[8];
            size_t nb = split_text_lines((char *)base_brief_raw, blines, 8);
            if (nb >= 1 && blines[0][0]) SDL_strlcpy(brief_hdr1, blines[0], sizeof(brief_hdr1));
            if (nb >= 2 && blines[1][0]) SDL_strlcpy(brief_hdr2, blines[1], sizeof(brief_hdr2));
        }
    }
    snprintf(brief_buf, sizeof(brief_buf), "%s\r\n%s\r\n%s\r\n",
             brief_hdr1, brief_hdr2,
             ed->briefing_text[0] ? ed->briefing_text : "DESTROY ALL TARGETS.");

    size_t existing_vox_count = append_mod ? append_mod->vox.entry_count : 0;
    size_t total_vox = (append_mod && overwrite_slot > 0) ? existing_vox_count : (existing_vox_count + 1);
    vox_cap = 256 + total_vox * 96;
    vox_buf = malloc(vox_cap);
    if (!vox_buf) goto cleanup;
    vox_pos += (size_t)snprintf(vox_buf + vox_pos, vox_cap - vox_pos, "%zu\r\n%s\r\n",
                                total_vox, ep_title);
    for (size_t i = 0; i < existing_vox_count && vox_pos + 96 < vox_cap; ++i) {
        const TvVoxEntry *ve = &append_mod->vox.entries[i];
        vox_pos += (size_t)snprintf(vox_buf + vox_pos, vox_cap - vox_pos,
                                    "%u,%u,%s\r\n", ve->episode, ve->sector, ve->level_name);
    }
    if (!(append_mod && overwrite_slot > 0))
        snprintf(vox_buf + vox_pos, vox_cap - vox_pos, "1,%zu,%s\r\n", slot, lvl_short);

    tex_pos += (size_t)snprintf(tex_buf + tex_pos, sizeof(tex_buf) - tex_pos,
                                "%u\r\n", (unsigned)ed->terrain->texture_count);
    for (size_t i = 0; i < ed->terrain->texture_count && tex_pos + 64 < sizeof(tex_buf); ++i) {
        const char *tname = ed->terrain->texture_names[i];
        char mapped[33];
        if (SDL_strncasecmp(tname, "ART\\", 4) == 0) tname += 4;
        SDL_strlcpy(mapped, tname, sizeof(mapped));
        if (slot > 1) {
            for (int c = 0; c < ed->custom_tex_count && c < MAX_CUSTOM_TEX; ++c) {
                if (SDL_strcasecmp(tname, ed->custom_tex[c].name) == 0) {
                    snprintf(mapped, sizeof(mapped), "L%zuC%02d.RAW", slot, c);
                    break;
                }
            }
        }
        tex_pos += (size_t)snprintf(tex_buf + tex_pos, sizeof(tex_buf) - tex_pos,
                                    "%s\r\n", mapped);
    }

    if (ed->mission && ed->mission->waypoint_count > 0) {
        nav_cap = 128 + ed->mission->waypoint_count * 192;
        nav_buf = malloc(nav_cap);
        if (nav_buf) {
            nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                        "%zu\r\n", ed->mission->waypoint_count);
            size_t nav_tun_idx = 0;
            for (size_t i = 0; i < ed->mission->waypoint_count && nav_pos + 160 < nav_cap; ++i) {
                const TvWaypoint *w = &ed->mission->waypoints[i];
                nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                            "%d\r\n%d,%d,%d\r\n%s\r\n",
                                            w->type, w->x, w->y, w->z,
                                            w->description[0] ? w->description : "POINT");
                if (w->type == 6) {
                    nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                                "%d,%d,%d\r\n", w->pitch, w->roll, w->yaw);
                } else if (w->type == 1) {
                    char dest[32];
                    if (nav_tun_idx < ed->tunnels.count)
                        snprintf(dest, sizeof(dest), "L%zuT%zu.LVL", slot, nav_tun_idx + 1);
                    else
                        SDL_strlcpy(dest, w->destination[0] ? w->destination : "ARTIC-T1.LVL", sizeof(dest));
                    ++nav_tun_idx;
                    nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                                "%s\r\n0,0,0\r\n", dest);
                } else if (w->type == 4) {
                    nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                                "0\r\n0,0,0\r\n");
                } else if (w->type == 0) {
                    nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                                "%zu\r\n", w->target_count);
                    for (size_t j = 0; j < w->target_count && nav_pos + 32 < nav_cap; ++j) {
                        nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                                    "%d\r\n", w->target_ids[j]);
                    }
                }
            }
        }
    } else {
        nav_cap = 128;
        nav_buf = malloc(nav_cap);
        if (nav_buf) {
            nav_pos = (size_t)snprintf(nav_buf, nav_cap, "1\r\n6\r\n%d,%d,%d\r\nSTART\r\n0,0,0\r\n",
                                       (int)(ed->camera.x * 1048576.0),
                                       (int)(ed->camera.y * 1048576.0),
                                       (int)(ed->camera.z * 1048576.0));
        }
    }

    if (theme_def_name[0] && ed->objects) {
        char def_res[80];
        size_t def_size = 0;
        snprintf(def_res, sizeof(def_res), "DATA\\%s", theme_def_name);
        base_def_raw = read_raw_pod_resource(ed->pod_path, def_res, &def_size);
        if (!base_def_raw && append_mod)
            base_def_raw = read_raw_pod_resource(append_mod->path, def_res, &def_size);
        if (base_def_raw && def_size > 0) {
            size_t hdr_len = find_def_objects_offset((const char *)base_def_raw, def_size);
            size_t obj_cap = 64 + ed->objects->object_count * 96;
            def_buf = malloc(hdr_len + obj_cap);
            if (def_buf) {
                memcpy(def_buf, base_def_raw, hdr_len);
                def_total = hdr_len;
                def_total += (size_t)snprintf(def_buf + def_total, obj_cap, "%zu\r\n",
                                              ed->objects->object_count);
                for (size_t i = 0; i < ed->objects->object_count; ++i) {
                    const TvObject *o = &ed->objects->objects[i];
                    def_total += (size_t)snprintf(def_buf + def_total,
                                                  hdr_len + obj_cap - def_total,
                                                  "%u,%d,%d,%d,%d,%d,%d,%d\r\n",
                                                  o->definition, o->strength,
                                                  o->x, o->y, o->z,
                                                  o->pitch, o->roll, o->yaw);
                }
            }
        }
    }

    size_t owned_cap = ed->tunnels.count * 4 + (have_orig ? orig_pod.entry_count : 0);
    size_t max_entries = 11 + MAX_CUSTOM_TEX + ed->tunnels.count * 4 + (have_orig ? orig_pod.entry_count : 0);
    files = calloc(max_entries, sizeof(*files));
    if (owned_cap > 0)
        owned_bufs = calloc(owned_cap, sizeof(*owned_bufs));
    if (!files || (owned_cap > 0 && !owned_bufs))
        goto cleanup;

    if (ed->tunnels.count > 0) {
        tdf_cap = 64 + ed->tunnels.count * 256;
        tdf_buf = malloc(tdf_cap);
        if (tdf_buf) {
            tdf_pos += (size_t)snprintf(tdf_buf + tdf_pos, tdf_cap - tdf_pos,
                                        "%zu\r\n", ed->tunnels.count);
            for (size_t i = 0; i < ed->tunnels.count && tdf_pos + 220 < tdf_cap; ++i) {
                const TvTunnelPortal *p = &ed->tunnels.portals[i];
                char gen_lvl[32];
                build_empty_tunnel_files(ed, slot, i, p, files, &file_count,
                                         owned_bufs, &owned_count, gen_lvl);
                tdf_pos += (size_t)snprintf(tdf_buf + tdf_pos, tdf_cap - tdf_pos,
                                            "%s\r\n%d,%d,%d\r\n%d,%d,%d\r\n"
                                            "%d\r\n%s\r\n%s\r\n%d\r\n%s\r\n%s\r\n%d\r\n",
                                            gen_lvl,
                                            p->entrance[0], p->entrance[1], p->entrance[2],
                                            p->exit[0], p->exit[1], p->exit[2],
                                            p->entrance_mode, p->entrance_texture, p->entrance_mouth,
                                            p->exit_mode, p->exit_texture, p->exit_mouth,
                                            p->cave_flag);
            }
        }
    }

    SDL_strlcpy(files[file_count].name, "DATA\\CUSTOM.VOX", sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)vox_buf;
    files[file_count++].size = strlen(vox_buf);

    SDL_strlcpy(files[file_count].name, res_brief, sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)brief_buf;
    files[file_count++].size = strlen(brief_buf);

    SDL_strlcpy(files[file_count].name, res_lvl, sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)lvl_buf;
    files[file_count++].size = strlen(lvl_buf);

    SDL_strlcpy(files[file_count].name, res_raw, sizeof(files[file_count].name));
    files[file_count].data = ed->terrain->heights;
    files[file_count++].size = TV_TERRAIN_SIZE * TV_TERRAIN_SIZE;

    SDL_strlcpy(files[file_count].name, res_clr, sizeof(files[file_count].name));
    files[file_count].data = ed->terrain->tiles;
    files[file_count++].size = TV_TERRAIN_SIZE * TV_TERRAIN_SIZE;

    SDL_strlcpy(files[file_count].name, res_tex, sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)tex_buf;
    files[file_count++].size = tex_pos;

    if (nav_buf && nav_pos > 0) {
        SDL_strlcpy(files[file_count].name, res_nav, sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)nav_buf;
        files[file_count++].size = nav_pos;
    }
    if (def_buf && def_total > 0) {
        SDL_strlcpy(files[file_count].name, res_def, sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)def_buf;
        files[file_count++].size = def_total;
    }
    if (tdf_buf && tdf_pos > 0) {
        SDL_strlcpy(files[file_count].name, res_tdf, sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)tdf_buf;
        files[file_count++].size = tdf_pos;
    }

    /* Pack only user-supplied custom 64x64 textures (never original game assets). */
    for (int i = 0; i < ed->custom_tex_count && i < MAX_CUSTOM_TEX; ++i) {
        if (slot > 1)
            snprintf(custom_names[i], sizeof(custom_names[i]), "ART\\L%zuC%02d.RAW", slot, i);
        else
            snprintf(custom_names[i], sizeof(custom_names[i]), "ART\\%s", ed->custom_tex[i].name);
        SDL_strlcpy(files[file_count].name, custom_names[i], sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)ed->custom_tex[i].pixels;
        files[file_count++].size = 4096;
    }

    new_count = file_count;
    if (have_orig) {
        for (size_t i = 0; i < orig_pod.entry_count; ++i) {
            const TvPodEntry *oe = &orig_pod.entries[i];
            if (entry_name_matches(oe->name, files, new_count))
                continue;
            unsigned char *buf = oe->size > 0 ? malloc(oe->size) : NULL;
            if (oe->size > 0 && (!buf || !tv_pod_read_entry(append_mod->path, oe, buf, oe->size))) {
                free(buf);
                goto cleanup;
            }
            if (buf) owned_bufs[owned_count++] = buf;
            SDL_strlcpy(files[file_count].name, oe->name, sizeof(files[file_count].name));
            files[file_count].data = buf;
            files[file_count++].size = oe->size;
        }
        tv_pod_free(&orig_pod);
        have_orig = 0;
    }

    ok = write_pod_archive(out_path, ep_title, files, file_count);

cleanup:
    if (have_orig) tv_pod_free(&orig_pod);
    for (size_t i = 0; i < owned_count; ++i) free(owned_bufs[i]);
    free(owned_bufs);
    free(files);
    free(vox_buf);
    free(tdf_buf);
    free(nav_buf);
    free(def_buf);
    free(base_def_raw);
    free(base_lvl_raw);
    free(base_brief_raw);
    return ok;
}

int tv_editor_write_pod(const TvEditor *ed, const char *out_path)
{
    return write_episode_pod(ed, out_path, NULL, 0);
}

static unsigned char quantize_rgb(const unsigned char palette[768],
                                  unsigned char r, unsigned char g, unsigned char b)
{
    int best = 0;
    int best_dist = 0x7fffffff;
    for (int i = 0; i < 256; ++i) {
        int dr = (int)r - (int)palette[i * 3 + 0];
        int dg = (int)g - (int)palette[i * 3 + 1];
        int db = (int)b - (int)palette[i * 3 + 2];
        int dist = dr * dr + dg * dg + db * db;
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return (unsigned char)best;
}

static SDL_Surface *load_png_file(const char *path)
{
    png_image img;
    memset(&img, 0, sizeof(img));
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&img, path)) return NULL;
    img.format = PNG_FORMAT_RGBA;
    SDL_Surface *surf = SDL_CreateSurface((int)img.width, (int)img.height, SDL_PIXELFORMAT_RGBA32);
    if (!surf) {
        png_image_free(&img);
        return NULL;
    }
    if (!png_image_finish_read(&img, NULL, surf->pixels, surf->pitch, NULL)) {
        SDL_DestroySurface(surf);
        return NULL;
    }
    return surf;
}

static int ends_with_ci_ed(const char *s, const char *suf)
{
    size_t sl = strlen(s), sufl = strlen(suf);
    return sl >= sufl && SDL_strcasecmp(s + sl - sufl, suf) == 0;
}

static SDL_EnumerationResult SDLCALL load_custom_tex_cb(void *userdata, const char *dirname,
                                                        const char *fname)
{
    TvEditor *ed = (TvEditor *)userdata;
    char full[640];
    SDL_Surface *surf = NULL;
    if (!ed || !ed->terrain || !fname || ed->custom_tex_count >= MAX_CUSTOM_TEX)
        return SDL_ENUM_CONTINUE;
    if (ed->terrain->texture_count >= TV_MAX_TEXTURES) return SDL_ENUM_SUCCESS;
    snprintf(full, sizeof(full), "%s/%s", dirname, fname);
    if (ends_with_ci_ed(fname, ".png"))
        surf = load_png_file(full);
    else if (ends_with_ci_ed(fname, ".bmp"))
        surf = SDL_LoadBMP(full);
    else
        return SDL_ENUM_CONTINUE;
    if (!surf) return SDL_ENUM_CONTINUE;

    SDL_Surface *scaled = (surf->w == 64 && surf->h == 64 && surf->format == SDL_PIXELFORMAT_RGBA32)
        ? surf : SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    if (scaled != surf) {
        SDL_Surface *rgba = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(surf);
        if (!rgba || !SDL_BlitSurfaceScaled(rgba, NULL, scaled, NULL, SDL_SCALEMODE_LINEAR)) {
            SDL_DestroySurface(rgba);
            SDL_DestroySurface(scaled);
            return SDL_ENUM_CONTINUE;
        }
        SDL_DestroySurface(rgba);
    }

    size_t slot = ed->terrain->texture_count;
    unsigned char *grown = realloc(ed->terrain->textures, (slot + 1) * 4096);
    if (!grown) {
        SDL_DestroySurface(scaled);
        return SDL_ENUM_FAILURE;
    }
    ed->terrain->textures = grown;
    CustomTexEntry *ce = &ed->custom_tex[ed->custom_tex_count];
    snprintf(ce->name, sizeof(ce->name), "CUST%02d.RAW", ed->custom_tex_count);
    SDL_strlcpy(ce->label, fname, sizeof(ce->label));
    for (int y = 0; y < 64; ++y) {
        const unsigned char *row = (const unsigned char *)scaled->pixels + (size_t)y * scaled->pitch;
        for (int x = 0; x < 64; ++x) {
            unsigned char idx = quantize_rgb(ed->terrain->palette,
                                             row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2]);
            ce->pixels[y * 64 + x] = idx;
            ed->terrain->textures[slot * 4096 + y * 64 + x] = idx;
        }
    }
    SDL_DestroySurface(scaled);
    snprintf(ed->terrain->texture_names[slot], sizeof(ed->terrain->texture_names[slot]),
             "ART\\%s", ce->name);
    ed->terrain->texture_count = slot + 1;
    ed->selected_texture = (int)slot;
    ++ed->custom_tex_count;
    return SDL_ENUM_CONTINUE;
}

static void SDLCALL custom_tex_folder_cb(void *userdata, const char *const *filelist, int filter)
{
    TvEditor *ed = (TvEditor *)userdata;
    int added;
    (void)filter;
    if (!ed || !filelist || !filelist[0]) return;
    added = load_textures_from_folder(ed, filelist[0], 0);
    if (added > 0) {
        ed->pending_action = TV_EDITOR_REBUILD_ATLAS;
        char msg[96];
        snprintf(msg, sizeof(msg), "Loaded %d custom 64x64 textures!", added);
        set_status(ed, msg);
    } else {
        set_status(ed, "No .png/.bmp files found in folder");
    }
}

static void SDLCALL export_dialog_cb(void *userdata, const char *const *filelist, int filter)
{
    TvEditor *ed = (TvEditor *)userdata;
    (void)filter;
    if (!ed || !filelist || !filelist[0]) return;
    if (tv_editor_write_pod(ed, filelist[0]))
        set_status(ed, "Exported .pod archive!");
    else
        set_status(ed, "Export failed!");
}

void tv_editor_draw_ui(TvEditor *ed, SDL_Renderer *renderer)
{
    struct nk_context *ctx;
    if (!ed || !renderer) return;
    ctx = tv_nk_sdl3_context(ed->nk);

    if (nk_begin(ctx, "Level Editor", nk_rect(12, 12, 330, 580),
                 NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_SCALABLE | NK_WINDOW_TITLE)) {
        nk_layout_row_dynamic(ctx, 24, 3);
        if (nk_button_label(ctx, "Terrain")) ed->mode = TV_EDITOR_MODE_TERRAIN;
        if (nk_button_label(ctx, "Texture")) ed->mode = TV_EDITOR_MODE_TEXTURE;
        if (nk_button_label(ctx, "Entity")) ed->mode = TV_EDITOR_MODE_ENTITIES;
        if (nk_button_label(ctx, "Mission")) ed->mode = TV_EDITOR_MODE_TARGETS;
        if (nk_button_label(ctx, "Episode")) {
            ed->mode = TV_EDITOR_MODE_EPISODE;
            refresh_existing_mods(ed);
        }
        if (nk_button_label(ctx, "Load")) {
            ed->mode = TV_EDITOR_MODE_LOAD;
            refresh_existing_mods(ed);
        }

        nk_layout_row_dynamic(ctx, 22, 2);
        if (nk_button_label(ctx, "Undo (Ctrl+Z)")) apply_undo(ed);
        if (nk_button_label(ctx, "Redo (Ctrl+Y)")) apply_redo(ed);

        if (ed->mode == TV_EDITOR_MODE_TERRAIN) {
            nk_layout_row_dynamic(ctx, 20, 1);
            nk_label(ctx, "Planet Theme Preset:", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 22, 3);
            for (int i = 0; i < (int)SDL_arraysize(kThemes); ++i) {
                if (nk_button_label(ctx, kThemes[i].label))
                    ed->confirm_theme_index = i;
            }
            if (ed->confirm_theme_index >= 0
                && ed->confirm_theme_index < (int)SDL_arraysize(kThemes)) {
                char msg[128];
                snprintf(msg, sizeof(msg), "Switch to %s & create new flat terrain?",
                         kThemes[ed->confirm_theme_index].label);
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label_colored(ctx, msg, NK_TEXT_LEFT, nk_rgb(255, 200, 70));
                nk_layout_row_dynamic(ctx, 24, 2);
                if (nk_button_label(ctx, "Confirm")) {
                    ed->theme_index = ed->confirm_theme_index;
                    ed->confirm_theme_index = -1;
                    ed->pending_flat_after_theme = 1;
                    for (size_t t = 0; t < ed->tunnels.count; ++t)
                        apply_theme_to_portal(ed, &ed->tunnels.portals[t]);
                    ed->pending_action = TV_EDITOR_SWITCH_THEME;
                }
                if (nk_button_label(ctx, "Cancel"))
                    ed->confirm_theme_index = -1;
            }
            nk_layout_row_dynamic(ctx, 24, 2);
            if (nk_option_label(ctx, "Raise", ed->sculpt_tool == TV_SCULPT_RAISE))
                ed->sculpt_tool = TV_SCULPT_RAISE;
            if (nk_option_label(ctx, "Lower", ed->sculpt_tool == TV_SCULPT_LOWER))
                ed->sculpt_tool = TV_SCULPT_LOWER;
            if (nk_option_label(ctx, "Smooth", ed->sculpt_tool == TV_SCULPT_SMOOTH))
                ed->sculpt_tool = TV_SCULPT_SMOOTH;
            if (nk_option_label(ctx, "Flatten", ed->sculpt_tool == TV_SCULPT_FLATTEN))
                ed->sculpt_tool = TV_SCULPT_FLATTEN;

            nk_layout_row_dynamic(ctx, 24, 2);
            if (nk_button_label(ctx, "New Flat Terrain"))
                reset_flat_terrain(ed);
            if (nk_button_label(ctx, "Generate Terrain"))
                generate_theme_terrain(ed);
            nk_layout_row_dynamic(ctx, 25, 1);
            nk_property_int(ctx, "Brush Radius:", 1, &ed->brush_radius, 16, 1, 0.2f);
            nk_property_int(ctx, "Brush Strength:", 1, &ed->brush_strength, 32, 1, 0.2f);
            if (ed->sculpt_tool == TV_SCULPT_FLATTEN)
                nk_property_int(ctx, "Target Height:", 0, &ed->flatten_target, 255, 1, 1.0f);
        } else if (ed->mode == TV_EDITOR_MODE_TEXTURE && ed->terrain) {
            nk_layout_row_dynamic(ctx, 25, 1);
            nk_property_int(ctx, "Brush Radius:", 1, &ed->brush_radius, 16, 1, 0.2f);
            nk_layout_row_dynamic(ctx, 24, 2);
            if (nk_button_label(ctx, "+ assets/textures")) {
                int added = load_textures_from_folder(ed, "assets/textures", 0);
                if (added == 0) added = load_textures_from_folder(ed, "../assets/textures", 0);
                if (added > 0) {
                    ed->pending_action = TV_EDITOR_REBUILD_ATLAS;
                    set_status(ed, "Added assets/textures!");
                }
            }
            if (nk_button_label(ctx, "Load Folder..."))
                SDL_ShowOpenFolderDialog(custom_tex_folder_cb, ed, ed->window, NULL, false);
            {
                const char *cur_name = (ed->selected_texture >= 0
                    && (size_t)ed->selected_texture < ed->terrain->texture_count)
                    ? ed->terrain->texture_names[ed->selected_texture] : "";
                for (int c = 0; c < ed->custom_tex_count; ++c) {
                    if (strcmp(ed->custom_tex[c].name, cur_name) == 0 && ed->custom_tex[c].label[0]) {
                        cur_name = ed->custom_tex[c].label;
                        break;
                    }
                }
                char info[96];
                snprintf(info, sizeof(info), "#%d: %s", ed->selected_texture, cur_name);
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label(ctx, info, NK_TEXT_LEFT);
            }
            nk_layout_row_dynamic(ctx, 230, 1);
            if (nk_group_begin(ctx, "Textures", NK_WINDOW_BORDER)) {
                struct nk_style_button sel_style = ctx->style.button;
                sel_style.border = 2.0f;
                sel_style.border_color = nk_rgb(255, 180, 40);
                sel_style.normal = nk_style_item_color(nk_rgb(90, 60, 20));
                sel_style.hover = nk_style_item_color(nk_rgb(110, 75, 25));
                nk_layout_row_dynamic(ctx, 72, 3);
                for (size_t i = 0; i < ed->terrain->texture_count; ++i) {
                    if (is_tunnel_mouth_texture(ed->terrain->texture_names[i]))
                        continue;
                    const struct nk_style_button *st = (ed->selected_texture == (int)i)
                        ? &sel_style : &ctx->style.button;
                    if (i < ed->tex_preview_count && ed->tex_previews[i]) {
                        if (nk_button_image_styled(ctx, st, nk_image_ptr(ed->tex_previews[i])))
                            ed->selected_texture = (int)i;
                    } else {
                        char num[16];
                        snprintf(num, sizeof(num), "%zu", i);
                        if (nk_button_label_styled(ctx, st, num))
                            ed->selected_texture = (int)i;
                    }
                }
                nk_group_end(ctx);
            }
            nk_layout_row_dynamic(ctx, 18, 1);
            nk_label(ctx, "LMB: Paint | RMB: Reset tile 0", NK_TEXT_LEFT);
        } else if (ed->mode == TV_EDITOR_MODE_ENTITIES && ed->objects) {
            nk_layout_row_dynamic(ctx, 22, 5);
            if (nk_option_label(ctx, "All", ed->entity_cat == ENT_CAT_ALL))
                ed->entity_cat = ENT_CAT_ALL;
            if (nk_option_label(ctx, "Targets", ed->entity_cat == ENT_CAT_TARGETS))
                ed->entity_cat = ENT_CAT_TARGETS;
            if (nk_option_label(ctx, "Powerup", ed->entity_cat == ENT_CAT_POWERUPS))
                ed->entity_cat = ENT_CAT_POWERUPS;
            if (nk_option_label(ctx, "Enemies", ed->entity_cat == ENT_CAT_ENEMIES))
                ed->entity_cat = ENT_CAT_ENEMIES;
            if (nk_option_label(ctx, "Props", ed->entity_cat == ENT_CAT_PROPS))
                ed->entity_cat = ENT_CAT_PROPS;

            nk_layout_row_dynamic(ctx, 20, 1);
            nk_checkbox_label(ctx, "Auto-target (Targets only)", &ed->auto_target);

            nk_layout_row_dynamic(ctx, 22, 2);
            if (nk_button_label(ctx, "Undo Entity") && ed->objects->object_count > 0) {
                int32_t removed = (int32_t)(--ed->objects->object_count);
                remove_object_from_mission(ed->mission, removed);
                set_status(ed, "Removed last entity");
            }
            if (nk_button_label(ctx, "Clear Entities")) {
                ed->objects->object_count = 0;
                if (ed->mission) {
                    clear_mission_waypoints(ed->mission);
                    add_waypoint(ed->mission, 6, ed->camera.x, ed->camera.y, ed->camera.z, "START", -1);
                }
                set_status(ed, "Cleared all entities");
            }
            nk_layout_row_dynamic(ctx, 20, 1);
            nk_label(ctx, "LMB: Place | RMB click: Remove", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 210, 1);
            if (nk_group_begin(ctx, "Definitions", NK_WINDOW_BORDER)) {
                nk_layout_row_dynamic(ctx, 22, 1);
                for (size_t i = 0; i < ed->objects->definition_count; ++i) {
                    char label[112];
                    const TvObjectDefinition *d = &ed->objects->definitions[i];
                    if (is_dun_model(d->model) || is_boss_definition(d)
                        || SDL_strcasecmp(d->model, "CUBE.BIN") == 0)
                        continue;
                    EntityCategory cat = classify_definition(d);
                    if (ed->entity_cat != ENT_CAT_ALL && cat != ed->entity_cat)
                        continue;
                    const char *ctag = cat == ENT_CAT_ENEMIES ? "ENM"
                                     : cat == ENT_CAT_POWERUPS ? "PWR"
                                     : cat == ENT_CAT_PROPS ? "PRP" : "TGT";
                    int sel = (ed->selected_def == (int)i);
                    snprintf(label, sizeof(label), "[%s] %s (%s)", ctag, d->model,
                             d->description[0] ? d->description : "obj");
                    if (nk_selectable_label(ctx, label, NK_TEXT_LEFT, &sel))
                        ed->selected_def = (int)i;
                }
                nk_group_end(ctx);
            }
        } else if (ed->mode == TV_EDITOR_MODE_TARGETS && ed->mission && ed->objects) {
            nk_layout_row_dynamic(ctx, 24, 1);
            if (nk_button_label(ctx, "Generate Mission"))
                generate_mission_route(ed);
            nk_layout_row_dynamic(ctx, 24, 4);
            if (nk_button_label(ctx, "Spawn")) {
                if (ed->mission->waypoint_count > 0 && ed->mission->waypoints[0].type == 6) {
                    ed->mission->waypoints[0].x = (int32_t)(ed->camera.x * 1048576.0);
                    ed->mission->waypoints[0].y = (int32_t)(ed->camera.y * 1048576.0);
                    ed->mission->waypoints[0].z = (int32_t)(ed->camera.z * 1048576.0);
                } else {
                    add_waypoint(ed->mission, 6, ed->camera.x, ed->camera.y, ed->camera.z, "START", -1);
                }
                set_status(ed, "Spawn set to camera");
            }
            if (nk_button_label(ctx, "+ Nav")) {
                double px = ed->has_hit ? ed->hit_tx + 0.5 : ed->camera.x;
                double pz = ed->has_hit ? ed->hit_tz + 0.5 : ed->camera.z;
                add_waypoint(ed->mission, 2, px, tv_terrain_height(ed->terrain, px, pz), pz, "NAV", -1);
                set_status(ed, "Added nav checkpoint");
            }
            if (nk_button_label(ctx, ed->placing_dun ? "Cancel DUN" : "Add DUN")) {
                if (ed->placing_dun) {
                    ed->placing_dun = 0;
                    set_status(ed, "Cancelled DUN placement");
                } else {
                    ed->placing_tunnel = 0;
                    ed->placing_dun = 1;
                    set_status(ed, "Click map to place DUN endpoint");
                }
            }
            if (nk_button_label(ctx, ed->placing_tunnel ? "Cancel" : "+ Tunnel")) {
                if (ed->placing_tunnel) {
                    ed->placing_tunnel = 0;
                    set_status(ed, "Cancelled tunnel placement");
                } else {
                    ed->placing_dun = 0;
                    ed->placing_tunnel = 1;
                    set_status(ed, "Click map to place Tunnel Entrance");
                }
            }
            if (ed->placing_dun) {
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label_colored(ctx, "Click map to place DUN (endpoint)",
                                 NK_TEXT_LEFT, nk_rgb(255, 160, 255));
            } else if (ed->placing_tunnel > 0) {
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label_colored(ctx,
                                 ed->placing_tunnel == 1
                                     ? "STEP 1/2: Click map for Tunnel Entrance"
                                     : "STEP 2/2: Click map for Tunnel Exit!",
                                 NK_TEXT_LEFT, nk_rgb(0, 240, 255));
            }
            nk_layout_row_dynamic(ctx, 18, 1);
            nk_label(ctx, "Placed Objects (click to make target):", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 115, 1);
            if (nk_group_begin(ctx, "PlacedObjs", NK_WINDOW_BORDER)) {
                nk_layout_row_dynamic(ctx, 22, 1);
                for (size_t i = 0; i < ed->objects->object_count; ++i) {
                    const TvObject *o = &ed->objects->objects[i];
                    const TvObjectDefinition *d = &ed->objects->definitions[o->definition];
                    int is_t = object_is_target(ed->mission, (int32_t)i);
                    char label[96];
                    snprintf(label, sizeof(label), "%s#%zu: %s",
                             is_t ? "[T] " : "+ ", i, d->model);
                    if (nk_button_label(ctx, label) && !is_t) {
                        double ox = tv_world_to_map(o->x), oz = tv_world_to_map(o->z);
                        add_waypoint(ed->mission, 0, ox, tv_terrain_height(ed->terrain, ox, oz), oz,
                                     d->description[0] ? d->description : d->model, (int32_t)i);
                        set_status(ed, "Added mission target");
                    }
                }
                nk_group_end(ctx);
            }
            nk_layout_row_dynamic(ctx, 18, 1);
            nk_label(ctx, "Mission Route (click to remove):", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 115, 1);
            if (nk_group_begin(ctx, "Waypoints", NK_WINDOW_BORDER)) {
                nk_layout_row_dynamic(ctx, 22, 1);
                for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
                    const TvWaypoint *w = &ed->mission->waypoints[i];
                    const char *tag = w->type == 6 ? "START" : w->type == 0 ? "TARGET"
                        : w->type == 1 ? "TUN-IN" : w->type == 4 ? "TUN-OUT"
                        : w->type == 2 ? "NAV" : w->type == 3 ? "DUN"
                        : w->type == 5 ? "BOSS" : "WP";
                    char label[96];
                    if (w->type == 0 && w->target_count > 0)
                        snprintf(label, sizeof(label), "%zu: [%s #%d] %s",
                                 i, tag, w->target_ids[0], w->description);
                    else
                        snprintf(label, sizeof(label), "%zu: [%s] %s", i, tag, w->description);
                    if (nk_button_label(ctx, label)) {
                        remove_waypoint_at(ed->mission, i);
                        break;
                    }
                }
                nk_group_end(ctx);
            }
        } else if (ed->mode == TV_EDITOR_MODE_EPISODE) {
            if (ed->loaded_slot > 0 && ed->loaded_mod_index >= 0
                && (size_t)ed->loaded_mod_index < ed->existing_mods.count) {
                const TvModEpisode *loaded = &ed->existing_mods.items[ed->loaded_mod_index];
                char save_lbl[96];
                snprintf(save_lbl, sizeof(save_lbl), "Save Changes (LEVEL1-%zu)", ed->loaded_slot);
                nk_layout_row_dynamic(ctx, 26, 1);
                if (nk_button_label(ctx, save_lbl)) {
                    if (write_episode_pod(ed, loaded->path, loaded, ed->loaded_slot)) {
                        refresh_existing_mods(ed);
                        set_status(ed, "Updated loaded level!");
                    } else {
                        set_status(ed, "Update failed!");
                    }
                }
            }
            nk_layout_row_dynamic(ctx, 24, 2);
            if (nk_option_label(ctx, "New Episode", !ed->append_existing))
                ed->append_existing = 0;
            if (nk_option_label(ctx, "Add to Existing", ed->append_existing)) {
                if (!ed->append_existing) refresh_existing_mods(ed);
                ed->append_existing = 1;
            }
            if (!ed->append_existing) {
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label(ctx, "Episode Title:", NK_TEXT_LEFT);
                nk_layout_row_dynamic(ctx, 26, 1);
                nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, ed->episode_title,
                                               sizeof(ed->episode_title), nk_filter_default);
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label(ctx, "Mod Filename (.pod):", NK_TEXT_LEFT);
                nk_layout_row_dynamic(ctx, 26, 1);
                nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, ed->mod_filename,
                                               sizeof(ed->mod_filename), nk_filter_ascii);
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label(ctx, "Level 1-1 Briefing:", NK_TEXT_LEFT);
                nk_layout_row_dynamic(ctx, 26, 1);
                nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, ed->briefing_text,
                                               sizeof(ed->briefing_text), nk_filter_default);
                nk_layout_row_dynamic(ctx, 28, 2);
                if (nk_button_label(ctx, "Save to mods/")) {
                    char out_path[640];
                    if (ed->mods_dir[0]) SDL_CreateDirectory(ed->mods_dir);
                    snprintf(out_path, sizeof(out_path), "%s/%s.pod",
                             ed->mods_dir, ed->mod_filename[0] ? ed->mod_filename : "custom");
                    if (tv_editor_write_pod(ed, out_path)) {
                        refresh_existing_mods(ed);
                        set_status(ed, "Saved to mods/!");
                    } else {
                        set_status(ed, "Save failed!");
                    }
                }
                if (nk_button_label(ctx, "Export...")) {
                    static const SDL_DialogFileFilter filters[] = {
                        {"POD / ZIP Archive", "pod;zip"}
                    };
                    SDL_ShowSaveFileDialog(export_dialog_cb, ed, ed->window, filters, 1, NULL);
                }
            } else {
                nk_layout_row_dynamic(ctx, 22, 2);
                nk_label(ctx, "Existing Episodes:", NK_TEXT_LEFT);
                if (nk_button_label(ctx, "Refresh")) refresh_existing_mods(ed);
                if (ed->existing_mods.count == 0) {
                    nk_layout_row_dynamic(ctx, 22, 1);
                    nk_label(ctx, "No episodes found in mods/", NK_TEXT_LEFT);
                } else {
                    nk_layout_row_dynamic(ctx, 96, 1);
                    if (nk_group_begin(ctx, "Existing Episodes", NK_WINDOW_BORDER)) {
                        nk_layout_row_dynamic(ctx, 22, 1);
                        for (size_t i = 0; i < ed->existing_mods.count; ++i) {
                            const TvModEpisode *m = &ed->existing_mods.items[i];
                            char label[160];
                            snprintf(label, sizeof(label), "%s%s (%zu lvls)",
                                     (int)i == ed->selected_mod ? "> " : "",
                                     m->title[0] ? m->title : m->filename,
                                     m->vox.entry_count);
                            if (nk_button_label(ctx, label))
                                ed->selected_mod = (int)i;
                        }
                        nk_group_end(ctx);
                    }
                    const TvModEpisode *sel = &ed->existing_mods.items[ed->selected_mod];
                    size_t next_slot = sel->vox.entry_count + 1;
                    char info[192];
                    nk_layout_row_dynamic(ctx, 18, 1);
                    snprintf(info, sizeof(info), "Episode: %s (locked)",
                             sel->title[0] ? sel->title : sel->filename);
                    nk_label(ctx, info, NK_TEXT_LEFT);
                    snprintf(info, sizeof(info), "File: %s -> LEVEL1-%zu.LVL",
                             sel->filename, next_slot);
                    nk_label(ctx, info, NK_TEXT_LEFT);
                    nk_layout_row_dynamic(ctx, 20, 1);
                    nk_label(ctx, "Level Briefing:", NK_TEXT_LEFT);
                    nk_layout_row_dynamic(ctx, 26, 1);
                    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, ed->briefing_text,
                                                   sizeof(ed->briefing_text), nk_filter_default);
                    nk_layout_row_dynamic(ctx, 28, 1);
                    snprintf(info, sizeof(info), "Save Level 1-%zu to Episode", next_slot);
                    if (nk_button_label(ctx, info)) {
                        if (write_episode_pod(ed, sel->path, sel, 0)) {
                            char msg[96];
                            snprintf(msg, sizeof(msg), "Added LEVEL1-%zu to episode!", next_slot);
                            refresh_existing_mods(ed);
                            set_status(ed, msg);
                        } else {
                            set_status(ed, "Failed to append level!");
                        }
                    }
                }
            }
        } else if (ed->mode == TV_EDITOR_MODE_LOAD) {
            nk_layout_row_dynamic(ctx, 22, 2);
            nk_label(ctx, "Custom Episodes (mods/):", NK_TEXT_LEFT);
            if (nk_button_label(ctx, "Refresh")) refresh_existing_mods(ed);
            if (ed->existing_mods.count == 0) {
                nk_layout_row_dynamic(ctx, 22, 1);
                nk_label(ctx, "No episodes found in mods/", NK_TEXT_LEFT);
            } else {
                if (ed->load_selected_mod >= (int)ed->existing_mods.count)
                    ed->load_selected_mod = (int)ed->existing_mods.count - 1;
                nk_layout_row_dynamic(ctx, 130, 1);
                if (nk_group_begin(ctx, "LoadEpisodes", NK_WINDOW_BORDER)) {
                    nk_layout_row_dynamic(ctx, 22, 1);
                    for (size_t i = 0; i < ed->existing_mods.count; ++i) {
                        const TvModEpisode *m = &ed->existing_mods.items[i];
                        char label[160];
                        snprintf(label, sizeof(label), "%s%s (%zu lvls)",
                                 (int)i == ed->load_selected_mod ? "> " : "",
                                 m->title[0] ? m->title : m->filename,
                                 m->vox.entry_count);
                        if (nk_button_label(ctx, label)) {
                            ed->load_selected_mod = (int)i;
                            ed->load_selected_level = 0;
                        }
                    }
                    nk_group_end(ctx);
                }
                const TvModEpisode *sel = &ed->existing_mods.items[ed->load_selected_mod];
                if (ed->load_selected_level >= (int)sel->vox.entry_count)
                    ed->load_selected_level = sel->vox.entry_count > 0 ? (int)sel->vox.entry_count - 1 : 0;
                nk_layout_row_dynamic(ctx, 20, 1);
                nk_label(ctx, "Levels in Episode:", NK_TEXT_LEFT);
                nk_layout_row_dynamic(ctx, 120, 1);
                if (nk_group_begin(ctx, "LoadLevels", NK_WINDOW_BORDER)) {
                    nk_layout_row_dynamic(ctx, 22, 1);
                    for (size_t i = 0; i < sel->vox.entry_count; ++i) {
                        const TvVoxEntry *ve = &sel->vox.entries[i];
                        char label[128];
                        snprintf(label, sizeof(label), "%s%u-%u: %s",
                                 (int)i == ed->load_selected_level ? "> " : "",
                                 ve->episode, ve->sector, ve->level_name);
                        if (nk_button_label(ctx, label))
                            ed->load_selected_level = (int)i;
                    }
                    nk_group_end(ctx);
                }
                if (sel->vox.entry_count > 0) {
                    const TvVoxEntry *ve = &sel->vox.entries[ed->load_selected_level];
                    nk_layout_row_dynamic(ctx, 28, 1);
                    if (nk_button_label(ctx, "Load Selected Level")) {
                        SDL_strlcpy(ed->requested_mod_path, sel->path, sizeof(ed->requested_mod_path));
                        SDL_strlcpy(ed->requested_mod_level, ve->level_name, sizeof(ed->requested_mod_level));
                        SDL_strlcpy(ed->episode_title,
                                    sel->title[0] ? sel->title : sel->vox.title,
                                    sizeof(ed->episode_title));
                        SDL_strlcpy(ed->mod_filename, sel->filename, sizeof(ed->mod_filename));
                        size_t flen = strlen(ed->mod_filename);
                        if (flen > 4 && SDL_strcasecmp(ed->mod_filename + flen - 4, ".pod") == 0)
                            ed->mod_filename[flen - 4] = '\0';
                        ed->loaded_mod_index = ed->load_selected_mod;
                        ed->selected_mod = ed->load_selected_mod;
                        ed->loaded_slot = (size_t)ed->load_selected_level + 1;
                        ed->loading_custom = 1;
                        ed->pending_action = TV_EDITOR_LOAD_MOD;
                        set_status(ed, "Loading custom level...");
                    }
                }
            }
        }

        nk_layout_row_dynamic(ctx, 22, 1);
        if (ed->has_hit) {
            char pos[64];
            snprintf(pos, sizeof(pos), "Tile: (%d, %d)  H: %u",
                     ed->hit_tx, ed->hit_tz,
                     ed->terrain ? ed->terrain->heights[ed->hit_tz * TV_TERRAIN_SIZE + ed->hit_tx] : 0u);
            nk_label(ctx, pos, NK_TEXT_LEFT);
        } else {
            nk_label(ctx, "RMB drag: Look | WASD/QE/Wheel: Fly", NK_TEXT_LEFT);
        }
        if (ed->status_timer > 0.0)
            nk_label_colored(ctx, ed->status_msg, NK_TEXT_LEFT, nk_rgb(240, 200, 80));

        nk_layout_row_dynamic(ctx, 28, 2);
        if (nk_button_label(ctx, "Playtest")) ed->pending_action = TV_EDITOR_PLAYTEST;
        if (nk_button_label(ctx, "Exit Editor")) {
            ed->placing_tunnel = 0;
            ed->placing_dun = 0;
            ed->loading_custom = 0;
            ed->pending_action = TV_EDITOR_EXIT;
        }
    }
    nk_end(ctx);

    tv_nk_sdl3_render(ed->nk, renderer);
}

const TvFlightCamera *tv_editor_camera(const TvEditor *ed)
{
    return ed ? &ed->camera : NULL;
}

const char *tv_editor_requested_theme_level(const TvEditor *ed)
{
    if (!ed || ed->theme_index < 0 || ed->theme_index >= (int)SDL_arraysize(kThemes))
        return "ARTIC.LVL";
    return kThemes[ed->theme_index].base_level;
}

const TvTunnelPortals *tv_editor_tunnels(const TvEditor *ed)
{
    return ed ? &ed->tunnels : NULL;
}

const char *tv_editor_requested_mod_path(const TvEditor *ed)
{
    return ed ? ed->requested_mod_path : "";
}

const char *tv_editor_requested_mod_level(const TvEditor *ed)
{
    return ed ? ed->requested_mod_level : "LEVEL1-1.LVL";
}

int tv_editor_has_loaded_mod(const TvEditor *ed)
{
    return ed ? ed->custom_mod_loaded : 0;
}

void tv_editor_bind_tunnels(TvEditor *ed, const TvTunnelPortals *portals)
{
    if (!ed) return;
    tv_tunnel_portals_free(&ed->tunnels);
    if (!portals || portals->count == 0 || !portals->portals) return;
    ed->tunnels.portals = calloc(portals->count, sizeof(*ed->tunnels.portals));
    if (!ed->tunnels.portals) return;
    memcpy(ed->tunnels.portals, portals->portals, portals->count * sizeof(*ed->tunnels.portals));
    ed->tunnels.count = portals->count;
}
