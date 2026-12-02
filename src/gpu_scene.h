#ifndef TV_GPU_SCENE_H
#define TV_GPU_SCENE_H

#include <SDL3/SDL.h>

typedef struct TvGpuScene TvGpuScene;

typedef struct {
    float position[4];
    float uv[3];
    float color[4];
    float depth_plane[3];
    float view_position[4];
} TvGpuVertex;

TvGpuScene *tv_gpu_scene_create(SDL_Renderer *renderer);
TvGpuScene *tv_gpu_scene_get(SDL_Renderer *renderer);
void tv_gpu_scene_destroy(TvGpuScene *scene);
int tv_gpu_scene_begin(TvGpuScene *scene, int width, int height);
/* Enable AO for this view; begin resets it so other render paths stay unchanged. */
int tv_gpu_scene_ambient_occlusion(TvGpuScene *scene, float focal);
int tv_gpu_scene_polygon(TvGpuScene *scene, SDL_Texture *texture,
                          const TvGpuVertex *vertices, size_t count);
int tv_gpu_scene_end(TvGpuScene *scene);
SDL_Texture *tv_gpu_texture_from_surface(SDL_Renderer *renderer, SDL_Surface *surface);

#endif
