#ifndef TV_MOVIE_H
#define TV_MOVIE_H

#include <SDL3/SDL.h>

typedef struct TvMovie TvMovie;

TvMovie *tv_movie_load(const char *path, const unsigned char palette[768]);
void tv_movie_free(TvMovie *movie);
size_t tv_movie_frames(const TvMovie *movie);
const unsigned char *tv_movie_audio(const TvMovie *movie, size_t *size);
int tv_movie_frame(TvMovie *movie, size_t frame, unsigned char rgba[320 * 200 * 4]);
int tv_movie_draw(SDL_Renderer *renderer, SDL_Texture *texture);
typedef SDL_Surface *(*TvMovieUpscaleFn)(SDL_Surface *frame);

/* Optional real-time per-frame upscaler (e.g. tv_ai_scale_2x) used by
   tv_movie_play on the active 320x120 video region; pass NULL to disable. */
void tv_movie_set_upscaler(TvMovieUpscaleFn fn);

/* Returns 1 on completion/skip, 2 on window close, 0 on error. */
int tv_movie_play(TvMovie *movie, SDL_Renderer *renderer, int sound, int volume);

#endif
