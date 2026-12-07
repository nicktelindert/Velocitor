#ifndef TV_EXPLOSION_FRAMES_H
#define TV_EXPLOSION_FRAMES_H

#include <SDL3/SDL.h>

/* Procedurally generated replacements for the original 64x64 explosion
   sprite animations: three kinds of sixteen frames, returned as RGBA
   surfaces ordered kind * 16 + frame. The caller owns the surfaces. */
enum { TV_EXPLOSION_KINDS = 3, TV_EXPLOSION_FRAMES = 16 };
SDL_Surface **tv_explosion_frames_generate(void);
void tv_explosion_frames_free(SDL_Surface **frames);

#endif
