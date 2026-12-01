#include "model.h"
#include "terrain.h"
#include "texture.h"
#include "text_resource.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int save_image(const char *directory, const char *name, const char *variant,
                       const unsigned char *pixels, int side, const unsigned char palette[768])
{
    char path[1024];
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, side, side, 32, SDL_PIXELFORMAT_RGBA32);
    int ok;
    if (!surface) { fprintf(stderr, "Cannot allocate probe image: %s\n", SDL_GetError()); return 0; }
    for (int y = 0; y < side; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (int x = 0; x < side; ++x) {
            memcpy(row + x * 4, palette + pixels[y * side + x] * 3, 3);
            row[x * 4 + 3] = 255;
        }
    }
    ok = snprintf(path, sizeof(path), "%s/%s-%s.bmp", directory, name, variant) < (int)sizeof(path)
        && !SDL_SaveBMP(surface, path);
    if (!ok) fprintf(stderr, "Cannot save probe image: %s\n", SDL_GetError());
    SDL_FreeSurface(surface);
    return ok;
}

static int export_texture(const char *directory, const char *name, const char *archive, const char *resource,
                           const unsigned char *pixels, int side, const unsigned char palette[768],
                           FILE *manifest)
{
    int terrain = !strncmp(name, "terrain-", 8);
    int output_side = terrain ? 256 : side * 4;
    unsigned char *enhanced;
    if (terrain) {
        TvTerrain *sample = calloc(1, sizeof(*sample));
        if (!sample) { fprintf(stderr, "Cannot allocate terrain probe\n"); return 0; }
        sample->textures = malloc(4096);
        if (!sample->textures) { fprintf(stderr, "Cannot allocate terrain probe pixels\n"); free(sample); return 0; }
        if (side == 256) {
            sample->texture_sources[0] = malloc(65536);
            if (!sample->texture_sources[0]) {
                fprintf(stderr, "Cannot allocate native terrain probe\n"); tv_terrain_free(sample); free(sample); return 0;
            }
            memcpy(sample->texture_sources[0], pixels, 65536);
            for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x)
                sample->textures[y * 64 + x] = pixels[y * 4 * 256 + x * 4];
        } else memcpy(sample->textures, pixels, 4096);
        sample->texture_count = 1;
        memcpy(sample->palette, palette, 768);
        strcpy(sample->texture_names[0], resource);
        enhanced = tv_texture_terrain(sample, 0);
        tv_terrain_free(sample);
        free(sample);
    } else enhanced = tv_texture_enhance(pixels, side, side, palette, 0);
    int ok = enhanced && save_image(directory, name, "original", pixels, side, palette);
    if (ok) {
        char path[1024];
        SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormatFrom(enhanced, output_side, output_side, 32,
                                                                  output_side * 4, SDL_PIXELFORMAT_RGBA32);
        ok = surface && snprintf(path, sizeof(path), "%s/%s-ai.bmp", directory, name) < (int)sizeof(path)
            && !SDL_SaveBMP(surface, path);
        if (!ok) fprintf(stderr, "Cannot save AI probe BMP: %s\n", SDL_GetError());
        SDL_FreeSurface(surface);
    }
    free(enhanced);
    if (ok) ok = fprintf(manifest, "%s\t%s\t%s\t%d\t%d\topaque\n",
                         name, archive, resource, side, output_side) > 0;
    if (!ok) fprintf(stderr, "Cannot export probe texture %s\n", name);
    return ok;
}

static int export_terrain(const char *directory, const TvTerrain *terrain, FILE *manifest)
{
    TvPod pod = {0};
    TextFile level = {0}, list = {0};
    char name[33], line[128];
    int ok = 0, native_exported = 0;
    if (!tv_pod_read("TV/CDROM.POD", &pod)
        || !tv_read_text("TV/CDROM.POD", &pod, "LEVELS\\ARTIC.LVL", &level)) goto done;
    for (int i = 0; i < 6; ++i) {
        if (!tv_next_line(&level, line, sizeof(line))) goto done;
    }
    if (!tv_resource_name(name, "DATA\\", line)
        || !tv_read_text("TV/CDROM.POD", &pod, name, &list)
        || !tv_next_line(&list, line, sizeof(line))) goto done;
    for (size_t i = 0; i < terrain->texture_count; ++i) {
        const TvPodEntry *entry;
        if (!tv_next_line(&list, line, sizeof(line)) || !tv_resource_name(name, "ART\\", line)) goto done;
        entry = tv_pod_find(&pod, name);
        if (!entry) goto done;
        if (i < 2) {
            char label[32];
            snprintf(label, sizeof(label), "terrain-%zu", i + 1);
            if (!export_texture(directory, label, "TV/CDROM.POD", name, terrain->textures + i * 4096,
                                64, terrain->palette, manifest)) goto done;
        }
        if (entry->size == 65536 && !native_exported) {
            unsigned char *pixels = malloc(65536);
            if (!pixels) goto done;
            int exported = tv_pod_read_entry("TV/CDROM.POD", entry, pixels, 65536)
                && export_texture(directory, "terrain-native256", "TV/CDROM.POD", name,
                                  pixels, 256, terrain->palette, manifest);
            free(pixels);
            if (!exported) goto done;
            native_exported = 1;
        }
    }
    ok = 1;
done:
    if (!ok) fprintf(stderr, "Cannot export Arctic texture list\n");
    free(list.data); free(level.data);
    tv_pod_free(&pod);
    return ok;
}

