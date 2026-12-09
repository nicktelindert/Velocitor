#include "texture.h"
#include "gpu_scene.h"

#include <png.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define TEXTURE_SETTING "textures.cfg"
#define TEXTURE_SETTING_LEGACY "textures-ai.cfg"

typedef struct TexturePair {
    SDL_Texture *original, *enhanced;
    struct TexturePair *next;
    /* The indexed source pixels let a factor change re-enhance in place. */
    unsigned char *source;
    unsigned char palette[768];
    int width, height, masked;
} TexturePair;

static struct {
    char *directory;
    int ready, blocked, scale;
    TexturePair *pairs;
} state;

/* The xBRZ+RCAS upscaler (GPL-3.0, see xbrz/License.txt). */
unsigned char *tv_texture_xbrz_enhance(const unsigned char *source, int width, int height, int factor,
                                       const unsigned char palette[768], int masked);

static double source_component(const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int x, int y, int c)
{
    double sx = (x + .5) / 4 - .5, sy = (y + .5) / 4 - .5;
    int x0 = (int)floor(sx), y0 = (int)floor(sy);
    double fx = sx - x0, fy = sy - y0, value = 0;
    for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx) {
        int xx = x0 + dx, yy = y0 + dy;
        if (xx < 0) xx = 0;
        if (yy < 0) yy = 0;
        if (xx >= width) xx = width - 1;
        if (yy >= height) yy = height - 1;
        value += palette[source[yy * width + xx] * 3 + c] * (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy);
    }
    return value;
}

static int boundary_weight(int x, int y, int width, int height)
{
    int edge = x < y ? x : y;
    if (width - 1 - x < edge) edge = width - 1 - x;
    if (height - 1 - y < edge) edge = height - 1 - y;
    return edge < 8 ? (8 - edge) * 100 / 8 : 0;
}

static char *join_path(const char *directory, const char *name)
{
    size_t size = strlen(directory) + strlen(name) + 2;
    char *path = malloc(size);
    if (path) snprintf(path, size, "%s/%s", directory, name);
    else fprintf(stderr, "Cannot allocate texture setting path\n");
    return path;
}

static int write_atomic(const char *path, const void *data, size_t size)
{
    char *temporary = malloc(strlen(path) + sizeof(".XXXXXX"));
    FILE *file;
    int fd, ok;
    if (!temporary) { fprintf(stderr, "Cannot allocate texture setting filename\n"); return 0; }
    sprintf(temporary, "%s.XXXXXX", path);
    fd = mkstemp(temporary);
    file = fd >= 0 ? fdopen(fd, "wb") : NULL;
    if (!file) {
        fprintf(stderr, "Cannot create texture setting %s: %s\n", path, strerror(errno));
        if (fd >= 0) { close(fd); unlink(temporary); }
        free(temporary); return 0;
    }
    ok = fwrite(data, 1, size, file) == size;
    if (fclose(file)) ok = 0;
    if (ok && rename(temporary, path)) ok = 0;
    if (!ok) {
        fprintf(stderr, "Cannot save texture setting %s: %s\n", path, strerror(errno));
        unlink(temporary);
    }
    free(temporary);
    return ok;
}

static int save_setting(const char *name, const char *value)
{
    char *path = join_path(state.directory, name);
    int ok = path && write_atomic(path, value, strlen(value));
    free(path);
    return ok;
}

/* Remove one file or directory tree; missing paths count as removed. */
static int remove_tree(const char *path)
{
    DIR *dir = opendir(path);
    struct dirent *entry;
    int ok = 1;
    if (!dir) return !unlink(path) || errno == ENOENT;
    while ((entry = readdir(dir))) {
        char *child;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        child = join_path(path, entry->d_name);
        if (child) {
            ok = remove_tree(child) && ok;
            free(child);
        } else ok = 0;
    }
    closedir(dir);
    if (rmdir(path) && errno != ENOENT) ok = 0;
    return ok;
}

/* The ClearReality AI pipeline is gone; delete its leftovers (the cache
   binaries, the runtime directory, the consent file, the inference log and
   the work directories) whenever they are found in the texture directory. */
static void remove_ai_leftovers(void)
{
    static const char *const exact[] = {"ai-clearreality", "ai-consent.cfg", "ai-inference.log"};
    DIR *dir = opendir(state.directory);
    struct dirent *entry;
    if (!dir) return;
    while ((entry = readdir(dir))) {
        const char *name = entry->d_name;
        char *path;
        int unwanted = !strncmp(name, "ai-clearreality-v2-", 19)
                    || !strncmp(name, "ai-work-", 8);
        for (size_t i = 0; i < sizeof(exact) / sizeof(*exact); ++i)
            unwanted |= !strcmp(name, exact[i]);
        if (!unwanted) continue;
        path = join_path(state.directory, name);
        if (!path) continue;
        if (remove_tree(path)) fprintf(stderr, "Deleted AI texture leftover %s\n", name);
        else fprintf(stderr, "Cannot delete AI texture leftover %s: %s\n", name, strerror(errno));
        free(path);
    }
    closedir(dir);
}

