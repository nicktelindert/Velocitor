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
#include "upscale_frag.h"
#include "rcas_frag.h"
#include "terrain_vert.h"
#include "terrain_frag.h"

#define SCENE_PROPERTY "Velocitor.gpu.scene"
#define TEXTURE_OWNER_PROPERTY "Velocitor.gpu.texture_owner"

typedef struct {
    SDL_Texture *texture;
    Uint32 first, count;
    int kind;
} Draw;

struct TvGpuScene {
    SDL_Renderer *renderer;
    SDL_GPUDevice *device;
    SDL_GPUGraphicsPipeline *pipeline, *ao_pipeline, *composite_pipeline, *fog_pipeline;
    SDL_GPUGraphicsPipeline *upscale_pipeline, *rcas_pipeline;
    SDL_GPUGraphicsPipeline *terrain_pipeline, *particle_pipeline;
    SDL_GPUSampler *sampler;
    SDL_GPUTexture *depth, *normal, *ao;
    SDL_Texture *color, *composite, *fogged, *white;
    SDL_GPUBuffer *buffer;
    SDL_GPUBuffer *terrain_buffer;
    Uint32 terrain_vertex_count;
    TvGpuTerrainCamera terrain_camera;
    int terrain_camera_set, terrain_drawn;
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

TvGpuScene *tv_gpu_scene_get(SDL_Renderer *renderer)
{
    return SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SCENE_PROPERTY, NULL);
}

SDL_Texture *tv_gpu_texture_enhance(SDL_Renderer *renderer, SDL_Texture *original, int factor)
{
    /* The GPU texture enhancement: the edge-directed upscale pass followed
       by the RCAS sharpening pass, both rendering from the original GPU
       texture into a factor-times target. Returns NULL (with a message) so
       callers can fall back to the CPU xBRZ chain. */
    TvGpuScene *scene = tv_gpu_scene_get(renderer);
    SDL_GPUTexture *source, *upscaled = NULL, *final = NULL;
    SDL_GPUTransferBuffer *transfer = NULL;
    SDL_GPUCommandBuffer *commands = NULL;
    SDL_Texture *texture = NULL;
    int width, height;
    if (!scene || !original || factor < 2 || factor > 6) {
        SDL_SetError("GPU texture enhancement requires a 3D scene and a 2-6 factor");
        return NULL;
    }
    SDL_PropertiesID properties = SDL_GetTextureProperties(original);
    width = (int)SDL_GetNumberProperty(properties, SDL_PROP_TEXTURE_WIDTH_NUMBER, 0);
    height = (int)SDL_GetNumberProperty(properties, SDL_PROP_TEXTURE_HEIGHT_NUMBER, 0);
    source = native_texture(original);
    if (!source || width < 1 || height < 1) {
        SDL_SetError("GPU texture enhancement requires a sized texture");
        return NULL;
    }
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = (Uint32)width * factor, .height = (Uint32)height * factor,
        .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1
    };
    upscaled = SDL_CreateGPUTexture(scene->device, &info);
    final = upscaled ? SDL_CreateGPUTexture(scene->device, &info) : NULL;
    if (!upscaled || !final) goto done;
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    {
        struct {
            float source[4];
            float params[4];
        } uniforms = {{(float)width, (float)height, 0, 0}, {factor, 10.0f, 0, 0}};
        SDL_GPUColorTargetInfo target = {
            .texture = upscaled, .load_op = SDL_GPU_LOADOP_DONT_CARE,
            .store_op = SDL_GPU_STOREOP_STORE, .cycle = true
        };
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->upscale_pipeline);
        SDL_GPUTextureSamplerBinding sample = {source, scene->sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
        SDL_PushGPUFragmentUniformData(commands, 0, &uniforms, sizeof(uniforms));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        target.texture = final;
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!pass) goto done;
        SDL_BindGPUGraphicsPipeline(pass, scene->rcas_pipeline);
        sample.texture = upscaled;
        SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
        /* The RCAS pass runs over the upscaled target, so its wrap modulus
           is the upscaled size, not the source size. */
        uniforms.source[0] = (float)width * factor;
        uniforms.source[1] = (float)height * factor;
        uniforms.params[0] = 0.5f;  /* The mild 0.5-stop RCAS sharpness. */
        SDL_PushGPUFragmentUniformData(commands, 0, &uniforms, sizeof(uniforms));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
    if (!SDL_SubmitGPUCommandBuffer(commands)) { commands = NULL; goto done; }
    commands = NULL;
    texture = wrap_texture(renderer, scene->device, final, width * factor, height * factor);
    final = NULL;
