/* The load-time AI upscaler: ncnn runs the Real-ESRGAN animevideov3 x2
   model over the UI bitmaps once, on Vulkan when a device is available and
   on the CPU otherwise. The model files live in assets/ai/ next to the
   executable; without them the caller keeps the original bitmaps. */
#include "ai_scale.h"

#include <net.h>
#if NCNN_VULKAN
#include <gpu.h>
#endif

#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AI_MODEL_PARAM "assets/ai/realesr-animevideov3-x2.param"
#define AI_MODEL_BIN "assets/ai/realesr-animevideov3-x2.bin"
/* The default level-texture model: the general-purpose Real-ESRGAN x4plus
   (BSD-3-Clause, xinntao), run at 4x and box-downsampled to the 2x the
   texture pipeline uses. A user-supplied 2x model in level-x2.* takes
   precedence. */

#define LEVEL_MODEL_PARAM "assets/ai/level-2x.param"
#define LEVEL_MODEL_BIN "assets/ai/level-2x.bin"

static ncnn::Net *net;
static ncnn::Net *level_net;   /* the level-texture model, when present */
static int level_net_failed;
static int ready, failed;

static int ai_init(void)
{
    if (ready) return 1;
    if (failed) return 0;
    /* The escape hatch: TV_AI_SCALE=0 keeps the original bitmaps (the
       pixel-exact rendering tests use it). */
    {
        const char *disabled = getenv("TV_AI_SCALE");
        if (disabled && !strcmp(disabled, "0")) {
            failed = 1;
            return 0;
        }
    }
    net = new (std::nothrow) ncnn::Net();
    if (!net) { failed = 1; return 0; }
#if NCNN_VULKAN
    net->opt.use_vulkan_compute = true;
    ncnn::create_gpu_instance();
    if (ncnn::get_gpu_count() > 0) {
        net->set_vulkan_device(0);
        fprintf(stderr, "AI upscaler: Vulkan device %s\n",
                ncnn::get_gpu_info(0).device_name());
    } else {
        /* No Vulkan device (or the driver refused): the CPU path is fine,
           the inference runs once per bitmap at load time. */
        net->opt.use_vulkan_compute = false;
        ncnn::destroy_gpu_instance();
        fprintf(stderr, "AI upscaler: no Vulkan device, using the CPU\n");
    }
#else
    /* The build has no Vulkan support at all (Apple: the game renders
       through Metal and the loader is not part of the system): the CPU
       path runs the inference once per bitmap at load time. */
    net->opt.use_vulkan_compute = false;
    fprintf(stderr, "AI upscaler: built without Vulkan, using the CPU\n");
#endif
    if (net->load_param(AI_MODEL_PARAM) || net->load_model(AI_MODEL_BIN)) {
        fprintf(stderr, "AI upscaler model unavailable (" AI_MODEL_PARAM "); keeping original bitmaps\n");
        delete net;
        net = NULL;
        failed = 1;
        return 0;
    }
    ready = 1;
    return 1;
}

/* Catmull-Rom kernel for the alpha mask: the model only sees RGB, so the
   alpha channel (the HUD dial mask, the notice transparency) scales
   separately with the same smoothing the UI bitmaps use. */
static double alpha_kernel(double distance)
{
    if (distance < 0) distance = -distance;
    if (distance < 1.0) return (1.5 * distance - 2.5) * distance * distance + 1.0;
    if (distance < 2.0) return ((-0.5 * distance + 2.5) * distance - 4.0) * distance + 2.0;
    return 0.0;
}

static unsigned char alpha_sample(const unsigned char *samples, int count, int stride, double position)
{
    double value = 0, total = 0;
    int origin = (int)floor(position);
    for (int i = -1; i <= 2; ++i) {
        int index = origin + i;
        double weight;
        if (index < 0) index = 0;
        if (index >= count) index = count - 1;
        weight = alpha_kernel(position - (origin + i));
        value += samples[(size_t)index * stride] * weight;
        total += weight;
    }
    value = value / total;
    if (value < 0) value = 0;
    if (value > 255) value = 255;
    return (unsigned char)(value + 0.5);
}

static unsigned char *scale_alpha_2x(const unsigned char *alpha, int width, int height)
{
    int wide = width * 2;
    unsigned char *horizontal = (unsigned char *)malloc((size_t)wide * height);
    unsigned char *out = (unsigned char *)malloc((size_t)wide * height * 2);
    if (!horizontal || !out) {
        free(horizontal);
        free(out);
        return NULL;
    }
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < wide; ++x)
            horizontal[(size_t)y * wide + x] =
                alpha_sample(alpha + (size_t)y * width, width, 1, (x + .5) / 2.0 - .5);
    for (int y = 0; y < height * 2; ++y)
        for (int x = 0; x < wide; ++x)
            out[(size_t)y * wide + x] =
                alpha_sample(horizontal + x, height, wide, (y + .5) / 2.0 - .5);
    free(horizontal);
    return out;
}

static int level_init(void)
{
    if (level_net) return 1;
    if (level_net_failed) return 0;
    if (!ai_init()) return 0;
    level_net = new (std::nothrow) ncnn::Net();
    if (!level_net) { level_net_failed = 1; return 0; }
    level_net->opt = net->opt;
    if (level_net->load_param(LEVEL_MODEL_PARAM) || level_net->load_model(LEVEL_MODEL_BIN)) {
        /* No level model shipped: the anime model handles everything. */
        delete level_net;
        level_net = NULL;
        level_net_failed = 1;
        return 0;
    }
    fprintf(stderr, "AI upscaler: level model " LEVEL_MODEL_PARAM "\n");
    return 1;
}

/* The shared inference: one RGBA32 surface in, its 2x RGBA32 upscale out,
   through `model`. */
