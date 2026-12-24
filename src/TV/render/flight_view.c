/* The 3D flight view, split from game.c per the clean-code pass: the sky,
   terrain, models, pickups and projectiles of one frame, plus the session
   render settings (the ambient occlusion, the slope UV correction and the
   MSAA/anisotropy filter levels) it renders with. */
#include "flight_view.h"
#include "camera.h"
#include "cave.h"
#include "texture.h"
#include "terrain_atlas.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RANGE = TV_FLIGHT_TERRAIN_RADIUS };

static int is_alien_hull_terrain(const TvTerrain *terrain)
{
    if (!terrain) return 0;
    for (size_t i = 0; i < terrain->texture_count; i++) {
        const char *tn = terrain->texture_names[i];
        if (SDL_strcasestr(tn, "APANEL") != NULL
            || SDL_strcasestr(tn, "CHIP1A") != NULL
            || SDL_strcasestr(tn, "GIGFANG") != NULL)
            return 1;
    }
    return 0;
}

static int is_arctic_terrain(const TvTerrain *terrain)
{
    if (!terrain) return 0;
    for (size_t i = 0; i < terrain->texture_count; i++) {
        const char *tn = terrain->texture_names[i];
        if (SDL_strcasestr(tn, "ICEBASE") != NULL
            || SDL_strcasestr(tn, "MARK0") != NULL
            || SDL_strcasestr(tn, "ICEHOLE") != NULL)
            return 1;
    }
    return 0;
}

static int is_desert_terrain(const TvTerrain *terrain)
{
    if (!terrain) return 0;
    for (size_t i = 0; i < terrain->texture_count; i++) {
        if (SDL_strcasestr(terrain->texture_names[i], "GOODSAND") != NULL
            || SDL_strcasestr(terrain->texture_names[i], "DESERT") != NULL)
            return 1;
    }
    return 0;
}

static int is_mine_crater_terrain(const TvTerrain *terrain)
{
    if (!terrain) return 0;
    for (size_t i = 0; i < terrain->texture_count; i++) {
        if (SDL_strcasestr(terrain->texture_names[i], "GBUBBLE") != NULL
            || SDL_strcasestr(terrain->texture_names[i], "MINETEX") != NULL)
            return 1;
    }
    return 0;
}

static int ambient_occlusion = 1;
/* The anti-aliasing sample count and the anisotropic filtering level
   (0 = off). The filtering softens the textures and is opt-in: the default
   keeps the pixel-exact original look. */
static int filter_msaa, filter_anisotropy;

void tv_flight_view_set_ambient_occlusion(int enable) { ambient_occlusion = enable; }
void tv_flight_view_set_filter(int msaa_samples, int anisotropy)
{
    filter_msaa = msaa_samples;
    filter_anisotropy = anisotropy;
}
int tv_flight_view_filter_msaa(void) { return filter_msaa; }
int tv_flight_view_filter_anisotropy(void) { return filter_anisotropy; }
void tv_flight_view_set_raytracing(int mode) { tv_gpu_scene_set_raytracing(mode); }
int tv_flight_view_raytracing(void) { return tv_gpu_scene_raytracing(); }

/* The scene preset for the next tv_gpu_scene_create: the MSAA sample count
   and the surface sampler follow the persisted filter settings; the
   anisotropic filtering (0 = pixel-exact) is opt-in. */
void tv_flight_view_scene_preset(SDL_Renderer *renderer)
{
    int msaa = filter_msaa == 2 ? SDL_GPU_SAMPLECOUNT_2
        : filter_msaa == 4 ? SDL_GPU_SAMPLECOUNT_4
        : filter_msaa == 8 ? SDL_GPU_SAMPLECOUNT_8 : SDL_GPU_SAMPLECOUNT_1;
    (void)renderer;
    tv_gpu_scene_preset(msaa, filter_anisotropy);
}

const TvFighter *tv_world_object_pose(const TvTerrain *terrain, const TvObjects *objects,
                                      const TvFighter *fighters, const TvTank *tanks,
                                      size_t index, int32_t cave_boss, TvFighter *scratch)
{
    const TvObject *obj = &objects->objects[index];
    const TvObjectDefinition *def = &objects->definitions[obj->definition];
    if (fighters && fighters[index].enabled) return &fighters[index];
    if (tanks && tanks[index].pose.enabled) return &tanks[index].pose;
    if ((index == (size_t)cave_boss && def->logic == 0x1f)
        || (cave_boss >= 0 && def->logic == 34)) {
        double x = tv_world_to_map(obj->x), z = tv_world_to_map(obj->z);
        /* GAME.EXE 0x289f5 (logic 34, MCORE ceiling hitzones): hang upside down
           from the cave ceiling (pitch = -0x8000 = -pi) so the [0, +0.143] mesh
           protrudes downward into the room instead of sitting inside solid rock. */
        *scratch = (TvFighter){.enabled = 1, .x = tv_world_offset_to_map(obj->x, def->offset_x),
            .y = tv_cave_ceiling(terrain, x, z), .z = tv_world_offset_to_map(obj->z, def->offset_z),
            .yaw = obj->yaw * (6.283185307179586 / 65536.0),
            .pitch = def->logic == 34 ? -3.141592653589793 : 0.0};
        return scratch;
    }
    return NULL;
}

int32_t tv_cave_boss_id(const TvMission *mission, const TvRoute *route, TvWorldSpace space)
{
    if (space == TV_SPACE_CAVE && route->waypoint < mission->waypoint_count
        && mission->waypoints[route->waypoint].type == 5)
        return mission->waypoints[route->waypoint].boss_id;
    return -1;
}

int tv_flight_surface_item_add(TvFlightDrawItem **items, size_t *count, size_t *capacity,
                               const TvFlightCamera *camera, double x, double z, double radius,
                               size_t index, int kind, int range)
{
    int cx = (int)floor(camera->x), cz = (int)floor(camera->z);
    int left = (int)floor(fmax(cx - range, x - radius));
    int right = (int)floor(fmin(cx + range, x + radius));
    int top = (int)floor(fmax(cz - range, z - radius));
    int bottom = (int)floor(fmin(cz + range, z + radius));
    /* GPU depth testing handles object/terrain occlusion without per-tile model slices. */
    if (camera->gpu && kind == 1 && left <= right && top <= bottom) {
        right = left;
        bottom = top;
    }
    for (int tz = top; tz <= bottom; ++tz) for (int tx = left; tx <= right; ++tx) {
        if (*count == *capacity) {
            size_t next = *capacity ? *capacity * 2 : 256;
            TvFlightDrawItem *grown;
            if (next < *capacity || next > SIZE_MAX / sizeof(**items)) {
                fprintf(stderr, "Too many surface geometry slices\n"); return 0;
            }
            grown = realloc(*items, next * sizeof(**items));
            if (!grown) { fprintf(stderr, "Cannot allocate surface geometry slices\n"); return 0; }
            *items = grown; *capacity = next;
        }
        /* Along a viewing ray, grid cells are visited in monotone Manhattan order. */
        (*items)[(*count)++] = (TvFlightDrawItem){abs(tx - cx) + abs(tz - cz), tx, tz, index, kind};
    }
    return 1;
}

enum { TERRAIN_GPU_VERTICES_PER_TILE = TV_TERRAIN_SUBDIVISIONS * TV_TERRAIN_SUBDIVISIONS * 6 };

