#ifndef TV_AI_SCALE_H
#define TV_AI_SCALE_H

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The load-time AI upscaler: runs the Real-ESRGAN animevideov3 x2 model
   (MIT, Xintao Wang) through ncnn (BSD-3-Clause, Tencent) once per bitmap,
   on Vulkan when a device is available and on the CPU otherwise. The
   bitmaps are static, so this never runs per frame. */

/* The largest source side the upscaler accepts: the model is fully
   convolutional, but the load-time inference stays bounded so a runaway
   caller cannot ask for gigabyte-sized intermediates. Shared with the
   terrain atlas, whose batch strips must fit inside it. */
#define TV_AI_MAX_INPUT_SIDE 2048

/* 2x-upscale one RGBA32 surface; returns a new RGBA32 surface of twice the
   size, or NULL when the model is unavailable or the inference fails (the
   caller keeps the original bitmap). The UI bitmaps ALWAYS use the
   animevideov3 x2 model through this call. */
SDL_Surface *tv_ai_scale_2x(SDL_Surface *surface);
/* The level-texture 4x model has no 2x fallback: the terrain atlas either
   runs the genuine 4x model or keeps the original textures — the level-2x
   flow is retired (it barely differed from the original). */
/* Whether the genuine level 4x model (assets/ai/level-4x.*) is present:
   the terrain atlas plans its cell size (256 vs 128 texels) before any
   strip is built. */
int tv_ai_scale_level_4x_available(void);
/* ONE pass through the genuine level 4x model: the output is kept at 4x
   (64 -> 256 texels), never a two-pass chain and never downsampled.
   Returns NULL when the model is absent — the terrain atlas falls back to
   the 2x path. */
SDL_Surface *tv_ai_scale_level_4x(SDL_Surface *surface);
/* Premultiplied Kaiser-windowed sinc 2x downsample (w x h -> (w/2) x (h/2))
   used by Ultra texture mode to refine 2-pass 1024x1024 AI tiles into crisp
   512x512 textures without high-frequency overshoot. */
SDL_Surface *tv_ai_scale_downsample_half(SDL_Surface *surface);

/* Optional SPAN-based PBR map generators (assets/ai/pbr-*.{param,bin}).
   Each model is independent and optional; missing models gracefully leave
   that map disabled so the renderer falls back to flat/neutral defaults. */
typedef enum {
    TV_AI_PBR_NORMAL = 0,
    TV_AI_PBR_ROUGHNESS = 1,
    TV_AI_PBR_HEIGHT = 2,
    TV_AI_PBR_COUNT = 3
} TvAiPbrMap;

/* Whether the optional SPAN PBR model for `map` is present and loadable. */
int tv_ai_pbr_available(TvAiPbrMap map);
/* Runs the SPAN PBR model for `map` on an RGBA32 surface and returns a new
   RGBA32 surface (1x by default, or the model's native integer scale), or
   NULL when the model is absent or inference fails. */
SDL_Surface *tv_ai_pbr_generate(SDL_Surface *surface, TvAiPbrMap map);

/* Release the models and the GPU context; called at shutdown. */
void tv_ai_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
