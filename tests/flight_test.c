#include "flight.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvFlightCamera camera = {0, 5, 255, 0, 0};
    TvFlightDrawItem items[] = {
        {4, 0, 0, 0, 0}, {16, 0, 0, 0, 1}
    };
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    unsigned char pixel[4];
    TvFlightVertex near_quad[] = {
        {-1, -1, 2, 0, 0}, {1, -1, 2, 0, 0},
        {1, 1, 2, 0, 0}, {-1, 1, 2, 0, 0}
    };
    TvFlightVertex far_quad[] = {
        {-2, -2, 4, 0, 0}, {2, -2, 4, 0, 0},
        {2, 2, 4, 0, 0}, {-2, 2, 4, 0, 0}
    };
    size_t i;
    CHECK(terrain != NULL);
    {
        TvFlightCamera player = {0, 5, 0, 0, 0};
        TvFlightCamera view = tv_flight_chase_camera(&player);
        CHECK(fabs(view.z + 0.24) < 1e-10 && fabs(view.y - 5.06) < 1e-10);
        CHECK(player.z == 0 && player.y == 5);
        player.yaw = 1.5707963267948966;
        view = tv_flight_chase_camera(&player);
        CHECK(fabs(view.x + 0.24) < 1e-10 && fabs(view.z) < 1e-10);
    }
    tv_flight_advance(&camera, terrain, 1, 0, 0, 3);
    CHECK(fabs(camera.x) < 1e-8 && fabs(camera.z - 2) < 1e-8);
    tv_flight_advance(&camera, terrain, 1, 1.5707963267948966, 0, 1);
    CHECK(fabs(camera.x - 1) < 1e-8 && fabs(camera.z - 2) < 1e-8);
    tv_flight_advance(&camera, terrain, 1, 0, 2, 0);
    CHECK(camera.pitch == 1);
    terrain->heights[2 * 256 + 1] = 160;
    camera.y = 0;
    tv_flight_advance(&camera, terrain, 1, 0, -3, 0);
    CHECK(camera.pitch == -1 && fabs(camera.y - 5.4) < 1e-8);
    terrain->heights[0] = 0;
    terrain->heights[1] = 32;
    terrain->heights[256] = 64;
    terrain->heights[257] = 128;
    CHECK(fabs(tv_terrain_height(terrain, 0.25, 0.25) - 0.75) < 1e-8);
    CHECK(fabs(tv_terrain_height(terrain, 0.75, 0.75) - 2.75) < 1e-8);
    CHECK(fabs(tv_terrain_height(terrain, 256.25, -255.75) - 0.75) < 1e-8);
    tv_flight_sort_items(items, 2);
    CHECK(items[0].is_object && !items[1].is_object);
    {
        TvFlightDrawItem same_tile[] = {{4, 0, 0, 0, 1}, {4, 0, 0, 0, 0}};
        tv_flight_sort_items(same_tile, 2);
        CHECK(!same_tile[0].is_object && same_tile[1].is_object);
    }
    CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1024, 768, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    camera = (TvFlightCamera){0, 0, 0, 0, 0};
    for (i = 0; i < 2; ++i) {
        SDL_Color color = items[i].is_object
            ? (SDL_Color){255, 0, 0, 255} : (SDL_Color){0, 255, 0, 255};
        CHECK(tv_flight_polygon(renderer, NULL, &camera,
                                items[i].is_object ? far_quad : near_quad, 4, color));
    }
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 384, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, pixel, 4) == 0);
    CHECK(pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
    free(terrain);
    return 0;
}
