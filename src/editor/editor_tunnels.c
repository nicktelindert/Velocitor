#include "editor_internal.h"
#include "model.h"

/* Curated theme-matched whole-element texture groups derived from reference
   .TNL files. Each group styles an entire tunnel element (floor, walls,
   ceiling) coherently and is filtered strictly to the active planet theme. */
typedef struct {
    int count;
    TunnelTexGroup groups[EDITOR_TUNNEL_MAX_GROUPS];
} ThemeTexGroups;

static const ThemeTexGroups kThemeTexGroups[6] = {
    /* 0: Arctic (ARTIC-T1.LVL, 6 faces) */
    { 3,
      { { "Ice Corridor", 6, { 3, 3, 3, 2, 1, 2, 0, 0 }, 1, 3, 74, 210, 235 },
        { "Steel Ribbing", 6, { 4, 0, 4, 4, 0, 4, 0, 0 }, 0, 4, 115, 165, 220 },
        { "Lit Conduit", 6, { 5, 0, 5, 5, 0, 5, 0, 0 }, 0, 5, 175, 235, 255 } } },
    /* 1: Lava (LAVA-T1.LVL, 6 faces) */
    { 2,
      { { "Basalt Tube", 6, { 0, 0, 0, 0, 1, 0, 0, 0 }, 1, 0, 205, 95, 65 },
        { "Magma Shaft", 6, { 2, 2, 2, 2, 1, 2, 0, 0 }, 1, 2, 255, 130, 50 } } },
    /* 2: Desert (DESRT-T1.LVL, 8 faces) */
    { 3,
      { { "Sandstone Vault", 8, { 0, 5, 0, 0, 2, 1, 3, 0 }, 1, 0, 225, 185, 105 },
        { "Fortified Duct", 8, { 0, 4, 0, 0, 2, 1, 3, 0 }, 2, 4, 200, 150, 80 },
        { "Steel Lining", 8, { 1, 1, 1, 1, 1, 1, 1, 1 }, 1, 1, 170, 165, 145 } } },
    /* 3: Canyon (CANYN-T1.LVL, 6 faces) */
    { 3,
      { { "Red Rock Bore", 6, { 5, 2, 5, 0, 5, 0, 0, 0 }, 0, 5, 215, 115, 75 },
        { "Bunker Tunnel", 6, { 1, 2, 1, 0, 1, 0, 0, 0 }, 0, 1, 165, 135, 110 },
        { "Mixed Struts", 6, { 1, 2, 1, 0, 5, 0, 0, 0 }, 2, 1, 195, 145, 95 } } },
    /* 4: Alien (ALIEN-T1.LVL, 6 faces) */
    { 2,
      { { "Bio-Tech Hull", 6, { 3, 0, 3, 3, 1, 3, 0, 0 }, 1, 3, 85, 220, 135 },
        { "Alien Conduit", 6, { 3, 0, 3, 3, 2, 3, 0, 0 }, 2, 3, 135, 185, 235 } } },
    /* 5: Asteroid (ASTRO-T1.LVL, 4 faces) */
    { 2,
      { { "Asteroid Bore", 4, { 0, 0, 1, 0, 0, 0, 0, 0 }, 1, 0, 155, 160, 175 },
        { "Ore Vein", 4, { 1, 0, 1, 0, 0, 0, 0, 0 }, 0, 1, 195, 170, 125 } } }
};

typedef struct {
    int count;
    TunnelObstaclePreset items[EDITOR_TUNNEL_MAX_OBSTACLES];
} ThemeObstaclePalette;

static const ThemeObstaclePalette kThemeObstacles[6] = {
    /* 0: Arctic */
    { 7,
      { { "Floor Barrier", 12, 6 },
        { "Left Pillar", 14, 6 },
        { "Right Pillar", 15, 6 },
        { "Rotating Gate", 16, 6 },
        { "Double Gate", 17, 6 },
        { "Jaws", 19, 6 },
        { "Iris Gate", 30, 7 } } },
    /* 1: Lava */
    { 5,
      { { "Floor Barrier", 12, 3 },
        { "Ceiling Rock", 13, 3 },
        { "Left Pillar", 14, 3 },
        { "Right Pillar", 15, 3 },
        { "Magma Jaws", 19, 3 } } },
    /* 2: Desert */
    { 6,
      { { "Sliding Door", 8, 6 },
        { "Floor Barrier", 12, 6 },
        { "Ceiling Barrier", 13, 6 },
        { "Left Wall", 14, 6 },
        { "Right Wall", 15, 6 },
        { "Rotating Gate", 16, 6 } } },
    /* 3: Canyon */
    { 6,
      { { "Blast Door", 2, 3 },
        { "Sliding Gate", 9, 4 },
        { "Floor Barrier", 12, 5 },
        { "Ceiling Barrier", 13, 5 },
        { "Left Wall", 14, 5 },
        { "Right Wall", 15, 5 } } },
    /* 4: Alien */
    { 5,
      { { "Floor Barrier", 12, 3 },
        { "Left Strut", 14, 3 },
        { "Right Strut", 15, 3 },
        { "Electric Grid", 25, 0 },
        { "Iris Gate", 30, 3 } } },
    /* 5: Asteroid */
    { 4,
      { { "Rock Shelf", 4, 2 },
        { "Ceiling Rock", 5, 2 },
        { "Sliding Gate", 9, 2 },
        { "Rock Jaws", 19, 2 } } }
};

typedef struct {
    int count;
    TunnelEnemyPreset items[2];
} ThemeEnemyPalette;

static const ThemeEnemyPalette kThemeTunnelEnemies[6] = {
    /* 0: Arctic   (ARTIC-T1.DEF: radar.bin, snowftr.bin) */
    { 2, { { "Arctic Radar", 0 }, { "Snow Fighter", 1 } } },
    /* 1: Lava     (LAVA-T1.DEF: rover.bin) */
    { 1, { { "Tunnel Rover", 0 } } },
    /* 2: Desert   (DESRT-T1.DEF: radar.bin, helicopt.bin) */
    { 2, { { "Desert Radar", 0 }, { "Desert Helicopter", 1 } } },
    /* 3: Canyon   (CANYN-T1.DEF: radar.bin, ddcshp.bin) */
    { 2, { { "Canyon Radar", 0 }, { "Canyon Fighter", 1 } } },
    /* 4: Alien    (ALIEN-T1.DEF: radar.bin, gull1.bin) */
    { 2, { { "Alien Radar", 0 }, { "Alien Gull", 1 } } },
    /* 5: Asteroid (ASTRO-T1.DEF: radar.bin, podgun1.bin) */
    { 2, { { "Asteroid Radar", 0 }, { "Pod Gun", 1 } } }
};

static int clamp_theme(int theme_index)
{
    if (theme_index < 0 || theme_index >= (int)SDL_arraysize(kThemes)) return 0;
    return theme_index;
}

void editor_free_tunnel_previews(TvEditor *ed)
{
    if (!ed) return;
    for (size_t i = 0; i < ed->tunnel_tex_count; ++i) {
        if (ed->tunnel_tex_previews[i]) {
            SDL_DestroyTexture(ed->tunnel_tex_previews[i]);
            ed->tunnel_tex_previews[i] = NULL;
        }
    }
    ed->tunnel_tex_count = 0;
    for (int i = 0; i < ed->tunnel_obs_preview_count; ++i) {
        if (ed->tunnel_obs_previews[i]) {
            SDL_DestroyTexture(ed->tunnel_obs_previews[i]);
            ed->tunnel_obs_previews[i] = NULL;
        }
    }
    ed->tunnel_obs_preview_count = 0;
    for (int i = 0; i < ed->tunnel_enemy_count; ++i) {
        if (ed->tunnel_enemy_images[i]) {
            SDL_DestroyTexture(ed->tunnel_enemy_images[i]);
            ed->tunnel_enemy_images[i] = NULL;
        }
        ed->tunnel_enemy_labels[i][0] = '\0';
        ed->tunnel_enemy_models[i][0] = '\0';
    }
    ed->tunnel_enemy_count = 0;
}

