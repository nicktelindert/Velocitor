#include "editor_internal.h"

const ThemePreset kThemes[] = { { "Arctic", "ARTIC.LVL", "ARTIC-T1.LVL", "icehole.raw" },
                                { "Lava", "LAVA.LVL", "LAVA-T1.LVL", "lavaho16.raw" },
                                { "Desert", "DESERT.LVL", "DESRT-T1.LVL", "hole.raw" },
                                { "Canyon", "CANYON.LVL", "CANYN-T1.LVL", "canhole.raw" },
                                { "Alien", "ALIEN.LVL", "ALIEN-T1.LVL", "hole.raw" },
                                { "Asteroid", "ASTROID.LVL", "ASTRO-T1.LVL", "astdhle.raw" } };

uint32_t hash2i(int x, int z, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static double periodic_noise(double x, double z, int period, uint32_t seed)
{
    double sx = x * ((double)period / (double)TV_TERRAIN_SIZE);
    double sz = z * ((double)period / (double)TV_TERRAIN_SIZE);
    int ix = (int)floor(sx), iz = (int)floor(sz);
    double fx = sx - ix, fz = sz - iz;
    double ux = fx * fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0);
    double uz = fz * fz * fz * (fz * (fz * 6.0 - 15.0) + 10.0);
    int x0 = ((ix % period) + period) % period;
    int z0 = ((iz % period) + period) % period;
    int x1 = (x0 + 1) % period;
    int z1 = (z0 + 1) % period;
    double v00 = (double)(hash2i(x0, z0, seed) & 0xffffu) / 65535.0;
    double v10 = (double)(hash2i(x1, z0, seed) & 0xffffu) / 65535.0;
    double v01 = (double)(hash2i(x0, z1, seed) & 0xffffu) / 65535.0;
    double v11 = (double)(hash2i(x1, z1, seed) & 0xffffu) / 65535.0;
    double a = v00 + ux * (v10 - v00);
    double b = v01 + ux * (v11 - v01);
    return a + uz * (b - a);
}

static double periodic_fbm(double x, double z, int base_period, int octaves, uint32_t seed)
{
    double sum = 0.0, amp = 1.0, norm = 0.0;
    int p = base_period;
    for (int o = 0; o < octaves; ++o) {
        sum += amp * periodic_noise(x, z, p, seed + (uint32_t)o * 97u);
        norm += amp;
        amp *= 0.5;
        p *= 2;
    }
    return norm > 0.0 ? sum / norm : 0.5;
}

static int str_contains_ci(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);
    if (!haystack || !nlen) return 0;
    for (const char *p = haystack; *p; ++p) {
        if (SDL_strncasecmp(p, needle, nlen) == 0) return 1;
    }
    return 0;
}

int is_tunnel_mouth_texture(const char *name)
{
    return name && (str_contains_ci(name, "HOLE") || str_contains_ci(name, "ICEHO") ||
                    str_contains_ci(name, "LAVAHO") || str_contains_ci(name, "ASTDHLE") ||
                    str_contains_ci(name, "DRIHO") || str_contains_ci(name, "TUNM") ||
                    str_contains_ci(name, "TUNNEL") || str_contains_ci(name, "APANENT") ||
                    str_contains_ci(name, "DENTER") || str_contains_ci(name, "CNOMTNL") ||
                    str_contains_ci(name, "GBRCKCVR") || str_contains_ci(name, "GBUBCOVR") ||
                    str_contains_ci(name, "GIGFANG") || str_contains_ci(name, "ABSBOT10") ||
                    str_contains_ci(name, "CANYN-T"));
}

const char *tex_base_name(const char *name)
{
    if (!name) return "";
    if (SDL_strncasecmp(name, "ART\\", 4) == 0 || SDL_strncasecmp(name, "ART/", 4) == 0) return name + 4;
    return name;
}