static float sample_height_grid(const float *grid, unsigned size, float fx, float fz)
{
    float wx = fx - floorf(fx / (float)size) * (float)size;
    float wz = fz - floorf(fz / (float)size) * (float)size;
    unsigned x0 = (unsigned)wx % size;
    unsigned z0 = (unsigned)wz % size;
    unsigned x1 = (x0 + 1u) % size;
    unsigned z1 = (z0 + 1u) % size;
    float tx = wx - floorf(wx);
    float tz = wz - floorf(wz);
    float h00 = grid[(size_t)z0 * size + x0];
    float h10 = grid[(size_t)z0 * size + x1];
    float h01 = grid[(size_t)z1 * size + x0];
    float h11 = grid[(size_t)z1 * size + x1];
    float hx0 = h00 + (h10 - h00) * tx;
    float hx1 = h01 + (h11 - h01) * tx;
    return hx0 + (hx1 - hx0) * tz;
}

/* Precomputes soft mountain sun visibility [0..1] across the periodic terrain
   heightfield along the outdoor sun direction (-0.48, 0.80, 0.36). */
static float *build_terrain_shadow_grid(const float *hgrid, unsigned size, unsigned sh_size)
{
    float *shadow = malloc((size_t)sh_size * sh_size * sizeof(*shadow));
    if (!shadow) return NULL;
    const float ux = -0.80f;
    const float uz = 0.60f;
    const float rise = 0.80f / 0.60f;
    const float grid_per_tile = (float)TV_TERRAIN_SUBDIVISIONS;
    const float scale = (float)size / (float)sh_size;
    for (unsigned sz = 0; sz < sh_size; ++sz) {
        const float gz = (float)sz * scale;
        for (unsigned sx = 0; sx < sh_size; ++sx) {
            const float gx = (float)sx * scale;
            const float base_h = sample_height_grid(hgrid, size, gx, gz);
            float vis = 1.0f;
            for (int step = 1; step <= 28; ++step) {
                const float dist = (float)step * 0.30f;
                const float ray_h = base_h + rise * dist;
                if (ray_h > 8.2f) break;
                const float sample_h = sample_height_grid(hgrid, size,
                    gx + ux * dist * grid_per_tile,
                    gz + uz * dist * grid_per_tile);
                const float occl = sample_h - ray_h;
                if (occl > 0.0f) {
                    const float softness = 0.16f + dist * 0.07f;
                    const float v = 1.0f - occl / softness;
                    if (v <= 0.0f) { vis = 0.0f; break; }
                    if (v < vis) vis = v;
                }
            }
            shadow[(size_t)sz * sh_size + sx] = vis;
        }
    }
    return shadow;
}

static Uint16 float_to_half(float value)
{
    Uint32 bits;
    memcpy(&bits, &value, sizeof(bits));
    Uint32 sign = (bits >> 16) & 0x8000u;
    int exp = (int)((bits >> 23) & 0xffu) - 127 + 15;
    Uint32 mant = bits & 0x7fffffu;
    if (exp <= 0) {
        if (exp < -10) return (Uint16)sign;
        mant |= 0x800000u;
        int shift = 14 - exp;
        Uint32 half_m = (mant + ((1u << (shift - 1)) - 1u)) >> shift;
        return (Uint16)(sign | half_m);
    }
    if (exp >= 31) return (Uint16)(sign | 0x7bffu);
    Uint32 rounded = (mant + 0x0fffu + ((mant >> 13) & 1u)) >> 13;
    if (rounded >= 0x400u) {
        rounded = 0;
        ++exp;
        if (exp >= 31) return (Uint16)(sign | 0x7bffu);
    }
    return (Uint16)(sign | ((Uint32)exp << 10) | rounded);
}

static void upload_gpu_heightfield(TvGpuScene *scene, const TvTerrain *terrain,
                                   const float *hgrid, unsigned size,
                                   const float *shadow_grid, unsigned sh_size)
{
    Uint16 *hf_data = malloc((size_t)TV_MAP_SIZE * TV_MAP_SIZE * 4 * sizeof(*hf_data));
    Uint8 *hf_albedo = malloc((size_t)TV_MAP_SIZE * TV_MAP_SIZE * 4 * sizeof(*hf_albedo));
    Uint8 tile_rgba[TV_MAX_TEXTURES][4];
    if (!hf_data || !hf_albedo) {
        free(hf_data);
        free(hf_albedo);
        return;
    }
    memset(tile_rgba, 0, sizeof(tile_rgba));
    for (size_t t = 0; t < terrain->texture_count && t < TV_MAX_TEXTURES; ++t) {
        const unsigned char *src = terrain->textures
            ? terrain->textures + t * TV_TILE_SIZE * TV_TILE_SIZE : NULL;
        if (!src) {
            tile_rgba[t][0] = tile_rgba[t][1] = tile_rgba[t][2] = 128;
            tile_rgba[t][3] = 0;
            continue;
        }
        double sr = 0.0, sg = 0.0, sb = 0.0, se = 0.0;
        for (size_t p = 0; p < (size_t)TV_TILE_SIZE * TV_TILE_SIZE; ++p) {
            unsigned idx = src[p];
            double r = terrain->palette[idx * 3 + 0] / 255.0;
            double g = terrain->palette[idx * 3 + 1] / 255.0;
            double b = terrain->palette[idx * 3 + 2] / 255.0;
            double mx = fmax(r, fmax(g, b));
            double mn = fmin(r, fmin(g, b));
            double sat = mx - mn;
            double em = 0.0;
            /* Warm lava/magma glow (bright red/orange/yellow with low blue) or glowing crystals. */
            if (r > 0.55 && (r - b) > 0.35)
                em = fmin(1.0, (r - 0.42) * 1.9 * (r - b));
            else if (mx > 0.82 && sat > 0.42)
                em = fmin(1.0, (mx - 0.70) * 1.5 * sat);
            sr += r; sg += g; sb += b; se += em;
        }
        double inv = 1.0 / (double)(TV_TILE_SIZE * TV_TILE_SIZE);
        tile_rgba[t][0] = (Uint8)fmin(255.0, fmax(0.0, sr * inv * 255.0 + 0.5));
        tile_rgba[t][1] = (Uint8)fmin(255.0, fmax(0.0, sg * inv * 255.0 + 0.5));
        tile_rgba[t][2] = (Uint8)fmin(255.0, fmax(0.0, sb * inv * 255.0 + 0.5));
        tile_rgba[t][3] = (Uint8)fmin(255.0, fmax(0.0, se * inv * 255.0 * 2.4 + 0.5));
    }
    const float sub = (float)TV_TERRAIN_SUBDIVISIONS;
    const float half_sub = 0.5f * sub;
    for (unsigned z = 0; z < TV_MAP_SIZE; ++z) {
        for (unsigned x = 0; x < TV_MAP_SIZE; ++x) {
            float fx = (x + 0.5f) * sub;
            float fz = (z + 0.5f) * sub;
            float h = sample_height_grid(hgrid, size, fx, fz);
            float hL = sample_height_grid(hgrid, size, fx - 1.0f, fz);
            float hR = sample_height_grid(hgrid, size, fx + 1.0f, fz);
            float hD = sample_height_grid(hgrid, size, fx, fz - 1.0f);
            float hU = sample_height_grid(hgrid, size, fx, fz + 1.0f);
            float nx = -(hR - hL) * half_sub;
            float ny = 1.0f;
            float nz = -(hU - hD) * half_sub;
            float inv_len = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
            float vis = shadow_grid
                ? sample_height_grid(shadow_grid, sh_size, fx * 0.5f, fz * 0.5f)
                : 1.0f;
            size_t idx = (size_t)z * TV_MAP_SIZE + x;
            hf_data[idx * 4 + 0] = float_to_half(h);
            hf_data[idx * 4 + 1] = float_to_half(nx * inv_len);
            hf_data[idx * 4 + 2] = float_to_half(nz * inv_len);
            hf_data[idx * 4 + 3] = float_to_half(vis);
            unsigned tex = terrain->tiles[idx];
            if (tex >= TV_MAX_TEXTURES) tex = 0;
            memcpy(hf_albedo + idx * 4, tile_rgba[tex], 4);
        }
    }
    tv_gpu_scene_heightfield(scene, TV_MAP_SIZE, TV_MAP_SIZE, hf_data, hf_albedo);
    free(hf_data);
    free(hf_albedo);
}

