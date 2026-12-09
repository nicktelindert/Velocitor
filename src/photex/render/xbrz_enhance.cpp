/* The texture upscaler: the xBRZ reference (GPL-3.0, Zenju - see
   xbrz/License.txt) followed by a mild RCAS sharpening (the AMD FSR1 Robust
   Contrast Adaptive Sharpening, a faithful port of FsrRcasH). */
#include "xbrz.h"

#include <cstring>
#include <cstdlib>
#include <cmath>
#include <vector>

/* The AMD FSR1 RCAS kernel: the 5-tap contrast-adaptive sharpening with the
   noise detection, a faithful port of FsrRcasH. The edges wrap so tiling
   textures stay seamless. */
static double rcas_channel(uint32_t p, int c)
{
    return static_cast<double>(c == 0 ? (p >> 16) & 0xff
                           : c == 1 ? (p >> 8) & 0xff : p & 0xff);
}

static double rcas_luma(uint32_t p)
{
    /* The luma times two, as in FsrRcasH. */
    return rcas_channel(p, 2) * 0.5 + (rcas_channel(p, 0) * 0.5 + rcas_channel(p, 1));
}

/* The RCAS sharpness in stops: 0 is maximum, higher is milder. The shipping
   default is the 0.25-stop setting on top of the 50% denoise pre-pass; the
   comparison tools override both. */
static double rcas_sharpness = 0.25;

extern "C" void tv_texture_rcas_sharpness(double stops)
{
    rcas_sharpness = stops;
}

/* The RCAS pass normally runs after the upscale (the FSR1 order: sharpen at
   the output resolution). The comparison tool can move it before the scaler
   to measure the difference. */
static int rcas_before_scale;

extern "C" void tv_texture_rcas_before(int before)
{
    rcas_before_scale = before;
}

/* The de-dither pre-pass: the DOS art builds its colour ramps from 2x2
   checkerboards of two near palette colours, and those patterns read as
   noise to the scaler's edge detection. An aligned 2x2 block that
   alternates between two near colours becomes their average, so the scaler
   sees smooth ramps and the real edges. Off by default; the comparison
   tool turns it on. */
/* The de-dither pre-pass defaults to the 50% denoise (mode 3); the
   comparison tools override it. */
static int dedither_mode = 3;

extern "C" void tv_texture_dedither(int mode)
{
    dedither_mode = mode;
}

static bool near_colour(uint32_t a, uint32_t b)
{
    for (int shift = 0; shift < 24; shift += 8) {
        int d = static_cast<int>((a >> shift) & 255) - static_cast<int>((b >> shift) & 255);
        if (std::abs(d) > 48) return false;
    }
    return true;
}

static uint32_t average_colour(uint32_t a, uint32_t b)
{
    uint32_t mix = 0;
    for (int shift = 0; shift < 24; shift += 8)
        mix |= (((a >> shift) & 255) + ((b >> shift) & 255) + 1) / 2 << shift;
    return mix;
}

/* The general pre-pass for the dense per-pixel palette jitter the art also
   uses: an edge-preserving 3x3 smooth over the neighbours that stay within
   the dither threshold, so jitter flattens while real edges survive. Mode 2
   runs it at full strength after the checkerboard pass, mode 3 blends the
   smoothed result 50/50 with the original for a gentler touch. */
static void smooth_pass(std::vector<uint32_t> &pixels, int width, int height)
{
    if (dedither_mode < 2) return;
    const double blend = dedither_mode >= 3 ? 0.5 : 1.0;
    std::vector<uint32_t> source = pixels;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            uint32_t centre = source[static_cast<size_t>(y) * width + x];
            double sum[3] = {0, 0, 0};
            int weight = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    uint32_t p = source[static_cast<size_t>((y + dy + height) % height)
                                        * width + (x + dx + width) % width];
                    if (!near_colour(p, centre)) continue;
                    for (int shift = 0, c = 0; shift < 24; shift += 8, ++c)
                        sum[c] += (int)((p >> shift) & 255);
                    ++weight;
                }
            if (weight < 2) continue;  /* a genuinely isolated edge pixel stays */
            uint32_t mix = 0;
            for (int shift = 0, c = 0; shift < 24; shift += 8, ++c) {
                double smoothed = sum[c] / weight + .5;
                double value = smoothed * blend
                             + (double)((centre >> shift) & 255) * (1.0 - blend);
                mix |= static_cast<uint32_t>(value < 0 ? 0 : value > 255 ? 255 : value) << shift;
            }
            pixels[static_cast<size_t>(y) * width + x] = mix;
        }
}

static void dedither_pass(std::vector<uint32_t> &pixels, int width, int height)
{
    if (!dedither_mode) return;
    std::vector<uint32_t> source = pixels;
    for (int y = 0; y + 1 < height; y += 2)
        for (int x = 0; x + 1 < width; x += 2) {
            uint32_t a = source[static_cast<size_t>(y) * width + x];
            uint32_t b = source[static_cast<size_t>(y) * width + x + 1];
            uint32_t c = source[static_cast<size_t>(y + 1) * width + x];
            uint32_t d = source[static_cast<size_t>(y + 1) * width + x + 1];
            if (a == d && b == c && a != b && near_colour(a, b)) {
                uint32_t mix = average_colour(a, b);
                pixels[static_cast<size_t>(y) * width + x] = mix;
                pixels[static_cast<size_t>(y) * width + x + 1] = mix;
                pixels[static_cast<size_t>(y + 1) * width + x] = mix;
                pixels[static_cast<size_t>(y + 1) * width + x + 1] = mix;
            }
        }
}