static SDL_Texture *build_obstacle_icon(SDL_Renderer *renderer, int obs_type, unsigned char tr,
                                        unsigned char tg, unsigned char tb)
{
    SDL_Surface *surf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return NULL;
    SDL_Renderer *r = SDL_CreateSoftwareRenderer(surf);
    SDL_Texture *tex = NULL;
    if (r) {
        /* Tunnel cross-section backdrop */
        SDL_SetRenderDrawColor(r, 14, 22, 32, 255);
        SDL_RenderClear(r);
        SDL_SetRenderDrawColor(r, 70, 95, 120, 255);
        SDL_FRect frame = { 4, 4, 56, 56 };
        SDL_RenderRect(r, &frame);
        SDL_SetRenderDrawColor(r, 40, 55, 72, 255);
        SDL_RenderLine(r, 4, 4, 14, 14);
        SDL_RenderLine(r, 60, 4, 50, 14);
        SDL_RenderLine(r, 4, 60, 14, 50);
        SDL_RenderLine(r, 60, 60, 50, 50);

        unsigned char r1 = (unsigned char)SDL_clamp((int)tr + 40, 90, 255);
        unsigned char g1 = (unsigned char)SDL_clamp((int)tg + 35, 80, 240);
        unsigned char b1 = (unsigned char)SDL_clamp((int)tb + 20, 60, 220);

        if (obs_type == 12 || obs_type == 4) {
            /* Floor barrier / rock shelf */
            SDL_FRect bar = { 6, 36, 52, 22 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &bar);
            SDL_SetRenderDrawColor(r, 255, 225, 110, 255);
            SDL_RenderRect(r, &bar);
        } else if (obs_type == 13 || obs_type == 5) {
            /* Ceiling barrier / rock */
            SDL_FRect bar = { 6, 6, 52, 22 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &bar);
            SDL_SetRenderDrawColor(r, 255, 225, 110, 255);
            SDL_RenderRect(r, &bar);
        } else if (obs_type == 14) {
            /* Left pillar / wall */
            SDL_FRect bar = { 6, 6, 22, 52 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &bar);
            SDL_SetRenderDrawColor(r, 255, 225, 110, 255);
            SDL_RenderRect(r, &bar);
        } else if (obs_type == 15) {
            /* Right pillar / wall */
            SDL_FRect bar = { 36, 6, 22, 52 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &bar);
            SDL_SetRenderDrawColor(r, 255, 225, 110, 255);
            SDL_RenderRect(r, &bar);
        } else if (obs_type == 2) {
            /* Destructible blast door */
            SDL_FRect door = { 8, 8, 48, 48 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &door);
            SDL_SetRenderDrawColor(r, 255, 95, 70, 255);
            SDL_RenderRect(r, &door);
            SDL_RenderLine(r, 12, 12, 52, 52);
            SDL_RenderLine(r, 52, 12, 12, 52);
        } else if (obs_type == 8 || obs_type == 9 || obs_type == 10) {
            /* Sliding door / gate */
            SDL_FRect slab = { 8, 8, 30, 48 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &slab);
            SDL_SetRenderDrawColor(r, 255, 220, 90, 255);
            SDL_RenderRect(r, &slab);
            SDL_RenderLine(r, 42, 32, 56, 32);
            SDL_RenderLine(r, 50, 26, 56, 32);
            SDL_RenderLine(r, 50, 38, 56, 32);
        } else if (obs_type == 16 || obs_type == 17) {
            /* Rotating gate / double gate */
            SDL_FRect low = { 8, 32, 48, 22 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &low);
            if (obs_type == 17) {
                SDL_FRect hi = { 8, 10, 24, 22 };
                SDL_RenderFillRect(r, &hi);
            }
            SDL_SetRenderDrawColor(r, 255, 220, 90, 255);
            SDL_FRect hub = { 28, 28, 8, 8 };
            SDL_RenderFillRect(r, &hub);
        } else if (obs_type == 19) {
            /* Jaws */
            SDL_SetRenderDrawColor(r, 235, 195, 120, 255);
            for (int t = 0; t < 4; ++t) {
                float x = 10.0f + t * 12.0f;
                SDL_RenderLine(r, x, 6, x + 6, 26);
                SDL_RenderLine(r, x + 6, 26, x + 12, 6);
                SDL_RenderLine(r, x, 58, x + 6, 38);
                SDL_RenderLine(r, x + 6, 38, x + 12, 58);
            }
        } else if (obs_type == 25) {
            /* Electric grid */
            SDL_SetRenderDrawColor(r, 90, 240, 255, 255);
            for (int y = 14; y <= 50; y += 12) {
                SDL_RenderLine(r, 6, (float)y, 22, (float)(y - 4));
                SDL_RenderLine(r, 22, (float)(y - 4), 42, (float)(y + 4));
                SDL_RenderLine(r, 42, (float)(y + 4), 58, (float)y);
            }
        } else if (obs_type == 30) {
            /* Iris gate */
            SDL_FRect outer = { 6, 6, 52, 52 };
            SDL_SetRenderDrawColor(r, r1, g1, b1, 255);
            SDL_RenderFillRect(r, &outer);
            SDL_FRect hole = { 20, 20, 24, 24 };
            SDL_SetRenderDrawColor(r, 14, 22, 32, 255);
            SDL_RenderFillRect(r, &hole);
            SDL_SetRenderDrawColor(r, 255, 215, 90, 255);
            SDL_RenderRect(r, &hole);
            SDL_RenderLine(r, 6, 20, 20, 20);
            SDL_RenderLine(r, 44, 44, 58, 44);
        }
        SDL_DestroyRenderer(r);
        tex = SDL_CreateTextureFromSurface(renderer, surf);
        if (tex) SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    }
    SDL_DestroySurface(surf);
    return tex;
}

void editor_rebuild_tunnel_previews(TvEditor *ed)
{
    if (!ed) return;
    editor_free_tunnel_previews(ed);
    int th = clamp_theme(ed->theme_index);
    const char *tun_lvl = kThemes[th].tunnel_level;
    unsigned char tex_avg_rgb[TV_MAX_TEXTURES][3];
    memset(tex_avg_rgb, 140, sizeof(tex_avg_rgb));

    /* 1. Load real tunnel textures from the active theme's reference tunnel level. */
    if (ed->renderer && ed->pod_path[0]) {
        char lvl_res[64];
        snprintf(lvl_res, sizeof(lvl_res), "LEVELS\\%s", tun_lvl);
        char *lvl_txt = (char *)editor_read_resource(ed->pod_path, lvl_res, NULL);
        if (lvl_txt) {
            char *lines[32];
            size_t nlines = 0;
            char *p = lvl_txt;
            while (p && *p && nlines < 32) {
                lines[nlines++] = p;
                char *nl = strchr(p, '\n');
                if (!nl) break;
                *nl = '\0';
                size_t l = strlen(p);
                if (l > 0 && p[l - 1] == '\r') p[l - 1] = '\0';
                p = nl + 1;
            }
            if (nlines > 5) {
                char pal_res[64], tex_res[64];
                snprintf(pal_res, sizeof(pal_res), "ART\\%s", lines[4]);
                snprintf(tex_res, sizeof(tex_res), "DATA\\%s", lines[5]);
                size_t pal_sz = 0;
                unsigned char *pal = editor_read_resource(ed->pod_path, pal_res, &pal_sz);
                char *tex_txt = (char *)editor_read_resource(ed->pod_path, tex_res, NULL);
                if (pal && pal_sz >= 768 && tex_txt) {
                    char *tlines[TV_MAX_TEXTURES + 2];
                    size_t nt = 0;
                    char *tp = tex_txt;
                    while (tp && *tp && nt < TV_MAX_TEXTURES + 2) {
                        tlines[nt++] = tp;
                        char *nl = strchr(tp, '\n');
                        if (!nl) break;
                        *nl = '\0';
                        size_t l = strlen(tp);
                        if (l > 0 && tp[l - 1] == '\r') tp[l - 1] = '\0';
                        tp = nl + 1;
                    }
                    int count = nt > 0 ? atoi(tlines[0]) : 0;
                    if (count > TV_MAX_TEXTURES) count = TV_MAX_TEXTURES;
                    for (int i = 0; i < count && (size_t)(i + 1) < nt; ++i) {
                        char art_res[64];
                        snprintf(art_res, sizeof(art_res), "ART\\%s", tlines[i + 1]);
                        size_t raw_sz = 0;
                        unsigned char *raw = editor_read_resource(ed->pod_path, art_res, &raw_sz);
                        SDL_Texture *tx = NULL;
                        if (raw && raw_sz >= 4096) {
                            SDL_Surface *surf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
                            if (surf) {
                                unsigned long sr = 0, sg = 0, sb = 0;
                                for (int y = 0; y < 64; ++y) {
                                    unsigned char *row = (unsigned char *)surf->pixels + (size_t)y * surf->pitch;
                                    for (int x = 0; x < 64; ++x) {
                                        unsigned c = raw[y * 64 + x];
                                        unsigned char rr = pal[c * 3 + 0];
                                        unsigned char gg = pal[c * 3 + 1];
                                        unsigned char bb = pal[c * 3 + 2];
                                        row[x * 4 + 0] = rr;
                                        row[x * 4 + 1] = gg;
                                        row[x * 4 + 2] = bb;
                                        row[x * 4 + 3] = 255;
                                        sr += rr;
                                        sg += gg;
                                        sb += bb;
                                    }
                                }
                                tex_avg_rgb[i][0] = (unsigned char)(sr / 4096);
                                tex_avg_rgb[i][1] = (unsigned char)(sg / 4096);
                                tex_avg_rgb[i][2] = (unsigned char)(sb / 4096);
                                tx = SDL_CreateTextureFromSurface(ed->renderer, surf);
                                SDL_DestroySurface(surf);
                                if (tx) SDL_SetTextureScaleMode(tx, SDL_SCALEMODE_NEAREST);
                            }
                        }
                        free(raw);
                        ed->tunnel_tex_previews[ed->tunnel_tex_count++] = tx;
                    }
                }
                free(pal);
                free(tex_txt);
            }
            free(lvl_txt);
        }
    }

    /* 2. Build visual obstacle preview icons for the active theme's obstacle palette. */
    if (ed->renderer) {
        int ocount = editor_tunnel_obstacle_count(th);
        for (int i = 0; i < ocount && i < EDITOR_TUNNEL_MAX_OBSTACLES; ++i) {
            const TunnelObstaclePreset *op = editor_tunnel_obstacle_at(th, i);
            int tidx = op && op->obstacle_texture >= 0 && op->obstacle_texture < TV_MAX_TEXTURES
                           ? op->obstacle_texture
                           : 0;
            ed->tunnel_obs_previews[i] = build_obstacle_icon(
                ed->renderer, op ? op->obstacle_type : 0, tex_avg_rgb[tidx][0], tex_avg_rgb[tidx][1],
                tex_avg_rgb[tidx][2]);
            ed->tunnel_obs_preview_count = i + 1;
        }
    }

    /* 3. Load real theme-matched tunnel enemy definitions & 3D model thumbnails from tunnel DEF. */
    TvObjects tun_objs = { 0 };
    TvPod pod = { 0 };
    int loaded_defs = ed->pod_path[0] && tv_objects_load(ed->pod_path, tun_lvl, &tun_objs);
    int have_pod = loaded_defs && ed->renderer && tv_pod_read(ed->pod_path, &pod);
    int ecount = editor_tunnel_enemy_preset_count(th);
    for (int i = 0; i < ecount && i < 8; ++i) {
        const TunnelEnemyPreset *ep = editor_tunnel_enemy_preset_at(th, i);
        if (!ep) continue;
        SDL_strlcpy(ed->tunnel_enemy_labels[i], ep->label, sizeof(ed->tunnel_enemy_labels[i]));
        if (loaded_defs && ep->def_index >= 0 && (size_t)ep->def_index < tun_objs.definition_count) {
            const TvObjectDefinition *def = &tun_objs.definitions[ep->def_index];
            SDL_strlcpy(ed->tunnel_enemy_models[i], def->model, sizeof(ed->tunnel_enemy_models[i]));
            if (have_pod) {
                TvModel model = { 0 };
                if (tv_model_load(ed->pod_path, &pod, def->model, &model))
                    ed->tunnel_enemy_images[i] = editor_model_thumbnail(ed->renderer, &model);
                tv_model_free(&model);
            }
        }
        ed->tunnel_enemy_count = i + 1;
    }
    if (have_pod) tv_pod_free(&pod);
    if (loaded_defs) tv_objects_free(&tun_objs);
}

SDL_Texture *editor_tunnel_group_preview(const TvEditor *ed, int group_idx)
{
    TunnelTexGroup grp;
    if (!ed || !editor_tunnel_get_group(ed, group_idx, &grp)) return NULL;
    if (grp.floor_tex >= 0 && (size_t)grp.floor_tex < ed->tunnel_tex_count &&
        ed->tunnel_tex_previews[grp.floor_tex])
        return ed->tunnel_tex_previews[grp.floor_tex];
    if (grp.wall_tex >= 0 && (size_t)grp.wall_tex < ed->tunnel_tex_count &&
        ed->tunnel_tex_previews[grp.wall_tex])
        return ed->tunnel_tex_previews[grp.wall_tex];
    return NULL;
}

