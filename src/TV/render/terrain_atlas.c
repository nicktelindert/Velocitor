/* Shared BC7 tiles assembled into terrain arrays or software fog atlases. */
#include "terrain_atlas.h"
#include "model_render.h"
#include "texture.h"
#include "ai_scale.h"
#include "proc_synth.h"
#include "bc7_cache.h"
#include "text_resource.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TV_ATLAS_COLUMNS = 16 };
enum { TV_ATLAS_MIN_BUDGET = TV_TILE_SIZE * 4 };
enum { TV_ATLAS_MAX_BUDGET = 8192 };

static float terrain_atlas_cell = TV_TILE_SIZE;
static TvTerrainProgressFn atlas_progress_fn;
static void *atlas_progress_userdata;

void tv_terrain_atlas_set_progress(TvTerrainProgressFn fn, void *userdata)
{
    atlas_progress_fn = fn;
    atlas_progress_userdata = userdata;
}

static void report_atlas_progress(const char *stage, int current, int total)
{
    if (SDL_IsMainThread() && atlas_progress_fn) atlas_progress_fn(stage, current, total, atlas_progress_userdata);
}

float tv_terrain_atlas_cell(void)
{
    return terrain_atlas_cell;
}

void tv_terrain_atlas_free(TvTerrainAtlas *atlas)
{
    int i, count;
    if (!atlas) return;
    if (atlas->extra_references) { --atlas->extra_references; return; }
    if (atlas->array_device) {
        if (atlas->normal_array)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->normal_array);
        if (atlas->roughness_array)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->roughness_array);
        if (atlas->height_array)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->height_array);
        if (atlas->array_texture)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->array_texture);
    }
    count = atlas->split_count_x * atlas->split_count_y;
    if (atlas->splits) {
        for (i = 0; i < count; ++i)
            if (atlas->splits[i]) SDL_DestroyTexture(atlas->splits[i]);
        free(atlas->splits);
    }
    free(atlas);
}

/* Nearest copy of one indexed tile cell into an RGBA32 surface at `cell`
   texels per side: used for legacy software fog rows and as fallback if AI
   inference fails on a tile. */
static void blit_cell(SDL_Surface *target, int local_column, int local_row,
                      int level, const unsigned char *indices,
                      const TvTerrain *terrain, int fog_enabled, int cell)
{
    unsigned char *base = (unsigned char *)target->pixels
        + (size_t)local_row * cell * target->pitch
        + (size_t)local_column * cell * 4;
    for (int y = 0; y < cell; ++y) {
        unsigned char *pixels = base + (size_t)y * target->pitch;
        const unsigned char *source = indices
            + (size_t)(y * TV_TILE_SIZE / cell) * TV_TILE_SIZE;
        for (int x = 0; x < cell; ++x) {
            unsigned index = source[x * TV_TILE_SIZE / cell];
            if (fog_enabled) index = terrain->fog[level * TV_PALETTE_SIZE + index];
            memcpy(pixels + 4 * x, terrain->palette + index * 3, 3);
            pixels[4 * x + 3] = 255;
        }
    }
}

/* --- The AI batch strip layout ------------------------------------------
   Every cell of the strip sits one clamp pad away from its neighbours:
   [pad | tile | pad] per cell. The pad mirrors the cell's own edge texels
   (clamp-to-edge), so the model never sees a neighbour's pixels and every
   cell upscales exactly as it would alone. */

int tv_terrain_atlas_strip_pad(void)
{
    return TV_TILE_SIZE;
}

int tv_terrain_atlas_strip_stride(void)
{
    return tv_terrain_atlas_strip_pad() * 2 + TV_TILE_SIZE;
}

SDL_Rect tv_terrain_atlas_strip_interior(unsigned cell)
{
    const int pad = tv_terrain_atlas_strip_pad();
    return (SDL_Rect){(int)cell * tv_terrain_atlas_strip_stride() + pad, pad,
                      TV_TILE_SIZE, TV_TILE_SIZE};
}

SDL_Rect tv_terrain_atlas_strip_interior_upscaled(unsigned cell)
{
    SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
    return (SDL_Rect){interior.x * 2, interior.y * 2,
                      interior.w * 2, interior.h * 2};
}

SDL_Rect tv_terrain_atlas_strip_interior_4x(unsigned cell)
{
    SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
    return (SDL_Rect){interior.x * 4, interior.y * 4,
                      interior.w * 4, interior.h * 4};
}

static int mirror_index(int p, int len)
{
    while (p < 0 || p >= len) {
        if (p < 0) p = -p - 1;
        if (p >= len) p = 2 * len - 1 - p;
    }
    return p;
}

static int wrap_index(int p, int len)
{
    int r = p % len;
    return r < 0 ? r + len : r;
}

/* Detects per axis whether a tile wraps seamlessly (periodic) so AI/PBR
   models see continuous terrain across repeating edges and mirrored 2D grain
   (never 1D clamp streaks) across non-wrapping transition edges. */
static void detect_tile_wrap_indexed(const unsigned char *indices, const TvTerrain *terrain,
                                     int fog_enabled, int *wrap_x, int *wrap_y)
{
    const int n = TV_TILE_SIZE;
    double h_int = 0.0, h_wrap = 0.0, v_int = 0.0, v_wrap = 0.0;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            unsigned i0 = indices[y * n + x];
            unsigned ix = indices[y * n + ((x + 1) % n)];
            unsigned iy = indices[((y + 1) % n) * n + x];
            if (fog_enabled) {
                i0 = terrain->fog[i0];
                ix = terrain->fog[ix];
                iy = terrain->fog[iy];
            }
            const unsigned char *c0 = terrain->palette + i0 * 3;
            const unsigned char *cx = terrain->palette + ix * 3;
            const unsigned char *cy = terrain->palette + iy * 3;
            double dx = abs((int)c0[0] - (int)cx[0]) + abs((int)c0[1] - (int)cx[1]) + abs((int)c0[2] - (int)cx[2]);
            double dy = abs((int)c0[0] - (int)cy[0]) + abs((int)c0[1] - (int)cy[1]) + abs((int)c0[2] - (int)cy[2]);
            if (x == n - 1) h_wrap += dx; else h_int += dx;
            if (y == n - 1) v_wrap += dy; else v_int += dy;
        }
    }
    h_int /= (double)(n * (n - 1));
    v_int /= (double)(n * (n - 1));
    h_wrap /= (double)n;
    v_wrap /= (double)n;
    *wrap_x = (h_wrap <= h_int * 1.45 + 6.0);
    *wrap_y = (v_wrap <= v_int * 1.45 + 6.0);
}

static void detect_tile_wrap_rgba(const SDL_Surface *tile, int *wrap_x, int *wrap_y)
{
    const int w = tile->w, h = tile->h;
    const int step = w >= 256 ? 4 : 1;
    double h_int = 0.0, h_wrap = 0.0, v_int = 0.0, v_wrap = 0.0;
    long h_int_n = 0, h_wrap_n = 0, v_int_n = 0, v_wrap_n = 0;
    for (int y = 0; y < h; y += step) {
        const unsigned char *row = (const unsigned char *)tile->pixels + (size_t)y * tile->pitch;
        const unsigned char *row_next = (const unsigned char *)tile->pixels
            + (size_t)((y + 1) % h) * tile->pitch;
        for (int x = 0; x < w; x += step) {
            const unsigned char *c0 = row + (size_t)x * 4u;
            const unsigned char *cx = row + (size_t)((x + 1) % w) * 4u;
            const unsigned char *cy = row_next + (size_t)x * 4u;
            double dx = abs((int)c0[0] - (int)cx[0]) + abs((int)c0[1] - (int)cx[1]) + abs((int)c0[2] - (int)cx[2]);
            double dy = abs((int)c0[0] - (int)cy[0]) + abs((int)c0[1] - (int)cy[1]) + abs((int)c0[2] - (int)cy[2]);
            h_int += dx; ++h_int_n;
            v_int += dy; ++v_int_n;
        }
        const unsigned char *cl = row;
        const unsigned char *cr = row + (size_t)(w - 1) * 4u;
        h_wrap += abs((int)cl[0] - (int)cr[0]) + abs((int)cl[1] - (int)cr[1]) + abs((int)cl[2] - (int)cr[2]);
        ++h_wrap_n;
    }
    const unsigned char *rt = (const unsigned char *)tile->pixels;
    const unsigned char *rb = (const unsigned char *)tile->pixels + (size_t)(h - 1) * tile->pitch;
    for (int x = 0; x < w; x += step) {
        const unsigned char *ct = rt + (size_t)x * 4u;
        const unsigned char *cb = rb + (size_t)x * 4u;
        v_wrap += abs((int)ct[0] - (int)cb[0]) + abs((int)ct[1] - (int)cb[1]) + abs((int)ct[2] - (int)cb[2]);
        ++v_wrap_n;
    }
    h_int = h_int_n ? h_int / h_int_n : 0.0;
    v_int = v_int_n ? v_int / v_int_n : 0.0;
    h_wrap = h_wrap_n ? h_wrap / h_wrap_n : 0.0;
    v_wrap = v_wrap_n ? v_wrap / v_wrap_n : 0.0;
    *wrap_x = (h_wrap <= h_int * 1.45 + 6.0);
    *wrap_y = (v_wrap <= v_int * 1.45 + 6.0);
}