static int is_structure_texture(const char *name)
{
    const char *base = tex_base_name(name);
    return is_tunnel_mouth_texture(name) ||
           (SDL_strncasecmp(base, "DESERT", 6) == 0 && base[6] >= '1' && base[6] <= '9') ||
           str_contains_ci(name, "BASE") || str_contains_ci(name, "COMP") || str_contains_ci(name, "DOOR") ||
           str_contains_ci(name, "JOE") || str_contains_ci(name, "LIT") || str_contains_ci(name, "SNOR") ||
           str_contains_ci(name, "PAD") || str_contains_ci(name, "WALL") || str_contains_ci(name, "FORT") ||
           str_contains_ci(name, "FLOOR") || str_contains_ci(name, "ASTRAN") ||
           str_contains_ci(name, "ABSMET") || str_contains_ci(name, "REFINE") ||
           str_contains_ci(name, "SKELETN") || str_contains_ci(name, "SPINE") ||
           str_contains_ci(name, "GRAVE") || str_contains_ci(name, "BOSS") ||
           str_contains_ci(name, "ABSBOT") || str_contains_ci(name, "ABSTOP") ||
           str_contains_ci(name, "ATBASE") || str_contains_ci(name, "ICEG") ||
           str_contains_ci(name, "ICEDO") || str_contains_ci(name, "ICELIT") ||
           str_contains_ci(name, "ICEJOE") || str_contains_ci(name, "RUSTPLAT") ||
           str_contains_ci(name, "ICESTCK") || str_contains_ci(name, "IRIS") || str_contains_ci(name, "TRI");
}

void flatten_ground_under(TvTerrain *t, double wx, double wz, int radius)
{
    int cx, cz;
    unsigned char h;
    if (!t || !(wx >= 0 && wx < 256 && wz >= 0 && wz < 256)) return;
    cx = (int)wx;
    cz = (int)wz;
    h = t->heights[cz * TV_TERRAIN_SIZE + cx];
    for (int dz = -radius; dz <= radius + 1; ++dz) {
        for (int dx = -radius; dx <= radius + 1; ++dx) {
            int px = cx + dx, pz = cz + dz;
            if ((unsigned)px >= 256 || (unsigned)pz >= 256) continue;
            t->heights[pz * TV_TERRAIN_SIZE + px] = h;
        }
    }
}

static void smooth_level_grid(unsigned char *lvl, int passes)
{
    unsigned char tmp[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
    for (int pass = 0; pass < passes; ++pass) {
        memcpy(tmp, lvl, sizeof(tmp));
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                int cnt[3] = { 0, 0, 0 };
                unsigned char n0 = tmp[((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x];
                unsigned char n1 = tmp[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x];
                unsigned char n2 = tmp[z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1))];
                unsigned char n3 = tmp[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))];
                if (n0 < 3) ++cnt[n0];
                if (n1 < 3) ++cnt[n1];
                if (n2 < 3) ++cnt[n2];
                if (n3 < 3) ++cnt[n3];
                for (int c = 0; c < 3; ++c) {
                    if (cnt[c] >= 3) {
                        lvl[idx] = (unsigned char)c;
                        break;
                    }
                }
            }
        }
    }
}

int find_texture_index(const TvTerrain *t, const char *name)
{
    const char *target = tex_base_name(name);
    if (!t || !target[0]) return -1;
    for (size_t i = 0; i < t->texture_count; ++i) {
        if (SDL_strcasecmp(tex_base_name(t->texture_names[i]), target) == 0) return (int)i;
    }
    return -1;
}

typedef struct {
    const char *flat_tex;
    const char *mid_tex;
    const char *slope_tex;
    int use_marching_32;
    int use_mosaic_3x3;
} ThemeTexGuardrail;

static const ThemeTexGuardrail kThemeGuardrails[] = {
    /* Arctic   */ { "MARK0.RAW", "MARK16.RAW", "MARK32.RAW", 1, 0 },
    /* Lava     */ { "LAVA0.RAW", "LAVA16.RAW", "LAVA32.RAW", 1, 0 },
    /* Desert   */ { "DESERT5.RAW", "GOODSAND.RAW", "DESERT9.RAW", 0, 0 },
    /* Canyon   */ { "CANYON16.RAW", "CANYON0.RAW", "CANYON6.RAW", 0, 0 },
    /* Alien    */ { "APANEL1.RAW", "APANEL5.RAW", "APANEL9.RAW", 0, 1 },
    /* Asteroid */ { "ASTRO4.RAW", "ASTRO4.RAW", "ASTRO4.RAW", 0, 0 }
};

