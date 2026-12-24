#include "proc_synth.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct Vec3 {
    float r, g, b;
    Vec3 operator+(const Vec3 &o) const { return {r + o.r, g + o.g, b + o.b}; }
    Vec3 operator-(const Vec3 &o) const { return {r - o.r, g - o.g, b - o.b}; }
    Vec3 operator*(float s) const { return {r * s, g * s, b * s}; }
    Vec3 operator*(const Vec3 &o) const { return {r * o.r, g * o.g, b * o.b}; }
};

inline float clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

inline Vec3 clamp3(const Vec3 &v, float lo, float hi) {
    return {clampf(v.r, lo, hi), clampf(v.g, lo, hi), clampf(v.b, lo, hi)};
}

inline float smoothstep(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0 + 1e-8f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float luma3(const Vec3 &c) {
    return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
}

inline int wrap_or_reflect(int i, int n, bool wrap) {
    if (wrap) {
        int r = i % n;
        return r < 0 ? r + n : r;
    }
    if (i < 0) return -i < n ? -i : (n - 1);
    if (i >= n) {
        int r = 2 * n - 2 - i;
        return r >= 0 ? r : 0;
    }
    return i;
}

inline uint32_t hash_u32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float hash2d_01(int x, int y, uint32_t seed) {
    uint32_t h = hash_u32((uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 1442695041u);
    return (float)(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

/* Exact periodic 2D value noise on [0, size) with integer period (fx, fy). */
void periodic_value_noise(int size, int fx, int fy, uint32_t seed, std::vector<float> &out) {
    out.resize((size_t)size * size);
    std::vector<float> grid((size_t)fx * fy);
    for (int gy = 0; gy < fy; ++gy)
        for (int gx = 0; gx < fx; ++gx)
            grid[(size_t)gy * fx + gx] = hash2d_01(gx, gy, seed);

    std::vector<int> x0(size), x1(size);
    std::vector<float> ux(size);
    for (int x = 0; x < size; ++x) {
        float sx = ((float)x / (float)size) * (float)fx;
        int ix = (int)std::floor(sx);
        float f = sx - (float)ix;
        x0[x] = ((ix % fx) + fx) % fx;
        x1[x] = (x0[x] + 1) % fx;
        ux[x] = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    }

    for (int y = 0; y < size; ++y) {
        float sy = ((float)y / (float)size) * (float)fy;
        int iy = (int)std::floor(sy);
        float f = sy - (float)iy;
        int y0 = ((iy % fy) + fy) % fy;
        int y1 = (y0 + 1) % fy;
        float uy = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
        const float *row0 = &grid[(size_t)y0 * fx];
        const float *row1 = &grid[(size_t)y1 * fx];
        float *dst = &out[(size_t)y * size];
        for (int x = 0; x < size; ++x) {
            float g00 = row0[x0[x]], g10 = row0[x1[x]];
            float g01 = row1[x0[x]], g11 = row1[x1[x]];
            float top = g00 + (g10 - g00) * ux[x];
            float bot = g01 + (g11 - g01) * ux[x];
            dst[x] = top + (bot - top) * uy;
        }
    }
}

void periodic_fbm(int size, int base_fx, int base_fy, int octaves, uint32_t seed,
                  float persistence, bool ridged, std::vector<float> &out) {
    out.assign((size_t)size * size, 0.0f);
    std::vector<float> tmp;
    float amp = 1.0f, norm = 0.0f;
    int fx = base_fx, fy = base_fy;
    for (int o = 0; o < octaves; ++o) {
        periodic_value_noise(size, fx, fy, seed + (uint32_t)o * 97u, tmp);
        for (size_t i = 0; i < out.size(); ++i) {
            float n = tmp[i];
            if (ridged) {
                n = 1.0f - std::fabs(n * 2.0f - 1.0f);
                n *= n;
            }
            out[i] += n * amp;
        }
        norm += amp;
        amp *= persistence;
        fx *= 2;
        fy *= 2;
    }
    float inv = 1.0f / norm;
    for (float &v : out) v *= inv;
}

void box_blur_2d(const std::vector<float> &src, int w, int h, int r,
                 bool wrap_x, bool wrap_y, std::vector<float> &dst) {
    if (r <= 0) {
        dst = src;
        return;
    }
    std::vector<float> tmp((size_t)w * h);
    float inv = 1.0f / (float)(2 * r + 1);
    for (int y = 0; y < h; ++y) {
        const float *srow = &src[(size_t)y * w];
        float *trow = &tmp[(size_t)y * w];
        float acc = 0.0f;
        for (int k = -r; k <= r; ++k) acc += srow[wrap_or_reflect(k, w, wrap_x)];
        trow[0] = acc * inv;
        for (int x = 1; x < w; ++x) {
            acc -= srow[wrap_or_reflect(x - r - 1, w, wrap_x)];
            acc += srow[wrap_or_reflect(x + r, w, wrap_x)];
            trow[x] = acc * inv;
        }
    }
    dst.resize((size_t)w * h);
    for (int x = 0; x < w; ++x) {
        float acc = 0.0f;
        for (int k = -r; k <= r; ++k) acc += tmp[(size_t)wrap_or_reflect(k, h, wrap_y) * w + x];
        dst[x] = acc * inv;
        for (int y = 1; y < h; ++y) {
            acc -= tmp[(size_t)wrap_or_reflect(y - r - 1, h, wrap_y) * w + x];
            acc += tmp[(size_t)wrap_or_reflect(y + r, h, wrap_y) * w + x];
            dst[(size_t)y * w + x] = acc * inv;
        }
    }
}

void box_blur_rgb(const std::vector<Vec3> &src, int w, int h, int r,
                  bool wrap_x, bool wrap_y, std::vector<Vec3> &dst) {
    if (r <= 0) {
        dst = src;
        return;
    }
    std::vector<float> c_in((size_t)w * h), c_out;
    dst.resize((size_t)w * h);
    for (int ch = 0; ch < 3; ++ch) {
        for (size_t i = 0; i < src.size(); ++i)
            c_in[i] = ch == 0 ? src[i].r : (ch == 1 ? src[i].g : src[i].b);
        box_blur_2d(c_in, w, h, r, wrap_x, wrap_y, c_out);
        for (size_t i = 0; i < src.size(); ++i) {
            if (ch == 0) dst[i].r = c_out[i];
            else if (ch == 1) dst[i].g = c_out[i];
            else dst[i].b = c_out[i];
        }
    }
}

inline float cubic_weight(float t) {
    float a = std::fabs(t);
    if (a < 1.0f) return (1.5f * a - 2.5f) * a * a + 1.0f;
    if (a < 2.0f) return ((-0.5f * a + 2.5f) * a - 4.0f) * a + 2.0f;
    return 0.0f;
}

void upsample_bicubic_1ch(const std::vector<float> &src, int sw, int sh,
                          int dw, int dh, bool wrap_x, bool wrap_y,
                          std::vector<float> &dst) {
    dst.resize((size_t)dw * dh);
    std::vector<int> ix(dw * 4);
    std::vector<float> wx(dw * 4);
    for (int x = 0; x < dw; ++x) {
        float sx = ((float)x + 0.5f) * (float)sw / (float)dw - 0.5f;
        int x0 = (int)std::floor(sx);
        float fx = sx - (float)x0;
        float wsum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            ix[x * 4 + k] = wrap_or_reflect(x0 - 1 + k, sw, wrap_x);
            wx[x * 4 + k] = cubic_weight(fx - (float)(k - 1));
            wsum += wx[x * 4 + k];
        }
        for (int k = 0; k < 4; ++k) wx[x * 4 + k] /= wsum;
    }
    std::vector<float> tmp((size_t)sh * dw);
    for (int y = 0; y < sh; ++y) {
        const float *srow = &src[(size_t)y * sw];
        float *trow = &tmp[(size_t)y * dw];
        for (int x = 0; x < dw; ++x) {
            trow[x] = srow[ix[x * 4 + 0]] * wx[x * 4 + 0]
                    + srow[ix[x * 4 + 1]] * wx[x * 4 + 1]
                    + srow[ix[x * 4 + 2]] * wx[x * 4 + 2]
                    + srow[ix[x * 4 + 3]] * wx[x * 4 + 3];
        }
    }
    for (int y = 0; y < dh; ++y) {
        float sy = ((float)y + 0.5f) * (float)sh / (float)dh - 0.5f;
        int y0 = (int)std::floor(sy);
        float fy = sy - (float)y0;
        int iy[4];
        float wy[4], wsum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            iy[k] = wrap_or_reflect(y0 - 1 + k, sh, wrap_y);
            wy[k] = cubic_weight(fy - (float)(k - 1));
            wsum += wy[k];
        }
        for (int k = 0; k < 4; ++k) wy[k] /= wsum;
        float *drow = &dst[(size_t)y * dw];
        const float *r0 = &tmp[(size_t)iy[0] * dw];
        const float *r1 = &tmp[(size_t)iy[1] * dw];
        const float *r2 = &tmp[(size_t)iy[2] * dw];
        const float *r3 = &tmp[(size_t)iy[3] * dw];
        for (int x = 0; x < dw; ++x)
            drow[x] = r0[x] * wy[0] + r1[x] * wy[1] + r2[x] * wy[2] + r3[x] * wy[3];
    }
}

void upsample_bicubic_rgb(const std::vector<Vec3> &src, int sw, int sh,
                          int dw, int dh, bool wrap_x, bool wrap_y,
                          std::vector<Vec3> &dst) {
    std::vector<float> c_in((size_t)sw * sh), c_out;
    dst.resize((size_t)dw * dh);
    for (int ch = 0; ch < 3; ++ch) {
        for (size_t i = 0; i < src.size(); ++i)
            c_in[i] = ch == 0 ? src[i].r : (ch == 1 ? src[i].g : src[i].b);
        upsample_bicubic_1ch(c_in, sw, sh, dw, dh, wrap_x, wrap_y, c_out);
        for (size_t i = 0; i < dst.size(); ++i) {
            float v = clampf(c_out[i], 0.0f, 1.0f);
            if (ch == 0) dst[i].r = v;
            else if (ch == 1) dst[i].g = v;
            else dst[i].b = v;
        }
    }
}

inline Vec3 sample_bilinear_rgb(const std::vector<Vec3> &img, int w, int h,
                                float sx, float sy, bool wrap_x, bool wrap_y) {
    if (wrap_x) {
        sx = std::fmod(sx, (float)w);
        if (sx < 0.0f) sx += (float)w;
    } else {
        sx = clampf(sx, 0.0f, (float)(w - 1));
    }
    if (wrap_y) {
        sy = std::fmod(sy, (float)h);
        if (sy < 0.0f) sy += (float)h;
    } else {
        sy = clampf(sy, 0.0f, (float)(h - 1));
    }
    int x0 = (int)std::floor(sx);
    int y0 = (int)std::floor(sy);
    float fx = sx - (float)x0;
    float fy = sy - (float)y0;
    x0 = wrap_x ? (x0 % w) : (x0 >= w ? w - 1 : x0);
    y0 = wrap_y ? (y0 % h) : (y0 >= h ? h - 1 : y0);
    int x1 = wrap_x ? ((x0 + 1) % w) : (x0 + 1 < w ? x0 + 1 : w - 1);
    int y1 = wrap_y ? ((y0 + 1) % h) : (y0 + 1 < h ? y0 + 1 : h - 1);
    const Vec3 &c00 = img[(size_t)y0 * w + x0];
    const Vec3 &c10 = img[(size_t)y0 * w + x1];
    const Vec3 &c01 = img[(size_t)y1 * w + x0];
    const Vec3 &c11 = img[(size_t)y1 * w + x1];
    Vec3 top = c00 * (1.0f - fx) + c10 * fx;
    Vec3 bot = c01 * (1.0f - fx) + c11 * fx;
    return top * (1.0f - fy) + bot * fy;
}

/* Structure-Tensor Anisotropic Edge-Directed Refinement (non-cartoony). */
void structure_tensor_refine(std::vector<Vec3> &cur, int w, int h,
                             bool wrap_x, bool wrap_y,
                             int tangent_steps, float sharpen_amt) {
    const size_t n = (size_t)w * h;
    std::vector<float> luma(n), gx(n), gy(n), gxx(n), gyy(n), gxy(n);
    std::vector<float> jxx(n), jyy(n), jxy(n);
    std::vector<Vec3> next(n);

    for (int step = 0; step < tangent_steps; ++step) {
        for (size_t i = 0; i < n; ++i) luma[i] = luma3(cur[i]);
        for (int y = 0; y < h; ++y) {
            int ym = wrap_or_reflect(y - 1, h, wrap_y);
            int yp = wrap_or_reflect(y + 1, h, wrap_y);
            for (int x = 0; x < w; ++x) {
                int xm = wrap_or_reflect(x - 1, w, wrap_x);
                int xp = wrap_or_reflect(x + 1, w, wrap_x);
                float d_x = (3.0f * luma[(size_t)ym * w + xp] + 10.0f * luma[(size_t)y * w + xp] + 3.0f * luma[(size_t)yp * w + xp]
                           - 3.0f * luma[(size_t)ym * w + xm] - 10.0f * luma[(size_t)y * w + xm] - 3.0f * luma[(size_t)yp * w + xm]) / 32.0f;
                float d_y = (3.0f * luma[(size_t)yp * w + xm] + 10.0f * luma[(size_t)yp * w + x] + 3.0f * luma[(size_t)yp * w + xp]
                           - 3.0f * luma[(size_t)ym * w + xm] - 10.0f * luma[(size_t)ym * w + x] - 3.0f * luma[(size_t)ym * w + xp]) / 32.0f;
                size_t idx = (size_t)y * w + x;
                gx[idx] = d_x;
                gy[idx] = d_y;
                gxx[idx] = d_x * d_x;
                gyy[idx] = d_y * d_y;
                gxy[idx] = d_x * d_y;
            }
        }
        box_blur_2d(gxx, w, h, 2, wrap_x, wrap_y, jxx);
        box_blur_2d(gyy, w, h, 2, wrap_x, wrap_y, jyy);
        box_blur_2d(gxy, w, h, 2, wrap_x, wrap_y, jxy);

        /* Pass 1: Smooth strictly ALONG local edge tangent */
        std::vector<float> nx_arr(n), ny_arr(n), es_arr(n);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                size_t idx = (size_t)y * w + x;
                float tr = jxx[idx] + jyy[idx];
                float diff = jxx[idx] - jyy[idx];
                float disc = std::sqrt(diff * diff + 4.0f * jxy[idx] * jxy[idx] + 1e-12f);
                float lam1 = 0.5f * (tr + disc);
                float lam2 = 0.5f * (tr - disc);
                float coh = (lam1 - lam2) / (lam1 + lam2 + 1e-5f);
                float es = smoothstep(0.0002f, 0.004f, lam1) * smoothstep(0.25f, 0.75f, coh);
                float ang = 0.5f * std::atan2(2.0f * jxy[idx], diff + 1e-12f);
                float nx = std::cos(ang), ny = std::sin(ang);
                float tx = -ny, ty = nx;
                nx_arr[idx] = nx;
                ny_arr[idx] = ny;
                es_arr[idx] = es;

                if (es > 0.005f) {
                    Vec3 sm2 = sample_bilinear_rgb(cur, w, h, (float)x - tx * 2.0f, (float)y - ty * 2.0f, wrap_x, wrap_y);
                    Vec3 sm1 = sample_bilinear_rgb(cur, w, h, (float)x - tx, (float)y - ty, wrap_x, wrap_y);
                    Vec3 sp1 = sample_bilinear_rgb(cur, w, h, (float)x + tx, (float)y + ty, wrap_x, wrap_y);
                    Vec3 sp2 = sample_bilinear_rgb(cur, w, h, (float)x + tx * 2.0f, (float)y + ty * 2.0f, wrap_x, wrap_y);
                    Vec3 along = sm2 * 0.12f + sm1 * 0.24f + cur[idx] * 0.28f + sp1 * 0.24f + sp2 * 0.12f;
                    float blend = es * 0.85f;
                    next[idx] = cur[idx] * (1.0f - blend) + along * blend;
                } else {
                    next[idx] = cur[idx];
                }
            }
        }
        cur.swap(next);

        /* Pass 2: Clamped sharpen strictly ACROSS edge normal (no haloing!) */
        if (sharpen_amt > 0.0f) {
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    size_t idx = (size_t)y * w + x;
                    float es = es_arr[idx];
                    if (es > 0.005f) {
                        float nx = nx_arr[idx], ny = ny_arr[idx];
                        Vec3 nm1 = sample_bilinear_rgb(cur, w, h, (float)x - nx, (float)y - ny, wrap_x, wrap_y);
                        Vec3 np1 = sample_bilinear_rgb(cur, w, h, (float)x + nx, (float)y + ny, wrap_x, wrap_y);
                        Vec3 c = cur[idx];
                        float amt = sharpen_amt * es;
                        auto sh = [&](float cv, float a, float b) {
                            float lo = std::min(cv, std::min(a, b));
                            float hi = std::max(cv, std::max(a, b));
                            return clampf(cv + (cv - 0.5f * (a + b)) * amt, lo, hi);
                        };
                        next[idx] = {sh(c.r, nm1.r, np1.r), sh(c.g, nm1.g, np1.g), sh(c.b, nm1.b, np1.b)};
                    } else {
                        next[idx] = cur[idx];
                    }
                }
            }
            cur.swap(next);
        }
    }
}