static void fill_strip_cell_at(SDL_Surface *strip, const TvTerrain *terrain,
                               size_t tile_index, int col, int row,
                               int fog_enabled, int clamp_only)
{
    const int tile = TV_TILE_SIZE, pad = tv_terrain_atlas_strip_pad();
    const int stride = tv_terrain_atlas_strip_stride();
    const unsigned char *indices = terrain->textures + tile_index * tile * tile;
    int window_x = col * stride;
    int window_y = row * stride;
    int wrap_x = 0, wrap_y = 0;
    if (!clamp_only)
        detect_tile_wrap_indexed(indices, terrain, fog_enabled, &wrap_x, &wrap_y);
    for (int y = 0; y < stride; ++y) {
        unsigned char *out = (unsigned char *)strip->pixels
                             + (size_t)(window_y + y) * strip->pitch
                             + (size_t)window_x * 4;
        int ly = y - pad;
        if (clamp_only) {
            if (ly < 0) ly = 0;
            if (ly >= tile) ly = tile - 1;
        } else {
            ly = wrap_y ? wrap_index(ly, tile) : mirror_index(ly, tile);
        }
        for (int x = 0; x < stride; ++x) {
            int lx = x - pad;
            if (clamp_only) {
                if (lx < 0) lx = 0;
                if (lx >= tile) lx = tile - 1;
            } else {
                lx = wrap_x ? wrap_index(lx, tile) : mirror_index(lx, tile);
            }
            unsigned index = indices[ly * tile + lx];
            if (fog_enabled) index = terrain->fog[index];
            memcpy(out + 4 * x, terrain->palette + index * 3, 3);
            out[4 * x + 3] = 255;
        }
    }
}

static void fill_strip_cell(SDL_Surface *strip, const TvTerrain *terrain,
                            size_t tile_index, unsigned cell, int fog_enabled, int clamp_only)
{
    fill_strip_cell_at(strip, terrain, tile_index, (int)cell, 0, fog_enabled, clamp_only);
}

SDL_Surface *tv_terrain_atlas_strip(const TvTerrain *terrain, size_t first,
                                     unsigned cells, int fog_enabled)
{
    const int stride = tv_terrain_atlas_strip_stride();
    SDL_Surface *strip = SDL_CreateSurface((int)cells * stride, stride, SDL_PIXELFORMAT_RGBA32);
    unsigned cell;
    if (!strip) {
        fprintf(stderr, "Cannot allocate the AI strip: %s\n", SDL_GetError());
        return NULL;
    }
    for (cell = 0; cell < cells; ++cell)
        fill_strip_cell(strip, terrain, first + (size_t)cell, cell, fog_enabled, 1);
    return strip;
}

static SDL_Surface *build_grid_indices(const TvTerrain *terrain, const size_t *indices,
                                        unsigned cells, unsigned cols, unsigned rows, int fog_enabled)
{
    const int stride = tv_terrain_atlas_strip_stride();
    SDL_Surface *grid = SDL_CreateSurface((int)cols * stride, (int)rows * stride,
                                          SDL_PIXELFORMAT_RGBA32);
    if (!grid) {
        fprintf(stderr, "Cannot allocate the AI grid: %s\n", SDL_GetError());
        return NULL;
    }
    for (unsigned cell = 0; cell < cells; ++cell) {
        int col = (int)(cell % cols);
        int row = (int)(cell / cols);
        fill_strip_cell_at(grid, terrain, indices[cell], col, row, fog_enabled, 0);
    }
    return grid;
}

static TvPoolEntry *open_tile(const TvTerrain *terrain, size_t i, int mode, int fog)
{
    /* The software fallback bakes a level-specific fog table into the pixels. */
    if (fog || i >= TV_MAX_TEXTURES || !terrain->texture_names[i][0]) return NULL;
    const unsigned char *native = terrain->texture_sources[i];
    return tv_pool_open(terrain->texture_names[i], mode, TV_TILE,
                        native ? native : terrain->textures + i * 4096,
                        native ? 65536 : 4096, terrain->palette,
                        mode == 2 ? 512 : mode ? 256 : 64);
}

SDL_Surface *tv_terrain_preview(const TvTerrain *terrain, const TvTerrainAtlas *atlas, size_t index)
{
    if (!atlas || !terrain || index >= terrain->texture_count) return NULL;
    int mode = atlas->cell >= 512 ? 2 : atlas->cell >= 256 ? 1 : 0;
    TvPoolEntry *entry = open_tile(terrain, index, mode, 0);
    TvBc7Image image = {0};
    SDL_Surface *preview = NULL;
    if (tv_pool_get(entry, 0, &image)) {
        preview = tv_bc7_decode_mip_surface(&image, mode == 2 ? 3 : mode == 1 ? 2 : 0);
        tv_bc7_free(&image);
    }
    tv_pool_close(entry);
    if (preview && (preview->w != TV_TILE_SIZE || preview->h != TV_TILE_SIZE)) {
        SDL_DestroySurface(preview);
        return NULL;
    }
    return preview;
}

static void free_bc7_tiles(TvBc7Image *tiles, size_t count)
{
    if (!tiles) return;
    for (size_t i = 0; i < count; ++i) tv_bc7_free(&tiles[i]);
    free(tiles);
}

/* Copies one RGBA32 tile into a wrap/mirror padded grid cell so SPAN's
   convolutional receptive field never sees neighbour tiles or 1D clamp streaks. */
static void fill_padded_strip_cell_at(SDL_Surface *strip, const SDL_Surface *tile,
                                      int col, int row, int cell, int pad)
{
    const int stride = cell + pad * 2;
    const int origin_x = col * stride;
    const int origin_y = row * stride;
    int wrap_x = 0, wrap_y = 0;
    detect_tile_wrap_rgba(tile, &wrap_x, &wrap_y);
    for (int y = 0; y < stride; ++y) {
        int sy = wrap_y ? wrap_index(y - pad, cell) : mirror_index(y - pad, cell);
        const unsigned char *srow = (const unsigned char *)tile->pixels
            + (size_t)sy * (size_t)tile->pitch;
        unsigned char *drow = (unsigned char *)strip->pixels
            + (size_t)(origin_y + y) * (size_t)strip->pitch + (size_t)origin_x * 4u;
        for (int x = 0; x < stride; ++x) {
            int sx = wrap_x ? wrap_index(x - pad, cell) : mirror_index(x - pad, cell);
            memcpy(drow + (size_t)x * 4u, srow + (size_t)sx * 4u, 4u);
        }
    }
}

static void fill_padded_strip_cell(SDL_Surface *strip, const SDL_Surface *tile,
                                   unsigned cell_idx, int cell, int pad)
{
    fill_padded_strip_cell_at(strip, tile, (int)cell_idx, 0, cell, pad);
}