static SDL_Surface *ai_run(SDL_Surface *surface, ncnn::Net *model)
{
    ncnn::Mat in, out;
    SDL_Surface *result;
    unsigned char *alpha = NULL, *alpha2 = NULL;
    int width, height;
    width = surface->w;
    height = surface->h;
    if (width <= 0 || height <= 0 || width > TV_AI_MAX_INPUT_SIDE
        || height > TV_AI_MAX_INPUT_SIDE) return NULL;
    /* The alpha channel travels separately: the model sees RGB only, and
       the mask (the HUD dial interior, the notice transparency) scales with
       the Catmull-Rom kernel instead. */
    alpha = (unsigned char *)malloc((size_t)width * height);
    if (!alpha) return NULL;
    for (int i = 0; i < width * height; ++i)
        alpha[i] = ((const unsigned char *)surface->pixels)[(size_t)i * 4 + 3];
    /* The model takes 3-channel [0,1] input; from_pixels converts RGBA to
       packed RGB and the normalisation scales it. */
    in = ncnn::Mat::from_pixels((const unsigned char *)surface->pixels,
                                ncnn::Mat::PIXEL_RGBA2RGB, width, height,
                                (size_t)surface->pitch);
    {
        const float mean[3] = {0.f, 0.f, 0.f}, norm[3] = {1 / 255.f, 1 / 255.f, 1 / 255.f};
        in.substract_mean_normalize(mean, norm);
    }
    {
        ncnn::Extractor extractor = model->create_extractor();
        if (extractor.input("data", in) != 0 && extractor.input("in0", in) != 0)
            goto fail;
        if (extractor.extract("output", out) != 0 && extractor.extract("out0", out) != 0)
            goto fail;
    }
    /* The 2x models output directly; the 4x level model downsamples to the
       2x the texture pipeline uses. A box average of 16 texels would blur
       the model's detail back toward the original look, so the 2x texel
       samples a Catmull-Rom bicubic over its 4x4 neighbourhood instead:
       sharper, and it preserves what the model actually added. */
    if (out.w == width * 4 && out.h == height * 4) {
        static const float catmull[4] = {-1.0f / 16.0f, 9.0f / 16.0f,
                                          9.0f / 16.0f, -1.0f / 16.0f};
        ncnn::Mat half(width * 2, height * 2, 3);
        for (int y = 0; y < height * 2; ++y) {
            /* The source rows around the 2x texel centre: y*2 sits on a
               4x texel boundary, so -1..+2 covers the bicubic taps. */
            int sy[4];
            for (int t = 0; t < 4; ++t) {
                int row = y * 2 - 1 + t;
                if (row < 0) row = 0;
                if (row >= height * 4) row = height * 4 - 1;
                sy[t] = row;
            }
            for (int x = 0; x < width * 2; ++x) {
                int sx[4];
                for (int t = 0; t < 4; ++t) {
                    int column = x * 2 - 1 + t;
                    if (column < 0) column = 0;
                    if (column >= width * 4) column = width * 4 - 1;
                    sx[t] = column;
                }
                for (int c = 0; c < 3; ++c) {
                    float rows[4];
                    for (int ry = 0; ry < 4; ++ry) {
                        float value = 0;
                        for (int rx = 0; rx < 4; ++rx)
                            value += catmull[rx]
                                * out.channel(c).row(sy[ry])[sx[rx]];
                        rows[ry] = value;
                    }
                    float value = 0;
                    for (int ry = 0; ry < 4; ++ry) value += catmull[ry] * rows[ry];
                    half.channel(c).row(y)[x] = value;
                }
            }
        }
        out = half;
    }
    if (out.w != width * 2 || out.h != height * 2) {
        fprintf(stderr, "AI upscaler produced %dx%d, expected %dx%d\n",
                out.w, out.h, width * 2, height * 2);
        goto fail;
    }
    alpha2 = scale_alpha_2x(alpha, width, height);
    if (!alpha2) goto fail;
    result = SDL_CreateSurface(width * 2, height * 2, SDL_PIXELFORMAT_RGBA32);
    if (!result) goto fail;
    {
        const float mean[3] = {0.f, 0.f, 0.f}, norm[3] = {255.f, 255.f, 255.f};
        out.substract_mean_normalize(mean, norm);
    }
    out.to_pixels((unsigned char *)result->pixels, ncnn::Mat::PIXEL_RGB2RGBA,
                  (size_t)result->pitch);
    for (size_t i = 0; i < (size_t)width * 2 * height * 2; ++i)
        ((unsigned char *)result->pixels)[i * 4 + 3] = alpha2[i];
    free(alpha);
    free(alpha2);
    return result;
fail:
    free(alpha);
    free(alpha2);
    return NULL;
}

SDL_Surface *tv_ai_scale_2x(SDL_Surface *surface)
{
    if (!surface || surface->format != SDL_PIXELFORMAT_RGBA32 || !surface->pixels) return NULL;
    if (!ai_init()) return NULL;
    return ai_run(surface, net);
}

SDL_Surface *tv_ai_scale_level_2x(SDL_Surface *surface)
{
    if (!surface || surface->format != SDL_PIXELFORMAT_RGBA32 || !surface->pixels) return NULL;
    /* The level model when the user dropped one in, the anime model
       otherwise. */
    if (level_init()) return ai_run(surface, level_net);
    return tv_ai_scale_2x(surface);
}

void tv_ai_shutdown(void)
{
    if (level_net) {
        delete level_net;
        level_net = NULL;
    }
    level_net_failed = 0;
    if (net) {
        delete net;
        net = NULL;
    }
    if (ready) {
#if NCNN_VULKAN
        ncnn::destroy_gpu_instance();
#endif
        ready = 0;
    }
    failed = 0;
}