void anisotropic_upscale_64(const std::vector<Vec3> &rgb64, int out_size,
                            bool wrap_x, bool wrap_y, std::vector<Vec3> &out) {
    std::vector<Vec3> u128, u256;
    upsample_bicubic_rgb(rgb64, 64, 64, 128, 128, wrap_x, wrap_y, u128);
    structure_tensor_refine(u128, 128, 128, wrap_x, wrap_y, 2, 0.55f);

    upsample_bicubic_rgb(u128, 128, 128, 256, 256, wrap_x, wrap_y, u256);
    structure_tensor_refine(u256, 256, 256, wrap_x, wrap_y, 2, 0.65f);

    if (out_size <= 256) {
        out.swap(u256);
        return;
    }
    upsample_bicubic_rgb(u256, 256, 256, out_size, out_size, wrap_x, wrap_y, out);
    structure_tensor_refine(out, out_size, out_size, wrap_x, wrap_y, 1, 0.70f);
}

void anisotropic_upscale_256(const std::vector<Vec3> &rgb256, int out_size,
                             bool wrap_x, bool wrap_y, std::vector<Vec3> &out) {
    if (out_size <= 256) {
        out = rgb256;
        structure_tensor_refine(out, 256, 256, wrap_x, wrap_y, 1, 0.45f);
        return;
    }
    upsample_bicubic_rgb(rgb256, 256, 256, out_size, out_size, wrap_x, wrap_y, out);
    structure_tensor_refine(out, out_size, out_size, wrap_x, wrap_y, 1, 0.60f);
}

void per_class_macro_color(const std::vector<Vec3> &rgb64, const std::vector<float> &w64,
                           int out_size, bool wrap_x, bool wrap_y, int blur_r,
                           std::vector<Vec3> &out) {
    Vec3 gcol = {0.0f, 0.0f, 0.0f};
    float wtot = 1e-5f;
    std::vector<Vec3> weighted(4096);
    for (int i = 0; i < 4096; ++i) {
        float w = clampf(w64[i], 0.0f, 1.0f);
        weighted[i] = rgb64[i] * w;
        gcol = gcol + weighted[i];
        wtot += w;
    }
    gcol = gcol * (1.0f / wtot);

    std::vector<Vec3> num;
    std::vector<float> den;
    box_blur_rgb(weighted, 64, 64, blur_r, wrap_x, wrap_y, num);
    box_blur_2d(w64, 64, 64, blur_r, wrap_x, wrap_y, den);

    std::vector<Vec3> col64(4096);
    for (int i = 0; i < 4096; ++i) {
        float d = den[i] + 1e-4f;
        Vec3 loc = num[i] * (1.0f / d);
        float conf = smoothstep(0.05f, 0.25f, den[i]);
        col64[i] = loc * conf + gcol * (1.0f - conf);
    }
    upsample_bicubic_rgb(col64, 64, 64, out_size, out_size, wrap_x, wrap_y, out);
}

std::string uppercase_basename(const char *name) {
    if (!name) return "";
    const char *base = name;
    for (const char *p = name; *p; ++p)
        if (*p == '/' || *p == '\\') base = p + 1;
    std::string s;
    for (const char *p = base; *p; ++p)
        s.push_back((char)(*p >= 'a' && *p <= 'z' ? (*p - 'a' + 'A') : *p));
    return s;
}