static void rcas_pass(std::vector<uint32_t> &pixels, int width, int height)
{
    /* The stops convention: 0 is the FSR maximum, higher is milder, (-1, 0)
       sharpens past the FSR default, and -1 or less skips the pass entirely
       (the plain xBRZ result). */
    if (rcas_sharpness <= -1) return;
    const double sharp = std::exp2(-rcas_sharpness);
    const double limit = 0.25 - 1.0 / 16.0;  /* FSR_RCAS_LIMIT */
    std::vector<uint32_t> source = pixels;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            uint32_t e = source[static_cast<size_t>(y) * width + x];
            uint32_t b = source[static_cast<size_t>((y + height - 1) % height) * width + x];
            uint32_t d = source[static_cast<size_t>(y) * width + (x + width - 1) % width];
            uint32_t f = source[static_cast<size_t>(y) * width + (x + 1) % width];
            uint32_t h = source[static_cast<size_t>((y + 1) % height) * width + x];
            double bL = rcas_luma(b), dL = rcas_luma(d), eL = rcas_luma(e);
            double fL = rcas_luma(f), hL = rcas_luma(h);
            /* Noise detection: the local contrast against the ring range. */
            double nz = 0.25 * (bL + dL + fL + hL) - eL;
            double highest = std::max(std::max(bL, dL), std::max(std::max(eL, fL), hL));
            double lowest = std::min(std::min(bL, dL), std::min(std::min(eL, fL), hL));
            nz = std::max(0.0, std::min(1.0, std::fabs(nz) / (highest - lowest + 1e-6)));
            nz = -0.5 * nz + 1.0;
            for (int c = 0; c < 3; ++c) {
                double bC = rcas_channel(b, c), dC = rcas_channel(d, c);
                double eC = rcas_channel(e, c), fC = rcas_channel(f, c);
                double hC = rcas_channel(h, c);
                double mn4 = std::min(std::min(bC, dC), std::min(fC, hC));
                double mx4 = std::max(std::max(bC, dC), std::max(fC, hC));
                double hitMin = std::min(mn4, eC) / (4.0 * mx4);
                double hitMax = (1.0 - std::max(mx4, eC)) / (4.0 * mn4 - 4.0);
                double lobe = std::max(-hitMin, hitMax);
                lobe = std::max(-limit, std::min(lobe, 0.0)) * sharp * nz;
                double rcpL = 1.0 / (4.0 * lobe + 1.0);
                double value = (lobe * (bC + dC + hC + fC) + eC) * rcpL;
                uint32_t *out = &pixels[static_cast<size_t>(y) * width + x];
                if (c == 0) *out = (*out & 0xff00ffff) | (static_cast<uint32_t>(
                    value < 0 ? 0 : value > 255 ? 255 : value + .5) << 16);
                else if (c == 1) *out = (*out & 0xffff00ff) | (static_cast<uint32_t>(
                    value < 0 ? 0 : value > 255 ? 255 : value + .5) << 8);
                else *out = (*out & 0xffffff00) | static_cast<uint32_t>(
                    value < 0 ? 0 : value > 255 ? 255 : value + .5);
            }
        }
}

extern "C" unsigned char *tv_texture_xbrz_enhance(const unsigned char *source, int width,
                                                  int height, int factor,
                                                  const unsigned char palette[768], int masked)
{
    if (factor < 2 || factor > 6) return NULL;  /* The xBRZ range. */
    size_t count = static_cast<size_t>(width) * height;
    std::vector<uint32_t> source_rgb(count);
    std::vector<uint32_t> target_rgb(static_cast<size_t>(count) * factor * factor * 4);
    unsigned char *output;
    for (size_t i = 0; i < count; ++i) {
        unsigned char index = source[i];
        /* Masked textures keep index 0 transparent: feed the palette color so
           the scaler sees the real edge, and restore the alpha afterwards. */
        source_rgb[i] = static_cast<uint32_t>(palette[index * 3] << 16)
                      | static_cast<uint32_t>(palette[index * 3 + 1] << 8)
                      | static_cast<uint32_t>(palette[index * 3 + 2]);
    }
    dedither_pass(source_rgb, width, height);
    smooth_pass(source_rgb, width, height);
    if (rcas_before_scale) rcas_pass(source_rgb, width, height);
    xbrz::scale(factor, source_rgb.data(), target_rgb.data(), width, height,
                xbrz::ColorFormat::rgb);
    if (!rcas_before_scale) rcas_pass(target_rgb, width * factor, height * factor);
    output = static_cast<unsigned char *>(malloc(static_cast<size_t>(count) * factor * factor * 4));
    if (!output) return NULL;
    for (int y = 0; y < height * factor; ++y)
        for (int x = 0; x < width * factor; ++x) {
            size_t i = static_cast<size_t>(y) * width * factor + x;
            unsigned index = source[y / factor * width + x / factor];
            unsigned char *pixel = output + i * 4;
            pixel[0] = static_cast<unsigned char>((target_rgb[i] >> 16) & 0xff);
            pixel[1] = static_cast<unsigned char>((target_rgb[i] >> 8) & 0xff);
            pixel[2] = static_cast<unsigned char>(target_rgb[i] & 0xff);
            pixel[3] = masked && !index ? 0 : 255;
            if (!pixel[3]) memcpy(pixel, palette, 3);
        }
    return output;
}
