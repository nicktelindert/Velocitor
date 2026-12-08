#ifndef TV_EXPLOSION_FRAMES_H
#define TV_EXPLOSION_FRAMES_H

#include <SDL3/SDL.h>

/* Procedurally generated replacements for the original 64x64 explosion
   sprite animations: three kinds of sixteen frames, returned as RGBA
   surfaces ordered kind * 16 + frame. The caller owns the surfaces. */
enum { TV_EXPLOSION_KINDS = 3, TV_EXPLOSION_FRAMES = 16,
       /* Upper bound for the frames array in the effects renderer; the
          Blender-rendered frame sequences may use any count up to this. */
       TV_EXPLOSION_MAX_FRAMES = 128 };
SDL_Surface **tv_explosion_frames_generate(void);
/* The sixteen frames of a single animation kind; the caller owns them. */
SDL_Surface **tv_explosion_frames_generate_kind(int kind);
void tv_explosion_frames_free(SDL_Surface **frames);

#endif
