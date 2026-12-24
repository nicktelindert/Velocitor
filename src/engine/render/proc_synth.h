#ifndef TV_PROC_SYNTH_H
#define TV_PROC_SYNTH_H

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    SDL_Surface *albedo;
    SDL_Surface *normal;
    SDL_Surface *roughness;
    SDL_Surface *height;
} TvProcSynthResult;

/* Returns 1 if procedural terrain synthesis is enabled (default 1; disable with TV_PROC_TEX=0). */
int tv_proc_synth_enabled(void);

/* Synthesizes a deterministic high-resolution (256x256 or 512x512) Albedo + PBR set
   (Normal, Roughness, Height) from a canonical 64x64 RGBA32 tile (64*64*4 bytes) and
   optional native 256x256 RGBA32 source (256*256*4 bytes, NULL if source is 64x64).
   Thread-safe. Caller must free non-NULL surfaces via tv_proc_synth_free(). */
int tv_proc_synth_tile(const unsigned char *rgba64, const unsigned char *rgba256,
                       const char *tile_name, int out_size, TvProcSynthResult *out);

int tv_proc_synth_tile_64(const unsigned char *rgba64, const char *tile_name,
                          int out_size, TvProcSynthResult *out);

/* Synthesizes a high-resolution (256x256 or 512x512) Albedo + PBR set for a
   3D model or tunnel wall texture (side = 64 or 256, RGBA32). Preserves cutout
   alpha cleanly when masked != 0. */
int tv_proc_synth_model_tile(const unsigned char *rgba, int side,
                             const char *resource, int out_size, int masked,
                             TvProcSynthResult *out);

/* Smooth wrap-around bicubic upscaling (64x64 -> 256/512) for sky/cloud textures. */
SDL_Surface *tv_proc_synth_sky_64(const unsigned char *rgba64, int out_size);

void tv_proc_synth_free(TvProcSynthResult *res);

#ifdef __cplusplus
}
#endif

#endif
