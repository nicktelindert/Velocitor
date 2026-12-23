#include "gpu_scene.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flight_vert.h"
#include "flight_frag.h"
#include "flight_array_frag.h"
#include "ao_vert.h"
#include "ao_frag.h"
#include "ao_composite_frag.h"
#include "fog_frag.h"
#include "particle_frag.h"
#include "terrain_vert.h"
#include "terrain_frag.h"
#include "terrain_array_frag.h"
#include "cloud_vert.h"
#include "cloud_frag.h"
#include "sky_frag.h"
#include "shadow_vert.h"
#include "shadow_frag.h"
#include "rt_hybrid_frag.h"
#include "rt_composite_frag.h"

/* (The Metal-shader path was removed with the macOS build support; the
    shaders load as SPIR-V on Vulkan only.) */

#define SCENE_PROPERTY "Velocitor.gpu.scene"
#define TEXTURE_OWNER_PROPERTY "Velocitor.gpu.texture_owner"
#define PBR2D_PROPERTY "Velocitor.gpu.pbr2d"

typedef struct {
    SDL_GPUDevice *device;
    SDL_GPUTexture *normal;
    SDL_GPUTexture *roughness;
    SDL_GPUTexture *height;
} Pbr2dAttachment;

typedef struct {
    float cell[2], corner[2];
} CloudVertex;

typedef struct {
    SDL_Texture *texture;
    SDL_GPUTexture *gpu_texture;
    Uint32 first, count;
    int kind;
    int has_alpha;
} Draw;

typedef struct {
    TvGpuPbrLight pbr;
    float light_meta[4]; /* X: active point light count; Y: smooth lighting enabled; Z: 2D model PBR mask */
    TvGpuPointLight lights[TV_GPU_MAX_LIGHTS];
    float shadow_row0[4];
    float shadow_row1[4];
    float shadow_row2[4];
    float shadow_meta[4]; /* X: shadow quality (0/1/2), Y: 1/res, Z: strength, W: rt_mode */
} SceneLightingUniform;

typedef struct {
    SDL_GPUGraphicsPipeline *opaque_pipeline, *pipeline, *flight_array_pipeline;
    SDL_GPUGraphicsPipeline *terrain_pipeline, *terrain_array_pipeline, *cloud_pipeline, *sky_pipeline;
} ScenePipelines;

struct TvGpuScene {
    SDL_Renderer *renderer;
    SDL_GPUDevice *device;
    ScenePipelines main_pass;
    SDL_GPUGraphicsPipeline *ao_pipeline, *composite_pipeline, *fog_pipeline, *cloud_vol_pipeline;
    SDL_GPUGraphicsPipeline *particle_pipeline;
    SDL_GPUGraphicsPipeline *shadow_pipeline, *rt_hybrid_pipeline, *rt_composite_pipeline;
    SDL_GPUSampler *sampler, *linear_sampler, *surface_sampler, *nearest_mip_sampler, *repeat_linear_sampler, *repeat_surface_sampler;
    SDL_GPUTexture *depth, *normal, *material, *ao;
    SDL_GPUTexture *shadow_depth, *rt_refl, *rt_gi;
    SDL_GPUTexture *hf_data, *hf_albedo;
    SDL_GPUTexture *pbr_fallback_normal, *pbr_fallback_roughness, *pbr_fallback_height;
    SDL_GPUTexture *pbr2d_fallback_normal, *pbr2d_fallback_roughness, *pbr2d_fallback_height;
    SDL_Texture *color, *composite, *rt_out, *fogged, *white;
    /* MSAA: the scene renders into multisample targets that resolve into
        the 1x textures; the depth also lands in an R32F colour target so the
        AO and fog passes keep a sampleable depth input. */
    SDL_GPUSampleCount msaa;
    /* The anisotropic filtering level of the surface sampler: a quality
       raiser at every render mode (it resolves the AI 2x texture detail
       into sharper surfaces), with 0 = the pixel-exact nearest sampler. */
    int anisotropy;
    SDL_GPUTexture *color_msaa, *normal_msaa, *depth_color_msaa, *material_msaa, *depth_msaa;
    SDL_GPUTexture *depth_color;
    SDL_GPUBuffer *buffer;
    SDL_GPUBuffer *terrain_buffer, *terrain_index_buffer;
    SDL_GPUTransferBuffer *terrain_index_transfer;
    Uint32 *terrain_indices;
    size_t terrain_index_count, terrain_index_capacity;
    Uint32 terrain_index_buffer_size;
    Uint32 terrain_vertex_count;
    TvGpuTerrainCamera terrain_camera, cloud_camera;
    int terrain_camera_set, terrain_drawn, cloud_camera_set;
    SDL_GPUBuffer *cloud_buffer;
    Uint32 cloud_vertex_count;
    SDL_GPUTransferBuffer *transfer;
    TvGpuVertex *vertices;
    Draw *draws;
    size_t vertex_count, vertex_capacity, draw_count, draw_capacity;
    Uint32 buffer_size;
    int width, height, active;
    int shadow_res, rt_width, rt_height, rt_out_width, rt_out_height;
    int rt_active;
    TvGpuHybridRt rt;
    int sky_active;
    SDL_Texture *sky_texture;
    TvGpuSky sky;
    float ao_focal;
    float fog_focal;
    TvGpuFog fog;
    TvGpuPbrMaps pbr_maps;
    SceneLightingUniform lighting;
};

static int gpu_error(const char *operation)
{
    fprintf(stderr, "%s: %s\n", operation, SDL_GetError());
    return 0;
}

static void SDLCALL release_texture(void *userdata, void *value)
{
    SDL_ReleaseGPUTexture(userdata, value);
}

static void SDLCALL release_pbr2d(void *userdata, void *value)
{
    Pbr2dAttachment *pbr = value;
    (void)userdata;
    if (!pbr) return;
    if (pbr->device) {
        if (pbr->normal) SDL_ReleaseGPUTexture(pbr->device, pbr->normal);
        if (pbr->roughness) SDL_ReleaseGPUTexture(pbr->device, pbr->roughness);
        if (pbr->height) SDL_ReleaseGPUTexture(pbr->device, pbr->height);
    }
    free(pbr);
}

static SDL_Texture *wrap_texture(SDL_Renderer *renderer, SDL_GPUDevice *device,
                                 SDL_GPUTexture *gpu, int width, int height)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Texture *texture = NULL;
    if (props
        && SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32)
        && SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width)
        && SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height)
        && SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, gpu))
        texture = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    if (!texture) {
        SDL_ReleaseGPUTexture(device, gpu);
        return NULL;
    }
    if (!SDL_SetPointerPropertyWithCleanup(SDL_GetTextureProperties(texture),
                                           TEXTURE_OWNER_PROPERTY, gpu, release_texture, device)) {
        /* SDL also invokes release_texture when registration fails. */
        SDL_DestroyTexture(texture);
        return NULL;
    }
    return texture;
}

static SDL_GPUTexture *native_texture(SDL_Texture *texture)
{
    if (!texture) return NULL;
    return SDL_GetPointerProperty(SDL_GetTextureProperties(texture),
                                  SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL);
}

static SDL_GPUTexture *sample_texture(const TvGpuScene *scene, SDL_Texture *texture)
{
    SDL_GPUTexture *gpu = native_texture(texture);
    return gpu ? gpu : native_texture(scene->white);
}

/* The render preset for the next tv_gpu_scene_create: the MSAA sample count
   and the anisotropy level of the surface sampler. The filtered sampling
   (bilinear + anisotropy) is a quality raiser at every render mode — with
   the grid atlas uploaded base-level-only, it resolves the AI 2x texture
   detail into smoother, sharper surfaces without a mip chain bleeding
   across the tile cells; 0 keeps the pixel-exact nearest sampler. */
static struct {
    int msaa_samples, anisotropy;
    int raytracing_mode;
} render_preset;

void tv_gpu_scene_preset(int msaa_samples, int anisotropy)
{
    render_preset.msaa_samples = msaa_samples;
    render_preset.anisotropy = anisotropy;
}

void tv_gpu_scene_set_raytracing(int mode)
{
    render_preset.raytracing_mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
}

int tv_gpu_scene_raytracing(void)
{
    return render_preset.raytracing_mode;
}

int tv_gpu_scene_set_vsync(SDL_Renderer *renderer, SDL_Window *window, int enabled)
{
    if (!renderer) return 0;
    SDL_GPUDevice *device = SDL_GetGPURendererDevice(renderer);
    if (enabled) {
        if (!SDL_SetRenderVSync(renderer, 1)) return 0;
        if (device && window) {
            SDL_SetGPUSwapchainParameters(device, window,
                                          SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                          SDL_GPU_PRESENTMODE_VSYNC);
        }
        return 1;
    }
    if (!SDL_SetRenderVSync(renderer, 0)) return 0;
    if (device && window
        && SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPU_PRESENTMODE_IMMEDIATE)) {
        SDL_SetGPUSwapchainParameters(device, window,
                                      SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                      SDL_GPU_PRESENTMODE_IMMEDIATE);
    }
    return 1;
}

SDL_Texture *tv_gpu_texture_from_surface(SDL_Renderer *renderer, SDL_Surface *surface)
{
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    SDL_GPUTexture *gpu = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    SDL_Surface *rgba = NULL;
    SDL_Texture *texture = NULL;
    size_t bytes;
    if (!scene) return SDL_CreateTextureFromSurface(renderer, surface);
    rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    if (!rgba) goto done;
    bytes = (size_t)rgba->w * rgba->h * 4;
    if (bytes > UINT32_MAX) { SDL_SetError("3D texture exceeds GPU transfer limit"); goto done; }
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = rgba->w, .height = rgba->h,
        .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1
    };
    gpu = SDL_CreateGPUTexture(scene->device, &info);
    SDL_GPUTransferBufferCreateInfo upload = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)bytes
    };
    transfer = SDL_CreateGPUTransferBuffer(scene->device, &upload);
    if (!gpu || !transfer) goto done;
    unsigned char *pixels = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
    if (!pixels) goto done;
    for (int y = 0; y < rgba->h; ++y)
        memcpy(pixels + (size_t)y * rgba->w * 4,
               (unsigned char *)rgba->pixels + (size_t)y * rgba->pitch, (size_t)rgba->w * 4);
    SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) goto done;
    SDL_GPUTextureTransferInfo source = {.transfer_buffer = transfer};
    SDL_GPUTextureRegion destination = {.texture = gpu, .w = rgba->w, .h = rgba->h, .d = 1};
    SDL_UploadToGPUTexture(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);
    int submitted = SDL_SubmitGPUCommandBuffer(commands);
    commands = NULL;
    if (!submitted) goto done;
    texture = wrap_texture(renderer, scene->device, gpu, rgba->w, rgba->h);
    gpu = NULL;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (gpu) SDL_ReleaseGPUTexture(scene->device, gpu);
    SDL_DestroySurface(rgba);
    if (!texture) gpu_error("Cannot upload shared 3D texture");
    return texture;
}

static double bessel_i0(double x)
{
    double sum = 1.0, term = 1.0, half = x * 0.5;
    for (int k = 1; k <= 16; ++k) {
        term *= (half * half) / ((double)k * (double)k);
        sum += term;
        if (term < sum * 1e-15) break;
    }
    return sum;
}

/* Kaiser-windowed sinc weight (support radius 3, beta 4.0) for sharp,
   shimmer-free 3D mipmaps without relying on driver box/bilinear filters. */
static float kaiser_sinc(double x)
{
    const double radius = 3.0, beta = 4.0;
    double ax = fabs(x);
    if (ax >= radius) return 0.0f;
    double px = 3.14159265358979323846 * x;
    double sinc = ax < 1e-8 ? 1.0 : sin(px) / px;
    double window = bessel_i0(beta * sqrt(fmax(0.0, 1.0 - (ax / radius) * (ax / radius))))
                  / bessel_i0(beta);
    return (float)(sinc * window);
}

enum { MIP_TAPS = 12 };

static void build_mip_taps(int src_len, int dst_len, int indices[MIP_TAPS], float weights[MIP_TAPS], int dst)
{
    double scale = (double)src_len / (double)dst_len;
    double center = (dst + 0.5) * scale - 0.5;
    int start = (int)floor(center - 3.0 * scale) + 1;
    float sum = 0.0f;
    for (int t = 0; t < MIP_TAPS; ++t) {
        int s = start + t;
        double dist = (s - center) / scale;
        float w = fabs(dist) < 3.0 ? kaiser_sinc(dist) : 0.0f;
        indices[t] = s < 0 ? 0 : s >= src_len ? src_len - 1 : s;
        weights[t] = w;
        sum += w;
    }
    if (sum > 0.0f) {
        for (int t = 0; t < MIP_TAPS; ++t) weights[t] /= sum;
    } else {
        indices[0] = (int)center < 0 ? 0 : (int)center >= src_len ? src_len - 1 : (int)center;
        weights[0] = 1.0f;
        for (int t = 1; t < MIP_TAPS; ++t) weights[t] = 0.0f;
    }
}

static int downsample_kaiser_rgba(const unsigned char *src, int sw, int sh,
                                  unsigned char *dst, int dw, int dh)
{
    size_t temp_floats = (size_t)dw * (size_t)sh * 4;
    int (*x_idx)[MIP_TAPS] = malloc((size_t)dw * sizeof(*x_idx));
    float (*x_w)[MIP_TAPS] = malloc((size_t)dw * sizeof(*x_w));
    int (*y_idx)[MIP_TAPS] = malloc((size_t)dh * sizeof(*y_idx));
    float (*y_w)[MIP_TAPS] = malloc((size_t)dh * sizeof(*y_w));
    float *temp = malloc(temp_floats * sizeof(*temp));
    if (!x_idx || !x_w || !y_idx || !y_w || !temp) {
        free(x_idx); free(x_w); free(y_idx); free(y_w); free(temp);
        return 0;
    }
    for (int x = 0; x < dw; ++x) build_mip_taps(sw, dw, x_idx[x], x_w[x], x);
    for (int y = 0; y < dh; ++y) build_mip_taps(sh, dh, y_idx[y], y_w[y], y);

    for (int y = 0; y < sh; ++y) {
        const unsigned char *srow = src + (size_t)y * sw * 4;
        float *trow = temp + (size_t)y * dw * 4;
        for (int x = 0; x < dw; ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int t = 0; t < MIP_TAPS; ++t) {
                float w = x_w[x][t];
                if (w == 0.0f) continue;
                const unsigned char *p = srow + (size_t)x_idx[x][t] * 4;
                float pa = p[3] * (1.0f / 255.0f);
                r += w * p[0] * pa;
                g += w * p[1] * pa;
                b += w * p[2] * pa;
                a += w * pa;
            }
            trow[x * 4 + 0] = r;
            trow[x * 4 + 1] = g;
            trow[x * 4 + 2] = b;
            trow[x * 4 + 3] = a;
        }
    }
    for (int y = 0; y < dh; ++y) {
        unsigned char *drow = dst + (size_t)y * dw * 4;
        for (int x = 0; x < dw; ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int t = 0; t < MIP_TAPS; ++t) {
                float w = y_w[y][t];
                if (w == 0.0f) continue;
                const float *p = temp + ((size_t)y_idx[y][t] * dw + x) * 4;
                r += w * p[0];
                g += w * p[1];
                b += w * p[2];
                a += w * p[3];
            }
            float clamped_a = fminf(1.0f, fmaxf(0.0f, a));
            if (clamped_a > 1e-4f) {
                float inv_a = 1.0f / a;
                r = fminf(255.0f, fmaxf(0.0f, r * inv_a));
                g = fminf(255.0f, fmaxf(0.0f, g * inv_a));
                b = fminf(255.0f, fmaxf(0.0f, b * inv_a));
            } else {
                r = g = b = 0.0f;
            }
            drow[x * 4 + 0] = (unsigned char)(r + 0.5f);
            drow[x * 4 + 1] = (unsigned char)(g + 0.5f);
            drow[x * 4 + 2] = (unsigned char)(b + 0.5f);
            drow[x * 4 + 3] = (unsigned char)(clamped_a * 255.0f + 0.5f);
        }
    }
    free(x_idx); free(x_w); free(y_idx); free(y_w); free(temp);
    return 1;
}

