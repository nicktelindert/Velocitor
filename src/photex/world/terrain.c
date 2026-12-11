#include "terrain.h"
#include "tv_data.h"
#include "text_resource.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

void tv_terrain_apply_sky_palette(TvTerrain *terrain, const unsigned char sky_palette[256 * 3])
{
    memcpy(terrain->palette + 240 * 3, sky_palette + 192 * 3, 16 * 3);
}

void tv_terrain_skylight(TvTerrain *terrain, const unsigned char sky_pixels[4096],
                         const unsigned char sky_palette[768])
{
    double sky[3] = {0}, ground[3] = {0};
    for (size_t i = 0; i < 4096; ++i)
        for (int c = 0; c < 3; ++c) sky[c] += sky_palette[sky_pixels[i] * 3 + c];
    /* Sample the actual map, so unused technical/artwork tiles cannot tint the ground bounce. */
    for (size_t i = 0; i < TV_MAP_SIZE * TV_MAP_SIZE; ++i) {
        const unsigned char *tile = terrain->textures + terrain->tiles[i] * 4096;
        for (int c = 0; c < 3; ++c)
            ground[c] += terrain->palette[tile[(i * 73) % 4096] * 3 + c];
    }
    double sky_max = fmax(sky[0], fmax(sky[1], sky[2]));
    double ground_max = fmax(ground[0], fmax(ground[1], ground[2]));
    for (int c = 0; c < 3; ++c) {
        /* Use hue gently; dark/night sky artwork must not make the game unreadable. */
        terrain->light.sky[c] = .86 + .14 * (sky_max > 0 ? sky[c] / sky_max : 1);
        terrain->light.ground[c] = .52 + .10 * (ground_max > 0 ? ground[c] / ground_max : 1);
    }
    terrain->light.sunlight = .35;
    terrain->light.enabled = 1;
    double fog[3] = {0}, height = 0;
    for (size_t i = 0; i < TV_MAP_SIZE * TV_MAP_SIZE; ++i) {
        const unsigned char *tile = terrain->textures + terrain->tiles[i] * 4096;
        unsigned index = terrain->fog[(TV_FOG_LEVELS - 1) * 256 + tile[(i * 73) % 4096]];
        for (int c = 0; c < 3; ++c) fog[c] += terrain->palette[index * 3 + c];
        height += terrain->heights[i] / 32.0;
    }
    for (int c = 0; c < 3; ++c)
        terrain->atmosphere.color[c] = (.8 * fog[c] / (TV_MAP_SIZE * TV_MAP_SIZE)
                                       + .2 * sky[c] / 4096) / 255.0;
    terrain->atmosphere.height = height / (TV_MAP_SIZE * TV_MAP_SIZE);
}

static double terrain_sample(const TvTerrain *terrain, double x, double z, double *dx, double *dz)
{
    unsigned ix, iz, nx, nz;
    double fx, fz, a, b, c, d;
    unsigned scale = terrain->smooth_enabled ? TV_TERRAIN_SUBDIVISIONS : 1;
    unsigned size = TV_MAP_SIZE * scale;
    x -= floor(x / TV_MAP_SIZE) * TV_MAP_SIZE;
    z -= floor(z / TV_MAP_SIZE) * TV_MAP_SIZE;
    x *= scale;
    z *= scale;
    ix = (unsigned)x;
    iz = (unsigned)z;
    nx = (ix + 1) % size;
    nz = (iz + 1) % size;
    fx = x - ix;
    fz = z - iz;
    if (terrain->smooth_enabled) {
        a = terrain->smooth_heights[iz * size + ix];
        b = terrain->smooth_heights[iz * size + nx];
        c = terrain->smooth_heights[nz * size + ix];
        d = terrain->smooth_heights[nz * size + nx];
    } else {
        a = terrain->heights[iz * size + ix] / 32.0;
        b = terrain->heights[iz * size + nx] / 32.0;
        c = terrain->heights[nz * size + ix] / 32.0;
        d = terrain->heights[nz * size + nx] / 32.0;
    }
    if (dx) *dx = (fx + fz <= 1.0 ? b - a : d - c) * scale;
    if (dz) *dz = (fx + fz <= 1.0 ? c - a : d - b) * scale;
    if (fx + fz <= 1.0) return a + fx * (b - a) + fz * (c - a);
    return d + (1.0 - fz) * (b - d) + (1.0 - fx) * (c - d);
}

