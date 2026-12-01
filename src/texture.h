#ifndef TV_TEXTURE_H
#define TV_TEXTURE_H

#include "tv_data.h"
#include <SDL.h>

/* Original textures remain the handles used by the renderer and its owners. */
int tv_texture_init(const char *directory);
void tv_texture_shutdown(void);
int tv_texture_enabled(void);
int tv_texture_available(void);
int tv_texture_select(int enhanced);
int tv_texture_disable_enhanced(const char *reason);
typedef int (*TvTextureProgress)(void *context, size_t current, size_t total);
int tv_texture_prepare(const char *path, TvTextureProgress progress, void *context);
unsigned char *tv_texture_scale_indices(const unsigned char *source, int width, int height, int wrap);
SDL_Texture *tv_texture_indexed(SDL_Renderer *renderer, const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int masked, int wrap);
int tv_texture_pair(SDL_Texture *original, SDL_Texture *enhanced);
SDL_Texture *tv_texture_resolve(SDL_Texture *original);
void tv_texture_destroy(SDL_Texture *original);

#endif
