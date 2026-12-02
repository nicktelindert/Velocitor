#include <SDL3/SDL_main.h>
#include "render_readback.h"
#include "cinematic.h"
#include "model_render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static void put32(unsigned char *p, uint32_t value)
{
    for (int i = 0; i < 4; ++i) p[i] = (unsigned char)(value >> (i * 8));
}

static int check_model_face_order(SDL_Renderer *renderer, int crossing)
{
    const int cube[8][3] = {{-16,-16,-16},{16,-16,-16},{16,16,-16},{-16,16,-16},
                           {-16,-16,16},{16,-16,16},{16,16,16},{-16,16,16}};
    const int planes[8][3] = {{-16,-16,-12},{16,-16,12},{16,16,12},{-16,16,-12},
                             {-16,-16,0},{16,-16,0},{16,16,0},{-16,16,0}};
    const int (*vertices)[3] = crossing ? planes : cube;
    const int faces[6][4] = {{0,1,2,3},{4,5,6,7},{0,3,7,4},{1,2,6,5},{3,2,6,7},{0,1,5,4}};
    const unsigned char colors[6][3] = {{230,20,20},{20,230,20},{20,20,230},
                                      {230,230,20},{230,20,230},{20,230,230}};
    const TvFlightCamera eyes[] = {
        {.z = -4}, {.z = 4, .yaw = 3.141592653589793},
        {.x = -4, .yaw = 1.5707963267948966}, {.x = 4, .yaw = -1.5707963267948966},
        {.y = 4, .pitch = -1.5707963267948966}, {.y = -4, .pitch = 1.5707963267948966}
    };
    unsigned char header[124] = {0}, data[408] = {0}, pixel[4];
    char path[] = "/tmp/velocitor-face-order-XXXXXX";
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjectDefinition def = {.model = "CUBE.BIN"};
    TvObject obj = {.strength = 1};
    TvObjects objects = {.definitions = &def, .definition_count = 1, .objects = &obj, .object_count = 1};
    TvModelScene *scene;
    int fd = mkstemp(path);
    FILE *file;
    size_t i, k, pos = 116;
    CHECK(terrain && fd >= 0);
    file = fdopen(fd, "wb");
    CHECK(file);
    put32(header, 1);
    memcpy(header + 84, "MODELS\\CUBE.BIN", 15);
    put32(header + 116, sizeof(data)); put32(header + 120, sizeof(header));
    put32(data, 0x14); put32(data + 4, 1); put32(data + 8, 2); put32(data + 16, 8);
    for (i = 0; i < 8; ++i) for (k = 0; k < 3; ++k)
        put32(data + 20 + i * 12 + k * 4, (uint32_t)vertices[i][k]);
    for (i = 0; i < (crossing ? 2 : 6); ++i) {
        memcpy(terrain->palette + (i + 1) * 3, colors[i], 3);
        put32(data + pos, 0x0a); put32(data + pos + 4, (uint32_t)-(int32_t)(i + 1));
        put32(data + pos + 8, 0x19); put32(data + pos + 12, 4);
        for (k = 0; k < 4; ++k) put32(data + pos + 32 + k * 4, faces[i][k]);
        pos += 48;
    }
    CHECK(pos + 4 <= sizeof(data));
    CHECK(fwrite(header, 1, sizeof(header), file) == sizeof(header));
    CHECK(fwrite(data, 1, sizeof(data), file) == sizeof(data));
    CHECK(!fclose(file));
    scene = tv_model_scene_create(path, renderer, terrain, &objects);
    CHECK(!unlink(path) && scene);
    for (int sunlight = 0; sunlight < 2; ++sunlight)
    for (i = 0; i < (crossing ? 4 : 6); ++i) {
        TvFlightCamera eye = eyes[crossing ? i % 2 : i];
        TvFighter pose = {.enabled = 1};
        if (crossing && i >= 2) {
            pose.yaw = 1.5707963267948966;
            eye.x = eye.z; eye.z = 0; eye.yaw += pose.yaw;
        }
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_model_scene_draw_flight_object(scene, renderer, terrain, &objects, 0, &eye, &pose));
        if (crossing) {
            for (int side = 0; side < 2; ++side) {
                CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){448 + side * 128,384,1,1}, pixel, 4));
                CHECK(!memcmp(pixel, colors[side], 3));
            }
        } else {
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512,384,1,1}, pixel, 4));
            CHECK(!memcmp(pixel, colors[i], 3));
        }
        TvOutdoorLight light = {.sky = {1, .9, .8}, .ground = {.6, .5, .4}, .enabled = 1};
        light.sunlight = sunlight * .35;
        eye.light = &light;
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_model_scene_draw_flight_object(scene, renderer, terrain, &objects, 0, &eye, &pose));
        for (int side = 0; side < (crossing ? 2 : 1); ++side) {
            SDL_Rect point = {crossing ? 448 + side * 128 : 512, 384, 1, 1};
            CHECK(tv_render_read_rgba(renderer, &point, pixel, 4));
            for (int c = 0; c < 3; ++c) {
                double gain = (crossing || i < 4 ? .8 : .6) - c * .1;
                double sun = crossing ? (i >= 2 ? 0 : side ? .36 : .576) : (i < 2 ? .36 : 0);
                gain = gain * (1 - light.sunlight) + light.sunlight * sun;
                CHECK(abs(pixel[c] - (int)lround(colors[crossing ? (size_t)side : i][c] * gain)) <= 1);
            }
        }
        if (!crossing) for (int direction = -1; direction <= 1; direction += 2) {
            double pitch = direction * 1.5707963267948966;
            TvOutdoorLight light = {.sky = {1, .9, .8}, .ground = {.6, .5, .4}, .enabled = 1};
            light.sunlight = sunlight * .35;
            TvFlightCamera eye = {.y = -4 * sin(pitch), .z = -4 * cos(pitch), .pitch = pitch, .light = &light};
            TvFighter pose = {.enabled = 1, .pitch = pitch};
            CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
            CHECK(tv_model_scene_draw_flight_object(scene, renderer, terrain, &objects, 0, &eye, &pose));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512,384,1,1}, pixel, 4));
            for (int c = 0; c < 3; ++c) {
                double gain = (direction > 0 ? 1 : .6) - c * .1;
                gain = gain * (1 - light.sunlight) + light.sunlight * (direction > 0 ? .8 : 0);
                CHECK(abs(pixel[c] - (int)lround(colors[0][c] * gain)) <= 1);
            }
        }
    }
    tv_model_scene_free(scene);
    free(terrain);
    return 0;
}

