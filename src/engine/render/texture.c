#include "texture.h"
#include "gpu_scene.h"

#include <png.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXTURE_SETTING "textures.cfg"
#define TEXTURE_SETTING_LEGACY "textures-ai.cfg"

static struct {
    char *directory;
    int ready;
} state;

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
    /* The temporary file lives in the same directory so the rename stays
       atomic; SDL's path and IO APIs keep this portable. */
    char *temporary = malloc(strlen(path) + sizeof(".tmp"));
    SDL_IOStream *io;
    int ok;
    if (!temporary) { fprintf(stderr, "Cannot allocate texture setting filename\n"); return 0; }
    sprintf(temporary, "%s.tmp", path);
    SDL_RemovePath(temporary); /* a stale temporary from a crashed run */
    io = SDL_IOFromFile(temporary, "wb");
    if (!io) {
        fprintf(stderr, "Cannot create texture setting %s: %s\n", temporary, SDL_GetError());
        free(temporary); return 0;
    }
    ok = SDL_WriteIO(io, data, size) == size;
    if (!SDL_CloseIO(io)) ok = 0;
    if (ok && !SDL_RenamePath(temporary, path)) ok = 0;
    if (!ok) {
        fprintf(stderr, "Cannot save texture setting %s: %s\n", path, SDL_GetError());
        SDL_RemovePath(temporary);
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

static int remove_tree(const char *path);

static SDL_EnumerationResult SDLCALL remove_tree_entry(void *userdata, const char *dirname, const char *fname)
{
    char *child = join_path(dirname, fname);
    (void)userdata;
    if (!child) return SDL_ENUM_FAILURE;
    if (!remove_tree(child)) {
        free(child);
        return SDL_ENUM_FAILURE;
    }
    free(child);
    return SDL_ENUM_CONTINUE;
}

/* Remove one file or directory tree; missing paths count as removed. */
static int remove_tree(const char *path)
{
    SDL_PathInfo info;
    if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        if (!SDL_EnumerateDirectory(path, remove_tree_entry, NULL)) return 0;
    }
    if (SDL_RemovePath(path)) return 1;
    /* The path vanishing between the listing and the removal is fine. */
    return !SDL_GetPathInfo(path, &info);
}

typedef struct {
    char **names;
    size_t count, capacity;
} NameList;

/* Collect the ClearReality leftovers first; removing entries while the
   directory is being enumerated is not portable. */
static SDL_EnumerationResult SDLCALL collect_ai_leftover(void *userdata, const char *dirname, const char *fname)
{
    NameList *list = userdata;
    static const char *const exact[] = {"ai-clearreality", "ai-consent.cfg", "ai-inference.log"};
    int unwanted = !strncmp(fname, "ai-clearreality-v2-", 19)
                || !strncmp(fname, "ai-work-", 8);
    for (size_t i = 0; i < sizeof(exact) / sizeof(*exact); ++i)
        unwanted |= !strcmp(fname, exact[i]);
    (void)dirname;
    if (!unwanted) return SDL_ENUM_CONTINUE;
    if (list->count == list->capacity) {
        size_t capacity = list->capacity ? list->capacity * 2 : 8;
        char **grown = realloc(list->names, capacity * sizeof(*grown));
        if (!grown) return SDL_ENUM_FAILURE;
        list->names = grown;
        list->capacity = capacity;
    }
    list->names[list->count] = SDL_strdup(fname);
    if (!list->names[list->count]) return SDL_ENUM_FAILURE;
    ++list->count;
    return SDL_ENUM_CONTINUE;
}

/* Collect legacy PNG atlas caches (level-*.png) inside texture-cache/. */
static SDL_EnumerationResult SDLCALL collect_legacy_atlas_png(void *userdata, const char *dirname, const char *fname)
{
    NameList *list = userdata;
    size_t len = strlen(fname);
    int unwanted = !strncmp(fname, "level-", 6)
                && len > 4 && !SDL_strcasecmp(fname + len - 4, ".png");
    (void)dirname;
    if (!unwanted) return SDL_ENUM_CONTINUE;
    if (list->count == list->capacity) {
        size_t capacity = list->capacity ? list->capacity * 2 : 8;
        char **grown = realloc(list->names, capacity * sizeof(*grown));
        if (!grown) return SDL_ENUM_FAILURE;
        list->names = grown;
        list->capacity = capacity;
    }
    list->names[list->count] = SDL_strdup(fname);
    if (!list->names[list->count]) return SDL_ENUM_FAILURE;
    ++list->count;
    return SDL_ENUM_CONTINUE;
}

