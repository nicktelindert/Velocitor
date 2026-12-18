#ifndef TV_TEXTURE_WARMUP_H
#define TV_TEXTURE_WARMUP_H
#include "tv_data.h"
#include <SDL3/SDL.h>

typedef struct {
    SDL_Thread *thread;
    SDL_AtomicInt cancel, paused;
    int preset;
    char *path, *overlay;
    TvVoxEntry *levels;
    size_t count;
} TvWarmup;

void tv_warm_start(TvWarmup *job, const TvVox *episode, const char *path,
                   const char *overlay, int preset);
void tv_warm_stop(TvWarmup *job);

static inline int tv_warm_next(TvWarmup *job)
{
    while (SDL_GetAtomicInt(&job->paused) && !SDL_GetAtomicInt(&job->cancel))
        SDL_Delay(10);
    return !SDL_GetAtomicInt(&job->cancel);
}
#endif
