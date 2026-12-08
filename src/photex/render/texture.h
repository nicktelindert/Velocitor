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
int tv_texture_disable_enhanced(const char *reason);
typedef int (*TvTextureProgress)(void *context, size_t current, size_t total);
int tv_texture_start(SDL_Window *window, TvTextureProgress progress, void *context);
/* Explicit opt-in; normally called by tv_texture_start after confirmation. */
int tv_texture_authorize(void);
unsigned char *tv_texture_enhance(const unsigned char *source, int width, int height,
                                  const unsigned char palette[768], int masked);
void tv_texture_fog(const unsigned char *rgba, unsigned char *output, size_t count,
                     const unsigned char palette[768], const unsigned char remap[256]);
/* Apply 50% procedural luminance detail to a 256x256 RGBA tile, without inference. */
int tv_texture_terrain_detail(const TvTerrain *terrain, size_t index, unsigned char *rgba);
/* Owned 256x256 ClearReality terrain tile, with source joins and 50% material detail. */
unsigned char *tv_texture_terrain(const TvTerrain *terrain, size_t index);
SDL_Texture *tv_texture_indexed(SDL_Renderer *renderer, const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int masked, int wrap);
/* Owned RGBA32 surface decoded from a PNG file, or NULL with a message. */
SDL_Surface *tv_surface_from_png(const char *path);
int tv_texture_pair(SDL_Texture *original, SDL_Texture *enhanced);
SDL_Texture *tv_texture_resolve(SDL_Texture *original);
void tv_texture_destroy(SDL_Texture *original);

#endif
