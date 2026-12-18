#include "render_readback.h"
#include "../src/TV/ui/hud.c"
#include <stdlib.h>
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
    TvFlightCamera player = {0};
    TvObjectDefinition defs[] = {{.logic = 7}};
    TvObject objects[] = {{.definition = 0, .strength = 1, .x = 1048576}};
    TvObjects object_list = {defs, 1, objects, 1};
    int32_t ids[] = {0};
    TvWaypoint waypoint = {.type = 0, .target_count = 1, .target_ids = ids};
    TvMission mission = {.waypoints = &waypoint, .waypoint_count = 1};
    TvFighter fighter = {.enabled = 1, .x = 1, .y = 2, .z = 0};
    TvAfterburner boost = {0};
    TvPlayerWeapon weapon = {0};
    TvHudState state = {.health = &health, .player = &player, .mission = &mission,
                        .objects = &object_list, .fighters = &fighter, .weapon = &weapon,
                        .afterburner = &boost, .speed = TV_FLIGHT_MIN_SPEED};
    unsigned char a[320 * 240 * 4], b[320 * 240 * 4];
    double x, y, z;
    size_t i, radar_changes = 0, throttle_changes = 0, distance_changes = 0, boss_changes = 0;
    (void)argc;
    player.y = 1;
    {
        double bearing, distance;
        TvHudState tunnel = state;
        tunnel.tunnel_active = 1;
        tunnel.tunnel_exit_y = 4;
        tunnel.tunnel_exit_z = 4;
        CHECK(!strcmp(navigation_target(&tunnel, &bearing, &distance), "EXIT"));
        CHECK(bearing == 0 && distance == 80);
        tunnel.waypoint = mission.waypoint_count;
        CHECK(!strcmp(navigation_target(&tunnel, &bearing, &distance), "EXIT"));
        CHECK(!strcmp(navigation_target(&state, &bearing, &distance), "TGT"));
    }
    {
        /* Same target ID, different actors after the editor starts playtest. */
        TvFlightCamera spawn = {.x = 128, .z = 128};
        TvHudState preview = state;
        preview.player = &spawn;
        double bearing, distance;
        CHECK(navigation_target(&preview, &bearing, &distance) && distance > 2000);
        TvFighter current = {0};
        TvTank tank = {.pose = {.enabled = 1, .x = 128, .z = 131}};
        tv_hud_bind_actors(&preview, &current, &tank);
        CHECK(navigation_target(&preview, &bearing, &distance) && distance == 48 && bearing == 0);
        current = (TvFighter){.enabled = 1, .x = 128, .z = 136};
        tv_hud_bind_actors(&preview, &current, NULL);
        CHECK(navigation_target(&preview, &bearing, &distance) && distance == 128 && bearing == 0);
        tv_hud_bind_actors(&preview, NULL, NULL);
        spawn = (TvFlightCamera){.x = 254, .yaw = 1.5707963267948966};
        CHECK(navigation_target(&preview, &bearing, &distance) && distance == 48 && bearing == 0);
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
        return 1;
    }
    /* A 4:3 target: the HUD's 4:3 region fills it exactly, so the layout
       math maps 1:1 onto the pixel checks below. */
    unsigned char classic[320 * 240 * 4];
    surface = SDL_CreateSurface(320, 240, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    bar = SDL_CreateSurface(320, 64, SDL_PIXELFORMAT_RGBA32);
    CHECK(bar != NULL);
    hud.bar = SDL_CreateTextureFromSurface(renderer, bar);
    CHECK(hud.bar != NULL);
    CHECK(SDL_FillSurfaceRect(bar, NULL, SDL_MapSurfaceRGBA(bar, 255, 255, 255, 255)));
    /* The radar dial is a transparent hole in the real status bar; the radar
       content is drawn under it. */
    {
        SDL_Rect hole = {254, 7, 57, 47};
        CHECK(SDL_FillSurfaceRect(bar, &hole, SDL_MapSurfaceRGBA(bar, 0, 0, 0, 0)));
    }
    hud.nav_texture = SDL_CreateTextureFromSurface(renderer, bar);
    CHECK(hud.nav_texture != NULL);
    hud.nav_model = (TvModel){.scale = 26, .vertices = vertices, .vertex_count = 3,
                              .faces = &face, .face_count = 1};
    hud.bar_width = 320;
    hud.bar_height = 64;
    /* The wide style without the overlay artwork (the macOS case, where the
       relative asset path fails) must stay the original centred status bar:
       no split, no objective panel (bug list 1). */
    hud.wide = 0;
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(tv_render_read_rgba(renderer, NULL, classic, 320 * 4));
    hud.wide = 1;
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(tv_render_read_rgba(renderer, NULL, a, 320 * 4));
    for (i = 0; i < 320 * 240; ++i)
        if (memcmp(a + 4 * i, classic + 4 * i, 4)) {
            fprintf(stderr, "FAIL %s:%d: the wide HUD without artwork is not the original bar\n",
                    __FILE__, __LINE__);
            return 1;
        }
    for (i = 0; i < 256; ++i) {
        hud.palette[3 * i] = (unsigned char)i;
        hud.palette[3 * i + 1] = (unsigned char)i;
        hud.palette[3 * i + 2] = (unsigned char)i;
    }
    CHECK(tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z) && x == 1 && z == 0);
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(tv_render_read_rgba(renderer, NULL, a, 320 * 4));
    fighter.z = 1;
    player.yaw = 1.5707963267948966;
    state.speed = TV_FLIGHT_MAX_SPEED;
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(tv_render_read_rgba(renderer, NULL, b, 320 * 4));
    for (i = 0; i < 320 * 240; ++i) {
        if (memcmp(a + 4 * i, b + 4 * i, 4)) {
            if (i % 320 >= 254 && i / 320 < 54) ++radar_changes;
            if (i % 320 >= 175 && i % 320 < 248 && i / 320 >= 14 && i / 320 <= 17) ++throttle_changes;
            if (i % 320 >= 40 && i % 320 < 72 && i / 320 >= 17 && i / 320 < 22) ++distance_changes;
        }
    }
    CHECK(radar_changes >= 4);
    CHECK(throttle_changes == (HUD_SPLIT - 175) * 3);
    CHECK(distance_changes > 0);
    {
        size_t changed = 0;
        CHECK(tv_hud_draw_fps(renderer, 123));
        CHECK(tv_render_read_rgba(renderer, NULL, a, 320 * 4));
        CHECK(tv_hud_draw_fps(renderer, 456));
        CHECK(tv_render_read_rgba(renderer, NULL, b, 320 * 4));
        for (i = 0; i < 320 * 240; ++i)
            if (memcmp(a + 4 * i, b + 4 * i, 4)) ++changed;
        CHECK(changed > 5);
    }
    /* Powerups appear on the radar while active, and active invincibility /
       invisibility timers draw a bottom-right countdown readout. */
    {
        TvPickup item = {.x = 0, .y = 2, .z = 1.5, .radius = 0.2, .type = 6, .active = 1};
        TvPickups pickup_list = {&item, 1};
        TvHudState pstate = state;
        size_t pickup_radar = 0, timer_pixels = 0;
        pstate.player = &(TvFlightCamera){.y = 1};
        pstate.pickups = &pickup_list;
        pstate.time = 0.25;
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_hud_draw(&hud, renderer, &pstate));
        CHECK(tv_render_read_rgba(renderer, NULL, a, 320 * 4));
        item.active = 0;
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_hud_draw(&hud, renderer, &pstate));
        CHECK(tv_render_read_rgba(renderer, NULL, b, 320 * 4));
        for (i = 0; i < 320 * 240; ++i)
            if (memcmp(a + 4 * i, b + 4 * i, 4) && i % 320 >= 254 && i / 320 < 54)
                ++pickup_radar;
        CHECK(pickup_radar >= 5);
        health.invincibility_time = 15 * TV_GAME_SECOND;
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_hud_draw(&hud, renderer, &pstate));
        CHECK(tv_render_read_rgba(renderer, NULL, a, 320 * 4));
        health.invincibility_time = 0;
        for (i = 0; i < 320 * 240; ++i)
            if (memcmp(a + 4 * i, b + 4 * i, 4) && i % 320 >= 240 && i / 320 >= 180)
                ++timer_pixels;
        CHECK(timer_pixels >= 20);
    }
    /* The original boss gauge: the bar only drops once the parts are gone. */
    waypoint.type = 5;
    waypoint.boss_id = 0;
    ids[0] = -1;
    objects[0].initial_strength = 100;
    objects[0].strength = 100;
    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(tv_render_read_rgba(renderer, NULL, a, 320 * 4));
    objects[0].strength = 50;
    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
    CHECK(tv_hud_draw(&hud, renderer, &state));
    CHECK(tv_render_read_rgba(renderer, NULL, b, 320 * 4));
    for (i = 0; i < 320 * 240; ++i)
        if (memcmp(a + 4 * i, b + 4 * i, 4)) {
            CHECK(i / 320 >= 225 && i / 320 < 235);
            ++boss_changes;
        }
    CHECK(boss_changes > 100);
    /* The "BOSS" label inside the left box must be drawn in lit HUD colour (63),
       not the same dark box colour (8). */
    {
        size_t boss_label_lit = 0;
        for (int py = 228; py < 237; ++py)
            for (int px = 4; px < 31; ++px) {
                const unsigned char *p = a + 4 * (py * 320 + px);
                if (p[0] == hud.palette[63 * 3] && p[1] == hud.palette[63 * 3 + 1]
                    && p[2] == hud.palette[63 * 3 + 2])
                    ++boss_label_lit;
            }
        CHECK(boss_label_lit >= 30);
    }
    CHECK(tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z) && z == 1);
    objects[0].strength = 0;
    CHECK(!tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z));
    ids[0] = -1;
    CHECK(!tv_route_target_position(&waypoint, &object_list, &fighter, NULL, &x, &y, &z));
    if (argc > 1 && !strcmp(argv[1], "--real-data")) {
        /* The real status bar loads from the startup archive and draws. */
        TvHud *real = tv_hud_load("TV/STARTUP.POD", renderer);
        CHECK(real && real->bar && real->nav_texture && real->nav_model.face_count);
        CHECK(tv_hud_draw(real, renderer, &state));
        tv_hud_free(real);
    }
    SDL_DestroyTexture(hud.bar);
    SDL_DestroyTexture(hud.nav_texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    SDL_DestroySurface(bar);
    SDL_Quit();
    return 0;
}