typedef struct {
    const TvTerrain *terrain;
    const size_t *missing;
    size_t offset;
    unsigned in_batch;
    unsigned cols;
    int cell;
    int p1_cell;
    int p2_stride;
    int p2_pad;
    int ultra;
    int fog_enabled;
    SDL_Surface *upscaled;
    SDL_Surface *pass2_out;
    TvBc7Image *tiles;
    TvPoolEntry **entries;
    int ok;
} AtlasEncodeJob;

static int SDLCALL atlas_encode_batch_worker(void *data)
{
    AtlasEncodeJob *job = (AtlasEncodeJob *)data;
    const int pad = tv_terrain_atlas_strip_pad();
    const int stride = tv_terrain_atlas_strip_stride();
    job->ok = 1;
    for (unsigned c = 0; c < job->in_batch; ++c) {
        const size_t idx = job->missing[job->offset + c];
        const int col = (int)(c % job->cols);
        const int row = (int)(c / job->cols);
        SDL_Surface *tile_surface = NULL;
        int ok = 0;
        if (job->ultra && job->pass2_out) {
            SDL_Surface *raw_1024 = SDL_CreateSurface(job->p1_cell * 4, job->p1_cell * 4,
                                                      SDL_PIXELFORMAT_RGBA32);
            if (raw_1024) {
                SDL_Rect src = {(col * job->p2_stride + job->p2_pad) * 4,
                                (row * job->p2_stride + job->p2_pad) * 4,
                                job->p1_cell * 4, job->p1_cell * 4};
                SDL_Rect dst = {0, 0, job->p1_cell * 4, job->p1_cell * 4};
                if (SDL_BlitSurface(job->pass2_out, &src, raw_1024, &dst)) {
                    tile_surface = tv_ai_scale_downsample_half(raw_1024);
                    ok = tile_surface != NULL;
                }
                SDL_DestroySurface(raw_1024);
            }
        } else {
            tile_surface = SDL_CreateSurface(job->cell, job->cell, SDL_PIXELFORMAT_RGBA32);
            if (tile_surface) {
                if (job->upscaled) {
                    SDL_Rect src = {(col * stride + pad) * 4, (row * stride + pad) * 4,
                                    TV_TILE_SIZE * 4, TV_TILE_SIZE * 4};
                    SDL_Rect dst = {0, 0, job->cell, job->cell};
                    ok = (job->cell == job->p1_cell)
                        ? (SDL_BlitSurface(job->upscaled, &src, tile_surface, &dst) ? 1 : 0)
                        : (SDL_BlitSurfaceScaled(job->upscaled, &src, tile_surface, &dst,
                                                 SDL_SCALEMODE_LINEAR) ? 1 : 0);
                } else {
                    blit_cell(tile_surface, 0, 0, 0,
                              job->terrain->textures + idx * TV_TILE_SIZE * TV_TILE_SIZE,
                              job->terrain, job->fog_enabled, job->cell);
                    ok = 1;
                }
            }
        }
        if (!tile_surface || !ok || !tv_bc7_encode_surface_mips(tile_surface, &job->tiles[idx])) {
            fprintf(stderr, "Cannot BC7-encode upscaled tile %zu\n", idx);
            SDL_DestroySurface(tile_surface);
            job->ok = 0;
            break;
        }
        if (job->ultra ? job->pass2_out != NULL : job->upscaled != NULL)
            tv_pool_put(job->entries[idx], 0, &job->tiles[idx]);
        SDL_DestroySurface(tile_surface);
    }
    SDL_DestroySurface(job->pass2_out);
    SDL_DestroySurface(job->upscaled);
    job->pass2_out = NULL;
    job->upscaled = NULL;
    return job->ok ? 0 : 1;
}

typedef struct {
    const TvTerrain *terrain;
    const size_t *missing;
    size_t missing_count;
    int cell;
    int fog_enabled;
    SDL_AtomicInt *next_index;
    SDL_AtomicInt *done_count;
    TvBc7Image *albedo_out;
    TvBc7Image *normal_out;
    TvBc7Image *roughness_out;
    TvBc7Image *height_out;
    int ok;
} ProcAtlasWorker;

static int SDLCALL proc_atlas_worker(void *data)
{
    ProcAtlasWorker *w = (ProcAtlasWorker *)data;
    unsigned char rgba64[TV_TILE_SIZE * TV_TILE_SIZE * 4];
    unsigned char *rgba256 = (unsigned char *)malloc(256 * 256 * 4);
    w->ok = 1;
    for (;;) {
        int slot = SDL_AddAtomicInt(w->next_index, 1);
        if (slot < 0 || (size_t)slot >= w->missing_count) break;
        size_t idx = w->missing[slot];
        const unsigned char *indices = w->terrain->textures + idx * TV_TILE_SIZE * TV_TILE_SIZE;
        for (int p = 0; p < TV_TILE_SIZE * TV_TILE_SIZE; ++p) {
            unsigned ci = indices[p];
            if (w->fog_enabled) ci = w->terrain->fog[ci];
            rgba64[p * 4 + 0] = w->terrain->palette[ci * 3 + 0];
            rgba64[p * 4 + 1] = w->terrain->palette[ci * 3 + 1];
            rgba64[p * 4 + 2] = w->terrain->palette[ci * 3 + 2];
            rgba64[p * 4 + 3] = 255;
        }
        const unsigned char *native256 = (idx < TV_MAX_TEXTURES) ? w->terrain->texture_sources[idx] : NULL;
        const unsigned char *src256_ptr = NULL;
        if (native256 && rgba256) {
            for (int p = 0; p < 256 * 256; ++p) {
                unsigned ci = native256[p];
                if (w->fog_enabled) ci = w->terrain->fog[ci];
                rgba256[p * 4 + 0] = w->terrain->palette[ci * 3 + 0];
                rgba256[p * 4 + 1] = w->terrain->palette[ci * 3 + 1];
                rgba256[p * 4 + 2] = w->terrain->palette[ci * 3 + 2];
                rgba256[p * 4 + 3] = 255;
            }
            src256_ptr = rgba256;
        }
        const char *tname = (idx < TV_MAX_TEXTURES) ? w->terrain->texture_names[idx] : "";
        TvProcSynthResult res = {0};
        if (!tv_proc_synth_tile(rgba64, src256_ptr, tname, w->cell, &res)) {
            w->ok = 0;
            break;
        }
        int ok = tv_bc7_encode_surface_mips(res.albedo, &w->albedo_out[slot])
              && tv_bc7_encode_surface_normal_mips(res.normal, &w->normal_out[slot])
              && tv_bc7_encode_surface_linear_mips(res.roughness, &w->roughness_out[slot])
              && tv_bc7_encode_surface_linear_mips(res.height, &w->height_out[slot]);
        tv_proc_synth_free(&res);
        if (!ok) {
            w->ok = 0;
            break;
        }
        SDL_AddAtomicInt(w->done_count, 1);
    }
    free(rgba256);
    return w->ok ? 0 : 1;
}

/* Loads or generates single BC7 tiles for every texture in the level.
   Original (0) caches 64x64 (`orig_`), High (1) caches 256x256 (`high`),
   Ultra (2) caches 512x512 (`ultra`). Uses the fast deterministic procedural
   synthesizer + PBR generator by default (disable with TV_PROC_TEX=0 to fall
   back to the legacy SPAN 4x AI upscaler). */
