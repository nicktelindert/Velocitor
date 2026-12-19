/* The load-time AI upscaler: ncnn runs the Real-ESRGAN animevideov3 x2
   model over the UI bitmaps once, on Vulkan when a device is available and
   on the CPU otherwise. The model files live in assets/ai/ next to the
   executable; without them the caller keeps the original bitmaps.

   The terrain atlas runs the genuine level-texture 4x model (level-4x.*)
   whenever it is present — ONE pass, 64 -> 256, the output kept as-is (never
   a chain, never a downsample) — and otherwise keeps the original textures:
   the level-2x flow is retired (it barely differed from the original). The
   UI bitmaps ALWAYS use the animevideov3 x2 model. */
#include "ai_scale.h"

#include <net.h>
#if NCNN_VULKAN
#include <gpu.h>
#endif

#include <math.h>
#include <new>
#include <mutex>
static std::mutex model_init;
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AI_MODEL_PARAM "assets/ai/realesr-animevideov3-x2.param"
#define AI_MODEL_BIN "assets/ai/realesr-animevideov3-x2.bin"
/* The genuine 4x level-texture model: ONE pass to 256 texels, run by the
   terrain atlas whenever these files exist. */

#define LEVEL4X_MODEL_PARAM "assets/ai/level-4x.param"
#define LEVEL4X_MODEL_BIN "assets/ai/level-4x.bin"

static const char *const kPbrParamPaths[TV_AI_PBR_COUNT] = {
    "assets/ai/pbr-normal.param",
    "assets/ai/pbr-roughness.param",
    "assets/ai/pbr-height.param"
};
static const char *const kPbrBinPaths[TV_AI_PBR_COUNT] = {
    "assets/ai/pbr-normal.bin",
    "assets/ai/pbr-roughness.bin",
    "assets/ai/pbr-height.bin"
};
static const char *const kPbrLabels[TV_AI_PBR_COUNT] = {
    "normal", "roughness", "height"
};

static ncnn::Net *net;
static ncnn::Net *level_net_4x;   /* the level-texture 4x model, when present */
static ncnn::Net *pbr_nets[TV_AI_PBR_COUNT];
static int level_net_4x_failed;
static int pbr_failed[TV_AI_PBR_COUNT];
static int gpu_ready, gpu_failed;
static int ui_ready, ui_failed;
static ncnn::Option shared_opt;

static int ai_gpu_init(void)
{
    if (gpu_ready) return 1;
    if (gpu_failed) return 0;
    /* The escape hatch: TV_AI_SCALE=0 keeps the original bitmaps (the
       pixel-exact rendering tests use it). */
    {
        const char *disabled = getenv("TV_AI_SCALE");
        if (disabled && !strcmp(disabled, "0")) {
            gpu_failed = 1;
            return 0;
        }
    }
    shared_opt = ncnn::Option();
#if NCNN_VULKAN
    shared_opt.use_vulkan_compute = true;
    ncnn::create_gpu_instance();
    if (ncnn::get_gpu_count() > 0) {
        fprintf(stderr, "AI upscaler: Vulkan device %s\n",
                ncnn::get_gpu_info(0).device_name());
    } else {
        /* No Vulkan device (or the driver refused): the CPU path is fine,
           the inference runs once per bitmap at load time. */
        shared_opt.use_vulkan_compute = false;
        ncnn::destroy_gpu_instance();
        fprintf(stderr, "AI upscaler: no Vulkan device, using the CPU\n");
    }
#else
    /* The build has no Vulkan support at all: the CPU path runs the
       inference once per bitmap at load time. */
    shared_opt.use_vulkan_compute = false;
    fprintf(stderr, "AI upscaler: built without Vulkan, using the CPU\n");
#endif
    gpu_ready = 1;
    return 1;
}

static void configure_net_device(ncnn::Net *model)
{
    model->opt = shared_opt;
#if NCNN_VULKAN
    if (shared_opt.use_vulkan_compute && ncnn::get_gpu_count() > 0)
        model->set_vulkan_device(0);
#endif
}

static int ai_init(void)
{
    std::lock_guard<std::mutex> lock(model_init);
    if (ui_ready) return 1;
    if (ui_failed) return 0;
    if (!ai_gpu_init()) { ui_failed = 1; return 0; }
    net = new (std::nothrow) ncnn::Net();
    if (!net) { ui_failed = 1; return 0; }
    configure_net_device(net);
    if (net->load_param(AI_MODEL_PARAM) || net->load_model(AI_MODEL_BIN)) {
        fprintf(stderr, "AI upscaler model unavailable (" AI_MODEL_PARAM "); keeping original bitmaps\n");
        delete net;
        net = NULL;
        ui_failed = 1;
        return 0;
    }
    ui_ready = 1;
    return 1;
}