/* The same upload with a full CPU Kaiser-windowed sinc mip chain: the 3D
   geometry textures sample with linear filtering and anisotropy, and CPU
   generation avoids driver box-filter blur and COLOR_TARGET usage flags. */
/* The base-level upload for the tile-cell grid atlas: no mip chain. The
   atlas is a grid of independent texture cells (16 columns x fog rows);
   a mip chain would blend across the cell boundaries at distance into a
   smear, so the atlas uploads base-level only and the filtered surface
   sampling (bilinear + anisotropy) stays inside each cell, resolving the
   AI detail into sharper surfaces instead of blurring it. */
SDL_Texture *tv_gpu_texture_from_surface_flat(SDL_Renderer *renderer, SDL_Surface *surface)
{
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    SDL_Surface *rgba = NULL;
    SDL_Texture *texture = NULL;
    SDL_GPUTexture *gpu = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    size_t bytes;
    if (!scene) return SDL_CreateTextureFromSurface(renderer, surface);
    rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    if (!rgba) return NULL;
    bytes = (size_t)rgba->w * rgba->h * 4;
    if (bytes > UINT32_MAX) { SDL_SetError("grid atlas exceeds GPU transfer limit"); goto done; }
    {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = rgba->w, .height = rgba->h,
            .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        gpu = SDL_CreateGPUTexture(scene->device, &info);
    }
    {
        SDL_GPUTransferBufferCreateInfo upload = {
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)bytes
        };
        transfer = SDL_CreateGPUTransferBuffer(scene->device, &upload);
    }
    if (!gpu || !transfer) goto done;
    {
        unsigned char *pixels = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
        if (!pixels) goto done;
        for (int y = 0; y < rgba->h; ++y)
            memcpy(pixels + (size_t)y * rgba->w * 4,
                   (unsigned char *)rgba->pixels + (size_t)y * rgba->pitch, (size_t)rgba->w * 4);
        SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    }
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        SDL_GPUTextureTransferInfo source = {.transfer_buffer = transfer};
        SDL_GPUTextureRegion destination = {
            .texture = gpu, .w = (Uint32)rgba->w, .h = (Uint32)rgba->h, .d = 1
        };
        if (!copy) {
            SDL_CancelGPUCommandBuffer(commands);
            commands = NULL;
            goto done;
        }
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
        SDL_EndGPUCopyPass(copy);
    }
    if (!SDL_SubmitGPUCommandBuffer(commands)) { commands = NULL; goto done; }
    commands = NULL;
    texture = wrap_texture(renderer, scene->device, gpu, rgba->w, rgba->h);
    if (texture) gpu = NULL;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (gpu) SDL_ReleaseGPUTexture(scene->device, gpu);
    SDL_DestroySurface(rgba);
    if (!texture) gpu_error("Cannot upload the grid atlas");
    return texture;
}

int tv_gpu_supports_bc7(SDL_Renderer *renderer)
{
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    if (!scene || !scene->device) return 0;
    return SDL_GPUTextureSupportsFormat(scene->device,
                                        SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM,
                                        SDL_GPU_TEXTURETYPE_2D,
                                        SDL_GPU_TEXTUREUSAGE_SAMPLER) ? 1 : 0;
}

SDL_Texture *tv_gpu_texture_from_bc7_atlas(SDL_Renderer *renderer, int width, int height,
                                           const TvGpuBc7Region *regions, size_t region_count)
{
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    SDL_GPUTexture *gpu = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    SDL_Texture *texture = NULL;
    size_t blocks_x, blocks_y, row_bytes, total_bytes;
    if (!scene || !scene->device || width <= 0 || height <= 0
        || (width & 3) != 0 || (height & 3) != 0) {
        SDL_SetError("Invalid BC7 atlas parameters");
        return NULL;
    }
    if (!tv_gpu_supports_bc7(renderer)) {
        SDL_SetError("GPU device does not support BC7 textures");
        return NULL;
    }
    blocks_x = (size_t)(width / 4);
    blocks_y = (size_t)(height / 4);
    row_bytes = blocks_x * 16u;
    total_bytes = blocks_y * row_bytes;
    if (total_bytes == 0 || total_bytes > UINT32_MAX) {
        SDL_SetError("BC7 atlas exceeds GPU transfer limit");
        return NULL;
    }
    {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D,
            .format = SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)width,
            .height = (Uint32)height,
            .layer_count_or_depth = 1,
            .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        gpu = SDL_CreateGPUTexture(scene->device, &info);
    }
    {
        SDL_GPUTransferBufferCreateInfo upload = {
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
            .size = (Uint32)total_bytes
        };
        transfer = SDL_CreateGPUTransferBuffer(scene->device, &upload);
    }
    if (!gpu || !transfer) goto done;
    {
        unsigned char *mapped = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
        if (!mapped) goto done;
        memset(mapped, 0, total_bytes);
        for (size_t i = 0; i < region_count; ++i) {
            const TvGpuBc7Region *r = &regions[i];
            size_t r_bx, r_by, r_row_bytes, expected;
            if (!r->blocks || r->width <= 0 || r->height <= 0
                || (r->x & 3) != 0 || (r->y & 3) != 0
                || (r->width & 3) != 0 || (r->height & 3) != 0
                || r->x < 0 || r->y < 0
                || r->x + r->width > width || r->y + r->height > height) {
                SDL_UnmapGPUTransferBuffer(scene->device, transfer);
                SDL_SetError("Invalid BC7 atlas tile region");
                goto done;
            }
            r_bx = (size_t)(r->width / 4);
            r_by = (size_t)(r->height / 4);
            r_row_bytes = r_bx * 16u;
            expected = r_by * r_row_bytes;
            if (r->size != expected) {
                SDL_UnmapGPUTransferBuffer(scene->device, transfer);
                SDL_SetError("Mismatched BC7 tile payload size");
                goto done;
            }
            for (size_t ty = 0; ty < r_by; ++ty) {
                unsigned char *dst = mapped
                    + ((size_t)(r->y / 4) + ty) * row_bytes
                    + (size_t)(r->x / 4) * 16u;
                memcpy(dst, r->blocks + ty * r_row_bytes, r_row_bytes);
            }
        }
        SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    }
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        SDL_GPUTextureTransferInfo source = {
            .transfer_buffer = transfer,
            .pixels_per_row = (Uint32)width,
            .rows_per_layer = (Uint32)height
        };
        SDL_GPUTextureRegion destination = {
            .texture = gpu,
            .w = (Uint32)width,
            .h = (Uint32)height,
            .d = 1
        };
        if (!copy) goto done;
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
        SDL_EndGPUCopyPass(copy);
    }
    if (!SDL_SubmitGPUCommandBuffer(commands)) { commands = NULL; goto done; }
    commands = NULL;
    texture = wrap_texture(renderer, scene->device, gpu, width, height);
    if (texture) gpu = NULL;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (gpu) SDL_ReleaseGPUTexture(scene->device, gpu);
    if (!texture) gpu_error("Cannot upload BC7 grid atlas");
    return texture;
}

static size_t bc7_mip_bytes(int width, int height, int level)
{
    int mw = level < 30 ? (width >> level) : 0;
    int mh = level < 30 ? (height >> level) : 0;
    if (mw < 1) mw = 1;
    if (mh < 1) mh = 1;
    return (size_t)((mw + 3) / 4) * (size_t)((mh + 3) / 4) * 16u;
}

SDL_GPUTexture *tv_gpu_texture_from_bc7_array(SDL_Renderer *renderer, int width, int height,
                                              int mip_levels,
                                              const TvGpuBc7Layer *layers, size_t layer_count,
                                              SDL_GPUDevice **out_device)
{
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    SDL_GPUTexture *gpu = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    size_t mip_offsets[16] = {0}, layer_bytes = 0, total_bytes = 0;
    if (out_device) *out_device = NULL;
    if (!scene || !scene->device || !layers || layer_count == 0
        || width <= 0 || height <= 0 || (width & 3) != 0 || (height & 3) != 0
        || mip_levels < 1 || mip_levels > 16) {
        SDL_SetError("Invalid BC7 2D array parameters");
        return NULL;
    }
    if (!tv_gpu_supports_bc7(renderer)) {
        SDL_SetError("GPU device does not support BC7 textures");
        return NULL;
    }
    for (int m = 0; m < mip_levels; ++m) {
        mip_offsets[m] = layer_bytes;
        layer_bytes += bc7_mip_bytes(width, height, m);
    }
    if (layer_bytes == 0 || layer_count > UINT32_MAX / layer_bytes) {
        SDL_SetError("BC7 2D array exceeds GPU transfer limit");
        return NULL;
    }
    total_bytes = layer_bytes * layer_count;
    for (size_t l = 0; l < layer_count; ++l) {
        if (!layers[l].blocks || layers[l].size != layer_bytes) {
            SDL_SetError("Mismatched BC7 2D array layer payload size");
            return NULL;
        }
    }
    {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D_ARRAY,
            .format = SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)width,
            .height = (Uint32)height,
            .layer_count_or_depth = (Uint32)layer_count,
            .num_levels = (Uint32)mip_levels,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        gpu = SDL_CreateGPUTexture(scene->device, &info);
    }
    {
        SDL_GPUTransferBufferCreateInfo upload = {
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
            .size = (Uint32)total_bytes
        };
        transfer = SDL_CreateGPUTransferBuffer(scene->device, &upload);
    }
    if (!gpu || !transfer) goto done;
    {
        unsigned char *mapped = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
        if (!mapped) goto done;
        for (size_t l = 0; l < layer_count; ++l)
            memcpy(mapped + l * layer_bytes, layers[l].blocks, layer_bytes);
        SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    }
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        if (!copy) goto done;
        for (size_t l = 0; l < layer_count; ++l) {
            for (int m = 0; m < mip_levels; ++m) {
                int mw = width >> m;
                int mh = height >> m;
                if (mw < 1) mw = 1;
                if (mh < 1) mh = 1;
                SDL_GPUTextureTransferInfo source = {
                    .transfer_buffer = transfer,
                    .offset = (Uint32)(l * layer_bytes + mip_offsets[m])
                };
                SDL_GPUTextureRegion destination = {
                    .texture = gpu,
                    .mip_level = (Uint32)m,
                    .layer = (Uint32)l,
                    .w = (Uint32)mw,
                    .h = (Uint32)mh,
                    .d = 1
                };
                SDL_UploadToGPUTexture(copy, &source, &destination, false);
            }
        }
        SDL_EndGPUCopyPass(copy);
    }
    if (!SDL_SubmitGPUCommandBuffer(commands)) { commands = NULL; goto done; }
    commands = NULL;
    if (out_device) *out_device = scene->device;
    SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    return gpu;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (gpu) SDL_ReleaseGPUTexture(scene->device, gpu);
    gpu_error("Cannot upload BC7 2D texture array");
    return NULL;
}

SDL_GPUTexture *tv_gpu_texture_from_bc7_2d(SDL_Renderer *renderer, int width, int height,
                                           int mip_levels,
                                           const unsigned char *blocks, size_t size,
                                           SDL_GPUDevice **out_device)
{
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    SDL_GPUTexture *gpu = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    size_t mip_offsets[16] = {0}, total_bytes = 0;
    if (out_device) *out_device = NULL;
    if (!scene || !scene->device || !blocks
        || width <= 0 || height <= 0 || (width & 3) != 0 || (height & 3) != 0
        || mip_levels < 1 || mip_levels > 16 || !tv_gpu_supports_bc7(renderer)) {
        return NULL;
    }
    for (int m = 0; m < mip_levels; ++m) {
        mip_offsets[m] = total_bytes;
        total_bytes += bc7_mip_bytes(width, height, m);
    }
    if (total_bytes == 0 || size != total_bytes) return NULL;
    {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D,
            .format = SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)width, .height = (Uint32)height,
            .layer_count_or_depth = 1, .num_levels = (Uint32)mip_levels,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        gpu = SDL_CreateGPUTexture(scene->device, &info);
    }
    {
        SDL_GPUTransferBufferCreateInfo upload = {
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)total_bytes
        };
        transfer = SDL_CreateGPUTransferBuffer(scene->device, &upload);
    }
    if (!gpu || !transfer) goto fail;
    {
        void *mapped = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
        if (!mapped) goto fail;
        memcpy(mapped, blocks, total_bytes);
        SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    }
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto fail;
    {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        if (!copy) goto fail;
        for (int m = 0; m < mip_levels; ++m) {
            int mw = width >> m, mh = height >> m;
            if (mw < 1) mw = 1;
            if (mh < 1) mh = 1;
            SDL_GPUTextureTransferInfo src = {
                .transfer_buffer = transfer, .offset = (Uint32)mip_offsets[m]
            };
            SDL_GPUTextureRegion dst = {
                .texture = gpu, .mip_level = (Uint32)m, .layer = 0,
                .w = (Uint32)mw, .h = (Uint32)mh, .d = 1
            };
            SDL_UploadToGPUTexture(copy, &src, &dst, false);
        }
        SDL_EndGPUCopyPass(copy);
    }
    if (!SDL_SubmitGPUCommandBuffer(commands)) { commands = NULL; goto fail; }
    SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (out_device) *out_device = scene->device;
    return gpu;
fail:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (gpu) SDL_ReleaseGPUTexture(scene->device, gpu);
    return NULL;
}

SDL_Texture *tv_gpu_sdl_texture_from_bc7(SDL_Renderer *renderer, int width, int height,
                                         int mip_levels,
                                         const unsigned char *blocks, size_t size)
{
    SDL_GPUDevice *device = NULL;
    SDL_GPUTexture *gpu = tv_gpu_texture_from_bc7_2d(renderer, width, height, mip_levels,
                                                     blocks, size, &device);
    if (!gpu) return NULL;
    return wrap_texture(renderer, device, gpu, width, height);
}

void tv_gpu_texture_attach_pbr(SDL_Texture *texture, SDL_GPUDevice *device,
                               SDL_GPUTexture *normal_tex,
                               SDL_GPUTexture *roughness_tex,
                               SDL_GPUTexture *height_tex)
{
    if (!texture || !device || (!normal_tex && !roughness_tex && !height_tex)) {
        if (device) {
            if (normal_tex) SDL_ReleaseGPUTexture(device, normal_tex);
            if (roughness_tex) SDL_ReleaseGPUTexture(device, roughness_tex);
            if (height_tex) SDL_ReleaseGPUTexture(device, height_tex);
        }
        return;
    }
    Pbr2dAttachment *pbr = calloc(1, sizeof(*pbr));
    if (!pbr) {
        if (normal_tex) SDL_ReleaseGPUTexture(device, normal_tex);
        if (roughness_tex) SDL_ReleaseGPUTexture(device, roughness_tex);
        if (height_tex) SDL_ReleaseGPUTexture(device, height_tex);
        return;
    }
    pbr->device = device;
    pbr->normal = normal_tex;
    pbr->roughness = roughness_tex;
    pbr->height = height_tex;
    SDL_SetPointerPropertyWithCleanup(SDL_GetTextureProperties(texture), PBR2D_PROPERTY,
                                      pbr, release_pbr2d, NULL);
}