static TvBc7Image *prepare_bc7_tiles(const TvTerrain *terrain, TvPoolEntry **entries,
                                     int fog_enabled, int *ai_textures)
{
    const size_t count = terrain->texture_count;
    TvBc7Image *tiles = (TvBc7Image *)calloc(count, sizeof(*tiles));
    size_t *missing = NULL;
    size_t missing_count = 0;
    if (!tiles) {
        fprintf(stderr, "Cannot allocate BC7 tile table\n");
        return NULL;
    }

    if (*ai_textures > 0) {
        const int ultra = (*ai_textures >= 2);
        const int p1_cell = TV_TILE_SIZE * 4;
        const int cell = ultra ? TV_TILE_SIZE * 8 : p1_cell;
        const int mips = tv_bc7_mip_count(cell, cell);
        missing = (size_t *)malloc(count * sizeof(*missing));
        if (!missing) {
            fprintf(stderr, "Cannot allocate AI miss list\n");
            free_bc7_tiles(tiles, count);
            return NULL;
        }
        for (size_t i = 0; i < count; ++i) {

            if (!tv_pool_get(entries[i], 0, &tiles[i])
                || tiles[i].width != cell || tiles[i].height != cell
                || tiles[i].mip_levels != mips) {
                tv_bc7_free(&tiles[i]);
                missing[missing_count++] = i;
            }
        }
        if (missing_count > 0 && tv_proc_synth_enabled()) {
            const char *stage = ultra ? "SYNTHESIZING TERRAIN (ULTRA)" : "SYNTHESIZING TERRAIN";
            TvBc7Image *alb_out = (TvBc7Image *)calloc(missing_count, sizeof(*alb_out));
            TvBc7Image *nrm_out = (TvBc7Image *)calloc(missing_count, sizeof(*nrm_out));
            TvBc7Image *rgh_out = (TvBc7Image *)calloc(missing_count, sizeof(*rgh_out));
            TvBc7Image *hgt_out = (TvBc7Image *)calloc(missing_count, sizeof(*hgt_out));
            if (!alb_out || !nrm_out || !rgh_out || !hgt_out) {
                free(alb_out); free(nrm_out); free(rgh_out); free(hgt_out);
                free(missing);
                free_bc7_tiles(tiles, count);
                return NULL;
            }
            int cpus = SDL_GetNumLogicalCPUCores();
            int nthreads = cpus > 2 ? cpus - 1 : 1;
            if (nthreads > 8) nthreads = 8;
            if ((size_t)nthreads > missing_count) nthreads = (int)missing_count;

            SDL_AtomicInt next_index;
            SDL_AtomicInt done_count;
            SDL_SetAtomicInt(&next_index, 0);
            SDL_SetAtomicInt(&done_count, 0);
            report_atlas_progress(stage, 0, (int)missing_count);

            ProcAtlasWorker workers[8];
            SDL_Thread *threads[8] = {0};
            for (int t = 0; t < nthreads; ++t) {
                workers[t] = (ProcAtlasWorker){
                    .terrain = terrain,
                    .missing = missing,
                    .missing_count = missing_count,
                    .cell = cell,
                    .fog_enabled = fog_enabled,
                    .next_index = &next_index,
                    .done_count = &done_count,
                    .albedo_out = alb_out,
                    .normal_out = nrm_out,
                    .roughness_out = rgh_out,
                    .height_out = hgt_out,
                    .ok = 0
                };
                if (t > 0) threads[t] = SDL_CreateThread(proc_atlas_worker, "proc_synth", &workers[t]);
            }
            proc_atlas_worker(&workers[0]);
            int all_ok = workers[0].ok;
            for (int t = 1; t < nthreads; ++t) {
                if (threads[t]) {
                    SDL_WaitThread(threads[t], NULL);
                    if (!workers[t].ok) all_ok = 0;
                }
            }
            report_atlas_progress(stage, (int)missing_count, (int)missing_count);
            if (!all_ok) {
                free_bc7_tiles(alb_out, missing_count);
                free_bc7_tiles(nrm_out, missing_count);
                free_bc7_tiles(rgh_out, missing_count);
                free_bc7_tiles(hgt_out, missing_count);
                free(missing);
                free_bc7_tiles(tiles, count);
                return NULL;
            }
            for (size_t s = 0; s < missing_count; ++s) {
                size_t idx = missing[s];
                tiles[idx] = alb_out[s];
                alb_out[s] = (TvBc7Image){0};
                if (entries[idx]) {
                    /* Store albedo (slot 0) first (clears any prior complete set on
                       duplicate tiles), then PBR maps 1..3 so the set commits cleanly. */
                    tv_pool_put(entries[idx], 0, &tiles[idx]);
                    tv_pool_put(entries[idx], 1 + TV_AI_PBR_NORMAL, &nrm_out[s]);
                    tv_pool_put(entries[idx], 1 + TV_AI_PBR_ROUGHNESS, &rgh_out[s]);
                    tv_pool_put(entries[idx], 1 + TV_AI_PBR_HEIGHT, &hgt_out[s]);
                }
            }
            free_bc7_tiles(alb_out, missing_count);
            free_bc7_tiles(nrm_out, missing_count);
            free_bc7_tiles(rgh_out, missing_count);
            free_bc7_tiles(hgt_out, missing_count);
            missing_count = 0;
        }
        if (missing_count > 0 && !tv_ai_scale_level_4x_available()) {
            fprintf(stderr, "AI upscaler: no level 4x model "
                            "(assets/ai/level-4x.*); keeping the original textures\n");
            for (size_t i = 0; i < count; ++i) tv_bc7_free(&tiles[i]);
            free(missing);
            missing = NULL;
            *ai_textures = 0;
            for (size_t i = 0; i < count; ++i) {
                tv_pool_close(entries[i]);
                entries[i] = open_tile(terrain, i, 0, fog_enabled);
            }
        } else if (missing_count > 0) {
            const int pad = tv_terrain_atlas_strip_pad();
            const int stride = tv_terrain_atlas_strip_stride();
            const unsigned max_cols = ultra ? 4u : 6u;
            const unsigned max_rows = 4u;
            const unsigned batch_cells = max_cols * max_rows;
            size_t offset = 0;
            const char *stage = ultra ? "UPSCALING TERRAIN (ULTRA)" : "UPSCALING TERRAIN";
            AtlasEncodeJob jobs[2] = {{0}, {0}};
            int job_idx = 0;
            SDL_Thread *encode_thread = NULL;
            size_t prev_done = 0;
            report_atlas_progress(stage, 0, (int)missing_count);
            while (offset < missing_count) {
                unsigned in_batch = batch_cells;
                if ((size_t)in_batch > missing_count - offset)
                    in_batch = (unsigned)(missing_count - offset);
                unsigned cols = in_batch < max_cols ? in_batch : max_cols;
                unsigned rows = (in_batch + cols - 1u) / cols;
                SDL_Surface *strip = build_grid_indices(terrain, missing + offset,
                                                        in_batch, cols, rows, fog_enabled);
                SDL_Surface *upscaled = strip ? tv_ai_scale_level_4x(strip) : NULL;
                SDL_Surface *pass2_out = NULL;
                const int p2_pad = 32;
                const int p2_stride = p1_cell + p2_pad * 2;
                if (ultra && upscaled) {
                    SDL_Surface *p2_grid = SDL_CreateSurface((int)cols * p2_stride,
                                                             (int)rows * p2_stride,
                                                             SDL_PIXELFORMAT_RGBA32);
                    SDL_Surface *p1_tile = SDL_CreateSurface(p1_cell, p1_cell, SDL_PIXELFORMAT_RGBA32);
                    if (p2_grid && p1_tile) {
                        SDL_SetSurfaceBlendMode(upscaled, SDL_BLENDMODE_NONE);
                        for (unsigned c = 0; c < in_batch; ++c) {
                            int col = (int)(c % cols);
                            int row = (int)(c / cols);
                            SDL_Rect src = {(col * stride + pad) * 4, (row * stride + pad) * 4,
                                            p1_cell, p1_cell};
                            SDL_Rect dst = {0, 0, p1_cell, p1_cell};
                            SDL_BlitSurface(upscaled, &src, p1_tile, &dst);
                            fill_padded_strip_cell_at(p2_grid, p1_tile, col, row, p1_cell, p2_pad);
                        }
                        pass2_out = tv_ai_scale_level_4x(p2_grid);
                    }
                    SDL_DestroySurface(p1_tile);
                    SDL_DestroySurface(p2_grid);
                }
                SDL_DestroySurface(strip);
                if (encode_thread) {
                    SDL_WaitThread(encode_thread, NULL);
                    encode_thread = NULL;
                    AtlasEncodeJob *prev = &jobs[job_idx ^ 1];
                    if (!prev->ok) {
                        SDL_DestroySurface(pass2_out);
                        SDL_DestroySurface(upscaled);
                        free(missing);
                        free_bc7_tiles(tiles, count);
                        return NULL;
                    }
                    report_atlas_progress(stage, (int)prev_done, (int)missing_count);
                }
                AtlasEncodeJob *curr = &jobs[job_idx];
                *curr = (AtlasEncodeJob){
                    .terrain = terrain,
                    .missing = missing,
                    .offset = offset,
                    .in_batch = in_batch,
                    .cols = cols,
                    .cell = cell,
                    .p1_cell = p1_cell,
                    .p2_stride = p2_stride,
                    .p2_pad = p2_pad,
                    .ultra = ultra,
                    .fog_enabled = fog_enabled,
                    .upscaled = upscaled,
                    .pass2_out = pass2_out,
                    .tiles = tiles,
                    .entries = entries,
                    .ok = 0
                };
                prev_done = offset + in_batch;
                encode_thread = SDL_CreateThread(atlas_encode_batch_worker, "atlas_bc7", curr);
                if (!encode_thread) {
                    atlas_encode_batch_worker(curr);
                    if (!curr->ok) {
                        free(missing);
                        free_bc7_tiles(tiles, count);
                        return NULL;
                    }
                    report_atlas_progress(stage, (int)prev_done, (int)missing_count);
                }
                job_idx ^= 1;
                offset += in_batch;
            }
            if (encode_thread) {
                SDL_WaitThread(encode_thread, NULL);
                AtlasEncodeJob *last = &jobs[job_idx ^ 1];
                if (!last->ok) {
                    free(missing);
                    free_bc7_tiles(tiles, count);
                    return NULL;
                }
                report_atlas_progress(stage, (int)prev_done, (int)missing_count);
            }
        }
        free(missing);
    }

    if (!*ai_textures) {
        const int cell = TV_TILE_SIZE;
        const int mips = tv_bc7_mip_count(cell, cell);
        SDL_Surface *tile_surface = SDL_CreateSurface(cell, cell, SDL_PIXELFORMAT_RGBA32);
        if (!tile_surface) {
            fprintf(stderr, "Cannot allocate original tile surface: %s\n", SDL_GetError());
            free_bc7_tiles(tiles, count);
            return NULL;
        }
        for (size_t i = 0; i < count; ++i) {

            if (tv_pool_get(entries[i], 0, &tiles[i])
                && tiles[i].width == cell && tiles[i].height == cell
                && tiles[i].mip_levels == mips) {
                continue;
            }
            tv_bc7_free(&tiles[i]);
            blit_cell(tile_surface, 0, 0, 0,
                      terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE,
                      terrain, fog_enabled, cell);
            if (!tv_bc7_encode_surface_mips(tile_surface, &tiles[i])) {
                fprintf(stderr, "Cannot BC7-encode original tile %zu\n", i);
                SDL_DestroySurface(tile_surface);
                free_bc7_tiles(tiles, count);
                return NULL;
            }
            tv_pool_put(entries[i], 0, &tiles[i]);
            report_atlas_progress("PREPARING TERRAIN", (int)(i + 1), (int)count);
        }
        SDL_DestroySurface(tile_surface);
    }

    return tiles;
}