static int terrain_liquid_kind(const TvTerrain *terrain, unsigned tex)
{
    if (!terrain || tex >= (unsigned)terrain->texture_count || tex >= TV_MAX_TEXTURES)
        return 0;
    const char *name = terrain->texture_names[tex];
    if (!name[0]) return 0;
    const char *slash = SDL_strrchr(name, '\\');
    if (slash) name = slash + 1;
    slash = SDL_strrchr(name, '/');
    if (slash) name = slash + 1;
    /* BUGHUNT ocean, shoreline transition, and coastal base tiles
       (per-pixel teal water mask in the shader separates water from sand/rock). */
    if (SDL_strncasecmp(name, "TEXT", 4) == 0 && name[4] >= '0' && name[4] <= '9') {
        int idx = SDL_atoi(name + 4);
        if (idx >= 16 && idx <= 28) return 1;
    }
    if (SDL_strncasecmp(name, "BOSBASE", 7) == 0)
        return 1;
    /* LAVA volcanic terrain tiles (per-pixel hot-fissure mask in the shader
       animates only glowing magma veins without tinting solid rock). */
    if (SDL_strncasecmp(name, "LAVA", 4) == 0 && name[4] >= '0' && name[4] <= '9')
        return 2;
    return 0;
}

int tv_upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain, const TvTerrainAtlas *atlas)
{
    const unsigned size = TV_MAP_SIZE * TV_TERRAIN_SUBDIVISIONS;
    const unsigned sh_size = size / 2;
    const size_t count = (size_t)TV_MAP_SIZE * TV_MAP_SIZE * TERRAIN_GPU_VERTICES_PER_TILE;
    TvGpuTerrainVertex *vertices = malloc(count * sizeof(*vertices));
    float *temp_heights = NULL;
    const float *hgrid = NULL;
    float *shadow_grid = NULL;
    size_t index = 0;
    int ok = 0;
    if (!vertices) { fprintf(stderr, "Cannot allocate terrain vertex buffer\n"); return 0; }
    if (!terrain->smooth_heights || !atlas
        || (!atlas->array_texture && !atlas->splits) || atlas->cell < TV_TILE_SIZE) {
        fprintf(stderr, "Cannot prepare GPU terrain: no terrain atlas\n"); goto done;
    }
    if (terrain->smooth_enabled) {
        hgrid = terrain->smooth_heights;
    } else {
        temp_heights = malloc((size_t)size * size * sizeof(*temp_heights));
        if (temp_heights) {
            for (unsigned gz = 0; gz < size; ++gz)
                for (unsigned gx = 0; gx < size; ++gx)
                    temp_heights[(size_t)gz * size + gx] =
                        (float)tv_terrain_height(terrain, gx / (double)TV_TERRAIN_SUBDIVISIONS,
                                                 gz / (double)TV_TERRAIN_SUBDIVISIONS);
            hgrid = temp_heights;
        } else {
            hgrid = terrain->smooth_heights;
        }
    }
    shadow_grid = build_terrain_shadow_grid(hgrid, size, sh_size);
    const int use_array = atlas->array_texture != NULL;
    const int columns = atlas->columns;
    const int fog_levels = atlas->fog_levels > 0 ? atlas->fog_levels : TV_FOG_LEVELS;
    const float cell = atlas->cell;
    const float half_sub = 0.5f * (float)TV_TERRAIN_SUBDIVISIONS;
    for (unsigned z = 0; z < TV_MAP_SIZE; ++z) for (unsigned x = 0; x < TV_MAP_SIZE; ++x) {
        TvFlightVertex grid[TV_TERRAIN_SUBDIVISIONS + 1][TV_TERRAIN_SUBDIVISIONS + 1];
        float norm_shadow[TV_TERRAIN_SUBDIVISIONS + 1][TV_TERRAIN_SUBDIVISIONS + 1][4];
        const unsigned tex = terrain->tiles[z * TV_MAP_SIZE + x];
        const int liquid = use_array ? terrain_liquid_kind(terrain, tex) : 0;
        const float liquid_offset = liquid == 1 ? 2.0f : (liquid == 2 ? 4.0f : 0.0f);
        int local_column = 0, local_row = 0;
        float split_width = 0, split_height = 0;
        if (use_array) {
            if (tex >= (unsigned)atlas->array_layers) {
                fprintf(stderr, "Cannot prepare GPU terrain: tile texture %u outside the 2D array\n", tex);
                goto done;
            }
        } else {
            const int tex_column = (int)(tex % (unsigned)columns);
            const int tex_fog_row = (int)(tex / (unsigned)columns) * fog_levels;
            /* The tile's own split: every vertex of this tile maps inside it,
               so the local cell position is resolved once per tile. */
            if (!tv_flight_atlas_split(atlas, tex_column, tex_fog_row,
                                        &local_column, &local_row,
                                        &split_width, &split_height)) {
                fprintf(stderr, "Cannot prepare GPU terrain: tile texture %u outside the atlas\n", tex);
                goto done;
            }
        }
        for (unsigned j = 0; j <= TV_TERRAIN_SUBDIVISIONS; ++j)
            for (unsigned k = 0; k <= TV_TERRAIN_SUBDIVISIONS; ++k) {
                unsigned gx = (x * TV_TERRAIN_SUBDIVISIONS + k) % size;
                unsigned gz = (z * TV_TERRAIN_SUBDIVISIONS + j) % size;
                float u = j / (float)TV_TERRAIN_SUBDIVISIONS, v = k / (float)TV_TERRAIN_SUBDIVISIONS;
                if (terrain->bounded) {
                    if (x && !gx) gx = size - 1;
                    if (z && !gz) gz = size - 1;
                }
                float ground = hgrid[(size_t)gz * size + gx];
                unsigned gxL = (gx + size - 1u) % size, gxR = (gx + 1u) % size;
                unsigned gzD = (gz + size - 1u) % size, gzU = (gz + 1u) % size;
                if (terrain->bounded) {
                    if (!gx) gxL = gx;
                    if (!gxR) gxR = gx;
                    if (!gz) gzD = gz;
                    if (!gzU) gzU = gz;
                }
                float dhdx = (hgrid[(size_t)gz * size + gxR] - hgrid[(size_t)gz * size + gxL]) * half_sub;
                float dhdz = (hgrid[(size_t)gzU * size + gx] - hgrid[(size_t)gzD * size + gx]) * half_sub;
                float nx = -dhdx, ny = 1.0f, nz = -dhdz;
                float inv_len = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
                float vis = shadow_grid
                    ? sample_height_grid(shadow_grid, sh_size, gx * 0.5f, gz * 0.5f)
                    : 1.0f;
                grid[j][k] = (TvFlightVertex){x + v, ground, z + u,
                    use_array ? u : tv_flight_atlas_uv(u, (float)local_column * cell, cell, split_width),
                    use_array ? v : tv_flight_atlas_uv(v, (float)local_row * cell, cell, split_height)};
                norm_shadow[j][k][0] = nx * inv_len;
                norm_shadow[j][k][1] = ny * inv_len;
                norm_shadow[j][k][2] = nz * inv_len;
                norm_shadow[j][k][3] = vis + liquid_offset;
            }
        for (unsigned j = 0; j < TV_TERRAIN_SUBDIVISIONS; ++j)
            for (unsigned k = 0; k < TV_TERRAIN_SUBDIVISIONS; ++k) {
                static const unsigned tri_j[2][3] = {{0, 0, 1}, {0, 1, 1}};
                static const unsigned tri_k[2][3] = {{0, 1, 0}, {1, 1, 0}};
                for (unsigned t = 0; t < 2; ++t) {
                    TvFlightVertex tri[3] = {
                        grid[j + tri_j[t][0]][k + tri_k[t][0]],
                        grid[j + tri_j[t][1]][k + tri_k[t][1]],
                        grid[j + tri_j[t][2]][k + tri_k[t][2]]
                    };
                    TvFlightVertex normal[3] = {tri[0], tri[2], tri[1]};
                    SDL_Color color = tv_flight_light_color(&terrain->light, normal, (SDL_Color){255, 255, 255, 255}, 0);
                    for (unsigned v = 0; v < 3; ++v) {
                        const unsigned vj = j + tri_j[t][v], vk = k + tri_k[t][v];
                        const TvFlightVertex *p = &grid[vj][vk];
                        const float *ns = norm_shadow[vj][vk];
                        vertices[index++] = (TvGpuTerrainVertex){
                            {p->x, p->y, p->z}, {p->u, p->v, use_array ? (float)tex : 0.f},
                            {color.r, color.g, color.b, color.a},
                            {ns[0], ns[1], ns[2], ns[3]}
                        };
                    }
                }
            }
    }
    ok = tv_gpu_scene_terrain_upload(scene, vertices, count);
    if (ok) upload_gpu_heightfield(scene, terrain, hgrid, size, shadow_grid, sh_size);
done:
    free(shadow_grid);
    free(temp_heights);
    free(vertices);
    return ok;
}