bool starts_with(const std::string &s, const char *prefix) {
    size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

bool contains_str(const std::string &s, const char *sub) {
    return s.find(sub) != std::string::npos;
}

enum class ThemeKind {
    Arctic,
    Desert,
    Canyon,
    Lava,
    Alien,
    Mine,
    Bughunt,
    Generic
};

ThemeKind detect_theme(const std::string &u, const std::vector<Vec3> &rgb64) {
    (void)rgb64;
    if (starts_with(u, "MARK") || starts_with(u, "ICE") || starts_with(u, "COMPAN") || u == "SNORING.RAW")
        return ThemeKind::Arctic;
    if (starts_with(u, "GOODSAND") || starts_with(u, "DESERT") || starts_with(u, "FORT-")
        || starts_with(u, "SPINE") || starts_with(u, "SKELETN"))
        return ThemeKind::Desert;
    if (starts_with(u, "LAVA") || starts_with(u, "LRCK") || starts_with(u, "LROCK") || contains_str(u, "MAGMA"))
        return ThemeKind::Lava;
    if (starts_with(u, "ALIEN") || starts_with(u, "APAN") || starts_with(u, "HANGT")
        || starts_with(u, "BORG") || starts_with(u, "CORE") || starts_with(u, "MCORE")
        || starts_with(u, "GIG"))
        return ThemeKind::Alien;
    if (starts_with(u, "CANYON") || starts_with(u, "CANYN") || starts_with(u, "CANBASE")
        || starts_with(u, "CANPAD") || starts_with(u, "CANHOLE")
        || starts_with(u, "MESA") || starts_with(u, "RED"))
        return ThemeKind::Canyon;
    if (starts_with(u, "MINE") || starts_with(u, "ASTRO") || starts_with(u, "ASTRAN") || starts_with(u, "CRAT")
        || starts_with(u, "GBUB") || starts_with(u, "GBRCK") || starts_with(u, "MBASE")
        || u == "DRI.RAW" || u == "DRIHO.RAW")
        return ThemeKind::Mine;
    if (starts_with(u, "TEXT") || starts_with(u, "BUG") || starts_with(u, "NINEBUG")
        || starts_with(u, "BOSBASE") || u == "CNOMTNL.RAW")
        return ThemeKind::Bughunt;
    return ThemeKind::Generic;
}

SDL_Surface *make_rgba_surface_rgb(const std::vector<Vec3> &img, int size) {
    SDL_Surface *s = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
    if (!s) return nullptr;
    for (int y = 0; y < size; ++y) {
        unsigned char *dst = (unsigned char *)s->pixels + (size_t)y * s->pitch;
        const Vec3 *src = &img[(size_t)y * size];
        for (int x = 0; x < size; ++x) {
            dst[x * 4 + 0] = (unsigned char)(clampf(src[x].r, 0.0f, 1.0f) * 255.0f + 0.5f);
            dst[x * 4 + 1] = (unsigned char)(clampf(src[x].g, 0.0f, 1.0f) * 255.0f + 0.5f);
            dst[x * 4 + 2] = (unsigned char)(clampf(src[x].b, 0.0f, 1.0f) * 255.0f + 0.5f);
            dst[x * 4 + 3] = 255;
        }
    }
    return s;
}

SDL_Surface *make_rgba_surface_gray(const std::vector<float> &img, int size) {
    SDL_Surface *s = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
    if (!s) return nullptr;
    for (int y = 0; y < size; ++y) {
        unsigned char *dst = (unsigned char *)s->pixels + (size_t)y * s->pitch;
        const float *src = &img[(size_t)y * size];
        for (int x = 0; x < size; ++x) {
            unsigned char v = (unsigned char)(clampf(src[x], 0.0f, 1.0f) * 255.0f + 0.5f);
            dst[x * 4 + 0] = v;
            dst[x * 4 + 1] = v;
            dst[x * 4 + 2] = v;
            dst[x * 4 + 3] = 255;
        }
    }
    return s;
}

} // namespace

int tv_proc_synth_enabled(void) {
    const char *env = std::getenv("TV_PROC_TEX");
    if (env && std::strcmp(env, "0") == 0) return 0;
    return 1;
}

void tv_proc_synth_free(TvProcSynthResult *res) {
    if (!res) return;
    if (res->albedo) { SDL_DestroySurface(res->albedo); res->albedo = nullptr; }
    if (res->normal) { SDL_DestroySurface(res->normal); res->normal = nullptr; }
    if (res->roughness) { SDL_DestroySurface(res->roughness); res->roughness = nullptr; }
    if (res->height) { SDL_DestroySurface(res->height); res->height = nullptr; }
}

int tv_proc_synth_tile_64(const unsigned char *rgba64, const char *tile_name,
                          int out_size, TvProcSynthResult *out) {
    return tv_proc_synth_tile(rgba64, nullptr, tile_name, out_size, out);
}

