/* Diagnostic: draw the real HUD with a synthetic state and save it as a BMP.
   Usage: hud_shot [out.bmp] */
#include "hud.h"
#include "render_readback.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    int width = 1280, height = 720;
    SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer;
    TvHud *hud;
    TvPlayerHealth health = {.shields = 40000};
    TvFlightCamera player = {0};
    TvObjectDefinition defs[] = {{.logic = 7, .description = "Bunker"},
                                 {.logic = 2, .description = "Tank"}};
    TvObject objects[] = {{.definition = 0, .strength = 1, .x = 3 * 1048576, .y = 1048576},
                          {.definition = 1, .strength = 1, .x = -2 * 1048576, .y = 2097152}};
    TvObjects object_list = {defs, 2, objects, 2};
    int32_t ids[] = {0};
    TvWaypoint waypoint = {.type = 0, .target_count = 1, .target_ids = ids};
    TvMission mission = {.waypoints = &waypoint, .waypoint_count = 1};
    TvFighter fighter = {.enabled = 1, .x = 1.5, .y = 1.2, .z = -1};
    TvTank tank = {{.enabled = 1, .x = -1, .y = 0.5, .z = 1}};
    TvAfterburner boost = {.fuel = 60};
    TvPlayerWeapon weapon = {0};
    TvHudState state = {.health = &health, .player = &player, .mission = &mission,
                        .objects = &object_list, .fighters = &fighter, .tanks = &tank,
                        .weapon = &weapon, .afterburner = &boost,
                        .speed = TV_FLIGHT_MAX_SPEED / 2};
    if (!surface) return 1;
    renderer = SDL_CreateSoftwareRenderer(surface);
    if (!renderer) return 1;
    hud = tv_hud_load("TV/STARTUP.POD", renderer);
    if (!hud) return 1;
    player.y = 1;
    if (!tv_hud_draw(hud, renderer, &state)) return 1;
    if (!tv_render_read_rgba(renderer, NULL, (unsigned char *)surface->pixels, surface->pitch))
        return 1;
    SDL_SaveBMP(surface, argc > 1 ? argv[1] : "build/hud.bmp");
    printf("saved %s\n", argc > 1 ? argv[1] : "build/hud.bmp");
    tv_hud_free(hud);
    return 0;
}