static void fill_pbr_strip_cell(SDL_Surface *strip, const SDL_Surface *tile,
                                unsigned cell_idx, int cell, int pad)
{
    fill_padded_strip_cell(strip, tile, cell_idx, cell, pad);
}

/* Missing SPAN models leave the corresponding GPU array unset. */
static SDL_GPUTexture *prepare_pbr_array(SDL_Renderer *renderer, const TvTerrain *terrain,
                                         TvPoolEntry **entries, int cell,
                                         const TvBc7Image *albedo_tiles,
                                         SDL_Surface **decoded_albedo, TvAiPbrMap map)
{
    const char *pbr_env = getenv("TV_AI_PBR");
    const size_t count = terrain->texture_count;
    const int mips = tv_bc7_mip_count(cell, cell);
    TvBc7Image *pbr_tiles = NULL;
    size_t *missing = NULL;
    size_t missing_count = 0;
    SDL_GPUTexture *gpu_array = NULL;

    if ((pbr_env && !strcmp(pbr_env, "0")) || count == 0) return NULL;

    pbr_tiles = (TvBc7Image *)calloc(count, sizeof(*pbr_tiles));
    missing = (size_t *)malloc(count * sizeof(*missing));
    if (!pbr_tiles || !missing) {
        free(missing);
        free_bc7_tiles(pbr_tiles, count);
        return NULL;
    }

    for (size_t i = 0; i < count; ++i) {
        if (!tv_pool_get(entries[i], 1 + map, &pbr_tiles[i])
            || pbr_tiles[i].width != cell || pbr_tiles[i].height != cell
            || pbr_tiles[i].mip_levels != mips) {
            tv_bc7_free(&pbr_tiles[i]);
            missing[missing_count++] = i;
        }
    }

    if (missing_count > 0) {
        if (!tv_ai_pbr_available(map)) {
            free(missing);
            free_bc7_tiles(pbr_tiles, count);
            return NULL;
        }
        /* 32-texel clamp pad exceeds SPAN's ~20px receptive-field radius. */
        const int pad = 32;
        const int stride = cell + pad * 2;
        unsigned batch_cells = (unsigned)(TV_AI_MAX_INPUT_SIDE / stride);
        size_t offset = 0;
        static const char *const kPbrStageNames[TV_AI_PBR_COUNT] = {
            "GENERATING NORMAL MAPS", "GENERATING ROUGHNESS MAPS", "GENERATING HEIGHT MAPS"
        };
        const char *pbr_stage = (map >= 0 && map < TV_AI_PBR_COUNT)
            ? kPbrStageNames[map] : "GENERATING PBR MAPS";
        if (batch_cells < 1) batch_cells = 1;
        report_atlas_progress(pbr_stage, 0, (int)missing_count);
        while (offset < missing_count) {
            unsigned in_batch = batch_cells;
            if ((size_t)in_batch > missing_count - offset)
                in_batch = (unsigned)(missing_count - offset);
            SDL_Surface *strip = SDL_CreateSurface((int)in_batch * stride, stride,
                                                   SDL_PIXELFORMAT_RGBA32);
            if (!strip) {
                free(missing);
                free_bc7_tiles(pbr_tiles, count);
                return NULL;
            }
            for (unsigned c = 0; c < in_batch; ++c) {
                const size_t idx = missing[offset + c];
                if (!decoded_albedo[idx])
                    decoded_albedo[idx] = tv_bc7_decode_surface(&albedo_tiles[idx]);
                if (!decoded_albedo[idx]) {
                    SDL_DestroySurface(strip);
                    free(missing);
                    free_bc7_tiles(pbr_tiles, count);
                    return NULL;
                }
                fill_pbr_strip_cell(strip, decoded_albedo[idx], c, cell, pad);
            }
            SDL_Surface *generated = tv_ai_pbr_generate(strip, map);
            if (!generated) {
                SDL_DestroySurface(strip);
                free(missing);
                free_bc7_tiles(pbr_tiles, count);
                return NULL;
            }
            const int out_scale = generated->w / strip->w;
            for (unsigned c = 0; c < in_batch; ++c) {
                const size_t idx = missing[offset + c];
                SDL_Surface *tile_surface = SDL_CreateSurface(cell, cell, SDL_PIXELFORMAT_RGBA32);
                if (!tile_surface) {
                    SDL_DestroySurface(generated);
                    SDL_DestroySurface(strip);
                    free(missing);
                    free_bc7_tiles(pbr_tiles, count);
                    return NULL;
                }
                SDL_Rect src = {
                    ((int)c * stride + pad) * out_scale,
                    pad * out_scale,
                    cell * out_scale,
                    cell * out_scale
                };
                SDL_Rect dst = {0, 0, cell, cell};
                int ok = out_scale == 1
                    ? (SDL_BlitSurface(generated, &src, tile_surface, &dst) ? 1 : 0)
                    : (SDL_BlitSurfaceScaled(generated, &src, tile_surface, &dst,
                                             SDL_SCALEMODE_LINEAR) ? 1 : 0);
                if (ok) {
                    ok = (map == TV_AI_PBR_NORMAL)
                        ? tv_bc7_encode_surface_normal_mips(tile_surface, &pbr_tiles[idx])
                        : tv_bc7_encode_surface_linear_mips(tile_surface, &pbr_tiles[idx]);
                }
                if (ok) tv_pool_put(entries[idx], 1 + map, &pbr_tiles[idx]);
                SDL_DestroySurface(tile_surface);
                report_atlas_progress(pbr_stage, (int)(offset + c + 1), (int)missing_count);
                if (!ok) {
                    SDL_DestroySurface(generated);
                    SDL_DestroySurface(strip);
                    free(missing);
                    free_bc7_tiles(pbr_tiles, count);
                    return NULL;
                }
            }
            SDL_DestroySurface(generated);
            SDL_DestroySurface(strip);
            offset += in_batch;
        }
    }
    free(missing);

    if (!renderer) {
        free_bc7_tiles(pbr_tiles, count);
        return NULL;
    }
    TvGpuBc7Layer *layers = malloc(count * sizeof(*layers));
    if (layers) {
        SDL_GPUDevice *unused_device = NULL;
        for (size_t i = 0; i < count; ++i) {
            layers[i].blocks = pbr_tiles[i].blocks;
            layers[i].size = pbr_tiles[i].size;
        }
        gpu_array = tv_gpu_texture_from_bc7_array(renderer, cell, cell, mips,
                                                  layers, count, &unused_device);
        free(layers);
    }
    free_bc7_tiles(pbr_tiles, count);
    return gpu_array;
}

