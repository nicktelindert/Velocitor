#include "gpu_scene.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flight_vertex.h"
#include "flight_fragment.h"
#include "ao_vert.h"
#include "ao_frag.h"
#include "ao_composite_frag.h"
#include "fog_frag.h"
#include "easu_frag.h"
#include "rcas_frag.h"
#include "particle_frag.h"
#include "terrain_vert.h"
#include "terrain_frag.h"
#include "cloud_vert.h"
#include "cloud_frag.h"
#include "ui_sharp_frag.h"

#ifdef TV_ENABLE_MSL_SHADERS
#include "flight_vertex_msl.h"
#include "flight_fragment_msl.h"
#include "ao_vert_msl.h"
#include "ao_frag_msl.h"
#include "ao_composite_frag_msl.h"
#include "fog_frag_msl.h"
#include "easu_frag_msl.h"
#include "rcas_frag_msl.h"
#include "particle_frag_msl.h"
#include "terrain_vert_msl.h"
#include "terrain_frag_msl.h"
#include "cloud_vert_msl.h"
#include "cloud_frag_msl.h"
#include "ui_sharp_frag_msl.h"
#define TV_MSL(symbol) (symbol)
#else
#define TV_MSL(symbol) NULL
#endif

#define SCENE_PROPERTY "Velocitor.gpu.scene"
#define TEXTURE_OWNER_PROPERTY "Velocitor.gpu.texture_owner"

typedef struct {
    float cell[2], corner[2];
} CloudVertex;

typedef struct {
    SDL_Texture *texture;
    Uint32 first, count;
    int kind;
} Draw;

struct TvGpuScene {
    SDL_Renderer *renderer;
    SDL_GPUDevice *device;
    SDL_GPUGraphicsPipeline *pipeline, *ao_pipeline, *composite_pipeline, *fog_pipeline;
    SDL_GPUGraphicsPipeline *terrain_pipeline, *particle_pipeline, *cloud_pipeline;
    SDL_GPUGraphicsPipeline *easu_pipeline, *rcas_pipeline, *ui_pipeline;
    SDL_GPUSampler *sampler, *linear_sampler, *surface_sampler;
    SDL_GPUTexture *depth, *normal, *ao;
    SDL_Texture *color, *composite, *fogged, *white;
    /* The FSR1 frame upscale targets at the output resolution; the scene
       itself renders at the size tv_gpu_scene_begin received. The requested
       output size and the size the targets were created at are tracked
       separately: the request arrives between begin and end. */
    SDL_Texture *upscaled, *sharpened;
    int output_width, output_height, created_width, created_height;
    float rcas_sharpness;
    /* The 4x UI pass: the 1280x800 target the 2D UI draws into (at render
       scale 4), the sampler copy the sharp-bilinear pass reads, the upload
       staging and the upscaled presentation target. */
    SDL_Texture *ui_source, *ui_upscaled;
    SDL_GPUTexture *ui_image;
    SDL_GPUTransferBuffer *ui_transfer;
    int ui_width, ui_height, ui_active;
    /* MSAA: the scene renders into multisample targets that resolve into
       the 1x textures; the depth also lands in an R32F colour target so the
       AO and fog passes keep a sampleable depth input. */
    int msaa;
    SDL_GPUTexture *color_msaa, *normal_msaa, *depth_color_msaa, *depth_msaa;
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
    float ao_focal;
    float fog_focal;
    TvGpuFog fog;
};

static int gpu_error(const char *operation)
{
    fprintf(stderr, "%s: %s\n", operation, SDL_GetError());
    return 0;
}

/* The IEEE bit pattern of a float, for the FSR1 constant layout. */
static Uint32 float_bits(float value)
{
    Uint32 bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static void SDLCALL release_texture(void *userdata, void *value)
{
    SDL_ReleaseGPUTexture(userdata, value);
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
        SDL_DestroyTexture(texture);
        return NULL;
    }
    return texture;
}

static SDL_GPUTexture *native_texture(SDL_Texture *texture)
{
    return SDL_GetPointerProperty(SDL_GetTextureProperties(texture),
                                  SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL);
}

/* The render preset for the next tv_gpu_scene_create: the MSAA sample count
   and the anisotropy level that come with the FSR1 frame upscale. */
static struct {
    int msaa_samples, anisotropy;
} render_preset;

void tv_gpu_scene_preset(int msaa_samples, int anisotropy)
{
    render_preset.msaa_samples = msaa_samples;
    render_preset.anisotropy = anisotropy;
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
                                        const char *msl, SDL_GPUShaderStage stage,
                                        Uint32 samplers, Uint32 uniforms)
{
    SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device);
    SDL_GPUShaderCreateInfo info = {
        .stage = stage, .num_samplers = samplers, .num_uniform_buffers = uniforms
    };
    if (msl && (formats & SDL_GPU_SHADERFORMAT_MSL)) {
        info.code = (const Uint8 *)msl;
        info.code_size = strlen(msl);
        info.entrypoint = "main0";
        info.format = SDL_GPU_SHADERFORMAT_MSL;
    } else {
        info.code = (const Uint8 *)spirv;
        info.code_size = spirv_size;
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    }
    return SDL_CreateGPUShader(device, &info);
}