double tv_terrain_height(const TvTerrain *terrain, double x, double z)
{
    return terrain_sample(terrain, x, z, NULL, NULL);
}

void tv_terrain_gradient(const TvTerrain *terrain, double x, double z, double *dx, double *dz)
{
    terrain_sample(terrain, x, z, dx, dz);
}

static double cubic(double a, double b, double c, double d, double t)
{
    return b + .5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d
                                        + t * (3 * (b - c) + d - a)));
}

/* Ground texture families that form rolling natural terrain: arctic MARK,
   canyon CANYON, lava LAVA, wetland TEXT, asteroid ASTRO, the desert
   GOODSAND ground and the organic GBUBBLE mine ground. Every other texture
   marks constructed ground - base floors, pads, roads, walls, tunnel holes -
   which must keep its original shape so structures and cave entrances sit
   exactly where the original data puts them. Unknown textures stay
   unrounded: missing a natural tile only costs some smoothing, while
   rounding a constructed tile would visibly deform structures. */
static int texture_series(const char *name, const char *prefix)
{
    size_t length = strlen(prefix);
    if (SDL_strncasecmp(name, prefix, length)) return 0;
    name += length;
    if (*name < '0' || *name > '9') return 0;
    while (*name >= '0' && *name <= '9') ++name;
    return !SDL_strcasecmp(name, ".RAW");
}

static int natural_ground_texture(const char *name)
{
    if (!SDL_strncasecmp(name, "ART\\", 4)) name += 4;
    return texture_series(name, "MARK") || texture_series(name, "CANYON")
        || texture_series(name, "LAVA") || texture_series(name, "TEXT")
        || texture_series(name, "ASTRO")
        || !SDL_strcasecmp(name, "GOODSAND.RAW") || !SDL_strcasecmp(name, "GBUBBLE.RAW");
}

/* Whether a texture index is natural ground. Out-of-range indices count as
   constructed, so they keep the original shape. */
int tv_terrain_tile_natural(const TvTerrain *terrain, unsigned texture)
{
    if (!terrain || texture >= terrain->texture_count || texture >= TV_MAX_TEXTURES) return 0;
    return natural_ground_texture(terrain->texture_names[texture]);
}

