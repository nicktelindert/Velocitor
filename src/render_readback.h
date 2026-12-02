#ifndef TV_RENDER_READBACK_H
#define TV_RENDER_READBACK_H

#include <SDL3/SDL.h>

static inline bool tv_render_read_rgba(SDL_Renderer *renderer, const SDL_Rect *rect,
                                       void *pixels, int pitch)
{
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, rect);
    if (!surface) return false;
    bool ok = SDL_ConvertPixels(surface->w, surface->h, surface->format,
                                surface->pixels, surface->pitch,
                                SDL_PIXELFORMAT_RGBA32, pixels, pitch);
    SDL_DestroySurface(surface);
    return ok;
}

#endif
