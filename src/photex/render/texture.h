#ifndef TV_TEXTURE_H
#define TV_TEXTURE_H

#include "tv_data.h"
#include "terrain.h"
#include <SDL3/SDL.h>

/* Texture settings persistence (the render mode), the indexed-texture
   upload and the PNG loader. The xBRZ per-texture enhancement is retired:
   the FSR1 frame upscale is the only scaling path. */
int tv_texture_init(const char *directory);
void tv_texture_shutdown(void);
/* The render mode (0 = off, 2 = quality, 4 = performance) is the stored
   setting; the legacy factor values map onto it. The same file carries the
   UI mode (0 = original, the 4:3-letterboxed front end, 1 = stretch, the
   per-screen fill) as the second line and the HUD mode (0 = classic, the
   centred original status bar, 1 = wide, the widescreen atlas HUD) as the
   third. */
int tv_render_mode_load(void);
int tv_ui_mode_load(void);
int tv_hud_mode_load(void);
/* The optional AI texture upscaling: 0 = the original game textures (the
   default), 1 = the level textures run through the AI 2x upscaler once per
   level and cache. */
int tv_texture_mode_load(void);
/* The native-resolution filter levels (bug list 3): the MSAA sample count
   and the anisotropic filtering level of the GPU scene while the FSR1 frame
   upscale is off. Both default to the quality preset values (8 and 16). */
int tv_filter_msaa_load(void);
int tv_filter_anisotropy_load(void);
int tv_render_mode_save(int render_mode, int ui_mode, int hud_mode, int texture_mode,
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
