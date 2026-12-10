#ifndef TV_GPU_SCENE_H
#define TV_GPU_SCENE_H

#include <SDL3/SDL.h>

typedef struct TvGpuScene TvGpuScene;

typedef struct {
    float position[4];
    float uv[3];
    float color[4];
    float depth_plane[3];
    float view_position[4]; /* Camera XYZ; W: 0 portal, 1 lit outdoor, 2 unlit outdoor. */
} TvGpuVertex;

typedef struct {
    float position[3], uv[2];
    Uint8 color[4];
} TvGpuTerrainVertex;

typedef struct {
    float eye_near[4], yaw_pitch[4], roll_projection[4], dimensions[4];
} TvGpuTerrainCamera;

typedef struct {
    /* XYZ camera/basis vectors; W carries each associated atmosphere parameter. */
    float camera_density[4];
    float right_height[4];
    float up_falloff[4];
    float forward_haze[4];
    float color_distance[4];
    float sky_variation[4];
    float sun[4];
} TvGpuFog;

// gpu_scene_constants.h
#define DRAW_POLYGON 0
#define DRAW_TERRAIN 1
#define DRAW_PARTICLE 2
#define DRAW_CLOUD 3

/* The UI pass renders at 4x the original 320x200 DOS resolution: the
   bitmap sources upscale smoothly (Catmull-Rom) into the target and the
   sharp-bilinear pass scales the rest of the way to the window. */
enum { TV_UI_WIDTH = 1280, TV_UI_HEIGHT = 800 };

/* The render preset for the next tv_gpu_scene_create: the MSAA sample count
   and the anisotropy level that come with the FSR1 frame upscale (1/0 for
   the native resolution path). */
void tv_gpu_scene_preset(int msaa_samples, int anisotropy);
TvGpuScene *tv_gpu_scene_create(SDL_Renderer *renderer);
TvGpuScene *tv_gpu_scene_get(SDL_Renderer *renderer);
void cleanup_scene(TvGpuScene *scene, SDL_GPUShader *vertex, SDL_GPUShader *fragment, SDL_GPUDevice *device);
/* The RCAS sharpness in stops for the FSR1 frame upscale (0 is maximum,
   higher is milder). */
void tv_gpu_scene_sharpness(TvGpuScene *scene, float stops);
/* The output resolution the FSR1 frame upscale targets; 0x0 presents the
   scene 1:1 at its own render size. */
void tv_gpu_scene_output_size(TvGpuScene *scene, int width, int height);
void tv_gpu_scene_destroy(TvGpuScene *scene);
int tv_gpu_scene_begin(TvGpuScene *scene, int width, int height);
/* Enable AO for this view; begin resets it so other render paths stay unchanged. */
int tv_gpu_scene_ambient_occlusion(TvGpuScene *scene, float focal);
/* Outdoor volume only; begin resets this together with AO. */
int tv_gpu_scene_volumetric_fog(TvGpuScene *scene, float focal, const TvGpuFog *fog);
int tv_gpu_scene_polygon(TvGpuScene *scene, SDL_Texture *texture,
                          const TvGpuVertex *vertices, size_t count);
int tv_gpu_scene_particle(TvGpuScene *scene, SDL_Texture *texture,
                          const TvGpuVertex *vertices, size_t count);
/* Queue the static GPU cloud deck for this view, drawn inside the scene pass
   before atmospheric fog without touching the normal or depth-colour targets. */
int tv_gpu_scene_clouds(TvGpuScene *scene, SDL_Texture *texture, const TvGpuTerrainCamera *camera);
int tv_gpu_scene_terrain_upload(TvGpuScene *scene, const TvGpuTerrainVertex *vertices, size_t count);
void tv_gpu_scene_terrain_clear(TvGpuScene *scene);
int tv_gpu_scene_has_terrain(const TvGpuScene *scene);
int tv_gpu_scene_terrain_was_drawn(const TvGpuScene *scene);
int tv_gpu_scene_terrain_camera(TvGpuScene *scene, const TvGpuTerrainCamera *camera);
int tv_gpu_scene_terrain_tile(TvGpuScene *scene, SDL_Texture *texture, unsigned tile, unsigned vertices_per_tile);
int tv_gpu_scene_end(TvGpuScene *scene);
/* Render 2D UI layers into a 320x200 target and present them through the GPU
   sharp-bilinear upscale pass onto destination in the main renderer target. */
/* 4x Catmull-Rom RGBA resample for the UI bitmaps: the 4x UI pass presents
   the result 1:1, with smooth edges instead of blocky nearest steps. */
SDL_Surface *tv_gpu_ui_smooth_4x(SDL_Surface *surface);
int tv_gpu_ui_begin(TvGpuScene *scene);
int tv_gpu_ui_end(TvGpuScene *scene, int output_width, int output_height,
                  const SDL_FRect *destination, int clear_outside);
SDL_Texture *tv_gpu_texture_from_surface(SDL_Renderer *renderer, SDL_Surface *surface);
/* The same upload with a CPU Kaiser-windowed sinc mip chain, for the 3D
   geometry textures that sample with the anisotropic surface sampler. */
SDL_Texture *tv_gpu_texture_from_surface_mips(SDL_Renderer *renderer, SDL_Surface *surface);

#endif

