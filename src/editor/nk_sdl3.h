#ifndef TV_NK_SDL3_H
#define TV_NK_SDL3_H

#include <SDL3/SDL.h>

#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_STANDARD_IO
#define NK_INCLUDE_STANDARD_VARARGS
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
#define NK_INCLUDE_FONT_BAKING
#define NK_INCLUDE_DEFAULT_FONT
#include "nuklear.h"

typedef struct TvNkSdl3 TvNkSdl3;

TvNkSdl3 *tv_nk_sdl3_init(SDL_Window *window, SDL_Renderer *renderer);
struct nk_context *tv_nk_sdl3_context(TvNkSdl3 *nk);
void tv_nk_sdl3_input_begin(TvNkSdl3 *nk);
int tv_nk_sdl3_handle_event(TvNkSdl3 *nk, const SDL_Event *ev);
void tv_nk_sdl3_input_end(TvNkSdl3 *nk);
void tv_nk_sdl3_render(TvNkSdl3 *nk, SDL_Renderer *renderer);
void tv_nk_sdl3_shutdown(TvNkSdl3 *nk);

#endif