static void assign_theme_textures(TvTerrain *t, int theme, uint32_t seed)
{
    size_t count;
    const ThemeTexGuardrail *gr;
    if (!t || !t->textures || t->texture_count == 0) return;
    count = t->texture_count > TV_MAX_TEXTURES ? TV_MAX_TEXTURES : t->texture_count;
    gr = (theme >= 0 && theme < (int)SDL_arraysize(kThemeGuardrails)) ? &kThemeGuardrails[theme]
                                                                      : &kThemeGuardrails[0];

    /* 1. Auto-tiling transition sets (Arctic MARK0..32, Lava LAVA0..32). */
    const char *nm0 = tex_base_name(t->texture_names[0]);
    if (gr->use_marching_32 && count >= 33 &&
        (SDL_strncasecmp(nm0, "MARK", 4) == 0 || SDL_strncasecmp(nm0, "LAVA", 4) == 0)) {
        unsigned char lvl[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
        static const int edge_bit[4] = { 8, 4, 2, 1 }; /* (-z, +z, -x, +x) from ARTIC/LAVA.CLR */
        int hist[256] = { 0 }, sum = 0, t1 = 80, t2 = 155;
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) ++hist[t->heights[i]];
        for (int b = 0; b < 256; ++b) {
            sum += hist[b];
            if (sum <= (TV_TERRAIN_SIZE * TV_TERRAIN_SIZE * 28) / 100) t1 = b + 1;
            if (sum <= (TV_TERRAIN_SIZE * TV_TERRAIN_SIZE * 66) / 100) t2 = b + 1;
        }
        if (t2 <= t1 + 10) t2 = t1 + 10;
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) {
            int h = t->heights[i];
            lvl[i] = (unsigned char)(h < t1 ? 0 : h <= t2 ? 1 : 2);
        }
        smooth_level_grid(lvl, 2);
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                if (lvl[idx] != 0) continue;
                int zn = ((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x;
                int zp = ((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x;
                int xn = z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1));
                int xp = z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1));
                if (lvl[zn] == 2 || lvl[zp] == 2 || lvl[xn] == 2 || lvl[xp] == 2) lvl[idx] = 1;
            }
        }
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                unsigned char m = lvl[idx];
                if (m == 2) {
                    t->tiles[idx] = 32;
                    continue;
                }
                unsigned char target = (unsigned char)(m + 1);
                int mask = 0;
                if (lvl[((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == target)
                    mask |= edge_bit[0];
                if (lvl[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == target)
                    mask |= edge_bit[1];
                if (lvl[z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1))] == target)
                    mask |= edge_bit[2];
                if (lvl[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))] == target)
                    mask |= edge_bit[3];
                t->tiles[idx] = (unsigned char)((m == 0 ? 0 : 16) + mask);
            }
        }
        return;
    }

    /* 2. Exact 3x3 mosaic pattern from ALIEN.CLR: col = x%3 * 3 + (z+2)%3. */
    if (gr->use_mosaic_3x3 && count >= 9 && SDL_strncasecmp(nm0, "APANEL", 6) == 0) {
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z)
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x)
                t->tiles[z * TV_TERRAIN_SIZE + x] = (unsigned char)((x % 3) * 3 + ((z + 2) % 3));
        return;
    }

    /* 3. Canyon auto-tiling group (CANYON0..16 from CANYON.CLR). */
    if (theme == 3 && find_texture_index(t, "CANYON16.RAW") >= 0) {
        int map17[17];
        unsigned char lvl[TV_TERRAIN_SIZE * TV_TERRAIN_SIZE];
        static const int edge_bit[4] = { 8, 4, 2, 1 };
        int hist[256] = { 0 }, sum = 0, t_mid = 110;
        for (int m = 0; m <= 16; ++m) {
            char nm[32];
            snprintf(nm, sizeof(nm), "CANYON%d.RAW", m);
            map17[m] = find_texture_index(t, nm);
        }
        if (map17[12] < 0) map17[12] = map17[4] >= 0 ? map17[4] : 0;
        for (int m = 0; m <= 16; ++m)
            if (map17[m] < 0) map17[m] = 0;

        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) ++hist[t->heights[i]];
        for (int b = 0; b < 256; ++b) {
            sum += hist[b];
            if (sum <= (TV_TERRAIN_SIZE * TV_TERRAIN_SIZE) / 3) t_mid = b + 1;
        }
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i)
            lvl[i] = (unsigned char)(t->heights[i] < t_mid ? 0 : 1);
        smooth_level_grid(lvl, 2);
        for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
            for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                int idx = z * TV_TERRAIN_SIZE + x;
                if (lvl[idx] == 1) {
                    t->tiles[idx] = (unsigned char)map17[16];
                } else {
                    int mask = 0;
                    if (lvl[((z - 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == 1)
                        mask |= edge_bit[0];
                    if (lvl[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x] == 1)
                        mask |= edge_bit[1];
                    if (lvl[z * TV_TERRAIN_SIZE + ((x - 1) & (TV_TERRAIN_SIZE - 1))] == 1)
                        mask |= edge_bit[2];
                    if (lvl[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))] == 1)
                        mask |= edge_bit[3];
                    t->tiles[idx] = (unsigned char)map17[mask];
                }
            }
        }
        return;
    }

    /* 4. Desert & Asteroid grouped natural zones with flat-ground guardrails. */
    {
        unsigned char flat_pool[8], patch_pool[16];
        size_t n_flat = 0, n_patch = 0;
        for (size_t i = 0; i < count; ++i) {
            const char *nm = tex_base_name(t->texture_names[i]);
            if (is_structure_texture(nm)) continue;
            if (theme == 2) { /* Desert: GOODSAND main dunes (DESERT1..9 are base structures) */
                if (SDL_strcasecmp(nm, "GOODSAND.RAW") == 0 && n_flat < 8)
                    flat_pool[n_flat++] = (unsigned char)i;
            } else if (theme == 5) { /* Asteroid: ASTRO4 natural asteroid rock */
                if (SDL_strcasecmp(nm, "ASTRO4.RAW") == 0 && n_flat < 8)
                    flat_pool[n_flat++] = (unsigned char)i;
            }
        }
        if (n_flat > 0) {
            for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
                for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
                    int idx = z * TV_TERRAIN_SIZE + x;
                    double zone = periodic_fbm((double)x, (double)z, 8, 2, seed + 313u);
                    if (n_patch > 0 && zone < 0.34) {
                        double sub = periodic_fbm((double)x, (double)z, 16, 2, seed + 777u);
                        size_t pi = (size_t)(sub * (double)n_patch);
                        if (pi >= n_patch) pi = n_patch - 1;
                        t->tiles[idx] = patch_pool[pi];
                    } else {
                        t->tiles[idx] = flat_pool[0];
                    }
                }
            }
            return;
        }
    }

    /* 4. Fallback: color-coherent selection for custom texture sets. */
    double mr[TV_MAX_TEXTURES] = { 0 }, mg[TV_MAX_TEXTURES] = { 0 }, mb[TV_MAX_TEXTURES] = { 0 };
    double luma[TV_MAX_TEXTURES] = { 0 }, rough[TV_MAX_TEXTURES] = { 0 }, seam[TV_MAX_TEXTURES] = { 0 };
    int valid[TV_MAX_TEXTURES] = { 0 };
    double best_mid = 1e18;
    unsigned char idx_mid = 0;

    for (size_t i = 0; i < count; ++i) {
        if (is_structure_texture(t->texture_names[i])) continue;
        const unsigned char *px = t->textures + i * 4096;
        double sr = 0, sg = 0, sb = 0;
        for (int p = 0; p < 4096; p += 4) {
            unsigned c = px[p];
            sr += t->palette[c * 3 + 0];
            sg += t->palette[c * 3 + 1];
            sb += t->palette[c * 3 + 2];
        }
        mr[i] = sr / 1024.0;
        mg[i] = sg / 1024.0;
        mb[i] = sb / 1024.0;
        luma[i] = 0.299 * mr[i] + 0.587 * mg[i] + 0.114 * mb[i];
        for (int p = 0; p < 4096; p += 4) {
            unsigned c = px[p];
            rough[i] += fabs(t->palette[c * 3 + 0] - mr[i]) + fabs(t->palette[c * 3 + 1] - mg[i]) +
                        fabs(t->palette[c * 3 + 2] - mb[i]);
        }
        rough[i] /= (1024.0 * 3.0);
        for (int k = 0; k < 64; ++k) {
            unsigned cL = px[k * 64 + 0], cR = px[k * 64 + 63];
            unsigned cT = px[0 * 64 + k], cB = px[63 * 64 + k];
            seam[i] += fabs((double)t->palette[cL * 3 + 0] - t->palette[cR * 3 + 0]) +
                       fabs((double)t->palette[cL * 3 + 1] - t->palette[cR * 3 + 1]) +
                       fabs((double)t->palette[cL * 3 + 2] - t->palette[cR * 3 + 2]) +
                       fabs((double)t->palette[cT * 3 + 0] - t->palette[cB * 3 + 0]) +
                       fabs((double)t->palette[cT * 3 + 1] - t->palette[cB * 3 + 1]) +
                       fabs((double)t->palette[cT * 3 + 2] - t->palette[cB * 3 + 2]);
        }
        seam[i] /= (64.0 * 6.0);
        valid[i] = 1;
        double mid_score = seam[i] * 1.6 + rough[i] * 0.5;
        if (mid_score < best_mid) {
            best_mid = mid_score;
            idx_mid = (unsigned char)i;
        }
    }

    unsigned char idx_low = idx_mid, idx_cliff = idx_mid;
    double best_low = luma[idx_mid], best_cliff = rough[idx_mid];
    for (size_t i = 0; i < count; ++i) {
        if (!valid[i] || i == idx_mid) continue;
        double cdist =
            (fabs(mr[i] - mr[idx_mid]) + fabs(mg[i] - mg[idx_mid]) + fabs(mb[i] - mb[idx_mid])) / 3.0;
        if (cdist > 36.0 || seam[i] > 28.0) continue;
        if (luma[i] < best_low) {
            best_low = luma[i];
            idx_low = (unsigned char)i;
        }
        if (rough[i] > best_cliff) {
            best_cliff = rough[i];
            idx_cliff = (unsigned char)i;
        }
    }

    for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
        for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
            int h = t->heights[z * TV_TERRAIN_SIZE + x];
            int hx = t->heights[z * TV_TERRAIN_SIZE + ((x + 1) & (TV_TERRAIN_SIZE - 1))];
            int hz = t->heights[((z + 1) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE + x];
            int slope = abs(hx - h) + abs(hz - h);
            t->tiles[z * TV_TERRAIN_SIZE + x] = slope > 16 ? idx_cliff : (h < 54 ? idx_low : idx_mid);
        }
    }
}

