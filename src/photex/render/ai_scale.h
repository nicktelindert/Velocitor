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
   caller keeps the original bitmap). */
SDL_Surface *tv_ai_scale_2x(SDL_Surface *surface);
/* The same, but through the level-texture model (assets/ai/level-x2.*):
   a general-purpose 2x ESRGAN suits the game's textures better than the
   anime model. Falls back to the anime model when the level model files
   are absent. */
SDL_Surface *tv_ai_scale_level_2x(SDL_Surface *surface);

/* Release the model and the GPU context; called at shutdown. */
void tv_ai_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