int editor_tunnel_group_count(const TvEditor *ed)
{
    int th = clamp_theme(ed ? ed->theme_index : 0);
    return kThemeTexGroups[th].count;
}

int editor_tunnel_get_group(const TvEditor *ed, int group_idx, TunnelTexGroup *out)
{
    int th = clamp_theme(ed ? ed->theme_index : 0);
    if (group_idx < 0 || group_idx >= kThemeTexGroups[th].count) return 0;
    if (out) *out = kThemeTexGroups[th].groups[group_idx];
    return 1;
}

int editor_tunnel_obstacle_count(int theme_index) { return kThemeObstacles[clamp_theme(theme_index)].count; }

const TunnelObstaclePreset *editor_tunnel_obstacle_at(int theme_index, int idx)
{
    const ThemeObstaclePalette *pal = &kThemeObstacles[clamp_theme(theme_index)];
    if (idx < 0 || idx >= pal->count) return NULL;
    return &pal->items[idx];
}

int editor_tunnel_enemy_preset_count(int theme_index)
{
    return kThemeTunnelEnemies[clamp_theme(theme_index)].count;
}

const TunnelEnemyPreset *editor_tunnel_enemy_preset_at(int theme_index, int idx)
{
    const ThemeEnemyPalette *pal = &kThemeTunnelEnemies[clamp_theme(theme_index)];
    if (idx < 0 || idx >= pal->count) return NULL;
    return &pal->items[idx];
}

int editor_tunnel_segment_count(const EdPath *q)
{
    if (!q || q->count < 2) return 0;
    int total = 0;
    for (int i = 1; i < q->count; ++i) total += editor_steps(&q->pins[i - 1], &q->pins[i]);
    return total;
}

/* Compute geometry of discrete segment `seg_idx` along path `q`. */
static int segment_geometry(const EdPath *q, int seg_idx, double *x0, double *z0, double *x1, double *z1,
                            double *y_mid, int *is_cave, int *cave_pin)
{
    if (!q || q->count < 2 || seg_idx < 0) return 0;
    int cur = 0;
    for (int i = 1; i < q->count; ++i) {
        const EdAnchor *a = &q->pins[i - 1], *b = &q->pins[i];
        int steps = editor_steps(a, b);
        if (steps <= 0) continue;
        if (seg_idx < cur + steps) {
            int j = seg_idx - cur;
            double t0 = (double)j / steps;
            double t1 = (double)(j + 1) / steps;
            if (x0) *x0 = a->x + t0 * (b->x - a->x);
            if (z0) *z0 = a->z + t0 * (b->z - a->z);
            if (x1) *x1 = a->x + t1 * (b->x - a->x);
            if (z1) *z1 = a->z + t1 * (b->z - a->z);
            if (y_mid) *y_mid = a->y + 0.5 * (t0 + t1) * (b->y - a->y);
            int cave = (b->cave || a->cave) ? 1 : 0;
            if (is_cave) *is_cave = cave;
            if (cave_pin) *cave_pin = b->cave ? i : (a->cave ? i - 1 : -1);
            return 1;
        }
        cur += steps;
    }
    return 0;
}

/* Re-clamp obstacles and subterranean enemies after a path reshape or deletion. */
static void sync_path_decorations(EdPath *q)
{
    int total = editor_tunnel_segment_count(q);
    if (total > EDITOR_SEGMENTS) total = EDITOR_SEGMENTS;
    for (int s = total; s < EDITOR_SEGMENTS; ++s) {
        q->obs_type[s] = 0;
        q->obs_tex[s] = 0;
        q->seg_group[s] = 0;
    }
    int write = 0;
    for (int i = 0; i < q->enemy_count; ++i) {
        EdTunnelEnemy e = q->enemies[i];
        if (e.seg_index < 0 || e.seg_index >= total) continue;
        double x0, z0, x1, z1, ym;
        int cave = 0;
        if (!segment_geometry(q, e.seg_index, &x0, &z0, &x1, &z1, &ym, &cave, NULL)) continue;
        double dx = x1 - x0, dz = z1 - z0;
        double len = hypot(dx, dz);
        if (len < 1e-6) continue;
        double nx = -dz / len, nz = dx / len;
        double half_w = cave ? 0.85 : 0.45;
        e.depth_t = SDL_clamp(e.depth_t, 0.05, 0.95);
        e.lateral = SDL_clamp(e.lateral, -half_w, half_w);
        e.x = x0 + dx * e.depth_t + nx * e.lateral;
        e.z = z0 + dz * e.depth_t + nz * e.lateral;
        e.y = SDL_clamp(e.y, ym - 0.5, ym + 0.5);
        q->enemies[write++] = e;
    }
    q->enemy_count = write;
}

/* Pick the nearest discrete tunnel segment to world (wx, wz). */
static int pick_segment(const EdPath *q, double wx, double wz, double *out_dist, double *out_t,
                        double *out_lateral, int *out_is_cave)
{
    int total = editor_tunnel_segment_count(q);
    int best_seg = -1;
    double best_dist = 1e9, best_t = 0.5, best_lat = 0.0;
    int best_cave = 0;
    for (int s = 0; s < total; ++s) {
        double x0, z0, x1, z1;
        int cave = 0;
        if (!segment_geometry(q, s, &x0, &z0, &x1, &z1, NULL, &cave, NULL)) continue;
        double dx = x1 - x0, dz = z1 - z0;
        double len2 = dx * dx + dz * dz;
        if (len2 < 1e-9) continue;
        double len = sqrt(len2);
        double t = SDL_clamp(((wx - x0) * dx + (wz - z0) * dz) / len2, 0.0, 1.0);
        double px = x0 + t * dx, pz = z0 + t * dz;
        double nx = -dz / len, nz = dx / len;
        double lat = (wx - px) * nx + (wz - pz) * nz;
        double d = hypot(wx - px, wz - pz);
        if (d < best_dist) {
            best_dist = d;
            best_seg = s;
            best_t = t;
            best_lat = lat;
            best_cave = cave;
        }
    }
    if (out_dist) *out_dist = best_dist;
    if (out_t) *out_t = best_t;
    if (out_lateral) *out_lateral = best_lat;
    if (out_is_cave) *out_is_cave = best_cave;
    return best_seg;
}

int editor_tunnel_apply_group_to_segment(TvEditor *ed, size_t path_idx, int seg_idx, int group_idx)
{
    if (!ed || !ed->paths || path_idx >= ed->tunnels.count) return 0;
    int gcount = editor_tunnel_group_count(ed);
    if (group_idx < 0 || group_idx >= gcount) return 0;
    EdPath *q = &ed->paths[path_idx];
    int total = editor_tunnel_segment_count(q);
    if (seg_idx < 0 || seg_idx >= total || seg_idx >= EDITOR_SEGMENTS) return 0;
    q->seg_group[seg_idx] = (unsigned char)group_idx;
    int cave_pin = -1;
    if (segment_geometry(q, seg_idx, NULL, NULL, NULL, NULL, NULL, NULL, &cave_pin) && cave_pin >= 0) {
        q->pins[cave_pin].wall_group = group_idx;
        q->pins[cave_pin].floor_group = group_idx;
    }
    q->native = 0;
    editor_mark_tunnels_dirty(ed);
    return 1;
}

int editor_tunnel_apply_group_to_all(TvEditor *ed, size_t path_idx, int group_idx)
{
    if (!ed || !ed->paths || path_idx >= ed->tunnels.count) return 0;
    int gcount = editor_tunnel_group_count(ed);
    if (group_idx < 0 || group_idx >= gcount) return 0;
    EdPath *q = &ed->paths[path_idx];
    int total = editor_tunnel_segment_count(q);
    if (total > EDITOR_SEGMENTS) total = EDITOR_SEGMENTS;
    for (int s = 0; s < total; ++s) q->seg_group[s] = (unsigned char)group_idx;
    for (int i = 0; i < q->count; ++i) {
        if (q->pins[i].cave) {
            q->pins[i].wall_group = group_idx;
            q->pins[i].floor_group = group_idx;
        }
    }
    q->native = 0;
    editor_mark_tunnels_dirty(ed);
    push_undo(ed);
    set_status(ed, "Applied texture group to entire tunnel");
    return 1;
}

int editor_tunnel_place_obstacle(TvEditor *ed, size_t path_idx, int seg_idx, int preset_idx)
{
    if (!ed || !ed->paths || path_idx >= ed->tunnels.count) return 0;
    const TunnelObstaclePreset *preset = editor_tunnel_obstacle_at(ed->theme_index, preset_idx);
    if (!preset) return 0;
    EdPath *q = &ed->paths[path_idx];
    int total = editor_tunnel_segment_count(q);
    if (seg_idx < 0 || seg_idx >= total || seg_idx >= EDITOR_SEGMENTS) return 0;
    q->obs_type[seg_idx] = (short)preset->obstacle_type;
    q->obs_tex[seg_idx] = (short)preset->obstacle_texture;
    q->native = 0;
    editor_mark_tunnels_dirty(ed);
    push_undo(ed);
    {
        char msg[96];
        snprintf(msg, sizeof(msg), "Placed %s on segment %d", preset->label, seg_idx + 1);
        set_status(ed, msg);
    }
    return 1;
}

int editor_tunnel_remove_obstacle(TvEditor *ed, size_t path_idx, int seg_idx)
{
    if (!ed || !ed->paths || path_idx >= ed->tunnels.count) return 0;
    EdPath *q = &ed->paths[path_idx];
    if (seg_idx < 0 || seg_idx >= EDITOR_SEGMENTS || !q->obs_type[seg_idx]) return 0;
    q->obs_type[seg_idx] = 0;
    q->obs_tex[seg_idx] = 0;
    q->native = 0;
    editor_mark_tunnels_dirty(ed);
    push_undo(ed);
    set_status(ed, "Removed tunnel obstacle");
    return 1;
}

