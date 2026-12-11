#include "texture.h"
#include "gpu_scene.h"

#include <png.h>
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

/* The ClearReality AI pipeline is gone; delete its leftovers (the cache
   binaries, the runtime directory, the consent file, the inference log and
   the work directories) whenever they are found in the texture directory. */
static void remove_ai_leftovers(void)
{
    NameList list = {NULL, 0, 0};
    size_t i;
    if (!SDL_EnumerateDirectory(state.directory, collect_ai_leftover, &list)) {
        for (i = 0; i < list.count; ++i) free(list.names[i]);
        free(list.names);
        return;
    }
    for (i = 0; i < list.count; ++i) {
        char *path = join_path(state.directory, list.names[i]);
        if (path) {
            if (remove_tree(path)) fprintf(stderr, "Deleted AI texture leftover %s\n", list.names[i]);
            else fprintf(stderr, "Cannot delete AI texture leftover %s: %s\n", list.names[i], SDL_GetError());
            free(path);
        }
        free(list.names[i]);
    }
    free(list.names);
}

/* The render mode replaces the old texture factor as the stored setting:
   0 = off (the native resolution path), 2 = quality (half resolution
   render), 4 = performance (quarter). The legacy factor values map onto
   it. The file carries a second line with the UI mode. */
int tv_render_mode_load(void)
{
    char option[32], *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    FILE *file;
    int mode = 2;
    if (!path) return mode;
    file = fopen(path, "rb");
    if (file) {
        int ok = fgets(option, sizeof(option), file) && !ferror(file);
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

/* The flight UI presentation of the front end: 0 = original (the 4:3
   letterbox), 1 = stretch (the per-screen fill). Settings from before the
   UI option carry one line only; the default is original. */
int tv_ui_mode_load(void)
{
    char option[32], *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    FILE *file;
    int mode = 0;
    if (!path) return mode;
    file = fopen(path, "rb");
    if (file) {
        char render[32];
        int ok = fgets(render, sizeof(render), file)   /* the render mode line */
            && fgets(option, sizeof(option), file) && !ferror(file);
        fclose(file);
        if (ok) {
            if (!strcmp(option, "stretch\n")) mode = 1;
            else if (strcmp(option, "original\n") && strcmp(option, "\n"))
                fprintf(stderr, "Invalid UI mode in %s\n", path);
        }
    }
    free(path);
    return mode;
}

/* The flight HUD style: 0 = classic (the centred original status bar), 1 =
   wide (the widescreen atlas HUD). Files without the third line default to
   wide. */
int tv_hud_mode_load(void)
{
    char option[32], *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    FILE *file;
    int mode = 1;
    if (!path) return mode;
    file = fopen(path, "rb");
    if (file) {
        char render[32], ui[32];
        int ok = fgets(render, sizeof(render), file)   /* the render mode line */
            && fgets(ui, sizeof(ui), file)             /* the UI mode line */
            && fgets(option, sizeof(option), file) && !ferror(file);
        fclose(file);
        if (ok) {
            if (!strcmp(option, "classic\n")) mode = 0;
            else if (strcmp(option, "wide\n") && strcmp(option, "\n"))
                fprintf(stderr, "Invalid HUD mode in %s\n", path);
        }
    }
    free(path);
    return mode;
}

/* The optional AI texture upscaling: 0 = the original game textures (the
   default, so the option is never promoted), 1 = the AI 2x level textures.
   Files without the fourth line default to original. */
int tv_texture_mode_load(void)
{
    char option[32], *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    FILE *file;
    int mode = 0;
    if (!path) return mode;
    file = fopen(path, "rb");
    if (file) {
        char render[32], ui[32], hud[32];
        int ok = fgets(render, sizeof(render), file)   /* the render mode line */
            && fgets(ui, sizeof(ui), file)             /* the UI mode line */
            && fgets(hud, sizeof(hud), file)           /* the HUD mode line */
            && fgets(option, sizeof(option), file) && !ferror(file);
        fclose(file);
        if (ok) {
            if (!strcmp(option, "ai\n")) mode = 1;
            else if (strcmp(option, "original\n") && strcmp(option, "\n"))
                fprintf(stderr, "Invalid texture mode in %s\n", path);
        }
    }
    free(path);
    return mode;
}

/* The native-resolution anti-aliasing (bug list 3): the MSAA sample count
   of the GPU scene while the FSR1 frame upscale is off. The default (8x)
   matches the quality preset's smoothing; files without the line keep it. */
int tv_filter_msaa_load(void)
{
    char option[32], *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    FILE *file;
    int msaa = 8;
    if (!path) return msaa;
    file = fopen(path, "rb");
    if (file) {
        char render[32], ui[32], hud[32], texture[32];
        int ok = fgets(render, sizeof(render), file)   /* the render mode line */
            && fgets(ui, sizeof(ui), file)             /* the UI mode line */
            && fgets(hud, sizeof(hud), file)           /* the HUD mode line */
            && fgets(texture, sizeof(texture), file)   /* the texture mode line */
            && fgets(option, sizeof(option), file) && !ferror(file);
        fclose(file);
        if (ok) {
            int value = atoi(option);
            if (value == 1 || value == 2 || value == 4 || value == 8) msaa = value;
            else fprintf(stderr, "Invalid MSAA sample count in %s\n", path);
        }
    }
    free(path);
    return msaa;
}

/* The anisotropic texture filtering level (bug list 3): 0 = off, up to 16.
   The default (16x) matches the quality preset; files without the line
   keep it. */
int tv_filter_anisotropy_load(void)
{
    char option[32], *path = state.directory ? join_path(state.directory, TEXTURE_SETTING) : NULL;
    FILE *file;
    int anisotropy = 16;
    if (!path) return anisotropy;
    file = fopen(path, "rb");
    if (file) {
        char render[32], ui[32], hud[32], texture[32], msaa[32];
        int ok = fgets(render, sizeof(render), file)
            && fgets(ui, sizeof(ui), file)
            && fgets(hud, sizeof(hud), file)
            && fgets(texture, sizeof(texture), file)
            && fgets(msaa, sizeof(msaa), file)          /* the MSAA line */
            && fgets(option, sizeof(option), file) && !ferror(file);
        fclose(file);
        if (ok) {
            int value = atoi(option);
            if (value >= 0 && value <= 16) anisotropy = value;
            else fprintf(stderr, "Invalid anisotropy level in %s\n", path);
        }
    }
    free(path);
    return anisotropy;
}

int tv_render_mode_save(int render_mode, int ui_mode, int hud_mode, int texture_mode,
                        int filter_msaa, int filter_anisotropy)
{
    /* Without an initialised texture directory there is nothing to persist;
       the session keeps the modes. */
    char value[128];
    if (!state.directory) return 1;
    snprintf(value, sizeof(value), "%s\n%s\n%s\n%s\n%d\n%d\n",
             render_mode == 0 ? "off" : render_mode == 4 ? "performance" : "quality",
             ui_mode ? "stretch" : "original",
             hud_mode ? "wide" : "classic",
             texture_mode ? "ai" : "original",
             filter_msaa, filter_anisotropy);
    return save_setting(TEXTURE_SETTING, value);
}

/* The upscaled level atlas cache lives in a texture-cache folder next to
   the settings file; the name is the level's. */
static char *cache_path(const char *name)
{
    size_t size = strlen(state.directory) + sizeof("texture-cache/") + strlen(name)
        + sizeof(".png");
    char *path = malloc(size);
    if (!path) { fprintf(stderr, "Cannot allocate texture cache path\n"); return NULL; }
    snprintf(path, size, "%s/texture-cache/%s.png", state.directory, name);
    return path;
}

SDL_Surface *tv_texture_cache_load(const char *name)
{
    char *path;
    SDL_Surface *surface;
    if (!state.directory || !name || !*name) return NULL;
    path = cache_path(name);
    if (!path) return NULL;
    surface = tv_surface_from_png(path);
    free(path);
    return surface;
}

/* The standard libpng writer for one RGBA32 surface; the simplified image
   API's write path rejects valid calls on this libpng build. */
static int write_png(const char *path, const SDL_Surface *surface)
{
    FILE *file = fopen(path, "wb");
    png_structp png;
    png_infop info;
    png_bytep *rows;
    int height = surface->h, y, ok = 0;
    if (!file) {
        fprintf(stderr, "Cannot create %s: %s\n", path, strerror(errno));
        return 0;
    }
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info = png ? png_create_info_struct(png) : NULL;
    rows = png ? malloc((size_t)height * sizeof(*rows)) : NULL;
    if (!png || !info || !rows) {
        fprintf(stderr, "Cannot allocate the PNG writer\n");
        goto done;
    }
    if (setjmp(png_jmpbuf(png))) {
        fprintf(stderr, "Cannot write %s\n", path);
        goto done;
    }
    png_init_io(png, file);
    png_set_IHDR(png, info, (png_uint_32)surface->w, (png_uint_32)height, 8,
                 PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    for (y = 0; y < height; ++y)
        rows[y] = (png_bytep)((const unsigned char *)surface->pixels + (size_t)y * surface->pitch);
    png_set_rows(png, info, rows);
    png_write_png(png, info, PNG_TRANSFORM_IDENTITY, NULL);
    ok = !fclose(file);
    file = NULL;
done:
    if (file) fclose(file);
    free(rows);
    png_destroy_write_struct(&png, info ? &info : NULL);
    return ok;
}

int tv_texture_cache_store(const char *name, const SDL_Surface *surface)
{
    char *path, *folder;
    int ok;
    if (!state.directory || !name || !*name || !surface
        || surface->format != SDL_PIXELFORMAT_RGBA32) return 0;
    folder = join_path(state.directory, "texture-cache");
    if (!folder) return 0;
    if (!SDL_CreateDirectory(folder)) {
        SDL_PathInfo info;
        if (!SDL_GetPathInfo(folder, &info) || info.type != SDL_PATHTYPE_DIRECTORY) {
            fprintf(stderr, "Cannot create the texture cache directory: %s\n", SDL_GetError());
            free(folder);
            return 0;
        }
    }
    free(folder);
    path = cache_path(name);
    if (!path) return 0;
    ok = write_png(path, surface);
    if (!ok) fprintf(stderr, "Cannot write the texture cache %s\n", path);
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
