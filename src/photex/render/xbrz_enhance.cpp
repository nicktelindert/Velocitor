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

static void rcas_pass(std::vector<uint32_t> &pixels, int width, int height)
{
    /* The sharpness in stops: 0 is maximum, higher is milder. */
    const double sharpness = 0.5;
    const double sharp = std::exp2(-sharpness);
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
    xbrz::scale(factor, source_rgb.data(), target_rgb.data(), width, height,
                xbrz::ColorFormat::rgb);
    rcas_pass(target_rgb, width * factor, height * factor);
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