/* The render mode replaces the old texture factor as the stored setting:
   0 = off (the native resolution path), 2 = quality (half resolution
   render), 4 = performance (quarter). The legacy factor values map onto
   it. */
int tv_render_mode_load(void)
{
    char option[32], *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    FILE *file;
    int mode = 2;
    if (!path) return mode;
    file = fopen(path, "rb");
    if (file) {
        int ok = fgets(option, sizeof(option), file) && fgetc(file) == EOF && !ferror(file);
        fclose(file);
        if (ok) {
            if (!strcmp(option, "off\n") || !strcmp(option, "original\n") || !strcmp(option, "x1\n"))
                mode = 0;
            else if (!strcmp(option, "performance\n") || !strcmp(option, "x4\n")
                     || !strcmp(option, "x6\n") || !strcmp(option, "ai-clearreality\n")
                     || !strcmp(option, "ai-x4plus\n"))
                mode = 4;
            else if (strcmp(option, "quality\n") && strcmp(option, "x2\n"))
                fprintf(stderr, "Invalid render mode in %s\n", path);
        }
    }
    free(path);
    return mode;
}

int tv_render_mode_save(int mode)
{
    /* Without an initialised texture directory there is nothing to persist;
       the session keeps the mode. */
    if (!state.directory) return 1;
    return save_setting(TEXTURE_SETTING,
                        mode == 0 ? "off\n" : mode == 4 ? "performance\n" : "quality\n");
}

/* The texture setting moved from the AI-era textures-ai.cfg to
   textures.cfg: a stored factor survives the rename, and a stale legacy
   file next to the current one is just deleted. */
static void migrate_setting(void)
{
    char *current = join_path(state.directory, TEXTURE_SETTING);
    char *legacy = join_path(state.directory, TEXTURE_SETTING_LEGACY);
    if (!current || !legacy) { free(current); free(legacy); return; }
    if (!access(legacy, F_OK)) {
        if (access(current, F_OK)) {
            if (!rename(legacy, current))
                fprintf(stderr, "Texture setting moved from %s to %s\n",
                        TEXTURE_SETTING_LEGACY, TEXTURE_SETTING);
            else
                fprintf(stderr, "Cannot move %s to %s: %s\n",
                        TEXTURE_SETTING_LEGACY, TEXTURE_SETTING, strerror(errno));
        } else if (unlink(legacy))
            fprintf(stderr, "Cannot delete %s: %s\n", TEXTURE_SETTING_LEGACY, strerror(errno));
    }
    free(current); free(legacy);
}

/* The setting is the default upscale factor: x1, x2, x4 or x6. The legacy
   values keep working: "original" is 1x, the old AI preferences are 4x. */
static int read_setting(const char *name, int *factor)
{
    char option[32], *path = join_path(state.directory, name);
    FILE *file;
    int value = 4, ok = 1;
    if (!path) return 0;
    file = fopen(path, "rb");
    if (file) {
        ok = fgets(option, sizeof(option), file) && fgetc(file) == EOF && !ferror(file);
        if (ok) {
            if (!strcmp(option, "original\n")) value = 1;
            else if (!strcmp(option, "ai-clearreality\n") || !strcmp(option, "ai-x4plus\n")) value = 4;
            else if (sscanf(option, "x%d", &value) != 1 || value != 1 && value != 2
                     && value != 4 && value != 6) {
                fprintf(stderr, "Invalid texture setting %s\n", path); ok = 0;
            }
        } else fprintf(stderr, "Invalid texture setting %s\n", path);
        fclose(file);
    } else if (errno != ENOENT) {
        fprintf(stderr, "Cannot read texture setting %s: %s\n", path, strerror(errno)); ok = 0;
    }
    if (ok) *factor = value;
    free(path);
    return ok;
}

int tv_texture_init(const char *directory)
{
    if (state.directory || !directory || !*directory) {
        fprintf(stderr, "Invalid texture initialization\n"); return 0;
    }
    if (mkdir(directory, 0700) && errno != EEXIST) {
        fprintf(stderr, "Cannot create texture directory %s: %s\n", directory, strerror(errno)); return 0;
    }
    state.directory = SDL_strdup(directory);
    state.scale = 1;
    if (!state.directory) {
        fprintf(stderr, "Cannot initialize texture configuration\n");
        tv_texture_shutdown(); return 0;
    }
    migrate_setting();
    state.ready = 1;
    remove_ai_leftovers();
    return 1;
}