static void flatten_rect_plateau(TvTerrain *t, int cx, int cz, int w, int h)
{
    unsigned char base_h;
    if (!t || w <= 0 || h <= 0) return;
    base_h = t->heights[(((cz + h / 2) & (TV_TERRAIN_SIZE - 1)) * TV_TERRAIN_SIZE) +
                        ((cx + w / 2) & (TV_TERRAIN_SIZE - 1))];
    for (int dz = 0; dz <= h; ++dz) {
        int pz = (cz + dz) & (TV_TERRAIN_SIZE - 1);
        for (int dx = 0; dx <= w; ++dx) {
            int px = (cx + dx) & (TV_TERRAIN_SIZE - 1);
            t->heights[pz * TV_TERRAIN_SIZE + px] = base_h;
        }
    }
}

static int stamp_grid_structure(TvTerrain *t, int cx, int cz, int w, int h, const char *const *names)
{
    int ids[16];
    if (!t || !names || w <= 0 || h <= 0 || w * h > 16) return 0;
    for (int i = 0; i < w * h; ++i) {
        ids[i] = find_texture_index(t, names[i]);
        if (ids[i] < 0) return 0;
    }
    flatten_rect_plateau(t, cx, cz, w, h);
    for (int dz = 0; dz < h; ++dz) {
        int pz = (cz + dz) & (TV_TERRAIN_SIZE - 1);
        for (int dx = 0; dx < w; ++dx) {
            int px = (cx + dx) & (TV_TERRAIN_SIZE - 1);
            t->tiles[pz * TV_TERRAIN_SIZE + px] = (unsigned char)ids[dz * w + dx];
        }
    }
    return 1;
}

