#include "texture_warmup.h"
#include "terrain_atlas.h"
#include "model_render.h"
#include "tunnel_flight.h"
#include <stdlib.h>

/* Stream the selected episode in campaign order. Only one texture can be
   in flight when foreground loading pauses the queue. No renderer access. */
static int SDLCALL warm_episode(void *data)
{
    TvWarmup *job = data;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    tv_pod_thread_overlay(job->overlay ? job->overlay : "");
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    if (!terrain) return 1;
    for (size_t i = 0; i < job->count && tv_warm_next(job); ++i) {
        const char *level = job->levels[i].level_name;
        TvObjects objects = {0};
        if (!tv_terrain_load_level(job->path, level, terrain)) continue;
        /* Apply the level's sky colors before hashing material palettes. */
        if (tv_warm_next(job) && tv_sky_load_mode(job->path, level, NULL, terrain, job->preset, NULL)) {
            tv_warm_terrain(terrain, job);
            if (tv_warm_next(job) && tv_objects_load(job->path, level, &objects))
                tv_warm_models(terrain, &objects, job);
            if (tv_warm_next(job)) tv_warm_tunnels(terrain, level, job);
        }
        tv_objects_free(&objects);
        tv_terrain_free(terrain);
    }
    free(terrain);
    return 0;
}

void tv_warm_stop(TvWarmup *job)
{
    SDL_SetAtomicInt(&job->cancel, 1);
    if (job->thread) SDL_WaitThread(job->thread, NULL);
    SDL_free(job->path);
    SDL_free(job->overlay);
    SDL_free(job->levels);
    *job = (TvWarmup){0};
}

void tv_warm_start(TvWarmup *job, const TvVox *episode, const char *path,
                   const char *overlay, int preset)
{
    tv_warm_stop(job);
    if (!episode || !episode->entry_count || !path) return;
    job->preset = preset;
    job->path = SDL_strdup(path);
    job->overlay = overlay ? SDL_strdup(overlay) : NULL;
    job->count = episode->entry_count;
    job->levels = SDL_calloc(job->count, sizeof(*job->levels));
    if (job->levels && job->path && (!overlay || job->overlay)) {
        SDL_memcpy(job->levels, episode->entries, job->count * sizeof(*job->levels));
        job->thread = SDL_CreateThread(warm_episode, "episode-textures", job);
    }
    if (!job->thread) tv_warm_stop(job);
}