/* The ClearReality AI pipeline is gone; delete its leftovers (the cache
   binaries, the runtime directory, the consent file, the inference log and
   the work directories) and retired full-atlas PNGs whenever found. */
static void remove_ai_leftovers(void)
{
    NameList list = {NULL, 0, 0};
    size_t i;
    char *cache_dir;
    if (SDL_EnumerateDirectory(state.directory, collect_ai_leftover, &list)) {
        for (i = 0; i < list.count; ++i) {
            char *path = join_path(state.directory, list.names[i]);
            if (path) {
                if (remove_tree(path)) fprintf(stderr, "Deleted AI texture leftover %s\n", list.names[i]);
                else fprintf(stderr, "Cannot delete AI texture leftover %s: %s\n", list.names[i], SDL_GetError());
                free(path);
            }
            free(list.names[i]);
        }
    } else {
        for (i = 0; i < list.count; ++i) free(list.names[i]);
    }
    free(list.names);
    list = (NameList){NULL, 0, 0};

    cache_dir = join_path(state.directory, "texture-cache");
    if (cache_dir) {
        SDL_PathInfo info;
        if (SDL_GetPathInfo(cache_dir, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
            if (SDL_EnumerateDirectory(cache_dir, collect_legacy_atlas_png, &list)) {
                for (i = 0; i < list.count; ++i) {
                    char *path = join_path(cache_dir, list.names[i]);
                    if (path) {
                        if (SDL_RemovePath(path))
                            fprintf(stderr, "Deleted legacy PNG atlas cache %s\n", list.names[i]);
                        free(path);
                    }
                    free(list.names[i]);
                }
            } else {
                for (i = 0; i < list.count; ++i) free(list.names[i]);
            }
            free(list.names);
        }
        free(cache_dir);
    }
}

/* The settings file (textures.cfg) holds the UI mode, the HUD style, the
   AI texture mode and the MSAA/anisotropy filter levels, one per line. The
   FSR1 frame upscale was removed: its retired header line still starts
   files from that era, and a second line carrying a UI mode instead of a
   HUD style marks those files, so every logical line shifts up one. */
static int read_setting_line(char option[32], unsigned line)
{
    char *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    char rows[8][32] = {{0}};
    FILE *file;
    unsigned count = 0;
    int legacy = 0;
    if (!path) return 0;
    file = fopen(path, "rb");
    if (file) {
        while (count < 8 && fgets(rows[count], sizeof(rows[0]), file)) ++count;
        fclose(file);
    }
    free(path);
    if (!count) return 0;
    /* The current layout starts with a UI mode (original/stretch); anything
       else heading the file is the retired render header. A UI mode on the
       second line (instead of a HUD style) marks the same era. */
    if (strcmp(rows[0], "original\n") && strcmp(rows[0], "stretch\n")) legacy = 1;
    else if (count > 1 && strcmp(rows[1], "classic\n") && strcmp(rows[1], "wide\n"))
        legacy = 1;
    line += (unsigned)legacy;
    if (line >= count) return 0;
    memcpy(option, rows[line], 32);
    return 1;
}

/* The flight UI presentation of the front end: 0 = original (the 4:3
   letterbox), 1 = stretch (the per-screen fill). The default is original. */
int tv_ui_mode_load(void)
{
    char option[32];
    int mode = 0;
    if (!read_setting_line(option, 0)) return mode;
    if (!strcmp(option, "stretch\n")) mode = 1;
    else if (strcmp(option, "original\n") && strcmp(option, "\n"))
        fprintf(stderr, "Invalid UI mode in %s\n", TEXTURE_SETTING);
    return mode;
}

/* The flight HUD style: 0 = classic (the centred original status bar), 1 =
   wide (the widescreen atlas HUD). The default is wide. */
int tv_hud_mode_load(void)
{
    char option[32];
    int mode = 1;
    if (!read_setting_line(option, 1)) return mode;
    if (!strcmp(option, "classic\n")) mode = 0;
    else if (strcmp(option, "wide\n") && strcmp(option, "\n"))
        fprintf(stderr, "Invalid HUD mode in %s\n", TEXTURE_SETTING);
    return mode;
}

/* The optional AI texture upscaling: 0 = the original game textures (the
   default), 1 = the AI 2x level textures. */
int tv_texture_mode_load(void)
{
    char option[32];
    int mode = 0;
    if (!read_setting_line(option, 2)) return mode;
    if (!strcmp(option, "high\n") || !strcmp(option, "ai\n")) mode = 1;
    else if (!strcmp(option, "ultra\n")) mode = 2;
    else if (strcmp(option, "original\n") && strcmp(option, "\n"))
        fprintf(stderr, "Invalid texture mode in %s\n", TEXTURE_SETTING);
    return mode;
}

/* The MSAA sample count of the 3D scene: 1, 2, 4 or 8 per pixel. */
int tv_filter_msaa_load(void)
{
    char option[32];
    int msaa = 8;
    if (!read_setting_line(option, 3)) return msaa;
    {
        int value = atoi(option);
        if (value == 1 || value == 2 || value == 4 || value == 8) msaa = value;
        else fprintf(stderr, "Invalid MSAA sample count in %s\n", TEXTURE_SETTING);
    }
    return msaa;
}

/* The anisotropic filtering level of the surface sampler: 0 = the
   pixel-exact nearest sampler (the default), 2..16 softens the textures
   and is opt-in. */
int tv_filter_anisotropy_load(void)
{
    char option[32];
    int anisotropy = 0;
    if (!read_setting_line(option, 4)) return anisotropy;
    {
        int value = atoi(option);
        if (value >= 0 && value <= 16) anisotropy = value;
        else fprintf(stderr, "Invalid anisotropy level in %s\n", TEXTURE_SETTING);
    }
    return anisotropy;
}

/* Hybrid raytracing quality preset: 0 = Off, 1 = Medium, 2 = High. */
int tv_raytracing_mode_load(void)
{
    char option[32];
    int mode = 0;
    if (!read_setting_line(option, 5)) return mode;
    if (!strcmp(option, "medium\n")) mode = 1;
    else if (!strcmp(option, "high\n")) mode = 2;
    else if (strcmp(option, "off\n") && strcmp(option, "\n"))
        fprintf(stderr, "Invalid raytracing mode in %s\n", TEXTURE_SETTING);
    return mode;
}

/* Persisted widescreen resolution: "desktop" -> (0, 0), or "<W>x<H>" where
   aspect ratio is strictly wider than 4:3 (W * 10 >= H * 15). */
void tv_resolution_load(int *width, int *height)
{
    char option[32];
    int w = 0, h = 0;
    if (width) *width = 0;
    if (height) *height = 0;
    if (!read_setting_line(option, 6)) return;
    if (!strcmp(option, "desktop\n") || !strcmp(option, "\n")) return;
    if (sscanf(option, "%dx%d", &w, &h) == 2 && w >= 640 && h >= 400
        && (long long)w * 10 >= (long long)h * 15) {
        if (width) *width = w;
        if (height) *height = h;
    } else {
        fprintf(stderr, "Invalid resolution in %s\n", TEXTURE_SETTING);
    }
}

/* Persisted outdoor draw distance in tiles (8, 10, 16, 24 or 32; default 10). */
int tv_draw_distance_load(void)
{
    char option[32];
    int dist = 10;
    if (!read_setting_line(option, 7)) return dist;
    {
        int value = atoi(option);
        if (value == 8 || value == 10 || value == 16 || value == 24 || value == 32) dist = value;
        else if (strcmp(option, "\n"))
            fprintf(stderr, "Invalid draw distance in %s\n", TEXTURE_SETTING);
    }
    return dist;
}

int tv_texture_settings_save(int ui_mode, int hud_mode, int texture_mode,
                             int filter_msaa, int filter_anisotropy,
                             int raytracing_mode,
                             int resolution_width, int resolution_height,
                             int draw_distance)
{
    /* Without an initialised texture directory there is nothing to persist;
       the session keeps the modes. */
    static const char *const tex_names[3] = {"original", "high", "ultra"};
    static const char *const rt_names[3] = {"off", "medium", "high"};
    char res_buf[32], value[224];
    if (!state.directory) return 1;
    if (texture_mode < 0 || texture_mode > 2) texture_mode = 0;
    if (raytracing_mode < 0 || raytracing_mode > 2) raytracing_mode = 0;
    if (resolution_width > 0 && resolution_height > 0
        && (long long)resolution_width * 10 >= (long long)resolution_height * 15)
        snprintf(res_buf, sizeof(res_buf), "%dx%d", resolution_width, resolution_height);
    else
        SDL_strlcpy(res_buf, "desktop", sizeof(res_buf));
    if (draw_distance != 8 && draw_distance != 10 && draw_distance != 16
        && draw_distance != 24 && draw_distance != 32)
        draw_distance = 10;
    snprintf(value, sizeof(value), "%s\n%s\n%s\n%d\n%d\n%s\n%s\n%d\n",
             ui_mode ? "stretch" : "original",
             hud_mode ? "wide" : "classic",
             tex_names[texture_mode],
             filter_msaa, filter_anisotropy,
             rt_names[raytracing_mode],
             res_buf, draw_distance);
    return save_setting(TEXTURE_SETTING, value);
}

static int ensure_directory(const char *path)
{
    SDL_PathInfo info;
    if (SDL_CreateDirectory(path)) return 1;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

/* Extracts a filesystem-safe basename without path prefix or optional suffix
   (e.g. "ART\\MARK01.RAW" -> "MARK01", "ARTIC.LVL" -> "ARTIC"). */
static void sanitize_cache_token(const char *input, const char *strip_ext,
                                 char *out, size_t out_size)
{
    const char *base = input;
    size_t len, i, pos = 0;
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!input || !*input) return;
    for (const char *p = input; *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    len = strlen(base);
    if (strip_ext) {
        size_t ext_len = strlen(strip_ext);
        if (len > ext_len && !SDL_strcasecmp(base + len - ext_len, strip_ext))
            len -= ext_len;
    }
    for (i = 0; i < len && pos + 1 < out_size; ++i) {
        unsigned char ch = (unsigned char)base[i];
        out[pos++] = (isalnum(ch) || ch == '-' || ch == '_') ? (char)ch : '_';
    }
    out[pos] = '\0';
}

/* Single-tile BC7 DDS cache path:
   <state.directory>/texture-cache/<level>/<prefix><tile>.dds */
static char *bc7_cache_path(const char *level_name, const char *prefix,
                            const char *tile_name, char **level_folder_out)
{
    char level_tok[64], tile_tok[64], filename[160];
    char *root = NULL, *level_dir = NULL, *path = NULL;
    if (level_folder_out) *level_folder_out = NULL;
    if (!state.directory || !level_name || !*level_name
        || !prefix || !*prefix || !tile_name || !*tile_name) return NULL;
    sanitize_cache_token(level_name, ".lvl", level_tok, sizeof(level_tok));
    sanitize_cache_token(tile_name, ".raw", tile_tok, sizeof(tile_tok));
    if (!level_tok[0] || !tile_tok[0]) return NULL;
    snprintf(filename, sizeof(filename), "%s%s.dds", prefix, tile_tok);
    root = join_path(state.directory, "texture-cache");
    if (!root) return NULL;
    level_dir = join_path(root, level_tok);
    free(root);
    if (!level_dir) return NULL;
    path = join_path(level_dir, filename);
    if (!path) {
        free(level_dir);
        return NULL;
    }
    if (level_folder_out) *level_folder_out = level_dir;
    else free(level_dir);
    return path;
}

int tv_texture_cache_load_bc7(const char *level_name, const char *prefix,
                              const char *tile_name, TvBc7Image *out)
{
    char *path = bc7_cache_path(level_name, prefix, tile_name, NULL);
    int ok;
    if (!path) return 0;
    ok = tv_bc7_read_dds(path, out);
    free(path);
    return ok;
}

int tv_texture_cache_store_bc7(const char *level_name, const char *prefix,
                               const char *tile_name, const TvBc7Image *image)
{
    char *cache_root = NULL, *level_dir = NULL, *path = NULL;
    int ok = 0;
    if (!state.directory || !image) return 0;
    path = bc7_cache_path(level_name, prefix, tile_name, &level_dir);
    if (!path || !level_dir) {
        free(path);
        free(level_dir);
        return 0;
    }
    cache_root = join_path(state.directory, "texture-cache");
    if (!cache_root || !ensure_directory(cache_root) || !ensure_directory(level_dir)) {
        fprintf(stderr, "Cannot create the texture cache directory %s: %s\n",
                level_dir, SDL_GetError());
        goto done;
    }
    ok = tv_bc7_write_dds(path, image);
done:
    free(cache_root);
    free(level_dir);
    free(path);
    return ok;
}

/* The setting moved from the AI-era textures-ai.cfg to textures.cfg: a
   stored mode survives the rename, and a stale legacy file next to the
   current one is just deleted. */
static void migrate_setting(void)
{
    char *current = join_path(state.directory, TEXTURE_SETTING);
    char *legacy = join_path(state.directory, TEXTURE_SETTING_LEGACY);
    SDL_PathInfo info;
    if (!current || !legacy) { free(current); free(legacy); return; }
    if (SDL_GetPathInfo(legacy, &info)) {
        if (!SDL_GetPathInfo(current, &info)) {
            if (SDL_RenamePath(legacy, current))
                fprintf(stderr, "Texture setting moved from %s to %s\n",
                        TEXTURE_SETTING_LEGACY, TEXTURE_SETTING);
            else
                fprintf(stderr, "Cannot move %s to %s: %s\n",
                        TEXTURE_SETTING_LEGACY, TEXTURE_SETTING, SDL_GetError());
        } else if (!SDL_RemovePath(legacy))
            fprintf(stderr, "Cannot delete %s: %s\n", TEXTURE_SETTING_LEGACY, SDL_GetError());
    }
    free(current); free(legacy);
}

/* One-time migration for wrap/mirror-padded BC7 tiles: clears pre-v2 cached
   level directories built with clamp-to-edge padding so tiles regenerate cleanly
   without streaked borders. */
static void migrate_bc7_cache_v2(void)
{
    char *marker = join_path(state.directory, "texture-cache-v2.cfg");
    char *cache_dir = join_path(state.directory, "texture-cache");
    SDL_PathInfo info;
    if (!marker || !cache_dir) { free(marker); free(cache_dir); return; }
    if (!SDL_GetPathInfo(marker, &info)) {
        if (SDL_GetPathInfo(cache_dir, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
            if (remove_tree(cache_dir))
                fprintf(stderr, "Cleared legacy clamp-padded texture cache for seamless rebuild\n");
        }
        save_setting("texture-cache-v2.cfg", "2\n");
    }
    free(marker);
    free(cache_dir);
}

int tv_texture_init(const char *directory)
{
    if (state.directory || !directory || !*directory) {
        fprintf(stderr, "Invalid texture initialization\n"); return 0;
    }
    if (!SDL_CreateDirectory(directory)) {
        /* An existing directory is not an error. */
        SDL_PathInfo info;
        if (!SDL_GetPathInfo(directory, &info) || info.type != SDL_PATHTYPE_DIRECTORY) {
            fprintf(stderr, "Cannot create texture directory %s: %s\n", directory, SDL_GetError());
            return 0;
        }
    }
    state.directory = SDL_strdup(directory);
    if (!state.directory) {
        fprintf(stderr, "Cannot initialize texture configuration\n");
        tv_texture_shutdown(); return 0;
    }
    migrate_setting();
    state.ready = 1;
    remove_ai_leftovers();
    migrate_bc7_cache_v2();
    return 1;
}

int tv_texture_start(void)
{
    return state.directory != NULL;
}

/* Optional profiling timestamps (TV_PROFILE=1): the level load and the
   shutdown teardown dominate the perceived waits. */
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

SDL_Texture *tv_texture_indexed(SDL_Renderer *renderer, const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int masked, int mips)
{
    SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    if (!surface) goto fail;
    for (int y = 0; y < surface->h; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (int x = 0; x < surface->w; ++x) {
            unsigned index = source[y * width + x];
            memcpy(row + x * 4, palette + index * 3, 3);
            row[x * 4 + 3] = masked && index == 0 ? 0 : 255;
        }
    }
    /* The mips flag marks 3D geometry textures: they sample with the
       anisotropic surface sampler and need the mip chain against shimmer. */
    texture = mips ? tv_gpu_texture_from_surface_mips(renderer, surface)
        : tv_gpu_texture_from_surface(renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) goto fail;
    if (!SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
        || (masked && !SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND))) {
        SDL_DestroyTexture(texture);
        goto fail;
    }
    return texture;
fail:
    fprintf(stderr, "Cannot create indexed texture (%dx%d): %s\n", width, height, SDL_GetError());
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

SDL_Texture *tv_texture_resolve(SDL_Texture *original)
{
    /* The enhanced-texture pairs retired with the xBRZ path: the original
       handle is the only texture. */
    return original;
}

void tv_texture_destroy(SDL_Texture *original)
{
    SDL_DestroyTexture(original);
}

void tv_texture_shutdown(void)
{
    free(state.directory);
    memset(&state, 0, sizeof(state));
}