static void stamp_themed_structures(TvTerrain *t, int theme, uint32_t seed)
{
    static const char *const kArcticBase[9] = { "ICEBASE1.RAW", "ICEBASE4.RAW", "ICEBASE7.RAW",
                                                "ICEBASE2.RAW", "ICEBASE5.RAW", "ICEBASE8.RAW",
                                                "ICEBASE3.RAW", "ICEBASE6.RAW", "ICEBASE9.RAW" };
    static const char *const kArcticComp[4] = { "COMPAN2.RAW", "COMPAN3.RAW", "COMPAN4.RAW", "COMPAN5.RAW" };
    static const char *const kLavaRefine[4] = { "REFINE.RAW", "REFINE.RAW", "REFINE.RAW", "REFINE.RAW" };
    static const char *const kDesertFort[9] = { "FORT-UL.RAW",  "FORT-FL1.RAW", "FORT-LL.RAW",
                                                "FORT-FL3.RAW", "FORT-FL.RAW",  "FORT-FL2.RAW",
                                                "FORT-UR.RAW",  "FORT-FL5.RAW", "FORT-LR.RAW" };
    static const char *const kDesertBase[9] = { "DESERT1.RAW", "DESERT4.RAW", "DESERT7.RAW",
                                                "DESERT2.RAW", "DESERT5.RAW", "DESERT8.RAW",
                                                "DESERT3.RAW", "DESERT6.RAW", "DESERT9.RAW" };
    static const char *const kDesertPad[4] = { "DESERT5.RAW", "DESERT5.RAW", "DESERT5.RAW", "DESERT5.RAW" };
    static const char *const kCanyonBase[9] = { "CANBASE0.RAW", "CANBASE3.RAW", "CANBASE6.RAW",
                                                "CANBASE1.RAW", "CANBASE4.RAW", "CANBASE7.RAW",
                                                "CANBASE2.RAW", "CANBASE5.RAW", "CANBASE8.RAW" };
    static const char *const kCanyonPad[4] = { "CANPAD.RAW", "CANPAD.RAW", "CANPAD.RAW", "CANPAD.RAW" };
    static const char *const kAlienPad[4] = { "AMPAD.RAW", "AMPAD.RAW", "AMPAD.RAW", "AMPAD.RAW" };
    static const char *const kAstroBase[4] = { "ATBASET1.RAW", "ATBASEB1.RAW", "ATBASET2.RAW",
                                               "ATBASEB2.RAW" };
    static const char *const kAstroTech[4] = { "ASTRAN2.RAW", "ASTRAN2.RAW", "ASTRAN2.RAW", "ASTRAN2.RAW" };
    if (!t) return;
    double base_ang = (double)(hash2i(3, 7, seed) % 360) * 0.017453292519943295;
    for (int k = 0; k < 6; ++k) {
        double a = base_ang + (double)k * (6.283185307179586 / 6.0);
        double r = 26.0 + (double)(hash2i(k, 11, seed) % 62);
        int cx = ((int)llround(128.0 + cos(a) * r)) & (TV_TERRAIN_SIZE - 1);
        int cz = ((int)llround(128.0 + sin(a) * r)) & (TV_TERRAIN_SIZE - 1);
        if (theme == 0) {
            if ((k & 1) == 0)
                stamp_grid_structure(t, cx, cz, 3, 3, kArcticBase);
            else
                stamp_grid_structure(t, cx, cz, 2, 2, kArcticComp);
        } else if (theme == 1) {
            stamp_grid_structure(t, cx, cz, 2, 2, kLavaRefine);
        } else if (theme == 2) {
            int variant = k % 3;
            if (variant == 0)
                stamp_grid_structure(t, cx, cz, 3, 3, kDesertFort);
            else if (variant == 1)
                stamp_grid_structure(t, cx, cz, 3, 3, kDesertBase);
            else
                stamp_grid_structure(t, cx, cz, 2, 2, kDesertPad);
        } else if (theme == 3) {
            if ((k & 1) == 0)
                stamp_grid_structure(t, cx, cz, 3, 3, kCanyonBase);
            else
                stamp_grid_structure(t, cx, cz, 2, 2, kCanyonPad);
        } else if (theme == 4) {
            stamp_grid_structure(t, cx, cz, 2, 2, kAlienPad);
        } else if (theme == 5) {
            if ((k & 1) == 0)
                stamp_grid_structure(t, cx, cz, 2, 2, kAstroBase);
            else
                stamp_grid_structure(t, cx, cz, 2, 2, kAstroTech);
        }
    }
}