int tv_texture_enabled(void) { return state.ready && state.scale > 1 && !state.blocked; }
/* The xBRZ upscaler always runs, so the enhanced path is available whenever
   the upscale factor exceeds 1. */
int tv_texture_available(void) { return state.ready && state.scale > 1; }

/* Re-render one pair's enhanced side at the new factor from its stored
   indexed source. Returns 0 on failure (the pair keeps its old enhanced
   side). */
static int pair_reenhance(TexturePair *pair, int factor)
{
    SDL_Renderer *renderer = SDL_GetRendererFromTexture(pair->original);
    SDL_Texture *enhanced = NULL;
    if (!renderer || !pair->source) return 0;
    {
        unsigned char *pixels = tv_texture_xbrz_enhance(pair->source, pair->width,
                                                        pair->height, factor, pair->palette,
                                                        pair->masked);
        if (pixels) {
            SDL_Surface *surface = SDL_CreateSurfaceFrom(pair->width * factor,
                pair->height * factor, SDL_PIXELFORMAT_RGBA32, pixels,
                pair->width * factor * 4);
            if (surface) {
                enhanced = tv_gpu_texture_from_surface(renderer, surface);
                SDL_DestroySurface(surface);
            }
            free(pixels);
        }
    }
    if (!enhanced) return 0;
    if (!SDL_SetTextureScaleMode(enhanced, SDL_SCALEMODE_NEAREST)
        || (pair->masked && !SDL_SetTextureBlendMode(enhanced, SDL_BLENDMODE_BLEND))) {
        SDL_DestroyTexture(enhanced);
        return 0;
    }
    SDL_DestroyTexture(pair->enhanced);
    pair->enhanced = enhanced;
    return 1;
}

/* Optional profiling timestamps (TV_PROFILE=1): the level load, the factor
   switch and the shutdown dominate the perceived waits. */
int tv_texture_profile(void)
{
    static int enabled = -1;
    if (enabled < 0) enabled = getenv("TV_PROFILE") != NULL;
    return enabled;
}

double tv_texture_profile_ms(void)
{
    return (double)SDL_GetPerformanceCounter() * 1000.0 / SDL_GetPerformanceFrequency();
}

/* The xBRZ upscale factor: 1 (original), 2, 4 or 6 (0 queries). Returns the
   previous factor. Factor changes re-enhance the pairs in place; factor 1
   keeps every pair and tv_texture_enabled hides them. */
int tv_texture_scale(int factor)
{
    int previous = state.scale;
    if (factor >= 1 && factor <= 6 && factor != previous) {
        state.scale = factor;
        if (factor > 1) {
            double started = tv_texture_profile_ms();
            int reenhanced = 0;
            TexturePair **link = &state.pairs;
            while (*link) {
                TexturePair *pair = *link;
                if (!pair->source) { link = &pair->next; continue; }
                if (!pair_reenhance(pair, factor)) {
                    /* Drop the pair; the original shows until the next load. */
                    *link = pair->next;
                    SDL_DestroyTexture(pair->enhanced);
                    free(pair->source);
                    free(pair);
                    continue;
                }
                ++reenhanced;
                link = &pair->next;
            }
            if (tv_texture_profile())
                fprintf(stderr, "[profile] factor %d: %d pairs re-enhanced in %.0f ms\n",
                        factor, reenhanced, tv_texture_profile_ms() - started);
        }
    }
    return previous;
}

/* Swap one pair's enhanced side (taking ownership of the new texture, which
   may be NULL to drop the pair); the original texture is never touched. */
void tv_texture_replace_enhanced(SDL_Texture *original, SDL_Texture *enhanced)
{
    TexturePair **link = &state.pairs;
    while (*link && (*link)->original != original) link = &(*link)->next;
    if (*link) {
        TexturePair *pair = *link;
        SDL_DestroyTexture(pair->enhanced);
        if (enhanced) {
            pair->enhanced = enhanced;
            return;
        }
        *link = pair->next;
        free(pair->source);
        free(pair);
        return;
    }
    if (enhanced) {
        TexturePair *pair = malloc(sizeof(*pair));
        if (!pair) { SDL_DestroyTexture(enhanced); return; }
        *pair = (TexturePair){original, enhanced, state.pairs, NULL, {0}, 0, 0, 0};
        state.pairs = pair;
    }
}