int editor_tunnel_place_enemy(TvEditor *ed, size_t path_idx, double wx, double wz, int preset_idx)
{
    if (!ed || !ed->paths || path_idx >= ed->tunnels.count) return 0;
    const TunnelEnemyPreset *preset = editor_tunnel_enemy_preset_at(ed->theme_index, preset_idx);
    if (!preset) return 0;
    EdPath *q = &ed->paths[path_idx];
    if (q->enemy_count >= EDITOR_TUNNEL_MAX_ENEMIES) {
        set_status(ed, "Tunnel enemy limit reached");
        return 0;
    }
    double dist = 1e9, t = 0.5, lat = 0.0;
    int is_cave = 0;
    int seg = pick_segment(q, wx, wz, &dist, &t, &lat, &is_cave);
    double max_pick = is_cave ? 1.5 : 1.0;
    if (seg < 0 || dist > max_pick) return 0;
    double x0, z0, x1, z1, ym;
    if (!segment_geometry(q, seg, &x0, &z0, &x1, &z1, &ym, &is_cave, NULL)) return 0;
    double dx = x1 - x0, dz = z1 - z0, len = hypot(dx, dz);
    if (len < 1e-6) return 0;
    double nx = -dz / len, nz = dx / len;
    double half_w = is_cave ? 0.85 : 0.45;
    double clamped_t = SDL_clamp(t, 0.05, 0.95);
    double clamped_lat = SDL_clamp(lat, -half_w, half_w);
    EdTunnelEnemy *e = &q->enemies[q->enemy_count++];
    e->x = x0 + dx * clamped_t + nx * clamped_lat;
    e->z = z0 + dz * clamped_t + nz * clamped_lat;
    e->y = ym; /* Navigable clearance height at segment center */
    e->def_index = preset->def_index;
    e->seg_index = seg;
    e->lateral = clamped_lat;
    e->depth_t = clamped_t;
    q->native = 0;
    editor_mark_tunnels_dirty(ed);
    push_undo(ed);
    {
        char msg[96];
        snprintf(msg, sizeof(msg), "Placed %s in tunnel", preset->label);
        set_status(ed, msg);
    }
    return 1;
}

int editor_tunnel_remove_nearest_item(TvEditor *ed, size_t path_idx, double wx, double wz, double max_dist)
{
    if (!ed || !ed->paths || path_idx >= ed->tunnels.count) return 0;
    EdPath *q = &ed->paths[path_idx];
    int best_enemy = -1;
    double best_enemy_d = max_dist;
    for (int i = 0; i < q->enemy_count; ++i) {
        double d = hypot(q->enemies[i].x - wx, q->enemies[i].z - wz);
        if (d < best_enemy_d) {
            best_enemy_d = d;
            best_enemy = i;
        }
    }
    int best_obs_seg = -1;
    double best_obs_d = max_dist;
    int total = editor_tunnel_segment_count(q);
    if (total > EDITOR_SEGMENTS) total = EDITOR_SEGMENTS;
    for (int s = 0; s < total; ++s) {
        if (!q->obs_type[s]) continue;
        double x0, z0, x1, z1;
        if (!segment_geometry(q, s, &x0, &z0, &x1, &z1, NULL, NULL, NULL)) continue;
        double mx = 0.5 * (x0 + x1), mz = 0.5 * (z0 + z1);
        double d = hypot(mx - wx, mz - wz);
        if (d < best_obs_d) {
            best_obs_d = d;
            best_obs_seg = s;
        }
    }
    if (best_enemy >= 0 && (best_obs_seg < 0 || best_enemy_d <= best_obs_d)) {
        if (best_enemy + 1 < q->enemy_count)
            memmove(&q->enemies[best_enemy], &q->enemies[best_enemy + 1],
                    (size_t)(q->enemy_count - best_enemy - 1) * sizeof(q->enemies[0]));
        --q->enemy_count;
        q->native = 0;
        editor_mark_tunnels_dirty(ed);
        push_undo(ed);
        set_status(ed, "Removed subterranean enemy");
        return 1;
    }
    if (best_obs_seg >= 0) return editor_tunnel_remove_obstacle(ed, path_idx, best_obs_seg);
    return 0;
}

static void paint_tunnel_tile(TvEditor *ed, int tx, int tz, const char *mouth_name)
{
    int tex_idx = find_texture_index(ed->terrain, mouth_name);
    if (tex_idx < 0) {
        for (size_t i = 0; i < ed->terrain->texture_count; ++i) {
            if (is_tunnel_mouth_texture(ed->terrain->texture_names[i])) {
                tex_idx = (int)i;
                break;
            }
        }
    }
    if (tex_idx >= 0 && (unsigned)tx < 256 && (unsigned)tz < 256)
        ed->terrain->tiles[tz * 256 + tx] = (unsigned char)tex_idx;
}

static int anchor_tile(const EdAnchor *a) { return (int)a->z * TV_TERRAIN_SIZE + (int)a->x; }

static void stamp_endpoint(TvEditor *ed, size_t index, int out)
{
    EdPath *path = ed->paths + index;
    const TvTunnelPortal *portal = ed->tunnels.portals + index;
    const EdAnchor *a = &path->pins[out ? path->count - 1 : 0];
    path->underlay[out] = ed->terrain->tiles[anchor_tile(a)];
    paint_tunnel_tile(ed, (int)a->x, (int)a->z, out ? portal->exit_mouth : portal->entrance_mouth);
}

void editor_stamp_portals(TvEditor *ed, size_t index)
{
    stamp_endpoint(ed, index, 0);
    stamp_endpoint(ed, index, 1);
}

void editor_unstamp_portals(TvEditor *ed, size_t index)
{
    const EdPath *q = ed->paths + index;
    ed->terrain->tiles[anchor_tile(q->pins)] = q->underlay[0];
    ed->terrain->tiles[anchor_tile(q->pins + q->count - 1)] = q->underlay[1];
}

void apply_theme_to_portal(const TvEditor *ed, TvTunnelPortal *p)
{
    int idx = clamp_theme(ed ? ed->theme_index : 0);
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

static void init_path(EdPath *q, const TvTunnelPortal *p, const char *ref)
{
    memset(q, 0, sizeof(*q));
    q->count = 2;
    q->pins[0] = (EdAnchor){ .x = tv_world_to_map(p->entrance[0]),
                             .z = tv_world_to_map(p->entrance[2]),
                             .entity = -1 };
    q->pins[1] =
        (EdAnchor){ .x = tv_world_to_map(p->exit[0]), .z = tv_world_to_map(p->exit[2]), .entity = -1 };
    SDL_strlcpy(q->reference, ref, sizeof(q->reference));
}

int editor_append_tunnel(TvEditor *ed, double in_x, double in_z, double out_x, double out_z)
{
    TvTunnelPortal *grown;
    TvTunnelPortal *p;
    if (!ed || !ed->mission) return 0;
    if (ed->mission->waypoint_count + 2 > EDITOR_MAX_WAYPOINTS) return 0;
    double distance = hypot(in_x - out_x, in_z - out_z);
    if (distance < 4 || distance > EDITOR_SEGMENTS || in_x < 0 || in_x >= 256 || in_z < 0 || in_z >= 256 ||
        out_x < 0 || out_x >= 256 || out_z < 0 || out_z >= 256)
        return 0;
    EdPath *paths = realloc(ed->paths, (ed->tunnels.count + 1) * sizeof(*paths));
    if (!paths) return 0;
    ed->paths = paths;
    grown = realloc(ed->tunnels.portals, (ed->tunnels.count + 1) * sizeof(*grown));
    if (!grown) return 0;
    ed->tunnels.portals = grown;
    flatten_ground_under(ed->terrain, in_x, in_z, 1);
    flatten_ground_under(ed->terrain, out_x, out_z, 1);
    /* Both pads are flat, but the smoothed height cache is still stale. */
    double in_y = ed->terrain->heights[(int)in_z * TV_TERRAIN_SIZE + (int)in_x] / 32.0;
    double out_y = ed->terrain->heights[(int)out_z * TV_TERRAIN_SIZE + (int)out_x] / 32.0;
    ed->path_index = (int)ed->tunnels.count;
    p = &ed->tunnels.portals[ed->tunnels.count++];
    memset(p, 0, sizeof(*p));
    apply_theme_to_portal(ed, p);

    p->entrance[0] = (int32_t)(in_x * 1048576.0);
    p->entrance[1] = (int32_t)(in_y * 1048576.0);
    p->entrance[2] = (int32_t)(in_z * 1048576.0);
    p->exit[0] = (int32_t)(out_x * 1048576.0);
    p->exit[1] = (int32_t)(out_y * 1048576.0);
    p->exit[2] = (int32_t)(out_z * 1048576.0);

    init_path(&ed->paths[ed->path_index], p, p->level);
    if (!add_waypoint(ed->mission, 1, in_x, in_y, in_z, "TUNNEL IN", -1) ||
        !add_waypoint(ed->mission, 4, out_x, out_y, out_z, "TUNNEL OUT", -1)) {
        return 0;
    }
    for (size_t i = ed->mission->waypoint_count; i-- > 0;) {
        TvWaypoint *win = &ed->mission->waypoints[i];
        if (win->type != 1) continue;
        SDL_strlcpy(win->destination, p->level, sizeof(win->destination));
        break;
    }
    editor_stamp_portals(ed, ed->path_index);
    editor_mark_tunnels_dirty(ed);
    editor_mark_entities_dirty(ed);
    return 1;
}

int add_linked_tunnel(TvEditor *ed, double in_x, double in_y, double in_z, double out_x, double out_y,
                      double out_z)
{
    (void)in_y;
    (void)out_y;
    if (!ed) return 0;
    size_t before = ed->tunnels.count;
    if (!editor_append_tunnel(ed, in_x, in_z, out_x, out_z)) {
        if (ed->tunnels.count != before) editor_restore_snapshot(ed);
        return 0;
    }
    sync_terrain_gpu(ed);
    push_undo(ed);
    return 1;
}

void editor_clear_portals(TvEditor *ed)
{
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        editor_unstamp_portals(ed, i);
    }
    editor_tunnels_clear(ed);
}

void editor_tunnels_clear(TvEditor *ed)
{
    tv_tunnel_portals_free(&ed->tunnels);
    free(ed->paths);
    ed->paths = NULL;
    ed->path_index = ed->dragging = ed->tunnel_paint_dragging = 0;
    ed->anchor = -1;
    ed->tunnel_drag_enemy = -1;
}

int editor_steps(const EdAnchor *a, const EdAnchor *b) { return (int)round(hypot(a->x - b->x, a->z - b->z)); }

/* An ordered chain has no detached edges. Check both ends, clearance for the
   chamber transitions, grade and bend at each interior pin. */