SDL_Texture *tv_gpu_texture_from_surface_mips(SDL_Renderer *renderer, SDL_Surface *surface)
{
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    SDL_GPUTexture *gpu = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    SDL_Surface *rgba = NULL;
    SDL_Texture *texture = NULL;
    size_t total_bytes = 0, offsets[32];
    int widths[32], heights[32];
    if (!scene) return SDL_CreateTextureFromSurface(renderer, surface);
    rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    if (!rgba) goto done;
    Uint32 levels = 1 + (Uint32)floor(log2((double)SDL_max(rgba->w, rgba->h)));
    if (levels > 32) levels = 32;
    for (Uint32 level = 0; level < levels; ++level) {
        widths[level] = level ? SDL_max(1, widths[level - 1] / 2) : rgba->w;
        heights[level] = level ? SDL_max(1, heights[level - 1] / 2) : rgba->h;
        offsets[level] = total_bytes;
        size_t level_bytes = (size_t)widths[level] * (size_t)heights[level] * 4;
        if (level_bytes > UINT32_MAX - total_bytes) {
            SDL_SetError("3D mipmapped texture exceeds GPU transfer limit");
            goto done;
        }
        total_bytes += level_bytes;
    }
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = rgba->w, .height = rgba->h,
        .layer_count_or_depth = 1, .num_levels = levels, .sample_count = SDL_GPU_SAMPLECOUNT_1
    };
    gpu = SDL_CreateGPUTexture(scene->device, &info);
    SDL_GPUTransferBufferCreateInfo upload = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)total_bytes
    };
    transfer = SDL_CreateGPUTransferBuffer(scene->device, &upload);
    if (!gpu || !transfer) goto done;
    unsigned char *pixels = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
    if (!pixels) goto done;
    for (int y = 0; y < rgba->h; ++y)
        memcpy(pixels + (size_t)y * rgba->w * 4,
               (unsigned char *)rgba->pixels + (size_t)y * rgba->pitch, (size_t)rgba->w * 4);
    for (Uint32 level = 1; level < levels; ++level) {
        if (!downsample_kaiser_rgba(pixels + offsets[level - 1], widths[level - 1], heights[level - 1],
                                    pixels + offsets[level], widths[level], heights[level])) {
            SDL_UnmapGPUTransferBuffer(scene->device, transfer);
            SDL_SetError("Out of memory generating Kaiser mipmaps");
            goto done;
        }
    }
    SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) goto done;
    for (Uint32 level = 0; level < levels; ++level) {
        SDL_GPUTextureTransferInfo source = {
            .transfer_buffer = transfer, .offset = (Uint32)offsets[level]
        };
        SDL_GPUTextureRegion destination = {
            .texture = gpu, .mip_level = level,
            .w = (Uint32)widths[level], .h = (Uint32)heights[level], .d = 1
        };
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
    }
    SDL_EndGPUCopyPass(copy);
    int submitted = SDL_SubmitGPUCommandBuffer(commands);
    commands = NULL;
    if (!submitted) goto done;
    texture = wrap_texture(renderer, scene->device, gpu, rgba->w, rgba->h);
    gpu = NULL;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (gpu) SDL_ReleaseGPUTexture(scene->device, gpu);
    SDL_DestroySurface(rgba);
    if (!texture) gpu_error("Cannot upload shared 3D texture");
    return texture;
}

TvGpuScene *tv_gpu_scene_get(SDL_Renderer *renderer)
{
    return SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SCENE_PROPERTY, NULL);
}

static SDL_GPUShader *create_gpu_shader(SDL_GPUDevice *device, const void *spirv, size_t spirv_size,
                                        SDL_GPUShaderStage stage,
                                        Uint32 samplers, Uint32 uniforms)
{
    SDL_GPUShaderCreateInfo info = {
        .stage = stage, .num_samplers = samplers, .num_uniform_buffers = uniforms,
        .code = (const Uint8 *)spirv,
        .code_size = spirv_size,
        .entrypoint = "main",
        .format = SDL_GPU_SHADERFORMAT_SPIRV
    };
    return SDL_CreateGPUShader(device, &info);
}