done:
    if (commands) SDL_CancelGPUCommandBuffer(commands);
    if (upscaled) SDL_ReleaseGPUTexture(scene->device, upscaled);
    if (final) SDL_ReleaseGPUTexture(scene->device, final);
    if (!texture) gpu_error("Cannot enhance texture on the GPU");
    return texture;
}

static SDL_GPUGraphicsPipeline *postprocess_pipeline(SDL_GPUDevice *device, const void *code,
                                                      size_t code_size, Uint32 samplers,
                                                      SDL_GPUTextureFormat format)
{
    SDL_GPUShaderCreateInfo info = {
        .code = (const Uint8 *)tv_ao_vert_shader, .code_size = sizeof(tv_ao_vert_shader),
        .entrypoint = "main", .format = SDL_GPU_SHADERFORMAT_SPIRV, .stage = SDL_GPU_SHADERSTAGE_VERTEX
    };
    SDL_GPUShader *vertex = SDL_CreateGPUShader(device, &info);
    info.code = code; info.code_size = code_size;
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = samplers; info.num_uniform_buffers = 1;
    SDL_GPUShader *fragment = SDL_CreateGPUShader(device, &info);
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
    SDL_GPUShader *vertex = NULL, *fragment = NULL;
    if (!scene) { SDL_SetError("Cannot allocate 3D renderer"); goto fail; }
    scene->renderer = renderer;
    scene->device = SDL_GetGPURendererDevice(renderer);
    if (!scene->device) goto fail;
    SDL_GPUShaderCreateInfo shader = {
        .code = (const Uint8 *)tv_flight_vertex_shader, .code_size = sizeof(tv_flight_vertex_shader),
        .entrypoint = "main", .format = SDL_GPU_SHADERFORMAT_SPIRV, .stage = SDL_GPU_SHADERSTAGE_VERTEX
    };
    vertex = SDL_CreateGPUShader(scene->device, &shader);
    shader.code = (const Uint8 *)tv_flight_fragment_shader;
    shader.code_size = sizeof(tv_flight_fragment_shader);
    shader.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    shader.num_samplers = 1;
    fragment = SDL_CreateGPUShader(scene->device, &shader);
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
    }, {.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT}};
    SDL_GPUGraphicsPipelineCreateInfo pipeline = {
        .vertex_shader = vertex, .fragment_shader = fragment,
        .vertex_input_state = {&buffer, 1, attributes, SDL_arraysize(attributes)},
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
        .multisample_state = {.sample_count = SDL_GPU_SAMPLECOUNT_1},
        .depth_stencil_state = {
            .compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL, .enable_depth_test = true,
            .enable_depth_write = true
        },
        .target_info = {colors, SDL_arraysize(colors), SDL_GPU_TEXTUREFORMAT_D32_FLOAT, true}
    };
    scene->pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &pipeline);
    pipeline.depth_stencil_state.enable_depth_write = false;
    pipeline.target_info.num_color_targets = 1;
    scene->particle_pipeline = SDL_CreateGPUGraphicsPipeline(scene->device, &pipeline);
    pipeline.depth_stencil_state.enable_depth_write = true;
    pipeline.target_info.num_color_targets = SDL_arraysize(colors);
    SDL_ReleaseGPUShader(scene->device, vertex); vertex = NULL;
    SDL_ReleaseGPUShader(scene->device, fragment); fragment = NULL;
    shader.code = (const Uint8 *)tv_terrain_vert_shader;
    shader.code_size = sizeof(tv_terrain_vert_shader);
    shader.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    shader.num_samplers = 0;
    shader.num_uniform_buffers = 1;
    vertex = SDL_CreateGPUShader(scene->device, &shader);
    shader.code = (const Uint8 *)tv_terrain_frag_shader;
    shader.code_size = sizeof(tv_terrain_frag_shader);
    shader.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    shader.num_samplers = 1;
    shader.num_uniform_buffers = 0;
    fragment = SDL_CreateGPUShader(scene->device, &shader);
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
    SDL_GPUSamplerCreateInfo sampler = {
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE
    };
    scene->sampler = SDL_CreateGPUSampler(scene->device, &sampler);
    scene->ao_pipeline = postprocess_pipeline(scene->device, tv_ao_frag_shader,
        sizeof(tv_ao_frag_shader), 2, SDL_GPU_TEXTUREFORMAT_R8_UNORM);
    scene->composite_pipeline = postprocess_pipeline(scene->device, tv_ao_composite_frag_shader,
        sizeof(tv_ao_composite_frag_shader), 4, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->fog_pipeline = postprocess_pipeline(scene->device, tv_fog_frag_shader,
        sizeof(tv_fog_frag_shader), 3, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->upscale_pipeline = postprocess_pipeline(scene->device, tv_upscale_frag_shader,
        sizeof(tv_upscale_frag_shader), 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    scene->rcas_pipeline = postprocess_pipeline(scene->device, tv_rcas_frag_shader,
        sizeof(tv_rcas_frag_shader), 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    if (!scene->pipeline || !scene->particle_pipeline || !scene->terrain_pipeline || !scene->sampler || !scene->ao_pipeline || !scene->composite_pipeline || !scene->fog_pipeline
        || !scene->upscale_pipeline || !scene->rcas_pipeline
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
    if (scene->buffer) SDL_ReleaseGPUBuffer(scene->device, scene->buffer);
    tv_gpu_scene_terrain_clear(scene);
    if (scene->transfer) SDL_ReleaseGPUTransferBuffer(scene->device, scene->transfer);
    if (scene->sampler) SDL_ReleaseGPUSampler(scene->device, scene->sampler);
    if (scene->pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->pipeline);
    if (scene->particle_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->particle_pipeline);
    if (scene->terrain_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->terrain_pipeline);
    if (scene->ao_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->ao_pipeline);
    if (scene->composite_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->composite_pipeline);
    if (scene->fog_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->fog_pipeline);
    if (scene->upscale_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->upscale_pipeline);
    if (scene->rcas_pipeline) SDL_ReleaseGPUGraphicsPipeline(scene->device, scene->rcas_pipeline);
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
        info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        info.width = (width + 1) / 2; info.height = (height + 1) / 2;
        SDL_GPUTexture *ao = SDL_CreateGPUTexture(scene->device, &info);
        if (!depth || !color || !composite || !fogged || !normal || !ao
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
        scene->color = color;
        scene->composite = composite;
        scene->fogged = fogged;
        scene->depth = depth;
        scene->normal = normal;
        scene->ao = ao;
        scene->width = width; scene->height = height;
    }
    scene->vertex_count = scene->draw_count = 0;
    scene->terrain_camera_set = 0;
    scene->terrain_drawn = 0;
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

int tv_gpu_scene_terrain_tile(TvGpuScene *scene, SDL_Texture *texture, unsigned tile, unsigned vertices_per_tile)
{
    size_t first = (size_t)tile * vertices_per_tile;
    if (!scene || !scene->active || !scene->terrain_camera_set || !texture
        || !native_texture(texture) || !vertices_per_tile
        || first + vertices_per_tile > scene->terrain_vertex_count) {
        SDL_SetError("Invalid terrain tile draw");
        return gpu_error("Cannot queue terrain");
    }
    if (scene->draw_count == scene->draw_capacity) {
        size_t capacity = scene->draw_capacity ? scene->draw_capacity * 2 : 128;
        Draw *grown = realloc(scene->draws, capacity * sizeof(*grown));
        if (!grown) { SDL_SetError("Out of 3D draw memory"); return gpu_error("Cannot grow 3D scene"); }
        scene->draws = grown;
        scene->draw_capacity = capacity;
    }
    Draw *draw = scene->draw_count ? &scene->draws[scene->draw_count - 1] : NULL;
    if (draw && draw->kind == DRAW_TERRAIN && draw->texture == texture && draw->first + draw->count == first)
        draw->count += vertices_per_tile;
    else scene->draws[scene->draw_count++] = (Draw){texture, (Uint32)first, vertices_per_tile, DRAW_TERRAIN};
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
    Uint32 bytes = (Uint32)(scene->vertex_count * sizeof(TvGpuVertex));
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
    if (bytes) {
        void *mapped = SDL_MapGPUTransferBuffer(scene->device, scene->transfer, true);
        if (!mapped) goto done;
        memcpy(mapped, scene->vertices, bytes);
        SDL_UnmapGPUTransferBuffer(scene->device, scene->transfer);
    }
    commands = SDL_AcquireGPUCommandBuffer(scene->device);
    if (!commands) goto done;
    if (bytes) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        if (!copy) goto done;
        SDL_GPUTransferBufferLocation source = {.transfer_buffer = scene->transfer};
        SDL_GPUBufferRegion destination = {.buffer = scene->buffer, .size = bytes};
        SDL_UploadToGPUBuffer(copy, &source, &destination, true);
        SDL_EndGPUCopyPass(copy);
    }
    SDL_GPUColorTargetInfo colors[] = {{
        .texture = native_texture(scene->color), .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE, .cycle = true
    }, {
        .texture = scene->normal, .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE, .cycle = true
    }};
    SDL_GPUDepthStencilTargetInfo depth = {
        .texture = scene->depth, .clear_depth = 0, .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE, .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, colors, SDL_arraysize(colors), &depth);
    if (!pass) goto done;
    if (scene->terrain_camera_set)
        SDL_PushGPUVertexUniformData(commands, 0, &scene->terrain_camera, sizeof(scene->terrain_camera));
    int terrain_bound = -1;
    for (size_t i = 0; i < scene->draw_count; ++i) {
        const Draw *draw = &scene->draws[i];
        if (draw->kind == DRAW_PARTICLE) continue;
        if (terrain_bound != draw->kind) {
            SDL_GPUBufferBinding binding = {.buffer = draw->kind ? scene->terrain_buffer : scene->buffer};
            SDL_BindGPUGraphicsPipeline(pass, draw->kind ? scene->terrain_pipeline : scene->pipeline);
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            terrain_bound = draw->kind;
        }
        SDL_GPUTextureSamplerBinding sample = {native_texture(draw->texture), scene->sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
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
            {scene->depth, scene->sampler}, {scene->normal, scene->sampler}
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
            {native_texture(scene->color), scene->sampler}, {scene->depth, scene->sampler},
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
            {native_texture(result), scene->sampler}, {scene->depth, scene->sampler},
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
        SDL_GPUDepthStencilTargetInfo particle_depth = {
            .texture = scene->depth, .load_op = SDL_GPU_LOADOP_LOAD,
            .store_op = SDL_GPU_STOREOP_STORE, .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
            .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE
        };
        pass = SDL_BeginGPURenderPass(commands, &target, 1, &particle_depth);
        if (!pass) goto done;
        SDL_GPUBufferBinding binding = {.buffer = scene->buffer};
        SDL_BindGPUGraphicsPipeline(pass, scene->particle_pipeline);
        SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
        for (; i < scene->draw_count; ++i) {
            const Draw *draw = &scene->draws[i];
            if (draw->kind != DRAW_PARTICLE) continue;
            SDL_GPUTextureSamplerBinding sample = {native_texture(draw->texture), scene->sampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &sample, 1);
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
