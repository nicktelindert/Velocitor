#include "../src/hud.c"
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    SDL_Surface *surface, *bar;
    SDL_Renderer *renderer;
    TvHud hud = {0};
    TvModelVertex vertices[] = {{-10, -10, 0}, {0, 10, 0}, {10, -10, 0}};
    TvModelFace face = {.corner_count = 3, .corners = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}}, .textured = 1};
    TvPlayerHealth health = {.shields = 65535};
    TvFlightCamera player = {0, 1, 0, 0, 0, 0};
    TvObjectDefinition defs[] = {{.logic = 7}};
    TvObject objects[] = {{.definition = 0, .strength = 1, .x = 1048576}};
    TvObjects object_list = {defs, 1, objects, 1};
    int32_t ids[] = {0};
    TvWaypoint waypoint = {.type = 0, .target_count = 1, .target_ids = ids};
    TvMission mission = {.waypoints = &waypoint, .waypoint_count = 1};
    TvFighter fighter = {.enabled = 1, .x = 1, .y = 2, .z = 0};
    TvHudState state = {.health = &health, .player = &player, .mission = &mission,
                        .objects = &object_list, .fighters = &fighter, .speed = TV_FLIGHT_MIN_SPEED};
    unsigned char a[320 * 64 * 4], b[320 * 64 * 4];
    double x, y, z;
    size_t i, radar_changes = 0, throttle_changes = 0, distance_changes = 0;
    CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
    surface = SDL_CreateRGBSurfaceWithFormat(0, 320, 64, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    bar = SDL_CreateRGBSurfaceWithFormat(0, 320, 64, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(bar != NULL);
    hud.bar = SDL_CreateTextureFromSurface(renderer, bar);
    CHECK(hud.bar != NULL);
    CHECK(SDL_FillRect(bar, NULL, SDL_MapRGBA(bar->format, 255, 255, 255, 255)) == 0);
    hud.nav_texture = SDL_CreateTextureFromSurface(renderer, bar);
    CHECK(hud.nav_texture != NULL);
    hud.nav_model = (TvModel){.scale = 26, .vertices = vertices, .vertex_count = 3,
                              .faces = &face, .face_count = 1};
    for (i = 0; i < 256; ++i) {
        hud.palette[3 * i] = (unsigned char)i;
        hud.palette[3 * i + 1] = (unsigned char)i;
        hud.palette[3 * i + 2] = (unsigned char)i;
    }
    CHECK(tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z) && x == 1 && z == 0);
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, a, 320 * 4) == 0);
    fighter.z = 1;
    player.yaw = 1.5707963267948966;
    state.speed = TV_FLIGHT_MAX_SPEED;
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, b, 320 * 4) == 0);
    for (i = 0; i < 320 * 64; ++i) {
        if (memcmp(a + 4 * i, b + 4 * i, 4)) {
            if (i % 320 >= 254 && i / 320 < 54) ++radar_changes;
            if (i % 320 >= 175 && i % 320 < 248 && i / 320 >= 12 && i / 320 <= 14) ++throttle_changes;
            if (i % 320 >= 40 && i % 320 < 72 && i / 320 >= 17 && i / 320 < 22) ++distance_changes;
        }
    }
    CHECK(radar_changes >= 4);
    CHECK(throttle_changes == 73 * 3);
    CHECK(distance_changes > 0);
    {
        size_t changed = 0;
        CHECK(tv_hud_draw_fps(renderer, 123));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, a, 320 * 4) == 0);
        CHECK(tv_hud_draw_fps(renderer, 456));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, b, 320 * 4) == 0);
        for (i = 0; i < 320 * 64; ++i)
            if (memcmp(a + 4 * i, b + 4 * i, 4)) ++changed;
        CHECK(changed > 5);
    }
    CHECK(tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z) && z == 1);
    objects[0].strength = 0;
    CHECK(!tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z));
    ids[0] = -1;
    CHECK(!tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z));
    CHECK(fabs(wrap_delta(255.9 - 0.1) + 0.2) < 1e-10);
    {
        size_t local_distance_changes = 0;
        waypoint.type = 4;
        state.tunnel_active = 1;
        state.tunnel_exit_x = 1;
        state.tunnel_exit_z = 20;
        player.z = 0;
        CHECK(tv_hud_draw(&hud, renderer, &state));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, a, 320 * 4) == 0);
        player.z = 8;
        CHECK(tv_hud_draw(&hud, renderer, &state));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, b, 320 * 4) == 0);
        for (i = 0; i < 320 * 64; ++i)
            if (i % 320 >= 40 && i % 320 < 72 && i / 320 >= 17 && i / 320 < 22
                && memcmp(a + 4 * i, b + 4 * i, 4)) ++local_distance_changes;
        CHECK(local_distance_changes > 0);
        state.tunnel_active = 0;
        waypoint.type = 0;
    }
    {
        unsigned char pixel_data[4];
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) == 0);
        CHECK(SDL_RenderClear(renderer) == 0);
        CHECK(nav_marker(&hud, renderer, 320, 0));
        CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){282, 8, 1, 1},
                                   SDL_PIXELFORMAT_RGBA32, pixel_data, 4) == 0);
        CHECK(pixel_data[0] == 138);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) == 0);
        CHECK(SDL_RenderClear(renderer) == 0);
        CHECK(nav_marker(&hud, renderer, 320, 3.141592653589793 / 16 + 0.001));
        CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){282, 8, 1, 1},
                                   SDL_PIXELFORMAT_RGBA32, pixel_data, 4) == 0);
        CHECK(pixel_data[0] == 0);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) == 0);
        CHECK(SDL_RenderClear(renderer) == 0);
        CHECK(nav_marker(&hud, renderer, 320, 1.5707963267948966));
        CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){289, 30, 1, 1},
                                   SDL_PIXELFORMAT_RGBA32, pixel_data, 4) == 0);
        CHECK(pixel_data[0] == 255);
    }
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) {
        TvHud *real = tv_hud_load("TV/STARTUP.POD", renderer);
        size_t changed = 0;
        unsigned char edge[8];
        CHECK(real != NULL && real->nav_model.face_count == 10);
        CHECK(SDL_SetRenderDrawColor(renderer, 255, 0, 255, 255) == 0);
        CHECK(SDL_RenderClear(renderer) == 0);
        CHECK(SDL_RenderCopy(renderer, real->bar, NULL, NULL) == 0);
        CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){0, 0, 2, 1},
                                   SDL_PIXELFORMAT_RGBA32, edge, 8) == 0);
        CHECK(memcmp(edge, edge + 4, 4) == 0);
        CHECK(!(edge[0] == 255 && edge[1] == 0 && edge[2] == 255));
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) == 0);
        CHECK(SDL_RenderClear(renderer) == 0);
        CHECK(nav_marker(real, renderer, 320, 0));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, a, 320 * 4) == 0);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) == 0);
        CHECK(SDL_RenderClear(renderer) == 0);
        CHECK(nav_marker(real, renderer, 320, 1.5707963267948966));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, b, 320 * 4) == 0);
        for (i = 0; i < 320 * 64; ++i)
            if (memcmp(a + 4 * i, b + 4 * i, 4)) ++changed;
        CHECK(changed > 50);
        tv_hud_free(real);
    }
    SDL_DestroyTexture(hud.nav_texture);
    SDL_DestroyTexture(hud.bar);
    SDL_FreeSurface(bar);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
    return 0;
}