int tv_texture_disable_enhanced(const char *reason)
{
    fprintf(stderr, "Enhanced textures unavailable: %s\n", reason);
    if (state.blocked) return 1;
    state.blocked = 1;
    while (state.pairs) {
        TexturePair *next = state.pairs->next;
        SDL_DestroyTexture(state.pairs->enhanced);
        free(state.pairs);
        state.pairs = next;
    }
    SDL_PumpEvents();
    if (SDL_HasEvent(SDL_EVENT_QUIT)) return 0;
    return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Enhanced textures unavailable",
        "Could not load enhanced textures. Original textures will be used.\n"
        "Check the application log for details. The next launch will retry.", NULL);
}

int tv_texture_select(int enhanced)
{
    char value[16];
    if (!state.directory) {
        fprintf(stderr, "Textures are unavailable; initialize the texture system first\n"); return 0;
    }
    int factor = enhanced ? (state.scale > 1 ? state.scale : 4) : 1;
    snprintf(value, sizeof(value), "x%d\n", factor);
    if (!save_setting(TEXTURE_SETTING, value)) return 0;
    /* The pairs stay; tv_texture_resolve flips through tv_texture_enabled. */
    state.scale = factor;
    return 1;
}

/* The default upscale factor from the options menu: save it and apply it. */
int tv_texture_default(int factor)
{
    char value[16];
    if (!state.directory || (factor != 1 && factor != 2 && factor != 4 && factor != 6)) return 0;
    snprintf(value, sizeof(value), "x%d\n", factor);
    if (!save_setting(TEXTURE_SETTING, value)) return 0;
    tv_texture_scale(factor);
    return 1;
}

int tv_texture_start(void)
{
    /* The xBRZ path needs no runtime, consent dialog or device preparation. */
    return state.directory != NULL;
}

unsigned char *tv_texture_enhance(const unsigned char *source, int width, int height,
                                  const unsigned char palette[768], int masked)
{
    if (source && palette && width >= 1 && height >= 1 && width <= 640 && height <= 640
        && (masked == 0 || masked == 1) && state.scale > 1)
        return tv_texture_xbrz_enhance(source, width, height, state.scale, palette, masked);
    fprintf(stderr, "Invalid enhanced texture request (%dx%d)\n", width, height);
    return NULL;
}

void tv_texture_fog(const unsigned char *rgba, unsigned char *output, size_t count,
                     const unsigned char palette[768], const unsigned char remap[256])
{
    int identity = 1;
    for (int i = 0; i < 256; ++i) if (remap[i] != i) { identity = 0; break; }
    if (identity) {
        if (output != rgba) memcpy(output, rgba, count * 4);
        return;
    }
    /* Transfer the palette fog transform to RGB detail using a small color LUT. */
    static unsigned char lookup[32 * 32 * 32], saved_palette[768];
    static int initialized;
    if (!initialized || memcmp(saved_palette, palette, 768)) {
        for (unsigned cell = 0; cell < sizeof(lookup); ++cell) {
            unsigned best = UINT32_MAX, index = 0;
            for (unsigned j = 0; j < 256; ++j) {
                int r = (int)(cell / 1024) * 8 + 4 - palette[j * 3];
                int g = (int)(cell / 32 % 32) * 8 + 4 - palette[j * 3 + 1];
                int b = (int)(cell % 32) * 8 + 4 - palette[j * 3 + 2];
                unsigned distance = (unsigned)(r * r + g * g + b * b);
                if (distance < best) { best = distance; index = j; }
            }
            lookup[cell] = (unsigned char)index;
        }
        memcpy(saved_palette, palette, 768); initialized = 1;
    }
    double gain[3];
    for (int c = 0; c < 3; ++c) {
        double mean = 0, mapped_mean = 0, variance = 0, mapped_variance = 0;
        for (int j = 0; j < 256; ++j) {
            mean += palette[j * 3 + c] / 256.0;
            mapped_mean += palette[remap[j] * 3 + c] / 256.0;
        }
        for (int j = 0; j < 256; ++j) {
            double a = palette[j * 3 + c] - mean, b = palette[remap[j] * 3 + c] - mapped_mean;
            variance += a * a; mapped_variance += b * b;
        }
        gain[c] = variance > 0 ? fmin(1, sqrt(mapped_variance / variance)) : 0;
    }
    for (size_t i = 0; i < count; ++i) {
        const unsigned char *pixel = rgba + i * 4;
        size_t cell = (size_t)(pixel[0] >> 3) * 1024 + (pixel[1] >> 3) * 32 + (pixel[2] >> 3);
        unsigned index = lookup[cell], mapped = remap[index];
        for (int c = 0; c < 3; ++c) {
            int value = (int)lround((pixel[c] - palette[index * 3 + c]) * gain[c]) + palette[mapped * 3 + c];
            output[i * 4 + c] = (unsigned char)(value < 0 ? 0 : value > 255 ? 255 : value);
        }
        output[i * 4 + 3] = pixel[3];
    }
}

