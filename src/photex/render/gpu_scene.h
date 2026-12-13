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
    float position[3], uv[3];
    Uint8 color[4];
    /* XYZ: smooth world-space normal (all zeros = fallback to flat geometric
       normal); W: precomputed terrain sun visibility [0 = shadow, 1 = sunlit]. */
    float normal_shadow[4];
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

typedef struct {
    SDL_GPUTexture *normal_array;
    SDL_GPUTexture *roughness_array;
    SDL_GPUTexture *height_array;
} TvGpuPbrMaps;

typedef struct {
    float sun_view[4];     /* XYZ: unit sun direction in view space; W: sunlight weight */
    float up_view[4];      /* XYZ: unit world-up in view space; W: 1 outdoor, 0 cave */
    float sky_color[4];    /* RGB: sky hemisphere tint; W: normal Y sign (+1 OpenGL, -1 DirectX) */
    float ground_color[4]; /* RGB: ground hemisphere tint; W: active PBR map mask (1=N, 2=R, 4=H) */
} TvGpuPbrLight;

enum { TV_GPU_MAX_LIGHTS = 16 };

typedef struct {
    float pos_radius[4];      /* XYZ: view-space position; W: falloff radius in tiles */
    float color_intensity[4]; /* RGB: linear light color; W: intensity */
} TvGpuPointLight;

// gpu_scene_constants.h
#define DRAW_POLYGON 0
#define DRAW_TERRAIN 1
#define DRAW_PARTICLE 2
#define DRAW_CLOUD 3
#define DRAW_TERRAIN_ARRAY 4
#define DRAW_POLYGON_ARRAY 5

/* The render preset for the next tv_gpu_scene_create: the MSAA sample count
   and the anisotropy level of the surface sampler (0 = pixel-exact nearest).
   The filtered surface sampling raises quality at every render mode. */
void tv_gpu_scene_preset(int msaa_samples, int anisotropy);
TvGpuScene *tv_gpu_scene_create(SDL_Renderer *renderer);
TvGpuScene *tv_gpu_scene_get(SDL_Renderer *renderer);
void cleanup_scene(TvGpuScene *scene, SDL_GPUShader *vertex, SDL_GPUShader *fragment, SDL_GPUDevice *device);
void tv_gpu_scene_destroy(TvGpuScene *scene);
int tv_gpu_scene_begin(TvGpuScene *scene, int width, int height);
/* Enable AO for this view; begin resets it so other render paths stay unchanged. */
int tv_gpu_scene_ambient_occlusion(TvGpuScene *scene, float focal);
/* Outdoor volume only; begin resets this together with AO. */
int tv_gpu_scene_volumetric_fog(TvGpuScene *scene, float focal, const TvGpuFog *fog);
/* Optional PBR 2D texture arrays and lighting for terrain/tunnel array draws;
   begin resets this together with AO and fog. */
int tv_gpu_scene_pbr(TvGpuScene *scene, const TvGpuPbrMaps *maps, const TvGpuPbrLight *light);
/* Dynamic point lights (explosions, projectiles, ship glow) evaluated on
   terrain, tunnels, and 3D models; begin resets this to zero lights. */
int tv_gpu_scene_lights(TvGpuScene *scene, const TvGpuPointLight *lights, size_t count);
int tv_gpu_scene_polygon(TvGpuScene *scene, SDL_Texture *texture,
                          const TvGpuVertex *vertices, size_t count);
int tv_gpu_scene_polygon_array(TvGpuScene *scene, SDL_GPUTexture *array_texture,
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
int tv_gpu_scene_terrain_tile_array(TvGpuScene *scene, SDL_GPUTexture *array_texture,
                                    unsigned tile, unsigned vertices_per_tile);
int tv_gpu_scene_end(TvGpuScene *scene);
SDL_Texture *tv_gpu_texture_from_surface(SDL_Renderer *renderer, SDL_Surface *surface);
/* The same upload with a CPU Kaiser-windowed sinc mip chain, for the 3D
   geometry textures that sample with the anisotropic surface sampler. */
/* The mip-chain upload: for single images (the cloud deck). The grid atlas
   must NOT use it — mip levels blend across the tile cells. */
SDL_Texture *tv_gpu_texture_from_surface_mips(SDL_Renderer *renderer, SDL_Surface *surface);
/* The base-level upload for the tile-cell grid atlas: no mip chain, so the
   filtered surface sampling cannot bleed across the cells. */
SDL_Texture *tv_gpu_texture_from_surface_flat(SDL_Renderer *renderer, SDL_Surface *surface);

typedef struct {
    int x, y;
    int width, height;
    const unsigned char *blocks;
    size_t size;
} TvGpuBc7Region;

/* Returns 1 if the active GPU renderer supports sampling BC7_RGBA_UNORM textures. */
int tv_gpu_supports_bc7(SDL_Renderer *renderer);

/* Creates a single-mip BC7_RGBA_UNORM GPU texture atlas (width x height, both
   multiples of 4) and packs the given BC7 block regions directly into it. */
SDL_Texture *tv_gpu_texture_from_bc7_atlas(SDL_Renderer *renderer, int width, int height,
                                           const TvGpuBc7Region *regions, size_t region_count);

typedef struct {
    const unsigned char *blocks;
    size_t size;
} TvGpuBc7Layer;

/* Creates a mipmapped BC7_RGBA_UNORM 2D texture array (width x height,
   layer_count slices, mip_levels mips per slice). Caller owns the returned
   SDL_GPUTexture and releases it via SDL_ReleaseGPUTexture(device, tex). */
SDL_GPUTexture *tv_gpu_texture_from_bc7_array(SDL_Renderer *renderer, int width, int height,
                                              int mip_levels,
                                              const TvGpuBc7Layer *layers, size_t layer_count,
                                              SDL_GPUDevice **out_device);

/* Creates a single mipmapped BC7_RGBA_UNORM 2D GPU texture (for 3D model PBR maps). */
SDL_GPUTexture *tv_gpu_texture_from_bc7_2d(SDL_Renderer *renderer, int width, int height,
                                           int mip_levels,
                                           const unsigned char *blocks, size_t size,
                                           SDL_GPUDevice **out_device);

/* Creates an SDL_Texture backed by a mipmapped BC7_RGBA_UNORM 2D GPU texture. */
SDL_Texture *tv_gpu_sdl_texture_from_bc7(SDL_Renderer *renderer, int width, int height,
                                         int mip_levels,
                                         const unsigned char *blocks, size_t size);

/* Attaches optional 2D PBR GPU textures (normal, roughness, height) to an
   SDL_Texture; ownership transfers to the SDL_Texture and releases on destroy. */
void tv_gpu_texture_attach_pbr(SDL_Texture *texture, SDL_GPUDevice *device,
                               SDL_GPUTexture *normal_tex,
                               SDL_GPUTexture *roughness_tex,
                               SDL_GPUTexture *height_tex);

#endif

