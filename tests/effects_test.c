#include "../src/effects.c"

#include <stdio.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    SDL_Surface *surface, *image;
    SDL_Renderer *renderer;
    SDL_Texture *textures[3];
    TvEffects effects = {0};
    TvFlightCamera camera = {0, 10, 0, 0, 0, 0};
    TvWeaponImpact impact = {.y = 9, .z = 2, .size = 0.5,
                             .destroyed = 1, .type = TV_IMPACT_GROUND};
    unsigned char pixel[4];
    int i, j;
    CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1024, 768, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    image = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(image != NULL);
    for (i = 0; i < 3; ++i) {
        CHECK(SDL_FillRect(image, NULL, SDL_MapRGBA(image->format,
              i == 0 ? 255 : 0, i == 1 ? 255 : 0, i == 2 ? 255 : 0, 255)) == 0);
        textures[i] = SDL_CreateTextureFromSurface(renderer, image);
        CHECK(textures[i] != NULL);
        for (j = 0; j < FRAMES; ++j) effects.frames[i][j] = textures[i];
    }
    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) == 0);
    CHECK(SDL_RenderClear(renderer) == 0);
    tv_effects_add(&effects, &impact);
    CHECK(tv_effects_draw(&effects, renderer, &camera));
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 520, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, pixel, 4) == 0);
    CHECK(pixel[1] == 255 && pixel[0] == 0);
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 565, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, pixel, 4) == 0);
    CHECK(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0);
    tv_effects_step(&effects, 1.0);
    CHECK(effects.explosions[0].active);
    tv_effects_step(&effects, 0.5);
    CHECK(!effects.explosions[0].active);
    impact.y = 10; impact.type = TV_IMPACT_AIR;
    tv_effects_add(&effects, &impact);
    CHECK(SDL_RenderClear(renderer) == 0);
    CHECK(tv_effects_draw(&effects, renderer, &camera));
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 384, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, pixel, 4) == 0);
    CHECK(pixel[0] == 255 && pixel[1] == 0);
    tv_effects_step(&effects, 1);
    CHECK(!effects.explosions[0].active);
    impact.type = TV_IMPACT_HIT;
    tv_effects_add(&effects, &impact);
    tv_effects_step(&effects, 0.5);
    CHECK(!effects.explosions[0].active);
    impact.type = TV_IMPACT_BILLOW;
    tv_effects_add(&effects, &impact);
    CHECK(SDL_RenderClear(renderer) == 0);
    CHECK(tv_effects_draw(&effects, renderer, &camera));
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 384, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, pixel, 4) == 0);
    CHECK(pixel[2] == 255 && pixel[0] == 0);
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) {
        TvTerrain *terrain = calloc(1, sizeof(*terrain));
        TvEffects *original;
        unsigned char *air = malloc(1024 * 768 * 4);
        unsigned char *ground = malloc(1024 * 768 * 4);
        size_t different = 0, p;
        CHECK(terrain != NULL && air != NULL && ground != NULL);
        CHECK(tv_terrain_load("TV/CDROM.POD", terrain));
        original = tv_effects_load("TV/STARTUP.POD", renderer, terrain);
        CHECK(original != NULL);
        impact = (TvWeaponImpact){.y = 10, .z = 2, .size = 0.4,
                                  .destroyed = 1, .type = TV_IMPACT_AIR};
        tv_effects_add(original, &impact);
        tv_effects_step(original, 0.3);
        CHECK(SDL_RenderClear(renderer) == 0 && tv_effects_draw(original, renderer, &camera));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, air, 1024 * 4) == 0);
        tv_effects_step(original, 2);
        impact.type = TV_IMPACT_GROUND;
        impact.y = 9.6;
        tv_effects_add(original, &impact);
        tv_effects_step(original, 0.45);
        CHECK(SDL_RenderClear(renderer) == 0 && tv_effects_draw(original, renderer, &camera));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, ground, 1024 * 4) == 0);
        for (p = 0; p < 1024 * 768; ++p)
            if (memcmp(air + p * 4, ground + p * 4, 4)) ++different;
        CHECK(different > 100);
        tv_effects_free(original);
        tv_terrain_free(terrain);
        free(terrain); free(air); free(ground);
    }
    for (i = 0; i < 3; ++i) SDL_DestroyTexture(textures[i]);
    SDL_FreeSurface(image);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
    return 0;
}