/* Loads the genuine level 4x model (one pass, the output kept at 4x). */
static int level_4x_init(void)
{
    std::lock_guard<std::mutex> lock(model_init);
    if (level_net_4x) return 1;
    if (level_net_4x_failed) return 0;
    if (!ai_gpu_init()) return 0;
    level_net_4x = new (std::nothrow) ncnn::Net();
    if (!level_net_4x) { level_net_4x_failed = 1; return 0; }
    configure_net_device(level_net_4x);
    if (level_net_4x->load_param(LEVEL4X_MODEL_PARAM)
        || level_net_4x->load_model(LEVEL4X_MODEL_BIN)) {
        /* No 4x model shipped: the terrain atlas keeps the original path
           until one appears next to the executable. */
        delete level_net_4x;
        level_net_4x = NULL;
        level_net_4x_failed = 1;
        return 0;
    }
    fprintf(stderr, "AI upscaler: level 4x model " LEVEL4X_MODEL_PARAM "\n");
    return 1;
}

static int pbr_init(TvAiPbrMap map)
{
    std::lock_guard<std::mutex> lock(model_init);
    if (map < 0 || map >= TV_AI_PBR_COUNT) return 0;
    if (pbr_nets[map]) return 1;
    if (pbr_failed[map]) return 0;
    {
        const char *disabled = getenv("TV_AI_PBR");
        if (disabled && !strcmp(disabled, "0")) {
            pbr_failed[map] = 1;
            return 0;
        }
    }
    if (!ai_gpu_init()) { pbr_failed[map] = 1; return 0; }
    ncnn::Net *model = new (std::nothrow) ncnn::Net();
    if (!model) { pbr_failed[map] = 1; return 0; }
    configure_net_device(model);
    if (model->load_param(kPbrParamPaths[map]) || model->load_model(kPbrBinPaths[map])) {
        delete model;
        pbr_failed[map] = 1;
        return 0;
    }
    pbr_nets[map] = model;
    fprintf(stderr, "AI PBR (%s): loaded %s\n", kPbrLabels[map], kPbrParamPaths[map]);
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

/* The alpha mask at `scale` per side: a horizontal then a vertical Catmull-
   Rom resample, generalised from the 2x original. */
static unsigned char *scale_alpha(const unsigned char *alpha, int width, int height, int scale)
{
    int wide = width * scale;
    unsigned char *horizontal = (unsigned char *)malloc((size_t)wide * height);
    unsigned char *out = (unsigned char *)malloc((size_t)wide * height * scale);
    if (!horizontal || !out) {
        free(horizontal);
        free(out);
        return NULL;
    }
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < wide; ++x)
            horizontal[(size_t)y * wide + x] =
                alpha_sample(alpha + (size_t)y * width, width, 1, (x + .5) / scale - .5);
    for (int y = 0; y < height * scale; ++y)
        for (int x = 0; x < wide; ++x)
            out[(size_t)y * wide + x] =
                alpha_sample(horizontal + x, height, wide, (y + .5) / scale - .5);
    free(horizontal);
    return out;
}

/* The shared inference: one RGBA32 surface in, its `scale`x RGBA32 upscale
   out, through `model`. The 4x API keeps the 4x output as-is — the
   one-pass 64 -> 256 the terrain atlas wants, never a chain. */