static int check_render(int vulkan)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvMission mission = {0};
    TvObjects objects = {0};
    TvCinematic cinema;
    TvFlightCamera ship;
    TvModelScene *models;
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    SDL_Window *window = NULL;
    const TvWaypoint *goal;
    int test;
    CHECK(terrain && tv_terrain_load("TV/CDROM.POD", terrain));
    CHECK(tv_mission_load("TV/CDROM.POD", "ARTIC.LVL", &mission));
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    surface = SDL_CreateSurface(1024, 768, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface);
    if (vulkan) {
        CHECK(SDL_SetHintWithPriority("SDL_GPU_DRIVER", "vulkan", SDL_HINT_OVERRIDE));
        CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "gpu", SDL_HINT_OVERRIDE));
        window = SDL_CreateWindow("Cinematic regression", 1024, 768, SDL_WINDOW_HIDDEN);
        CHECK(window);
        renderer = SDL_CreateRenderer(window, "gpu");
        CHECK(renderer && !strcmp(SDL_GetRendererName(renderer), "gpu"));
    } else renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer);
    CHECK(check_model_face_order(renderer, 0) == 0);
    CHECK(check_model_face_order(renderer, 1) == 0);
    models = tv_model_scene_create("TV/STARTUP.POD", renderer, terrain, &objects);
    CHECK(models && tv_model_scene_load_player(models, "TV/STARTUP.POD", renderer, terrain));
    CHECK(tv_model_scene_load_departure(models, "TV/STARTUP.POD", renderer, terrain));
    {
        const char *names[] = {"GLOBE.BIN", "SHIP.BIN", "GLOBE.BIN"};
        uint64_t globe_hash = 0;
        const unsigned char *pixels = surface->pixels;
        for (size_t t = 0; t < 3; ++t) {
            size_t colored = 0;
            uint64_t hash = UINT64_C(14695981039346656037);
            CHECK(tv_model_scene_load_briefing(models, "TV/STARTUP.POD", "TV/CDROM.POD",
                                               renderer, terrain, names[t], "MARK32.RAW"));
            CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
            CHECK(tv_model_scene_draw_briefing(models, renderer, terrain, 1024, 768, 2));
            CHECK(tv_render_read_rgba(renderer, NULL, surface->pixels, surface->pitch));
            for (size_t i = 0; i < 1024 * 768; ++i) {
                if (pixels[4 * i] || pixels[4 * i + 1] || pixels[4 * i + 2]) ++colored;
                for (int c = 0; c < 3; ++c) hash = (hash ^ pixels[4 * i + c]) * UINT64_C(1099511628211);
            }
            CHECK(colored > 5000);
            if (!t) globe_hash = hash;
            else CHECK((hash == globe_hash) == (t == 2));
        }
    }
    {
        const char *names[] = {"ALIENSH.BIN", "STROID.BIN"};
        const char *textures[] = {"ALSHPTXT.RAW", "MARK32.RAW"};
        for (size_t t = 0; t < 2; ++t) {
            CHECK(tv_model_scene_load_briefing(models, "TV/STARTUP.POD", "TV/CDROM.POD",
                                               renderer, terrain, names[t], textures[t]));
            CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
            CHECK(tv_model_scene_draw_briefing(models, renderer, terrain, 1024, 768, 2));
            CHECK(tv_render_read_rgba(renderer, NULL, surface->pixels, surface->pitch));
            size_t colored = 0;
            const unsigned char *pixels = surface->pixels;
            for (size_t i = 0; i < 1024 * 768; ++i)
                colored += pixels[4 * i] || pixels[4 * i + 1] || pixels[4 * i + 2];
            CHECK(colored > 100);
        }
    }
    goal = &mission.waypoints[mission.waypoint_count - 1];
    CHECK(goal->type == 3);
    for (test = 0; test < 5; ++test) {
        size_t i, colored = 0;
        unsigned char *pixels = surface->pixels;
        ship = tv_flight_spawn(&mission, terrain);
        ship.x = tv_world_to_map(goal->x);
        ship.z = tv_world_to_map(goal->z);
        ship.y = tv_terrain_height(terrain, ship.x, ship.z) + .5;
        if (test == 0) {
            tv_cinematic_arrive(&cinema, &ship, terrain);
            tv_cinematic_step(&cinema, &ship, terrain, 3.2 * TV_GAME_SECOND);
        } else {
            tv_cinematic_depart(&cinema, &ship, .5, terrain);
            tv_cinematic_step(&cinema, &ship, terrain, (test - 1) * 2 * TV_GAME_SECOND);
        }
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_model_scene_draw_player(models, renderer, terrain, &ship, &cinema.eye));
        CHECK(tv_render_read_rgba(renderer, NULL, pixels, surface->pitch));
        for (i = 0; i < 1024 * 768; ++i)
            if (pixels[4 * i] || pixels[4 * i + 1] || pixels[4 * i + 2]) ++colored;
        CHECK(colored > 500);
    }
    {
        size_t i, colored = 0;
        unsigned char *pixels = surface->pixels;
        TvFlightCamera eye = {.x = tv_world_to_map(goal->x), .z = tv_world_to_map(goal->z),
                               .pitch = -1.5707963267948966, .near_clip = .002};
        eye.y = tv_terrain_height(terrain, eye.x, eye.z) + 1;
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_model_scene_draw_departure(models, renderer, terrain, goal, &eye));
        CHECK(tv_render_read_rgba(renderer, NULL, pixels, surface->pitch));
        for (i = 0; i < 1024 * 768; ++i)
            if (pixels[4 * i] || pixels[4 * i + 1] || pixels[4 * i + 2]) ++colored;
        CHECK(colored > 1000);
    }
    tv_model_scene_free(models);
    SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_DestroySurface(surface);
    SDL_Quit();
    tv_mission_free(&mission);
    tv_terrain_free(terrain);
    free(terrain);
    return 0;
}

