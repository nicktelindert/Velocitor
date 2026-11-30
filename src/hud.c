#include "hud.h"
#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>

enum { HUD_WIDTH = 320, HUD_HEIGHT = 64 };

struct TvHud {
    SDL_Texture *bar;
    unsigned char palette[768];
};

static int read_resource(const char *path, const TvPod *pod, const char *name,
                         unsigned char *data, size_t size)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    if (!entry || entry->size != size || !tv_pod_read_entry(path, entry, data, size)) {
        fprintf(stderr, "Cannot read HUD resource %s from %s\n", name, path);
        return 0;
    }
    return 1;
}

TvHud *tv_hud_load(const char *path, SDL_Renderer *renderer)
{
    TvHud *hud = calloc(1, sizeof(*hud));
    TvPod pod = {0};
    SDL_Surface *surface = NULL;
    unsigned char pixels[HUD_WIDTH * HUD_HEIGHT];
    unsigned char radar[HUD_WIDTH * HUD_HEIGHT] = {0};
    int queue[HUD_WIDTH * HUD_HEIGHT], first = 0, last = 0;
    int x, y;
    if (!hud) {
        fprintf(stderr, "Cannot allocate HUD\n");
        return NULL;
    }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open HUD archive: %s\n", path);
        goto fail;
    }
    if (!read_resource(path, &pod, "ART\\STATBAR.RAW", pixels, sizeof(pixels))
        || !read_resource(path, &pod, "ART\\VGA.ACT", hud->palette, sizeof(hud->palette)))
        goto fail;
    if (pixels[31 * HUD_WIDTH + 282] != 0) {
        fprintf(stderr, "Unexpected HUD radar background\n");
        goto fail;
    }
    queue[last++] = 31 * HUD_WIDTH + 282;
    radar[queue[0]] = 1;
    while (first < last) {
        int pos = queue[first++], px = pos % HUD_WIDTH, py = pos / HUD_WIDTH;
        const int ox[4] = {-1, 1, 0, 0}, oy[4] = {0, 0, -1, 1};
        int direction;
        for (direction = 0; direction < 4; ++direction) {
            int nx = px + ox[direction], ny = py + oy[direction], n;
            if (nx < 254 || nx >= 311 || ny < 7 || ny >= 54) continue;
            n = ny * HUD_WIDTH + nx;
            if (!radar[n] && pixels[n] == 0) {
                radar[n] = 1;
                queue[last++] = n;
            }
        }
    }
    surface = SDL_CreateRGBSurfaceWithFormat(0, HUD_WIDTH, HUD_HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot allocate HUD surface: %s\n", SDL_GetError());
        goto fail;
    }
    for (y = 0; y < HUD_HEIGHT; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < HUD_WIDTH; ++x) {
            unsigned index = radar[y * HUD_WIDTH + x] ? 44 : pixels[y * HUD_WIDTH + x];
            row[4 * x] = hud->palette[index * 3];
            row[4 * x + 1] = hud->palette[index * 3 + 1];
            row[4 * x + 2] = hud->palette[index * 3 + 2];
            row[4 * x + 3] = index ? 255 : 0;
        }
    }
    hud->bar = SDL_CreateTextureFromSurface(renderer, surface);
    if (!hud->bar || SDL_SetTextureBlendMode(hud->bar, SDL_BLENDMODE_BLEND)
        || SDL_SetTextureScaleMode(hud->bar, SDL_ScaleModeNearest)) {
        fprintf(stderr, "Cannot create HUD texture: %s\n", SDL_GetError());
        goto fail;
    }
    SDL_FreeSurface(surface);
    tv_pod_free(&pod);
    return hud;
fail:
    if (surface) SDL_FreeSurface(surface);
    tv_pod_free(&pod);
    tv_hud_free(hud);
    return NULL;
}

int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvPlayerHealth *health)
{
    int width, height, x, length;
    SDL_Rect dst;
    if (SDL_GetRendererOutputSize(renderer, &width, &height)) goto error;
    (void)height;
    dst = (SDL_Rect){0, 0, width, width * HUD_HEIGHT / HUD_WIDTH};
    if (SDL_RenderCopy(renderer, hud->bar, NULL, &dst)) goto error;
    length = health->shields * 73 / 65536;
    for (x = 0; x < length; ++x) {
        unsigned index = 180 + (unsigned)(x * 11 / 73);
        SDL_Rect segment = {(175 + x) * width / HUD_WIDTH, 3 * width / HUD_WIDTH,
                            (176 + x) * width / HUD_WIDTH - (175 + x) * width / HUD_WIDTH,
                            3 * width / HUD_WIDTH};
        if (SDL_SetRenderDrawColor(renderer, hud->palette[index * 3],
                                   hud->palette[index * 3 + 1], hud->palette[index * 3 + 2], 255)
            || SDL_RenderFillRect(renderer, &segment)) goto error;
    }
    return 1;
error:
    fprintf(stderr, "Cannot draw HUD: %s\n", SDL_GetError());
    return 0;
}

void tv_hud_free(TvHud *hud)
{
    if (!hud) return;
    if (hud->bar) SDL_DestroyTexture(hud->bar);
    free(hud);
}