static SDL_GPUGraphicsPipeline *postprocess_pipeline(SDL_GPUDevice *device, const void *code,
                                                      size_t code_size, const char *msl,
                                                      Uint32 samplers, SDL_GPUTextureFormat format)
{
    SDL_GPUShader *vertex = create_gpu_shader(device, tv_ao_vert_shader, sizeof(tv_ao_vert_shader),
                                              TV_MSL(tv_ao_vert_shader_msl),
                                              SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fragment = create_gpu_shader(device, code, code_size, msl,
                                                SDL_GPU_SHADERSTAGE_FRAGMENT, samplers, 1);
    SDL_GPUGraphicsPipeline *result = NULL;
    if (vertex && fragment) {
        SDL_GPUColorTargetDescription color = {.format = format};
        SDL_GPUGraphicsPipelineCreateInfo pipeline = {
            .vertex_shader = vertex, .fragment_shader = fragment,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
            .multisample_state = {.sample_count = SDL_GPU_SAMPLECOUNT_1},
            .target_info = {.color_target_descriptions = &color, .num_color_targets = 1}
        };
        result = SDL_CreateGPUGraphicsPipeline(device, &pipeline);
    }
    if (vertex) SDL_ReleaseGPUShader(device, vertex);
    if (fragment) SDL_ReleaseGPUShader(device, fragment);
    return result;
}

TvGpuScene *tv_gpu_scene_create(SDL_Renderer *renderer)
{
    TvGpuScene *scene = calloc(1, sizeof(*scene));
    SDL_GPUShader *vertex = NULL, *fragment = NULL, *particle_fragment = NULL;
    if (!scene) { SDL_SetError("Cannot allocate 3D renderer"); goto fail; }
    scene->renderer = renderer;
    scene->device = SDL_GetGPURendererDevice(renderer);
    if (!scene->device) goto fail;
    vertex = create_gpu_shader(scene->device, tv_flight_vertex_shader, sizeof(tv_flight_vertex_shader),
                               TV_MSL(tv_flight_vertex_shader_msl), SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    fragment = create_gpu_shader(scene->device, tv_flight_fragment_shader, sizeof(tv_flight_fragment_shader),
                                 TV_MSL(tv_flight_fragment_shader_msl), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    particle_fragment = create_gpu_shader(scene->device, tv_particle_frag_shader, sizeof(tv_particle_frag_shader),
                                          TV_MSL(tv_particle_frag_shader_msl), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0);
    if (!vertex || !fragment || !particle_fragment) goto fail;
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
    /* The third colour target carries the window-space depth: the AO and fog
       passes sample it instead of the depth texture, which keeps working
       when the scene targets are multisample (MSAA textures cannot be
       sampled). */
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
       {.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT}};
    /* MSAA and anisotropy come with the FSR1 frame upscale preset (see
       tv_gpu_scene_preset): the quality preset renders at half resolution
       with 8 samples and 16x AF, the performance preset at quarter
       resolution with 4 samples and 8x AF (validated against the device,
       with fallbacks). */
    int msaa = render_preset.msaa_samples, anisotropy = render_preset.anisotropy;
    if (msaa > SDL_GPU_SAMPLECOUNT_1) {
        SDL_GPUSampleCount wanted = msaa, fallback = msaa == SDL_GPU_SAMPLECOUNT_8
            ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1;
        if (!SDL_GPUTextureSupportsSampleCount(scene->device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, wanted)) {
            msaa = SDL_GPUTextureSupportsSampleCount(scene->device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                                     fallback) ? fallback : SDL_GPU_SAMPLECOUNT_1;
            anisotropy = msaa > SDL_GPU_SAMPLECOUNT_1 ? anisotropy : 0;
        }
    }
    scene->msaa = msaa;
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
    scene->pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &pipeline);
    /* Particles always draw after AO and fog into the 1x target, sampling
       depth_color so both native and MSAA presets produce identical shots. */
    {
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
    SDL_ReleaseGPUShader(scene->device, particle_fragment); particle_fragment = NULL;
    vertex = create_gpu_shader(scene->device, tv_terrain_vert_shader, sizeof(tv_terrain_vert_shader),
                               TV_MSL(tv_terrain_vert_shader_msl), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    fragment = create_gpu_shader(scene->device, tv_terrain_frag_shader, sizeof(tv_terrain_frag_shader),
                                 TV_MSL(tv_terrain_frag_shader_msl), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    if (!vertex || !fragment) goto fail;
    SDL_GPUVertexBufferDescription terrain_buffer = {
        .slot = 0, .pitch = sizeof(TvGpuTerrainVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX
    };
    SDL_GPUVertexAttribute terrain_attributes[] = {
        {.location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(TvGpuTerrainVertex, position)},
        {.location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(TvGpuTerrainVertex, uv)},
        {.location = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, .offset = offsetof(TvGpuTerrainVertex, color)}
    };
    pipeline.vertex_shader = vertex;
    pipeline.fragment_shader = fragment;
    pipeline.vertex_input_state = (SDL_GPUVertexInputState){&terrain_buffer, 1, terrain_attributes, SDL_arraysize(terrain_attributes)};
    scene->terrain_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &pipeline);
    SDL_ReleaseGPUShader(scene->device, vertex); vertex = NULL;
    SDL_ReleaseGPUShader(scene->device, fragment); fragment = NULL;
    /* Cloud deck pipeline: draws inside the scene pass before fog with write
       masks disabled on the normal and depth-colour targets. */
    vertex = create_gpu_shader(scene->device, tv_cloud_vert_shader, sizeof(tv_cloud_vert_shader),
                               TV_MSL(tv_cloud_vert_shader_msl), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    fragment = create_gpu_shader(scene->device, tv_cloud_frag_shader, sizeof(tv_cloud_frag_shader),
                                 TV_MSL(tv_cloud_frag_shader_msl), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    if (!vertex || !fragment) goto fail;
    {
        SDL_GPUVertexBufferDescription cloud_buffer = {
            .slot = 0, .pitch = sizeof(CloudVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX
        };
        SDL_GPUVertexAttribute cloud_attributes[] = {
            {.location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(CloudVertex, cell)},
            {.location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(CloudVertex, corner)}
        };
        SDL_GPUColorTargetDescription cloud_colors[3] = {colors[0], colors[1], colors[2]};
        cloud_colors[1].blend_state.enable_color_write_mask = true;
        cloud_colors[1].blend_state.color_write_mask = 0;
        cloud_colors[2].blend_state.enable_color_write_mask = true;
        cloud_colors[2].blend_state.color_write_mask = 0;
        SDL_GPUGraphicsPipelineCreateInfo cloud_info = pipeline;
        cloud_info.vertex_shader = vertex;
        cloud_info.fragment_shader = fragment;
        cloud_info.vertex_input_state = (SDL_GPUVertexInputState){
            &cloud_buffer, 1, cloud_attributes, SDL_arraysize(cloud_attributes)
        };
        cloud_info.depth_stencil_state.enable_depth_write = false;
        cloud_info.target_info.color_target_descriptions = cloud_colors;
        scene->cloud_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &cloud_info);
    }
    SDL_ReleaseGPUShader(scene->device, vertex); vertex = NULL;
    SDL_ReleaseGPUShader(scene->device, fragment); fragment = NULL;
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
    /* The surface sampler for the 3D geometry textures: bilinear with
       mipmaps and anisotropic filtering, per the render preset. */
    SDL_GPUSamplerCreateInfo surface_info = sampler;
    surface_info.min_filter = SDL_GPU_FILTER_LINEAR;
    surface_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    surface_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    surface_info.enable_anisotropy = anisotropy > 0;
    surface_info.max_anisotropy = (float)anisotropy;
    scene->surface_sampler = SDL_CreateGPUSampler(scene->device, &surface_info);
    if (!scene->surface_sampler) {
        /* The device may not expose the anisotropy feature; bilinear alone
           still beats nearest for the 3D surfaces. */
        fprintf(stderr, "[fsr-debug] anisotropy %d failed: %s\n", anisotropy, SDL_GetError());
        surface_info.enable_anisotropy = false;
        scene->surface_sampler = SDL_CreateGPUSampler(scene->device, &surface_info);
    }
    scene->ao_pipeline = postprocess_pipeline(scene->device, tv_ao_frag_shader,
        sizeof(tv_ao_frag_shader), TV_MSL(tv_ao_frag_shader_msl), 2, SDL_GPU_TEXTUREFORMAT_R8_UNORM);
    scene->composite_pipeline = postprocess_pipeline(scene->device, tv_ao_composite_frag_shader,
        sizeof(tv_ao_composite_frag_shader), TV_MSL(tv_ao_composite_frag_shader_msl), 4, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->fog_pipeline = postprocess_pipeline(scene->device, tv_fog_frag_shader,
        sizeof(tv_fog_frag_shader), TV_MSL(tv_fog_frag_shader_msl), 3, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->easu_pipeline = postprocess_pipeline(scene->device, tv_easu_frag_shader,
        sizeof(tv_easu_frag_shader), TV_MSL(tv_easu_frag_shader_msl), 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->rcas_pipeline = postprocess_pipeline(scene->device, tv_rcas_frag_shader,
        sizeof(tv_rcas_frag_shader), TV_MSL(tv_rcas_frag_shader_msl), 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->ui_pipeline = postprocess_pipeline(scene->device, tv_ui_sharp_frag_shader,
        sizeof(tv_ui_sharp_frag_shader), TV_MSL(tv_ui_sharp_frag_shader_msl), 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->rcas_sharpness = 0.25f;
    if (!scene->pipeline || !scene->particle_pipeline || !scene->terrain_pipeline
        || !scene->cloud_pipeline || !scene->sampler || !scene->linear_sampler
        || !scene->surface_sampler || !scene->ao_pipeline || !scene->composite_pipeline
        || !scene->fog_pipeline || !scene->easu_pipeline || !scene->rcas_pipeline
        || !scene->ui_pipeline
        || !SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SCENE_PROPERTY, scene)) goto fail;
    SDL_Surface *white = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    if (!white) goto fail;
    memset(white->pixels, 255, 4);
    scene->white = tv_gpu_texture_from_surface(renderer, white);
    SDL_DestroySurface(white);
    if (!scene->white) goto fail;
    return scene;
fail:
    gpu_error("Cannot create native 3D renderer");
    if (scene && scene->device && particle_fragment)
        SDL_ReleaseGPUShader(scene->device, particle_fragment);
    cleanup_scene(scene, vertex, fragment, scene ? scene->device : NULL);
    tv_gpu_scene_destroy(scene);
    return NULL;
}

void cleanup_scene(TvGpuScene *scene, SDL_GPUShader *vertex, SDL_GPUShader *fragment, SDL_GPUDevice *device) {
    if (scene && scene->device) {
        if (vertex) SDL_ReleaseGPUShader(device, vertex);
        if (fragment) SDL_ReleaseGPUShader(device, fragment);
    }
}

void tv_gpu_scene_destroy(TvGpuScene *scene)
{
    if (!scene) return;
    if (tv_gpu_scene_get(scene->renderer) == scene)
        SDL_ClearProperty(SDL_GetRendererProperties(scene->renderer), SCENE_PROPERTY);
    SDL_DestroyTexture(scene->color);
    SDL_DestroyTexture(scene->composite);
    SDL_DestroyTexture(scene->fogged);
    SDL_DestroyTexture(scene->white);
    if (scene->depth) SDL_ReleaseGPUTexture(scene->device, scene->depth);
    if (scene->normal) SDL_ReleaseGPUTexture(scene->device, scene->normal);
    if (scene->ao) SDL_ReleaseGPUTexture(scene->device, scene->ao);
    if (scene->depth_color) SDL_ReleaseGPUTexture(scene->device, scene->depth_color);
    if (scene->color_msaa) SDL_ReleaseGPUTexture(scene->device, scene->color_msaa);
    if (scene->normal_msaa) SDL_ReleaseGPUTexture(scene->device, scene->normal_msaa);
    if (scene->depth_color_msaa) SDL_ReleaseGPUTexture(scene->device, scene->depth_color_msaa);
    if (scene->depth_msaa) SDL_ReleaseGPUTexture(scene->device, scene->depth_msaa);
    if (scene->buffer) SDL_ReleaseGPUBuffer(scene->device, scene->buffer);
    if (scene->terrain_index_buffer) SDL_ReleaseGPUBuffer(scene->device, scene->terrain_index_buffer);
    if (scene->terrain_index_transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->terrain_index_transfer);
    if (scene->cloud_buffer) SDL_ReleaseGPUBuffer(scene->device, scene->cloud_buffer);
    tv_gpu_scene_terrain_clear(scene);
    if (scene->transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->transfer);
    if (scene->sampler) SDL_ReleaseGPUSampler(scene->device, scene->sampler);
    if (scene->linear_sampler) SDL_ReleaseGPUSampler(scene->device, scene->linear_sampler);
    if (scene->surface_sampler) SDL_ReleaseGPUSampler(scene->device, scene->surface_sampler);
    if (scene->pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->pipeline);
    if (scene->particle_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->particle_pipeline);
    if (scene->terrain_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->terrain_pipeline);
    if (scene->cloud_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->cloud_pipeline);
    if (scene->ao_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->ao_pipeline);
    if (scene->composite_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->composite_pipeline);
    if (scene->fog_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->fog_pipeline);
    if (scene->easu_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->easu_pipeline);
    if (scene->rcas_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->rcas_pipeline);
    if (scene->ui_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->ui_pipeline);
    SDL_DestroyTexture(scene->upscaled);
    SDL_DestroyTexture(scene->sharpened);
    SDL_DestroyTexture(scene->ui_source);
    SDL_DestroyTexture(scene->ui_upscaled);
    if (scene->ui_image) SDL_ReleaseGPUTexture(scene->device, scene->ui_image);
    if (scene->ui_transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->ui_transfer);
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
        /* The sampleable depth copy: the AO and fog passes read the window
           depth from this colour target. */
        info.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
        SDL_GPUTexture *depth_color = SDL_CreateGPUTexture(scene->device, &info);
        SDL_GPUTexture *color_msaa = NULL, *normal_msaa = NULL, *depth_color_msaa = NULL,
            *depth_msaa = NULL;
        if (scene->msaa > 1) {
            info.sample_count = scene->msaa;
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            color_msaa = SDL_CreateGPUTexture(scene->device, &info);
            info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
            normal_msaa = SDL_CreateGPUTexture(scene->device, &info);
            info.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
            depth_color_msaa = SDL_CreateGPUTexture(scene->device, &info);
            info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
            info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
            depth_msaa = SDL_CreateGPUTexture(scene->device, &info);
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        }
        info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        info.width = (width + 1) / 2; info.height = (height + 1) / 2;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        SDL_GPUTexture *ao = SDL_CreateGPUTexture(scene->device, &info);
        if (!depth || !color || !composite || !fogged || !normal || !ao || !depth_color
            || (scene->msaa > 1 && (!color_msaa || !normal_msaa || !depth_color_msaa || !depth_msaa))
            || !SDL_SetTextureBlendMode(color, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(color, SDL_SCALEMODE_NEAREST)
            || !SDL_SetTextureBlendMode(composite, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(composite, SDL_SCALEMODE_NEAREST)
            || !SDL_SetTextureBlendMode(fogged, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(fogged, SDL_SCALEMODE_NEAREST)) {
            gpu_error("Cannot resize 3D targets");
            if (depth) SDL_ReleaseGPUTexture(scene->device, depth);
            if (normal) SDL_ReleaseGPUTexture(scene->device, normal);
            if (ao) SDL_ReleaseGPUTexture(scene->device, ao);
            if (depth_color) SDL_ReleaseGPUTexture(scene->device, depth_color);
            if (color_msaa) SDL_ReleaseGPUTexture(scene->device, color_msaa);
            if (normal_msaa) SDL_ReleaseGPUTexture(scene->device, normal_msaa);
            if (depth_color_msaa) SDL_ReleaseGPUTexture(scene->device, depth_color_msaa);
            if (depth_msaa) SDL_ReleaseGPUTexture(scene->device, depth_msaa);
            SDL_DestroyTexture(color);
            SDL_DestroyTexture(composite);
            SDL_DestroyTexture(fogged);
            return 0;
        }
        SDL_DestroyTexture(scene->color);
        SDL_DestroyTexture(scene->composite);
        SDL_DestroyTexture(scene->fogged);
        if (scene->depth) SDL_ReleaseGPUTexture(scene->device, scene->depth);
        if (scene->normal) SDL_ReleaseGPUTexture(scene->device, scene->normal);
        if (scene->ao) SDL_ReleaseGPUTexture(scene->device, scene->ao);
        if (scene->depth_color) SDL_ReleaseGPUTexture(scene->device, scene->depth_color);
        if (scene->color_msaa) SDL_ReleaseGPUTexture(scene->device, scene->color_msaa);
        if (scene->normal_msaa) SDL_ReleaseGPUTexture(scene->device, scene->normal_msaa);
        if (scene->depth_color_msaa) SDL_ReleaseGPUTexture(scene->device, scene->depth_color_msaa);
        if (scene->depth_msaa) SDL_ReleaseGPUTexture(scene->device, scene->depth_msaa);
        scene->color = color;
        scene->composite = composite;
        scene->fogged = fogged;
        scene->depth = depth;
        scene->normal = normal;
        scene->ao = ao;
        scene->depth_color = depth_color;
        scene->color_msaa = color_msaa;
        scene->normal_msaa = normal_msaa;
        scene->depth_color_msaa = depth_color_msaa;
        scene->depth_msaa = depth_msaa;
        scene->width = width; scene->height = height;
    }
    scene->vertex_count = scene->draw_count = 0;
    scene->terrain_index_count = 0;
    scene->terrain_camera_set = 0;
    scene->terrain_drawn = 0;
    scene->cloud_camera_set = 0;
    scene->ao_focal = 0;
    scene->fog_focal = 0;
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
    if (!draw || draw->kind != kind || draw->texture != texture) {
        draw = &scene->draws[scene->draw_count++];
        *draw = (Draw){texture, (Uint32)scene->vertex_count, 0, kind};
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

int tv_gpu_scene_particle(TvGpuScene *scene, SDL_Texture *texture,
                          const TvGpuVertex *vertices, size_t count)
{
    return queue_polygon(scene, texture, vertices, count, DRAW_PARTICLE);
}

void tv_gpu_scene_terrain_clear(TvGpuScene *scene)
{
    if (scene && scene->terrain_buffer) {
        SDL_ReleaseGPUBuffer(scene->device, scene->terrain_buffer);
        scene->terrain_buffer = NULL;
        scene->terrain_vertex_count = 0;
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
    scene->draws[scene->draw_count++] = (Draw){texture, 0, scene->cloud_vertex_count, DRAW_CLOUD};
    return 1;
}

int tv_gpu_scene_terrain_tile(TvGpuScene *scene, SDL_Texture *texture, unsigned tile, unsigned vertices_per_tile)
{
    size_t first = (size_t)tile * vertices_per_tile;
    if (!scene || !scene->active || !scene->terrain_camera_set || !texture
        || !native_texture(texture) || !vertices_per_tile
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
    if (draw && draw->kind == DRAW_TERRAIN && draw->texture == texture) {
        draw->count += vertices_per_tile;
    } else {
        scene->draws[scene->draw_count++] = (Draw){
            texture, (Uint32)scene->terrain_index_count, vertices_per_tile, DRAW_TERRAIN
        };
    }
    for (unsigned v = 0; v < vertices_per_tile; ++v)
        scene->terrain_indices[scene->terrain_index_count++] = (Uint32)(first + v);
    scene->terrain_drawn = 1;
    return 1;
}

int tv_gpu_scene_end(TvGpuScene *scene)
{
    SDL_GPUCommandBuffer *commands = NULL;
    int ok = 0;
    if (!scene->active) { SDL_SetError("No active 3D scene"); return gpu_error("Cannot finish 3D scene"); }
    scene->active = 0;
    /* Encode prior SDL draws before cycling the shared color target. SDL's GPU
       renderer submits at Present, so this pass never reads SDL-owned targets. */
    if (!SDL_FlushRenderer(scene->renderer)) goto done;
    /* The queued 2D draws may carry the FSR1 render scale; the presentation
       below works in output coordinates. */
    SDL_SetRenderScale(scene->renderer, 1.0f, 1.0f);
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
    SDL_GPUColorTargetInfo colors[3] = {
        {.load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .cycle = true},
        {.load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .cycle = true},
        {.load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .cycle = true}
    };
    colors[0].texture = native_texture(scene->color);
    colors[1].texture = scene->normal;
    colors[2].texture = scene->depth_color;
    SDL_GPUDepthStencilTargetInfo depth = {
        .texture = scene->depth, .clear_depth = 0, .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE, .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true
    };
    if (scene->msaa > 1) {
        /* The multisample scene targets resolve into the 1x textures the
           postprocess passes sample; the depth itself is not needed after
           the pass (the particles draw inside it). */
        colors[0].texture = scene->color_msaa;
        colors[0].resolve_texture = native_texture(scene->color);
        colors[0].store_op = SDL_GPU_STOREOP_RESOLVE;
        colors[1].texture = scene->normal_msaa;
        colors[1].resolve_texture = scene->normal;
        colors[1].store_op = SDL_GPU_STOREOP_RESOLVE;
        colors[2].texture = scene->depth_color_msaa;
        colors[2].resolve_texture = scene->depth_color;
        colors[2].store_op = SDL_GPU_STOREOP_RESOLVE;
        depth.texture = scene->depth_msaa;
        depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    }
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, colors, SDL_arraysize(colors), &depth);
    if (!pass) goto done;
    int bound_kind = -1;
    for (size_t i = 0; i < scene->draw_count; ++i) {
        const Draw *draw = &scene->draws[i];
        if (draw->kind == DRAW_PARTICLE) continue;
        if (bound_kind != draw->kind) {
            SDL_GPUBufferBinding binding = {
                .buffer = draw->kind == DRAW_TERRAIN ? scene->terrain_buffer
                        : draw->kind == DRAW_CLOUD ? scene->cloud_buffer : scene->buffer
            };
            SDL_BindGPUGraphicsPipeline(pass,
                draw->kind == DRAW_TERRAIN ? scene->terrain_pipeline
              : draw->kind == DRAW_CLOUD ? scene->cloud_pipeline : scene->pipeline);
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            if (draw->kind == DRAW_TERRAIN) {
                SDL_GPUBufferBinding ib = {.buffer = scene->terrain_index_buffer};
                SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
                if (scene->terrain_camera_set)
                    SDL_PushGPUVertexUniformData(commands, 0, &scene->terrain_camera,
                                                 sizeof(scene->terrain_camera));
            } else if (draw->kind == DRAW_CLOUD && scene->cloud_camera_set) {
                SDL_PushGPUVertexUniformData(commands, 0, &scene->cloud_camera,
                                             sizeof(scene->cloud_camera));
            }
            bound_kind = draw->kind;
        }
        /* The anisotropic surface sampler belongs to the FSR1 render path;
           the native resolution path keeps nearest for pixel-exact output,
           and the cloud density map uses linear filtering when requested. */
        SDL_GPUSampler *draw_sampler = scene->msaa > 1 ? scene->surface_sampler : scene->sampler;
        if (draw->kind == DRAW_CLOUD) {
            SDL_ScaleMode mode = SDL_SCALEMODE_NEAREST;
            SDL_GetTextureScaleMode(draw->texture, &mode);
            draw_sampler = mode == SDL_SCALEMODE_NEAREST && scene->msaa <= 1
                         ? scene->sampler : scene->linear_sampler;
        }
        SDL_GPUTextureSamplerBinding sample = {native_texture(draw->texture), draw_sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
        if (draw->kind == DRAW_TERRAIN)
            SDL_DrawGPUIndexedPrimitives(pass, draw->count, 1, draw->first, 0, 0);
        else
            SDL_DrawGPUPrimitives(pass, draw->count, 1, draw->first, 0);
    }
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
    if (scene->fog_focal > 0) {
        struct {
            float projection[4];
            TvGpuFog fog;
        } uniforms = {
            {scene->width / (2 * scene->fog_focal), scene->height / (2 * scene->fog_focal), 0, 0},
            scene->fog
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
                {native_texture(draw->texture),
                 mode == SDL_SCALEMODE_NEAREST ? scene->sampler : scene->linear_sampler},
                {scene->depth_color, scene->sampler}
            };
            SDL_BindGPUFragmentSamplers(pass, 0, samples, SDL_arraysize(samples));
            SDL_DrawGPUPrimitives(pass, draw->count, 1, draw->first, 0);
        }
        SDL_EndGPURenderPass(pass);
        break;
    }
    /* FSR1: when an output resolution is set and the scene rendered below
       it, EASU upscales the frame and RCAS sharpens it at the output
       resolution (the AMD FidelityFX-FSR1 order). The scene colour is
       premultiplied; the shaders carry the alpha through untouched. */
    int output_width = scene->output_width ? scene->output_width : scene->width;
    int output_height = scene->output_height ? scene->output_height : scene->height;
    if (scene->output_width && (output_width != scene->width || output_height != scene->height)) {
        if (output_width != scene->created_width || output_height != scene->created_height) {
            SDL_GPUTextureCreateInfo info = {
                .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                .width = (Uint32)output_width, .height = (Uint32)output_height,
                .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1
            };
            SDL_GPUTexture *gpu = SDL_CreateGPUTexture(scene->device, &info);
            SDL_Texture *upscaled = gpu ? wrap_texture(scene->renderer, scene->device, gpu,
                                                       output_width, output_height) : NULL;
            gpu = SDL_CreateGPUTexture(scene->device, &info);
            SDL_Texture *sharpened = gpu ? wrap_texture(scene->renderer, scene->device, gpu,
                                                        output_width, output_height) : NULL;
            if (!upscaled || !sharpened
                || !SDL_SetTextureBlendMode(upscaled, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
                || !SDL_SetTextureScaleMode(upscaled, SDL_SCALEMODE_NEAREST)
                || !SDL_SetTextureBlendMode(sharpened, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
                || !SDL_SetTextureScaleMode(sharpened, SDL_SCALEMODE_NEAREST)) {
                gpu_error("Cannot resize the FSR1 targets");
                if (upscaled) SDL_DestroyTexture(upscaled);
                if (sharpened) SDL_DestroyTexture(sharpened);
                goto done;
            }
            SDL_DestroyTexture(scene->upscaled);
            SDL_DestroyTexture(scene->sharpened);
            scene->upscaled = upscaled;
            scene->sharpened = sharpened;
            scene->created_width = output_width;
            scene->created_height = output_height;
        }
        /* The EASU constants (FsrEasuCon): the output integer position maps
           into the source through the scale and the half-texel centring. */
        Uint32 con[16] = {
            float_bits((float)scene->width / output_width),
            float_bits((float)scene->height / output_height),
            float_bits(.5f * scene->width / output_width - .5f),
            float_bits(.5f * scene->height / output_height - .5f),
            float_bits(1.0f / scene->width), float_bits(1.0f / scene->height),
            float_bits(1.0f / scene->width), float_bits(-1.0f / scene->height),
            float_bits(-1.0f / scene->width), float_bits(2.0f / scene->height),
            float_bits(1.0f / scene->width), float_bits(2.0f / scene->height),
            0, float_bits(4.0f / scene->height), 0, 0};
        SDL_GPUColorTargetInfo target = {
            .texture = native_texture(scene->upscaled), .load_op = SDL_GPU_LOADOP_DONT_CARE,
            .store_op = SDL_GPU_STOREOP_STORE, .cycle = true
        };
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->easu_pipeline);
        SDL_GPUTextureSamplerBinding sample = {native_texture(result), scene->sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
        SDL_PushGPUFragmentUniformData(commands, 0, con, sizeof(con));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        /* The RCAS constant (FsrRcasCon): the sharpness in stops as
           exp2(-stops), bit-cast for the shader. */
        Uint32 rcon[4] = {float_bits(exp2f(-scene->rcas_sharpness)), 0, 0, 0};
        target.texture = native_texture(scene->sharpened);
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->rcas_pipeline);
        sample.texture = native_texture(scene->upscaled);
        SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
        SDL_PushGPUFragmentUniformData(commands, 0, rcon, sizeof(rcon));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        result = scene->sharpened;
    }
    ok = SDL_SubmitGPUCommandBuffer(commands);
    commands = NULL;
    if (ok) {
        SDL_FRect destination = {0, 0, output_width, output_height};
        ok = SDL_RenderTexture(scene->renderer, result, NULL, &destination);
    }
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (!ok) gpu_error("Cannot render 3D scene");
    return ok;
}

/* The RCAS sharpness in stops for the FSR1 frame upscale: 0 is maximum,
   higher is milder. */
void tv_gpu_scene_sharpness(TvGpuScene *scene, float stops)
{
    if (scene) scene->rcas_sharpness = stops;
}

/* Set the FSR1 output resolution; 0x0 presents the scene 1:1. */
void tv_gpu_scene_output_size(TvGpuScene *scene, int width, int height)
{
    if (!scene) return;
    scene->output_width = width;
    scene->output_height = height;
}

/* Catmull-Rom kernel: the same smoothing the menu font uses, for the UI
   bitmaps that the 4x UI pass presents 1:1. */
static double ui_kernel(double distance)
{
    if (distance < 0) distance = -distance;
    if (distance < 1.0) return (1.5 * distance - 2.5) * distance * distance + 1.0;
    if (distance < 2.0) return ((-0.5 * distance + 2.5) * distance - 4.0) * distance + 2.0;
    return 0.0;
}

/* Samples one RGBA channel run of `count` pixels at `stride` spacing; edge
   taps are clamped and the weights renormalised so borders stay solid. */
static void ui_sample_run(const unsigned char *pixels, int count, int stride,
                          double position, unsigned char *out)
{
    double weights[4], total = 0;
    int origin = (int)floor(position), i, c;
    for (i = 0; i < 4; ++i) {
        int index = origin + i - 1;
        if (index < 0) index = 0;
        if (index >= count) index = count - 1;
        weights[i] = ui_kernel(position - (origin + i - 1));
        total += weights[i];
    }
    for (c = 0; c < 4; ++c) {
        double value = 0;
        for (i = 0; i < 4; ++i) {
            int index = origin + i - 1;
            if (index < 0) index = 0;
            if (index >= count) index = count - 1;
            value += pixels[(size_t)index * stride + c] * weights[i];
        }
        out[c] = (unsigned char)(value / total + 0.5);
    }
}

/* Edge-preserving denoise for the dithered DOS artwork: the original
   error-diffusion jitter alternates palette-ramp colours a few steps apart,
   which a 4x resample would blow up into coarse colour speckle. Pixels that
   sit close to their neighbourhood average pull 50% toward it, while edges
   (a step larger than the threshold) stay untouched. */
static void ui_denoise(SDL_Surface *surface)
{
    const int threshold = 48;
    int width = surface->w, height = surface->h, x, y, c;
    unsigned char *copy = malloc((size_t)width * height * 4);
    if (!copy) return;
    memcpy(copy, surface->pixels, (size_t)width * height * 4);
    for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
        unsigned char *px = (unsigned char *)surface->pixels + (size_t)y * surface->pitch + (size_t)x * 4;
        int sum[3] = {0}, count = 0;
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            int nx = x + dx, ny = y + dy;
            if ((dx || dy) && nx >= 0 && nx < width && ny >= 0 && ny < height) {
                const unsigned char *np = copy + ((size_t)ny * width + nx) * 4;
                int step = abs(np[0] - px[0]) + abs(np[1] - px[1]) + abs(np[2] - px[2]);
                if (step < threshold * 3) {
                    sum[0] += np[0]; sum[1] += np[1]; sum[2] += np[2];
                    ++count;
                }
            }
        }
        if (count) for (c = 0; c < 3; ++c) {
            int average = (sum[c] + count / 2) / count;
            px[c] = (unsigned char)((px[c] + average) / 2);
        }
    }
    free(copy);
}

SDL_Surface *tv_gpu_ui_smooth_4x(SDL_Surface *surface)
{
    int width = surface->w, height = surface->h, x, y, c;
    SDL_Surface *smooth;
    unsigned char *horizontal;
    if (surface->format != SDL_PIXELFORMAT_RGBA32) return NULL;
    smooth = SDL_CreateSurface(width * 4, height * 4, SDL_PIXELFORMAT_RGBA32);
    horizontal = malloc((size_t)width * 4 * height * 4);
    if (!smooth || !horizontal) {
        SDL_DestroySurface(smooth);
        free(horizontal);
        return NULL;
    }
    ui_denoise(surface);
    for (y = 0; y < height; ++y) {
        const unsigned char *row = (const unsigned char *)surface->pixels + (size_t)y * surface->pitch;
        for (x = 0; x < width * 4; ++x)
            ui_sample_run(row, width, 4, (x + .5) / 4.0 - .5,
                          horizontal + ((size_t)y * width * 4 + x) * 4);
    }
    for (y = 0; y < height * 4; ++y) {
        unsigned char *out = (unsigned char *)smooth->pixels + (size_t)y * smooth->pitch;
        for (x = 0; x < width * 4; ++x)
            ui_sample_run(horizontal + (size_t)x * 4, height, width * 4 * 4,
                          (y + .5) / 4.0 - .5, out + (size_t)x * 4);
    }
    free(horizontal);
    return smooth;
}

int tv_gpu_ui_begin(TvGpuScene *scene)
{
    /* Re-beginning after an interrupted pass simply restarts the target; the
       stale content is cleared below. */
    if (!scene) return 0;
    if (!scene->ui_source) {
        scene->ui_source = SDL_CreateTexture(scene->renderer, SDL_PIXELFORMAT_RGBA32,
                                             SDL_TEXTUREACCESS_TARGET, TV_UI_WIDTH, TV_UI_HEIGHT);
        if (!scene->ui_source
            || !SDL_SetTextureBlendMode(scene->ui_source, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(scene->ui_source, SDL_SCALEMODE_NEAREST)) {
            SDL_DestroyTexture(scene->ui_source);
            scene->ui_source = NULL;
            return gpu_error("Cannot create the 4x UI target");
        }
    }
    if (!SDL_SetRenderTarget(scene->renderer, scene->ui_source)
        || !SDL_SetRenderViewport(scene->renderer, NULL)
        || !SDL_SetRenderClipRect(scene->renderer, NULL)
        /* The UI draws in original 320x200 coordinates and lands 4x in the
           target, where the Catmull-Rom-resampled bitmaps map 1:1. */
        || !SDL_SetRenderScale(scene->renderer, TV_UI_WIDTH / 320.0f, TV_UI_HEIGHT / 200.0f)
        || !SDL_SetRenderDrawBlendMode(scene->renderer, SDL_BLENDMODE_NONE)
        || !SDL_SetRenderDrawColor(scene->renderer, 0, 0, 0, 0)
        || !SDL_RenderClear(scene->renderer)) {
        SDL_SetRenderTarget(scene->renderer, NULL);
        return gpu_error("Cannot begin the 4x UI pass");
    }
    scene->ui_active = 1;
    return 1;
}

int tv_gpu_ui_end(TvGpuScene *scene, int output_width, int output_height,
                  const SDL_FRect *destination, int clear_outside)
{
    SDL_GPUCommandBuffer *commands = NULL;
    SDL_Surface *ui = NULL;
    int ok = 0;
    if (!scene || !scene->ui_active || output_width <= 0 || output_height <= 0) return 0;
    scene->ui_active = 0;
    /* Read the finished 320x200 target back while it is still bound: SDL's
       GPU renderer does not expose 2D-rendered target content to manually
       submitted command buffers, so the sharp-bilinear pass samples a plain
       uploaded copy of the target instead. */
    ui = SDL_RenderReadPixels(scene->renderer, NULL);
    if (!SDL_SetRenderScale(scene->renderer, 1.0f, 1.0f)
        || !SDL_SetRenderViewport(scene->renderer, NULL)
        || !SDL_SetRenderClipRect(scene->renderer, NULL)
        || !SDL_SetRenderDrawBlendMode(scene->renderer, SDL_BLENDMODE_NONE)
        || !SDL_SetRenderTarget(scene->renderer, NULL)
        || !SDL_FlushRenderer(scene->renderer)) {
        gpu_error("Cannot flush 320x200 UI target");
        goto done;
    }
    if (!ui || ui->w != TV_UI_WIDTH || ui->h != TV_UI_HEIGHT) {
        gpu_error("Cannot read back the 320x200 UI target");
        goto done;
    }
    if (!scene->ui_transfer) {
        SDL_GPUTransferBufferCreateInfo transfer = {
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = TV_UI_WIDTH * TV_UI_HEIGHT * 4
        };
        scene->ui_transfer = SDL_CreateGPUTransferBuffer(scene->device, &transfer);
        if (!scene->ui_transfer) {
            gpu_error("Cannot allocate UI transfer buffer");
            goto done;
        }
    }
    if (!scene->ui_image) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = TV_UI_WIDTH, .height = TV_UI_HEIGHT,
            .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        scene->ui_image = SDL_CreateGPUTexture(scene->device, &info);
        if (!scene->ui_image) {
            gpu_error("Cannot create UI sampler texture");
            goto done;
        }
    }
    if (output_width != scene->ui_width || output_height != scene->ui_height) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = (Uint32)output_width, .height = (Uint32)output_height,
            .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1
        };
        SDL_GPUTexture *gpu = SDL_CreateGPUTexture(scene->device, &info);
        SDL_Texture *upscaled = gpu ? wrap_texture(scene->renderer, scene->device, gpu,
                                                   output_width, output_height) : NULL;
        if (!upscaled
            || !SDL_SetTextureBlendMode(upscaled, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            || !SDL_SetTextureScaleMode(upscaled, SDL_SCALEMODE_NEAREST)) {
            SDL_DestroyTexture(upscaled);
            gpu_error("Cannot resize sharp-bilinear UI target");
            goto done;
        }
        SDL_DestroyTexture(scene->ui_upscaled);
        scene->ui_upscaled = upscaled;
        scene->ui_width = output_width;
        scene->ui_height = output_height;
    }
    SDL_FRect dst = destination ? *destination
                                : (SDL_FRect){0.0f, 0.0f, (float)output_width, (float)output_height};
    if (dst.w <= 0.0f || dst.h <= 0.0f) { ok = 1; goto done; }
    struct {
        float dst_rect[4];
        float src_scale[4];
    } uniforms = {
        {dst.x, dst.y, dst.w, dst.h},
        {(float)TV_UI_WIDTH, (float)TV_UI_HEIGHT,
         fmaxf(1.0f, floorf(dst.w / (float)TV_UI_WIDTH)),
         fmaxf(1.0f, floorf(dst.h / (float)TV_UI_HEIGHT))}
    };
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    {
        void *mapped = SDL_MapGPUTransferBuffer(scene->device, scene->ui_transfer, true);
        if (!mapped) goto done;
        for (int y = 0; y < TV_UI_HEIGHT; ++y)
            memcpy((unsigned char *)mapped + (size_t)y * TV_UI_WIDTH * 4,
                   (unsigned char *)ui->pixels + (size_t)y * ui->pitch, TV_UI_WIDTH * 4);
        SDL_UnmapGPUTransferBuffer(scene->device, scene->ui_transfer);
    }
    {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        if (!copy) goto done;
        SDL_GPUTextureTransferInfo source = {.transfer_buffer = scene->ui_transfer};
        SDL_GPUTextureRegion region = {.texture = scene->ui_image,
            .w = TV_UI_WIDTH, .h = TV_UI_HEIGHT, .d = 1};
        SDL_UploadToGPUTexture(copy, &source, &region, false);
        SDL_EndGPUCopyPass(copy);
    }
    SDL_GPUColorTargetInfo target = {
        .texture = native_texture(scene->ui_upscaled),
        .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
    if (!pass) goto done;
    SDL_BindGPUGraphicsPipeline(pass, scene->ui_pipeline);
    SDL_GPUTextureSamplerBinding sample = {scene->ui_image, scene->sampler};
    SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
    SDL_PushGPUFragmentUniformData(commands, 0, &uniforms, sizeof(uniforms));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    ok = SDL_SubmitGPUCommandBuffer(commands);
    commands = NULL;
    if (!ok) goto done;
    if (clear_outside && (!SDL_SetRenderDrawColor(scene->renderer, 0, 0, 0, 255)
                          || !SDL_RenderClear(scene->renderer))) {
        ok = 0;
        goto done;
    }
    SDL_FRect full = {0.0f, 0.0f, (float)output_width, (float)output_height};
    ok = SDL_RenderTexture(scene->renderer, scene->ui_upscaled, NULL, &full);
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    SDL_DestroySurface(ui);
    if (!ok) gpu_error("Cannot render sharp-bilinear UI pass");
    return ok;
}
