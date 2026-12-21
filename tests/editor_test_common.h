#ifndef TV_EDITOR_TEST_COMMON_H
#define TV_EDITOR_TEST_COMMON_H

#include "editor_internal.h"
#include "flight.h"
#include "route.h"
#include "tunnel_flight.h"

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "%s:%d CHECK failed: %s\n", __FILE__, __LINE__, #expr);                          \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

int tv_upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain, const TvTerrainAtlas *atlas)
{
    (void)scene;
    (void)terrain;
    (void)atlas;
    return 1;
}

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    TvEditor *ed;
    TvTerrain *terrain;
    TvMission mission;
    TvObjects objects;
    char dir[128];
} EdTestFixture;

static int ed_fixture_init(EdTestFixture *fx, const char *tag)
{
    memset(fx, 0, sizeof(*fx));
    if (!SDL_Init(SDL_INIT_VIDEO)) return 0;
    if (!SDL_CreateWindowAndRenderer(tag, 1000, 700, SDL_WINDOW_HIDDEN, &fx->window, &fx->renderer))
        return 0;
    snprintf(fx->dir, sizeof(fx->dir), "%s-%llu", tag, (unsigned long long)SDL_GetPerformanceCounter());
    if (!SDL_CreateDirectory(fx->dir)) return 0;
    fx->ed = tv_editor_create(fx->window, fx->renderer, "TV/CDROM.POD", fx->dir);
    fx->terrain = calloc(1, sizeof(*fx->terrain));
    if (!fx->ed || !fx->terrain) return 0;
    fx->terrain->bounded = 1;
    tv_editor_bind_level(fx->ed, fx->terrain, NULL, NULL, &fx->objects, &fx->mission, "ARTIC.LVL", 1);
    tv_editor_step(fx->ed, 0.01, 1000, 700);
    return 1;
}

static void ed_fixture_cleanup(EdTestFixture *fx)
{
    if (!fx) return;
    tv_pod_set_overlay(NULL);
    if (fx->ed) {
        clear_undo(fx->ed);
        tv_editor_destroy(fx->ed);
    }
    if (fx->terrain) {
        tv_terrain_free(fx->terrain);
        free(fx->terrain);
    }
    tv_objects_free(&fx->objects);
    tv_mission_free(&fx->mission);
    if (fx->dir[0]) SDL_RemovePath(fx->dir);
    if (fx->renderer) SDL_DestroyRenderer(fx->renderer);
    if (fx->window) SDL_DestroyWindow(fx->window);
    SDL_Quit();
}

#endif
