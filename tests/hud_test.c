#include <SDL3/SDL_main.h>
#include "render_readback.h"
#include "../src/TV/ui/hud.c"
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static int snapshot(SDL_Renderer *renderer, const TvHudState *state, unsigned char *pixels, int width)
{
    return SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer)
        && tv_hud_draw(renderer, state)
        && tv_render_read_rgba(renderer, NULL, pixels, width * 4);
}

static size_t differences(const unsigned char *a, const unsigned char *b, int width,
                          SDL_FRect r, float scale)
{
    int x, y;
    size_t count = 0;
    for (y = (int)(r.y * scale); y < (int)((r.y + r.h) * scale); ++y)
        for (x = (int)(r.x * scale); x < (int)((r.x + r.w) * scale); ++x)
            if (memcmp(a + 4 * ((size_t)y * width + x), b + 4 * ((size_t)y * width + x), 4)) ++count;
    return count;
}

static int overlaps(SDL_FRect a, SDL_FRect b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static int check_size(int width, int height, int real_data)
{
    SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer;
    TvHudLayout layout = tv_hud_layout(width, height);
    SDL_FRect panels[] = {layout.vitals, layout.radar, layout.weapon, layout.navigation};
    SDL_FRect center = {layout.width * .4f, layout.height * .3f, layout.width * .2f, layout.height * .4f};
    TvPlayerHealth health = {.shields = 65535};
    TvFlightCamera player = {.y = 1};
    TvObjectDefinition def = {.logic = 7, .description = "Bunker"};
    TvObject object = {.strength = 1, .x = 1048576};
    TvObjects objects = {.definitions = &def, .definition_count = 1, .objects = &object, .object_count = 1};
    int32_t id = 0;
    TvWaypoint waypoint = {.target_ids = &id, .target_count = 1};
    TvMission mission = {.waypoints = &waypoint, .waypoint_count = 1};
    TvFighter fighter = {.enabled = 1, .x = 1, .y = 2};
    TvAfterburner boost = {.fuel = 120};
    TvPlayerWeapon weapon = {0};
    TvHudState state = {.health = &health, .player = &player, .objects = &objects, .mission = &mission,
                        .fighters = &fighter, .afterburner = &boost, .weapon = &weapon};
    unsigned char *a = malloc((size_t)width * height * 4), *b = malloc((size_t)width * height * 4);
    float sx, sy;
    size_t i, j;
    CHECK(surface && a && b);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer);
    for (i = 0; i < 4; ++i) {
        CHECK(panels[i].x >= 0 && panels[i].y >= 0);
        CHECK(panels[i].x + panels[i].w <= layout.width);
        CHECK(panels[i].y + panels[i].h <= layout.height);
        CHECK(!overlaps(panels[i], center));
        for (j = i + 1; j < 4; ++j) CHECK(!overlaps(panels[i], panels[j]));
    }
    CHECK(layout.radar.w == layout.radar.h);
    CHECK(fabs((layout.radar.x + layout.radar.w + 20) * layout.scale - width) < .01);
    CHECK(fabs((layout.weapon.y + layout.weapon.h + 20) * layout.scale - height) < .01);
    CHECK(snapshot(renderer, &state, a, width));
    {
        static const char *codes[] = {"TGT", "TUN", "CHK", "DUN", "XIT", "BOS", "STR"};
        SDL_FRect label = {layout.navigation.x + 24, layout.navigation.y + 49, 196, 10};
        size_t type;
        for (type = 0; type < 9; ++type) {
            const char *expected = type < 7 ? codes[type] : type == 7 ? "---" : "XIT";
            waypoint.type = type < 8 ? (int)type : 0;
            state.tunnel_active = type == 8;
            CHECK(snapshot(renderer, &state, a, width));
            CHECK(SDL_SetRenderDrawColor(renderer, dark.r, dark.g, dark.b, 255));
            CHECK(SDL_RenderClear(renderer));
            CHECK(SDL_SetRenderScale(renderer, layout.scale, layout.scale));
            CHECK(text(renderer, label.x, label.y, 2, expected, green));
            CHECK(SDL_SetRenderScale(renderer, 1, 1));
            CHECK(tv_render_read_rgba(renderer, NULL, b, width * 4));
            CHECK(differences(a, b, width, label, layout.scale) == 0);
        }
        waypoint.type = 0;
        state.tunnel_active = 0;
        CHECK(snapshot(renderer, &state, a, width));
    }
    CHECK(SDL_SetRenderDrawColor(renderer, dark.r, dark.g, dark.b, 255) && SDL_RenderClear(renderer));
    CHECK(SDL_SetRenderScale(renderer, layout.scale, layout.scale));
    CHECK(text(renderer, layout.navigation.x + 24, layout.navigation.y + 76, 2, "DIST 16", green));
    CHECK(SDL_SetRenderScale(renderer, 1, 1));
    CHECK(tv_render_read_rgba(renderer, NULL, b, width * 4));
    CHECK(differences(a, b, width, (SDL_FRect){layout.navigation.x + 24, layout.navigation.y + 76, 180, 10},
                      layout.scale) == 0);
    boost.fuel = 60;
    CHECK(snapshot(renderer, &state, b, width));
    CHECK(differences(a, b, width, layout.vitals, layout.scale) > 20);
    fighter.z = 1; player.yaw = 1.5707963267948966;
    health.shields = 24000; boost.active = 1;
    weapon.selected = TV_GUN_ION; weapon.ion_ammo = 100;
    CHECK(snapshot(renderer, &state, b, width));
    CHECK(differences(a, b, width, layout.vitals, layout.scale) > 100);
    CHECK(differences(a, b, width, layout.weapon, layout.scale) > 30);
    CHECK(differences(a, b, width, layout.navigation, layout.scale) > 5);
    CHECK(differences(a, b, width, layout.radar, layout.scale) > 5);
    CHECK(differences(a, b, width, center, layout.scale) == 0);
    {
        int x, y;
        for (y = (int)(center.y * layout.scale); y < (int)((center.y + center.h) * layout.scale); ++y)
            for (x = (int)(center.x * layout.scale); x < (int)((center.x + center.w) * layout.scale); ++x) {
                size_t p = 4 * ((size_t)y * width + x);
                CHECK(b[p] == 0 && b[p + 1] == 0 && b[p + 2] == 0);
            }
    }
    weapon.ion_ammo = 200;
    CHECK(snapshot(renderer, &state, a, width));
    CHECK(differences(a, b, width, layout.weapon, layout.scale) > 5);
    state.waypoint = mission.waypoint_count;
    CHECK(snapshot(renderer, &state, a, width));
    fighter.z = 2;
    CHECK(snapshot(renderer, &state, b, width));
    CHECK(differences(a, b, width, layout.radar, layout.scale) > 5);
    state.waypoint = 0;
    /* A wrapped target to starboard must light the right edge, not the top. */
    player.yaw = 0; player.x = 255.9; fighter.x = .1; fighter.z = 0;
    CHECK(snapshot(renderer, &state, a, width));
    {
        float cx = layout.radar.x + layout.radar.w / 2, cy = layout.radar.y + layout.radar.h / 2;
        SDL_Rect point = {(int)((cx + layout.radar.w / 2 - 24) * layout.scale), (int)(cy * layout.scale), 1, 1};
        unsigned char pixel[4];
        CHECK(tv_render_read_rgba(renderer, &point, pixel, 4));
        CHECK(pixel[0] == target_red.r && pixel[1] == target_red.g && pixel[2] == target_red.b);
    }
    player.x = 0;
    /* Static mission targets also get a red direction dot outside contact range. */
    def.logic = 0; state.fighters = NULL; object.x = 20 * 1048576;
    CHECK(snapshot(renderer, &state, a, width));
    {
        float cx = layout.radar.x + layout.radar.w / 2, cy = layout.radar.y + layout.radar.h / 2;
        SDL_Rect point = {(int)((cx + layout.radar.w / 2 - 24) * layout.scale), (int)(cy * layout.scale), 1, 1};
        unsigned char pixel[4];
        CHECK(tv_render_read_rgba(renderer, &point, pixel, 4));
        CHECK(pixel[0] == target_red.r && pixel[1] == target_red.g && pixel[2] == target_red.b);
        object.destroyed = 1;
        CHECK(snapshot(renderer, &state, b, width));
        CHECK(tv_render_read_rgba(renderer, &point, pixel, 4));
        CHECK(pixel[0] != target_red.r);
        object.destroyed = 0;
    }
    state.fighters = &fighter; def.logic = 7; object.x = 1048576;
    state.tunnel_active = 1; state.tunnel_exit_x = 1; state.tunnel_exit_z = 20;
    CHECK(snapshot(renderer, &state, a, width));
    player.z = 8;
    CHECK(snapshot(renderer, &state, b, width));
    CHECK(differences(a, b, width, layout.navigation, layout.scale) > 5);
    state.tunnel_active = 0; player.z = 0;
    object.strength = 0;
    CHECK(snapshot(renderer, &state, a, width));
    object.strength = 1;
    CHECK(snapshot(renderer, &state, b, width));
    CHECK(differences(a, b, width, layout.navigation, layout.scale) > 5);
    id = -1;
    CHECK(snapshot(renderer, &state, a, width));
    CHECK(differences(a, b, width, layout.navigation, layout.scale) > 5);
    id = 0;
    CHECK(tv_hud_draw_fps(renderer, 123));
    CHECK(tv_render_read_rgba(renderer, NULL, a, width * 4));
    CHECK(tv_hud_draw_fps(renderer, 456));
    CHECK(tv_render_read_rgba(renderer, NULL, b, width * 4));
    {
        size_t changed = differences(a, b, width, (SDL_FRect){0, layout.height - 35, layout.width, 35}, layout.scale);
        printf("HUD %dx%d: %zu changed FPS pixels\n", width, height, changed);
        CHECK(changed > 5);
    }
    CHECK(differences(a, b, width, layout.navigation, layout.scale) == 0);
    {
        SDL_FRect gauge = {layout.width / 2 - 162, layout.height - 78, 324, 42};
        waypoint.type = 5; waypoint.target_count = 0; waypoint.boss_id = 0;
        object.initial_strength = object.strength = 100;
        CHECK(snapshot(renderer, &state, a, width));
        object.strength = 50;
        CHECK(snapshot(renderer, &state, b, width));
        CHECK(differences(a, b, width, gauge, layout.scale) > 20);
        state.tunnel_active = 1;
        CHECK(snapshot(renderer, &state, a, width));
        CHECK(differences(a, b, width, gauge, layout.scale) > 20);
        state.tunnel_active = 0; waypoint.type = 0; waypoint.target_count = 1;
        object.initial_strength = 0; object.strength = 1;
    }
    CHECK(SDL_SetRenderScale(renderer, 1.25f, 1.5f));
    CHECK(tv_hud_draw(renderer, &state));
    SDL_GetRenderScale(renderer, &sx, &sy);
    CHECK(sx == 1.25f && sy == 1.5f);
    CHECK(tv_hud_draw_fps(renderer, 500));
    SDL_GetRenderScale(renderer, &sx, &sy);
    CHECK(sx == 1.25f && sy == 1.5f);
    CHECK(SDL_SetRenderScale(renderer, 1, 1));
    {
        char count[16];
        count_label(count, sizeof(count), 120); CHECK(!strcmp(count, "120"));
        count_label(count, sizeof(count), 1200); CHECK(!strcmp(count, "1K"));
        count_label(count, sizeof(count), INT32_MAX); CHECK(!strcmp(count, "2.1G"));
    }
    if (real_data) {
        TvMission original = {0};
        TvObjects original_objects = {0};
        CHECK(tv_mission_load("TV/CDROM.POD", "ARTIC.LVL", &original));
        CHECK(tv_objects_load("TV/CDROM.POD", "ARTIC.LVL", &original_objects));
        state.mission = &original; state.objects = &original_objects; state.fighters = NULL;
        for (i = 0; i < original.waypoint_count; ++i) {
            state.waypoint = i;
            CHECK(snapshot(renderer, &state, a, width));
        }
        tv_objects_free(&original_objects);
        tv_mission_free(&original);
    }
    free(a); free(b);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    return 0;
}

int main(int argc, char **argv)
{
    const int sizes[][2] = {{1024, 768}, {1920, 1080}, {1280, 800}, {2560, 1080}, {640, 480}, {3840, 2160}};
    size_t i;
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(fabs(wrap_delta(255.9 - .1) + .2) < 1e-10);
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i)
        CHECK(check_size(sizes[i][0], sizes[i][1], argc > 1 && strcmp(argv[1], "--real-data") == 0) == 0);
    SDL_Quit();
    return 0;
}
