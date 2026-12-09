#ifndef TV_TEXTURE_H
#define TV_TEXTURE_H

#include "tv_data.h"
#include "terrain.h"
#include <SDL3/SDL.h>

/* Original textures remain the handles used by the renderer and its owners. */
int tv_texture_init(const char *directory);
void tv_texture_shutdown(void);
int tv_texture_enabled(void);
int tv_texture_available(void);
int tv_texture_select(int enhanced);
/* The render mode (0 = off, 2 = quality, 4 = performance) replaces the old
   texture factor as the stored setting; the legacy values map onto it. */
int tv_render_mode_load(void);
int tv_render_mode_save(int mode);
int tv_texture_disable_enhanced(const char *reason);
/* Set the default upscale factor (1, 2, 4 or 6): save it and apply it. */
int tv_texture_default(int factor);
int tv_texture_start(void);
unsigned char *tv_texture_enhance(const unsigned char *source, int width, int height,
                                  const unsigned char palette[768], int masked);
void tv_texture_fog(const unsigned char *rgba, unsigned char *output, size_t count,
                     const unsigned char palette[768], const unsigned char remap[256]);
/* Apply 50% procedural luminance detail to a 256x256 RGBA tile. */
int tv_texture_terrain_detail(const TvTerrain *terrain, size_t index, unsigned char *rgba);
/* Owned 256x256 xBRZ terrain tile, with source joins and 50% material detail. */
unsigned char *tv_texture_terrain(const TvTerrain *terrain, size_t index);
SDL_Texture *tv_texture_indexed(SDL_Renderer *renderer, const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int masked, int mips);
/* Owned RGBA32 surface decoded from a PNG file, or NULL with a message. */
SDL_Surface *tv_surface_from_png(const char *path);
/* The xBRZ upscale factor: 1, 2, 4 or 6 (0 queries). Returns the previous factor.
   Factor changes re-enhance the stored-source pairs in place. */
int tv_texture_scale(int factor);
/* Optional profiling timestamps (TV_PROFILE=1) for the waits the bug list
   tracks: the level load, the factor switch and the shutdown teardown. */
int tv_texture_profile(void);
double tv_texture_profile_ms(void);
/* Swap one pair's enhanced side, taking ownership of the new texture (NULL
   drops the pair). The original texture is never touched. */
void tv_texture_replace_enhanced(SDL_Texture *original, SDL_Texture *enhanced);
int tv_texture_pair(SDL_Texture *original, SDL_Texture *enhanced);
SDL_Texture *tv_texture_resolve(SDL_Texture *original);
void tv_texture_destroy(SDL_Texture *original);

#endif