int tv_terrain_smooth(TvTerrain *terrain)
{
    const unsigned size = TV_MAP_SIZE * TV_TERRAIN_SUBDIVISIONS;
    unsigned char natural[TV_MAX_TEXTURES] = {0};
    if (!terrain || terrain->smooth_heights) {
        fprintf(stderr, "Invalid smooth terrain initialization\n"); return 0;
    }
    float *heights = malloc((size_t)size * size * sizeof(*heights));
    if (!heights) { fprintf(stderr, "Cannot allocate smooth terrain\n"); return 0; }
    for (size_t i = 0; i < terrain->texture_count && i < TV_MAX_TEXTURES; ++i)
        natural[i] = (unsigned char)natural_ground_texture(terrain->texture_names[i]);
    for (unsigned z = 0; z < size; ++z) for (unsigned x = 0; x < size; ++x) {
        int ix = (int)(x / TV_TERRAIN_SUBDIVISIONS), iz = (int)(z / TV_TERRAIN_SUBDIVISIONS);
        double fx = (x % TV_TERRAIN_SUBDIVISIONS) / (double)TV_TERRAIN_SUBDIVISIONS;
        double fz = (z % TV_TERRAIN_SUBDIVISIONS) / (double)TV_TERRAIN_SUBDIVISIONS;
        double rows[4], corners[4];
        for (int j = 0; j < 4; ++j) {
            double p[4];
            for (int i = 0; i < 4; ++i)
                p[i] = terrain->heights[((iz + j - 1) & 255) * TV_MAP_SIZE + ((ix + i - 1) & 255)] / 32.0;
            rows[j] = cubic(p[0], p[1], p[2], p[3], fx);
            if (j == 1 || j == 2) { corners[(j - 1) * 2] = p[1]; corners[(j - 1) * 2 + 1] = p[2]; }
        }
        double low = fmin(fmin(corners[0], corners[1]), fmin(corners[2], corners[3]));
        double high = fmax(fmax(corners[0], corners[1]), fmax(corners[2], corners[3]));
        double value = fmax(low, fmin(high, cubic(rows[0], rows[1], rows[2], rows[3], fz)));
        if (!natural[terrain->tiles[iz * TV_MAP_SIZE + ix]]) {
            /* Constructed ground keeps the original surface: the same
               two-triangle facet shape the unrounded terrain renders and
               collides with. */
            if (fx + fz <= 1.0)
                value = corners[0] + fx * (corners[1] - corners[0])
                    + fz * (corners[2] - corners[0]);
            else
                value = corners[3] + (1.0 - fz) * (corners[1] - corners[3])
                    + (1.0 - fx) * (corners[2] - corners[3]);
        }
        heights[(size_t)z * size + x] = (float)value;
    }
    terrain->smooth_heights = heights;
    terrain->smooth_enabled = 1;
    return 1;
}

static int read_resource(const char *path, const TvPod *pod, const char *name,
                         unsigned char *out, size_t size)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    if (entry == NULL || entry->size != size) {
        fprintf(stderr, "Missing resource or invalid size: %s\n", name);
        return 0;
    }
    if (!tv_pod_read_entry(path, entry, out, size)) {
        fprintf(stderr, "Cannot read resource: %s\n", name);
        return 0;
    }
    return 1;
}

static int read_texture(const char *path, const TvPod *pod, const char *name,
                        unsigned char *out, unsigned char **native)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    unsigned char *source;
    size_t x, y;
    if (entry == NULL || (entry->size != 4096 && entry->size != 65536)) {
        fprintf(stderr, "Missing texture or unsupported size: %s\n", name);
        return 0;
    }
    if (entry->size == 4096) return read_resource(path, pod, name, out, 4096);
    source = malloc(entry->size);
    if (source == NULL) {
        fprintf(stderr, "Cannot allocate texture: %s\n", name);
        return 0;
    }
    if (!tv_pod_read_entry(path, entry, source, entry->size)) {
        fprintf(stderr, "Cannot read texture: %s\n", name);
        free(source);
        return 0;
    }
    for (y = 0; y < TV_TILE_SIZE; ++y)
        for (x = 0; x < TV_TILE_SIZE; ++x)
            out[y * TV_TILE_SIZE + x] = source[(y * 4) * 256 + x * 4];
    *native = source;
    return 1;
}

int tv_terrain_load_fog(const char *path, const char *level_name, TvTerrain *terrain)
{
    TvPod pod = {0};
    TextFile level = {0};
    char name[33], line[128];
    size_t i;
    int ok = 0;
    if (!path || !level_name || !terrain) {
        fprintf(stderr, "Invalid fog load arguments\n");
        return 0;
    }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot read POD index: %s\n", path);
        goto done;
    }
    if (!tv_resource_name(name, "LEVELS\\", level_name)
        || !tv_read_text(path, &pod, name, &level)) goto done;
    for (i = 0; i <= 15; ++i) {
        if (!tv_next_line(&level, line, sizeof(line))) {
            fprintf(stderr, "Invalid level descriptor at line %zu\n", i + 1);
            goto done;
        }
    }
    if (!tv_resource_name(name, "FOG\\", line)
        || !read_resource(path, &pod, name, terrain->fog, sizeof(terrain->fog))) goto done;
    terrain->atmosphere.enabled = 1;
    ok = 1;