static SDL_GPUGraphicsPipeline *postprocess_pipeline_mrt(SDL_GPUDevice *device, const void *code,
                                                          size_t code_size, Uint32 samplers,
                                                          const SDL_GPUTextureFormat *formats,
                                                          Uint32 num_targets)
{
    SDL_GPUShader *vertex = create_gpu_shader(device, tv_ao_vert_shader, sizeof(tv_ao_vert_shader),
                                              SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fragment = create_gpu_shader(device, code, code_size,
                                                SDL_GPU_SHADERSTAGE_FRAGMENT, samplers, 1);
    SDL_GPUGraphicsPipeline *result = NULL;
    if (vertex && fragment && num_targets > 0 && num_targets <= 4) {
        SDL_GPUColorTargetDescription colors[4] = {{0}};
        for (Uint32 i = 0; i < num_targets; ++i) colors[i].format = formats[i];
        SDL_GPUGraphicsPipelineCreateInfo pipeline = {
            .vertex_shader = vertex, .fragment_shader = fragment,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
            .multisample_state = {.sample_count = SDL_GPU_SAMPLECOUNT_1},
            .target_info = {.color_target_descriptions = colors, .num_color_targets = num_targets}
        };
        result = SDL_CreateGPUGraphicsPipeline(device, &pipeline);
    }
    if (vertex) SDL_ReleaseGPUShader(device, vertex);
    if (fragment) SDL_ReleaseGPUShader(device, fragment);
    return result;
}

static SDL_GPUGraphicsPipeline *postprocess_pipeline(SDL_GPUDevice *device, const void *code,
                                                      size_t code_size,
                                                      Uint32 samplers, SDL_GPUTextureFormat format)
{
    return postprocess_pipeline_mrt(device, code, code_size, samplers, &format, 1);
}

static SDL_GPUSampleCount lower_samples(SDL_GPUSampleCount count)
{
    return count == SDL_GPU_SAMPLECOUNT_8 ? SDL_GPU_SAMPLECOUNT_4
         : count == SDL_GPU_SAMPLECOUNT_4 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1;
}

static void release_pipelines(SDL_GPUDevice *device, ScenePipelines *pass)
{
    if (pass->opaque_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pass->opaque_pipeline);
    if (pass->pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pass->pipeline);
    if (pass->flight_array_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pass->flight_array_pipeline);
    if (pass->terrain_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pass->terrain_pipeline);
    if (pass->terrain_array_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pass->terrain_array_pipeline);
    if (pass->cloud_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pass->cloud_pipeline);
    if (pass->sky_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pass->sky_pipeline);
}

/* Replace the complete main pass together. The 1x shadow and particle
   pipelines, uploaded geometry and textures survive an MSAA downgrade. */
static bool configure_pipelines(TvGpuScene *scene, SDL_GPUSampleCount requested)
{
    ScenePipelines next = {0};
    SDL_GPUShader *vertex = NULL, *fragment = NULL, *particle_fragment = NULL;
    vertex = create_gpu_shader(scene->device, tv_flight_vertex_shader, sizeof(tv_flight_vertex_shader),
                               SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    fragment = create_gpu_shader(scene->device, tv_flight_fragment_shader, sizeof(tv_flight_fragment_shader),
                                 SDL_GPU_SHADERSTAGE_FRAGMENT, 5, 1);
    if (!vertex || !fragment) goto fail;
    SDL_GPUVertexBufferDescription buffer = {
        .slot = 0, .pitch = sizeof(TvGpuVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX
    };
    SDL_GPUVertexAttribute attributes[] = {
        {.location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(TvGpuVertex, position)},
        {.location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(TvGpuVertex, uv)},
        {.location = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(TvGpuVertex, color)},
        {.location = 3, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(TvGpuVertex, depth_plane)},
        {.location = 4, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(TvGpuVertex, view_position)}
    };
    /* The third colour target carries the window-space depth (for AO/fog/RT),
       and the fourth carries the PBR view-space normal + roughness for hybrid
       raytracing (SSR + 1-bounce GI). */
    SDL_GPUColorTargetDescription colors[] = {{
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .blend_state = {
            .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
            .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .color_blend_op = SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .alpha_blend_op = SDL_GPU_BLENDOP_ADD, .enable_blend = true
        }
    }, {.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT},
       {.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT},
       {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM}};
    /* Every attachment in the pass must support the same sample count. */
    SDL_GPUSampleCount msaa = requested;
    while (msaa > SDL_GPU_SAMPLECOUNT_1) {
        bool supported = SDL_GPUTextureSupportsSampleCount(scene->device,
                                                           SDL_GPU_TEXTUREFORMAT_D32_FLOAT, msaa);
        for (size_t i = 0; supported && i < SDL_arraysize(colors); ++i)
            supported = SDL_GPUTextureSupportsSampleCount(scene->device, colors[i].format, msaa);
        if (supported) break;
        msaa = lower_samples(msaa);
    }
    SDL_GPUGraphicsPipelineCreateInfo pipeline = {
        .vertex_shader = vertex, .fragment_shader = fragment,
        .vertex_input_state = {&buffer, 1, attributes, SDL_arraysize(attributes)},
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
        .multisample_state = {.sample_count = msaa},
        .depth_stencil_state = {
            .compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL, .enable_depth_test = true,
            .enable_depth_write = true
        },
        .target_info = {colors, SDL_arraysize(colors), SDL_GPU_TEXTUREFORMAT_D32_FLOAT, true}
    };
    next.pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &pipeline);
    /* Some Vulkan backends apply the color blend to the depth and material
       attachments too. Opaque polygons must replace all four outputs. */
    colors[0].blend_state.enable_blend = false;
    next.opaque_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &pipeline);
    colors[0].blend_state.enable_blend = true;
    {
        SDL_GPUShader *array_fragment = create_gpu_shader(scene->device,
            tv_flight_array_frag_shader, sizeof(tv_flight_array_frag_shader),
            SDL_GPU_SHADERSTAGE_FRAGMENT, 5, 1);
        if (!array_fragment) goto fail;
        SDL_GPUGraphicsPipelineCreateInfo array_info = pipeline;
        array_info.fragment_shader = array_fragment;
        next.flight_array_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &array_info);
        SDL_ReleaseGPUShader(scene->device, array_fragment);
    }
    /* Dynamic directional sun shadow map pipeline (depth-only with alpha cutout). */
    if (!scene->shadow_pipeline) {
        SDL_GPUShader *sh_vert = create_gpu_shader(scene->device,
            tv_shadow_vert_shader, sizeof(tv_shadow_vert_shader),
            SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
        SDL_GPUShader *sh_frag = create_gpu_shader(scene->device,
            tv_shadow_frag_shader, sizeof(tv_shadow_frag_shader),
            SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
        if (!sh_vert || !sh_frag) {
            if (sh_vert) SDL_ReleaseGPUShader(scene->device, sh_vert);
            if (sh_frag) SDL_ReleaseGPUShader(scene->device, sh_frag);
            goto fail;
        }
        SDL_GPUGraphicsPipelineCreateInfo sh_info = {
            .vertex_shader = sh_vert, .fragment_shader = sh_frag,
            .vertex_input_state = {&buffer, 1, attributes, SDL_arraysize(attributes)},
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = {
                .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE,
                .enable_depth_bias = true,
                .depth_bias_constant_factor = 1.5f,
                .depth_bias_slope_factor = 2.0f
            },
            .multisample_state = {.sample_count = SDL_GPU_SAMPLECOUNT_1},
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
                .enable_depth_test = true, .enable_depth_write = true
            },
            .target_info = {NULL, 0, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, true}
        };
        scene->shadow_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &sh_info);
        SDL_ReleaseGPUShader(scene->device, sh_vert);
        SDL_ReleaseGPUShader(scene->device, sh_frag);
    }
    /* Particles always draw after AO and fog into the 1x target, sampling
       depth_color so both native and MSAA presets produce identical shots. */
    if (!scene->particle_pipeline) {
        particle_fragment = create_gpu_shader(scene->device, tv_particle_frag_shader,
            sizeof(tv_particle_frag_shader), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0);
        if (!particle_fragment) goto fail;
        SDL_GPUGraphicsPipelineCreateInfo particle_info = pipeline;
        particle_info.fragment_shader = particle_fragment;
        particle_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        particle_info.depth_stencil_state = (SDL_GPUDepthStencilState){0};
        particle_info.target_info = (SDL_GPUGraphicsPipelineTargetInfo){
            .color_target_descriptions = colors, .num_color_targets = 1
        };
        scene->particle_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &particle_info);
    }
    SDL_ReleaseGPUShader(scene->device, vertex); vertex = NULL;
    SDL_ReleaseGPUShader(scene->device, fragment); fragment = NULL;
    if (particle_fragment) SDL_ReleaseGPUShader(scene->device, particle_fragment);
    vertex = create_gpu_shader(scene->device, tv_terrain_vert_shader, sizeof(tv_terrain_vert_shader),
                               SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    fragment = create_gpu_shader(scene->device, tv_terrain_frag_shader, sizeof(tv_terrain_frag_shader),
                                 SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    if (!vertex || !fragment) goto fail;
    SDL_GPUVertexBufferDescription terrain_buffer = {
        .slot = 0, .pitch = sizeof(TvGpuTerrainVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX
    };
    SDL_GPUVertexAttribute terrain_attributes[] = {
        {.location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(TvGpuTerrainVertex, position)},
        {.location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(TvGpuTerrainVertex, uv)},
        {.location = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, .offset = offsetof(TvGpuTerrainVertex, color)},
        {.location = 3, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(TvGpuTerrainVertex, normal_shadow)}
    };
    pipeline.vertex_shader = vertex;
    pipeline.fragment_shader = fragment;
    pipeline.vertex_input_state = (SDL_GPUVertexInputState){&terrain_buffer, 1, terrain_attributes, SDL_arraysize(terrain_attributes)};
    pipeline.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    pipeline.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    next.terrain_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &pipeline);
    {
        SDL_GPUShader *array_fragment = create_gpu_shader(scene->device,
            tv_terrain_array_frag_shader, sizeof(tv_terrain_array_frag_shader),
            SDL_GPU_SHADERSTAGE_FRAGMENT, 5, 1);
        if (!array_fragment) goto fail;
        SDL_GPUGraphicsPipelineCreateInfo array_info = pipeline;
        array_info.fragment_shader = array_fragment;
        next.terrain_array_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &array_info);
        SDL_ReleaseGPUShader(scene->device, array_fragment);
    }
    pipeline.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    SDL_ReleaseGPUShader(scene->device, vertex); vertex = NULL;
    SDL_ReleaseGPUShader(scene->device, fragment); fragment = NULL;
    /* Cloud deck pipeline: draws inside the scene pass before fog with write
       masks disabled on the normal, depth-colour and material targets. */
    vertex = create_gpu_shader(scene->device, tv_cloud_vert_shader, sizeof(tv_cloud_vert_shader),
                               SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    fragment = create_gpu_shader(scene->device, tv_cloud_frag_shader, sizeof(tv_cloud_frag_shader),
                                 SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    if (!vertex || !fragment) goto fail;
    {
        SDL_GPUVertexBufferDescription cloud_buffer = {
            .slot = 0, .pitch = sizeof(CloudVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX
        };
        SDL_GPUVertexAttribute cloud_attributes[] = {
            {.location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(CloudVertex, cell)},
            {.location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(CloudVertex, corner)}
        };
        SDL_GPUColorTargetDescription cloud_colors[4] = {colors[0], colors[1], colors[2], colors[3]};
        cloud_colors[1].blend_state.enable_color_write_mask = true;
        cloud_colors[1].blend_state.color_write_mask = 0;
        cloud_colors[2].blend_state.enable_color_write_mask = true;
        cloud_colors[2].blend_state.color_write_mask = 0;
        cloud_colors[3].blend_state.enable_color_write_mask = true;
        cloud_colors[3].blend_state.color_write_mask = 0;
        SDL_GPUGraphicsPipelineCreateInfo cloud_info = pipeline;
        cloud_info.vertex_shader = vertex;
        cloud_info.fragment_shader = fragment;
        cloud_info.vertex_input_state = (SDL_GPUVertexInputState){
            &cloud_buffer, 1, cloud_attributes, SDL_arraysize(cloud_attributes)
        };
        cloud_info.depth_stencil_state.enable_depth_write = false;
        cloud_info.target_info.color_target_descriptions = cloud_colors;
        next.cloud_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &cloud_info);
    }
    SDL_ReleaseGPUShader(scene->device, vertex); vertex = NULL;
    SDL_ReleaseGPUShader(scene->device, fragment); fragment = NULL;
    /* 3D perspective sky & cloud deck pipeline: runs inside the main MSAA
       scene pass before terrain/models, writing only to color target 0 while
       keeping depth, normal and material targets untouched as background. */
    {
        SDL_GPUShader *sky_vert = create_gpu_shader(scene->device,
            tv_ao_vert_shader, sizeof(tv_ao_vert_shader),
            SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
        SDL_GPUShader *sky_frag = create_gpu_shader(scene->device,
            tv_sky_frag_shader, sizeof(tv_sky_frag_shader),
            SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
        if (!sky_vert || !sky_frag) {
            if (sky_vert) SDL_ReleaseGPUShader(scene->device, sky_vert);
            if (sky_frag) SDL_ReleaseGPUShader(scene->device, sky_frag);
            goto fail;
        }
        SDL_GPUColorTargetDescription sky_colors[4] = {colors[0], colors[1], colors[2], colors[3]};
        sky_colors[0].blend_state = (SDL_GPUColorTargetBlendState){0};
        sky_colors[1].blend_state.enable_color_write_mask = true;
        sky_colors[1].blend_state.color_write_mask = 0;
        sky_colors[2].blend_state.enable_color_write_mask = true;
        sky_colors[2].blend_state.color_write_mask = 0;
        sky_colors[3].blend_state.enable_color_write_mask = true;
        sky_colors[3].blend_state.color_write_mask = 0;
        SDL_GPUGraphicsPipelineCreateInfo sky_info = {
            .vertex_shader = sky_vert, .fragment_shader = sky_frag,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
            .multisample_state = {.sample_count = msaa},
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_EQUAL,
                .enable_depth_test = true,
                .enable_depth_write = false
            },
            .target_info = {sky_colors, SDL_arraysize(sky_colors), SDL_GPU_TEXTUREFORMAT_D32_FLOAT, true}
        };
        next.sky_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &sky_info);
        SDL_ReleaseGPUShader(scene->device, sky_vert);
        SDL_ReleaseGPUShader(scene->device, sky_frag);
    }
    if (!next.pipeline || !next.opaque_pipeline || !next.flight_array_pipeline
        || !next.terrain_pipeline || !next.terrain_array_pipeline || !next.cloud_pipeline
        || !next.sky_pipeline || !scene->particle_pipeline || !scene->shadow_pipeline) goto fail;
    release_pipelines(scene->device, &scene->main_pass);
    scene->main_pass = next;
    scene->msaa = msaa;
    fprintf(stderr, "3D MSAA: requested %dx, using %dx\n", 1 << requested, 1 << msaa);
    return true;
fail:
    cleanup_scene(scene, vertex, fragment, scene->device);
    release_pipelines(scene->device, &next);
    return false;
}

TvGpuScene *tv_gpu_scene_create(SDL_Renderer *renderer)
{
    TvGpuScene *scene = calloc(1, sizeof(*scene));
    if (!scene) { SDL_SetError("Cannot allocate 3D renderer"); goto fail; }
    scene->renderer = renderer;
    scene->device = SDL_GetGPURendererDevice(renderer);
    if (!scene->device) goto fail;
    /* SDL's GPU renderer overrides the device default to one frame.
       Restore two once at scene startup, as changing this drains the queue. */
    if (!SDL_SetGPUAllowedFramesInFlight(scene->device, 2)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Cannot enable two frames in flight: %s", SDL_GetError());
    }
    if (!configure_pipelines(scene, render_preset.msaa_samples)) goto fail;
    int anisotropy = render_preset.anisotropy;
    scene->anisotropy = anisotropy;
    SDL_GPUSamplerCreateInfo sampler = {
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE
    };
    scene->sampler = SDL_CreateGPUSampler(scene->device, &sampler);
    SDL_GPUSamplerCreateInfo linear_info = sampler;
    linear_info.min_filter = SDL_GPU_FILTER_LINEAR;
    linear_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    scene->linear_sampler = SDL_CreateGPUSampler(scene->device, &linear_info);
    /* The surface sampler for the 3D geometry textures: trilinear with
       full mipmap range and anisotropic filtering, per the render preset. */
    SDL_GPUSamplerCreateInfo surface_info = sampler;
    surface_info.min_filter = SDL_GPU_FILTER_LINEAR;
    surface_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    surface_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    surface_info.min_lod = 0.0f;
    surface_info.max_lod = 1000.0f;
    surface_info.enable_anisotropy = anisotropy > 0;
    surface_info.max_anisotropy = (float)anisotropy;
    scene->surface_sampler = SDL_CreateGPUSampler(scene->device, &surface_info);
    if (!scene->surface_sampler) {
        /* The device may not expose the anisotropy feature; trilinear alone
           still beats nearest for the 3D surfaces. */
        fprintf(stderr, "anisotropic filtering %dx failed: %s\n", anisotropy, SDL_GetError());
        surface_info.enable_anisotropy = false;
        scene->surface_sampler = SDL_CreateGPUSampler(scene->device, &surface_info);
    }
    /* Nearest sampler with full mip range for crisp retro terrain without
       distant texture-cache thrashing. */
    SDL_GPUSamplerCreateInfo nearest_mip = sampler;
    nearest_mip.min_lod = 0.0f;
    nearest_mip.max_lod = 1000.0f;
    scene->nearest_mip_sampler = SDL_CreateGPUSampler(scene->device, &nearest_mip);
    /* Periodic bilinear sampler for the 256x256 terrain heightfield & albedo maps. */
    SDL_GPUSamplerCreateInfo repeat_linear = linear_info;
    repeat_linear.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    repeat_linear.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    repeat_linear.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    scene->repeat_linear_sampler = SDL_CreateGPUSampler(scene->device, &repeat_linear);
    /* Periodic trilinear/anisotropic sampler for the 3D perspective sky/cloud plane. */
    SDL_GPUSamplerCreateInfo repeat_surface = surface_info;
    repeat_surface.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    repeat_surface.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    repeat_surface.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    scene->repeat_surface_sampler = SDL_CreateGPUSampler(scene->device, &repeat_surface);
    if (!scene->repeat_surface_sampler && repeat_surface.enable_anisotropy) {
        repeat_surface.enable_anisotropy = false;
        scene->repeat_surface_sampler = SDL_CreateGPUSampler(scene->device, &repeat_surface);
    }
    scene->ao_pipeline = postprocess_pipeline(scene->device, tv_ao_frag_shader,
        sizeof(tv_ao_frag_shader), 2, SDL_GPU_TEXTUREFORMAT_R8_UNORM);
    scene->composite_pipeline = postprocess_pipeline(scene->device, tv_ao_composite_frag_shader,
        sizeof(tv_ao_composite_frag_shader), 4, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->fog_pipeline = postprocess_pipeline(scene->device, tv_fog_frag_shader,
        sizeof(tv_fog_frag_shader), 3, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    {
        SDL_GPUShader *cv_vert = create_gpu_shader(scene->device,
            tv_ao_vert_shader, sizeof(tv_ao_vert_shader),
            SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
        SDL_GPUShader *cv_frag = create_gpu_shader(scene->device,
            tv_sky_frag_shader, sizeof(tv_sky_frag_shader),
            SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
        if (cv_vert && cv_frag) {
            SDL_GPUColorTargetDescription cv_color = {
                .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                .blend_state = {
                    .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                    .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                    .color_blend_op = SDL_GPU_BLENDOP_ADD,
                    .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                    .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                    .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
                    .enable_blend = true
                }
            };
            SDL_GPUGraphicsPipelineCreateInfo cv_info = {
                .vertex_shader = cv_vert, .fragment_shader = cv_frag,
                .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
                .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
                .multisample_state = {.sample_count = SDL_GPU_SAMPLECOUNT_1},
                .target_info = {&cv_color, 1, SDL_GPU_TEXTUREFORMAT_INVALID, false}
            };
            scene->cloud_vol_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &cv_info);
        }
        if (cv_vert) SDL_ReleaseGPUShader(scene->device, cv_vert);
        if (cv_frag) SDL_ReleaseGPUShader(scene->device, cv_frag);
    }
    {
        SDL_GPUTextureFormat rt_formats[2] = {
            SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
        };
        scene->rt_hybrid_pipeline = postprocess_pipeline_mrt(scene->device,
            tv_rt_hybrid_frag_shader, sizeof(tv_rt_hybrid_frag_shader), 6, rt_formats, 2);
    }
    scene->rt_composite_pipeline = postprocess_pipeline(scene->device,
        tv_rt_composite_frag_shader, sizeof(tv_rt_composite_frag_shader),
        6, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    if (!scene->rt_hybrid_pipeline || !scene->rt_composite_pipeline
        || !scene->sampler || !scene->linear_sampler
        || !scene->surface_sampler || !scene->nearest_mip_sampler
        || !scene->repeat_linear_sampler || !scene->repeat_surface_sampler
        || !scene->ao_pipeline || !scene->composite_pipeline
        || !scene->fog_pipeline || !scene->cloud_vol_pipeline
        || !SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SCENE_PROPERTY, scene)) goto fail;
    SDL_Surface *white = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    if (!white) goto fail;
    memset(white->pixels, 255, 4);
    scene->white = tv_gpu_texture_from_surface(renderer, white);
    SDL_DestroySurface(white);
    if (!scene->white || !SDL_SetTextureBlendMode(scene->white, SDL_BLENDMODE_NONE)) goto fail;
    /* 1x1x1 neutral fallback 2D arrays bound when optional PBR maps are absent. */
    {
        static const Uint8 fallback_pixels[3][4] = {
            {128, 128, 255, 255}, /* flat normal (0, 0, 1) */
            {217, 217, 217, 255}, /* default matte roughness ~0.85 */
            {128, 128, 128, 255}  /* mid flat height 0.5 */
        };
        SDL_GPUTexture **targets[3] = {
            &scene->pbr_fallback_normal,
            &scene->pbr_fallback_roughness,
            &scene->pbr_fallback_height
        };
        SDL_GPUTexture **targets2d[3] = {
            &scene->pbr2d_fallback_normal,
            &scene->pbr2d_fallback_roughness,
            &scene->pbr2d_fallback_height
        };
        SDL_GPUTextureCreateInfo tex_info = {
            .type = SDL_GPU_TEXTURETYPE_2D_ARRAY,
            .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = 1, .height = 1, .layer_count_or_depth = 1, .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        SDL_GPUTextureCreateInfo tex2d_info = tex_info;
        tex2d_info.type = SDL_GPU_TEXTURETYPE_2D;
        SDL_GPUTransferBufferCreateInfo tb_info = {
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = sizeof(fallback_pixels)
        };
        SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(scene->device, &tb_info);
        if (!tb) goto fail;
        void *mapped = SDL_MapGPUTransferBuffer(scene->device, tb, false);
        if (!mapped) {
            SDL_ReleaseGPUTransferBuffer(scene->device, tb);
            goto fail;
        }
        memcpy(mapped, fallback_pixels, sizeof(fallback_pixels));
        SDL_UnmapGPUTransferBuffer(scene->device, tb);
        for (int k = 0; k < 3; ++k) {
            *targets[k] = SDL_CreateGPUTexture(scene->device, &tex_info);
            *targets2d[k] = SDL_CreateGPUTexture(scene->device, &tex2d_info);
            if (!*targets[k] || !*targets2d[k]) {
                SDL_ReleaseGPUTransferBuffer(scene->device, tb);
                goto fail;
            }
        }
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(scene->device);
        if (!cmd) {
            SDL_ReleaseGPUTransferBuffer(scene->device, tb);
            goto fail;
        }
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        if (!copy) {
            SDL_CancelGPUCommandBuffer(cmd);
            SDL_ReleaseGPUTransferBuffer(scene->device, tb);
            goto fail;
        }
        for (int k = 0; k < 3; ++k) {
            SDL_GPUTextureTransferInfo src = {
                .transfer_buffer = tb, .offset = (Uint32)(k * 4),
                .pixels_per_row = 1, .rows_per_layer = 1
            };
            SDL_GPUTextureRegion dst = {
                .texture = *targets[k], .mip_level = 0, .layer = 0, .w = 1, .h = 1, .d = 1
            };
            SDL_UploadToGPUTexture(copy, &src, &dst, false);
            dst.texture = *targets2d[k];
            SDL_UploadToGPUTexture(copy, &src, &dst, false);
        }
        SDL_EndGPUCopyPass(copy);
        if (!SDL_SubmitGPUCommandBuffer(cmd)) {
            SDL_ReleaseGPUTransferBuffer(scene->device, tb);
            goto fail;
        }
        SDL_ReleaseGPUTransferBuffer(scene->device, tb);
    }
    return scene;
fail:
    gpu_error("Cannot create native 3D renderer");
    tv_gpu_scene_destroy(scene);
    return NULL;
}

void cleanup_scene(TvGpuScene *scene, SDL_GPUShader *vertex, SDL_GPUShader *fragment, SDL_GPUDevice *device) {
    if (scene && scene->device) {
        if (vertex) SDL_ReleaseGPUShader(device, vertex);
        if (fragment) SDL_ReleaseGPUShader(device, fragment);
    }
}

static void release_msaa_targets(TvGpuScene *scene)
{
    if (scene->color_msaa) SDL_ReleaseGPUTexture(scene->device, scene->color_msaa);
    if (scene->normal_msaa) SDL_ReleaseGPUTexture(scene->device, scene->normal_msaa);
    if (scene->depth_color_msaa) SDL_ReleaseGPUTexture(scene->device, scene->depth_color_msaa);
    if (scene->material_msaa) SDL_ReleaseGPUTexture(scene->device, scene->material_msaa);
    if (scene->depth_msaa) SDL_ReleaseGPUTexture(scene->device, scene->depth_msaa);
    scene->color_msaa = scene->normal_msaa = scene->depth_color_msaa = NULL;
    scene->material_msaa = scene->depth_msaa = NULL;
}

static bool allocate_msaa_targets(TvGpuScene *scene, int width, int height)
{
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, .width = width, .height = height,
        .layer_count_or_depth = 1, .num_levels = 1, .sample_count = scene->msaa
    };
    scene->color_msaa = SDL_CreateGPUTexture(scene->device, &info);
    if (!scene->color_msaa) return false;
    scene->material_msaa = SDL_CreateGPUTexture(scene->device, &info);
    if (!scene->material_msaa) return false;
    info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    scene->normal_msaa = SDL_CreateGPUTexture(scene->device, &info);
    if (!scene->normal_msaa) return false;
    info.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    scene->depth_color_msaa = SDL_CreateGPUTexture(scene->device, &info);
    if (!scene->depth_color_msaa) return false;
    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    scene->depth_msaa = SDL_CreateGPUTexture(scene->device, &info);
    return scene->depth_msaa != NULL;
}

static void release_scene_targets(TvGpuScene *scene)
{
    release_msaa_targets(scene);
    SDL_DestroyTexture(scene->color);
    SDL_DestroyTexture(scene->composite);
    SDL_DestroyTexture(scene->fogged);
    if (scene->depth) SDL_ReleaseGPUTexture(scene->device, scene->depth);
    if (scene->normal) SDL_ReleaseGPUTexture(scene->device, scene->normal);
    if (scene->material) SDL_ReleaseGPUTexture(scene->device, scene->material);
    if (scene->ao) SDL_ReleaseGPUTexture(scene->device, scene->ao);
    if (scene->depth_color) SDL_ReleaseGPUTexture(scene->device, scene->depth_color);
    scene->color = scene->composite = scene->fogged = NULL;
    scene->depth = scene->normal = scene->material = scene->ao = scene->depth_color = NULL;
    scene->width = scene->height = 0;
}

void tv_gpu_scene_destroy(TvGpuScene *scene)
{
    if (!scene) return;
    if (scene->renderer) SDL_FlushRenderer(scene->renderer);
    if (tv_gpu_scene_get(scene->renderer) == scene)
        SDL_ClearProperty(SDL_GetRendererProperties(scene->renderer), SCENE_PROPERTY);
    release_scene_targets(scene);
    SDL_DestroyTexture(scene->rt_out);
    SDL_DestroyTexture(scene->white);
    if (scene->shadow_depth) SDL_ReleaseGPUTexture(scene->device, scene->shadow_depth);
    if (scene->rt_refl) SDL_ReleaseGPUTexture(scene->device, scene->rt_refl);
    if (scene->rt_gi) SDL_ReleaseGPUTexture(scene->device, scene->rt_gi);
    if (scene->pbr_fallback_normal) SDL_ReleaseGPUTexture(scene->device, scene->pbr_fallback_normal);
    if (scene->pbr_fallback_roughness) SDL_ReleaseGPUTexture(scene->device, scene->pbr_fallback_roughness);
    if (scene->pbr_fallback_height) SDL_ReleaseGPUTexture(scene->device, scene->pbr_fallback_height);
    if (scene->pbr2d_fallback_normal) SDL_ReleaseGPUTexture(scene->device, scene->pbr2d_fallback_normal);
    if (scene->pbr2d_fallback_roughness) SDL_ReleaseGPUTexture(scene->device, scene->pbr2d_fallback_roughness);
    if (scene->pbr2d_fallback_height) SDL_ReleaseGPUTexture(scene->device, scene->pbr2d_fallback_height);
    if (scene->buffer) SDL_ReleaseGPUBuffer(scene->device, scene->buffer);
    if (scene->terrain_index_buffer) SDL_ReleaseGPUBuffer(scene->device, scene->terrain_index_buffer);
    if (scene->terrain_index_transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->terrain_index_transfer);
    if (scene->cloud_buffer) SDL_ReleaseGPUBuffer(scene->device, scene->cloud_buffer);
    tv_gpu_scene_terrain_clear(scene);
    if (scene->transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->transfer);
    if (scene->sampler) SDL_ReleaseGPUSampler(scene->device, scene->sampler);
    if (scene->linear_sampler) SDL_ReleaseGPUSampler(scene->device, scene->linear_sampler);
    if (scene->surface_sampler) SDL_ReleaseGPUSampler(scene->device, scene->surface_sampler);
    if (scene->nearest_mip_sampler) SDL_ReleaseGPUSampler(scene->device, scene->nearest_mip_sampler);
    if (scene->repeat_linear_sampler) SDL_ReleaseGPUSampler(scene->device, scene->repeat_linear_sampler);
    if (scene->repeat_surface_sampler) SDL_ReleaseGPUSampler(scene->device, scene->repeat_surface_sampler);
    release_pipelines(scene->device, &scene->main_pass);
    if (scene->particle_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->particle_pipeline);
    if (scene->shadow_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->shadow_pipeline);
    if (scene->rt_hybrid_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->rt_hybrid_pipeline);
    if (scene->rt_composite_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->rt_composite_pipeline);
    if (scene->ao_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->ao_pipeline);
    if (scene->composite_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->composite_pipeline);
    if (scene->fog_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->fog_pipeline);
    if (scene->cloud_vol_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->cloud_vol_pipeline);
    free(scene->terrain_indices);
    free(scene->vertices);
    free(scene->draws);
    free(scene);
}

int tv_gpu_scene_begin(TvGpuScene *scene, int width, int height)
{
    if (scene->active || width <= 0 || height <= 0) {
        SDL_SetError("Invalid 3D scene dimensions or nested scene");
        return gpu_error("Cannot begin 3D scene");
    }
    if (width != scene->width || height != scene->height) {
        /* Retire the old targets before allocating the new set. At 8x the
           multisample attachments alone take 192 bytes per pixel. */
        if (scene->width) {
            bool growing = (Uint64)width * height > (Uint64)scene->width * scene->height;
            if (!SDL_FlushRenderer(scene->renderer)) return gpu_error("Cannot flush before resize");
            release_scene_targets(scene);
            if (growing && scene->msaa > SDL_GPU_SAMPLECOUNT_1 && !SDL_WaitForGPUIdle(scene->device))
                return gpu_error("Cannot wait for GPU during resize");
        }
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
            .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = width, .height = height, .layer_count_or_depth = 1, .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        SDL_GPUTexture *depth = SDL_CreateGPUTexture(scene->device, &info);
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        SDL_GPUTexture *gpu = SDL_CreateGPUTexture(scene->device, &info);
        SDL_Texture *color = gpu ? wrap_texture(scene->renderer, scene->device, gpu, width, height) : NULL;
        gpu = SDL_CreateGPUTexture(scene->device, &info);
        SDL_Texture *composite = gpu ? wrap_texture(scene->renderer, scene->device, gpu, width, height) : NULL;
        gpu = SDL_CreateGPUTexture(scene->device, &info);
        SDL_Texture *fogged = gpu ? wrap_texture(scene->renderer, scene->device, gpu, width, height) : NULL;
        info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        SDL_GPUTexture *normal = SDL_CreateGPUTexture(scene->device, &info);
        /* The sampleable depth copy: the AO, fog and RT passes read the window
           depth from this colour target. */
        info.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
        SDL_GPUTexture *depth_color = SDL_CreateGPUTexture(scene->device, &info);
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        SDL_GPUTexture *material = SDL_CreateGPUTexture(scene->device, &info);
        info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        info.width = (width + 1) / 2; info.height = (height + 1) / 2;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        SDL_GPUTexture *ao = SDL_CreateGPUTexture(scene->device, &info);
        if (!depth || !color || !composite || !fogged || !normal || !ao || !depth_color || !material
            || !SDL_SetTextureBlendMode(color, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(color, SDL_SCALEMODE_NEAREST)
            || !SDL_SetTextureBlendMode(composite, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(composite, SDL_SCALEMODE_NEAREST)
            || !SDL_SetTextureBlendMode(fogged, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(fogged, SDL_SCALEMODE_NEAREST)) {
            fprintf(stderr, "Cannot resize 3D targets to %dx%d at %dx MSAA: %s\n",
                    width, height, 1 << scene->msaa, SDL_GetError());
            if (depth) SDL_ReleaseGPUTexture(scene->device, depth);
            if (normal) SDL_ReleaseGPUTexture(scene->device, normal);
            if (material) SDL_ReleaseGPUTexture(scene->device, material);
            if (ao) SDL_ReleaseGPUTexture(scene->device, ao);
            if (depth_color) SDL_ReleaseGPUTexture(scene->device, depth_color);
            SDL_DestroyTexture(color);
            SDL_DestroyTexture(composite);
            SDL_DestroyTexture(fogged);
            return 0;
        }
        scene->color = color;
        scene->composite = composite;
        scene->fogged = fogged;
        scene->depth = depth;
        scene->normal = normal;
        scene->material = material;
        scene->ao = ao;
        scene->depth_color = depth_color;
        /* Keep the required 1x targets and retry only the optional attachments.
           The lower setting sticks for this scene, leaving the saved preset intact. */
        while (scene->msaa > SDL_GPU_SAMPLECOUNT_1 && !allocate_msaa_targets(scene, width, height)) {
            fprintf(stderr, "Cannot allocate %dx MSAA at %dx%d: %s. Reducing MSAA.\n",
                    1 << scene->msaa, width, height, SDL_GetError());
            release_msaa_targets(scene);
            if (!SDL_WaitForGPUIdle(scene->device)
                || !configure_pipelines(scene, lower_samples(scene->msaa))) {
                release_scene_targets(scene);
                return gpu_error("Cannot reduce MSAA");
            }
        }
        scene->width = width; scene->height = height;
    }
    scene->vertex_count = scene->draw_count = 0;
    scene->terrain_index_count = 0;
    scene->terrain_camera_set = 0;
    scene->terrain_drawn = 0;
    scene->cloud_camera_set = 0;
    scene->ao_focal = 0;
    scene->fog_focal = 0;
    scene->rt_active = 0;
    memset(&scene->rt, 0, sizeof(scene->rt));
    scene->sky_active = 0;
    scene->sky_texture = NULL;
    memset(&scene->sky, 0, sizeof(scene->sky));
    memset(&scene->pbr_maps, 0, sizeof(scene->pbr_maps));
    memset(&scene->lighting, 0, sizeof(scene->lighting));
    scene->lighting.pbr.sky_color[3] = 1.0f;
    scene->lighting.light_meta[3] = (float)fmod((double)SDL_GetTicks() * 0.001, 3600.0);
    scene->active = 1;
    return 1;
}

int tv_gpu_scene_ambient_occlusion(TvGpuScene *scene, float focal)
{
    if (!scene->active || !isfinite(focal) || focal <= 0) {
        SDL_SetError("AO requires an active scene and a positive projection focal length");
        return gpu_error("Cannot configure screen-space AO");
    }
    scene->ao_focal = focal;
    return 1;
}

int tv_gpu_scene_volumetric_fog(TvGpuScene *scene, float focal, const TvGpuFog *fog)
{
    if (!scene->active || !isfinite(focal) || focal <= 0 || !fog) {
        SDL_SetError("Volumetric fog requires an active scene, projection and atmosphere");
        return gpu_error("Cannot configure volumetric fog");
    }
    const float *vectors[] = {fog->camera_density, fog->right_height, fog->up_falloff,
        fog->forward_haze, fog->color_distance, fog->sky_variation, fog->sun};
    for (size_t i = 0; i < SDL_arraysize(vectors); ++i) for (int c = 0; c < 4; ++c) {
        if (!isfinite(vectors[i][c])) {
            SDL_SetError("Non-finite volumetric fog parameters");
            return gpu_error("Cannot configure volumetric fog");
        }
    }
    if (fog->camera_density[3] < 0 || fog->up_falloff[3] < 0 || fog->forward_haze[3] < 0
        || fog->color_distance[3] <= 0 || fog->sky_variation[3] < 0 || fog->sky_variation[3] > 1
        || fog->sun[3] < 0) {
        SDL_SetError("Invalid volumetric fog density, falloff, range or lighting");
        return gpu_error("Cannot configure volumetric fog");
    }
    scene->fog_focal = focal;
    scene->fog = *fog;
    return 1;
}

int tv_gpu_scene_pbr(TvGpuScene *scene, const TvGpuPbrMaps *maps, const TvGpuPbrLight *light)
{
    if (!scene || !scene->active) {
        SDL_SetError("PBR configuration requires an active 3D scene");
        return gpu_error("Cannot configure PBR");
    }
    if (maps) scene->pbr_maps = *maps;
    else memset(&scene->pbr_maps, 0, sizeof(scene->pbr_maps));
    if (light) {
        scene->lighting.pbr = *light;
    } else {
        memset(&scene->lighting.pbr, 0, sizeof(scene->lighting.pbr));
        scene->lighting.pbr.sky_color[3] = 1.0f;
    }
    unsigned extra_flags = light ? ((unsigned)(light->ground_color[3] + 0.5f) & 24u) : 0u;
    unsigned mask = (scene->pbr_maps.normal_array ? 1u : 0u)
                  | (scene->pbr_maps.roughness_array ? 2u : 0u)
                  | (scene->pbr_maps.height_array ? 4u : 0u)
                  | extra_flags;
    scene->lighting.pbr.ground_color[3] = (float)mask;
    scene->lighting.light_meta[1] = 1.0f;
    return 1;
}

int tv_gpu_scene_lights(TvGpuScene *scene, const TvGpuPointLight *lights, size_t count)
{
    if (!scene || !scene->active) {
        SDL_SetError("Dynamic lights require an active 3D scene");
        return gpu_error("Cannot configure dynamic lights");
    }
    if (!lights || count == 0) {
        scene->lighting.light_meta[0] = 0.0f;
        return 1;
    }
    if (count > TV_GPU_MAX_LIGHTS) count = TV_GPU_MAX_LIGHTS;
    memcpy(scene->lighting.lights, lights, count * sizeof(*lights));
    scene->lighting.light_meta[0] = (float)count;
    return 1;
}

int tv_gpu_scene_hybrid_rt(TvGpuScene *scene, const TvGpuHybridRt *rt)
{
    if (!scene || !scene->active) {
        SDL_SetError("Hybrid RT requires an active 3D scene");
        return gpu_error("Cannot configure hybrid raytracing");
    }
    if (!rt || rt->quality <= 0) {
        scene->rt_active = 0;
        return 1;
    }
    if (!isfinite(rt->focal) || rt->focal <= 0.0f) {
        SDL_SetError("Hybrid RT requires a positive projection focal length");
        return gpu_error("Cannot configure hybrid raytracing");
    }
    scene->rt = *rt;
    if (scene->rt.quality > 2) scene->rt.quality = 2;
    scene->rt_active = 1;
    return 1;
}

int tv_gpu_scene_sky(TvGpuScene *scene, SDL_Texture *texture, const TvGpuSky *sky)
{
    if (!scene || !scene->active) {
        SDL_SetError("3D sky requires an active 3D scene");
        return gpu_error("Cannot configure 3D sky");
    }
    if (!sky) {
        scene->sky_active = 0;
        scene->sky_texture = NULL;
        return 1;
    }
    if (!isfinite(sky->focal) || sky->focal <= 0.0f) {
        SDL_SetError("3D sky requires a positive projection focal length");
        return gpu_error("Cannot configure 3D sky");
    }
    if (texture && !native_texture(texture)) {
        SDL_SetError("3D sky requires a shared GPU texture");
        return gpu_error("Cannot configure 3D sky");
    }
    scene->sky = *sky;
    scene->sky_texture = texture ? texture : scene->white;
    scene->sky_active = 1;
    return 1;
}

int tv_gpu_scene_heightfield(TvGpuScene *scene, int width, int height,
                             const Uint16 *data_rgba16f, const Uint8 *albedo_rgba8)
{
    SDL_GPUTexture *hf_data = NULL, *hf_albedo = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    size_t data_bytes, albedo_bytes, total_bytes;
    if (!scene || !scene->device || width <= 0 || height <= 0
        || !data_rgba16f || !albedo_rgba8) {
        SDL_SetError("Invalid heightfield parameters");
        return gpu_error("Cannot upload heightfield");
    }
    data_bytes = (size_t)width * (size_t)height * 4 * sizeof(Uint16);
    albedo_bytes = (size_t)width * (size_t)height * 4 * sizeof(Uint8);
    total_bytes = data_bytes + albedo_bytes;
    if (total_bytes > UINT32_MAX) {
        SDL_SetError("Heightfield exceeds GPU transfer limit");
        return gpu_error("Cannot upload heightfield");
    }
    {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D,
            .format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)width, .height = (Uint32)height,
            .layer_count_or_depth = 1, .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        hf_data = SDL_CreateGPUTexture(scene->device, &info);
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        hf_albedo = SDL_CreateGPUTexture(scene->device, &info);
    }
    {
        SDL_GPUTransferBufferCreateInfo tb = {
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
            .size = (Uint32)total_bytes
        };
        transfer = SDL_CreateGPUTransferBuffer(scene->device, &tb);
    }
    if (!hf_data || !hf_albedo || !transfer) goto fail;
    {
        Uint8 *mapped = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
        if (!mapped) goto fail;
        memcpy(mapped, data_rgba16f, data_bytes);
        memcpy(mapped + data_bytes, albedo_rgba8, albedo_bytes);
        SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    }
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto fail;
    {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        if (!copy) goto fail;
        SDL_GPUTextureTransferInfo src0 = {
            .transfer_buffer = transfer, .offset = 0,
            .pixels_per_row = (Uint32)width, .rows_per_layer = (Uint32)height
        };
        SDL_GPUTextureRegion dst0 = {
            .texture = hf_data, .w = (Uint32)width, .h = (Uint32)height, .d = 1
        };
        SDL_UploadToGPUTexture(copy, &src0, &dst0, false);
        SDL_GPUTextureTransferInfo src1 = {
            .transfer_buffer = transfer, .offset = (Uint32)data_bytes,
            .pixels_per_row = (Uint32)width, .rows_per_layer = (Uint32)height
        };
        SDL_GPUTextureRegion dst1 = {
            .texture = hf_albedo, .w = (Uint32)width, .h = (Uint32)height, .d = 1
        };
        SDL_UploadToGPUTexture(copy, &src1, &dst1, false);
        SDL_EndGPUCopyPass(copy);
    }
    if (!SDL_SubmitGPUCommandBuffer(commands)) { commands = NULL; goto fail; }
    commands = NULL;
    SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (scene->hf_data) SDL_ReleaseGPUTexture(scene->device, scene->hf_data);
    if (scene->hf_albedo) SDL_ReleaseGPUTexture(scene->device, scene->hf_albedo);
    scene->hf_data = hf_data;
    scene->hf_albedo = hf_albedo;
    return 1;
fail:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (hf_data) SDL_ReleaseGPUTexture(scene->device, hf_data);
    if (hf_albedo) SDL_ReleaseGPUTexture(scene->device, hf_albedo);
    return gpu_error("Cannot upload terrain heightfield");
}

static int queue_polygon(TvGpuScene *scene, SDL_Texture *texture,
                         const TvGpuVertex *vertices, size_t count, int kind)
{
    size_t needed = count >= 3 ? (count - 2) * 3 : 0;
    if (!scene->active || !needed || count > 32
        || scene->vertex_count > UINT32_MAX / sizeof(TvGpuVertex) - needed) {
        SDL_SetError("Invalid or oversized 3D polygon");
        return gpu_error("Cannot queue 3D polygon");
    }
    if (!texture) texture = scene->white;
    if (!native_texture(texture)) {
        SDL_SetError("3D polygon requires a shared GPU texture");
        return gpu_error("Cannot queue 3D polygon");
    }
    if (scene->vertex_count + needed > scene->vertex_capacity) {
        size_t capacity = (scene->vertex_count + needed) * 1.5;
        TvGpuVertex *grown = realloc(scene->vertices, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of 3D vertex memory"); return gpu_error("Cannot grow 3D scene"); }
        scene->vertices = grown; scene->vertex_capacity = capacity;
    }
    if (scene->draw_count == scene->draw_capacity) {
        size_t capacity = scene->draw_capacity ? scene->draw_capacity * 2 : 128;
        Draw *grown = realloc(scene->draws, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of 3D draw memory"); return gpu_error("Cannot grow 3D scene"); }
        scene->draws = grown; scene->draw_capacity = capacity;
    }
    Draw *draw = scene->draw_count ? &scene->draws[scene->draw_count - 1] : NULL;
    if (!draw || draw->kind != kind || draw->texture != texture || draw->gpu_texture != NULL) {
        draw = &scene->draws[scene->draw_count++];
        *draw = (Draw){texture, NULL, (Uint32)scene->vertex_count, 0, kind, 0};
    }
    if (!draw->has_alpha) {
        for (size_t i = 0; i < count; ++i) {
            if (vertices[i].color[3] < 1.f) {
                draw->has_alpha = 1;
                break;
            }
        }
    }
    for (size_t i = 1; i + 1 < count; ++i) {
        scene->vertices[scene->vertex_count++] = vertices[0];
        scene->vertices[scene->vertex_count++] = vertices[i];
        scene->vertices[scene->vertex_count++] = vertices[i + 1];
    }
    draw->count += (Uint32)needed;
    return 1;
}

int tv_gpu_scene_polygon(TvGpuScene *scene, SDL_Texture *texture,
                          const TvGpuVertex *vertices, size_t count)
{
    return queue_polygon(scene, texture, vertices, count, DRAW_POLYGON);
}

int tv_gpu_scene_shadow_polygon(TvGpuScene *scene, SDL_Texture *texture,
                                const TvGpuVertex *vertices, size_t count)
{
    return queue_polygon(scene, texture, vertices, count, DRAW_SHADOW_ONLY);
}

int tv_gpu_scene_polygon_array(TvGpuScene *scene, SDL_GPUTexture *array_texture,
                               const TvGpuVertex *vertices, size_t count)
{
    size_t needed = count >= 3 ? (count - 2) * 3 : 0;
    if (!scene || !scene->active || !array_texture || !needed || count > 32
        || scene->vertex_count > UINT32_MAX / sizeof(TvGpuVertex) - needed) {
        SDL_SetError("Invalid or oversized 3D array polygon");
        return gpu_error("Cannot queue 3D array polygon");
    }
    if (scene->vertex_count + needed > scene->vertex_capacity) {
        size_t capacity = (scene->vertex_count + needed) * 1.5;
        TvGpuVertex *grown = realloc(scene->vertices, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of 3D vertex memory"); return gpu_error("Cannot grow 3D scene"); }
        scene->vertices = grown; scene->vertex_capacity = capacity;
    }
    if (scene->draw_count == scene->draw_capacity) {
        size_t capacity = scene->draw_capacity ? scene->draw_capacity * 2 : 128;
        Draw *grown = realloc(scene->draws, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of 3D draw memory"); return gpu_error("Cannot grow 3D scene"); }
        scene->draws = grown; scene->draw_capacity = capacity;
    }
    Draw *draw = scene->draw_count ? &scene->draws[scene->draw_count - 1] : NULL;
    if (!draw || draw->kind != DRAW_POLYGON_ARRAY || draw->gpu_texture != array_texture) {
        draw = &scene->draws[scene->draw_count++];
        *draw = (Draw){NULL, array_texture, (Uint32)scene->vertex_count, 0, DRAW_POLYGON_ARRAY, 0};
    }
    for (size_t i = 1; i + 1 < count; ++i) {
        scene->vertices[scene->vertex_count++] = vertices[0];
        scene->vertices[scene->vertex_count++] = vertices[i];
        scene->vertices[scene->vertex_count++] = vertices[i + 1];
    }
    draw->count += (Uint32)needed;
    return 1;
}

int tv_gpu_scene_particle(TvGpuScene *scene, SDL_Texture *texture,
                          const TvGpuVertex *vertices, size_t count)
{
    return queue_polygon(scene, texture, vertices, count, DRAW_PARTICLE);
}

void tv_gpu_scene_terrain_clear(TvGpuScene *scene)
{
    if (!scene) return;
    if (scene->terrain_buffer) {
        SDL_ReleaseGPUBuffer(scene->device, scene->terrain_buffer);
        scene->terrain_buffer = NULL;
        scene->terrain_vertex_count = 0;
    }
    if (scene->hf_data) {
        SDL_ReleaseGPUTexture(scene->device, scene->hf_data);
        scene->hf_data = NULL;
    }
    if (scene->hf_albedo) {
        SDL_ReleaseGPUTexture(scene->device, scene->hf_albedo);
        scene->hf_albedo = NULL;
    }
}

int tv_gpu_scene_has_terrain(const TvGpuScene *scene)
{
    return scene && scene->terrain_buffer;
}

int tv_gpu_scene_terrain_was_drawn(const TvGpuScene *scene)
{
    return scene && scene->terrain_drawn;
}

int tv_gpu_scene_terrain_upload(TvGpuScene *scene, const TvGpuTerrainVertex *vertices, size_t count)
{
    SDL_GPUBuffer *buffer = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    int ok = 0;
    if (!scene || !vertices || !count || count > UINT32_MAX / sizeof(*vertices) || scene->active) {
        SDL_SetError("Invalid terrain buffer upload");
        return gpu_error("Cannot upload terrain");
    }
    Uint32 bytes = (Uint32)(count * sizeof(*vertices));
    SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes};
    SDL_GPUTransferBufferCreateInfo staging = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes};
    buffer = SDL_CreateGPUBuffer(scene->device, &info);
    transfer = SDL_CreateGPUTransferBuffer(scene->device, &staging);
    if (!buffer || !transfer) goto done;
    void *mapped = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
    if (!mapped) goto done;
    memcpy(mapped, vertices, bytes);
    SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) goto done;
    SDL_GPUTransferBufferLocation source = {.transfer_buffer = transfer};
    SDL_GPUBufferRegion destination = {.buffer = buffer, .size = bytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);
    ok = SDL_SubmitGPUCommandBuffer(commands);
    commands = NULL;
    if (!ok) goto done;
    tv_gpu_scene_terrain_clear(scene);
    scene->terrain_buffer = buffer;
    scene->terrain_vertex_count = (Uint32)count;
    buffer = NULL;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (buffer) SDL_ReleaseGPUBuffer(scene->device, buffer);
    if (!ok) gpu_error("Cannot upload terrain");
    return ok;
}

int tv_gpu_scene_terrain_camera(TvGpuScene *scene, const TvGpuTerrainCamera *camera)
{
    if (!scene || !scene->active || !scene->terrain_buffer || !camera) {
        SDL_SetError("Terrain requires an active scene, buffer and camera");
        return gpu_error("Cannot configure terrain");
    }
    scene->terrain_camera = *camera;
    scene->terrain_camera_set = 1;
    return 1;
}

static int ensure_cloud_buffer(TvGpuScene *scene)
{
    enum { RADIUS = 64 };
    if (scene->cloud_buffer) return 1;
    size_t max_cells = (size_t)(2 * RADIUS + 1) * (size_t)(2 * RADIUS + 1);
    CloudVertex *vertices = malloc(max_cells * 6 * sizeof(*vertices));
    if (!vertices) { SDL_SetError("Out of memory building GPU cloud deck"); return 0; }
    size_t count = 0;
    static const float quad_corners[6][2] = {
        {0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}
    };
    for (int dx = -RADIUS; dx <= RADIUS; ++dx) {
        for (int dz = -RADIUS; dz <= RADIUS; ++dz) {
            if (hypot(dx + 0.5, dz + 0.5) >= RADIUS + 1.5) continue;
            for (int c = 0; c < 6; ++c)
                vertices[count++] = (CloudVertex){{(float)dx, (float)dz},
                                                  {quad_corners[c][0], quad_corners[c][1]}};
        }
    }
    Uint32 bytes = (Uint32)(count * sizeof(*vertices));
    SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes};
    SDL_GPUTransferBufferCreateInfo staging = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes};
    SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(scene->device, &info);
    SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(scene->device, &staging);
    SDL_GPUCommandBuffer *commands = NULL;
    int ok = 0;
    if (!buffer || !transfer) goto done;
    void *mapped = SDL_MapGPUTransferBuffer(scene->device, transfer, false);
    if (!mapped) goto done;
    memcpy(mapped, vertices, bytes);
    SDL_UnmapGPUTransferBuffer(scene->device, transfer);
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) goto done;
    SDL_GPUTransferBufferLocation source = {.transfer_buffer = transfer};
    SDL_GPUBufferRegion destination = {.buffer = buffer, .size = bytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);
    ok = SDL_SubmitGPUCommandBuffer(commands);
    commands = NULL;
    if (!ok) goto done;
    scene->cloud_buffer = buffer;
    scene->cloud_vertex_count = (Uint32)count;
    buffer = NULL;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (transfer) SDL_ReleaseGPUTransferBuffer(scene->device, transfer);
    if (buffer) SDL_ReleaseGPUBuffer(scene->device, buffer);
    free(vertices);
    return ok;
}

int tv_gpu_scene_clouds(TvGpuScene *scene, SDL_Texture *texture, const TvGpuTerrainCamera *camera)
{
    if (!scene || !scene->active || !texture || !native_texture(texture) || !camera) {
        SDL_SetError("Invalid GPU cloud deck submission");
        return gpu_error("Cannot queue cloud deck");
    }
    if (!ensure_cloud_buffer(scene)) return gpu_error("Cannot upload cloud deck");
    if (scene->draw_count == scene->draw_capacity) {
        size_t capacity = scene->draw_capacity ? scene->draw_capacity * 2 : 128;
        Draw *grown = realloc(scene->draws, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of 3D draw memory"); return gpu_error("Cannot grow 3D scene"); }
        scene->draws = grown;
        scene->draw_capacity = capacity;
    }
    scene->cloud_camera = *camera;
    scene->cloud_camera_set = 1;
    scene->draws[scene->draw_count++] = (Draw){texture, NULL, 0, scene->cloud_vertex_count, DRAW_CLOUD, 1};
    return 1;
}

static int queue_terrain_tile(TvGpuScene *scene, SDL_Texture *texture, SDL_GPUTexture *gpu_texture,
                              unsigned tile, unsigned vertices_per_tile, int kind)
{
    size_t first = (size_t)tile * vertices_per_tile;
    if (!scene || !scene->active || !scene->terrain_camera_set || !vertices_per_tile
        || (kind == DRAW_TERRAIN ? (!texture || !native_texture(texture)) : !gpu_texture)
        || first + vertices_per_tile > scene->terrain_vertex_count) {
        SDL_SetError("Invalid terrain tile draw");
        return gpu_error("Cannot queue terrain");
    }
    if (scene->terrain_index_count + vertices_per_tile > scene->terrain_index_capacity) {
        size_t capacity = scene->terrain_index_capacity ? scene->terrain_index_capacity * 2 : 16384;
        while (capacity < scene->terrain_index_count + vertices_per_tile) capacity *= 2;
        Uint32 *grown = realloc(scene->terrain_indices, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of terrain index memory"); return gpu_error("Cannot grow terrain indices"); }
        scene->terrain_indices = grown;
        scene->terrain_index_capacity = capacity;
    }
    if (scene->draw_count == scene->draw_capacity) {
        size_t capacity = scene->draw_capacity ? scene->draw_capacity * 2 : 128;
        Draw *grown = realloc(scene->draws, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of 3D draw memory"); return gpu_error("Cannot grow 3D scene"); }
        scene->draws = grown;
        scene->draw_capacity = capacity;
    }
    Draw *draw = scene->draw_count ? &scene->draws[scene->draw_count - 1] : NULL;
    if (draw && draw->kind == kind && draw->texture == texture && draw->gpu_texture == gpu_texture) {
        draw->count += vertices_per_tile;
    } else {
        scene->draws[scene->draw_count++] = (Draw){
            texture, gpu_texture, (Uint32)scene->terrain_index_count, vertices_per_tile, kind, 0
        };
    }
    for (unsigned v = 0; v < vertices_per_tile; ++v)
        scene->terrain_indices[scene->terrain_index_count++] = (Uint32)(first + v);
    scene->terrain_drawn = 1;
    return 1;
}

int tv_gpu_scene_terrain_tile(TvGpuScene *scene, SDL_Texture *texture, unsigned tile, unsigned vertices_per_tile)
{
    return queue_terrain_tile(scene, texture, NULL, tile, vertices_per_tile, DRAW_TERRAIN);
}

int tv_gpu_scene_terrain_tile_array(TvGpuScene *scene, SDL_GPUTexture *array_texture,
                                    unsigned tile, unsigned vertices_per_tile)
{
    return queue_terrain_tile(scene, NULL, array_texture, tile, vertices_per_tile, DRAW_TERRAIN_ARRAY);
}

static int ensure_rt_targets(TvGpuScene *scene, int quality)
{
    int shadow_res = quality >= 2 ? 2048 : 1024;
    int rt_w = quality >= 2 ? scene->width : (scene->width + 1) / 2;
    int rt_h = quality >= 2 ? scene->height : (scene->height + 1) / 2;
    if (rt_w < 1) rt_w = 1;
    if (rt_h < 1) rt_h = 1;
    if (!scene->shadow_depth || scene->shadow_res != shadow_res) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D,
            .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
            .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)shadow_res, .height = (Uint32)shadow_res,
            .layer_count_or_depth = 1, .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        SDL_GPUTexture *tex = SDL_CreateGPUTexture(scene->device, &info);
        if (!tex) return 0;
        if (scene->shadow_depth) SDL_ReleaseGPUTexture(scene->device, scene->shadow_depth);
        scene->shadow_depth = tex;
        scene->shadow_res = shadow_res;
    }
    if (!scene->rt_refl || !scene->rt_gi || scene->rt_width != rt_w || scene->rt_height != rt_h) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D,
            .format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)rt_w, .height = (Uint32)rt_h,
            .layer_count_or_depth = 1, .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        SDL_GPUTexture *refl = SDL_CreateGPUTexture(scene->device, &info);
        SDL_GPUTexture *gi = SDL_CreateGPUTexture(scene->device, &info);
        if (!refl || !gi) {
            if (refl) SDL_ReleaseGPUTexture(scene->device, refl);
            if (gi) SDL_ReleaseGPUTexture(scene->device, gi);
            return 0;
        }
        if (scene->renderer) SDL_FlushRenderer(scene->renderer);
        if (scene->rt_refl) SDL_ReleaseGPUTexture(scene->device, scene->rt_refl);
        if (scene->rt_gi) SDL_ReleaseGPUTexture(scene->device, scene->rt_gi);
        scene->rt_refl = refl;
        scene->rt_gi = gi;
        scene->rt_width = rt_w;
        scene->rt_height = rt_h;
    }
    if (!scene->rt_out || scene->rt_out_width != scene->width || scene->rt_out_height != scene->height) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D,
            .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)scene->width, .height = (Uint32)scene->height,
            .layer_count_or_depth = 1, .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        SDL_GPUTexture *gpu = SDL_CreateGPUTexture(scene->device, &info);
        SDL_Texture *out = gpu ? wrap_texture(scene->renderer, scene->device, gpu,
                                              scene->width, scene->height) : NULL;
        if (!out
            || !SDL_SetTextureBlendMode(out, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(out, SDL_SCALEMODE_NEAREST)) {
            SDL_DestroyTexture(out);
            return 0;
        }
        if (scene->renderer) SDL_FlushRenderer(scene->renderer);
        SDL_DestroyTexture(scene->rt_out);
        scene->rt_out = out;
        scene->rt_out_width = scene->width;
        scene->rt_out_height = scene->height;
    }
    return 1;
}

static void compute_shadow_matrix(const TvGpuHybridRt *rt, int shadow_res,
                                  float row0[4], float row1[4], float row2[4])
{
    float lx = rt->sun_world[0], ly = rt->sun_world[1], lz = rt->sun_world[2];
    float llen = sqrtf(lx * lx + ly * ly + lz * lz);
    if (llen < 1e-5f) { lx = -0.48f; ly = 0.80f; lz = 0.36f; llen = 1.0f; }
    lx /= llen; ly /= llen; lz /= llen;

    float upx = 0.0f, upy = 1.0f, upz = 0.0f;
    if (fabsf(ly) > 0.98f) { upx = 0.0f; upy = 0.0f; upz = 1.0f; }
    float rx = upy * lz - upz * ly;
    float ry = upz * lx - upx * lz;
    float rz = upx * ly - upy * lx;
    float rlen = sqrtf(rx * rx + ry * ry + rz * rz);
    if (rlen > 1e-5f) { rx /= rlen; ry /= rlen; rz /= rlen; }
    float ux = ly * rz - lz * ry;
    float uy = lz * rx - lx * rz;
    float uz = lx * ry - ly * rx;

    const float half_extent = 12.5f;
    const float half_depth = 28.0f;
    float cx = rt->camera_pos[0] + rt->forward[0] * 5.0f;
    float cy = rt->camera_pos[1] + rt->forward[1] * 5.0f;
    float cz = rt->camera_pos[2] + rt->forward[2] * 5.0f;
    float texel = (2.0f * half_extent) / (float)shadow_res;
    float lc_x = floorf((cx * rx + cy * ry + cz * rz) / texel) * texel;
    float lc_y = floorf((cx * ux + cy * uy + cz * uz) / texel) * texel;
    float lc_z = cx * lx + cy * ly + cz * lz;
    float sx = rx * lc_x + ux * lc_y + lx * lc_z;
    float sy = ry * lc_x + uy * lc_y + ly * lc_z;
    float sz = rz * lc_x + uz * lc_y + lz * lc_z;

    float dx = rt->camera_pos[0] - sx;
    float dy = rt->camera_pos[1] - sy;
    float dz = rt->camera_pos[2] - sz;
    float ox = dx * rx + dy * ry + dz * rz;
    float oy = dx * ux + dy * uy + dz * uz;
    float oz = dx * lx + dy * ly + dz * lz;

    const float *cr = rt->right, *cu = rt->up, *cf = rt->forward;
    float inv_r = 1.0f / half_extent;
    float inv_2z = 1.0f / (2.0f * half_depth);

    row0[0] = (cr[0] * rx + cr[1] * ry + cr[2] * rz) * inv_r;
    row0[1] = (cu[0] * rx + cu[1] * ry + cu[2] * rz) * inv_r;
    row0[2] = (cf[0] * rx + cf[1] * ry + cf[2] * rz) * inv_r;
    row0[3] = ox * inv_r;

    row1[0] = (cr[0] * ux + cr[1] * uy + cr[2] * uz) * inv_r;
    row1[1] = (cu[0] * ux + cu[1] * uy + cu[2] * uz) * inv_r;
    row1[2] = (cf[0] * ux + cf[1] * uy + cf[2] * uz) * inv_r;
    row1[3] = oy * inv_r;

    row2[0] = -(cr[0] * lx + cr[1] * ly + cr[2] * lz) * inv_2z;
    row2[1] = -(cu[0] * lx + cu[1] * ly + cu[2] * lz) * inv_2z;
    row2[2] = -(cf[0] * lx + cf[1] * ly + cf[2] * lz) * inv_2z;
    row2[3] = 0.5f - oz * inv_2z;
}

static void draw_sky_in_pass(const TvGpuScene *scene, SDL_GPUCommandBuffer *commands,
                             SDL_GPURenderPass *pass, int overlay)
{
    const TvGpuSky *sk = &scene->sky;
    int flags = (sk->star_only ? 1 : 0) | (sk->draw_stars ? 2 : 0) | (overlay ? 4 : 0);
    struct {
        float proj_size[4];
        float cam_cloud[4];
        float cam_right[4];
        float cam_up[4];
        float cam_fwd[4];
        float sun_world[4];
        float zenith_col[4];
        float horizon_col[4];
    } sky_uniforms = {
        {scene->width / (2.0f * sk->focal), scene->height / (2.0f * sk->focal),
         (float)scene->width, (float)scene->height},
        {sk->camera_pos[0], sk->camera_pos[1], sk->camera_pos[2], sk->cloud_altitude},
        {sk->right[0], sk->right[1], sk->right[2], sk->tile_scale > 0.0f ? sk->tile_scale : 20.0f},
        {sk->up[0], sk->up[1], sk->up[2], sk->sun_weight},
        {sk->forward[0], sk->forward[1], sk->forward[2], (float)flags},
        {sk->sun_world[0], sk->sun_world[1], sk->sun_world[2], sk->cloud_mist},
        {sk->zenith[0], sk->zenith[1], sk->zenith[2], scene->lighting.light_meta[3]},
        {sk->horizon[0], sk->horizon[1], sk->horizon[2], 0.0f}
    };
    SDL_GPUTextureSamplerBinding sky_samples[2] = {
        {native_texture(scene->sky_texture ? scene->sky_texture : scene->white),
         scene->repeat_surface_sampler},
        {overlay ? scene->depth_color : native_texture(scene->white), scene->sampler}
    };
    SDL_BindGPUGraphicsPipeline(pass, overlay ? scene->cloud_vol_pipeline
                                              : scene->main_pass.sky_pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, sky_samples, 2);
    SDL_PushGPUFragmentUniformData(commands, 0, &sky_uniforms, sizeof(sky_uniforms));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

int tv_gpu_scene_end(TvGpuScene *scene)
{
    SDL_GPUCommandBuffer *commands = NULL;
    int ok = 0;
    int run_rt = 0;
    int run_shadow = 0;
    if (!scene->active) { SDL_SetError("No active 3D scene"); return gpu_error("Cannot finish 3D scene"); }
    scene->active = 0;
    /* Encode prior SDL draws before cycling the shared color target. SDL's GPU
       renderer submits at Present, so this pass never reads SDL-owned targets. */
    if (!SDL_FlushRenderer(scene->renderer)) goto done;
    /* The queued 2D draws draw in scene coordinates; the presentation
       below works in output coordinates. */
    SDL_SetRenderScale(scene->renderer, 1.0f, 1.0f);
    if (scene->rt_active && scene->rt.quality > 0) {
        if (!ensure_rt_targets(scene, scene->rt.quality)) goto done;
        run_rt = 1;
        if (scene->rt.space_mode == 0 && scene->vertex_count > 0) {
            for (size_t i = 0; i < scene->draw_count; ++i) {
                if (scene->draws[i].kind == DRAW_POLYGON
                    || scene->draws[i].kind == DRAW_SHADOW_ONLY) {
                    run_shadow = 1;
                    break;
                }
            }
        }
    }
    Uint32 bytes = (Uint32)(scene->vertex_count * sizeof(TvGpuVertex));
    Uint32 index_bytes = (Uint32)(scene->terrain_index_count * sizeof(Uint32));
    if (bytes > scene->buffer_size) {
        if (scene->buffer) SDL_ReleaseGPUBuffer(scene->device, scene->buffer);
        if (scene->transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->transfer);
        scene->buffer_size = 0;
        SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes};
        SDL_GPUTransferBufferCreateInfo transfer = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes};
        scene->buffer = SDL_CreateGPUBuffer(scene->device, &info);
        scene->transfer = SDL_CreateGPUTransferBuffer(scene->device, &transfer);
        if (!scene->buffer || !scene->transfer) goto done;
        scene->buffer_size = bytes;
    }
    if (index_bytes > scene->terrain_index_buffer_size) {
        if (scene->terrain_index_buffer) SDL_ReleaseGPUBuffer(scene->device, scene->terrain_index_buffer);
        if (scene->terrain_index_transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->terrain_index_transfer);
        scene->terrain_index_buffer_size = 0;
        SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = index_bytes};
        SDL_GPUTransferBufferCreateInfo transfer = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = index_bytes};
        scene->terrain_index_buffer = SDL_CreateGPUBuffer(scene->device, &info);
        scene->terrain_index_transfer = SDL_CreateGPUTransferBuffer(scene->device, &transfer);
        if (!scene->terrain_index_buffer || !scene->terrain_index_transfer) goto done;
        scene->terrain_index_buffer_size = index_bytes;
    }
    if (bytes) {
        void *mapped = SDL_MapGPUTransferBuffer(scene->device, scene->transfer, true);
        if (!mapped) goto done;
        memcpy(mapped, scene->vertices, bytes);
        SDL_UnmapGPUTransferBuffer(scene->device, scene->transfer);
    }
    if (index_bytes) {
        void *mapped = SDL_MapGPUTransferBuffer(scene->device, scene->terrain_index_transfer, true);
        if (!mapped) goto done;
        memcpy(mapped, scene->terrain_indices, index_bytes);
        SDL_UnmapGPUTransferBuffer(scene->device, scene->terrain_index_transfer);
    }
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    if (bytes || index_bytes) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        if (!copy) goto done;
        if (bytes) {
            SDL_GPUTransferBufferLocation source = {.transfer_buffer = scene->transfer};
            SDL_GPUBufferRegion destination = {.buffer = scene->buffer, .size = bytes};
            SDL_UploadToGPUBuffer(copy, &source, &destination, true);
        }
        if (index_bytes) {
            SDL_GPUTransferBufferLocation source = {.transfer_buffer = scene->terrain_index_transfer};
            SDL_GPUBufferRegion destination = {.buffer = scene->terrain_index_buffer, .size = index_bytes};
            SDL_UploadToGPUBuffer(copy, &source, &destination, true);
        }
        SDL_EndGPUCopyPass(copy);
    }
    SDL_GPURenderPass *pass = NULL;
    if (run_shadow) {
        struct {
            float row0[4], row1[4], row2[4];
        } sh_mat;
        compute_shadow_matrix(&scene->rt, scene->shadow_res, sh_mat.row0, sh_mat.row1, sh_mat.row2);
        memcpy(scene->lighting.shadow_row0, sh_mat.row0, sizeof(sh_mat.row0));
        memcpy(scene->lighting.shadow_row1, sh_mat.row1, sizeof(sh_mat.row1));
        memcpy(scene->lighting.shadow_row2, sh_mat.row2, sizeof(sh_mat.row2));
        scene->lighting.shadow_meta[0] = (float)scene->rt.quality;
        scene->lighting.shadow_meta[1] = 1.0f / (float)scene->shadow_res;
        scene->lighting.shadow_meta[2] = 0.95f;
        scene->lighting.shadow_meta[3] = (float)scene->rt.quality;

        SDL_GPUDepthStencilTargetInfo sh_depth = {
            .texture = scene->shadow_depth, .clear_depth = 1.0f,
            .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
            .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
            .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true
        };
        pass = SDL_BeginGPURenderPass(commands, NULL, 0, &sh_depth);
        if (!pass) goto done;
        SDL_GPUBufferBinding vb = {.buffer = scene->buffer};
        SDL_BindGPUGraphicsPipeline(pass, scene->shadow_pipeline);
        SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
        SDL_PushGPUVertexUniformData(commands, 0, &sh_mat, sizeof(sh_mat));
        for (size_t i = 0; i < scene->draw_count; ++i) {
            const Draw *draw = &scene->draws[i];
            if (draw->kind != DRAW_POLYGON && draw->kind != DRAW_SHADOW_ONLY) continue;
            SDL_GPUTextureSamplerBinding sample = {sample_texture(scene, draw->texture), scene->sampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
            SDL_DrawGPUPrimitives(pass, draw->count, 1, draw->first, 0);
        }
        SDL_EndGPURenderPass(pass);
    } else {
        memset(scene->lighting.shadow_meta, 0, sizeof(scene->lighting.shadow_meta));
    }
    SDL_GPUColorTargetInfo colors[4] = {
        {.load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .cycle = true},
        {.load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .cycle = true},
        {.load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .cycle = true},
        {.clear_color = {0.5f, 0.5f, 0.0f, 1.0f},
         .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .cycle = true}
    };
    colors[0].texture = native_texture(scene->color);
    colors[1].texture = scene->normal;
    colors[2].texture = scene->depth_color;
    colors[3].texture = scene->material;
    SDL_GPUDepthStencilTargetInfo depth = {
        .texture = scene->depth, .clear_depth = 0, .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE, .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true
    };
    if (scene->msaa > SDL_GPU_SAMPLECOUNT_1) {
        /* The multisample scene targets resolve into the 1x textures the
           postprocess passes sample; the depth itself is not needed after
           the pass (the particles draw inside it). */
        colors[0].texture = scene->color_msaa;
        colors[0].resolve_texture = native_texture(scene->color);
        colors[1].texture = scene->normal_msaa;
        colors[1].resolve_texture = scene->normal;
        colors[2].texture = scene->depth_color_msaa;
        colors[2].resolve_texture = scene->depth_color;
        colors[3].texture = scene->material_msaa;
        colors[3].resolve_texture = scene->material;
        /* A previous viewport can still be sampling the resolved image. */
        for (size_t i = 0; i < SDL_arraysize(colors); ++i) {
            colors[i].store_op = SDL_GPU_STOREOP_RESOLVE;
            colors[i].cycle_resolve_texture = true;
        }
        depth.texture = scene->depth_msaa;
        depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    }
    pass = SDL_BeginGPURenderPass(commands, colors, SDL_arraysize(colors), &depth);
    if (!pass) goto done;
    int sky_pending = scene->sky_active;
    SDL_GPUTexture *shadow_tex = run_shadow ? scene->shadow_depth : native_texture(scene->white);
    int bound_kind = -1, bound_opaque = 0;
    for (size_t i = 0; i < scene->draw_count; ++i) {
        const Draw *draw = &scene->draws[i];
        if (draw->kind == DRAW_PARTICLE || draw->kind == DRAW_SHADOW_ONLY) continue;
        int is_blended = (draw->kind == DRAW_CLOUD);
        int opaque = 0;
        if (draw->kind == DRAW_POLYGON) {
            SDL_BlendMode mode = SDL_BLENDMODE_BLEND;
            int no_blend = SDL_GetTextureBlendMode(draw->texture, &mode) && mode == SDL_BLENDMODE_NONE;
            is_blended = !no_blend || draw->has_alpha;
            if (run_rt && no_blend && !draw->has_alpha) opaque = 1;
        }
        /* Draw sky with depth EQUAL 0.0 right before the first blended draw or
           cloud deck so opaque terrain and models reject occluded sky pixels. */
        if (sky_pending && is_blended) {
            draw_sky_in_pass(scene, commands, pass, 0);
            sky_pending = 0;
            bound_kind = -1;
        }
        if (bound_kind != draw->kind || bound_opaque != opaque) {
            bound_opaque = opaque;
            int is_terrain = draw->kind == DRAW_TERRAIN || draw->kind == DRAW_TERRAIN_ARRAY;
            SDL_GPUBufferBinding binding = {
                .buffer = is_terrain ? scene->terrain_buffer
                        : draw->kind == DRAW_CLOUD ? scene->cloud_buffer : scene->buffer
            };
            SDL_GPUGraphicsPipeline *pipe = opaque ? scene->main_pass.opaque_pipeline : scene->main_pass.pipeline;
            if (draw->kind == DRAW_TERRAIN) pipe = scene->main_pass.terrain_pipeline;
            else if (draw->kind == DRAW_TERRAIN_ARRAY) pipe = scene->main_pass.terrain_array_pipeline;
            else if (draw->kind == DRAW_POLYGON_ARRAY) pipe = scene->main_pass.flight_array_pipeline;
            else if (draw->kind == DRAW_CLOUD) pipe = scene->main_pass.cloud_pipeline;
            SDL_BindGPUGraphicsPipeline(pass, pipe);
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            if (is_terrain) {
                SDL_GPUBufferBinding ib = {.buffer = scene->terrain_index_buffer};
                SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
                if (scene->terrain_camera_set)
                    SDL_PushGPUVertexUniformData(commands, 0, &scene->terrain_camera,
                                                 sizeof(scene->terrain_camera));
            } else if (draw->kind == DRAW_CLOUD && scene->cloud_camera_set) {
                SDL_PushGPUVertexUniformData(commands, 0, &scene->cloud_camera,
                                             sizeof(scene->cloud_camera));
            }
            if (draw->kind == DRAW_TERRAIN_ARRAY || draw->kind == DRAW_POLYGON_ARRAY
                || draw->kind == DRAW_POLYGON) {
                SDL_PushGPUFragmentUniformData(commands, 0, &scene->lighting,
                                               sizeof(scene->lighting));
            }
            bound_kind = draw->kind;
        }
        /* The anisotropic surface sampler is the quality setting; ANISOTROPY 0
           uses nearest filtering (with mipmaps on 2D array terrain to prevent
           distant texture-cache thrashing). */
        int is_array = draw->kind == DRAW_TERRAIN_ARRAY || draw->kind == DRAW_POLYGON_ARRAY;
        SDL_GPUSampler *draw_sampler = scene->anisotropy > 0
            ? scene->surface_sampler
            : (is_array ? scene->nearest_mip_sampler : scene->sampler);
        if (draw->kind == DRAW_CLOUD) {
            SDL_ScaleMode mode = SDL_SCALEMODE_NEAREST;
            SDL_GetTextureScaleMode(draw->texture, &mode);
            draw_sampler = mode == SDL_SCALEMODE_NEAREST && scene->msaa == SDL_GPU_SAMPLECOUNT_1
                         ? scene->sampler : scene->linear_sampler;
        }
        if (is_array) {
            SDL_GPUTextureSamplerBinding samples[5] = {
                {draw->gpu_texture, draw_sampler},
                {scene->pbr_maps.normal_array ? scene->pbr_maps.normal_array : scene->pbr_fallback_normal,
                 scene->surface_sampler},
                {scene->pbr_maps.roughness_array ? scene->pbr_maps.roughness_array : scene->pbr_fallback_roughness,
                 scene->surface_sampler},
                {scene->pbr_maps.height_array ? scene->pbr_maps.height_array : scene->pbr_fallback_height,
                 scene->surface_sampler},
                {shadow_tex, scene->sampler}
            };
            SDL_BindGPUFragmentSamplers(pass, 0, samples, 5);
        } else if (draw->kind == DRAW_POLYGON) {
            const Pbr2dAttachment *pbr = draw->texture
                ? SDL_GetPointerProperty(SDL_GetTextureProperties(draw->texture), PBR2D_PROPERTY, NULL)
                : NULL;
            unsigned mask = pbr
                ? ((pbr->normal ? 1u : 0u) | (pbr->roughness ? 2u : 0u) | (pbr->height ? 4u : 0u))
                : 0u;
            if (scene->lighting.light_meta[2] != (float)mask) {
                scene->lighting.light_meta[2] = (float)mask;
                SDL_PushGPUFragmentUniformData(commands, 0, &scene->lighting, sizeof(scene->lighting));
            }
            SDL_GPUTextureSamplerBinding samples[5] = {
                {sample_texture(scene, draw->texture), draw_sampler},
                {(pbr && pbr->normal) ? pbr->normal : scene->pbr2d_fallback_normal, scene->surface_sampler},
                {(pbr && pbr->roughness) ? pbr->roughness : scene->pbr2d_fallback_roughness, scene->surface_sampler},
                {(pbr && pbr->height) ? pbr->height : scene->pbr2d_fallback_height, scene->surface_sampler},
                {shadow_tex, scene->sampler}
            };
            SDL_BindGPUFragmentSamplers(pass, 0, samples, 5);
        } else {
            SDL_GPUTextureSamplerBinding sample = {sample_texture(scene, draw->texture), draw_sampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
        }
        if (draw->kind == DRAW_TERRAIN || draw->kind == DRAW_TERRAIN_ARRAY)
            SDL_DrawGPUIndexedPrimitives(pass, draw->count, 1, draw->first, 0, 0);
        else
            SDL_DrawGPUPrimitives(pass, draw->count, 1, draw->first, 0);
    }
    if (sky_pending) draw_sky_in_pass(scene, commands, pass, 0);
    SDL_EndGPURenderPass(pass);
    if (scene->ao_focal > 0) {
        float projection[4] = {scene->width / (2 * scene->ao_focal),
                               scene->height / (2 * scene->ao_focal), .28f, .012f};
        SDL_GPUColorTargetInfo target = {
            .texture = scene->ao, .load_op = SDL_GPU_LOADOP_DONT_CARE,
            .store_op = SDL_GPU_STOREOP_STORE, .cycle = true
        };
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->ao_pipeline);
        SDL_GPUTextureSamplerBinding samples[] = {
            {scene->depth_color, scene->sampler}, {scene->normal, scene->sampler}
        };
        SDL_BindGPUFragmentSamplers(pass, 0, samples, SDL_arraysize(samples));
        SDL_PushGPUFragmentUniformData(commands, 0, projection, sizeof(projection));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        target.texture = native_texture(scene->composite);
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->composite_pipeline);
        SDL_GPUTextureSamplerBinding composite_samples[] = {
            {native_texture(scene->color), scene->sampler}, {scene->depth_color, scene->sampler},
            {scene->normal, scene->sampler}, {scene->ao, scene->sampler}
        };
        SDL_BindGPUFragmentSamplers(pass, 0, composite_samples, SDL_arraysize(composite_samples));
        SDL_PushGPUFragmentUniformData(commands, 0, projection, sizeof(projection));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
    SDL_Texture *result = scene->ao_focal > 0 ? scene->composite : scene->color;
    if (run_rt) {
        const TvGpuHybridRt *rt = &scene->rt;
        int has_hf = scene->hf_data && scene->hf_albedo && !rt->above_clouds;
        float max_dist = rt->space_mode == 2 ? 18.0f : 32.0f;
        struct {
            float proj_info[4];
            float cam_pos_ceil[4];
            float cam_right[4];
            float cam_up[4];
            float cam_fwd[4];
            float sun_world[4];
            float sky_horizon[4];
            float sky_zenith[4];
            float ground_tint[4];
        } rt_uniforms = {
            {scene->width / (2.0f * rt->focal), scene->height / (2.0f * rt->focal),
             (float)rt->quality, (float)rt->space_mode},
            {rt->camera_pos[0], rt->camera_pos[1], rt->camera_pos[2], rt->cave_ceiling},
            {rt->right[0], rt->right[1], rt->right[2], has_hf ? 1.0f : 0.0f},
            {rt->up[0], rt->up[1], rt->up[2], rt->sun_weight},
            {rt->forward[0], rt->forward[1], rt->forward[2], max_dist},
            {rt->sun_world[0], rt->sun_world[1], rt->sun_world[2], rt->fog_height},
            {rt->sky_horizon[0], rt->sky_horizon[1], rt->sky_horizon[2], rt->fog_density},
            {rt->sky_zenith[0], rt->sky_zenith[1], rt->sky_zenith[2], (float)rt->star_sky},
            {rt->ground_tint[0], rt->ground_tint[1], rt->ground_tint[2], 0.0f}
        };
        SDL_GPUColorTargetInfo rt_targets[2] = {
            {.texture = scene->rt_refl, .load_op = SDL_GPU_LOADOP_DONT_CARE,
             .store_op = SDL_GPU_STOREOP_STORE, .cycle = true},
            {.texture = scene->rt_gi, .load_op = SDL_GPU_LOADOP_DONT_CARE,
             .store_op = SDL_GPU_STOREOP_STORE, .cycle = true}
        };
        pass = SDL_BeginGPURenderPass(commands, rt_targets, 2, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->rt_hybrid_pipeline);
        SDL_GPUTextureSamplerBinding rt_samples[6] = {
            {native_texture(result), scene->linear_sampler},
            {scene->depth_color, scene->sampler},
            {scene->normal, scene->sampler},
            {scene->material, scene->sampler},
            {has_hf ? scene->hf_data : scene->pbr2d_fallback_height, scene->repeat_linear_sampler},
            {has_hf ? scene->hf_albedo : scene->pbr2d_fallback_normal, scene->repeat_linear_sampler}
        };
        SDL_BindGPUFragmentSamplers(pass, 0, rt_samples, 6);
        SDL_PushGPUFragmentUniformData(commands, 0, &rt_uniforms, sizeof(rt_uniforms));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        struct {
            float proj_info[4];
            float params[4];
        } comp_uniforms = {
            {scene->width / (2.0f * rt->focal), scene->height / (2.0f * rt->focal),
             (float)rt->quality, (float)rt->space_mode},
            {max_dist, rt->quality >= 2 ? 0.72f : 0.55f, 1.25f, 0.0f}
        };
        SDL_GPUColorTargetInfo comp_target = {
            .texture = native_texture(scene->rt_out), .load_op = SDL_GPU_LOADOP_DONT_CARE,
            .store_op = SDL_GPU_STOREOP_STORE, .cycle = true
        };
        pass = SDL_BeginGPURenderPass(commands, &comp_target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->rt_composite_pipeline);
        SDL_GPUTextureSamplerBinding comp_samples[6] = {
            {native_texture(result), scene->sampler},
            {scene->depth_color, scene->sampler},
            {scene->normal, scene->sampler},
            {scene->material, scene->sampler},
            {scene->rt_refl, scene->sampler},
            {scene->rt_gi, scene->sampler}
        };
        SDL_BindGPUFragmentSamplers(pass, 0, comp_samples, 6);
        SDL_PushGPUFragmentUniformData(commands, 0, &comp_uniforms, sizeof(comp_uniforms));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        result = scene->rt_out;
    }
    if (scene->fog_focal > 0) {
        float mist_r = scene->sky_active ? scene->sky.horizon[0] : 0.0f;
        float mist_g = scene->sky_active ? scene->sky.horizon[1] : 0.0f;
        float mist_b = scene->sky_active ? scene->sky.horizon[2] : 0.0f;
        float mist_a = scene->sky_active ? scene->sky.cloud_mist : 0.0f;
        struct {
            float projection[4];
            TvGpuFog fog;
            float cloud_mist[4];
        } uniforms = {
            {scene->width / (2 * scene->fog_focal), scene->height / (2 * scene->fog_focal),
             0, scene->sky_active ? 1.0f : 0.0f},
            scene->fog,
            {mist_r, mist_g, mist_b, mist_a}
        };
        SDL_GPUColorTargetInfo target = {
            .texture = native_texture(scene->fogged), .load_op = SDL_GPU_LOADOP_DONT_CARE,
            .store_op = SDL_GPU_STOREOP_STORE, .cycle = true
        };
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->fog_pipeline);
        SDL_GPUTextureSamplerBinding samples[] = {
            {native_texture(result), scene->sampler}, {scene->depth_color, scene->sampler},
            {scene->normal, scene->sampler}
        };
        SDL_BindGPUFragmentSamplers(pass, 0, samples, SDL_arraysize(samples));
        SDL_PushGPUFragmentUniformData(commands, 0, &uniforms, sizeof(uniforms));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        result = scene->fogged;
    }
    if (scene->sky_active && !scene->sky.star_only) {
        SDL_GPUColorTargetInfo target = {
            .texture = native_texture(result), .load_op = SDL_GPU_LOADOP_LOAD,
            .store_op = SDL_GPU_STOREOP_STORE
        };
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        draw_sky_in_pass(scene, commands, pass, 1);
        SDL_EndGPURenderPass(pass);
    }
    for (size_t i = 0; i < scene->draw_count; ++i) {
        if (scene->draws[i].kind != DRAW_PARTICLE) continue;
        SDL_GPUColorTargetInfo target = {
            .texture = native_texture(result), .load_op = SDL_GPU_LOADOP_LOAD,
            .store_op = SDL_GPU_STOREOP_STORE
        };
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_GPUBufferBinding binding = {.buffer = scene->buffer};
        SDL_BindGPUGraphicsPipeline(pass, scene->particle_pipeline);
        SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
        for (; i < scene->draw_count; ++i) {
            const Draw *draw = &scene->draws[i];
            if (draw->kind != DRAW_PARTICLE) continue;
            SDL_ScaleMode mode = SDL_SCALEMODE_NEAREST;
            SDL_GetTextureScaleMode(draw->texture, &mode);
            SDL_GPUTextureSamplerBinding samples[] = {
                {sample_texture(scene, draw->texture),
                 mode == SDL_SCALEMODE_NEAREST ? scene->sampler : scene->linear_sampler},
                {scene->depth_color, scene->sampler}
            };
            SDL_BindGPUFragmentSamplers(pass, 0, samples, SDL_arraysize(samples));
            SDL_DrawGPUPrimitives(pass, draw->count, 1, draw->first, 0);
        }
        SDL_EndGPURenderPass(pass);
        break;
    }
    ok = SDL_SubmitGPUCommandBuffer(commands);
    commands = NULL;
    if (ok) {
        SDL_FRect destination = {0, 0, scene->width, scene->height};
        ok = SDL_RenderTexture(scene->renderer, result, NULL, &destination);
    }
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (!ok) gpu_error("Cannot render 3D scene");
    return ok;
}