int tv_flight_draw_view(SDL_Renderer *renderer, const TvTerrain *terrain,
                        const TvTerrainAtlas *atlas, SDL_Texture *sky,
                        TvModelScene *models, const TvObjects *objects,
                        TvModelScene *pickup_models, const TvObjects *pickup_objects,
                        const TvPickups *pickups, const TvFlightCamera *player,
                        const TvFighter *fighters, const TvTank *tanks,
                        const TvEnemyShots *shots, int third_person, const TvFlightCamera *eye,
                        const TvMission *mission, int ship_visible,
                        TvWorldSpace space, int32_t cave_boss,
                        TvSurfaceTileOverlay overlay, void *overlay_context,
                        const TvPlayerWeapon *weapon, TvEffects *effects, int gpu_terrain)
{
    TvFlightCamera view = eye ? *eye : third_person ? tv_flight_chase_camera(player) : *player;
    TvOutdoorLight cave_light = {0};
    view.light = space == TV_SPACE_CAVE ? &cave_light : &terrain->light;
    const TvFlightCamera *camera = &view;
    TvFlightDrawItem *items = NULL;
    TvFlightBatch batch;
    size_t count = 0, capacity = 0, i;
    int x, z, ok = 0;
    int range = space == TV_SPACE_CAVE ? 7 : tv_flight_draw_distance();
    TvFlightProjection projection = tv_flight_projection(camera);
    int width = (int)projection.width, height = (int)projection.height;
    int has_clouds = (!terrain->bounded && space != TV_SPACE_CAVE && !terrain->star_sky);
    int above_clouds = has_clouds && camera->y >= TV_CLOUD_DECK_ALTITUDE;
    /* When flying high (e.g. diving out of the cloud deck or high altitude on
       star-sky worlds), expand the visible tile radius proportionally to height
       above the ground so the repeating terrain never shows a hard square edge
       in the downward frustum. */
    if (space != TV_SPACE_CAVE) {
        double ground_y = tv_terrain_height(terrain, camera->x, camera->z);
        double alt = fmax(0.0, camera->y - ground_y);
        int alt_range = (int)ceil(alt * 2.3) + 4;
        if (alt_range > range) range = alt_range;
        if (range > 40) range = 40;
    }
    float cloud_mist = 0.0f;
    if (has_clouds) {
        double dist_to_deck = fabs(camera->y - TV_CLOUD_DECK_ALTITUDE);
        if (dist_to_deck < 0.45) {
            double t = fmax(0.0, fmin(1.0, (0.45 - dist_to_deck) / (0.45 - 0.07)));
            /* Keep immersion mist subtle so real 3D volumetric clouds remain
               visible streaming past the ship when flying through the layer. */
            cloud_mist = (float)(t * t * (3.0 - 2.0 * t) * 0.22);
        }
    }
    int sky_width = height * 4 / 3;
    double sky_yaw = camera->yaw / 6.283185307179586;
    double sky_pitch = camera->pitch / 6.283185307179586;
    int sky_offset = (int)floor((sky_yaw - floor(sky_yaw)) * sky_width);
    int sky_vertical_offset = (int)floor((sky_pitch - floor(sky_pitch)) * height);
    double sky_half_width = (fabs(cos(camera->roll)) * width + fabs(sin(camera->roll)) * height) / 2;
    double sky_half_height = (fabs(sin(camera->roll)) * width + fabs(cos(camera->roll)) * height) / 2;
    int sky_left = (int)floor((width / 2.0 - sky_half_width + sky_offset) / sky_width);
    int sky_right = (int)ceil((width / 2.0 + sky_half_width + sky_offset) / sky_width) - 1;
    int sky_top = (int)floor((height / 2.0 - sky_half_height - sky_vertical_offset) / height);
    int sky_bottom = (int)ceil((height / 2.0 + sky_half_height - sky_vertical_offset) / height) - 1;
    int sx, sy;
    view.gpu = tv_gpu_scene_get(renderer);
    if (view.gpu && !tv_gpu_scene_begin(view.gpu, width, height)) return 0;
    /* terrain.vert clips the near plane in hardware, so dive flights keep the
       GPU path: falling back to the CPU-clipped 2D terrain would drop the
       terrain out of the depth buffer, leaving models unoccluded when
       flying low over them. */
    /* The GPU terrain buffer (F9) does not depend on the terrain smoothing
       (F7): the buffer holds the heights that F7 selects. */
    gpu_terrain = gpu_terrain && view.gpu && space != TV_SPACE_CAVE;
    if (gpu_terrain) {
        TvGpuTerrainCamera gpu_camera = {
            {(float)camera->x, (float)camera->y, (float)camera->z, (float)(camera->near_clip > 0 ? camera->near_clip : .15)},
            {(float)sin(camera->yaw), (float)cos(camera->yaw), (float)sin(camera->pitch), (float)cos(camera->pitch)},
            {(float)sin(camera->roll), (float)cos(camera->roll), (float)projection.focal, 0},
            {(float)projection.width, (float)projection.height, 0, 0}
        };
        if (!tv_gpu_scene_terrain_camera(view.gpu, &gpu_camera)) return 0;
    }
    if (view.gpu && space != TV_SPACE_CAVE && ambient_occlusion
        && !tv_gpu_scene_ambient_occlusion(view.gpu, (float)projection.focal)) return 0;
    if (view.gpu && space != TV_SPACE_CAVE && (terrain->atmosphere.enabled || cloud_mist > 0.0f)) {
        TvGpuFog fog = tv_flight_atmosphere(&view, terrain);
        if (fog.color_distance[3] < (float)range * 0.9f)
            fog.color_distance[3] = (float)range * 0.9f;
        if (!terrain->atmosphere.enabled) {
            fog.camera_density[3] = 0.0f;
        } else if (has_clouds && camera->y > TV_CLOUD_DECK_ALTITUDE - 0.2) {
            double fade = fmax(0.45, fmin(1.0, 1.0 - (camera->y - (TV_CLOUD_DECK_ALTITUDE - 0.2)) / 2.2));
            fog.camera_density[3] = (float)(fog.camera_density[3] * fade);
        }
        if (!tv_gpu_scene_volumetric_fog(view.gpu, (float)projection.focal, &fog)) return 0;
    }
    if (view.gpu) {
        TvGpuFog basis = tv_flight_atmosphere(&view, terrain);
        const float *r = basis.right_height;
        const float *u = basis.up_falloff;
        const float *f = basis.forward_haze;
        /* Fixed world-space unit sun vector matching tv_flight_light_color. */
        const float sx_w = -0.48f, sy_w = 0.80f, sz_w = 0.36f;
        const int outdoor = space != TV_SPACE_CAVE && terrain->light.enabled;
        const float zenith_rgb[3] = {
            terrain->palette[240 * 3 + 0] / 255.0f,
            terrain->palette[240 * 3 + 1] / 255.0f,
            terrain->palette[240 * 3 + 2] / 255.0f
        };
        const float horizon_rgb[3] = {
            terrain->palette[255 * 3 + 0] / 255.0f,
            terrain->palette[255 * 3 + 1] / 255.0f,
            terrain->palette[255 * 3 + 2] / 255.0f
        };
        if (space != TV_SPACE_CAVE) {
            int dark_zenith = terrain->palette[240 * 3 + 0] == 0
                && terrain->palette[240 * 3 + 1] == 0
                && terrain->palette[240 * 3 + 2] == 0;
            TvGpuSky gpu_sky = {
                .focal = (float)projection.focal,
                .camera_pos = {(float)camera->x, (float)camera->y, (float)camera->z},
                .cloud_altitude = (float)TV_CLOUD_DECK_ALTITUDE,
                .right = {r[0], r[1], r[2]},
                .up = {u[0], u[1], u[2]},
                .forward = {f[0], f[1], f[2]},
                .sun_world = {sx_w, sy_w, sz_w},
                .sun_weight = outdoor ? (float)terrain->light.sunlight : 0.0f,
                .zenith = {zenith_rgb[0], zenith_rgb[1], zenith_rgb[2]},
                .horizon = {horizon_rgb[0], horizon_rgb[1], horizon_rgb[2]},
                .tile_scale = 20.0f,
                .cloud_mist = cloud_mist,
                .draw_stars = terrain->star_sky || dark_zenith,
                .star_only = terrain->star_sky
            };
            if (!tv_gpu_scene_sky(view.gpu, tv_texture_resolve(sky), &gpu_sky)) return 0;
        }
        const char *flip_env = getenv("TV_PBR_NORMAL_FLIP_Y");
        const float normal_y_sign = (flip_env && !strcmp(flip_env, "1")) ? -1.0f : 1.0f;
        TvGpuPbrMaps maps = {
            atlas ? atlas->normal_array : NULL,
            atlas ? atlas->roughness_array : NULL,
            atlas ? atlas->height_array : NULL
        };
        TvGpuPbrLight pbr_light = {
            .sun_view = {
                sx_w * r[0] + sy_w * r[1] + sz_w * r[2],
                sx_w * u[0] + sy_w * u[1] + sz_w * u[2],
                sx_w * f[0] + sy_w * f[1] + sz_w * f[2],
                outdoor ? (float)terrain->light.sunlight : 0.0f
            },
            .up_view = {r[1], u[1], f[1], outdoor ? 1.0f : 0.0f},
            .sky_color = {
                (float)terrain->light.sky[0],
                (float)terrain->light.sky[1],
                (float)terrain->light.sky[2],
                normal_y_sign
            },
            .ground_color = {
                (float)terrain->light.ground[0],
                (float)terrain->light.ground[1],
                (float)terrain->light.ground[2],
                (float)((is_alien_hull_terrain(terrain) ? 8u : 0u)
                      | (is_desert_terrain(terrain) ? 16u : 0u)
                      | (is_mine_crater_terrain(terrain) ? 32u : 0u)
                      | (is_arctic_terrain(terrain) ? 64u : 0u))
            }
        };
        if (!tv_gpu_scene_pbr(view.gpu, &maps, &pbr_light)) return 0;
        {
            int rt_quality = tv_gpu_scene_raytracing();
            if (rt_quality > 0) {
                TvGpuHybridRt rt = {
                    .quality = rt_quality,
                    .space_mode = space == TV_SPACE_CAVE ? 1 : 0,
                    .focal = (float)projection.focal,
                    .camera_pos = {(float)camera->x, (float)camera->y, (float)camera->z},
                    .right = {r[0], r[1], r[2]},
                    .up = {u[0], u[1], u[2]},
                    .forward = {f[0], f[1], f[2]},
                    .sun_world = {sx_w, sy_w, sz_w},
                    .sun_weight = outdoor ? (float)terrain->light.sunlight : 0.0f,
                    .cave_ceiling = space == TV_SPACE_CAVE ? (510.0f / 32.0f) : 0.0f,
                    .sky_horizon = {
                        above_clouds ? horizon_rgb[0]
                            : (terrain->atmosphere.enabled ? (float)terrain->atmosphere.color[0] : (float)terrain->light.sky[0]),
                        above_clouds ? horizon_rgb[1]
                            : (terrain->atmosphere.enabled ? (float)terrain->atmosphere.color[1] : (float)terrain->light.sky[1]),
                        above_clouds ? horizon_rgb[2]
                            : (terrain->atmosphere.enabled ? (float)terrain->atmosphere.color[2] : (float)terrain->light.sky[2])
                    },
                    .sky_zenith = {
                        above_clouds ? zenith_rgb[0] : (float)terrain->light.sky[0],
                        above_clouds ? zenith_rgb[1] : (float)terrain->light.sky[1],
                        above_clouds ? zenith_rgb[2] : (float)terrain->light.sky[2]
                    },
                    .ground_tint = {
                        above_clouds ? fminf(1.0f, horizon_rgb[0] * 1.45f) : (float)terrain->light.ground[0],
                        above_clouds ? fminf(1.0f, horizon_rgb[1] * 1.45f) : (float)terrain->light.ground[1],
                        above_clouds ? fminf(1.0f, horizon_rgb[2] * 1.45f) : (float)terrain->light.ground[2]
                    },
                    .fog_density = (!above_clouds && outdoor && terrain->atmosphere.enabled) ? basis.camera_density[3] : 0.0f,
                    .fog_height = (!above_clouds && outdoor && terrain->atmosphere.enabled) ? basis.right_height[3] : 0.0f,
                    .star_sky = terrain->star_sky,
                    .above_clouds = above_clouds
                };
                if (!tv_gpu_scene_hybrid_rt(view.gpu, &rt)) return 0;
            }
        }
    }
    if (view.gpu) {
        /* Collect the most visually impactful dynamic point lights (explosions,
           player/enemy projectiles, and ship thruster/headlamp) in view space. */
        TvGpuFog basis = tv_flight_atmosphere(&view, terrain);
        const float *r = basis.right_height;
        const float *u = basis.up_falloff;
        const float *f = basis.forward_haze;
        TvGpuPointLight picked[TV_GPU_MAX_LIGHTS];
        float scores[TV_GPU_MAX_LIGHTS];
        size_t picked_count = 0;

        #define PUSH_WORLD_LIGHT(wx, wy, wz, rad, lr, lg, lb, li) do { \
            if ((li) > 0.02f && (rad) > 0.1f) { \
                double _dx = (wx) - camera->x; \
                double _dy = (wy) - camera->y; \
                double _dz = (wz) - camera->z; \
                if (space != TV_SPACE_CAVE) { \
                    _dx -= floor((_dx + 128.0) / 256.0) * 256.0; \
                    _dz -= floor((_dz + 128.0) / 256.0) * 256.0; \
                } \
                float _vx = (float)(_dx * r[0] + _dy * r[1] + _dz * r[2]); \
                float _vy = (float)(_dx * u[0] + _dy * u[1] + _dz * u[2]); \
                float _vz = (float)(_dx * f[0] + _dy * f[1] + _dz * f[2]); \
                float _d2 = _vx * _vx + _vy * _vy + _vz * _vz; \
                float _maxd = (rad) + 28.0f; \
                if (_vz > -(rad) && _d2 < _maxd * _maxd) { \
                    float _sc = (li) / (0.25f + _d2 / ((rad) * (rad))); \
                    TvGpuPointLight _pl = {{_vx, _vy, _vz, (rad)}, {(lr), (lg), (lb), (li)}}; \
                    if (picked_count < TV_GPU_MAX_LIGHTS) { \
                        picked[picked_count] = _pl; \
                        scores[picked_count] = _sc; \
                        ++picked_count; \
                    } else { \
                        size_t _worst = 0; \
                        for (size_t _k = 1; _k < TV_GPU_MAX_LIGHTS; ++_k) \
                            if (scores[_k] < scores[_worst]) _worst = _k; \
                        if (_sc > scores[_worst]) { \
                            picked[_worst] = _pl; \
                            scores[_worst] = _sc; \
                        } \
                    } \
                } \
            } \
        } while (0)

        if (effects) {
            TvEffectLight elights[16];
            size_t ecount = tv_effects_collect_lights(effects, elights, 16);
            for (size_t ei = 0; ei < ecount; ++ei)
                PUSH_WORLD_LIGHT(elights[ei].x, elights[ei].y, elights[ei].z,
                                 elights[ei].radius, elights[ei].r, elights[ei].g,
                                 elights[ei].b, elights[ei].intensity);
        }
        if (weapon) {
            for (size_t wi = 0; wi < TV_PLAYER_SHOT_LIMIT; ++wi) {
                const TvPlayerShot *s = &weapon->shots[wi];
                if (!s->active) continue;
                float lr = 0.28f, lg = 0.80f, lb = 1.0f, rad = 3.2f, li = 1.15f;
                if (s->gun == TV_GUN_ION || s->ion) {
                    lr = 0.48f; lg = 0.52f; lb = 1.0f; rad = 3.8f; li = 1.45f;
                } else if (s->gun == TV_GUN_SWT || s->gun == TV_GUN_DAM) {
                    lr = 1.0f; lg = 0.88f; lb = 0.55f; rad = 5.5f; li = 2.0f;
                } else if (s->gun != TV_GUN_PAC) {
                    lr = 1.0f; lg = 0.58f; lb = 0.18f; rad = 3.8f; li = 1.35f;
                }
                PUSH_WORLD_LIGHT(s->x, s->y, s->z, rad, lr, lg, lb, li);
            }
        }
        if (shots && shots->shots) {
            for (size_t si = 0; si < shots->count; ++si) {
                const TvFighterShot *s = &shots->shots[si];
                if (!s->active) continue;
                PUSH_WORLD_LIGHT(s->x, s->y, s->z, 3.2f, 1.0f, 0.30f, 0.15f, 1.1f);
            }
        }
        if (player) {
            double cy = cos(player->yaw), sy = sin(player->yaw);
            double cp = cos(player->pitch), sp = sin(player->pitch);
            if (space == TV_SPACE_CAVE) {
                /* Forward warm ship searchlight in caves (both 1st and 3rd person). */
                PUSH_WORLD_LIGHT(player->x + sy * cp * 1.1, player->y + sp * 1.1,
                                 player->z + cy * cp * 1.1, 12.0f, 1.0f, 0.94f, 0.84f, 1.65f);
            } else if (ship_visible) {
                /* Subtle cool-blue engine glow just behind the ship when skimming terrain. */
                PUSH_WORLD_LIGHT(player->x - sy * cp * 0.45, player->y - sp * 0.45 - 0.1,
                                 player->z - cy * cp * 0.45, 2.8f, 0.35f, 0.65f, 1.0f, 0.75f);
            }
        }
        #undef PUSH_WORLD_LIGHT

        if (picked_count > 0 && !tv_gpu_scene_lights(view.gpu, picked, picked_count)) return 0;
    }
    if (!tv_flight_batch_init_terrain(&batch, renderer, atlas)) return 0;
    batch.texture_cell = atlas ? atlas->cell : 0;
    if (space == TV_SPACE_CAVE) {
        if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) return 0;
    } else if (!view.gpu) {
        if (terrain->star_sky && !tv_flight_draw_stars(renderer, camera)) return 0;
        for (sy = sky_top; !terrain->star_sky && sy <= sky_bottom; ++sy) {
            for (sx = sky_left; sx <= sky_right; ++sx) {
                SDL_FRect sky_rect = {sx * sky_width - sky_offset,
                                     sy * height + sky_vertical_offset, sky_width, height};
                SDL_FPoint center = {width / 2 - sky_rect.x, height / 2 - sky_rect.y};
                if (!SDL_RenderTextureRotated(renderer, tv_texture_resolve(sky), NULL, &sky_rect,
                                     camera->roll * 180.0 / 3.141592653589793,
                                     &center, SDL_FLIP_NONE)) {
                    fprintf(stderr, "Cannot draw sky: %s\n", SDL_GetError()); return 0;
                }
            }
        }
    }
    if (gpu_terrain) {
        /* Queue the GPU terrain front-to-back in Chebyshev rings around the
           camera: Early-Z then rejects hidden tiles at 8x MSAA instead of
           paying the full MRT bandwidth for the distant terrain first. */
        int cx = (int)floor(camera->x), cz = (int)floor(camera->z);
        for (int r = 0; r <= range; ++r)
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    unsigned tx, tz;
                    double middle = 255.0 / 64.0;
                    if (SDL_max(abs(dx), abs(dz)) != r) continue;
                    if (terrain->bounded && ((unsigned)(cx + dx) >= TV_MAP_SIZE
                        || (unsigned)(cz + dz) >= TV_MAP_SIZE)) continue;
                    tx = (unsigned)(cx + dx) & 255;
                    tz = (unsigned)(cz + dz) & 255;
                    if (tv_flight_sphere_visible(camera, cx + dx + .5, middle, cz + dz + .5,
                                                  hypot(middle, sqrt(.5)))) {
                        if (atlas->array_texture) {
                            if (!tv_gpu_scene_terrain_tile_array(view.gpu, atlas->array_texture,
                                                                 tz * TV_MAP_SIZE + tx,
                                                                 TERRAIN_GPU_VERTICES_PER_TILE)) goto done;
                        } else {
                            /* The tile's texture resolves to its split before the
                               bind: one texture index, one split per tile. */
                            const unsigned tex = terrain->tiles[tz * TV_MAP_SIZE + tx];
                            const int fog_levels = atlas->fog_levels > 0 ? atlas->fog_levels : TV_FOG_LEVELS;
                            SDL_Texture *split = tv_flight_atlas_split(atlas,
                                (int)(tex % (unsigned)atlas->columns),
                                (int)((tex / (unsigned)atlas->columns) * (unsigned)fog_levels),
                                NULL, NULL, NULL, NULL);
                            if (!split) { fprintf(stderr, "Cannot bind the GPU terrain split\n"); goto done; }
                            if (!tv_gpu_scene_terrain_tile(view.gpu, split,
                                                           tz * TV_MAP_SIZE + tx,
                                                           TERRAIN_GPU_VERTICES_PER_TILE)) goto done;
                        }
                    }
                }
    }
    if (!above_clouds && !gpu_terrain) {
        int cpu_range = range > 20 ? 20 : range;
        for (z = (int)floor(camera->z) - cpu_range; z <= (int)floor(camera->z) + cpu_range; ++z) {
            for (x = (int)floor(camera->x) - cpu_range; x <= (int)floor(camera->x) + cpu_range; ++x) {
                if (terrain->bounded && ((unsigned)x >= TV_MAP_SIZE || (unsigned)z >= TV_MAP_SIZE)) continue;
                if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, x + .5, z + .5, 0, 0, 0, cpu_range)) goto done;
            }
        }
    }
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        if (mission && !SDL_strcasecmp(def->model, "JUMP-PNT.BIN")) continue;
        double dx = tv_world_offset_to_map(obj->x, def->offset_x) - camera->x;
        double dz = tv_world_offset_to_map(obj->z, def->offset_z) - camera->z;
        double radius;
        if (!obj->strength) continue;
        if (above_clouds && !view.gpu) {
            TvFighter scratch;
            const TvFighter *pose = tv_world_object_pose(terrain, objects, fighters, tanks,
                                                         i, cave_boss, &scratch);
            double obj_y = pose
                ? pose->y
                : tv_terrain_height(terrain, tv_world_offset_to_map(obj->x, def->offset_x),
                                    tv_world_offset_to_map(obj->z, def->offset_z))
                  + def->offset_y / 1048576.0;
            if (obj_y < TV_CLOUD_DECK_ALTITUDE - 0.35) continue;
        }
        if (fighters && fighters[i].enabled) {
            dx = fighters[i].x - camera->x;
            dz = fighters[i].z - camera->z;
        } else if (tanks && tanks[i].pose.enabled) {
            dx = tanks[i].pose.x - camera->x;
            dz = tanks[i].pose.z - camera->z;
        }
        if (terrain->bounded && (fabs(dx) > 128 || fabs(dz) > 128)) continue;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        radius = tv_model_scene_object_radius(models, obj);
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera,
                              camera->x + dx, camera->z + dz, radius, i, 1, range)) goto done;
    }
    if (!view.gpu && effects) for (i = 0; i < shots->count; ++i) {
        const TvFighterShot *shot = &shots->shots[i];
        if (!shot->active) continue;
        double x = camera->x + remainder(shot->x - camera->x, 256);
        double z = camera->z + remainder(shot->z - camera->z, 256);
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, x, z, .055, i, 2, range)) goto done;
    }
    for (i = 0; i < pickups->count; ++i) {
        const TvPickup *p = &pickups->items[i];
        double dx, dz;
        if (!p->active) continue;
        if (above_clouds && !view.gpu && p->y < TV_CLOUD_DECK_ALTITUDE - 0.35) continue;
        dx = p->x - camera->x; dz = p->z - camera->z;
        if (terrain->bounded && (fabs(dx) > 128 || fabs(dz) > 128)) continue;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera,
                              camera->x + dx, camera->z + dz, p->radius, i, 4, range)) goto done;
    }
    if (mission && (!above_clouds || view.gpu)) {
        for (i = 0; i < mission->waypoint_count; ++i) {
            const TvWaypoint *point = &mission->waypoints[i];
            double dx, dz;
            if (point->type != 3) continue;
            dx = tv_world_to_map(point->x) - camera->x;
            dz = tv_world_to_map(point->z) - camera->z;
            if (terrain->bounded && (fabs(dx) > 128 || fabs(dz) > 128)) continue;
            dx -= floor((dx + 128.0) / 256.0) * 256.0;
            dz -= floor((dz + 128.0) / 256.0) * 256.0;
            if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, camera->x + dx, camera->z + dz,
                                  tv_model_scene_departure_radius(models), i, 5, range)) goto done;
        }
    }
    if (ship_visible) {
        double dx = remainder(player->x - camera->x, 256), dz = remainder(player->z - camera->z, 256);
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, camera->x + dx, camera->z + dz,
                              tv_model_scene_player_radius(models), 0, 3, range)) goto done;
    }
    tv_flight_sort_items(items, count);
    for (i = 0; i < count; ++i) {
        int x0 = items[i].x, z0 = items[i].z;
        TvFlightCamera slice = *camera;
        slice.clip_x_min = x0; slice.clip_x_max = x0 + 1;
        slice.clip_z_min = z0; slice.clip_z_max = z0 + 1;
        if (view.gpu && items[i].is_object == 1) {
            slice.clip_x_min = floor(camera->x) - range;
            slice.clip_x_max = floor(camera->x) + range + 1;
            slice.clip_z_min = floor(camera->z) - range;
            slice.clip_z_max = floor(camera->z) + range + 1;
        }
        if (items[i].is_object == 1) {
            TvFighter scratch;
            const TvFighter *pose = tv_world_object_pose(terrain, objects, fighters, tanks,
                                                     items[i].object_index, cave_boss, &scratch);
            if (!tv_model_scene_flight_object_visible(models, terrain, objects,
                                                   items[i].object_index, camera, pose)) continue;
        }
        if (items[i].is_object && !tv_flight_batch_flush(&batch)) goto done;
        if (items[i].is_object == 5) {
            slice.light = NULL;
            if (!tv_model_scene_draw_departure(models, renderer, terrain,
                    &mission->waypoints[items[i].object_index], &slice)) goto done;
            continue;
        }
        if (items[i].is_object == 4) {
            slice.light = NULL;
            const TvPickup *p = &pickups->items[items[i].object_index];
            TvFighter pose = {.enabled = 1, .x = p->x, .y = p->y, .z = p->z,
                              .yaw = camera->yaw, .pitch = camera->pitch};
            size_t index = (size_t)p->type;
            if (!tv_model_scene_draw_flight_object(pickup_models, renderer, terrain,
                                                   pickup_objects, index, &slice, &pose)) goto done;
            continue;
        }
        if (items[i].is_object == 3) {
            if (!tv_model_scene_draw_player(models, renderer, terrain, player, &slice)) goto done;
            continue;
        }
        if (items[i].is_object == 2) {
            if (!tv_effects_draw_enemy(effects, renderer, &slice, &shots->shots[items[i].object_index], terrain))
                goto done;
            continue;
        }
        if (items[i].is_object == 1) {
            TvFighter scratch;
            const TvFighter *pose = tv_world_object_pose(terrain, objects, fighters, tanks,
                                                     items[i].object_index, cave_boss, &scratch);
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, objects,
                                                items[i].object_index, &slice, pose)) goto done;
            continue;
        }
        if (gpu_terrain) {
            /* The GPU terrain queued front-to-back above; the surface overlay
               draws once per frame below. */
            continue;
        }
        unsigned tx = (unsigned)x0 & 255, tz = (unsigned)z0 & 255;
        unsigned tx1 = (tx + 1) & 255, tz1 = (tz + 1) & 255;
        if (terrain->bounded) {
            if (!tx1) tx1 = tx;
            if (!tz1) tz1 = tz;
        }
        double h00 = terrain->heights[tz * 256 + tx] / 32.0;
        double h10 = terrain->heights[tz * 256 + tx1] / 32.0;
        double h01 = terrain->heights[tz1 * 256 + tx] / 32.0;
        double h11 = terrain->heights[tz1 * 256 + tx1] / 32.0;
        TvFlightVertex a = {x0,h00,z0,0,0}, b = {x0+1,h10,z0,0,1};
        TvFlightVertex c = {x0,h01,z0+1,1,0}, d = {x0+1,h11,z0+1,1,1};
        TvFlightVertex t1[3] = {a,b,c}, t2[3] = {b,d,c};
        unsigned tex = terrain->tiles[tz * 256 + tx];
        if (space != TV_SPACE_CAVE || !tv_cave_solid_tile(terrain, x0, z0)) {
            if (terrain->smooth_enabled) {
                enum { N = TV_TERRAIN_SUBDIVISIONS };
                TvFlightVertex grid[N + 1][N + 1];
                for (int j = 0; j <= N; ++j) for (int k = 0; k <= N; ++k) {
                    double x = x0 + k / (double)N, z = z0 + j / (double)N;
                    grid[j][k] = (TvFlightVertex){x, tv_terrain_height(terrain, x, z), z,
                                                  j / (float)N, k / (float)N};
                }
                for (int j = 0; j < N; ++j) for (int k = 0; k < N; ++k) {
                    TvFlightVertex p = grid[j][k], q = grid[j][k + 1];
                    TvFlightVertex r = grid[j + 1][k], s = grid[j + 1][k + 1];
                    TvFlightVertex first[3] = {p,q,r}, second[3] = {q,s,r};
                    if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, first)
                        || !tv_flight_fog_atlas_polygon(&batch, tex, camera, second)) goto done;
                    if (space == TV_SPACE_CAVE) {
                        p.y = 510.0 / 32.0 - p.y; q.y = 510.0 / 32.0 - q.y;
                        r.y = 510.0 / 32.0 - r.y; s.y = 510.0 / 32.0 - s.y;
                        TvFlightVertex roof1[3] = {p,r,q}, roof2[3] = {q,r,s};
                        if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, roof1)
                            || !tv_flight_fog_atlas_polygon(&batch, tex, camera, roof2)) goto done;
                    }
                }
            } else {
                if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, t1)
                    || !tv_flight_fog_atlas_polygon(&batch, tex, camera, t2)) goto done;
                if (space == TV_SPACE_CAVE) {
                    a.y = 510.0 / 32.0 - h00; b.y = 510.0 / 32.0 - h10;
                    c.y = 510.0 / 32.0 - h01; d.y = 510.0 / 32.0 - h11;
                    TvFlightVertex roof1[3] = {a,c,b}, roof2[3] = {b,c,d};
                    if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, roof1)
                        || !tv_flight_fog_atlas_polygon(&batch, tex, camera, roof2)) goto done;
                }
            }
        }
        if (overlay && !(view.gpu && space != TV_SPACE_CAVE)) {
            TvFlightCamera tile = *camera;
            tile.light = NULL;
            tile.clip_x_min = x0; tile.clip_x_max = x0 + 1;
            tile.clip_z_min = z0; tile.clip_z_max = z0 + 1;
            if (!tv_flight_batch_flush(&batch) || !overlay(overlay_context, renderer, terrain, &tile))
                goto done;
        }
    }
    if (!tv_flight_batch_flush(&batch)) goto done;
    if (overlay && view.gpu && space != TV_SPACE_CAVE) {
        /* The GPU scene draws the surface overlay once per frame with the
           full range window instead of once per terrain tile. */
        TvFlightCamera whole = *camera;
        whole.light = NULL;
        whole.clip_x_min = (int)floor(camera->x) - range;
        whole.clip_x_max = (int)floor(camera->x) + range + 1;
        whole.clip_z_min = (int)floor(camera->z) - range;
        whole.clip_z_max = (int)floor(camera->z) + range + 1;
        if (!overlay(overlay_context, renderer, terrain, &whole)) goto done;
    }
    if (view.gpu) {
        TvFlightCamera projectile_view = view;
        projectile_view.light = NULL;
        if (weapon && !tv_draw_player_projectiles(renderer, models, terrain, &projectile_view, weapon)) goto done;
        if (effects && models) {
            size_t available = tv_model_scene_projectile_count(models);
            if (available > 1) {
                TvDebrisPose debris[64];
                size_t n = tv_effects_collect_debris(effects, debris, SDL_arraysize(debris));
                for (size_t i = 0; i < n; ++i) {
                    if (debris[i].model_index < available
                        && !tv_model_scene_draw_projectile(models, renderer, terrain, &projectile_view,
                                                           debris[i].model_index,
                                                           debris[i].x, debris[i].y, debris[i].z,
                                                           debris[i].yaw, debris[i].pitch, debris[i].roll))
                        goto done;
                }
            }
        }
    }
    if (view.gpu && space != TV_SPACE_CAVE && !above_clouds && tv_gpu_scene_raytracing() > 0 && models && player) {
        static const float sun_w[3] = {-0.48f, 0.80f, 0.36f};
        /* SHIP.BIN is scaled down ~7x relative to enemy fighters to fit near the
           chase camera; submit a full-aircraft-scale (4.5x) shadow-only copy so
           the player casts a crisp winged shadow in both 1st- and 3rd-person views. */
        if (!tv_model_scene_draw_player_shadow(models, player, camera, sun_w, 4.5)) goto done;
    }
    if (effects) {
        tv_effects_projectiles(effects, weapon, view.gpu ? shots->shots : NULL,
                               view.gpu ? shots->count : 0, terrain);
        if (view.gpu && !tv_effects_draw(effects, renderer, &view, 0)) goto done;
    }
    if (view.gpu && !tv_gpu_scene_end(view.gpu)) goto done;
    ok = 1;
done:
    free(items);
    return ok;
}

int tv_flight_draw(SDL_Renderer *renderer, const TvTerrain *terrain,
                   const TvTerrainAtlas *atlas, SDL_Texture *sky,
                   TvModelScene *models, const TvObjects *objects,
                   TvModelScene *pickup_models, const TvObjects *pickup_objects,
                   const TvPickups *pickups, const TvFlightCamera *player,
                   const TvFighter *fighters, const TvTank *tanks,
                   const TvEnemyShots *shots, int third_person)
{
    return tv_flight_draw_view(renderer, terrain, atlas, sky, models, objects, pickup_models,
        pickup_objects, pickups, player, fighters, tanks, shots, third_person, NULL, NULL, third_person == 1,
        TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, tv_gpu_scene_has_terrain(tv_gpu_scene_get(renderer)));
}