static uint32_t grass_random(uint32_t *seed)
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return *seed;
}

/* The procedural grass-blade field: the seed is fixed, so the field is
   deterministic and generated once, shared by every vegetation tile and
   every atlas rebuild. */
static float *grass_cache;

static float *grass_detail(void)
{
    enum { SIDE = 256 };
    uint32_t seed = UINT32_C(0x47524153);
    float *detail;
    if (grass_cache) return grass_cache;
    detail = calloc(SIDE * SIDE, sizeof(*detail));
    if (!detail) {
        fprintf(stderr, "Cannot allocate procedural grass detail\n"); return NULL;
    }
    for (int i = 0; i < SIDE * SIDE; ++i)
        detail[i] = ((int)(grass_random(&seed) % 1024) - 512) / 4096.0f;
    /* A toroidal field of short, differently oriented blades has no preferred tile edge. */
    for (int blade = 0; blade < 12000; ++blade) {
        double x = grass_random(&seed) % SIDE, y = grass_random(&seed) % SIDE;
        double angle = (grass_random(&seed) % 65536) * (6.283185307179586 / 65536.0);
        int length = 2 + (int)(grass_random(&seed) % 5);
        float shade = ((int)(grass_random(&seed) % 1024) - 400) / 1800.0f;
        for (int step = 0; step < length; ++step) {
            int xx = ((int)lround(x + cos(angle) * step) % SIDE + SIDE) % SIDE;
            int yy = ((int)lround(y + sin(angle) * step) % SIDE + SIDE) % SIDE;
            detail[yy * SIDE + xx] += shade * (1.0f - (float)step / (length + 1));
        }
    }
    return detail;
}

typedef enum {
    TERRAIN_TECH, TERRAIN_GRASS_SNOW, TERRAIN_GRASS_ROCK, TERRAIN_LAVA,
    TERRAIN_SAND, TERRAIN_WETLAND, TERRAIN_VEGETATED_TECH, TERRAIN_ROCK_TECH,
    TERRAIN_SAND_TECH, TERRAIN_ARTWORK
} TerrainStyle;

static int texture_series(const char *name, const char *prefix)
{
    size_t length = strlen(prefix);
    if (strncasecmp(name, prefix, length)) return 0;
    name += length;
    if (*name < '0' || *name > '9') return 0;
    while (*name >= '0' && *name <= '9') ++name;
    return !strcasecmp(name, ".RAW");
}

static TerrainStyle terrain_style(const char *name)
{
    if (!strncasecmp(name, "ART\\", 4)) name += 4;
    if (texture_series(name, "MARK")) return TERRAIN_GRASS_SNOW;
    if (texture_series(name, "CANYON")) return TERRAIN_GRASS_ROCK;
    if (texture_series(name, "LAVA")) return TERRAIN_LAVA;
    if (!strcasecmp(name, "GOODSAND.RAW")) return TERRAIN_SAND;
    if (texture_series(name, "TEXT")) return TERRAIN_WETLAND;
    if (texture_series(name, "TRI")) return TERRAIN_ARTWORK;
    if (!strncasecmp(name, "ICEBASE", 7) || !strncasecmp(name, "CANBASE", 7)
        || !strncasecmp(name, "MINETEX", 7) || !strncasecmp(name, "MBASE", 5)
        || !strncasecmp(name, "MINWRA", 6) || !strncasecmp(name, "GBUB", 4)
        || !strncasecmp(name, "BUG", 3) || !strncasecmp(name, "NINEBUG", 7)
        || !strncasecmp(name, "BOSBASE", 7) || !strcasecmp(name, "CNOMTNL.RAW")
        || !strcasecmp(name, "CANHOLE.RAW") || !strcasecmp(name, "ICEHOLE.RAW"))
        return TERRAIN_VEGETATED_TECH;
    if (!strncasecmp(name, "ASTRO", 5) || !strncasecmp(name, "ASTRAN", 6)
        || !strncasecmp(name, "ATBASE", 6)) return TERRAIN_ROCK_TECH;
    if (!strncasecmp(name, "DESERT", 6) || !strncasecmp(name, "FORT-", 5)
        || !strncasecmp(name, "SKELETN", 7) || !strncasecmp(name, "SPINE", 5)
        || !strncasecmp(name, "GRAVE", 5)) return TERRAIN_SAND_TECH;
    return TERRAIN_TECH;
}