int main(int argc, char **argv)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvFlightCamera ship = {.x = 10, .y = .5, .z = 20, .yaw = .3,
                            .pitch = -.2, .roll = .7, .width = 1920, .height = 1080};
    TvFlightCamera spawn = ship, frozen, previous;
    TvCinematic cinema;
    unsigned blast = 0, jump = 0;
    int i;
    CHECK(terrain);
    tv_cinematic_arrive(&cinema, &ship, terrain);
    CHECK(cinema.phase == TV_CINEMATIC_ARRIVAL && cinema.ship_visible);
    CHECK(cinema.eye.x == ship.x && cinema.eye.z == ship.z);
    CHECK(cinema.eye.y == 4 && cinema.eye.pitch < -1.57 && cinema.eye.near_clip == .002);
    CHECK(!tv_cinematic_step(&cinema, &ship, terrain, TV_GAME_SECOND));
    CHECK(fabs(cinema.eye.y - 3) < 1e-10);
    CHECK(fabs(cinema.eye.yaw - 1.5707963267948966) < 1e-10);
    CHECK(ship.x == spawn.x && ship.y == spawn.y && ship.z == spawn.z && ship.roll == spawn.roll);
    CHECK(!tv_cinematic_step(&cinema, &ship, terrain, 2.4 * TV_GAME_SECOND));
    CHECK(cinema.phase == TV_CINEMATIC_ARRIVAL);
    tv_cinematic_step(&cinema, &ship, terrain, .05 * TV_GAME_SECOND);
    CHECK(cinema.phase == TV_CINEMATIC_FLIGHT);
    tv_cinematic_arrive(&cinema, &ship, terrain);
    tv_cinematic_skip(&cinema);
    CHECK(cinema.phase == TV_CINEMATIC_FLIGHT && !cinema.ship_visible);
    tv_cinematic_depart(&cinema, &ship, .5, terrain);
    CHECK(ship.roll == 0 && ship.pitch == 0 && cinema.ship_visible);
    CHECK(fabs(hypot(cinema.eye.x - ship.x, cinema.eye.z - ship.z) - .125) < 1e-10);
    for (i = 0; i < 1321; ++i) {
        unsigned events;
        if (i == 960) frozen = cinema.eye;
        previous = cinema.eye;
        events = tv_cinematic_step(&cinema, &ship, terrain, TV_GAME_SECOND / 120);
        blast += !!(events & TV_CINEMATIC_BLAST);
        jump += !!(events & TV_CINEMATIC_JUMP);
        CHECK(cinema.eye.width == 1920 && cinema.eye.height == 1080);
        CHECK(cinema.eye.y >= tv_terrain_height(terrain, cinema.eye.x, cinema.eye.z) + 1.0 / 16);
        if (i > 961) {
            CHECK(cinema.eye.x == frozen.x && cinema.eye.y == frozen.y && cinema.eye.z == frozen.z);
            if (i > 1021 && cinema.phase == TV_CINEMATIC_DEPARTURE) CHECK(cinema.eye.yaw > previous.yaw);
        }
        if (i == 1021) CHECK(cinema.flash > 0);
        if (i == 1081) CHECK(!cinema.ship_visible);
    }
    CHECK(blast == 1 && jump == 1);
    CHECK(ship.y > 10 && ship.pitch > 1.54);
    CHECK(cinema.phase == TV_CINEMATIC_COMPLETE && !cinema.ship_visible);
    CHECK(tv_cinematic_step(&cinema, &ship, terrain, 10) == 0);
    tv_cinematic_depart(&cinema, &ship, 1, terrain);
    tv_cinematic_skip(&cinema);
    CHECK(cinema.phase == TV_CINEMATIC_COMPLETE);
    free(terrain);
    if (argc > 1) CHECK(check_render(!strcmp(argv[1], "--vulkan")) == 0);
    return 0;
}