static int export_model(const char *directory, const char *archive, const char *name,
                         const char *category, const unsigned char palette[768], FILE *manifest)
{
    TvPod pod = {0};
    TvModel model = {0};
    char seen[2][17] = {{0}};
    int count = 0, ok = 0;
    if (!tv_pod_read(archive, &pod) || !tv_model_load(archive, &pod, name, &model)) goto done;
    while (count < 2) {
        const TvModelFace *face = NULL;
        double largest = 0;
        const TvPodEntry *entry;
        unsigned char *pixels;
        char resource[33], label[64];
        int side;
        for (size_t i = 0; i < model.face_count; ++i) {
            const TvModelFace *candidate = &model.faces[i];
            double area = 0;
            if (!candidate->textured || candidate->masked || !candidate->texture[0]
                || !strcmp(seen[0], candidate->texture) || !strcmp(seen[1], candidate->texture)) continue;
            for (size_t k = 1; k + 1 < candidate->corner_count; ++k) {
                TvModelVertex a = model.vertices[candidate->corners[0].vertex];
                TvModelVertex b = model.vertices[candidate->corners[k].vertex];
                TvModelVertex c = model.vertices[candidate->corners[k + 1].vertex];
                double bx = (double)b.x - a.x, by = (double)b.y - a.y, bz = (double)b.z - a.z;
                double cx = (double)c.x - a.x, cy = (double)c.y - a.y, cz = (double)c.z - a.z;
                area += hypot(hypot(by * cz - bz * cy, bz * cx - bx * cz), bx * cy - by * cx);
            }
            if (area > largest) { largest = area; face = candidate; }
        }
        if (!face) break;
        if (!tv_resource_name(resource, "ART\\", face->texture)) goto done;
        entry = tv_pod_find(&pod, resource);
        if (!entry || (entry->size != 4096 && entry->size != 65536)) {
            fprintf(stderr, "Missing probe model texture: %s\n", resource); goto done;
        }
        pixels = malloc(entry->size);
        if (!pixels) { fprintf(stderr, "Cannot allocate model probe texture\n"); goto done; }
        side = entry->size == 4096 ? 64 : 256;
        snprintf(label, sizeof(label), "%s-%d", category, count + 1);
        int exported = tv_pod_read_entry(archive, entry, pixels, entry->size)
            && export_texture(directory, label, archive, resource, pixels, side, palette, manifest);
        free(pixels);
        if (!exported) goto done;
        strcpy(seen[count++], face->texture);
    }
    ok = count > 0;
    if (!ok) fprintf(stderr, "No opaque textures found in %s\n", name);
done:
    if (!ok) fprintf(stderr, "Cannot export probe model %s from %s\n", name, archive);
    tv_model_free(&model);
    tv_pod_free(&pod);
    return ok;
}

int main(int argc, char **argv)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    char path[1024];
    FILE *manifest = NULL;
    int ok = 0;
    if (argc != 2 || !terrain) {
        fprintf(stderr, "Usage: %s <existing-output-directory>\n", argv[0]); goto done;
    }
    if (!tv_terrain_load("TV/CDROM.POD", terrain)) goto done;
    if (snprintf(path, sizeof(path), "%s/ai-cache", argv[1]) >= (int)sizeof(path)
        || !tv_texture_init(path) || !tv_texture_authorize() || !tv_texture_select(1)) goto done;
    if (snprintf(path, sizeof(path), "%s/samples.tsv", argv[1]) >= (int)sizeof(path)) goto done;
    manifest = fopen(path, "wb");
    if (!manifest) { fprintf(stderr, "Cannot create probe manifest: %s\n", strerror(errno)); goto done; }
    if (fprintf(manifest, "sample\tarchive\tresource\tinput_side\toutput_side\talpha\n") < 0) {
        fprintf(stderr, "Cannot write probe manifest\n"); goto done;
    }
    if (terrain->texture_count < 2) { fprintf(stderr, "Not enough terrain textures for probe\n"); goto done; }
    if (!export_terrain(argv[1], terrain, manifest)
        || !export_model(argv[1], "TV/CDROM.POD", "COMMLOWA.BIN", "building", terrain->palette, manifest)
        || !export_model(argv[1], "TV/STARTUP.POD", "SHIP.BIN", "aircraft", terrain->palette, manifest)) goto done;
    ok = 1;
done:
    if (manifest && fclose(manifest)) { fprintf(stderr, "Cannot save probe manifest\n"); ok = 0; }
    tv_texture_shutdown();
    tv_terrain_free(terrain); free(terrain);
    return ok ? 0 : 1;
}