/* --- The split plan -------------------------------------------------------
   The virtual atlas (columns x fog_rows cells of `cell` texels) chops into
   splits of at most `budget` texels per side (capped at 8192x8192). */
static void plan_splits(int columns, int fog_rows, int budget, int cell,
                        int *cells_per_split_x, int *split_count_x,
                        int *cells_per_split_y, int *split_count_y)
{
    *cells_per_split_x = budget / cell;
    if (*cells_per_split_x < 1) *cells_per_split_x = 1;
    if (*cells_per_split_x > columns) *cells_per_split_x = columns;
    *split_count_x = (columns + *cells_per_split_x - 1) / *cells_per_split_x;
    *cells_per_split_y = budget / cell;
    if (*cells_per_split_y < 1) *cells_per_split_y = 1;
    if (*cells_per_split_y > fog_rows) *cells_per_split_y = fog_rows;
    *split_count_y = (fog_rows + *cells_per_split_y - 1) / *cells_per_split_y;
}

void tv_warm_terrain(TvTerrain *terrain, TvWarmup *job)
{
    TvTerrain *one = malloc(sizeof(*one));
    if (!one) return;
    *one = *terrain;
    one->texture_count = 1;
    for (size_t i = 0; i < terrain->texture_count && tv_warm_next(job); ++i) {
        one->textures = terrain->textures + 4096 * i;
        one->texture_sources[0] = terrain->texture_sources[i];
        SDL_strlcpy(one->texture_names[0], terrain->texture_names[i], sizeof(one->texture_names[0]));
        int mode = job->preset;
        TvPoolEntry *entry = open_tile(one, 0, mode, 0);
        if (!tv_pool_first_visit(entry)) { tv_pool_close(entry); continue; }
        TvBc7Image *tile = prepare_bc7_tiles(one, &entry, 0, &mode);
        SDL_Surface *decoded = NULL;
        if (tile) {
            for (int map = 0; map < TV_AI_PBR_COUNT; ++map)
                prepare_pbr_array(NULL, one, &entry, tile->width, tile, &decoded, map);
            SDL_DestroySurface(decoded);
            free_bc7_tiles(tile, 1);
        }
        tv_pool_close(entry);
    }
    free(one);
}

static TvTerrainAtlas *build_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                                   int fog_enabled, TvPoolEntry **entries, int ai_textures);

static void release_array(void *bundle)
{
    tv_terrain_atlas_free(bundle);
}

TvTerrainAtlas *tv_terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                                 int fog_enabled, int ai_textures)
{
    TvPoolEntry **entries = calloc(terrain->texture_count, sizeof(*entries));
    if (!entries) return NULL;
    TvTerrainAtlas *atlas = build_atlas(renderer, terrain, fog_enabled, entries, ai_textures);
    for (size_t i = 0; i < terrain->texture_count; ++i) tv_pool_close(entries[i]);
    free(entries);
    return atlas;
}

