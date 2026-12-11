#ifndef TV_TEXTURE_H
#define TV_TEXTURE_H

#include "tv_data.h"
#include "terrain.h"
#include <SDL3/SDL.h>

/* Texture settings persistence, the indexed-texture upload and the PNG
   loader. The xBRZ per-texture enhancement and the FSR1 frame upscale both
   retired: the AI 2x upscaler is the only scaling path. */
int tv_texture_init(const char *directory);
void tv_texture_shutdown(void);
/* The settings file (textures.cfg) holds the UI mode (0 = original, the
   4:3-letterboxed front end, 1 = stretch, the per-screen fill), the HUD
   mode (0 = classic, the centred original status bar, 1 = wide, the
   widescreen atlas HUD), the AI texture mode (0 = the original game
   textures, 1 = the level textures upscaled once per level and cached) and
   the filter levels, one per line. Files headed by the retired FSR1
   render line shift up one, so they keep reading correctly. */
int tv_ui_mode_load(void);
int tv_hud_mode_load(void);
int tv_texture_mode_load(void);
/* The filter levels: the MSAA sample count (1/2/4/8) and the anisotropic
   filtering level of the surface sampler (0 = the pixel-exact nearest
   sampler, the default; 2..16 softens the textures and is opt-in). */
int tv_filter_msaa_load(void);
int tv_filter_anisotropy_load(void);
int tv_texture_settings_save(int ui_mode, int hud_mode, int texture_mode,
                             int filter_msaa, int filter_anisotropy);
/* The AI texture cache: the upscaled level atlas is stored as a PNG under
   the texture directory and loaded from there on the next level with the
   same name, so the inference runs only on the first load. */
SDL_Surface *tv_texture_cache_load(const char *name);
int tv_texture_cache_store(const char *name, const SDL_Surface *surface);
int tv_texture_start(void);
SDL_Texture *tv_texture_indexed(SDL_Renderer *renderer, const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int masked, int mips);
/* Owned RGBA32 surface decoded from a PNG file, or NULL with a message. */
SDL_Surface *tv_surface_from_png(const char *path);
/* Identity since the enhanced-texture pairs retired: the original handle is
   the only texture. The call sites keep documenting the former hook. */
SDL_Texture *tv_texture_resolve(SDL_Texture *original);
void tv_texture_destroy(SDL_Texture *original);
/* Optional profiling timestamps (TV_PROFILE=1) for the waits the bug list
   tracks: the level load and the shutdown teardown. */
int tv_texture_profile(void);
double tv_texture_profile_ms(void);

#endif