static double terrain_lattice(int x, int y, int cells)
{
    uint32_t seed = UINT32_C(0x54455252) ^ (uint32_t)(x & (cells - 1)) * UINT32_C(0x9e3779b9)
        ^ (uint32_t)(y & (cells - 1)) * UINT32_C(0x85ebca6b) ^ (uint32_t)cells * UINT32_C(0xc2b2ae35);
    seed = (seed ^ (seed >> 16)) * UINT32_C(0x7feb352d);
    seed = (seed ^ (seed >> 15)) * UINT32_C(0x846ca68b);
    return ((seed ^ (seed >> 16)) & 65535) / 32767.5 - 1;
}

/* Power-of-two lattice periods divide the 256px tile in both directions. */
static double terrain_noise(int x, int y, int cells)
{
    double sx = x * cells / 256.0, sy = y * cells / 256.0;
    int ix = (int)sx, iy = (int)sy;
    double fx = sx - ix, fy = sy - iy;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    double a = terrain_lattice(ix, iy, cells) * (1 - fx) + terrain_lattice(ix + 1, iy, cells) * fx;
    double b = terrain_lattice(ix, iy + 1, cells) * (1 - fx) + terrain_lattice(ix + 1, iy + 1, cells) * fx;
    return a * (1 - fy) + b * fy;
}

static double unit_weight(double value) { return fmax(0, fmin(1, value)); }

static unsigned char *terrain_procedural(const TvTerrain *terrain, size_t index)
{
    if (!terrain || !terrain->textures || index >= terrain->texture_count || index >= TV_MAX_TEXTURES) {
        fprintf(stderr, "Invalid procedural terrain texture index\n"); return NULL;
    }
    TerrainStyle style = terrain_style(terrain->texture_names[index]);
    int flat_grass = !strcasecmp(terrain->texture_names[index], "ART\\MARK0.RAW");
    int vegetation = style == TERRAIN_GRASS_SNOW || style == TERRAIN_GRASS_ROCK
        || style == TERRAIN_WETLAND || style == TERRAIN_VEGETATED_TECH;
    float *blades = vegetation ? grass_detail() : NULL;
    unsigned char *rgba = malloc(256 * 256 * 4);
    if (!rgba || (vegetation && !blades)) {
        fprintf(stderr, "Cannot allocate procedural terrain texture\n"); free(blades); free(rgba); return NULL;
    }
    const unsigned char *indices = terrain->textures + index * 4096;
    const unsigned char *native = terrain->texture_sources[index];
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        double base[3], original[3];
        double edge = boundary_weight(x, y, 256, 256) / 100.0;
        for (int c = 0; c < 3; ++c) {
            original[c] = source_component(indices, 64, 64, terrain->palette, x, y, c);
            base[c] = native ? terrain->palette[native[y * 256 + x] * 3 + c] : original[c];
        }
        double r = base[0], g = base[1], b = base[2];
        double fine = terrain_noise(x, y, 128), grain = terrain_noise(x, y, 64);
        double medium = terrain_noise(x, y, 32), coarse = terrain_noise(x, y, 16);
        double rock = .22 * grain + .16 * medium + .10 * coarse
            - .10 * fmax(0, 1 - fabs(medium + .35 * coarse) * 16);
        double sand = .09 * grain + .07 * sin(y * (6.283185307179586 / 16) + coarse * 3);
        double detail = .018 * fine;
        if (style == TERRAIN_GRASS_SNOW || style == TERRAIN_GRASS_ROCK || style == TERRAIN_WETLAND)
            detail = rock;
        else if (style == TERRAIN_SAND) detail = sand;
        else if (style == TERRAIN_LAVA) {
            double molten = unit_weight((r - fmax(g * 1.3, b * 2)) / 48);
            detail = rock * (1 - molten) + (.10 * medium + .06 * fine) * molten;
        } else if (style == TERRAIN_ROCK_TECH || style == TERRAIN_SAND_TECH
                   || style == TERRAIN_VEGETATED_TECH) {
            double earth = unit_weight(fmin(r - b * 1.2, g - b * 1.15) / 28);
            detail += ((style == TERRAIN_SAND_TECH ? sand : rock) - detail) * earth;
        }
        if (vegetation) {
            double grass = flat_grass ? 1 : unit_weight((g - fmax(r, b) * 1.06) / 24);
            double blade = fmax(-.45, fmin(.55, blades[y * 256 + x]));
            detail += (blade - detail) * grass;
        }
        if (style == TERRAIN_GRASS_SNOW && !flat_grass) {
            double snow = unit_weight((fmin(r, fmin(g, b)) - 130) / 65);
            detail += (.10 * coarse + .08 * fine - detail) * snow;
        } else if (style == TERRAIN_WETLAND) {
            double water = unit_weight(fmin(g - r * 1.4, b - r * 1.35) / 32);
            detail += (.035 * coarse + .025 * sin(x * (6.283185307179586 / 32) + coarse) - detail) * water;
        } else if (style == TERRAIN_ARTWORK) detail = 0;
        if (native) detail *= .6;
        for (int c = 0; c < 3; ++c) {
            double value = base[c] * (1 + detail) * (1 - edge) + original[c] * edge;
            rgba[(y * 256 + x) * 4 + c] = (unsigned char)lround(fmax(0, fmin(255, value)));
        }
        rgba[(y * 256 + x) * 4 + 3] = 255;
    }
    return rgba;
}