static TvTerrainAtlas *build_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                                   int fog_enabled, TvPoolEntry **entries, int ai_textures)
{
    SDL_PropertiesID properties = SDL_GetRendererProperties(renderer);
    int max_texture_size = (int)SDL_GetNumberProperty(properties,
        SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    const int is_gpu = tv_gpu_scene_get(renderer) != NULL;
    const int use_bc7 = is_gpu && tv_gpu_supports_bc7(renderer);
    const int columns = TV_ATLAS_COLUMNS;
    const int texture_rows = (int)((terrain->texture_count + columns - 1) / columns);
    const int fog_levels = is_gpu ? 1 : TV_FOG_LEVELS;
    const int fog_rows = texture_rows * fog_levels;
    int budget = max_texture_size > TV_ATLAS_MIN_BUDGET
        ? max_texture_size : TV_ATLAS_MIN_BUDGET;
    int cells_per_split_x, split_count_x, cells_per_split_y, split_count_y;
    TvBc7Image *tiles = NULL;
    TvTerrainAtlas *atlas = NULL;
    int cell, split_x, split_y;

    if (budget > TV_ATLAS_MAX_BUDGET) budget = TV_ATLAS_MAX_BUDGET;
    if (is_gpu) fog_enabled = 0;
    if (!properties || terrain->texture_count <= 0) {
        fprintf(stderr, "No level textures for the terrain atlas\n");
        return NULL;
    }
    if (ai_textures >= 2 && budget < TV_TILE_SIZE * 8) ai_textures = 1;
    if (ai_textures == 1 && budget < TV_TILE_SIZE * 4) {
        fprintf(stderr, "AI texture atlas exceeds renderer limit, using originals\n");
        ai_textures = 0;
    }

    for (size_t i = 0; i < terrain->texture_count; ++i)
        entries[i] = open_tile(terrain, i, ai_textures, fog_enabled);
    if (use_bc7) {
        atlas = tv_pool_array(renderer, entries, terrain->texture_count);
        if (atlas) {
            ++atlas->extra_references;
            terrain_atlas_cell = atlas->cell;
            return atlas;
        }
    }
prepare_tiles:
    tiles = prepare_bc7_tiles(terrain, entries, fog_enabled, &ai_textures);
    if (!tiles) return NULL;

    cell = ai_textures >= 2 ? TV_TILE_SIZE * 8
         : ai_textures == 1 ? TV_TILE_SIZE * 4 : TV_TILE_SIZE;
    atlas = (TvTerrainAtlas *)calloc(1, sizeof(*atlas));
    if (!atlas) {
        fprintf(stderr, "Cannot allocate the terrain atlas\n");
        free_bc7_tiles(tiles, terrain->texture_count);
        return NULL;
    }
    atlas->columns = columns;
    atlas->fog_rows = fog_rows;
    atlas->fog_levels = fog_levels;
    atlas->cell = (float)cell;
    terrain_atlas_cell = atlas->cell;

    if (use_bc7) {
        /* Mipmapped BC7 2D texture array: one layer per level tile, full Kaiser
           mip chain per tile, zero cross-tile bleed and one GPU texture bind. */
        const int mips = tv_bc7_mip_count(cell, cell);
        TvGpuBc7Layer *layers = (TvGpuBc7Layer *)malloc(terrain->texture_count * sizeof(*layers));
        if (!layers) {
            fprintf(stderr, "Cannot allocate BC7 2D array layer table\n");
            free(atlas);
            free_bc7_tiles(tiles, terrain->texture_count);
            return NULL;
        }
        for (size_t i = 0; i < terrain->texture_count; ++i) {
            layers[i].blocks = tiles[i].blocks;
            layers[i].size = tiles[i].size;
        }
        atlas->array_texture = tv_gpu_texture_from_bc7_array(renderer, cell, cell, mips,
                                                             layers, terrain->texture_count,
                                                             &atlas->array_device);
        free(layers);
        if (!atlas->array_texture) {
            int retry = 0;
            for (size_t i = 0; i < terrain->texture_count; ++i)
                retry |= tv_pool_reject_upload(entries[i]);
            free_bc7_tiles(tiles, terrain->texture_count);
            free(atlas);
            if (retry) goto prepare_tiles;
            return NULL;
        }
        atlas->array_layers = (int)terrain->texture_count;
        atlas->array_mips = mips;

        /* Optional SPAN maps share the albedo entry. */
        {
            SDL_Surface **decoded = (SDL_Surface **)calloc(terrain->texture_count, sizeof(*decoded));
            if (decoded) {
                atlas->normal_array = prepare_pbr_array(renderer, terrain, entries,
                                                        cell, tiles, decoded, TV_AI_PBR_NORMAL);
                atlas->roughness_array = prepare_pbr_array(renderer, terrain, entries,
                                                           cell, tiles, decoded, TV_AI_PBR_ROUGHNESS);
                atlas->height_array = prepare_pbr_array(renderer, terrain, entries,
                                                        cell, tiles, decoded, TV_AI_PBR_HEIGHT);
                for (size_t i = 0; i < terrain->texture_count; ++i)
                    if (decoded[i]) SDL_DestroySurface(decoded[i]);
                free(decoded);
            }
        }
        if (atlas->normal_array && atlas->roughness_array && atlas->height_array
            && tv_pool_register_array(renderer, entries, terrain->texture_count, atlas, release_array))
            ++atlas->extra_references;
        free_bc7_tiles(tiles, terrain->texture_count);
        return atlas;
    }

    plan_splits(columns, fog_rows, budget, cell,
                &cells_per_split_x, &split_count_x, &cells_per_split_y, &split_count_y);
    atlas->splits = (SDL_Texture **)calloc((size_t)split_count_x * split_count_y,
                                            sizeof(*atlas->splits));
    if (!atlas->splits) {
        fprintf(stderr, "Cannot allocate the atlas split list\n");
        free(atlas);
        free_bc7_tiles(tiles, terrain->texture_count);
        return NULL;
    }
    atlas->split_count_x = split_count_x;
    atlas->split_count_y = split_count_y;
    atlas->cells_per_split_x = cells_per_split_x;
    atlas->cells_per_split_y = cells_per_split_y;

    for (split_y = 0; split_y < split_count_y; ++split_y) {
        for (split_x = 0; split_x < split_count_x; ++split_x) {
            int split_columns = columns - split_x * cells_per_split_x;
            int split_rows = fog_rows - split_y * cells_per_split_y;
            const int split = split_y * split_count_x + split_x;
            const int first_column = split_x * cells_per_split_x;
            SDL_Texture *texture = NULL;
            if (split_columns > cells_per_split_x) split_columns = cells_per_split_x;
            if (split_rows > cells_per_split_y) split_rows = cells_per_split_y;
            const int width = split_columns * cell, height = split_rows * cell;

            if (use_bc7) {
                const size_t max_regions = (size_t)split_columns * (size_t)split_rows;
                TvGpuBc7Region *regions = (TvGpuBc7Region *)malloc(max_regions * sizeof(*regions));
                size_t region_count = 0;
                if (!regions) {
                    fprintf(stderr, "Cannot allocate BC7 atlas region list\n");
                    free_bc7_tiles(tiles, terrain->texture_count);
                    tv_terrain_atlas_free(atlas);
                    return NULL;
                }
                for (int local_row = 0; local_row < split_rows; ++local_row) {
                    const int texture_row = split_y * cells_per_split_y + local_row;
                    for (int local_column = 0; local_column < split_columns; ++local_column) {
                        const size_t i = (size_t)texture_row * (size_t)columns
                                         + (size_t)(first_column + local_column);
                        if (i >= terrain->texture_count) continue;
                        regions[region_count++] = (TvGpuBc7Region){
                            .x = local_column * cell,
                            .y = local_row * cell,
                            .width = tiles[i].width,
                            .height = tiles[i].height,
                            .blocks = tiles[i].blocks,
                            .size = tiles[i].size
                        };
                    }
                }
                texture = tv_gpu_texture_from_bc7_atlas(renderer, width, height,
                                                        regions, region_count);
                free(regions);
            } else {
                /* Fallback for non-BC7 GPUs or the legacy software renderer:
                   decode the single BC7 tiles into the split surface. */
                SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
                int ok = 1;
                if (!surface) {
                    fprintf(stderr, "Cannot allocate terrain atlas split: %s\n", SDL_GetError());
                    free_bc7_tiles(tiles, terrain->texture_count);
                    tv_terrain_atlas_free(atlas);
                    return NULL;
                }
                memset(surface->pixels, 0, (size_t)height * (size_t)surface->pitch);
                for (int local_row = 0; local_row < split_rows && ok; ++local_row) {
                    const int fog_row = split_y * cells_per_split_y + local_row;
                    const int texture_row = fog_row / fog_levels;
                    const int level = fog_row % fog_levels;
                    for (int local_column = 0; local_column < split_columns && ok; ++local_column) {
                        const size_t i = (size_t)texture_row * (size_t)columns
                                         + (size_t)(first_column + local_column);
                        if (i >= terrain->texture_count) continue;
                        if (level == 0) {
                            SDL_Surface *decoded = tv_bc7_decode_surface(&tiles[i]);
                            if (!decoded) {
                                ok = 0;
                            } else {
                                SDL_Rect dst = {local_column * cell, local_row * cell, cell, cell};
                                if (!SDL_BlitSurface(decoded, NULL, surface, &dst)) ok = 0;
                                SDL_DestroySurface(decoded);
                            }
                        } else {
                            blit_cell(surface, local_column, local_row, level,
                                      terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE,
                                      terrain, fog_enabled, cell);
                        }
                    }
                }
                if (ok) texture = tv_gpu_texture_from_surface_flat(renderer, surface);
                SDL_DestroySurface(surface);
            }

            if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) {
                fprintf(stderr, "Cannot create terrain atlas split: %s\n", SDL_GetError());
                if (texture) SDL_DestroyTexture(texture);
                free_bc7_tiles(tiles, terrain->texture_count);
                tv_terrain_atlas_free(atlas);
                return NULL;
            }
            atlas->splits[split] = texture;
        }
    }

    free_bc7_tiles(tiles, terrain->texture_count);
    return atlas;
}

static SDL_Surface *build_wrapped_sky_surface(const SDL_Surface *src, int pad)
{
    int w = src->w, h = src->h;
    int pw = w + 2 * pad, ph = h + 2 * pad;
    SDL_Surface *out = SDL_CreateSurface(pw, ph, SDL_PIXELFORMAT_RGBA32);
    if (!out) return NULL;
    for (int y = 0; y < ph; ++y) {
        int sy = wrap_index(y - pad, h);
        const unsigned char *srow = (const unsigned char *)src->pixels + (size_t)sy * src->pitch;
        unsigned char *drow = (unsigned char *)out->pixels + (size_t)y * out->pitch;
        for (int x = 0; x < pw; ++x) {
            int sx = wrap_index(x - pad, w);
            memcpy(drow + (size_t)x * 4u, srow + (size_t)sx * 4u, 4);
        }
    }
    return out;
}