void generate_theme_terrain(TvEditor *ed)
{
    uint32_t seed;
    int theme;
    struct {
        double x, z, r, depth;
    } craters[8];
    if (!ed || !ed->terrain) return;
    seed = ++ed->gen_seed * 2654435761u + 1337u;
    theme = (ed->theme_index >= 0 && ed->theme_index < (int)SDL_arraysize(kThemes)) ? ed->theme_index : 0;

    for (int i = 0; i < 8; ++i) {
        craters[i].x = (double)(hash2i(i, 1, seed) % TV_TERRAIN_SIZE);
        craters[i].z = (double)(hash2i(i, 2, seed) % TV_TERRAIN_SIZE);
        craters[i].r = 10.0 + (double)(hash2i(i, 3, seed) % 18);
        craters[i].depth = 0.35 + (double)(hash2i(i, 4, seed) % 45) / 100.0;
    }

    for (int z = 0; z < TV_TERRAIN_SIZE; ++z) {
        for (int x = 0; x < TV_TERRAIN_SIZE; ++x) {
            double f = periodic_fbm((double)x, (double)z, 20, 4, seed);
            double detail = periodic_fbm((double)x, (double)z, 32, 3, seed + 555u);
            double h_norm = 0.3;

            if (theme == 4 || ed->structure_dominant) {
                /* Blocks of four 3x3 panels share a platform elevation. */
                int step = (int)(hash2i(x / 12, z / 12, seed) % 4);
                ed->terrain->heights[z * 256 + x] = (unsigned char)(64 + 4 * step);
                continue;
            }
            if (theme == 0) { /* Arctic: smooth plains + sharp icy ridges */
                double ridge = 1.0 - fabs(2.0 * detail - 1.0);
                h_norm = 0.18 + 0.35 * pow(f, 1.5) + 0.42 * ridge * ridge;
            } else if (theme == 1) { /* Lava: volcanic peaks + caldera basins */
                double ridge = 1.0 - fabs(2.0 * f - 1.0);
                h_norm = 0.12 + 0.55 * pow(ridge, 1.8) + 0.25 * detail;
            } else if (theme == 2) { /* Desert: wind-swept dunes */
                double phase = 6.283185307179586 * ((double)x * 8.0 + (double)z * 4.0) / 256.0 + f * 3.2;
                double dune = 0.5 + 0.5 * sin(phase);
                h_norm = 0.20 + 0.42 * dune + 0.20 * detail;
            } else if (theme == 3) { /* Canyon: high plateaus + carved gorges */
                double gorge = fabs(2.0 * f - 1.0);
                double plateau = gorge < 0.22 ? (gorge / 0.22) * 0.35 : (0.55 + 0.35 * detail);
                h_norm = 0.12 + 0.78 * plateau;
            } else { /* Asteroid: cratered rock */
                h_norm = 0.22 + 0.35 * f + 0.22 * detail;
                for (int c = 0; c < 8; ++c) {
                    double dx = (double)x - craters[c].x;
                    double dz = (double)z - craters[c].z;
                    dx -= floor((dx + 128.0) / 256.0) * 256.0;
                    dz -= floor((dz + 128.0) / 256.0) * 256.0;
                    double d = hypot(dx, dz) / craters[c].r;
                    if (d < 1.35) {
                        if (d < 0.85)
                            h_norm -= craters[c].depth * (1.0 - (d / 0.85) * (d / 0.85));
                        else
                            h_norm += craters[c].depth * 0.35 * (1.0 - fabs(d - 1.0) / 0.35);
                    }
                }
            }
            if (h_norm < 0.06) h_norm = 0.06;
            if (h_norm > 0.92) h_norm = 0.92;
            ed->terrain->heights[z * TV_TERRAIN_SIZE + x] = (unsigned char)llround(h_norm * 240.0);
        }
    }
    {
        int h_min = 255, h_max = 0;
        for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) {
            int v = ed->terrain->heights[i];
            if (v < h_min) h_min = v;
            if (v > h_max) h_max = v;
        }
        if (theme != 4 && !ed->structure_dominant && h_max > h_min) {
            for (int i = 0; i < TV_TERRAIN_SIZE * TV_TERRAIN_SIZE; ++i) {
                int v = ed->terrain->heights[i];
                ed->terrain->heights[i] = (unsigned char)(18 + (v - h_min) * (224 - 18) / (h_max - h_min));
            }
        }
    }

    assign_theme_textures(ed->terrain, theme, seed);
    stamp_themed_structures(ed->terrain, theme, seed);
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        TvTunnelPortal *p = &ed->tunnels.portals[i];
        flatten_ground_under(ed->terrain, tv_world_to_map(p->entrance[0]), tv_world_to_map(p->entrance[2]),
                             1);
        flatten_ground_under(ed->terrain, tv_world_to_map(p->exit[0]), tv_world_to_map(p->exit[2]), 1);
        editor_stamp_portals(ed,i);
    }
    if (ed->objects) {
        for (size_t i = 0; i < ed->objects->object_count; ++i) {
            TvObject *o = &ed->objects->objects[i];
            const TvObjectDefinition *def = &ed->objects->definitions[o->definition];
            if (!is_flying_enemy_logic(def->logic)) {
                double ox = tv_world_to_map(o->x), oz = tv_world_to_map(o->z);
                flatten_ground_under(ed->terrain, ox, oz, 1);
                o->y = (int32_t)(tv_terrain_height(ed->terrain, ox, oz) * 32.0);
            }
        }
    }
    if (ed->mission) {
        for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
            TvWaypoint *w = &ed->mission->waypoints[i];
            if (w->type == 3) {
                double wx = tv_world_to_map(w->x), wz = tv_world_to_map(w->z);
                flatten_ground_under(ed->terrain, wx, wz, 2);
                w->y = (int32_t)((tv_terrain_height(ed->terrain, wx, wz) + 2.0) * 1048576.0);
            }
        }
    }
    sync_terrain_gpu(ed);
    {
        double min_y = tv_terrain_height(ed->terrain, ed->camera.x, ed->camera.z) + 3.0;
        if (ed->camera.y < min_y) ed->camera.y = min_y;
    }
    push_undo(ed);
    set_status(ed, "Generated themed terrain!");
}