int tv_texture_terrain_detail(const TvTerrain *terrain, size_t index, unsigned char *rgba)
{
    if (!rgba) { fprintf(stderr, "Missing terrain detail pixels\n"); return 0; }
    unsigned char *procedural = terrain_procedural(terrain, index);
    if (!procedural) return 0;
    const unsigned char *indices = terrain->textures + index * 4096;
    const unsigned char *native = terrain->texture_sources[index];
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        double edge = boundary_weight(x, y, 256, 256) / 100.0;
        double numerator = 0, denominator = 0, brightness = 0;
        size_t offset = (size_t)(y * 256 + x) * 4;
        for (int c = 0; c < 3; ++c) {
            double original = source_component(indices, 64, 64, terrain->palette, x, y, c);
            double base = native ? terrain->palette[native[y * 256 + x] * 3 + c] : original;
            base = base * (1 - edge) + original * edge;
            numerator += base * procedural[offset + c];
            denominator += base * base;
            brightness += base;
        }
        /* Extract luminance detail only, matching the approved 50% comparison. */
        double detail = brightness < 24 || edge == 1 ? 0
            : fmax(-.45, fmin(.55, numerator / fmax(1, denominator) - 1));
        for (int c = 0; c < 3; ++c)
            rgba[offset + c] = (unsigned char)lround(fmax(0, fmin(255, rgba[offset + c] * (1 + .5 * detail))));
        rgba[offset + 3] = 255;
    }
    free(procedural);
    return 1;
}

unsigned char *tv_texture_terrain(const TvTerrain *terrain, size_t index)
{
    if (!terrain || !terrain->textures || index >= terrain->texture_count || index >= TV_MAX_TEXTURES) {
        fprintf(stderr, "Invalid enhanced terrain texture index\n"); return NULL;
    }
    const unsigned char *indices = terrain->textures + index * 4096;
    const unsigned char *native = terrain->texture_sources[index];
    /* The enhanced terrain atlas is 256px per tile by design (the 4x atlas):
       the tiles keep the 4x factor even when the global factor differs, so
       the atlas geometry and the procedural detail keep working. */
    unsigned char *ai = tv_texture_xbrz_enhance(native ? native : indices, native ? 256 : 64,
                                                native ? 256 : 64, 4, terrain->palette, 0);
    if (!ai) return NULL;
    unsigned char *rgba = native ? malloc(256 * 256 * 4) : ai;
    if (!rgba) { fprintf(stderr, "Cannot allocate enhanced terrain tile\n"); free(ai); return NULL; }
    if (native) {
        /* Keep the atlas at 256px per tile, but upscale from the full native source. */
        for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
            for (int c = 0; c < 3; ++c) {
                unsigned sum = 0;
                for (int dy = 0; dy < 4; ++dy) for (int dx = 0; dx < 4; ++dx)
                    sum += ai[((y * 4 + dy) * 1024 + x * 4 + dx) * 4 + c];
                rgba[(y * 256 + x) * 4 + c] = (unsigned char)((sum + 8) / 16);
            }
            rgba[(y * 256 + x) * 4 + 3] = 255;
        }
        free(ai);
    }
    /* Preserve joins with neighbouring tiles, including mixed-resolution sources. */
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        double edge = boundary_weight(x, y, 256, 256) / 100.0;
        if (!edge) continue;
        for (int c = 0; c < 3; ++c) {
            size_t offset = (size_t)(y * 256 + x) * 4 + c;
            double original = source_component(indices, 64, 64, terrain->palette, x, y, c);
            rgba[offset] = (unsigned char)lround(rgba[offset] * (1 - edge) + original * edge);
        }
    }
    if (!tv_texture_terrain_detail(terrain, index, rgba)) { free(rgba); return NULL; }
    return rgba;
}

static void pair_attach_source(TexturePair *pair, const unsigned char *source, int width, int height,
                               const unsigned char palette[768], int masked)
{
    pair->source = malloc((size_t)width * height);
    if (pair->source) {
        memcpy(pair->source, source, (size_t)width * height);
        memcpy(pair->palette, palette, 768);
        pair->width = width;
        pair->height = height;
        pair->masked = masked;
    }
}