static SDL_Surface *crop_surface(const SDL_Surface *src, int ox, int oy, int w, int h)
{
    SDL_Surface *out = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!out) return NULL;
    for (int y = 0; y < h; ++y) {
        const unsigned char *srow = (const unsigned char *)src->pixels
            + (size_t)(oy + y) * src->pitch + (size_t)ox * 4u;
        unsigned char *drow = (unsigned char *)out->pixels + (size_t)y * out->pitch;
        memcpy(drow, srow, (size_t)w * 4u);
    }
    return out;
}

static SDL_Surface *upscale_sky_4x_wrapped(const SDL_Surface *src)
{
    const int pad = 16;
    SDL_Surface *padded = build_wrapped_sky_surface(src, pad);
    SDL_Surface *up = NULL, *cropped = NULL;
    if (!padded) return NULL;
    up = tv_ai_scale_level_4x(padded);
    SDL_DestroySurface(padded);
    if (!up) return NULL;
    if (up->w == (src->w + 2 * pad) * 4 && up->h == (src->h + 2 * pad) * 4)
        cropped = crop_surface(up, pad * 4, pad * 4, src->w * 4, src->h * 4);
    SDL_DestroySurface(up);
    return cropped;
}

int tv_sky_load_mode(const char *path, const char *level_name, SDL_Renderer *renderer,
                     TvTerrain *terrain, int ai_textures, SDL_Texture **sky)
{
    TvPod pod = {0};
    TextFile level = {0};
    char name[33], line[128], sky_name[33] = {0}, palette_name[33] = {0};
    unsigned char pixels[4096], palette[768];
    const TvPodEntry *entry;
    SDL_Surface *surf = NULL;
    TvPoolEntry *pool = NULL;
    TvBc7Image cached = {0};
    int i, ok = 0;
    int mode = (ai_textures >= 2) ? 2 : (ai_textures == 1 ? 1 : 0);
    if (!tv_pod_read(path, &pod)) { fprintf(stderr, "Cannot open sky archive: %s\n", path); goto done; }
    if (!tv_resource_name(name, "LEVELS\\", level_name)
        || !tv_read_text(path, &pod, name, &level)) goto done;
    for (i = 0; i <= 11; ++i) {
        if (!tv_next_line(&level, line, sizeof(line))) {
            fprintf(stderr, "Invalid level sky descriptor\n");
            goto done;
        }
        if (i == 10 && !tv_resource_name(sky_name, "ART\\", line)) goto done;
        if (i == 11 && !tv_resource_name(palette_name, "ART\\", line)) goto done;
    }
    strcpy(name, sky_name);
    entry = tv_pod_find(&pod, name);
    if (!strcmp(sky_name, "ART\\STARS.VOX") && entry && !entry->size) {
        memset(pixels, 0, sizeof(pixels));
        memset(palette, 0, sizeof(palette));
        terrain->star_sky = 1;
        tv_terrain_apply_sky_palette(terrain, palette);
        tv_terrain_skylight(terrain, pixels, palette);
        if (!renderer) { ok = 1; goto done; }
        *sky = tv_texture_indexed(renderer, pixels, 64, 64, palette, 0, 1);
        ok = *sky != NULL;
        goto done;
    }
    if (!entry || entry->size != sizeof(pixels)
        || !tv_pod_read_entry(path, entry, pixels, sizeof(pixels))) {
        fprintf(stderr, "Cannot load sky texture: %s\n", name); goto done;
    }
    entry = tv_pod_find(&pod, palette_name);
    if (!entry || entry->size != sizeof(palette)
        || !tv_pod_read_entry(path, entry, palette, sizeof(palette))) {
        fprintf(stderr, "Cannot load sky palette: %s\n", palette_name); goto done;
    }
    terrain->star_sky = 0;
    tv_terrain_apply_sky_palette(terrain, palette);
    unsigned char source_palette[768];
    memcpy(source_palette, palette, sizeof palette);
    memcpy(palette + 240 * 3, palette + 192 * 3, 16 * 3);
    tv_terrain_skylight(terrain, pixels, palette);
lookup_sky:
    pool = tv_pool_open(sky_name, mode, TV_SKY, pixels, sizeof pixels, source_palette,
                        mode == 2 ? 512 : mode ? 256 : 64);
    if (!renderer && !tv_pool_first_visit(pool)) { ok = 1; goto done; }
    if (renderer && (*sky = tv_pool_texture(pool, renderer))) { ok = 1; goto done; }
prepare_sky:
    {
        if (!tv_pool_get(pool, 0, &cached)) {
            int use_proc_sky = (mode > 0 && tv_proc_synth_enabled());
            if (mode && !use_proc_sky && !tv_ai_scale_level_4x_available()) {
                tv_pool_close(pool);
                mode = 0;
                goto lookup_sky;
            }
            if (use_proc_sky) {
                unsigned char rgba64[64 * 64 * 4];
                for (int p = 0; p < 64 * 64; ++p) {
                    unsigned idx = pixels[p];
                    rgba64[p * 4 + 0] = palette[idx * 3 + 0];
                    rgba64[p * 4 + 1] = palette[idx * 3 + 1];
                    rgba64[p * 4 + 2] = palette[idx * 3 + 2];
                    rgba64[p * 4 + 3] = 255;
                }
                surf = tv_proc_synth_sky_64(rgba64, mode == 2 ? 512 : 256);
                if (!surf) goto done;
            } else {
                SDL_Surface *base = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
                if (!base) goto done;
                for (int y = 0; y < 64; ++y) {
                    unsigned char *dst = (unsigned char *)base->pixels + (size_t)y * base->pitch;
                    for (int x = 0; x < 64; ++x) {
                        unsigned idx = pixels[y * 64 + x];
                        dst[x * 4 + 0] = palette[idx * 3 + 0];
                        dst[x * 4 + 1] = palette[idx * 3 + 1];
                        dst[x * 4 + 2] = palette[idx * 3 + 2];
                        dst[x * 4 + 3] = 255;
                    }
                }
                if (mode == 0) {
                    surf = base;
                } else {
                    SDL_Surface *up1 = upscale_sky_4x_wrapped(base);
                    SDL_DestroySurface(base);
                    if (!up1) goto done;
                    if (mode == 1) {
                        surf = up1;
                    } else {
                        SDL_Surface *up2 = upscale_sky_4x_wrapped(up1);
                        SDL_DestroySurface(up1);
                        if (!up2) goto done;
                        surf = tv_ai_scale_downsample_half(up2);
                        SDL_DestroySurface(up2);
                        if (!surf) goto done;
                    }
                }
            }
            if (tv_bc7_encode_surface_mips(surf, &cached)) tv_pool_put(pool, 0, &cached);
        }
        if (!renderer) { ok = cached.blocks != NULL; goto done; }
        if (cached.blocks && tv_gpu_scene_get(renderer) && tv_gpu_supports_bc7(renderer))
            *sky = tv_gpu_sdl_texture_from_bc7(renderer, cached.width, cached.height,
                                                cached.mip_levels, cached.blocks, cached.size);
        if (!*sky) {
            if (!surf) surf = tv_bc7_decode_surface(&cached);
            if (surf) *sky = tv_gpu_texture_from_surface_mips(renderer, surf);
        }
        if (!*sky && tv_pool_reject_upload(pool)) {
            SDL_DestroySurface(surf);
            surf = NULL;
            tv_bc7_free(&cached);
            goto prepare_sky;
        }
        tv_pool_register(pool, renderer, *sky);
        if (*sky) SDL_SetTextureScaleMode(*sky, SDL_SCALEMODE_LINEAR);
        ok = *sky != NULL;
    }
done:
    tv_pool_close(pool);
    tv_bc7_free(&cached);
    if (surf) SDL_DestroySurface(surf);
    free(level.data);
    tv_pod_free(&pod);
    return ok;
}

int tv_sky_load(const char *path, const char *level_name, SDL_Renderer *renderer, TvTerrain *terrain, SDL_Texture **sky)
{
    return tv_sky_load_mode(path, level_name, renderer, terrain, 0, sky);
}