int tv_proc_synth_tile(const unsigned char *rgba64, const unsigned char *rgba256,
                       const char *tile_name, int out_size, TvProcSynthResult *out) {
    if (!rgba64 || !out || (out_size != 256 && out_size != 512)) return 0;
    std::memset(out, 0, sizeof(*out));

    std::vector<Vec3> rgb64(4096);
    for (int i = 0; i < 4096; ++i) {
        rgb64[i] = {
            rgba64[i * 4 + 0] * (1.0f / 255.0f),
            rgba64[i * 4 + 1] * (1.0f / 255.0f),
            rgba64[i * 4 + 2] * (1.0f / 255.0f)
        };
    }

    std::vector<Vec3> rgb256;
    if (rgba256) {
        rgb256.resize(65536);
        for (int i = 0; i < 65536; ++i) {
            rgb256[i] = {
                rgba256[i * 4 + 0] * (1.0f / 255.0f),
                rgba256[i * 4 + 1] * (1.0f / 255.0f),
                rgba256[i * 4 + 2] * (1.0f / 255.0f)
            };
        }
    }

    /* 1. Conditional wrap detection */
    float lr = 0.0f, tb = 0.0f, dxi = 0.0f, dyi = 0.0f;
    for (int y = 0; y < 64; ++y) {
        Vec3 d = rgb64[y * 64] - rgb64[y * 64 + 63];
        lr += (std::fabs(d.r) + std::fabs(d.g) + std::fabs(d.b)) / 3.0f;
        for (int x = 0; x < 63; ++x) {
            Vec3 di = rgb64[y * 64 + x + 1] - rgb64[y * 64 + x];
            dxi += (std::fabs(di.r) + std::fabs(di.g) + std::fabs(di.b)) / 3.0f;
        }
    }
    for (int x = 0; x < 64; ++x) {
        Vec3 d = rgb64[x] - rgb64[63 * 64 + x];
        tb += (std::fabs(d.r) + std::fabs(d.g) + std::fabs(d.b)) / 3.0f;
        for (int y = 0; y < 63; ++y) {
            Vec3 di = rgb64[(y + 1) * 64 + x] - rgb64[y * 64 + x];
            dyi += (std::fabs(di.r) + std::fabs(di.g) + std::fabs(di.b)) / 3.0f;
        }
    }
    lr /= 64.0f; tb /= 64.0f;
    dxi = dxi / (64.0f * 63.0f) + 1e-5f;
    dyi = dyi / (64.0f * 63.0f) + 1e-5f;
    const bool wrap_x = lr < std::max(0.08f, dxi * 1.65f);
    const bool wrap_y = tb < std::max(0.08f, dyi * 1.65f);

    /* 2. Bake-time classifier (Theme + Natural/Structure branching) */
    std::string uname = uppercase_basename(tile_name);
    ThemeKind theme = detect_theme(uname, rgb64);

    bool is_pure_nat = starts_with(uname, "MARK") || starts_with(uname, "GOODSAND")
                    || starts_with(uname, "LAVA") || starts_with(uname, "LRCK")
                    || starts_with(uname, "LROCK") || starts_with(uname, "BIGDIRT")
                    || starts_with(uname, "GBUB") || starts_with(uname, "GBRCK")
                    || starts_with(uname, "MINETEX") || starts_with(uname, "CANYON")
                    || starts_with(uname, "TEXT")
                    || starts_with(uname, "ASTRO") || starts_with(uname, "ASTRAN");
    bool is_pure_struct = (theme == ThemeKind::Alien)
                       || starts_with(uname, "ICEDO") || starts_with(uname, "ICEG")
                       || starts_with(uname, "ICEJOE") || starts_with(uname, "ICELIT")
                       || starts_with(uname, "ABS") || starts_with(uname, "ATBASE")
                       || starts_with(uname, "ASFLOOR") || starts_with(uname, "BOSS")
                       || starts_with(uname, "CHIP") || starts_with(uname, "CHP")
                       || starts_with(uname, "DRIVE") || starts_with(uname, "WIRER")
                       || starts_with(uname, "CIRC") || starts_with(uname, "CIRDK")
                       || starts_with(uname, "CITYTE") || starts_with(uname, "COMP4")
                       || starts_with(uname, "SHIPTXT") || starts_with(uname, "BKCORNER")
                       || starts_with(uname, "LITE") || starts_with(uname, "LIGHT")
                       || uname == "BUMP.RAW" || uname == "CNOMTNL.RAW"
                       || uname == "FORT-FL.RAW" || uname == "DESERT5.RAW" || uname == "DESERT8.RAW"
                       || contains_str(uname, "PANEL") || contains_str(uname, "PLATE")
                       || contains_str(uname, "BLOK") || contains_str(uname, "DOOR")
                       || contains_str(uname, "WALL") || contains_str(uname, "TECH")
                       || contains_str(uname, "RUST") || contains_str(uname, "PIPE")
                       || contains_str(uname, "PAD");
    bool is_hybrid = !is_pure_struct && !is_pure_nat
                  && (starts_with(uname, "ICEBASE") || starts_with(uname, "COMPAN")
                      || starts_with(uname, "FORT-") || starts_with(uname, "SPINE")
                      || starts_with(uname, "SKELETN") || starts_with(uname, "BUGNI")
                      || starts_with(uname, "BUGWAT") || starts_with(uname, "NINEBUG")
                      || starts_with(uname, "DESERT") || contains_str(uname, "BASE")
                      || contains_str(uname, "HOLE") || uname == "SNORING.RAW");

    std::vector<float> luma64(4096), sat64(4096), gx64(4096), gy64(4096), line_coh(4096), line_dens;
    float mean_luma = 0.0f;
    for (int i = 0; i < 4096; ++i) {
        const Vec3 &c = rgb64[i];
        luma64[i] = luma3(c);
        mean_luma += luma64[i];
        float mx = std::max(c.r, std::max(c.g, c.b));
        float mn = std::min(c.r, std::min(c.g, c.b));
        sat64[i] = (mx - mn) / (mx + 1e-5f);
    }
    mean_luma /= 4096.0f;
    for (int y = 0; y < 64; ++y) {
        int ym = wrap_or_reflect(y - 1, 64, wrap_y), yp = wrap_or_reflect(y + 1, 64, wrap_y);
        for (int x = 0; x < 64; ++x) {
            int xm = wrap_or_reflect(x - 1, 64, wrap_x), xp = wrap_or_reflect(x + 1, 64, wrap_x);
            gx64[y * 64 + x] = std::fabs((luma64[y * 64 + xp] - luma64[y * 64 + xm]) * 0.5f);
            gy64[y * 64 + x] = std::fabs((luma64[yp * 64 + x] - luma64[ym * 64 + x]) * 0.5f);
        }
    }
    for (int y = 0; y < 64; ++y) {
        int ym = wrap_or_reflect(y - 1, 64, wrap_y), yp = wrap_or_reflect(y + 1, 64, wrap_y);
        for (int x = 0; x < 64; ++x) {
            int xm = wrap_or_reflect(x - 1, 64, wrap_x), xp = wrap_or_reflect(x + 1, 64, wrap_x);
            float vc = std::min(gx64[y * 64 + x], 0.5f * (gx64[ym * 64 + x] + gx64[yp * 64 + x]));
            float hc = std::min(gy64[y * 64 + x], 0.5f * (gy64[y * 64 + xm] + gy64[y * 64 + xp]));
            line_coh[y * 64 + x] = std::max(vc, hc);
        }
    }
    box_blur_2d(line_coh, 64, 64, 2, wrap_x, wrap_y, line_dens);

    std::vector<float> snow64(4096, 0.0f), moss64(4096, 0.0f), rock64(4096, 0.0f),
                       sand64(4096, 0.0f), lava64(4096, 0.0f), struct64(4096, 0.0f);
    std::vector<float> struct_raw(4096, 0.0f);

    for (int i = 0; i < 4096; ++i) {
        const Vec3 &c = rgb64[i];
        float l = luma64[i], s = sat64[i];
        float metal_col = smoothstep(0.18f, 0.05f, s) * smoothstep(0.16f, 0.34f, l) * smoothstep(0.88f, 0.68f, l);
        float hazard_y = smoothstep(0.45f, 0.70f, c.r) * smoothstep(0.40f, 0.65f, c.g) * smoothstep(0.35f, 0.15f, c.b);

        if (theme == ThemeKind::Arctic) {
            if (mean_luma > 0.72f && is_pure_nat) {
                snow64[i] = 1.0f;
            } else {
                snow64[i] = smoothstep(0.50f, 0.70f, l) * smoothstep(0.24f, 0.08f, s);
                moss64[i] = smoothstep(0.02f, 0.085f, c.g - std::max(c.r, c.b) * 0.88f) * smoothstep(0.65f, 0.30f, l);
                rock64[i] = clampf(1.0f - snow64[i] - moss64[i], 0.0f, 1.0f);
            }
            if (is_hybrid) {
                float nat_pix = clampf(moss64[i] * 1.4f + smoothstep(0.24f, 0.14f, l) * (1.0f - smoothstep(0.03f, 0.08f, line_dens[i])), 0.0f, 1.0f);
                struct_raw[i] = clampf(1.0f - nat_pix, 0.0f, 1.0f);
            }
        } else if (theme == ThemeKind::Desert) {
            float warm = smoothstep(0.03f, 0.11f, c.r - c.b) * smoothstep(0.01f, 0.06f, c.r - c.g)
                       * smoothstep(0.18f, 0.32f, l) * smoothstep(0.82f, 0.60f, l);
            float mc = clampf(smoothstep(0.14f, 0.05f, s) + hazard_y, 0.0f, 1.0f);
            sand64[i] = clampf(warm * (1.0f - mc * 0.7f), 0.0f, 1.0f);
            rock64[i] = clampf(1.0f - sand64[i], 0.0f, 1.0f);
            if (is_hybrid)
                struct_raw[i] = clampf(mc * 0.85f + smoothstep(0.03f, 0.09f, line_dens[i]) * 0.65f - warm * 0.75f, 0.0f, 1.0f);
        } else if (theme == ThemeKind::Lava) {
            /* Only truly glowing molten orange/red magma veins go to lava64;
               all dark reddish-brown volcanic basalt stays 100% rugged rock64. */
            float hot = smoothstep(0.48f, 0.72f, c.r)
                      * smoothstep(0.28f, 0.48f, c.r - c.b)
                      * smoothstep(0.58f, 0.90f, c.r + c.g);
            lava64[i] = hot;
            rock64[i] = clampf(1.0f - hot, 0.0f, 1.0f);
            if (is_hybrid)
                struct_raw[i] = clampf(metal_col * 0.9f + smoothstep(0.04f, 0.10f, line_dens[i]) * 0.5f - hot, 0.0f, 1.0f);
        } else if (theme == ThemeKind::Canyon) {
            /* Canyon cliffs & ground are coarse layered sandstone + grass patches (no soft desert dunes). */
            moss64[i] = smoothstep(0.02f, 0.09f, c.g - std::max(c.r, c.b) * 0.92f) * smoothstep(0.68f, 0.25f, l);
            rock64[i] = clampf(1.0f - moss64[i], 0.0f, 1.0f);
            if (is_hybrid) {
                float neutral_concrete = smoothstep(0.18f, 0.06f, s) * smoothstep(0.10f, 0.24f, l);
                struct_raw[i] = clampf(std::max(neutral_concrete, hazard_y) * 0.95f
                                     + smoothstep(0.035f, 0.095f, line_dens[i]) * 0.55f, 0.0f, 1.0f);
            }
        } else if (theme == ThemeKind::Mine) {
            /* Mine/Asteroid cratered rock: keep 100% rugged cratered rock (never green moss!). */
            rock64[i] = 1.0f;
            if (is_hybrid)
                struct_raw[i] = clampf(metal_col * 0.90f + hazard_y * 0.9f
                                     + smoothstep(0.04f, 0.10f, line_dens[i]) * 0.60f, 0.0f, 1.0f);
        } else if (theme == ThemeKind::Bughunt) {
            /* Bughunt: tropical island with sandy beaches, grassy patches, and teal water pools. */
            float teal_w = smoothstep(0.03f, 0.11f, std::min(c.g, c.b) - c.r)
                         * smoothstep(0.0f, 0.06f, c.b - c.g * 0.65f);
            snow64[i] = teal_w; /* smooth flat water surface */
            moss64[i] = smoothstep(0.025f, 0.09f, c.g - std::max(c.r, c.b) * 0.90f)
                      * smoothstep(0.68f, 0.25f, l) * (1.0f - teal_w);
            sand64[i] = clampf(1.0f - snow64[i] - moss64[i], 0.0f, 1.0f);
            if (is_hybrid)
                struct_raw[i] = clampf(metal_col * 0.90f + hazard_y * 0.9f
                                     + smoothstep(0.04f, 0.10f, line_dens[i]) * 0.60f, 0.0f, 1.0f);
        } else {
            moss64[i] = smoothstep(0.03f, 0.10f, c.g - std::max(c.r, c.b) * 0.90f) * smoothstep(0.65f, 0.25f, l);
            rock64[i] = clampf(1.0f - moss64[i], 0.0f, 1.0f);
            struct_raw[i] = clampf(metal_col * 0.65f + hazard_y * 0.8f + smoothstep(0.045f, 0.11f, line_dens[i]) * 0.55f, 0.0f, 1.0f);
        }

        float nsum = snow64[i] + moss64[i] + rock64[i] + sand64[i] + lava64[i] + 1e-6f;
        snow64[i] /= nsum; moss64[i] /= nsum; rock64[i] /= nsum; sand64[i] /= nsum; lava64[i] /= nsum;
    }

    if (is_pure_nat) {
        std::fill(struct64.begin(), struct64.end(), 0.0f);
    } else if (is_pure_struct) {
        std::fill(struct64.begin(), struct64.end(), 1.0f);
    } else {
        for (int i = 0; i < 4096; ++i)
            struct64[i] = smoothstep(0.30f, 0.70f, struct_raw[i]);
    }

    float max_struct = 0.0f, min_struct = 1.0f;
    for (float v : struct64) {
        if (v > max_struct) max_struct = v;
        if (v < min_struct) min_struct = v;
    }

    const size_t N = (size_t)out_size * out_size;
    uint32_t s_nat = 3030u + (uint32_t)theme * 173u;
    uint32_t s_str = 3030u;
    for (char c : uname) s_str = s_str * 31u + (uint32_t)(unsigned char)c;

    /* Domain warp noise for crisp organic boundaries */
    std::vector<float> warp_x_n, warp_y_n;
    periodic_fbm(out_size, 8, 8, 4, s_nat + 101u, 0.55f, false, warp_x_n);
    periodic_fbm(out_size, 8, 8, 4, s_nat + 102u, 0.55f, false, warp_y_n);

    auto warp_mask = [&](const std::vector<float> &m, float amp_px, std::vector<float> &dst) {
        dst.resize(N);
        float scale = amp_px * ((float)out_size / 512.0f);
        for (int y = 0; y < out_size; ++y) {
            for (int x = 0; x < out_size; ++x) {
                size_t idx = (size_t)y * out_size + x;
                int sy = (int)std::floor((float)y + (warp_y_n[idx] - 0.5f) * scale);
                int sx = (int)std::floor((float)x + (warp_x_n[idx] - 0.5f) * scale);
                sy = wrap_y ? (((sy % out_size) + out_size) % out_size) : (sy < 0 ? 0 : (sy >= out_size ? out_size - 1 : sy));
                sx = wrap_x ? (((sx % out_size) + out_size) % out_size) : (sx < 0 ? 0 : (sx >= out_size ? out_size - 1 : sx));
                dst[idx] = m[(size_t)sy * out_size + sx];
            }
        }
    };

    /* Upsample structure blend weight WITHOUT organic domain-warping so straight
       roads, pipes, and base walls stay crisp and straight on hybrid tiles.
       When native 256x256 source is available on a hybrid tile, compute the
       structure mask at 256x256 for 4x sharper building-to-ground borders! */
    std::vector<float> struct_w(N, 0.0f);
    if (max_struct > 0.001f && min_struct < 0.999f) {
        if (!rgb256.empty() && is_hybrid) {
            std::vector<float> s256(65536, 0.0f);
            for (int i = 0; i < 65536; ++i) {
                const Vec3 &c = rgb256[i];
                float l = luma3(c);
                float mx = std::max(c.r, std::max(c.g, c.b));
                float mn = std::min(c.r, std::min(c.g, c.b));
                float s = (mx - mn) / (mx + 1e-5f);
                float haz = smoothstep(0.45f, 0.70f, c.r) * smoothstep(0.40f, 0.65f, c.g) * smoothstep(0.35f, 0.15f, c.b);
                if (theme == ThemeKind::Arctic) {
                    float moss = smoothstep(0.02f, 0.085f, c.g - std::max(c.r, c.b) * 0.88f) * smoothstep(0.65f, 0.30f, l);
                    float dark_soil = smoothstep(0.22f, 0.12f, l);
                    s256[i] = smoothstep(0.30f, 0.70f, clampf(1.0f - moss * 1.4f - dark_soil * 0.7f, 0.0f, 1.0f));
                } else if (theme == ThemeKind::Desert) {
                    float warm = smoothstep(0.03f, 0.11f, c.r - c.b) * smoothstep(0.01f, 0.06f, c.r - c.g)
                               * smoothstep(0.18f, 0.32f, l) * smoothstep(0.82f, 0.60f, l);
                    float bone = smoothstep(0.58f, 0.76f, l) * smoothstep(0.22f, 0.08f, s);
                    float mc = clampf(smoothstep(0.14f, 0.05f, s) + haz + bone, 0.0f, 1.0f);
                    s256[i] = smoothstep(0.28f, 0.72f, clampf(mc * 0.95f - warm * 0.80f + 0.25f, 0.0f, 1.0f));
                } else if (theme == ThemeKind::Canyon) {
                    float nc = smoothstep(0.18f, 0.06f, s) * smoothstep(0.10f, 0.24f, l);
                    s256[i] = smoothstep(0.28f, 0.72f, std::max(nc, haz));
                } else if (theme == ThemeKind::Bughunt) {
                    float teal_w = smoothstep(0.03f, 0.11f, std::min(c.g, c.b) - c.r)
                                 * smoothstep(0.0f, 0.06f, c.b - c.g * 0.65f);
                    float warm = smoothstep(0.03f, 0.11f, c.r - c.b) * smoothstep(0.01f, 0.06f, c.r - c.g)
                               * smoothstep(0.20f, 0.34f, l) * smoothstep(0.82f, 0.60f, l);
                    float green = smoothstep(0.025f, 0.09f, c.g - std::max(c.r, c.b) * 0.90f)
                                * smoothstep(0.68f, 0.25f, l);
                    /* Neutral grey/black steel & trenches stay crisp Branch B; sand, grass & teal water stay Branch A. */
                    float nc = smoothstep(0.18f, 0.05f, s);
                    s256[i] = smoothstep(0.28f, 0.72f,
                                         clampf(std::max(nc, haz) * 1.1f - warm * 0.75f - green * 1.1f - teal_w * 1.2f,
                                                0.0f, 1.0f));
                } else {
                    float mc = smoothstep(0.18f, 0.05f, s) * smoothstep(0.16f, 0.34f, l) * smoothstep(0.88f, 0.68f, l);
                    s256[i] = smoothstep(0.30f, 0.70f, std::max(mc, haz));
                }
            }
            if (out_size == 256) {
                struct_w.swap(s256);
            } else {
                std::vector<float> sw_up;
                upsample_bicubic_1ch(s256, 256, 256, out_size, out_size, wrap_x, wrap_y, sw_up);
                for (size_t i = 0; i < N; ++i)
                    struct_w[i] = smoothstep(0.35f, 0.65f, clampf(sw_up[i], 0.0f, 1.0f));
            }
        } else {
            std::vector<float> sw_up;
            upsample_bicubic_1ch(struct64, 64, 64, out_size, out_size, wrap_x, wrap_y, sw_up);
            for (size_t i = 0; i < N; ++i)
                struct_w[i] = smoothstep(0.35f, 0.65f, clampf(sw_up[i], 0.0f, 1.0f));
        }
    } else if (min_struct >= 0.999f) {
        std::fill(struct_w.begin(), struct_w.end(), 1.0f);
    }

    /* =====================================================================
       BRANCH A: NATURAL TERRAIN (skip entirely if pure structure tile!)
       ===================================================================== */
    std::vector<Vec3> alb_nat(N, {0, 0, 0});
    std::vector<float> h_nat(N, 0.5f), r_nat(N, 0.85f);

    if (min_struct < 0.999f) {
        auto prep_mask = [&](const std::vector<float> &m64, float amp, float lo, float hi,
                             std::vector<float> &out_m, bool &active) {
            float mx = 0.0f;
            for (float v : m64) if (v > mx) mx = v;
            active = mx > 0.01f;
            if (!active) { out_m.assign(N, 0.0f); return; }
            std::vector<float> up, w;
            upsample_bicubic_1ch(m64, 64, 64, out_size, out_size, wrap_x, wrap_y, up);
            warp_mask(up, amp, w);
            out_m.resize(N);
            for (size_t i = 0; i < N; ++i) out_m[i] = smoothstep(lo, hi, w[i]);
        };

        std::vector<float> m_snow, m_moss, m_rock, m_sand, m_lava;
        bool has_snow, has_moss, has_rock, has_sand, has_lava;
        prep_mask(snow64, (theme == ThemeKind::Bughunt) ? 4.0f : 14.0f, 0.32f, 0.68f, m_snow, has_snow);
        prep_mask(moss64, 12.0f, 0.28f, 0.72f, m_moss, has_moss);
        prep_mask(rock64, 12.0f, 0.28f, 0.72f, m_rock, has_rock);
        prep_mask(sand64, 10.0f, 0.30f, 0.70f, m_sand, has_sand);
        prep_mask(lava64, 10.0f, 0.30f, 0.70f, m_lava, has_lava);

        for (size_t i = 0; i < N; ++i) {
            float s = m_snow[i] + m_moss[i] + m_rock[i] + m_sand[i] + m_lava[i] + 1e-6f;
            m_snow[i] /= s; m_moss[i] /= s; m_rock[i] /= s; m_sand[i] /= s; m_lava[i] /= s;
        }

        std::fill(h_nat.begin(), h_nat.end(), 0.0f);
        std::fill(r_nat.begin(), r_nat.end(), 0.0f);

        if (has_snow) {
            std::vector<Vec3> mac;
            per_class_macro_color(rgb64, snow64, out_size, wrap_x, wrap_y,
                                  (theme == ThemeKind::Bughunt) ? 2 : 4, mac);
            if (theme == ThemeKind::Bughunt) {
                /* Smooth flat water pool base (live ripples come from terrain_array.frag). */
                for (size_t i = 0; i < N; ++i) {
                    float w = m_snow[i];
                    if (w < 1e-4f) continue;
                    alb_nat[i] = alb_nat[i] + mac[i] * w;
                    h_nat[i] += 0.38f * w;
                    r_nat[i] += 0.22f * w;
                }
            } else {
                std::vector<float> sn_m, sn_f, sn_sp;
                periodic_fbm(out_size, 4, 4, 4, s_nat + 1u, 0.52f, false, sn_m);
                periodic_fbm(out_size, 24, 24, 3, s_nat + 2u, 0.52f, false, sn_f);
                periodic_value_noise(out_size, 192, 192, s_nat + 3u, sn_sp);
                for (size_t i = 0; i < N; ++i) {
                    float w = m_snow[i];
                    if (w < 1e-4f) continue;
                    float gl = smoothstep(0.87f, 0.99f, sn_sp[i]);
                    float hv = clampf(0.55f + (sn_m[i] - 0.5f) * 0.44f + (sn_f[i] - 0.5f) * 0.16f + gl * 0.04f, 0.0f, 1.0f);
                    float rv = clampf(0.86f - gl * 0.48f + (0.5f - sn_m[i]) * 0.08f, 0.32f, 0.96f);
                    Vec3 sh = {0.85f + 0.20f * sn_m[i], 0.89f + 0.16f * sn_m[i], 0.96f + 0.10f * sn_m[i]};
                    float fm = 0.93f + sn_f[i] * 0.14f;
                    Vec3 a = clamp3(mac[i] * sh * fm + Vec3{gl * 0.09f, gl * 0.09f, gl * 0.09f}, 0.0f, 1.0f);
                    alb_nat[i] = alb_nat[i] + a * w;
                    h_nat[i] += hv * w;
                    r_nat[i] += rv * w;
                }
            }
        }

        if (has_moss) {
            std::vector<Vec3> mac;
            per_class_macro_color(rgb64, moss64, out_size, wrap_x, wrap_y, 3, mac);
            std::vector<float> mc, mt, mf1, mf2, mf3;
            periodic_fbm(out_size, 12, 12, 4, s_nat + 11u, 0.58f, false, mc);
            periodic_fbm(out_size, 40, 40, 3, s_nat + 12u, 0.62f, false, mt);
            periodic_value_noise(out_size, 128, 128, s_nat + 13u, mf1);
            periodic_value_noise(out_size, 256, 256, s_nat + 14u, mf2);
            bool is_grass = (theme == ThemeKind::Canyon || theme == ThemeKind::Bughunt);
            if (is_grass) {
                /* Isotropic high-freq grass blade stipple (NO H/V waffle grid!) */
                periodic_fbm(out_size, 64, 64, 3, s_nat + 17u, 0.65f, true, mf3);
            }
            for (size_t i = 0; i < N; ++i) {
                float w = m_moss[i];
                if (w < 1e-4f) continue;
                float hv, rv;
                Vec3 a;
                if (is_grass) {
                    /* Natural isotropic grass tufts + ultra-fine blade speckle;
                       keep height amplitude modest so POM never extrudes waffle blocks! */
                    float tuft = clampf(mc[i] * 0.45f + mt[i] * 0.55f, 0.0f, 1.0f);
                    float fine_blades = mf3[i] * 0.45f + mf2[i] * 0.35f + mf1[i] * 0.20f;
                    float tips = smoothstep(0.45f, 0.85f, fine_blades);
                    hv = clampf(
                        0.48f + (tuft - 0.5f) * 0.16f + (fine_blades - 0.5f) * 0.14f,
                        0.34f, 0.66f);
                    rv = clampf(0.86f - tips * 0.10f + (1.0f - tuft) * 0.08f, 0.72f, 0.96f);
                    float val = 0.62f + tuft * 0.34f + (fine_blades - 0.5f) * 0.42f;
                    Vec3 dry_tip = {1.12f, 1.08f, 0.78f};
                    Vec3 fresh_g = {0.92f, 1.08f, 0.84f};
                    Vec3 blade_tint = fresh_g * (1.0f - tips * 0.30f) + dry_tip * (tips * 0.30f);
                    a = clamp3(mac[i] * blade_tint * val, 0.0f, 1.0f);
                } else {
                    float fib = mf1[i] * 0.55f + mf2[i] * 0.45f;
                    hv = clampf(0.44f + (mc[i] - 0.5f) * 0.46f + (mt[i] - 0.5f) * 0.30f + (fib - 0.5f) * 0.24f, 0.0f, 1.0f);
                    rv = clampf(0.92f + (0.5f - fib) * 0.08f, 0.84f, 0.99f);
                    float tw = clampf(mc[i] * 0.45f + mt[i] * 0.35f + fib * 0.35f - 0.10f, 0.0f, 1.0f);
                    /* Stay faithful to original earthy Arctic moss palette (no bright yellow shift) */
                    Vec3 tint = {0.66f + 0.44f * tw, 0.70f + 0.46f * tw, 0.64f + 0.40f * tw};
                    a = clamp3(mac[i] * tint, 0.0f, 1.0f);
                }
                alb_nat[i] = alb_nat[i] + a * w;
                h_nat[i] += hv * w;
                r_nat[i] += rv * w;
            }
        }

        if (has_rock) {
            std::vector<Vec3> mac;
            std::vector<float> crater_luma;
            if (theme == ThemeKind::Mine) {
                /* Preserve crisp crater bowl/rim macro shape from source (256 if available, else 64)
                   so POM and normals carve real deep concave craters with raised rocky rims! */
                if (!rgb256.empty()) {
                    std::vector<Vec3> c_up;
                    upsample_bicubic_rgb(rgb256, 256, 256, out_size, out_size, wrap_x, wrap_y, c_up);
                    mac.swap(c_up);
                } else {
                    upsample_bicubic_rgb(rgb64, 64, 64, out_size, out_size, wrap_x, wrap_y, mac);
                }
                crater_luma.resize(N);
                float lmin = 1.0f, lmax = 0.0f;
                for (size_t i = 0; i < N; ++i) {
                    float l = luma3(mac[i]);
                    crater_luma[i] = l;
                    if (l < lmin) lmin = l;
                    if (l > lmax) lmax = l;
                }
                float span = std::max(lmax - lmin, 0.12f);
                for (size_t i = 0; i < N; ++i)
                    crater_luma[i] = clampf((crater_luma[i] - lmin) / span, 0.0f, 1.0f);
            } else {
                per_class_macro_color(rgb64, rock64, out_size, wrap_x, wrap_y, 4, mac);
            }
            std::vector<float> rr, rc, rcrack, rcoarse, rg;
            periodic_fbm(out_size, 8, 8, 5, s_nat + 21u, 0.58f, true, rr);
            periodic_fbm(out_size, 24, 24, 4, s_nat + 22u, 0.60f, true, rc);
            periodic_fbm(out_size, 10, 10, 4, s_nat + 24u, 0.55f, true, rcrack);
            periodic_value_noise(out_size, 96, 96, s_nat + 25u, rcoarse);
            periodic_value_noise(out_size, 224, 224, s_nat + 23u, rg);
            for (size_t i = 0; i < N; ++i) {
                float w = m_rock[i];
                if (w < 1e-4f) continue;
                /* Deep angular rock fissures + crisp faceted crags + coarse stone grit */
                float fissure = smoothstep(0.24f, 0.04f, rcrack[i]);
                float grit = rcoarse[i] * 0.55f + rg[i] * 0.45f;
                float hv, rv, val;
                if (theme == ThemeKind::Mine) {
                    /* Deep concave crater pits (dark = low) + raised rocky rims (bright = high) */
                    float cl = crater_luma[i];
                    float pit = smoothstep(0.06f, 0.72f, cl);
                    float rim = smoothstep(0.55f, 0.92f, cl);
                    hv = clampf(
                        0.08f + pit * 0.72f + rim * 0.14f
                        + (rc[i] - 0.5f) * 0.14f + (grit - 0.5f) * 0.12f - fissure * 0.10f,
                        0.02f, 0.98f);
                    rv = clampf(0.88f + (1.0f - pit) * 0.08f + (grit - 0.5f) * 0.08f, 0.76f, 0.98f);
                    val = 0.72f + pit * 0.36f + rim * 0.14f + (rc[i] - 0.5f) * 0.22f
                        + (grit - 0.5f) * 0.20f - fissure * 0.16f;
                } else if (theme == ThemeKind::Canyon) {
                    /* Coarse, gritty, horizontally-stratified sandstone (never woolly/soft!) */
                    int py = (int)(i / (size_t)out_size);
                    float yf = (float)py / (float)out_size;
                    float strata = 0.5f + 0.5f * std::sin(2.0f * kPi * (yf * 12.0f + (rr[i] - 0.5f) * 1.15f));
                    float sharp_grit = rcoarse[i] * 0.45f + rg[i] * 0.55f;
                    hv = clampf(
                        0.46f + (strata - 0.5f) * 0.30f + (rc[i] - 0.5f) * 0.34f
                        + (sharp_grit - 0.5f) * 0.36f - fissure * 0.26f,
                        0.0f, 1.0f);
                    rv = clampf(0.90f + (0.5f - sharp_grit) * 0.08f + fissure * 0.06f, 0.78f, 0.98f);
                    val = 0.62f + strata * 0.28f + (rc[i] - 0.5f) * 0.26f
                        + (sharp_grit - 0.5f) * 0.34f - fissure * 0.24f;
                } else {
                    hv = clampf(
                        0.46f + (rr[i] - 0.5f) * 0.68f + (rc[i] - 0.5f) * 0.36f
                        + (grit - 0.5f) * 0.24f - fissure * 0.34f,
                        0.0f, 1.0f);
                    rv = clampf(0.88f + (0.5f - rr[i]) * 0.14f + fissure * 0.10f, 0.72f, 0.98f);
                    val = 0.52f + rr[i] * 0.68f + (rc[i] - 0.5f) * 0.34f
                        + (grit - 0.5f) * 0.24f - fissure * 0.32f;
                    if (theme == ThemeKind::Lava) {
                        /* Extra-jagged volcanic basalt contrast and deep charred cracks */
                        hv = clampf(hv + (rr[i] - 0.5f) * 0.18f - fissure * 0.14f, 0.0f, 1.0f);
                        val = 0.44f + rr[i] * 0.80f + (rc[i] - 0.5f) * 0.42f
                            + (grit - 0.5f) * 0.30f - fissure * 0.40f;
                    }
                }
                /* Slight cool stony highlight on sharp ridges so rock reads rough & mineral */
                float ridge_hi = smoothstep(0.55f, 0.90f, rr[i] * 0.7f + rc[i] * 0.3f);
                Vec3 a = clamp3(mac[i] * val + Vec3{0.03f, 0.035f, 0.042f} * ridge_hi, 0.0f, 1.0f);
                alb_nat[i] = alb_nat[i] + a * w;
                h_nat[i] += hv * w;
                r_nat[i] += rv * w;
            }
        }

        if (has_sand) {
            std::vector<Vec3> mac;
            per_class_macro_color(rgb64, sand64, out_size, wrap_x, wrap_y,
                                  (theme == ThemeKind::Bughunt) ? 2 : 5, mac);
            std::vector<float> sw, sd, sg, ssp;
            periodic_fbm(out_size, 4, 4, 3, s_nat + 31u, 0.52f, false, sw);
            periodic_fbm(out_size, 4, 4, 4, s_nat + 32u, 0.50f, false, sd);
            periodic_value_noise(out_size, 160, 160, s_nat + 33u, sg);
            periodic_value_noise(out_size, 256, 256, s_nat + 34u, ssp);
            float inv_s = 1.0f / (float)out_size;
            bool is_beach = (theme == ThemeKind::Bughunt);
            for (int y = 0; y < out_size; ++y) {
                float yf = (float)y * inv_s;
                for (int x = 0; x < out_size; ++x) {
                    size_t i = (size_t)y * out_size + x;
                    float w = m_sand[i];
                    if (w < 1e-4f) continue;
                    float xf = (float)x * inv_s;
                    float phase = 2.0f * kPi * (yf * 18.0f + xf * 6.0f + (sw[i] - 0.5f) * 1.6f);
                    float rip = std::pow(0.5f + 0.5f * std::sin(phase), 1.35f);
                    float sp = smoothstep(0.85f, 0.98f, ssp[i]);
                    float hv, rv, val;
                    if (is_beach) {
                        /* Fine granular tropical beach sand (gentler ripples, crisp sand grain) */
                        hv = clampf(0.48f + (sd[i] - 0.5f) * 0.20f + (rip - 0.5f) * 0.14f + (sg[i] - 0.5f) * 0.18f, 0.0f, 1.0f);
                        rv = clampf(0.86f + (0.5f - sg[i]) * 0.08f - sp * 0.24f, 0.60f, 0.96f);
                        val = 0.88f + sd[i] * 0.14f + (rip - 0.5f) * 0.08f + (sg[i] - 0.5f) * 0.16f + sp * 0.06f;
                    } else {
                        hv = clampf(0.48f + (sd[i] - 0.5f) * 0.34f + (rip - 0.5f) * 0.32f + (sg[i] - 0.5f) * 0.12f, 0.0f, 1.0f);
                        rv = clampf(0.87f + (0.5f - rip) * 0.09f - sp * 0.22f, 0.62f, 0.96f);
                        val = 0.80f + sd[i] * 0.24f + (rip - 0.5f) * 0.16f + (sg[i] - 0.5f) * 0.10f + sp * 0.05f;
                    }
                    Vec3 a = clamp3(mac[i] * val, 0.0f, 1.0f);
                    alb_nat[i] = alb_nat[i] + a * w;
                    h_nat[i] += hv * w;
                    r_nat[i] += rv * w;
                }
            }
        }

        if (has_lava) {
            std::vector<Vec3> mac;
            per_class_macro_color(rgb64, lava64, out_size, wrap_x, wrap_y, 3, mac);
            std::vector<float> lf, lc;
            periodic_fbm(out_size, 8, 8, 4, s_nat + 51u, 0.55f, true, lf);
            periodic_fbm(out_size, 18, 18, 3, s_nat + 52u, 0.52f, false, lc);
            for (size_t i = 0; i < N; ++i) {
                float w = m_lava[i];
                if (w < 1e-4f) continue;
                float vein = smoothstep(0.35f, 0.82f, lf[i]);
                float hv = clampf(0.36f + (1.0f - vein) * 0.38f + (lc[i] - 0.5f) * 0.16f, 0.0f, 1.0f);
                float rv = clampf(0.76f - vein * 0.42f, 0.28f, 0.90f);
                Vec3 glow = {1.0f + vein * 0.32f, 0.85f + vein * 0.35f, 0.72f + vein * 0.20f};
                Vec3 a = clamp3(mac[i] * glow, 0.0f, 1.0f);
                alb_nat[i] = alb_nat[i] + a * w;
                h_nat[i] += hv * w;
                r_nat[i] += rv * w;
            }
        }
    }

    /* =====================================================================
       BRANCH B: STRUCTURES (skip entirely if pure natural tile!)
       ===================================================================== */
    std::vector<Vec3> alb_struct(N, {0, 0, 0});
    std::vector<float> h_struct(N, 0.5f), r_struct(N, 0.45f);

    if (max_struct > 0.001f) {
        std::vector<Vec3> struct_base, sb_fine, sb_med, struct_crisp(N);
        if (!rgb256.empty())
            anisotropic_upscale_256(rgb256, out_size, wrap_x, wrap_y, struct_base);
        else
            anisotropic_upscale_64(rgb64, out_size, wrap_x, wrap_y, struct_base);

        /* Clamped multi-scale micro-contrast (restores crispness to grates/rivets without halos) */
        box_blur_rgb(struct_base, out_size, out_size, 2, wrap_x, wrap_y, sb_fine);
        box_blur_rgb(struct_base, out_size, out_size, 6, wrap_x, wrap_y, sb_med);
        for (size_t i = 0; i < N; ++i) {
            auto cr = [&](float b, float bf, float bm) {
                float df = clampf(b - bf, -0.14f, 0.14f);
                float dm = clampf(b - bm, -0.10f, 0.10f);
                return clampf(b + df * 0.85f + dm * 0.35f, 0.0f, 1.0f);
            };
            struct_crisp[i] = {
                cr(struct_base[i].r, sb_fine[i].r, sb_med[i].r),
                cr(struct_base[i].g, sb_fine[i].g, sb_med[i].g),
                cr(struct_base[i].b, sb_fine[i].b, sb_med[i].b)
            };
        }

        /* Thin 1.5px structural seams + tight 1px metallic bevels */
        std::vector<float> luma_s(N), gmag(N), l_blur, g_blur, seam_core(N), seam_dil, bevel_rim(N);
        for (size_t i = 0; i < N; ++i) luma_s[i] = luma3(struct_crisp[i]);
        for (int y = 0; y < out_size; ++y) {
            int ym = wrap_or_reflect(y - 1, out_size, wrap_y), yp = wrap_or_reflect(y + 1, out_size, wrap_y);
            for (int x = 0; x < out_size; ++x) {
                int xm = wrap_or_reflect(x - 1, out_size, wrap_x), xp = wrap_or_reflect(x + 1, out_size, wrap_x);
                float gx = (3.0f * luma_s[(size_t)ym * out_size + xp] + 10.0f * luma_s[(size_t)y * out_size + xp] + 3.0f * luma_s[(size_t)yp * out_size + xp]
                          - 3.0f * luma_s[(size_t)ym * out_size + xm] - 10.0f * luma_s[(size_t)y * out_size + xm] - 3.0f * luma_s[(size_t)yp * out_size + xm]) / 32.0f;
                float gy = (3.0f * luma_s[(size_t)yp * out_size + xm] + 10.0f * luma_s[(size_t)yp * out_size + x] + 3.0f * luma_s[(size_t)yp * out_size + xp]
                          - 3.0f * luma_s[(size_t)ym * out_size + xm] - 10.0f * luma_s[(size_t)ym * out_size + x] - 3.0f * luma_s[(size_t)ym * out_size + xp]) / 32.0f;
                gmag[(size_t)y * out_size + x] = std::sqrt(gx * gx + gy * gy);
            }
        }
        box_blur_2d(luma_s, out_size, out_size, 2, wrap_x, wrap_y, l_blur);
        box_blur_2d(gmag, out_size, out_size, 2, wrap_x, wrap_y, g_blur);
        for (size_t i = 0; i < N; ++i) {
            /* Painted hazard markings (high saturation yellow/red/etc.) sit flush on steel:
               suppress seam carving along paint edges so paint never extrudes in POM! */
            const Vec3 &sc = struct_crisp[i];
            float mx = std::max(sc.r, std::max(sc.g, sc.b));
            float mn = std::min(sc.r, std::min(sc.g, sc.b));
            float sat_s = (mx - mn) / (mx + 1e-5f);
            float paint_suppress = smoothstep(0.45f, 0.22f, sat_s);
            float groove = clampf((l_blur[i] - luma_s[i]) * 4.2f, 0.0f, 1.0f);
            float ridge = clampf((gmag[i] - g_blur[i] * 0.55f) * 6.5f, 0.0f, 1.0f);
            seam_core[i] = smoothstep(0.18f, 0.54f, std::max(ridge, groove * 0.70f))
                         * struct_w[i] * paint_suppress;
        }
        box_blur_2d(seam_core, out_size, out_size, 1, wrap_x, wrap_y, seam_dil);
        for (size_t i = 0; i < N; ++i)
            bevel_rim[i] = clampf((seam_dil[i] - seam_core[i] * 0.70f) * 2.4f, 0.0f, 1.0f) * struct_w[i];

        /* Machined brushed steel + pitting + micro-scratches + seam grime */
        std::vector<float> bh, bv, p1, p2, sc1, sc2, scm, wear, grime;
        periodic_value_noise(out_size, 12, 256, s_str + 41u, bh);
        periodic_value_noise(out_size, 256, 12, s_str + 42u, bv);
        periodic_value_noise(out_size, 256, 256, s_str + 44u, p1);
        periodic_value_noise(out_size, 128, 128, s_str + 45u, p2);
        periodic_value_noise(out_size, 8, 96, s_str + 46u, sc1);
        periodic_value_noise(out_size, 96, 8, s_str + 47u, sc2);
        periodic_fbm(out_size, 8, 8, 3, s_str + 48u, 0.50f, false, scm);
        periodic_fbm(out_size, 14, 14, 4, s_str + 43u, 0.58f, false, wear);
        box_blur_2d(seam_core, out_size, out_size, 2, wrap_x, wrap_y, grime);

        for (size_t i = 0; i < N; ++i) {
            float br = bh[i] * 0.62f + bv[i] * 0.38f;
            float pit = p1[i] * 0.60f + p2[i] * 0.40f;
            float s1 = 1.0f - std::fabs(sc1[i] * 2.0f - 1.0f);
            float s2 = 1.0f - std::fabs(sc2[i] * 2.0f - 1.0f);
            float scratch = std::max(smoothstep(0.92f, 0.995f, s1), smoothstep(0.92f, 0.995f, s2))
                          * smoothstep(0.45f, 0.72f, scm[i]);
            /* Flat machined steel deck: height comes from engraved seams & micro-grain,
               NEVER from paint luminance (prevents POM from extruding painted lines!). */
            h_struct[i] = clampf(
                0.52f - seam_core[i] * 0.18f + bevel_rim[i] * 0.04f
                + (br - 0.5f) * 0.035f + (pit - 0.5f) * 0.030f + (wear[i] - 0.5f) * 0.025f - scratch * 0.05f,
                0.20f, 0.72f);
            r_struct[i] = clampf(
                0.56f + (wear[i] - 0.5f) * 0.22f + (pit - 0.5f) * 0.08f + (br - 0.5f) * 0.08f
                + seam_core[i] * 0.26f + grime[i] * 0.14f - bevel_rim[i] * 0.14f - scratch * 0.14f,
                0.34f, 0.94f);
            float mod = 1.0f - seam_core[i] * 0.24f - grime[i] * 0.08f + bevel_rim[i] * 0.13f + scratch * 0.10f
                      + (br - 0.5f) * 0.11f + (pit - 0.5f) * 0.08f + (wear[i] - 0.5f) * 0.10f;
            if (theme == ThemeKind::Alien) {
                /* Sleek, darker gunmetal-steel hull plating (Death Star trench feel) */
                r_struct[i] = clampf(r_struct[i] - 0.12f, 0.28f, 0.86f);
                Vec3 gunmetal = {0.81f, 0.84f, 0.89f};
                alb_struct[i] = clamp3(struct_crisp[i] * gunmetal * mod, 0.0f, 1.0f);
            } else {
                alb_struct[i] = clamp3(struct_crisp[i] * mod, 0.0f, 1.0f);
            }
        }
    }

    /* =====================================================================
       COMBINE BRANCH A & B + DERIVE NORMAL DIRECTLY FROM SYNTHESIZED HEIGHT
       ===================================================================== */
    std::vector<Vec3> albedo(N), normal(N);
    std::vector<float> height(N), roughness(N);
    for (size_t i = 0; i < N; ++i) {
        float w = struct_w[i];
        albedo[i] = clamp3(alb_nat[i] * (1.0f - w) + alb_struct[i] * w, 0.0f, 1.0f);
        height[i] = clampf(h_nat[i] * (1.0f - w) + h_struct[i] * w, 0.0f, 1.0f);
        roughness[i] = clampf(r_nat[i] * (1.0f - w) + r_struct[i] * w, 0.15f, 0.98f);
    }

    /* Track rock weight at output resolution for crisp, rugged rock normals */
    std::vector<float> rock_w_out(N, 0.0f);
    if (min_struct < 0.999f) {
        upsample_bicubic_1ch(rock64, 64, 64, out_size, out_size, wrap_x, wrap_y, rock_w_out);
    }

    for (int y = 0; y < out_size; ++y) {
        int ym = wrap_or_reflect(y - 1, out_size, wrap_y), yp = wrap_or_reflect(y + 1, out_size, wrap_y);
        for (int x = 0; x < out_size; ++x) {
            int xm = wrap_or_reflect(x - 1, out_size, wrap_x), xp = wrap_or_reflect(x + 1, out_size, wrap_x);
            float dhx = (3.0f * height[(size_t)ym * out_size + xp] + 10.0f * height[(size_t)y * out_size + xp] + 3.0f * height[(size_t)yp * out_size + xp]
                       - 3.0f * height[(size_t)ym * out_size + xm] - 10.0f * height[(size_t)y * out_size + xm] - 3.0f * height[(size_t)yp * out_size + xm]) / 32.0f;
            float dhy = (3.0f * height[(size_t)yp * out_size + xm] + 10.0f * height[(size_t)yp * out_size + x] + 3.0f * height[(size_t)yp * out_size + xp]
                       - 3.0f * height[(size_t)ym * out_size + xm] - 10.0f * height[(size_t)ym * out_size + x] - 3.0f * height[(size_t)ym * out_size + xp]) / 32.0f;
            size_t idx = (size_t)y * out_size + x;
            float rw = clampf(rock_w_out[idx], 0.0f, 1.0f);
            float nat_str = 3.6f + rw * 2.2f;
            float str = (nat_str * (1.0f - struct_w[idx]) + 3.8f * struct_w[idx]) * ((float)out_size / 512.0f);
            float nx = -dhx * str;
            float ny = -dhy * str;
            float nz = 1.0f;
            float invl = 1.0f / (std::sqrt(nx * nx + ny * ny + nz * nz) + 1e-8f);
            normal[idx] = {
                clampf(nx * invl * 0.5f + 0.5f, 0.0f, 1.0f),
                clampf(ny * invl * 0.5f + 0.5f, 0.0f, 1.0f),
                clampf(nz * invl * 0.5f + 0.5f, 0.0f, 1.0f)
            };
        }
    }

    out->albedo = make_rgba_surface_rgb(albedo, out_size);
    out->normal = make_rgba_surface_rgb(normal, out_size);
    out->roughness = make_rgba_surface_gray(roughness, out_size);
    out->height = make_rgba_surface_gray(height, out_size);
    if (!out->albedo || !out->normal || !out->roughness || !out->height) {
        tv_proc_synth_free(out);
        return 0;
    }
    return 1;
}