done:
    free(level.data);
    tv_pod_free(&pod);
    return ok;
}

int tv_terrain_load(const char *path, TvTerrain *terrain)
{
    return tv_terrain_load_level(path, "ARTIC.LVL", terrain);
}

int tv_terrain_load_level(const char *path, const char *level_name, TvTerrain *terrain)
{
    TvPod pod = {0};
    TextFile level = {0}, list = {0};
    char lines[6][64], name[33], *end;
    unsigned long count;
    size_t i;
    int ok = 0;

    if (path == NULL || terrain == NULL) return 0;
    memset(terrain, 0, sizeof(*terrain));
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot read POD index: %s\n", path);
        goto done;
    }
    if (!tv_resource_name(name, "LEVELS\\", level_name)
        || !tv_read_text(path, &pod, name, &level)) goto done;
    for (i = 0; i < 6; ++i) {
        if (!tv_next_line(&level, lines[i], sizeof(lines[i]))) {
            fprintf(stderr, "Invalid level descriptor %s at line %zu\n", level_name, i + 1);
            goto done;
        }
    }
    if (!tv_resource_name(name, "DATA\\", lines[2])
        || !read_resource(path, &pod, name, terrain->heights, sizeof(terrain->heights)))
        goto done;
    if (!tv_resource_name(name, "DATA\\", lines[3])
        || !read_resource(path, &pod, name, terrain->tiles, sizeof(terrain->tiles)))
        goto done;
    if (!tv_resource_name(name, "ART\\", lines[4])
        || !read_resource(path, &pod, name, terrain->palette, sizeof(terrain->palette)))
        goto done;
    if (!tv_resource_name(name, "DATA\\", lines[5]) || !tv_read_text(path, &pod, name, &list))
        goto done;
    if (!tv_next_line(&list, lines[0], sizeof(lines[0])) || lines[0][0] < '0'
        || lines[0][0] > '9') {
        fprintf(stderr, "Invalid texture count\n");
        goto done;
    }
    count = strtoul(lines[0], &end, 10);
    if (*end != '\0' || count == 0 || count > TV_MAX_TEXTURES) {
        fprintf(stderr, "Invalid texture count: %s\n", lines[0]);
        goto done;
    }
    terrain->texture_count = count;
    terrain->textures = malloc(count * TV_TILE_SIZE * TV_TILE_SIZE);
    if (terrain->textures == NULL) {
        fprintf(stderr, "Cannot allocate terrain textures\n");
        goto done;
    }
    for (i = 0; i < count; ++i) {
        if (!tv_next_line(&list, lines[0], sizeof(lines[0]))
            || !tv_resource_name(name, "ART\\", lines[0])) {
            fprintf(stderr, "Invalid texture name at index %zu\n", i);
            goto done;
        }
        strcpy(terrain->texture_names[i], name);
        if (!read_texture(path, &pod, name, terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE,
                          &terrain->texture_sources[i])) goto done;
    }
    for (i = 0; i < sizeof(terrain->tiles); ++i) {
        if (terrain->tiles[i] >= terrain->texture_count) {
            fprintf(stderr, "Invalid tile texture index %u at cell %zu\n", terrain->tiles[i], i);
            goto done;
        }
    }
    ok = 1;
done:
    free(level.data);
    free(list.data);
    tv_pod_free(&pod);
    if (!ok) tv_terrain_free(terrain);
    return ok;
}

void tv_terrain_free(TvTerrain *terrain)
{
    if (terrain != NULL) {
        free(terrain->smooth_heights);
        for (size_t i = 0; i < TV_MAX_TEXTURES; ++i) free(terrain->texture_sources[i]);
        free(terrain->textures);
        memset(terrain, 0, sizeof(*terrain));
    }
}