static int path_length(const EdPath *q, const TvTunnelPortal *p)
{
    if (!q || q->count < 2 || q->count > EDITOR_ANCHORS) return 0;
    const EdAnchor *first = q->pins, *last = first + q->count - 1;
    if (first->x != tv_world_to_map(p->entrance[0]) || first->z != tv_world_to_map(p->entrance[2]) ||
        last->x != tv_world_to_map(p->exit[0]) || last->z != tv_world_to_map(p->exit[2]) || first->cave ||
        last->cave || first->y || last->y)
        return 0;
    /* Wide, shallow Alien corridors need gentler turns and transitions. */
    if (q->native && q->count == 2) return 1;
    int wide = !SDL_strcasecmp(q->reference, "ALIEN-T1.LVL");
    double max_grade = wide ? 1.0 / 3 : 0.5;
    double min_cos = wide ? 0.5 : 0;
    int total = 0;
    for (const EdAnchor *a = first; a <= last; ++a) {
        if (!(a->x >= 0 && a->x < 256 && a->z >= 0 && a->z < 256 && a->y >= -32 && a->y <= 0)) return 0;
        if (a == first) continue;
        const EdAnchor *b = a - 1;
        int n = editor_steps(a, b);
        if (!n || fabs(a->y - b->y) > n * max_grade) return 0;
        if (a->cave) {
            /* Room portals are two separate pins, one grid step on each
               side. They move with the room, never with adjoining links. */
            if (a - first < 2 || last - a < 2 || n != 1 || editor_steps(a, a + 1) != 1 || b->cave ||
                a[1].cave || a[-2].cave || a[2].cave || b->y != a->y || a[1].y != a->y ||
                b->x + a[1].x != 2 * a->x || b->z + a[1].z != 2 * a->z)
                return 0;
        }
        if (a != last) {
            double dot = (a->x - b->x) * (a[1].x - a->x) + (a->z - b->z) * (a[1].z - a->z);
            if (dot < min_cos * hypot(a->x - b->x, a->z - b->z) * hypot(a[1].x - a->x, a[1].z - a->z))
                return 0;
        }
        total += n;
    }
    return total >= 4 && total <= EDITOR_SEGMENTS ? total : 0;
}

int editor_tunnels_valid(const TvEditor *ed)
{
    if (ed->tunnels.count && (!ed->paths || !ed->tunnels.portals)) return 0;
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        const EdPath *q = &ed->paths[i];
        if (!path_length(q, &ed->tunnels.portals[i])) return 0;
        for (int j = 0; j < q->count; ++j)
            if (q->pins[j].cave && !q->pins[j].walls_closed) return 0;
    }
    return 1;
}

void tv_editor_bind_tunnels(TvEditor *ed, const TvTunnelPortals *portals)
{
    editor_tunnels_clear(ed);
    if (!portals || !portals->count) return;
    ed->paths = calloc(portals->count, sizeof(EdPath));
    ed->tunnels.portals = calloc(portals->count, sizeof(TvTunnelPortal));
    if (!ed->paths || !ed->tunnels.portals) {
        editor_tunnels_clear(ed);
        return;
    }
    memcpy(ed->tunnels.portals, portals->portals, portals->count * sizeof(TvTunnelPortal));
    ed->tunnels.count = portals->count;
    for (size_t i = 0; i < portals->count; ++i) {
        const TvTunnelPortal *p = portals->portals + i;
        EdPath *q = ed->paths + i;
        init_path(q, p, kThemes[clamp_theme(ed->theme_index)].tunnel_level);
        q->native = 1;
        char name[64];
        snprintf(name, sizeof name, "DATA\\%.*s.TNL", (int)strcspn(p->level, "."), p->level);
        char *data = (char *)editor_read_resource(ed->pod_path, name, NULL);
        char *line = data ? strstr(data, ";EDPATH ") : NULL;
        EdPath saved;
        memset(&saved, 0, sizeof(saved));
        unsigned in_tile = 0, out_tile = 0;
        if (line && sscanf(line, ";EDPATH %d %u %u", &saved.count, &in_tile, &out_tile) >= 1 &&
            saved.count >= 2 && saved.count <= EDITOR_ANCHORS) {
            int j;
            char *cursor = line;
            for (j = 0; j < saved.count; ++j) {
                EdAnchor *a = &saved.pins[j];
                cursor = strstr(cursor + 1, ";PIN ");
                if (!cursor ||
                    sscanf(cursor, ";PIN %lf %lf %lf %d %d %d %d %d", &a->x, &a->y, &a->z, &a->cave,
                           &a->walls_closed, &a->wall_group, &a->floor_group, &a->entity) != 8 ||
                    (unsigned)a->wall_group > 3 || (unsigned)a->floor_group > 3 || a->entity < -1 ||
                    a->entity > 1)
                    break;
            }
            if (j == saved.count && path_length(&saved, p)) {
                if (in_tile < ed->terrain->texture_count) saved.underlay[0] = (unsigned char)in_tile;
                if (out_tile < ed->terrain->texture_count) saved.underlay[1] = (unsigned char)out_tile;
                SDL_strlcpy(saved.reference, q->reference, sizeof saved.reference);
                /* Restore optional per-segment texture groups, obstacles, and free enemies. */
                for (char *g = strstr(line, ";SEGGRP "); g; g = strstr(g + 1, ";SEGGRP ")) {
                    int seg = -1, grp = 0;
                    if (sscanf(g, ";SEGGRP %d %d", &seg, &grp) == 2 && seg >= 0 && seg < EDITOR_SEGMENTS &&
                        grp >= 0 && grp < EDITOR_TUNNEL_MAX_GROUPS)
                        saved.seg_group[seg] = (unsigned char)grp;
                }
                for (char *o = strstr(line, ";OBS "); o; o = strstr(o + 1, ";OBS ")) {
                    int seg = -1, ot = 0, otex = 0;
                    if (sscanf(o, ";OBS %d %d %d", &seg, &ot, &otex) == 3 && seg >= 0 &&
                        seg < EDITOR_SEGMENTS && ot >= 0 && ot <= 30 && otex >= 0) {
                        saved.obs_type[seg] = (short)ot;
                        saved.obs_tex[seg] = (short)otex;
                    }
                }
                for (char *en = strstr(line, ";ENM "); en && saved.enemy_count < EDITOR_TUNNEL_MAX_ENEMIES;
                     en = strstr(en + 1, ";ENM ")) {
                    EdTunnelEnemy e = { 0 };
                    if (sscanf(en, ";ENM %lf %lf %lf %d %d %lf %lf", &e.x, &e.y, &e.z, &e.def_index,
                               &e.seg_index, &e.lateral, &e.depth_t) == 7 &&
                        e.def_index >= 0 && e.def_index <= 1 && e.seg_index >= 0 &&
                        e.seg_index < EDITOR_SEGMENTS) {
                        saved.enemies[saved.enemy_count++] = e;
                    }
                }
                sync_path_decorations(&saved);
                *q = saved;
            }
        }
        free(data);
    }
    clear_undo(ed);
    push_undo(ed);
}

/* TNL uses longitudinal progress, with lateral and vertical offsets in
   1/4096 units. Sample each shared ring once to avoid cracks. */
int tv_editor_build_tunnel(const TvEditor *ed, size_t index, TvTunnel *out)
{
    if (!out || index >= ed->tunnels.count || !editor_tunnels_valid(ed)) return 0;
    const EdPath *q = ed->paths + index;
    if (q->native) return tv_tunnel_load(ed->pod_path, ed->tunnels.portals[index].level, out);
    const EdAnchor *start = q->pins, *end = start + q->count - 1;
    double dx = end->x - start->x, dz = end->z - start->z, span = hypot(dx, dz);
    TvTunnel base = { 0 };
    if (!span || !tv_tunnel_load(ed->pod_path, q->reference, &base)) return 0;
    if (!base.count) {
        tv_tunnel_free(&base);
        return 0;
    }
    int count = path_length(q, &ed->tunnels.portals[index]);
    *out = (TvTunnel){ .segments = calloc((size_t)count, sizeof(TvTunnelSegment)) };
    if (!out->segments) {
        tv_tunnel_free(&base);
        return 0;
    }
    const TvTunnelSegment *pattern = base.segments;
    int max_tex = 0;
    for (size_t bi = 0; bi < base.count; ++bi) {
        for (int f = 0; f < base.segments[bi].face_count; ++f)
            if (base.segments[bi].faces[f] > max_tex) max_tex = base.segments[bi].faces[f];
        if (base.segments[bi].obstacle_texture > max_tex) max_tex = base.segments[bi].obstacle_texture;
    }
    int x = pattern->x0, y = pattern->y0, rx = pattern->start_rx, ry = pattern->start_ry;
    int seg_idx = 0;
    for (const EdAnchor *a = start; a < end; ++a) {
        const EdAnchor *b = a + 1;
        int steps = editor_steps(a, b);
        for (int j = 1; j <= steps; ++j, ++seg_idx) {
            double t = (double)j / steps;
            double wx = a->x - start->x + t * (b->x - a->x);
            double wz = a->z - start->z + t * (b->z - a->z);
            TvTunnelSegment *s = &out->segments[out->count++];
            *s = *pattern;
            s->x0 = x;
            s->y0 = y;
            s->start_rx = rx;
            s->start_ry = ry;
            x = pattern->x0 + (int)round(4096 * (wx * dz - wz * dx) / span);
            y = pattern->y0 + (int)round(4096 * (a->y + t * (b->y - a->y)));
            const EdAnchor *room = b->cave ? b : a->cave ? a : NULL;
            int extra = b->cave ? 2048 : (b < end && b[1].cave) || a->cave ? 1024 : 0;
            if (j != steps) extra = 0;
            rx = pattern->start_rx + SDL_min(pattern->start_rx, extra);
            ry = pattern->start_ry + SDL_min(pattern->start_ry, extra);
            s->x1 = x;
            s->y1 = y;
            s->end_rx = rx;
            s->end_ry = ry;
            s->rotation = s->missing = 0;
            if (seg_idx < EDITOR_SEGMENTS && q->obs_type[seg_idx] > 0) {
                s->obstacle = q->obs_type[seg_idx];
                s->obstacle_texture = SDL_clamp(q->obs_tex[seg_idx], 0, max_tex);
            } else {
                s->obstacle = s->obstacle_texture = 0;
            }
            s->exit_start_angle = s->start_angle;
            s->exit_end_angle = s->end_angle;
            /* Apply whole-element theme-matched texture group. */
            TunnelTexGroup grp;
            int gidx = seg_idx < EDITOR_SEGMENTS ? q->seg_group[seg_idx] : 0;
            if (editor_tunnel_get_group(ed, gidx, &grp)) {
                for (int f = 0; f < s->face_count; ++f) {
                    int tid = grp.faces[f % grp.face_count];
                    s->faces[f] = SDL_clamp(tid, 0, max_tex);
                }
            }
            if (room && (room->wall_group != gidx || room->floor_group != gidx)) {
                TunnelTexGroup wg, fg;
                int have_w = editor_tunnel_get_group(ed, room->wall_group, &wg);
                int have_f = editor_tunnel_get_group(ed, room->floor_group, &fg);
                for (int f = 0; f < s->face_count; ++f) {
                    int floor_face =
                        sin((s->start_angle / 65536.0 + (f + 0.5) / s->face_count) * 6.28318530718) < -0.7;
                    if (floor_face && have_f)
                        s->faces[f] = SDL_clamp(fg.faces[f % fg.face_count], 0, max_tex);
                    else if (!floor_face && have_w)
                        s->faces[f] = SDL_clamp(wg.faces[f % wg.face_count], 0, max_tex);
                }
            }
        }
    }
    tv_tunnel_free(&base);
    return 1;
}