int tv_proc_synth_model_tile(const unsigned char *rgba, int side,
                             const char *resource, int out_size, int masked,
                             TvProcSynthResult *out) {
    if (!rgba || !out || (side != 64 && side != 256) || (out_size != 256 && out_size != 512))
        return 0;
    std::memset(out, 0, sizeof(*out));

    const size_t sn = (size_t)side * side;
    std::vector<Vec3> src_rgb(sn);
    std::vector<float> src_alpha(sn, 1.0f);
    for (size_t i = 0; i < sn; ++i) {
        src_rgb[i] = {
            rgba[i * 4 + 0] * (1.0f / 255.0f),
            rgba[i * 4 + 1] * (1.0f / 255.0f),
            rgba[i * 4 + 2] * (1.0f / 255.0f)
        };
        src_alpha[i] = masked ? (rgba[i * 4 + 3] * (1.0f / 255.0f)) : 1.0f;
    }

    /* Dilate opaque RGB into transparent pixels so cutout edges never bleed dark fringes. */
    if (masked) {
        std::vector<Vec3> cur = src_rgb, next = src_rgb;
        std::vector<uint8_t> valid(sn, 0), next_v(sn, 0);
        for (size_t i = 0; i < sn; ++i) valid[i] = src_alpha[i] > 0.5f ? 1 : 0;
        for (int pass = 0; pass < 4; ++pass) {
            next = cur;
            next_v = valid;
            for (int y = 0; y < side; ++y) {
                for (int x = 0; x < side; ++x) {
                    size_t idx = (size_t)y * side + x;
                    if (valid[idx]) continue;
                    Vec3 acc = {0, 0, 0};
                    int cnt = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        int ny = y + dy;
                        if (ny < 0 || ny >= side) continue;
                        for (int dx = -1; dx <= 1; ++dx) {
                            int nx = x + dx;
                            if (nx < 0 || nx >= side) continue;
                            size_t nidx = (size_t)ny * side + nx;
                            if (valid[nidx]) {
                                acc = acc + cur[nidx];
                                ++cnt;
                            }
                        }
                    }
                    if (cnt > 0) {
                        next[idx] = acc * (1.0f / (float)cnt);
                        next_v[idx] = 1;
                    }
                }
            }
            cur.swap(next);
            valid.swap(next_v);
        }
        src_rgb.swap(cur);
    }

    /* Conditional wrap detection (disabled on masked sprites so borders stay clean) */
    bool wrap_x = false, wrap_y = false;
    if (!masked) {
        float lr = 0.0f, tb = 0.0f, dxi = 0.0f, dyi = 0.0f;
        for (int y = 0; y < side; ++y) {
            Vec3 d = src_rgb[(size_t)y * side] - src_rgb[(size_t)y * side + (side - 1)];
            lr += (std::fabs(d.r) + std::fabs(d.g) + std::fabs(d.b)) / 3.0f;
            for (int x = 0; x < side - 1; ++x) {
                Vec3 di = src_rgb[(size_t)y * side + x + 1] - src_rgb[(size_t)y * side + x];
                dxi += (std::fabs(di.r) + std::fabs(di.g) + std::fabs(di.b)) / 3.0f;
            }
        }
        for (int x = 0; x < side; ++x) {
            Vec3 d = src_rgb[x] - src_rgb[(size_t)(side - 1) * side + x];
            tb += (std::fabs(d.r) + std::fabs(d.g) + std::fabs(d.b)) / 3.0f;
            for (int y = 0; y < side - 1; ++y) {
                Vec3 di = src_rgb[(size_t)(y + 1) * side + x] - src_rgb[(size_t)y * side + x];
                dyi += (std::fabs(di.r) + std::fabs(di.g) + std::fabs(di.b)) / 3.0f;
            }
        }
        lr /= (float)side; tb /= (float)side;
        dxi = dxi / ((float)side * (float)(side - 1)) + 1e-5f;
        dyi = dyi / ((float)side * (float)(side - 1)) + 1e-5f;
        wrap_x = lr < std::max(0.08f, dxi * 1.65f);
        wrap_y = tb < std::max(0.08f, dyi * 1.65f);
    }

    const size_t N = (size_t)out_size * out_size;
    std::vector<Vec3> base_rgb, sb_fine, sb_med, crisp(N);
    if (side == 256)
        anisotropic_upscale_256(src_rgb, out_size, wrap_x, wrap_y, base_rgb);
    else
        anisotropic_upscale_64(src_rgb, out_size, wrap_x, wrap_y, base_rgb);

    /* Clamped local micro-contrast */
    box_blur_rgb(base_rgb, out_size, out_size, 2, wrap_x, wrap_y, sb_fine);
    box_blur_rgb(base_rgb, out_size, out_size, 6, wrap_x, wrap_y, sb_med);
    for (size_t i = 0; i < N; ++i) {
        auto cr = [&](float b, float bf, float bm) {
            float df = clampf(b - bf, -0.12f, 0.12f);
            float dm = clampf(b - bm, -0.08f, 0.08f);
            return clampf(b + df * 0.75f + dm * 0.30f, 0.0f, 1.0f);
        };
        crisp[i] = {
            cr(base_rgb[i].r, sb_fine[i].r, sb_med[i].r),
            cr(base_rgb[i].g, sb_fine[i].g, sb_med[i].g),
            cr(base_rgb[i].b, sb_fine[i].b, sb_med[i].b)
        };
    }

    /* Crisp thin structural seams + metallic bevels (suppressing painted/emissive hues) */
    std::vector<float> luma_s(N), gmag(N), l_blur, g_blur, seam_core(N), seam_dil, bevel_rim(N);
    for (size_t i = 0; i < N; ++i) luma_s[i] = luma3(crisp[i]);
    for (int y = 0; y < out_size; ++y) {
        int ym = wrap_or_reflect(y - 1, out_size, wrap_y), yp = wrap_or_reflect(y + 1, out_size, wrap_y);
        for (int x = 0; x < out_size; ++x) {
            int xm = wrap_or_reflect(x - 1, out_size, wrap_x), xp = wrap_or_reflect(x + 1, out_size, wrap_x);
            float gx = (3.0f * luma_s[(size_t)ym * out_size + xp] + 10.0f * luma_s[(size_t)y * out_size + xp] + 3.0f * luma_s[(size_t)yp * out_size + xp]
                      - 3.0f * luma_s[(size_t)ym * out_size + xm] - 10.0f * luma_s[(size_t)y * out_size + xm] - 3.0f * luma_s[(size_t)yp * out_size + xm]) / 32.0f;
            float gy = (3.0f * luma_s[(size_t)yp * out_size + xm] + 10.0f * luma_s[(size_t)yp * out_size + x] + 3.0f * luma_s[(size_t)yp * out_size + xp]
                      - 3.0f * luma_s[(size_t)ym * out_size + xm] - 10.0f * luma_s[(size_t)ym * out_size + x] - 3.0f * luma_s[(size_t)ym * out_size + xp]) / 32.0f;
            gmag[(size_t)y * out_size + x] = std::sqrt(gx * gx + gy * gy);
        }
    }
    box_blur_2d(luma_s, out_size, out_size, 2, wrap_x, wrap_y, l_blur);
    box_blur_2d(gmag, out_size, out_size, 2, wrap_x, wrap_y, g_blur);
    for (size_t i = 0; i < N; ++i) {
        const Vec3 &sc = crisp[i];
        float mx = std::max(sc.r, std::max(sc.g, sc.b));
        float mn = std::min(sc.r, std::min(sc.g, sc.b));
        float sat_s = (mx - mn) / (mx + 1e-5f);
        float paint_suppress = smoothstep(0.48f, 0.24f, sat_s);
        float groove = clampf((l_blur[i] - luma_s[i]) * 4.0f, 0.0f, 1.0f);
        float ridge = clampf((gmag[i] - g_blur[i] * 0.55f) * 6.0f, 0.0f, 1.0f);
        seam_core[i] = smoothstep(0.18f, 0.54f, std::max(ridge, groove * 0.70f)) * paint_suppress;
    }
    box_blur_2d(seam_core, out_size, out_size, 1, wrap_x, wrap_y, seam_dil);
    for (size_t i = 0; i < N; ++i)
        bevel_rim[i] = clampf((seam_dil[i] - seam_core[i] * 0.70f) * 2.4f, 0.0f, 1.0f);

    std::string uname = uppercase_basename(resource);
    uint32_t s_str = 4040u;
    for (char c : uname) s_str = s_str * 31u + (uint32_t)(unsigned char)c;

    /* Use even periods (2x periodic per quadrant) so blinking 2x2 tunnel light atlases
       stay 100% identical between left (ON) and right (OFF) quadrants! */
    std::vector<float> bh, bv, pit, wear, grime;
    periodic_value_noise(out_size, 16, 192, s_str + 41u, bh);
    periodic_value_noise(out_size, 192, 16, s_str + 42u, bv);
    periodic_value_noise(out_size, 192, 192, s_str + 44u, pit);
    periodic_fbm(out_size, 12, 12, 4, s_str + 43u, 0.55f, false, wear);
    box_blur_2d(seam_core, out_size, out_size, 2, wrap_x, wrap_y, grime);

    std::vector<Vec3> albedo(N), normal(N);
    std::vector<float> height(N), roughness(N);
    for (size_t i = 0; i < N; ++i) {
        float br = bh[i] * 0.60f + bv[i] * 0.40f;
        height[i] = clampf(
            0.52f - seam_core[i] * 0.18f + bevel_rim[i] * 0.04f
            + (br - 0.5f) * 0.032f + (pit[i] - 0.5f) * 0.028f + (wear[i] - 0.5f) * 0.024f,
            0.20f, 0.72f);
        roughness[i] = clampf(
            0.52f + (wear[i] - 0.5f) * 0.22f + (pit[i] - 0.5f) * 0.08f + (br - 0.5f) * 0.08f
            + seam_core[i] * 0.26f + grime[i] * 0.14f - bevel_rim[i] * 0.14f,
            0.30f, 0.94f);
        float mod = 1.0f - seam_core[i] * 0.20f - grime[i] * 0.07f + bevel_rim[i] * 0.11f
                  + (br - 0.5f) * 0.09f + (pit[i] - 0.5f) * 0.07f + (wear[i] - 0.5f) * 0.08f;
        albedo[i] = clamp3(crisp[i] * mod, 0.0f, 1.0f);
    }

    for (int y = 0; y < out_size; ++y) {
        int ym = wrap_or_reflect(y - 1, out_size, wrap_y), yp = wrap_or_reflect(y + 1, out_size, wrap_y);
        for (int x = 0; x < out_size; ++x) {
            int xm = wrap_or_reflect(x - 1, out_size, wrap_x), xp = wrap_or_reflect(x + 1, out_size, wrap_x);
            float dhx = (3.0f * height[(size_t)ym * out_size + xp] + 10.0f * height[(size_t)y * out_size + xp] + 3.0f * height[(size_t)yp * out_size + xp]
                       - 3.0f * height[(size_t)ym * out_size + xm] - 10.0f * height[(size_t)y * out_size + xm] - 3.0f * height[(size_t)yp * out_size + xm]) / 32.0f;
            float dhy = (3.0f * height[(size_t)yp * out_size + xm] + 10.0f * height[(size_t)yp * out_size + x] + 3.0f * height[(size_t)yp * out_size + xp]
                       - 3.0f * height[(size_t)ym * out_size + xm] - 10.0f * height[(size_t)ym * out_size + x] - 3.0f * height[(size_t)ym * out_size + xp]) / 32.0f;
            size_t idx = (size_t)y * out_size + x;
            float str = 3.6f * ((float)out_size / 512.0f);
            float nx = -dhx * str;
            float ny = -dhy * str;
            float nz = 1.0f;
            float invl = 1.0f / (std::sqrt(nx * nx + ny * ny + nz * nz) + 1e-8f);
            normal[idx] = {
                clampf(nx * invl * 0.5f + 0.5f, 0.0f, 1.0f),
                clampf(ny * invl * 0.5f + 0.5f, 0.0f, 1.0f),
                clampf(nz * invl * 0.5f + 0.5f, 0.0f, 1.0f)
            };
        }
    }

    out->albedo = make_rgba_surface_rgb(albedo, out_size);
    out->normal = make_rgba_surface_rgb(normal, out_size);
    out->roughness = make_rgba_surface_gray(roughness, out_size);
    out->height = make_rgba_surface_gray(height, out_size);
    if (!out->albedo || !out->normal || !out->roughness || !out->height) {
        tv_proc_synth_free(out);
        return 0;
    }

    /* Restore crisp anti-aliased cutout alpha for masked sprites/decals/trees */
    if (masked) {
        std::vector<float> alpha_up;
        if (side == out_size) {
            alpha_up = src_alpha;
        } else {
            upsample_bicubic_1ch(src_alpha, side, side, out_size, out_size, false, false, alpha_up);
        }
        for (int y = 0; y < out_size; ++y) {
            unsigned char *dst = (unsigned char *)out->albedo->pixels + (size_t)y * out->albedo->pitch;
            for (int x = 0; x < out_size; ++x) {
                float a = smoothstep(0.35f, 0.65f, alpha_up[(size_t)y * out_size + x]);
                dst[x * 4 + 3] = (unsigned char)(clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }
    return 1;
}

SDL_Surface *tv_proc_synth_sky_64(const unsigned char *rgba64, int out_size) {
    if (!rgba64 || (out_size != 256 && out_size != 512)) return nullptr;
    std::vector<Vec3> rgb64(4096), out;
    for (int i = 0; i < 4096; ++i) {
        rgb64[i] = {
            rgba64[i * 4 + 0] * (1.0f / 255.0f),
            rgba64[i * 4 + 1] * (1.0f / 255.0f),
            rgba64[i * 4 + 2] * (1.0f / 255.0f)
        };
    }
    upsample_bicubic_rgb(rgb64, 64, 64, out_size, out_size, true, true, out);
    return make_rgba_surface_rgb(out, out_size);
}