static SDL_Surface *ai_run(SDL_Surface *surface, ncnn::Net *model, int scale)
{
    ncnn::Mat in, out;
    SDL_Surface *result;
    unsigned char *alpha = NULL, *alpha2 = NULL;
    int width, height;
    int all_opaque = 1;
    width = surface->w;
    height = surface->h;
    if (width <= 0 || height <= 0 || width > TV_AI_MAX_INPUT_SIDE
        || height > TV_AI_MAX_INPUT_SIDE) return NULL;
    /* The alpha channel travels separately: the model sees RGB only, and
       the mask (the HUD dial interior, the notice transparency) scales with
       the Catmull-Rom kernel instead. Skip the CPU resample when every
       texel is already opaque. */
    {
        const unsigned char *pixels = (const unsigned char *)surface->pixels;
        for (int y = 0; y < height && all_opaque; ++y) {
            const unsigned char *row = pixels + (size_t)y * (size_t)surface->pitch;
            for (int x = 0; x < width; ++x) {
                if (row[(size_t)x * 4 + 3] != 255) {
                    all_opaque = 0;
                    break;
                }
            }
        }
        if (!all_opaque) {
            alpha = (unsigned char *)malloc((size_t)width * height);
            if (!alpha) return NULL;
            for (int y = 0; y < height; ++y) {
                const unsigned char *row = pixels + (size_t)y * (size_t)surface->pitch;
                for (int x = 0; x < width; ++x)
                    alpha[(size_t)y * width + x] = row[(size_t)x * 4 + 3];
            }
        }
    }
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
        const std::vector<int> &inputs = model->input_indexes();
        const std::vector<int> &outputs = model->output_indexes();
        if (inputs.empty() || outputs.empty()) goto fail;
        ncnn::Extractor extractor = model->create_extractor();
        if (extractor.input(inputs[0], in) != 0) goto fail;
        if (extractor.extract(outputs[0], out) != 0) goto fail;
    }
    /* A 4x model in the 2x slot: a box average of 16 texels would blur the
       model's detail back toward the original look, so the 2x texel samples
       a Catmull-Rom bicubic over its 4x4 neighbourhood instead: sharper,
       and it preserves what the model actually added. The 4x API skips this
       entirely — its output IS the 4x the atlas wants. */
    if (scale == 2 && out.w == width * 4 && out.h == height * 4) {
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
    if (out.w != width * scale || out.h != height * scale) {
        fprintf(stderr, "AI upscaler produced %dx%d, expected %dx%d\n",
                out.w, out.h, width * scale, height * scale);
        goto fail;
    }
    if (!all_opaque) {
        alpha2 = scale_alpha(alpha, width, height, scale);
        if (!alpha2) goto fail;
    }
    result = SDL_CreateSurface(width * scale, height * scale, SDL_PIXELFORMAT_RGBA32);
    if (!result) goto fail;
    {
        const float mean[3] = {0.f, 0.f, 0.f}, norm[3] = {255.f, 255.f, 255.f};
        out.substract_mean_normalize(mean, norm);
    }
    out.to_pixels((unsigned char *)result->pixels, ncnn::Mat::PIXEL_RGB2RGBA,
                  (size_t)result->pitch);
    if (alpha2) {
        unsigned char *dst = (unsigned char *)result->pixels;
        int out_w = width * scale, out_h = height * scale;
        for (int y = 0; y < out_h; ++y) {
            unsigned char *row = dst + (size_t)y * (size_t)result->pitch;
            const unsigned char *arow = alpha2 + (size_t)y * out_w;
            for (int x = 0; x < out_w; ++x)
                row[(size_t)x * 4 + 3] = arow[x];
        }
    }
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
    /* The UI bitmaps ALWAYS use the animevideov3 x2 model. */
    return ai_run(surface, net, 2);
}

int tv_ai_scale_level_4x_available(void)
{
    /* The terrain atlas plans its split layout around the cell size, so the
       4x question is answered before any strip is built: a genuine level-4x
       model means 256-texel cells, its absence means the 2x fallback. */
    return level_4x_init();
}

SDL_Surface *tv_ai_scale_level_4x(SDL_Surface *surface)
{
    if (!surface || surface->format != SDL_PIXELFORMAT_RGBA32 || !surface->pixels) return NULL;
    /* ONE pass through the genuine 4x model, the output kept at 4x. No
       fallback here: the atlas decides between this and the 2x path, and a
       silent chain would hide a missing model. */
    if (!level_4x_init()) return NULL;
    return ai_run(surface, level_net_4x, 4);
}

static double kaiser_bessel_i0(double x)
{
    double sum = 1.0, term = 1.0, half = x * 0.5;
    for (int k = 1; k <= 12; ++k) {
        term *= (half / k) * (half / k);
        sum += term;
    }
    return sum;
}

static float kaiser_sinc_weight(double x)
{
    const double a = 3.0, beta = 4.0;
    double ax = fabs(x);
    if (ax >= a) return 0.0f;
    double sinc = ax < 1e-8 ? 1.0 : sin(3.14159265358979323846 * x)
                                  / (3.14159265358979323846 * x);
    double t = x / a;
    double win = kaiser_bessel_i0(beta * sqrt(1.0 - t * t)) / kaiser_bessel_i0(beta);
    return (float)(sinc * win);
}