void reset_flat_terrain(TvEditor *ed)
{
    if (!ed || !ed->terrain) return;
    editor_tunnels_clear(ed);
    memset(ed->terrain->heights, 64, TV_TERRAIN_SIZE * TV_TERRAIN_SIZE);
    memset(ed->terrain->tiles, 0, TV_TERRAIN_SIZE * TV_TERRAIN_SIZE);
    if (ed->objects) ed->objects->object_count = 0;
    if (ed->mission) {
        clear_mission_waypoints(ed->mission);
        add_waypoint(ed->mission, 6, 128.0, 2.5, 128.0, "START", -1);
    }
    sync_terrain_gpu(ed);
    push_undo(ed);
    set_status(ed, "Flat terrain ready");
}

void apply_brush(TvEditor *ed, int tx, int tz, int right_click)
{
    if (!ed || !ed->terrain || (unsigned)tx >= 256 || (unsigned)tz >= 256) return;
    if (ed->mode == TV_EDITOR_MODE_TERRAIN) {
        int r = ed->brush_radius;
        int sum = 0, count = 0;
        if (ed->sculpt_tool == TV_SCULPT_SMOOTH) {
            for (int dz = -r; dz <= r; ++dz) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx * dx + dz * dz > r * r) continue;
                    int px = tx + dx, pz = tz + dz;
                    if ((unsigned)px >= 256 || (unsigned)pz >= 256) continue;
                    sum += ed->terrain->heights[pz * TV_TERRAIN_SIZE + px];
                    ++count;
                }
            }
        }
        int avg = count > 0 ? sum / count : 0;
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                int d2 = dx * dx + dz * dz;
                if (d2 > r * r) continue;
                double falloff = 1.0 - sqrt((double)d2) / (double)(r + 1);
                int px = tx + dx, pz = tz + dz;
                if ((unsigned)px >= 256 || (unsigned)pz >= 256) continue;
                unsigned char *h = &ed->terrain->heights[pz * TV_TERRAIN_SIZE + px];
                int val = *h;
                int delta = (int)llround((double)ed->brush_strength * falloff);
                if (delta < 1) delta = 1;
                if (ed->sculpt_tool == TV_SCULPT_RAISE)
                    val += delta;
                else if (ed->sculpt_tool == TV_SCULPT_LOWER)
                    val -= delta;
                else if (ed->sculpt_tool == TV_SCULPT_SMOOTH)
                    val += (int)((avg - val) * 0.35 * falloff);
                else if (ed->sculpt_tool == TV_SCULPT_FLATTEN)
                    val = ed->flatten_target;
                if (val < 0) val = 0;
                if (val > 255) val = 255;
                *h = (unsigned char)val;
            }
        }
        ed->stroke_dirty = 1;
        sync_terrain_gpu(ed);
    } else if (ed->mode == TV_EDITOR_MODE_TEXTURE) {
        int r = ed->texture_radius - 1;
        unsigned char tile_idx = right_click ? 0 : (unsigned char)ed->selected_texture;
        int flat_struct = !right_click && ed->terrain && tile_idx < ed->terrain->texture_count &&
                          is_structure_texture(ed->terrain->texture_names[tile_idx]) &&
                          !is_tunnel_mouth_texture(ed->terrain->texture_names[tile_idx]);
        if (flat_struct && !ed->stroke_dirty) {
            ed->struct_paint_height = ed->terrain->heights[tz * TV_TERRAIN_SIZE + tx];
        }
        unsigned char flat_h = (unsigned char)ed->struct_paint_height;
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dz * dz > r * r + 1) continue;
                int px = tx + dx, pz = tz + dz;
                if ((unsigned)px >= 256 || (unsigned)pz >= 256) continue;
                ed->terrain->tiles[pz * TV_TERRAIN_SIZE + px] = tile_idx;
                if (flat_struct) {
                    int px1 = SDL_min(px + 1, 255);
                    int pz1 = SDL_min(pz + 1, 255);
                    ed->terrain->heights[pz * TV_TERRAIN_SIZE + px] = flat_h;
                    ed->terrain->heights[pz * TV_TERRAIN_SIZE + px1] = flat_h;
                    ed->terrain->heights[pz1 * TV_TERRAIN_SIZE + px] = flat_h;
                    ed->terrain->heights[pz1 * TV_TERRAIN_SIZE + px1] = flat_h;
                }
            }
        }
        ed->stroke_dirty = 1;
        sync_terrain_gpu(ed);
    }
}