static int editor_pin(TvEditor *ed, int leg, double x, double z, int cave)
{
    EdPath *q = &ed->paths[ed->path_index];
    int added = cave ? 3 : 1;
    if (leg < 0 || leg >= q->count - 1 || q->count + added > EDITOR_ANCHORS) return 0;
    EdPath next = *q;
    EdAnchor *a = next.pins + leg, *b = a + 1;
    double span = hypot(b->x - a->x, b->z - a->z);
    if (!span || a->cave || b->cave) return 0;
    double t = hypot(x - a->x, z - a->z) / span;
    double dx = round((b->x - a->x) / span), dz = round((b->z - a->z) / span);
    EdAnchor center = { .x = floor(x) + .5,
                        .z = floor(z) + .5,
                        .y = round(a->y + t * (b->y - a->y)),
                        .walls_closed = 1,
                        .entity = -1 };
    memmove(b + added, b, (size_t)(q->count - leg - 1) * sizeof(*b));
    *b = center;
    if (cave) {
        b->x -= dx;
        b->z -= dz;
        b[1] = b[2] = center;
        b[1].cave = 1;
        b[2].x += dx;
        b[2].z += dz;
    }
    next.native = 0;
    next.count += added;
    if (!path_length(&next, &ed->tunnels.portals[ed->path_index])) return 0;
    sync_path_decorations(&next);
    *q = next;
    ed->anchor = leg + 1 + !!cave;
    editor_mark_tunnels_dirty(ed);
    return 1;
}

static double origin_x(TvEditor *ed) { return (ed->camera.width + 340) * .5; }
static double origin_z(TvEditor *ed) { return ed->camera.height * .5; }

static int endpoint(const EdPath *q, int pin) { return pin == 0 || pin == q->count - 1; }

/* Commit the terrain change only on release. The intervening tiles should
   retain their height and texture, even during a long drag. */
static void commit_endpoint(TvEditor *ed, const EdAnchor *a)
{
    int out = ed->anchor != 0;
    TvTunnelPortal *portal = ed->tunnels.portals + ed->path_index;
    int32_t *position = out ? portal->exit : portal->entrance;
    ed->terrain->tiles[anchor_tile(&ed->drag_origin)] = ed->paths[ed->path_index].underlay[out];
    flatten_ground_under(ed->terrain, a->x, a->z, 1);
    stamp_endpoint(ed, ed->path_index, out);
    editor_mark_terrain_dirty(ed);
    sync_terrain_gpu(ed);
    position[1] = (int32_t)(tv_terrain_height(ed->terrain, a->x, a->z) * 1048576.0);
    int ordinal = 0;
    for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
        TvWaypoint *w = ed->mission->waypoints + i;
        if (w->type != (out ? 4 : 1) || ordinal++ != ed->path_index) continue;
        w->x = position[0];
        w->y = position[1];
        w->z = position[2];
        break;
    }
}

static int move_endpoint(TvEditor *ed, EdPath *next, const EdAnchor *a)
{
    if (a->x < 0 || a->x >= 256 || a->z < 0 || a->z >= 256) return 0;
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        const EdPath *other = ed->paths + i;
        for (int j = 0; j < other->count; j += other->count - 1) {
            if (i == (size_t)ed->path_index && j == ed->anchor) continue;
            if (anchor_tile(a) == anchor_tile(other->pins + j)) return 0;
        }
    }
    TvTunnelPortal portal = ed->tunnels.portals[ed->path_index];
    int32_t *position = ed->anchor ? portal.exit : portal.entrance;
    position[0] = (int32_t)(a->x * 1048576.0);
    position[2] = (int32_t)(a->z * 1048576.0);
    if (!path_length(next, &portal)) return 0;
    ed->tunnels.portals[ed->path_index] = portal;
    return 1;
}

void editor_finish_drag(TvEditor *ed)
{
    if (ed->tunnel_paint_dragging) {
        ed->tunnel_paint_dragging = 0;
        push_undo(ed);
    }
    if (ed->tunnel_drag_enemy >= 0) {
        ed->tunnel_drag_enemy = -1;
        push_undo(ed);
    }
    if (!ed->dragging) return;
    EdPath *q = ed->paths + ed->path_index;
    ed->dragging = 0;
    const EdAnchor *a = q->pins + ed->anchor;
    if (ed->drag_inserted || a->x != ed->drag_origin.x || a->z != ed->drag_origin.z ||
        a->y != ed->drag_origin.y) {
        if (endpoint(q, ed->anchor)) commit_endpoint(ed, a);
        editor_mark_tunnels_dirty(ed);
        push_undo(ed);
    }
}

void editor_tunnel_event(TvEditor *ed, const SDL_Event *ev, int hovered)
{
    if (!ed || !ed->paths || !ed->tunnels.count) return;
    EdPath *q = &ed->paths[ed->path_index];
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_UP && ev->button.button == SDL_BUTTON_LEFT &&
        (ed->dragging || ed->tunnel_paint_dragging || ed->tunnel_drag_enemy >= 0)) {
        editor_finish_drag(ed);
        return;
    }
    if (hovered || ((ed->dragging || ed->tunnel_paint_dragging || ed->tunnel_drag_enemy >= 0) &&
                    ev->type != SDL_EVENT_MOUSE_MOTION))
        return;
    if (ev->type == SDL_EVENT_MOUSE_WHEEL) {
        ed->zoom = SDL_clamp(ed->zoom * pow(1.15, ev->wheel.y), 3, 64);
        return;
    }
    int motion = ev->type == SDL_EVENT_MOUSE_MOTION;
    if (!motion && ev->type != SDL_EVENT_MOUSE_BUTTON_DOWN) return;
    double mx = motion ? ev->motion.x : ev->button.x;
    double my = motion ? ev->motion.y : ev->button.y;
    double x = ed->center_x + (mx - origin_x(ed)) / ed->zoom;
    double z = ed->center_z - (my - origin_z(ed)) / ed->zoom;
    if (motion) {
        if (ed->tunnel_paint_dragging) {
            double seg_d = 1e9;
            int seg = pick_segment(q, x, z, &seg_d, NULL, NULL, NULL);
            if (seg >= 0 && seg_d < 1.5)
                editor_tunnel_apply_group_to_segment(ed, (size_t)ed->path_index, seg, ed->tunnel_tex_group);
            return;
        }
        if (ed->tunnel_drag_enemy >= 0 && ed->tunnel_drag_enemy < q->enemy_count) {
            EdTunnelEnemy *en = &q->enemies[ed->tunnel_drag_enemy];
            double ym = en->y;
            segment_geometry(q, en->seg_index, NULL, NULL, NULL, NULL, &ym, NULL, NULL);
            en->y = SDL_clamp(ed->tunnel_drag_enemy_y + (ed->drag_y - my) / (ed->zoom * 4.0), ym - 0.5,
                              ym + 0.5);
            editor_mark_tunnels_dirty(ed);
            return;
        }
        if (!ed->dragging) return;
        EdPath next = *q;
        EdAnchor *a = next.pins + ed->anchor, prev = *a;
        if (ed->drag_height)
            a->y = SDL_clamp(ed->drag_origin.y + round((ed->drag_y - my) / ed->zoom), -32, 0);
        else {
            a->x = floor(x) + .5;
            a->z = floor(z) + .5;
        }
        if (a->cave) {
            for (int d = -1; d <= 1; d += 2) {
                a[d].x += a->x - prev.x;
                a[d].z += a->z - prev.z;
                a[d].y = a->y;
            }
        }
        if (endpoint(q, ed->anchor) ? move_endpoint(ed, &next, a)
                                    : path_length(&next, &ed->tunnels.portals[ed->path_index])) {
            sync_path_decorations(&next);
            *q = next;
        } else {
            set_status(ed, "Bend, slope or length exceeds the limit");
        }
        return;
    }

    /* Whole-element texture painting, obstacle placement, and free enemy placement tools. */
    if (ev->button.button == SDL_BUTTON_LEFT && ed->tunnel_tool == TUNNEL_TOOL_TEXTURE) {
        double seg_d = 1e9;
        int seg = pick_segment(q, x, z, &seg_d, NULL, NULL, NULL);
        if (seg >= 0 && seg_d < 1.5) {
            editor_tunnel_apply_group_to_segment(ed, (size_t)ed->path_index, seg, ed->tunnel_tex_group);
            ed->tunnel_paint_dragging = 1;
        }
        return;
    }
    if (ev->button.button == SDL_BUTTON_LEFT && ed->tunnel_tool == TUNNEL_TOOL_OBSTACLE) {
        double seg_d = 1e9;
        int seg = pick_segment(q, x, z, &seg_d, NULL, NULL, NULL);
        if (seg >= 0 && seg_d < 1.5)
            editor_tunnel_place_obstacle(ed, (size_t)ed->path_index, seg, ed->tunnel_obstacle_idx);
        return;
    }
    if (ev->button.button == SDL_BUTTON_LEFT && ed->tunnel_tool == TUNNEL_TOOL_ENEMY) {
        int depth_mod = ed->pad_depth || (SDL_GetModState() & SDL_KMOD_SHIFT);
        if (depth_mod) {
            int best_en = -1;
            double best_d = 1.0;
            for (int i = 0; i < q->enemy_count; ++i) {
                double d = hypot(q->enemies[i].x - x, q->enemies[i].z - z);
                if (d < best_d) {
                    best_d = d;
                    best_en = i;
                }
            }
            if (best_en >= 0) {
                ed->tunnel_drag_enemy = best_en;
                ed->tunnel_drag_enemy_y = q->enemies[best_en].y;
                ed->drag_y = (int)my;
                return;
            }
        }
        if (!editor_tunnel_place_enemy(ed, (size_t)ed->path_index, x, z, ed->tunnel_enemy_idx))
            set_status(ed, "Click inside a tunnel segment or cave chamber");
        return;
    }

    /* Right-click removes nearest subterranean enemy or obstacle first, then falls back to pins/caves. */
    if (ev->button.button == SDL_BUTTON_RIGHT) {
        if (editor_tunnel_remove_nearest_item(ed, (size_t)ed->path_index, x, z, 1.0)) return;
    }

    int leg = -1, pin = -1;
    int nearest = ed->path_index, selected = ed->path_index;
    double best = 1e9, distance = 1e9, px = 0, pz = 0;
    for (size_t route = 0; route < ed->tunnels.count; ++route) {
        const EdPath *path = ed->paths + route;
        for (int i = 0; i < path->count; ++i) {
            const EdAnchor *a = path->pins + i;
            double d = hypot(a->x - x, a->z - z);
            if (d < distance && (d * ed->zoom < 9 || (a->cave && d < 1.5))) {
                pin = i;
                distance = d;
                selected = (int)route;
            }
            if (i + 1 == path->count) break;
            double dx = a[1].x - a->x, dz = a[1].z - a->z;
            double len2 = dx * dx + dz * dz;
            if (len2 == 0) continue;
            double t = SDL_clamp(((x - a->x) * dx + (z - a->z) * dz) / len2, 0, 1);
            d = hypot(x - a->x - t * dx, z - a->z - t * dz);
            if (d < best) {
                best = d;
                nearest = (int)route;
                leg = i;
                px = a->x + t * dx;
                pz = a->z + t * dz;
            }
        }
    }
    if ((ed->tunnel_tool == TUNNEL_TOOL_CAVE || (ed->tunnel_tool == TUNNEL_TOOL_PIN && pin < 0)) &&
        ev->button.button == SDL_BUTTON_LEFT) {
        selected = nearest;
        pin = -1;
    } else if (pin < 0 && best * ed->zoom < 10)
        selected = nearest;
    ed->path_index = selected;
    q = ed->paths + selected;
    if (pin > 0 && q->pins[pin - 1].cave)
        --pin;
    else if (pin >= 0 && pin + 1 < q->count && q->pins[pin + 1].cave)
        ++pin;
    ed->anchor = pin;
    if (ev->button.button == SDL_BUTTON_RIGHT) {
        if (pin <= 0 || pin >= q->count - 1) return;
        EdPath next = *q;
        int removed = q->pins[pin].cave ? 3 : 1;
        if (removed == 3) --pin;
        memmove(next.pins + pin, next.pins + pin + removed, (size_t)(q->count - pin - removed) * sizeof(EdAnchor));
        next.count -= removed;
        if (path_length(&next, &ed->tunnels.portals[ed->path_index])) {
            sync_path_decorations(&next);
            *q = next;
            ed->anchor = -1;
            editor_mark_tunnels_dirty(ed);
            push_undo(ed);
        }
    } else if (ev->button.button == SDL_BUTTON_LEFT) {
        ed->drag_inserted = 0;
        if (pin < 0) {
            int cave = ed->tunnel_tool == TUNNEL_TOOL_CAVE;
            if (!cave && best * ed->zoom > 12) return;
            if (!editor_pin(ed, leg, px, pz, cave)) {
                set_status(ed, "Choose a longer straight stretch of tunnel");
                return;
            }
            ed->tunnel_tool = TUNNEL_TOOL_MOVE;
            if (cave) {
                push_undo(ed);
                return;
            }
            ed->drag_inserted = 1;
            pin = ed->anchor;
        }
        ed->dragging = 1;
        ed->drag_height = !endpoint(q, pin) && (ed->pad_depth || (SDL_GetModState() & SDL_KMOD_SHIFT));
        ed->drag_y = (int)my;
        ed->drag_origin = q->pins[pin];
        ed->tunnel_tool = TUNNEL_TOOL_MOVE;
    }
}

