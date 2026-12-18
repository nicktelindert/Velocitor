#include <atomic>
#include "bc7_cache.h"

#include "bc7decomp.h"
#include "bc7enc.h"

#include <algorithm>
#include <math.h>
#include <mutex>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <thread>
#include <vector>

namespace {

enum {
    DDS_HEADER_TOTAL = 4 + 124 + 20, /* magic + DDS_HEADER + DDS_HEADER_DXT10 */
    DDS_MAX_DIMENSION = 8192,
    MIP_TAPS = 12
};

const uint32_t kDdsMagic = 0x20534444u; /* "DDS " */
const uint32_t kDdsFourccDx10 = 0x30315844u; /* "DX10" */
const uint32_t kDdsdCaps = 0x00000001u;
const uint32_t kDdsdHeight = 0x00000002u;
const uint32_t kDdsdWidth = 0x00000004u;
const uint32_t kDdsdPixelformat = 0x00001000u;
const uint32_t kDdsdMipmapcount = 0x00020000u;
const uint32_t kDdsdLinearsize = 0x00080000u;
const uint32_t kDdpfFourcc = 0x00000004u;
const uint32_t kDdscapsComplex = 0x00000008u;
const uint32_t kDdscapsTexture = 0x00001000u;
const uint32_t kDdscapsMipmap = 0x00400000u;
const uint32_t kDxgiFormatBc7Unorm = 98u;
const uint32_t kD3d10ResourceTexture2d = 3u;

std::once_flag g_bc7_init_flag;

void ensure_bc7_initialized(void)
{
    std::call_once(g_bc7_init_flag, []() { bc7enc_compress_block_init(); });
}

void put_le32(unsigned char *dst, size_t offset, uint32_t value)
{
    dst[offset + 0] = (unsigned char)(value & 0xffu);
    dst[offset + 1] = (unsigned char)((value >> 8) & 0xffu);
    dst[offset + 2] = (unsigned char)((value >> 16) & 0xffu);
    dst[offset + 3] = (unsigned char)((value >> 24) & 0xffu);
}

uint32_t get_le32(const unsigned char *src, size_t offset)
{
    return (uint32_t)src[offset + 0]
         | ((uint32_t)src[offset + 1] << 8)
         | ((uint32_t)src[offset + 2] << 16)
         | ((uint32_t)src[offset + 3] << 24);
}

double bessel_i0(double x)
{
    double sum = 1.0, term = 1.0, half = x * 0.5;
    for (int k = 1; k <= 16; ++k) {
        term *= (half * half) / ((double)k * (double)k);
        sum += term;
        if (term < sum * 1e-15) break;
    }
    return sum;
}

float kaiser_sinc(double x)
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

static int mirror_mip_index(int s, int len)
{
    while (s < 0 || s >= len) {
        if (s < 0) s = -s - 1;
        if (s >= len) s = 2 * len - 1 - s;
    }
    return s;
}

void build_mip_taps(int src_len, int dst_len, int indices[MIP_TAPS], float weights[MIP_TAPS], int dst)
{
    double scale = (double)src_len / (double)dst_len;
    double center = (dst + 0.5) * scale - 0.5;
    int start = (int)floor(center - 3.0 * scale) + 1;
    float sum = 0.0f;
    for (int t = 0; t < MIP_TAPS; ++t) {
        int s = start + t;
        double dist = (s - center) / scale;
        float w = fabs(dist) < 3.0 ? kaiser_sinc(dist) : 0.0f;
        indices[t] = mirror_mip_index(s, src_len);
        weights[t] = w;
        sum += w;
    }
    if (sum > 0.0f) {
        for (int t = 0; t < MIP_TAPS; ++t) weights[t] /= sum;
    } else {
        int c = (int)center;
        indices[0] = mirror_mip_index(c, src_len);
        weights[0] = 1.0f;
        for (int t = 1; t < MIP_TAPS; ++t) weights[t] = 0.0f;
    }
}

bool downsample_kaiser_rgba(const unsigned char *src, int sw, int sh,
                            unsigned char *dst, int dw, int dh)
{
    std::vector<int> x_idx((size_t)dw * MIP_TAPS), y_idx((size_t)dh * MIP_TAPS);
    std::vector<float> x_w((size_t)dw * MIP_TAPS), y_w((size_t)dh * MIP_TAPS);
    std::vector<float> temp((size_t)dw * (size_t)sh * 4u);
    for (int x = 0; x < dw; ++x)
        build_mip_taps(sw, dw, &x_idx[(size_t)x * MIP_TAPS], &x_w[(size_t)x * MIP_TAPS], x);
    for (int y = 0; y < dh; ++y)
        build_mip_taps(sh, dh, &y_idx[(size_t)y * MIP_TAPS], &y_w[(size_t)y * MIP_TAPS], y);

    for (int y = 0; y < sh; ++y) {
        const unsigned char *srow = src + (size_t)y * (size_t)sw * 4u;
        float *trow = temp.data() + (size_t)y * (size_t)dw * 4u;
        for (int x = 0; x < dw; ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            const int *idx = &x_idx[(size_t)x * MIP_TAPS];
            const float *w = &x_w[(size_t)x * MIP_TAPS];
            for (int t = 0; t < MIP_TAPS; ++t) {
                if (w[t] == 0.0f) continue;
                const unsigned char *p = srow + (size_t)idx[t] * 4u;
                float pa = p[3] * (1.0f / 255.0f);
                r += w[t] * p[0] * pa;
                g += w[t] * p[1] * pa;
                b += w[t] * p[2] * pa;
                a += w[t] * pa;
            }
            trow[x * 4 + 0] = r;
            trow[x * 4 + 1] = g;
            trow[x * 4 + 2] = b;
            trow[x * 4 + 3] = a;
        }
    }
    for (int y = 0; y < dh; ++y) {
        unsigned char *drow = dst + (size_t)y * (size_t)dw * 4u;
        const int *idx = &y_idx[(size_t)y * MIP_TAPS];
        const float *w = &y_w[(size_t)y * MIP_TAPS];
        for (int x = 0; x < dw; ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int t = 0; t < MIP_TAPS; ++t) {
                if (w[t] == 0.0f) continue;
                const float *p = temp.data() + ((size_t)idx[t] * (size_t)dw + (size_t)x) * 4u;
                r += w[t] * p[0];
                g += w[t] * p[1];
                b += w[t] * p[2];
                a += w[t] * p[3];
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
    return true;
}

/* Downsamples a tangent-space normal map by averaging decoded [-1, 1] unit
   vectors over each 2x2 footprint and re-normalizing the result. */
void downsample_normal_rgba(const unsigned char *src, int sw, int sh,
                            unsigned char *dst, int dw, int dh)
{
    for (int y = 0; y < dh; ++y) {
        int y0 = y * 2;
        int y1 = (y0 + 1 < sh) ? (y0 + 1) : (sh - 1);
        const unsigned char *row0 = src + (size_t)y0 * (size_t)sw * 4u;
        const unsigned char *row1 = src + (size_t)y1 * (size_t)sw * 4u;
        unsigned char *drow = dst + (size_t)y * (size_t)dw * 4u;
        for (int x = 0; x < dw; ++x) {
            int x0 = x * 2;
            int x1 = (x0 + 1 < sw) ? (x0 + 1) : (sw - 1);
            const unsigned char *p[4] = {
                row0 + (size_t)x0 * 4u, row0 + (size_t)x1 * 4u,
                row1 + (size_t)x0 * 4u, row1 + (size_t)x1 * 4u
            };
            float nx = 0.0f, ny = 0.0f, nz = 0.0f;
            for (int k = 0; k < 4; ++k) {
                nx += p[k][0] * (2.0f / 255.0f) - 1.0f;
                ny += p[k][1] * (2.0f / 255.0f) - 1.0f;
                nz += p[k][2] * (2.0f / 255.0f) - 1.0f;
            }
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
            if (nz < 0.05f) {
                nz = 0.05f;
                len = sqrtf(nx * nx + ny * ny + nz * nz);
                nx /= len;
                ny /= len;
                nz /= len;
            }
            drow[x * 4 + 0] = (unsigned char)fminf(255.0f, fmaxf(0.0f, (nx * 0.5f + 0.5f) * 255.0f + 0.5f));
            drow[x * 4 + 1] = (unsigned char)fminf(255.0f, fmaxf(0.0f, (ny * 0.5f + 0.5f) * 255.0f + 0.5f));
            drow[x * 4 + 2] = (unsigned char)fminf(255.0f, fmaxf(0.0f, (nz * 0.5f + 0.5f) * 255.0f + 0.5f));
            drow[x * 4 + 3] = 255;
        }
    }
}

enum Bc7EncodeMode {
    BC7_ENCODE_COLOR = 0,
    BC7_ENCODE_LINEAR = 1,
    BC7_ENCODE_NORMAL = 2
};

void encode_block_rows(const unsigned char *pixels, int width, int height, int pitch,
                       int blocks_x, int row_begin, int row_end,
                       unsigned char *out_blocks,
                       const bc7enc_compress_block_params *params)
{
    unsigned char block_rgba[16 * 4];
    for (int by = row_begin; by < row_end; ++by) {
        for (int bx = 0; bx < blocks_x; ++bx) {
            for (int py = 0; py < 4; ++py) {
                int sy = by * 4 + py;
                if (sy >= height) sy = height - 1;
                const unsigned char *row = pixels + (size_t)sy * (size_t)pitch;
                if (bx * 4 + 4 <= width) {
                    memcpy(block_rgba + (size_t)py * 16u, row + (size_t)(bx * 4) * 4u, 16u);
                } else {
                    for (int px = 0; px < 4; ++px) {
                        int sx = bx * 4 + px;
                        if (sx >= width) sx = width - 1;
                        memcpy(block_rgba + ((size_t)py * 4u + (size_t)px) * 4u,
                               row + (size_t)sx * 4u, 4u);
                    }
                }
            }
            unsigned char *dst = out_blocks
                + ((size_t)by * (size_t)blocks_x + (size_t)bx) * BC7ENC_BLOCK_SIZE;
            bc7enc_compress_block(dst, block_rgba, params);
        }
    }
}

void encode_level_rgba(const unsigned char *pixels, int width, int height, int pitch,
                       unsigned char *out_blocks, const bc7enc_compress_block_params *params)
{
    const int blocks_x = (width + 3) / 4;
    const int blocks_y = (height + 3) / 4;
    unsigned int threads = std::thread::hardware_concurrency();
    if (threads < 1u) threads = 1u;
    if (threads > 8u) threads = 8u;

    if (threads == 1u || blocks_y < 16) {
        encode_block_rows(pixels, width, height, pitch, blocks_x, 0, blocks_y, out_blocks, params);
        return;
    }
    unsigned int worker_count = std::min(threads, (unsigned int)blocks_y);
    std::vector<std::thread> workers;
    workers.reserve(worker_count - 1u);
    for (unsigned int t = 0; t < worker_count; ++t) {
        int begin = (int)((size_t)t * (size_t)blocks_y / worker_count);
        int end = (int)((size_t)(t + 1u) * (size_t)blocks_y / worker_count);
        if (t + 1u == worker_count) {
            encode_block_rows(pixels, width, height, pitch, blocks_x, begin, end, out_blocks, params);
        } else {
            workers.emplace_back(encode_block_rows, pixels, width, height, pitch,
                                 blocks_x, begin, end, out_blocks, params);
        }
    }
    for (auto &w : workers) w.join();
}

int encode_surface_impl(const SDL_Surface *surface, int mip_levels,
                        Bc7EncodeMode mode, TvBc7Image *out)
{
    if (!surface || !out || !surface->pixels
        || surface->format != SDL_PIXELFORMAT_RGBA32
        || surface->w <= 0 || surface->h <= 0
        || (surface->w & 3) != 0 || (surface->h & 3) != 0
        || mip_levels < 1) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    ensure_bc7_initialized();

    const size_t total_bytes = tv_bc7_total_size(surface->w, surface->h, mip_levels);
    unsigned char *blocks = (unsigned char *)malloc(total_bytes);
    if (!blocks) {
        fprintf(stderr, "Cannot allocate %zu bytes for BC7 texture (%dx%d, %d mips)\n",
                total_bytes, surface->w, surface->h, mip_levels);
        return 0;
    }

    bc7enc_compress_block_params params;
    bc7enc_compress_block_params_init(&params);
    if (mode != BC7_ENCODE_COLOR)
        bc7enc_compress_block_params_init_linear_weights(&params);
    /* 16 mode-1 partitions with filterbank + least-squares gives high visual
       quality on game terrain tiles while keeping first-load compression fast. */
    params.m_max_partitions_mode = 16;
    params.m_uber_level = 0;

    size_t offset = 0;
    encode_level_rgba((const unsigned char *)surface->pixels,
                      surface->w, surface->h, surface->pitch,
                      blocks + offset, &params);
    offset += tv_bc7_mip_size(surface->w, surface->h, 0);

    if (mip_levels > 1) {
        int prev_w = surface->w, prev_h = surface->h;
        std::vector<unsigned char> prev((size_t)prev_w * (size_t)prev_h * 4u);
        for (int y = 0; y < prev_h; ++y) {
            memcpy(prev.data() + (size_t)y * (size_t)prev_w * 4u,
                   (const unsigned char *)surface->pixels + (size_t)y * (size_t)surface->pitch,
                   (size_t)prev_w * 4u);
        }
        for (int level = 1; level < mip_levels; ++level) {
            int mw = prev_w > 1 ? prev_w / 2 : 1;
            int mh = prev_h > 1 ? prev_h / 2 : 1;
            std::vector<unsigned char> curr((size_t)mw * (size_t)mh * 4u);
            if (mode == BC7_ENCODE_NORMAL)
                downsample_normal_rgba(prev.data(), prev_w, prev_h, curr.data(), mw, mh);
            else
                downsample_kaiser_rgba(prev.data(), prev_w, prev_h, curr.data(), mw, mh);
            encode_level_rgba(curr.data(), mw, mh, mw * 4, blocks + offset, &params);
            offset += tv_bc7_mip_size(surface->w, surface->h, level);
            prev.swap(curr);
            prev_w = mw;
            prev_h = mh;
        }
    }

    out->width = surface->w;
    out->height = surface->h;
    out->mip_levels = mip_levels;
    out->size = total_bytes;
    out->blocks = blocks;
    return 1;
}

} /* namespace */

extern "C" {

int tv_bc7_mip_count(int width, int height)
{
    int side = width > height ? width : height;
    int levels = 1;
    if (side <= 0) return 0;
    while (side > 1) {
        side >>= 1;
        ++levels;
    }
    return levels;
}

size_t tv_bc7_mip_size(int width, int height, int level)
{
    if (width <= 0 || height <= 0 || level < 0) return 0;
    int mw = level < 30 ? (width >> level) : 0;
    int mh = level < 30 ? (height >> level) : 0;
    if (mw < 1) mw = 1;
    if (mh < 1) mh = 1;
    return (size_t)((mw + 3) / 4) * (size_t)((mh + 3) / 4) * BC7ENC_BLOCK_SIZE;
}

size_t tv_bc7_total_size(int width, int height, int mip_levels)
{
    size_t total = 0;
    if (width <= 0 || height <= 0 || mip_levels < 1) return 0;
    for (int level = 0; level < mip_levels; ++level)
        total += tv_bc7_mip_size(width, height, level);
    return total;
}

void tv_bc7_free(TvBc7Image *image)
{
    if (!image) return;
    free(image->blocks);
    memset(image, 0, sizeof(*image));
}

int tv_bc7_encode_surface(const SDL_Surface *surface, TvBc7Image *out)
{
    return encode_surface_impl(surface, 1, BC7_ENCODE_COLOR, out);
}

int tv_bc7_encode_surface_mips(const SDL_Surface *surface, TvBc7Image *out)
{
    if (!surface) return 0;
    return encode_surface_impl(surface, tv_bc7_mip_count(surface->w, surface->h),
                               BC7_ENCODE_COLOR, out);
}

int tv_bc7_encode_surface_linear_mips(const SDL_Surface *surface, TvBc7Image *out)
{
    if (!surface) return 0;
    return encode_surface_impl(surface, tv_bc7_mip_count(surface->w, surface->h),
                               BC7_ENCODE_LINEAR, out);
}

int tv_bc7_encode_surface_normal_mips(const SDL_Surface *surface, TvBc7Image *out)
{
    if (!surface) return 0;
    return encode_surface_impl(surface, tv_bc7_mip_count(surface->w, surface->h),
                               BC7_ENCODE_NORMAL, out);
}

SDL_Surface *tv_bc7_decode_mip_surface(const TvBc7Image *image, int level)
{
    if (!image || !image->blocks || image->width <= 0 || image->height <= 0
        || (image->width & 3) != 0 || (image->height & 3) != 0
        || level < 0 || level >= (image->mip_levels > 0 ? image->mip_levels : 1)) {
        return NULL;
    }
    int mw = level < 30 ? (image->width >> level) : 0;
    int mh = level < 30 ? (image->height >> level) : 0;
    if (mw < 1) mw = 1;
    if (mh < 1) mh = 1;
    size_t offset = 0;
    for (int l = 0; l < level; ++l)
        offset += tv_bc7_mip_size(image->width, image->height, l);
    const size_t level_bytes = tv_bc7_mip_size(image->width, image->height, level);
    if (image->size < offset + level_bytes) return NULL;

    const int blocks_x = (mw + 3) / 4;
    const int blocks_y = (mh + 3) / 4;
    SDL_Surface *surface = SDL_CreateSurface(mw, mh, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return NULL;

    bc7decomp::color_rgba unpacked[16];
    for (int by = 0; by < blocks_y; ++by) {
        for (int bx = 0; bx < blocks_x; ++bx) {
            const unsigned char *block = image->blocks + offset
                + ((size_t)by * (size_t)blocks_x + (size_t)bx) * BC7ENC_BLOCK_SIZE;
            if (!bc7decomp::unpack_bc7(block, unpacked)) {
                memset(unpacked, 0, sizeof(unpacked));
            }
            for (int py = 0; py < 4 && by * 4 + py < mh; ++py) {
                int copy_w = mw - bx * 4;
                if (copy_w > 4) copy_w = 4;
                unsigned char *dst = (unsigned char *)surface->pixels
                    + (size_t)(by * 4 + py) * (size_t)surface->pitch
                    + (size_t)(bx * 4) * 4u;
                memcpy(dst, &unpacked[py * 4], (size_t)copy_w * 4u);
            }
        }
    }
    return surface;
}

SDL_Surface *tv_bc7_decode_surface(const TvBc7Image *image)
{
    return tv_bc7_decode_mip_surface(image, 0);
}

int tv_bc7_write_dds(const char *path, const TvBc7Image *image)
{
    if (!path || !*path || !image || !image->blocks
        || image->width <= 0 || image->height <= 0
        || (image->width & 3) != 0 || (image->height & 3) != 0) {
        return 0;
    }
    const int mips = image->mip_levels > 0 ? image->mip_levels : 1;
    const int max_mips = tv_bc7_mip_count(image->width, image->height);
    if (mips > max_mips) return 0;
    const size_t expected = tv_bc7_total_size(image->width, image->height, mips);
    const size_t mip0_size = tv_bc7_mip_size(image->width, image->height, 0);
    if (image->size != expected) return 0;

    unsigned char header[DDS_HEADER_TOTAL];
    memset(header, 0, sizeof(header));
    put_le32(header, 0, kDdsMagic);
    /* DDS_HEADER starts at offset 4 */
    put_le32(header, 4 + 0, 124u); /* dwSize */
    put_le32(header, 4 + 4,
             kDdsdCaps | kDdsdHeight | kDdsdWidth | kDdsdPixelformat | kDdsdLinearsize
             | (mips > 1 ? kDdsdMipmapcount : 0u));
    put_le32(header, 4 + 8, (uint32_t)image->height);
    put_le32(header, 4 + 12, (uint32_t)image->width);
    put_le32(header, 4 + 16, (uint32_t)mip0_size); /* dwPitchOrLinearSize (mip 0) */
    put_le32(header, 4 + 20, 1u); /* dwDepth */
    put_le32(header, 4 + 24, (uint32_t)mips); /* dwMipMapCount */
    /* DDS_PIXELFORMAT starts at offset 4 + 72 = 76 */
    put_le32(header, 76 + 0, 32u); /* dwSize */
    put_le32(header, 76 + 4, kDdpfFourcc);
    put_le32(header, 76 + 8, kDdsFourccDx10);
    /* dwCaps starts at offset 4 + 104 = 108 */
    put_le32(header, 108,
             kDdscapsTexture | (mips > 1 ? (kDdscapsComplex | kDdscapsMipmap) : 0u));
    /* DDS_HEADER_DXT10 starts at offset 128 */
    put_le32(header, 128 + 0, kDxgiFormatBc7Unorm);
    put_le32(header, 128 + 4, kD3d10ResourceTexture2d);
    put_le32(header, 128 + 8, 0u); /* miscFlag */
    put_le32(header, 128 + 12, 1u); /* arraySize */
    put_le32(header, 128 + 16, 0u); /* miscFlags2 */

    char *temporary = (char *)malloc(strlen(path) + 64);
    if (!temporary) return 0;
    static std::atomic<unsigned> sequence{0};
    sprintf(temporary, "%s.tmp.%llu.%u", path, (unsigned long long)SDL_GetPerformanceCounter(), ++sequence);

    SDL_IOStream *io = SDL_IOFromFile(temporary, "wb");
    if (!io) {
        fprintf(stderr, "Cannot create BC7 DDS %s: %s\n", temporary, SDL_GetError());
        free(temporary);
        return 0;
    }
    int ok = SDL_WriteIO(io, header, sizeof(header)) == sizeof(header)
          && SDL_WriteIO(io, image->blocks, image->size) == image->size;
    if (ok && !SDL_FlushIO(io)) ok = 0;
    if (!SDL_CloseIO(io)) ok = 0;
    if (ok && !SDL_RenamePath(temporary, path)) ok = 0;
    if (!ok) {
        fprintf(stderr, "Cannot save BC7 DDS %s: %s\n", path, SDL_GetError());
        SDL_RemovePath(temporary);
    }
    free(temporary);
    return ok;
}

int tv_bc7_read_dds(const char *path, TvBc7Image *out)
{
    if (!path || !*path || !out) return 0;
    memset(out, 0, sizeof(*out));

    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) return 0;

    unsigned char header[DDS_HEADER_TOTAL];
    if (SDL_ReadIO(io, header, sizeof(header)) != sizeof(header)) {
        SDL_CloseIO(io);
        return 0;
    }

    const uint32_t magic = get_le32(header, 0);
    const uint32_t hdr_size = get_le32(header, 4);
    const uint32_t height = get_le32(header, 12);
    const uint32_t width = get_le32(header, 16);
    const uint32_t raw_mips = get_le32(header, 28);
    const uint32_t pf_size = get_le32(header, 76);
    const uint32_t pf_flags = get_le32(header, 80);
    const uint32_t pf_fourcc = get_le32(header, 84);
    const uint32_t dxgi_format = get_le32(header, 128);
    const uint32_t res_dim = get_le32(header, 132);
    const uint32_t array_size = get_le32(header, 140);

    if (magic != kDdsMagic || hdr_size != 124u || pf_size != 32u
        || (pf_flags & kDdpfFourcc) == 0 || pf_fourcc != kDdsFourccDx10
        || dxgi_format != kDxgiFormatBc7Unorm || res_dim != kD3d10ResourceTexture2d
        || array_size != 1u
        || width == 0u || height == 0u
        || width > DDS_MAX_DIMENSION || height > DDS_MAX_DIMENSION
        || (width & 3u) != 0u || (height & 3u) != 0u) {
        SDL_CloseIO(io);
        return 0;
    }

    const int mips = (int)raw_mips;
    const int max_mips = tv_bc7_mip_count((int)width, (int)height);
    if (mips < 1 || mips > max_mips) {
        SDL_CloseIO(io);
        return 0;
    }

    const size_t expected = tv_bc7_total_size((int)width, (int)height, mips);
    Sint64 file_size = SDL_GetIOSize(io);
    if (file_size >= 0 && (size_t)file_size != sizeof(header) + expected) {
        SDL_CloseIO(io);
        return 0;
    }

    unsigned char *blocks = (unsigned char *)malloc(expected);
    if (!blocks) {
        SDL_CloseIO(io);
        return 0;
    }
    size_t got = SDL_ReadIO(io, blocks, expected);
    unsigned char extra = 0;
    size_t trailing = SDL_ReadIO(io, &extra, 1);
    SDL_CloseIO(io);
    if (got != expected || trailing != 0) {
        free(blocks);
        return 0;
    }

    out->width = (int)width;
    out->height = (int)height;
    out->mip_levels = mips;
    out->size = expected;
    out->blocks = blocks;
    return 1;
}

} /* extern "C" */