SDL_Surface *tv_ai_scale_downsample_half(SDL_Surface *surface)
{
    enum { TAPS = 12 };
    if (!surface || surface->format != SDL_PIXELFORMAT_RGBA32 || !surface->pixels
        || surface->w < 2 || surface->h < 2) return NULL;
    const int sw = surface->w, sh = surface->h;
    const int dw = sw / 2, dh = sh / 2;
    SDL_Surface *dst = SDL_CreateSurface(dw, dh, SDL_PIXELFORMAT_RGBA32);
    if (!dst) return NULL;

    int (*x_idx)[TAPS] = (int (*)[TAPS])malloc((size_t)dw * sizeof(*x_idx));
    float (*x_w)[TAPS] = (float (*)[TAPS])malloc((size_t)dw * sizeof(*x_w));
    int (*y_idx)[TAPS] = (int (*)[TAPS])malloc((size_t)dh * sizeof(*y_idx));
    float (*y_w)[TAPS] = (float (*)[TAPS])malloc((size_t)dh * sizeof(*y_w));
    float *temp = (float *)malloc((size_t)dw * (size_t)sh * 4u * sizeof(*temp));
    if (!x_idx || !x_w || !y_idx || !y_w || !temp) {
        free(x_idx); free(x_w); free(y_idx); free(y_w); free(temp);
        SDL_DestroySurface(dst);
        return NULL;
    }

    auto mirror_idx = [](int s, int len) {
        while (s < 0 || s >= len) {
            if (s < 0) s = -s - 1;
            if (s >= len) s = 2 * len - 1 - s;
        }
        return s;
    };
    auto build_taps = [&mirror_idx](int src_len, int dst_len, int (*idx)[TAPS], float (*w)[TAPS]) {
        double scale = (double)src_len / (double)dst_len;
        for (int d = 0; d < dst_len; ++d) {
            double center = (d + 0.5) * scale - 0.5;
            int start = (int)floor(center - 3.0 * scale) + 1;
            float sum = 0.0f;
            for (int t = 0; t < TAPS; ++t) {
                int s = start + t;
                double dist = (s - center) / scale;
                float wt = fabs(dist) < 3.0 ? kaiser_sinc_weight(dist) : 0.0f;
                idx[d][t] = mirror_idx(s, src_len);
                w[d][t] = wt;
                sum += wt;
            }
            if (sum > 0.0f) {
                for (int t = 0; t < TAPS; ++t) w[d][t] /= sum;
            } else {
                idx[d][0] = mirror_idx((int)center, src_len);
                w[d][0] = 1.0f;
                for (int t = 1; t < TAPS; ++t) w[d][t] = 0.0f;
            }
        }
    };
    build_taps(sw, dw, x_idx, x_w);
    build_taps(sh, dh, y_idx, y_w);

    for (int y = 0; y < sh; ++y) {
        const unsigned char *srow = (const unsigned char *)surface->pixels + (size_t)y * surface->pitch;
        float *trow = temp + (size_t)y * dw * 4u;
        for (int x = 0; x < dw; ++x) {
            float r = 0.f, g = 0.f, b = 0.f, a = 0.f;
            for (int t = 0; t < TAPS; ++t) {
                float wt = x_w[x][t];
                if (wt == 0.f) continue;
                const unsigned char *p = srow + (size_t)x_idx[x][t] * 4u;
                float pa = p[3] * (1.0f / 255.0f);
                r += wt * p[0] * pa;
                g += wt * p[1] * pa;
                b += wt * p[2] * pa;
                a += wt * pa;
            }
            trow[x * 4 + 0] = r;
            trow[x * 4 + 1] = g;
            trow[x * 4 + 2] = b;
            trow[x * 4 + 3] = a;
        }
    }
    for (int y = 0; y < dh; ++y) {
        unsigned char *drow = (unsigned char *)dst->pixels + (size_t)y * dst->pitch;
        for (int x = 0; x < dw; ++x) {
            float r = 0.f, g = 0.f, b = 0.f, a = 0.f;
            for (int t = 0; t < TAPS; ++t) {
                float wt = y_w[y][t];
                if (wt == 0.f) continue;
                const float *p = temp + ((size_t)y_idx[y][t] * dw + x) * 4u;
                r += wt * p[0];
                g += wt * p[1];
                b += wt * p[2];
                a += wt * p[3];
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
    return dst;
}

static unsigned char clamp_byte(float v)
{
    if (v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    return (unsigned char)(v * 255.0f + 0.5f);
}

static SDL_Surface *ai_run_pbr(SDL_Surface *surface, ncnn::Net *model, TvAiPbrMap map)
{
    int width = surface->w;
    int height = surface->h;
    if (width <= 0 || height <= 0 || width > TV_AI_MAX_INPUT_SIDE
        || height > TV_AI_MAX_INPUT_SIDE) return NULL;

    ncnn::Mat in = ncnn::Mat::from_pixels((const unsigned char *)surface->pixels,
                                          ncnn::Mat::PIXEL_RGBA2RGB, width, height,
                                          (size_t)surface->pitch);
    {
        const float mean[3] = {0.f, 0.f, 0.f}, norm[3] = {1.f / 255.f, 1.f / 255.f, 1.f / 255.f};
        in.substract_mean_normalize(mean, norm);
    }

    ncnn::Mat out;
    {
        const std::vector<int> &inputs = model->input_indexes();
        const std::vector<int> &outputs = model->output_indexes();
        if (inputs.empty() || outputs.empty()) return NULL;
        ncnn::Extractor extractor = model->create_extractor();
        if (extractor.input(inputs[0], in) != 0) return NULL;
        if (extractor.extract(outputs[0], out) != 0) return NULL;
    }

    if (out.w <= 0 || out.h <= 0 || out.c < 1
        || (out.w % width) != 0 || (out.h % height) != 0
        || (out.w / width) != (out.h / height)) {
        fprintf(stderr, "AI PBR (%s) produced %dx%d (c=%d) from %dx%d\n",
                kPbrLabels[map], out.w, out.h, out.c, width, height);
        return NULL;
    }

    SDL_Surface *result = SDL_CreateSurface(out.w, out.h, SDL_PIXELFORMAT_RGBA32);
    if (!result) return NULL;

    for (int y = 0; y < out.h; ++y) {
        unsigned char *dst = (unsigned char *)result->pixels + (size_t)y * (size_t)result->pitch;
        const float *c0 = out.channel(0).row(y);
        const float *c1 = out.c >= 2 ? out.channel(1).row(y) : c0;
        const float *c2 = out.c >= 3 ? out.channel(2).row(y) : c0;
        for (int x = 0; x < out.w; ++x) {
            if (map == TV_AI_PBR_NORMAL) {
                float nx = c0[x] * 2.0f - 1.0f;
                float ny = c1[x] * 2.0f - 1.0f;
                float nz = out.c >= 3 ? (c2[x] * 2.0f - 1.0f)
                                      : sqrtf(fmaxf(0.0f, 1.0f - nx * nx - ny * ny));
                if (nz < 0.05f) nz = 0.05f;
                float len = sqrtf(nx * nx + ny * ny + nz * nz);
                if (len > 1e-5f) {
                    nx /= len;
                    ny /= len;
                    nz /= len;
                } else {
                    nx = 0.0f;
                    ny = 0.0f;
                    nz = 1.0f;
                }
                dst[x * 4 + 0] = clamp_byte(nx * 0.5f + 0.5f);
                dst[x * 4 + 1] = clamp_byte(ny * 0.5f + 0.5f);
                dst[x * 4 + 2] = clamp_byte(nz * 0.5f + 0.5f);
                dst[x * 4 + 3] = 255;
            } else {
                /* Roughness & height are scalar maps: accept 1-channel or 3-channel
                   SPAN outputs (averaging RGB if 3-channel). */
                float v = out.c >= 3 ? (c0[x] + c1[x] + c2[x]) * (1.0f / 3.0f) : c0[x];
                unsigned char b = clamp_byte(v);
                dst[x * 4 + 0] = b;
                dst[x * 4 + 1] = b;
                dst[x * 4 + 2] = b;
                dst[x * 4 + 3] = 255;
            }
        }
    }
    return result;
}

int tv_ai_pbr_available(TvAiPbrMap map)
{
    return pbr_init(map);
}

SDL_Surface *tv_ai_pbr_generate(SDL_Surface *surface, TvAiPbrMap map)
{
    if (!surface || surface->format != SDL_PIXELFORMAT_RGBA32 || !surface->pixels) return NULL;
    if (!pbr_init(map)) return NULL;
    return ai_run_pbr(surface, pbr_nets[map], map);
}

void tv_ai_shutdown(void)
{
    for (int i = 0; i < TV_AI_PBR_COUNT; ++i) {
        if (pbr_nets[i]) {
            delete pbr_nets[i];
            pbr_nets[i] = NULL;
        }
        pbr_failed[i] = 0;
    }
    if (level_net_4x) {
        delete level_net_4x;
        level_net_4x = NULL;
    }
    level_net_4x_failed = 0;
    if (net) {
        delete net;
        net = NULL;
    }
    ui_ready = 0;
    ui_failed = 0;
    if (gpu_ready) {
#if NCNN_VULKAN
        if (shared_opt.use_vulkan_compute)
            ncnn::destroy_gpu_instance();
#endif
        gpu_ready = 0;
    }
    gpu_failed = 0;
}