static void draw_textured_quad(SDL_Renderer *r, SDL_Texture *tex, float x0, float y0, float x1, float y1,
                               float x2, float y2, float x3, float y3, SDL_FColor tint)
{
    SDL_Vertex verts[4] = {
        { { x0, y0 }, tint, { 0.0f, 0.0f } },
        { { x1, y1 }, tint, { 1.0f, 0.0f } },
        { { x2, y2 }, tint, { 1.0f, 1.0f } },
        { { x3, y3 }, tint, { 0.0f, 1.0f } }
    };
    static const int indices[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(r, tex, verts, 4, indices, 6);
}

static void draw_topdown_obstacle(SDL_Renderer *r, int obs_type, double ox, double oy, double k,
                                  double sx0, double sz0, double sx1, double sz1)
{
    double dx = sx1 - sx0, dz = sz1 - sz0, len = hypot(dx, dz);
    if (len < 1e-6) return;
    double tx = dx / len, tz = dz / len;
    double nx = -tz, nz = tx;
    double mx = 0.5 * (sx0 + sx1), mz = 0.5 * (sz0 + sz1);
    double hw = 0.45, ht = 0.16;

    /* Helper lambda-equivalent: world -> screen */
#define WX(x) ((float)(ox + k * (x)))
#define WZ(z) ((float)(oy - k * (z)))

    if (obs_type == 14 || obs_type == 15) {
        /* Left or Right pillar/wall block on one side of the corridor */
        double s0 = obs_type == 14 ? -hw : 0.0;
        double s1 = obs_type == 14 ? 0.0 : hw;
        SDL_FColor col = { 1.0f, 0.78f, 0.22f, 0.92f };
        draw_textured_quad(r, NULL, WX(mx + nx * s0 - tx * ht), WZ(mz + nz * s0 - tz * ht),
                           WX(mx + nx * s1 - tx * ht), WZ(mz + nz * s1 - tz * ht),
                           WX(mx + nx * s1 + tx * ht), WZ(mz + nz * s1 + tz * ht),
                           WX(mx + nx * s0 + tx * ht), WZ(mz + nz * s0 + tz * ht), col);
        SDL_SetRenderDrawColor(r, 40, 28, 8, 255);
        SDL_RenderLine(r, WX(mx + nx * s0 - tx * ht), WZ(mz + nz * s0 - tz * ht),
                       WX(mx + nx * s1 + tx * ht), WZ(mz + nz * s1 + tz * ht));
    } else if (obs_type == 25) {
        /* Electric barrier: bright cyan-white zigzag */
        SDL_SetRenderDrawColor(r, 90, 245, 255, 255);
        float px0 = WX(mx - nx * hw), py0 = WZ(mz - nz * hw);
        float px1 = WX(mx - nx * (hw * 0.33) + tx * 0.14), py1 = WZ(mz - nz * (hw * 0.33) + tz * 0.14);
        float px2 = WX(mx + nx * (hw * 0.33) - tx * 0.14), py2 = WZ(mz + nz * (hw * 0.33) - tz * 0.14);
        float px3 = WX(mx + nx * hw), py3 = WZ(mz + nz * hw);
        SDL_RenderLine(r, px0, py0, px1, py1);
        SDL_RenderLine(r, px1, py1, px2, py2);
        SDL_RenderLine(r, px2, py2, px3, py3);
    } else if (obs_type == 30) {
        /* Iris gate: octagonal/square housing with center opening */
        float cx = WX(mx), cy = WZ(mz);
        float rad = (float)(k * 0.42);
        SDL_FRect outer = { cx - rad, cy - rad, rad * 2, rad * 2 };
        SDL_FRect inner = { cx - rad * 0.45f, cy - rad * 0.45f, rad * 0.9f, rad * 0.9f };
        SDL_SetRenderDrawColor(r, 255, 200, 75, 255);
        SDL_RenderRect(r, &outer);
        SDL_SetRenderDrawColor(r, 14, 22, 32, 255);
        SDL_RenderFillRect(r, &inner);
        SDL_SetRenderDrawColor(r, 255, 230, 120, 255);
        SDL_RenderRect(r, &inner);
    } else if (obs_type == 19) {
        /* Jaws: opposing triangles on both walls */
        SDL_SetRenderDrawColor(r, 255, 165, 65, 255);
        SDL_RenderLine(r, WX(mx - nx * hw - tx * 0.2), WZ(mz - nz * hw - tz * 0.2), WX(mx - nx * 0.1),
                       WZ(mz - nz * 0.1));
        SDL_RenderLine(r, WX(mx - nx * hw + tx * 0.2), WZ(mz - nz * hw + tz * 0.2), WX(mx - nx * 0.1),
                       WZ(mz - nz * 0.1));
        SDL_RenderLine(r, WX(mx + nx * hw - tx * 0.2), WZ(mz + nz * hw - tz * 0.2), WX(mx + nx * 0.1),
                       WZ(mz + nz * 0.1));
        SDL_RenderLine(r, WX(mx + nx * hw + tx * 0.2), WZ(mz + nz * hw + tz * 0.2), WX(mx + nx * 0.1),
                       WZ(mz + nz * 0.1));
    } else if (obs_type == 16 || obs_type == 17) {
        /* Rotating gate: angled blade + central hub */
        SDL_SetRenderDrawColor(r, 255, 215, 70, 255);
        SDL_RenderLine(r, WX(mx - nx * hw - tx * 0.18), WZ(mz - nz * hw - tz * 0.18),
                       WX(mx + nx * hw + tx * 0.18), WZ(mz + nz * hw + tz * 0.18));
        if (obs_type == 17)
            SDL_RenderLine(r, WX(mx - nx * hw + tx * 0.18), WZ(mz - nz * hw + tz * 0.18),
                           WX(mx + nx * hw - tx * 0.18), WZ(mz + nz * hw - tz * 0.18));
        SDL_FRect hub = { WX(mx) - 3, WZ(mz) - 3, 6, 6 };
        SDL_RenderFillRect(r, &hub);
    } else if (obs_type == 2) {
        /* Blast door: solid orange-red barrier with X */
        SDL_FColor col = { 0.92f, 0.35f, 0.22f, 0.9f };
        draw_textured_quad(r, NULL, WX(mx - nx * hw - tx * ht), WZ(mz - nz * hw - tz * ht),
                           WX(mx + nx * hw - tx * ht), WZ(mz + nz * hw - tz * ht),
                           WX(mx + nx * hw + tx * ht), WZ(mz + nz * hw + tz * ht),
                           WX(mx - nx * hw + tx * ht), WZ(mz - nz * hw + tz * ht), col);
        SDL_SetRenderDrawColor(r, 255, 235, 160, 255);
        SDL_RenderLine(r, WX(mx - nx * hw - tx * ht), WZ(mz - nz * hw - tz * ht),
                       WX(mx + nx * hw + tx * ht), WZ(mz + nz * hw + tz * ht));
        SDL_RenderLine(r, WX(mx + nx * hw - tx * ht), WZ(mz + nz * hw - tz * ht),
                       WX(mx - nx * hw + tx * ht), WZ(mz - nz * hw + tz * ht));
    } else {
        /* Floor/Ceiling barrier or Sliding gate: solid cross-bar */
        SDL_FColor col = (obs_type == 8 || obs_type == 9 || obs_type == 10)
                             ? (SDL_FColor){ 0.95f, 0.85f, 0.30f, 0.9f }
                             : (SDL_FColor){ 0.88f, 0.68f, 0.25f, 0.9f };
        draw_textured_quad(r, NULL, WX(mx - nx * hw - tx * ht), WZ(mz - nz * hw - tz * ht),
                           WX(mx + nx * hw - tx * ht), WZ(mz + nz * hw - tz * ht),
                           WX(mx + nx * hw + tx * ht), WZ(mz + nz * hw + tz * ht),
                           WX(mx - nx * hw + tx * ht), WZ(mz - nz * hw + tz * ht), col);
        SDL_SetRenderDrawColor(r, 255, 245, 180, 255);
        SDL_RenderLine(r, WX(mx - nx * hw), WZ(mz - nz * hw), WX(mx + nx * hw), WZ(mz + nz * hw));
    }
#undef WX
#undef WZ
}

int tv_editor_draw_tunnel(TvEditor *ed)
{
    if (ed->mode != TV_EDITOR_MODE_TUNNEL) return 0;
    SDL_Renderer *r = ed->renderer;
    double k = ed->zoom, ox = origin_x(ed) - k * ed->center_x, oy = origin_z(ed) + k * ed->center_z;
    SDL_SetRenderDrawColor(r, 13, 22, 32, 255);
    SDL_RenderClear(r);
    for (int z = SDL_max(0, (int)((oy - ed->camera.height) / k)); z < 256 && oy - z * k >= 0; ++z)
        for (int x = SDL_max(0, (int)(-ox / k)); x < 256 && ox + x * k < ed->camera.width; ++x) {
            SDL_FRect rect = { (float)(ox + x * k), (float)(oy - (z + 1) * k), (float)(k - 1), (float)(k - 1) };
            SDL_Texture *tex = ed->tex_previews[ed->terrain->tiles[z * 256 + x]];
            if (!tex) continue;
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureAlphaMod(tex, 72);
            SDL_RenderTexture(r, tex, NULL, &rect);
            SDL_SetTextureAlphaMod(tex, 255);
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
        }
    for (size_t route = 0; route < ed->tunnels.count; ++route) {
        if (route == (size_t)ed->path_index) continue;
        const EdPath *other = ed->paths + route;
        for (int i = 1; i < other->count; ++i) {
            const EdAnchor *a = other->pins + i - 1, *b = a + 1;
            SDL_SetRenderDrawColor(r, 114, 144, 157, 255);
            SDL_RenderLine(r, (float)(ox + k * a->x), (float)(oy - k * a->z), (float)(ox + k * b->x),
                           (float)(oy - k * b->z));
            if (a->cave && !a->walls_closed) {
                SDL_SetRenderDrawColor(r, 255, 50, 45, 255);
                SDL_FRect gap = { (float)(ox + k * (a->x - 1)), (float)(oy - k * (a->z + 1)), (float)(2 * k),
                                  (float)(2 * k) };
                SDL_RenderRect(r, &gap);
            }
        }
    }
    EdPath *q = ed->paths + ed->path_index;
    int valid = path_length(q, &ed->tunnels.portals[ed->path_index]);
    int total_segs = editor_tunnel_segment_count(q);

    /* Render each tunnel segment with its actual floor texture in top-down view. */
    for (int s = 0; s < total_segs && s < EDITOR_SEGMENTS; ++s) {
        double sx0, sz0, sx1, sz1;
        if (!segment_geometry(q, s, &sx0, &sz0, &sx1, &sz1, NULL, NULL, NULL)) continue;
        double dx = sx1 - sx0, dz = sz1 - sz0, len = hypot(dx, dz);
        if (len < 1e-6) continue;
        double nx = -dz / len * 0.48, nz = dx / len * 0.48;
        float qx0 = (float)(ox + k * (sx0 - nx)), qy0 = (float)(oy - k * (sz0 - nz));
        float qx1 = (float)(ox + k * (sx0 + nx)), qy1 = (float)(oy - k * (sz0 + nz));
        float qx2 = (float)(ox + k * (sx1 + nx)), qy2 = (float)(oy - k * (sz1 + nz));
        float qx3 = (float)(ox + k * (sx1 - nx)), qy3 = (float)(oy - k * (sz1 - nz));

        TunnelTexGroup grp;
        int have_grp = editor_tunnel_get_group(ed, q->seg_group[s], &grp);
        SDL_Texture *floor_tex = editor_tunnel_group_preview(ed, q->seg_group[s]);
        if (floor_tex) {
            SDL_FColor tint = valid ? (SDL_FColor){ 1.0f, 1.0f, 1.0f, 1.0f }
                                    : (SDL_FColor){ 1.0f, 0.45f, 0.45f, 1.0f };
            draw_textured_quad(r, floor_tex, qx0, qy0, qx1, qy1, qx2, qy2, qx3, qy3, tint);
        } else {
            SDL_FColor fill = !valid ? (SDL_FColor){ 0.85f, 0.2f, 0.2f, 0.85f }
                              : have_grp
                                  ? (SDL_FColor){ grp.r / 255.0f, grp.g / 255.0f, grp.b / 255.0f, 0.85f }
                                  : (SDL_FColor){ 0.29f, 0.87f, 0.90f, 0.85f };
            draw_textured_quad(r, NULL, qx0, qy0, qx1, qy1, qx2, qy2, qx3, qy3, fill);
        }
        /* Subtle side walls & segment divider */
        if (!valid)
            SDL_SetRenderDrawColor(r, 255, 50, 45, 255);
        else if (have_grp)
            SDL_SetRenderDrawColor(r, grp.r, grp.g, grp.b, 255);
        else
            SDL_SetRenderDrawColor(r, 74, 222, 230, 255);
        SDL_RenderLine(r, qx0, qy0, qx3, qy3);
        SDL_RenderLine(r, qx1, qy1, qx2, qy2);
    }

    /* Render cave chambers with their actual floor texture. */
    for (int i = 0; i < q->count; ++i) {
        EdAnchor *a = q->pins + i;
        if (!a->cave) continue;
        float x = (float)(ox + k * a->x), y = (float)(oy - k * a->z);
        SDL_FRect room = { (float)(x - k), (float)(y - k), (float)(2 * k), (float)(2 * k) };
        SDL_Texture *cave_tex = editor_tunnel_group_preview(ed, a->floor_group);
        if (cave_tex) {
            SDL_RenderTexture(r, cave_tex, NULL, &room);
        } else {
            TunnelTexGroup fg;
            if (editor_tunnel_get_group(ed, a->floor_group, &fg))
                SDL_SetRenderDrawColor(r, fg.r / 2, fg.g / 2, fg.b / 2, 255);
            else
                SDL_SetRenderDrawColor(r, 37, 60 + 40 * a->floor_group, 88, 255);
            SDL_RenderFillRect(r, &room);
        }
        TunnelTexGroup wg;
        if (!a->walls_closed)
            SDL_SetRenderDrawColor(r, 255, 30, 30, 255);
        else if (editor_tunnel_get_group(ed, a->wall_group, &wg))
            SDL_SetRenderDrawColor(r, wg.r, wg.g, wg.b, 255);
        else
            SDL_SetRenderDrawColor(r, 170, 160 + 40 * a->wall_group, 240, 255);
        SDL_RenderRect(r, &room);
        for (int d = -1; d <= 1; d += 2) {
            SDL_FRect mouth = { (float)(ox + k * a[d].x - 4), (float)(oy - k * a[d].z - 4), 8, 8 };
            SDL_RenderFillRect(r, &mouth);
        }
    }

    /* Render obstacles on top of textured tunnel floors. */
    for (int s = 0; s < total_segs && s < EDITOR_SEGMENTS; ++s) {
        if (q->obs_type[s] <= 0) continue;
        double sx0, sz0, sx1, sz1;
        if (!segment_geometry(q, s, &sx0, &sz0, &sx1, &sz1, NULL, NULL, NULL)) continue;
        draw_topdown_obstacle(r, q->obs_type[s], ox, oy, k, sx0, sz0, sx1, sz1);
    }

    /* Interpolated step markers along centerline. */
    for (int i = 1; i < q->count; ++i) {
        EdAnchor *a = q->pins + i - 1, *b = a + 1;
        int n = editor_steps(a, b);
        SDL_SetRenderDrawColor(r, valid ? 220 : 255, valid ? 245 : 50, valid ? 255 : 45, 255);
        for (int j = 1; j < n; ++j) {
            double t = (double)j / n;
            SDL_FRect dot = { (float)(ox + k * (a->x + t * (b->x - a->x)) - 1.5),
                              (float)(oy - k * (a->z + t * (b->z - a->z)) - 1.5), 3, 3 };
            SDL_RenderFillRect(r, &dot);
        }
    }

    /* Pinned nodes and IN/OUT labels. */
    for (int i = 0; i < q->count; ++i) {
        EdAnchor *a = q->pins + i;
        float x = (float)(ox + k * a->x), y = (float)(oy - k * a->z);
        SDL_SetRenderDrawColor(r, 255, i == ed->anchor ? 255 : 174, i == ed->anchor ? 255 : 40, 255);
        SDL_FRect node = { x - 5, y - 5, 10, 10 };
        SDL_RenderFillRect(r, &node);
        if (a->entity >= 0) SDL_RenderDebugText(r, x - 4, y - 15, "*");
        if (!i || i == q->count - 1) SDL_RenderDebugText(r, x + 7, y - 4, i ? "OUT" : "IN");
    }

    /* Render freely placed subterranean enemies inside segments and chambers. */
    for (int i = 0; i < q->enemy_count; ++i) {
        const EdTunnelEnemy *e = &q->enemies[i];
        float ex = (float)(ox + k * e->x), ey = (float)(oy - k * e->z);
        SDL_SetRenderDrawColor(r, 255, 65, 55, 255);
        SDL_FRect mark = { ex - 4, ey - 4, 8, 8 };
        SDL_RenderFillRect(r, &mark);
        SDL_SetRenderDrawColor(r, 255, 240, 200, 255);
        SDL_RenderRect(r, &mark);
        if (k >= 10.0 && e->def_index >= 0 && e->def_index < ed->tunnel_enemy_count &&
            ed->tunnel_enemy_models[e->def_index][0]) {
            char short_name[16];
            size_t mlen = strcspn(ed->tunnel_enemy_models[e->def_index], ".");
            snprintf(short_name, sizeof(short_name), "%.*s", (int)mlen,
                     ed->tunnel_enemy_models[e->def_index]);
            SDL_RenderDebugText(r, ex + 6, ey - 4, short_name);
        }
    }
    return 1;
}