int tv_texture_pair(SDL_Texture *original, SDL_Texture *enhanced)
{
    TexturePair *pair;
    if (!original || !enhanced) { fprintf(stderr, "Invalid enhanced texture pair\n"); return 0; }
    pair = malloc(sizeof(*pair));
    if (!pair) { fprintf(stderr, "Cannot allocate enhanced texture pair\n"); return 0; }
    *pair = (TexturePair){original, enhanced, state.pairs, NULL, {0}, 0, 0, 0};
    state.pairs = pair;
    return 1;
}

SDL_Texture *tv_texture_resolve(SDL_Texture *original)
{
    if (tv_texture_enabled())
        for (TexturePair *pair = state.pairs; pair; pair = pair->next)
            if (pair->original == original) return pair->enhanced;
    return original;
}

void tv_texture_destroy(SDL_Texture *original)
{
    TexturePair **pair = &state.pairs;
    while (*pair && (*pair)->original != original) pair = &(*pair)->next;
    if (*pair) {
        TexturePair *old = *pair;
        *pair = old->next;
        SDL_DestroyTexture(old->enhanced);
        free(old->source);
        free(old);
    }
    SDL_DestroyTexture(original);
}

SDL_Texture *tv_texture_indexed(SDL_Renderer *renderer, const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int masked, int mips)
{
    SDL_Texture *original = NULL, *enhanced = NULL;
    SDL_Surface *surface = NULL;
    unsigned char *scaled = NULL;
    int passes = tv_texture_available() ? 2 : 1, original_ready = 0;
    /* The mips flag marks 3D geometry textures: they sample with the
       anisotropic surface sampler and need the mip chain against shimmer. */
    for (int pass = 0; pass < passes; ++pass) {
        int factor = pass ? state.scale : 1;
        if (pass) {
            scaled = tv_texture_enhance(source, width, height, palette, masked);
            if (!scaled) goto fail;
        }
        surface = SDL_CreateSurface(width * factor, height * factor, SDL_PIXELFORMAT_RGBA32);
        if (!surface) goto fail;
        for (int y = 0; y < surface->h; ++y) {
            unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
            if (pass) memcpy(row, scaled + (size_t)y * surface->w * 4, (size_t)surface->w * 4);
            else for (int x = 0; x < surface->w; ++x) {
                unsigned index = source[y * width + x];
                memcpy(row + x * 4, palette + index * 3, 3);
                row[x * 4 + 3] = masked && index == 0 ? 0 : 255;
            }
        }
        SDL_Texture *texture = mips ? tv_gpu_texture_from_surface_mips(renderer, surface)
            : tv_gpu_texture_from_surface(renderer, surface);
        SDL_DestroySurface(surface); surface = NULL;
        if (pass) enhanced = texture; else original = texture;
        if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
            || (masked && !SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND))) goto fail;
        if (!pass) original_ready = 1;
    }
    free(scaled);
    if (enhanced && !tv_texture_pair(original, enhanced)) {
        SDL_DestroyTexture(enhanced); SDL_DestroyTexture(original); return NULL;
    }
    if (enhanced) pair_attach_source(state.pairs, source, width, height, palette, masked);
    return original;
fail:
    fprintf(stderr, "Cannot create indexed texture (%dx%d): %s\n", width, height, SDL_GetError());
    SDL_DestroySurface(surface); free(scaled);
    if (original_ready) {
        SDL_DestroyTexture(enhanced);
        if (tv_texture_disable_enhanced("Cannot allocate or generate an enhanced texture")) return original;
        SDL_DestroyTexture(original); return NULL;
    }
    SDL_DestroyTexture(original); SDL_DestroyTexture(enhanced);
    return NULL;
}

SDL_Surface *tv_surface_from_png(const char *path)
{
    png_image image = {0};
    SDL_Surface *surface = NULL;
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path)) {
        fprintf(stderr, "Cannot read %s: %s\n", path, image.message);
        png_image_free(&image);
        return NULL;
    }
    surface = SDL_CreateSurface(image.width, image.height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot allocate surface for %s: %s\n", path, SDL_GetError());
        png_image_free(&image);
        return NULL;
    }
    image.format = PNG_FORMAT_RGBA;
    if (!png_image_finish_read(&image, NULL, surface->pixels, surface->pitch, NULL)) {
        fprintf(stderr, "Cannot decode %s: %s\n", path, image.message);
        SDL_DestroySurface(surface);
        png_image_free(&image);
        return NULL;
    }
    png_image_free(&image);
    return surface;
}

void tv_texture_shutdown(void)
{
    while (state.pairs) tv_texture_destroy(state.pairs->original);
    free(grass_cache); grass_cache = NULL;
    SDL_free(state.directory);
    memset(&state, 0, sizeof(state));
}
