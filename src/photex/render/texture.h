#ifndef TV_TEXTURE_H
#define TV_TEXTURE_H

#include "tv_data.h"
#include "terrain.h"
#include "bc7_cache.h"
#include <SDL3/SDL.h>

/* Texture settings persistence, the indexed-texture upload and the PNG
   loader. The xBRZ per-texture enhancement and the FSR1 frame upscale both
   retired: the AI 2x upscaler is the only scaling path. */
int tv_texture_init(const char *directory);
void tv_texture_shutdown(void);
/* The settings file (textures.cfg) holds the UI mode (0 = original, the
   4:3-letterboxed front end, 1 = stretch, the per-screen fill), the HUD
   mode (0 = classic, the centred original status bar, 1 = wide, the
   widescreen atlas HUD), the AI texture mode (0 = Original 64x64, 1 = High
   256x256 1-pass 4x AI, 2 = Ultra 512x512 2-pass 4x AI downsampled to 512)
   and the filter/raytracing levels, one per line. Files headed by the retired
   FSR1 render line shift up one, so they keep reading correctly. */
int tv_ui_mode_load(void);
int tv_hud_mode_load(void);
int tv_texture_mode_load(void);
/* The filter levels: the MSAA sample count (1/2/4/8) and the anisotropic
   filtering level of the surface sampler (0 = the pixel-exact nearest
   sampler, the default; 2..16 softens the textures and is opt-in). */
int tv_filter_msaa_load(void);
int tv_filter_anisotropy_load(void);
/* Hybrid raytracing preset: 0 = Off, 1 = Medium, 2 = High. */
int tv_raytracing_mode_load(void);
/* Widescreen display resolution: (0, 0) = Desktop fullscreen, or W x H
   (4:3 resolutions are rejected and fall back to Desktop). */
void tv_resolution_load(int *width, int *height);
/* Outdoor terrain & object draw distance in tiles (8/10/16/24/32, default 10). */
int tv_draw_distance_load(void);
int tv_texture_settings_save(int ui_mode, int hud_mode, int texture_mode,
                             int filter_msaa, int filter_anisotropy,
                             int raytracing_mode,
                             int resolution_width, int resolution_height,
                             int draw_distance);
/* Single-tile BC7 (.dds) texture cache under <texture-dir>/texture-cache/<level>/:
   prefix is "orig_" for Original 64x64 tiles, "up_" for High 256x256 tiles,
   and "ultra_" for Ultra 512x512 2-pass tiles. */
int tv_texture_cache_load_bc7(const char *level_name, const char *prefix,
                              const char *tile_name, TvBc7Image *out);
int tv_texture_cache_store_bc7(const char *level_name, const char *prefix,
                               const char *tile_name, const TvBc7Image *image);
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
