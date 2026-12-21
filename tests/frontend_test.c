#include <SDL3/SDL_main.h>
#include "render_readback.h"
#include "frontend.h"
#include "flight.h"
#include "hud.h"
#include "test_pilot.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

static TvFrontendAction key(TvFrontend *f, SDL_Keycode code)
{
    SDL_Event event;
    TvFrontendAction action;
    SDL_zero(event);
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = code;
    action = tv_frontend_event(f, &event, 1280, 720);
    event.type = SDL_EVENT_KEY_UP;
    tv_frontend_event(f, &event, 1280, 720);
    return action;
}

static void text_input(TvFrontend *f, const char *text)
{
    SDL_Event event = {.type = SDL_EVENT_TEXT_INPUT};
    event.text.text = text;
    tv_frontend_event(f, &event, 1280, 720);
}

static int automated_pilot_tests(void)
{
    TvObjectDefinition defs[2] = {{.attributes = {1}}, {.attributes = {1}}};
    TvObject objects[2] = {{.definition = 0}, {.definition = 1}};
    TvObjects scene = {.definitions = defs, .definition_count = 2,
                       .objects = objects, .object_count = 2};
    TvFrontend f;
    SDL_Keycode code;
    tv_frontend_init(&f, &scene);
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_UNKNOWN);
    f.time = 1.1;
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_SPACE);
    key(&f, SDLK_SPACE);
    CHECK(f.screen == TV_FRONT_LOGO);
    f.time = 2.1;
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_SPACE);
    key(&f, SDLK_SPACE);
    CHECK(f.screen == TV_FRONT_TITLE);
    f.time = 2.1;
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_SPACE);
    key(&f, SDLK_SPACE);
    CHECK(f.screen == TV_FRONT_MAIN);
    f.time = 2.1;
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_SPACE);
    key(&f, SDLK_SPACE);
    CHECK(f.screen == TV_FRONT_PLAY);
    f.time = 2.1;
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_SPACE);
    key(&f, SDLK_SPACE);
    CHECK(f.screen == TV_FRONT_EPISODES);
    f.time = 2.1;
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_DOWN);
    key(&f, code);
    CHECK(f.selection == 1);
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_DIFFICULTY && f.draft.episode == 1);
    f.time = 2.1;
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_PILOT && f.selection == 0);
    f.time = 2.1;
    text_input(&f, "TestPilot");
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_RETURN);
    key(&f, code);
    CHECK(f.selection == 1 && tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_UNKNOWN);
    f.time = 4.1;
    text_input(&f, "Velocitor");
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_RETURN);
    CHECK(key(&f, code) == TV_FRONT_NEW_GAME);
    CHECK(f.screen == TV_FRONT_STORY && !strcmp(f.profile.name, "TestPilot")
          && !strcmp(f.profile.callsign, "Velocitor"));
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_UNKNOWN);
    f.time = 5.1;
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_BRIEFING);
    f.time = 5.1;
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_TACTICAL && f.report_object == 0);
    f.time = 5.1;
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_TACTICAL && f.report_object == 1 && f.time == 0);
    CHECK(tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_UNKNOWN);
    f.time = 5.1;
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_SPACE && key(&f, code) == TV_FRONT_RESUME);
    CHECK(f.screen == TV_FRONT_FLIGHT && tv_test_pilot_frontend_key(&f, 1, 0) == SDLK_UNKNOWN);
    f.has_next = 1;
    tv_frontend_complete(&f, (TvDebrief){0});
    f.time = 5.1;
    code = tv_test_pilot_frontend_key(&f, 1, 0);
    CHECK(code == SDLK_SPACE && key(&f, code) == TV_FRONT_NEXT_LEVEL);
    f.has_next = 0;
    f.closing = "Closing";
    tv_frontend_complete(&f, (TvDebrief){0});
    CHECK(f.screen == TV_FRONT_DEBRIEF);
    f.time = 5.1;
    code = tv_test_pilot_frontend_key(&f, 1, 1);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_CLOSING);
    f.time = 5.1;
    code = tv_test_pilot_frontend_key(&f, 1, 1);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_MISSION_COMPLETE);
    f.time = 1.1;
    code = tv_test_pilot_frontend_key(&f, 1, 1);
    CHECK(code == SDLK_SPACE);
    key(&f, code);
    CHECK(f.screen == TV_FRONT_END_MOVIE && tv_test_pilot_frontend_key(&f, 1, 1) == SDLK_UNKNOWN);
    tv_frontend_movie_done(&f);
    f.time = 10;
    CHECK(f.screen == TV_FRONT_MAIN && tv_test_pilot_frontend_key(&f, 1, 1) == SDLK_UNKNOWN);
    f.screen = TV_FRONT_PLAY;
    CHECK(tv_test_pilot_frontend_key(&f, 1, 1) == SDLK_UNKNOWN);
    f.screen = TV_FRONT_OUTRO;
    CHECK(tv_test_pilot_frontend_key(&f, 1, 1) == SDLK_UNKNOWN);
    return 0;
}

static int pilot_setup_tests(void)
{
    TvObjects objects = {0};
    TvFrontend f;
    tv_frontend_init(&f, &objects);
    f.screen = TV_FRONT_PLAY; f.has_game = 1;
    f.profile = (TvPilotProfile){.episode = 1, .difficulty = TV_DIFFICULTY_HARD,
        .name = "Active", .callsign = "Keep"};
    key(&f, SDLK_RETURN); key(&f, SDLK_Y);
    CHECK(f.screen == TV_FRONT_EPISODES && f.has_game);
    key(&f, SDLK_UP);
    CHECK(f.selection == 3);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_CUSTOM_EPISODES);
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_EPISODES && f.selection == 3);
    key(&f, SDLK_UP);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_DIFFICULTY && f.draft.episode == 2 && f.selection == 1);
    key(&f, SDLK_DOWN); key(&f, SDLK_DOWN); key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_PILOT && f.draft.difficulty == TV_DIFFICULTY_TERMINAL);
    for (int n = 0; n < 9; ++n) key(&f, SDLK_BACKSPACE);
    text_input(&f, "123456789012");
    CHECK(!strcmp(f.draft.name, "123456789"));
    key(&f, SDLK_BACKSPACE); text_input(&f, "X");
    CHECK(!strcmp(f.draft.name, "12345678X"));
    text_input(&f, "\xc3\xa9");
    CHECK(f.input_error && !strcmp(f.draft.name, "12345678X"));
    text_input(&f, "[");
    CHECK(f.input_error);
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_DIFFICULTY && f.selection == 3);
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_EPISODES && f.selection == 2);
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_PLAY && f.has_game && f.profile.episode == 1
        && f.profile.difficulty == TV_DIFFICULTY_HARD && !strcmp(f.profile.name, "Active"));
    key(&f, SDLK_DOWN);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_RESUME);
    tv_frontend_return(&f); key(&f, SDLK_Y);
    key(&f, SDLK_RETURN); key(&f, SDLK_UP); key(&f, SDLK_RETURN); key(&f, SDLK_Y);
    key(&f, SDLK_DOWN); key(&f, SDLK_RETURN);
    key(&f, SDLK_UP); key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_PILOT && f.draft.difficulty == TV_DIFFICULTY_EASY);
    for (int n = 0; n < 9; ++n) key(&f, SDLK_BACKSPACE);
    text_input(&f, "Jane"); key(&f, SDLK_SPACE);
    CHECK(f.selection == 0);
    text_input(&f, " Doe");
    key(&f, SDLK_TAB);
    for (int n = 0; n < 9; ++n) key(&f, SDLK_BACKSPACE);
    text_input(&f, "Ace_One");
    SDL_FRect b = tv_frontend_button(1280, 720, 0, 2);
    SDL_Event event = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN};
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = b.x + b.w / 2; event.button.y = b.y + b.h / 2;
    CHECK(tv_frontend_event(&f, &event, 1280, 720) == TV_FRONT_NONE && f.selection == 0);
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    tv_frontend_event(&f, &event, 1280, 720);
    key(&f, SDLK_RETURN);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NEW_GAME);
    CHECK(f.profile.episode == 1 && f.profile.difficulty == TV_DIFFICULTY_EASY
        && !strcmp(f.profile.name, "Jane Doe") && !strcmp(f.profile.callsign, "Ace_One"));
    return 0;
}

static int state_tests(void)
{
    CHECK(!automated_pilot_tests());
    CHECK(!pilot_setup_tests());
    TvObjectDefinition defs[3] = {{.attributes = {1}}, {0}, {.attributes = {1}}};
    TvObject objects[4] = {{.definition = 1}, {.definition = 0},
                           {.definition = 0}, {.definition = 2}};
    TvObjects scene = {.definitions = defs, .definition_count = 3, .objects = objects, .object_count = 4};
    TvFrontend f;
    SDL_Event event;
    SDL_zero(event);
    event.type = SDL_EVENT_KEY_DOWN;
    tv_frontend_init(&f, &scene);
    CHECK(f.screen == TV_FRONT_PUBLISHER && !f.has_game);
    tv_frontend_step(&f, 1.99 * TV_GAME_SECOND);
    CHECK(f.screen == TV_FRONT_PUBLISHER);
    tv_frontend_step(&f, .02 * TV_GAME_SECOND);
    CHECK(f.screen == TV_FRONT_LOGO);
    tv_frontend_init(&f, &scene);
    event.key.key = SDLK_SPACE;
    tv_frontend_event(&f, &event, 1280, 720);
    CHECK(f.screen == TV_FRONT_LOGO);
    tv_frontend_event(&f, &event, 1280, 720);
    CHECK(f.screen == TV_FRONT_LOGO);
    event.key.repeat = 1;
    tv_frontend_event(&f, &event, 1280, 720);
    CHECK(f.screen == TV_FRONT_LOGO);
    event.type = SDL_EVENT_KEY_UP;
    tv_frontend_event(&f, &event, 1280, 720);
    tv_frontend_step(&f, 2 * TV_GAME_SECOND);
    CHECK(f.screen == TV_FRONT_TITLE);
    tv_frontend_step(&f, 4 * TV_GAME_SECOND);
    CHECK(f.screen == TV_FRONT_MAIN);
    key(&f, SDLK_UP);
    CHECK(f.selection == 5);
    key(&f, SDLK_DOWN);
    CHECK(!f.selection);
    key(&f, SDLK_UP);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_QUIT);
    key(&f, SDLK_N);
    CHECK(!f.selection);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_PLAY && !f.selection);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_EPISODES && !f.has_game);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_DIFFICULTY && f.selection == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_PILOT);
    key(&f, SDLK_RETURN);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NEW_GAME);
    CHECK(!strcmp(f.profile.name, "John Doe") && !strcmp(f.profile.callsign, "Ice Man"));
    CHECK(f.has_game && f.screen == TV_FRONT_STORY);
    key(&f, SDLK_SPACE);
    CHECK(f.screen == TV_FRONT_BRIEFING);
    key(&f, SDLK_SPACE);
    CHECK(f.screen == TV_FRONT_TACTICAL && f.report_object == 1);
    CHECK(tv_frontend_step(&f, 8.1 * TV_GAME_SECOND) == TV_FRONT_NONE);
    CHECK(f.report_object == 3 && f.screen == TV_FRONT_TACTICAL);
    CHECK(key(&f, SDLK_SPACE) == TV_FRONT_RESUME && f.screen == TV_FRONT_FLIGHT);
    tv_frontend_return(&f);
    CHECK(f.selection == 1);
    CHECK(key(&f, SDLK_N) == TV_FRONT_RESUME);
    tv_frontend_return(&f);
    key(&f, SDLK_Y);
    CHECK(f.screen == TV_FRONT_MAIN && f.has_game);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_PLAY && f.selection == 1);
    key(&f, SDLK_UP);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_RESTART && f.selection == 1);
    key(&f, SDLK_N);
    CHECK(f.screen == TV_FRONT_PLAY && f.selection == 1);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_FLIGHT);
    tv_frontend_complete(&f, (TvDebrief){1, 2, 3, 1});
    CHECK(f.screen == TV_FRONT_DEBRIEF && !f.has_game && f.debrief.ground == 2);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_MISSION_COMPLETE);
    CHECK(tv_frontend_step(&f, 1.99 * TV_GAME_SECOND) == TV_FRONT_NONE);
    CHECK(f.screen == TV_FRONT_MISSION_COMPLETE);
    tv_frontend_step(&f, .02 * TV_GAME_SECOND);
    CHECK(f.screen == TV_FRONT_END_MOVIE);
    CHECK(tv_frontend_step(&f, 0) == TV_FRONT_PLAY_MOVIE);
    CHECK(tv_frontend_movie_done(&f) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN);
    key(&f, SDLK_DOWN);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_OPTIONS);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && !f.sound_volume);
    key(&f, SDLK_DOWN);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && !f.music_volume);
    key(&f, SDLK_DOWN);
    CHECK(f.resolution_width == 0 && f.resolution_height == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS
          && f.resolution_width == 1280 && f.resolution_height == 720);
    CHECK(key(&f, SDLK_LEFT) == TV_FRONT_SETTINGS
          && f.resolution_width == 0 && f.resolution_height == 0);
    key(&f, SDLK_DOWN);
    CHECK(f.texture_mode == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.texture_mode == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.texture_mode == 2);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.texture_mode == 0);
    key(&f, SDLK_DOWN);
    CHECK(f.ui_mode == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.ui_mode == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.ui_mode == 0);
    key(&f, SDLK_DOWN);
    CHECK(f.hud_mode == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.hud_mode == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.hud_mode == 1);
    key(&f, SDLK_DOWN);
    CHECK(f.draw_distance == 10);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.draw_distance == 16);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.draw_distance == 24);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.draw_distance == 32);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.draw_distance == 8);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.draw_distance == 10);
    key(&f, SDLK_DOWN);
    /* The filter levels: MSAA cycles 8 -> 1 -> 2 -> 4 -> 8, the anisotropic
       filtering (opt-in, default 0) 0 -> 2 -> 4 -> 8 -> 16 -> 0. */
    CHECK(f.filter_msaa == 8);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_msaa == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_msaa == 2);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_msaa == 4);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_msaa == 8);
    key(&f, SDLK_DOWN);
    CHECK(f.filter_anisotropy == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_anisotropy == 2);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_anisotropy == 4);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_anisotropy == 8);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_anisotropy == 16);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.filter_anisotropy == 0);
    key(&f, SDLK_DOWN);
    CHECK(f.raytracing_mode == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.raytracing_mode == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.raytracing_mode == 2);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.raytracing_mode == 0);
    key(&f, SDLK_DOWN);
    CHECK(f.vsync == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.vsync == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.vsync == 1);
    key(&f, SDLK_DOWN);
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_CONTROLS && f.controls_editable == 1 && f.controls_tab == 0);
    /* Rebind Pitch Up (row 0) from UP to I, and verify listening cancels on ESC. */
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.controls_listening == 1);
    CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_NONE && f.controls_listening == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.controls_listening == 1);
    {
        SDL_Event ev = {.type = SDL_EVENT_KEY_DOWN};
        ev.key.key = SDLK_I;
        ev.key.scancode = SDL_SCANCODE_I;
        f.held_key = SDLK_UNKNOWN;
        CHECK(tv_frontend_event(&f, &ev, 1280, 720) == TV_FRONT_SETTINGS);
        f.held_key = SDLK_UNKNOWN;
    }
    CHECK(f.controls_listening == 0 && f.controls.keys[TV_ACT_PITCH_UP] == SDL_SCANCODE_I);
    /* Switch to Controller tab, rebind Fire (row 0) from RT to A, and test trigger LT. */
    key(&f, SDLK_RIGHT);
    CHECK(f.controls_tab == 1 && f.selection == 0);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.controls_listening == 1);
    {
        TvFrontendAction act = TV_FRONT_NONE;
        CHECK(tv_frontend_controls_gamepad_button(&f, SDL_GAMEPAD_BUTTON_SOUTH, &act) == 1);
        CHECK(act == TV_FRONT_SETTINGS && f.controls_listening == 0);
        CHECK(f.controls.pad[TV_ACT_FIRE] == SDL_GAMEPAD_BUTTON_SOUTH);
    }
    /* Toggle Invert Pitch on Controller tab (row TV_PAD_ACTION_COUNT). */
    f.selection = TV_PAD_ACTION_COUNT;
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS && f.controls.invert_pitch == 1);
    /* Verify controls.cfg persistence round-trip. */
    {
        TvControlBindings loaded;
        CHECK(tv_controls_save("/tmp/velocitor_ctrl_test", &f.controls));
        CHECK(tv_controls_load("/tmp/velocitor_ctrl_test", &loaded));
        CHECK(loaded.keys[TV_ACT_PITCH_UP] == SDL_SCANCODE_I);
        CHECK(loaded.pad[TV_ACT_FIRE] == SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(loaded.invert_pitch == 1);
    }
    /* Reset Defaults row restores original bindings. */
    f.selection = TV_PAD_ACTION_COUNT + 1;
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SETTINGS);
    CHECK(f.controls.keys[TV_ACT_PITCH_UP] == SDL_SCANCODE_UP);
    CHECK(f.controls.pad[TV_ACT_FIRE] == TV_PAD_RT);
    CHECK(f.controls.invert_pitch == 0);
    /* ESC returns to Options on Controls row (11). */
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_OPTIONS && f.selection == 11);
    key(&f, SDLK_DOWN);
    key(&f, SDLK_F1);
    CHECK(f.screen == TV_FRONT_CONTROLS && f.controls_parent == TV_FRONT_OPTIONS && f.controls_editable == 0);
    key(&f, SDLK_F1);
    CHECK(f.screen == TV_FRONT_OPTIONS && f.selection == 0);
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_MAIN);
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_QUIT && f.selection == 1);
    CHECK(key(&f, SDLK_N) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN);
    key(&f, SDLK_ESCAPE);
    CHECK(key(&f, SDLK_Y) == TV_FRONT_EXIT);
    f.screen = TV_FRONT_FLIGHT;
    tv_frontend_controls(&f);
    CHECK(f.screen == TV_FRONT_CONTROLS && f.controls_parent == TV_FRONT_FLIGHT);
    CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_RESUME && f.screen == TV_FRONT_FLIGHT);
    tv_frontend_controls(&f);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_RESUME && f.screen == TV_FRONT_FLIGHT);
    tv_frontend_controls(&f);
    CHECK(key(&f, SDLK_F1) == TV_FRONT_RESUME && f.screen == TV_FRONT_FLIGHT);
    f.has_next = 1;
    tv_frontend_complete(&f, (TvDebrief){0});
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NEXT_LEVEL && f.screen == TV_FRONT_DEBRIEF);
    CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_NEXT_LEVEL);
    tv_frontend_begin_level(&f, 0);
    CHECK(f.screen == TV_FRONT_FLIGHT && f.has_game);
    f.story = "STORY"; f.briefing = "BRIEFING";
    tv_frontend_begin_level(&f, 1);
    CHECK(f.screen == TV_FRONT_STORY);
    f.story = "";
    tv_frontend_begin_level(&f, 1);
    CHECK(f.screen == TV_FRONT_BRIEFING);
    f.briefing = "";
    tv_frontend_begin_level(&f, 1);
    CHECK(f.screen == TV_FRONT_FLIGHT);
    f.story = f.briefing = NULL;
    f.screen = TV_FRONT_LEVEL_ERROR; f.has_game = 0;
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN && !f.has_game);
    f.screen = TV_FRONT_LEVEL_ERROR;
    CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN);
    f.has_game = 1;
    tv_frontend_game_over(&f);
    CHECK(f.screen == TV_FRONT_GAME_OVER && !f.has_game);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_RETRY_LEVEL && !f.has_game);
    tv_frontend_game_over(&f);
    key(&f, SDLK_DOWN);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN && !f.has_game);
    tv_frontend_game_over(&f);
    CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN && !f.has_game);
    tv_frontend_init(&f, &scene);
    SDL_zero(event);
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_LEFT;
    tv_frontend_event(&f, &event, 1280, 720);
    CHECK(f.screen == TV_FRONT_LOGO);
    tv_frontend_event(&f, &event, 1280, 720);
    CHECK(f.screen == TV_FRONT_LOGO);
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    tv_frontend_event(&f, &event, 1280, 720);
    tv_frontend_step(&f, 2 * TV_GAME_SECOND);
    CHECK(f.screen == TV_FRONT_TITLE);
    tv_frontend_step(&f, 4 * TV_GAME_SECOND);
    CHECK(f.screen == TV_FRONT_MAIN);
    tv_frontend_free(&f);
    return 0;
}

static int level_selection_tests(void)
{
    TvObjects objects = {0};
    TvVoxEntry entries[] = {{.level_name = "ARTIC.LVL"}, {.level_name = "ARTIC6.LVL"}};
    TvCampaign campaign = {.episodes = {
        {.entries = entries, .entry_count = 2},
        {.entries = entries, .entry_count = 1},
        {.entries = entries, .entry_count = 1}}};
    TvFrontend f;
    tv_frontend_init(&f, &objects);
    f.screen = TV_FRONT_PLAY;
    /* Without game or test_campaign: 0=New Game, 1=Load Game, 2=Back. */
    key(&f, SDLK_DOWN);
    key(&f, SDLK_DOWN);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN);
    f.test_campaign = &campaign;
    key(&f, SDLK_RETURN);
    /* With test_campaign, no game: 0=New Game, 1=Load Game, 2=Level Selection, 3=Back. */
    key(&f, SDLK_DOWN);
    key(&f, SDLK_DOWN);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_LEVELS);
    key(&f, SDLK_LEFT);
    CHECK(f.selected_episode == 2 && f.selected_level == 0);
    key(&f, SDLK_RIGHT);
    key(&f, SDLK_DOWN);
    key(&f, SDLK_LEFT);
    CHECK(f.selected_episode == 0 && f.selected_level == 1);
    key(&f, SDLK_F1);
    CHECK(f.screen == TV_FRONT_CONTROLS);
    key(&f, SDLK_F1);
    CHECK(f.screen == TV_FRONT_LEVELS && f.selection == 1);
    CHECK(campaign.episode == 0 && campaign.level == 0);
    SDL_FRect button = tv_frontend_button(1280, 720, 2, 4);
    SDL_Event event = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN};
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = button.x + button.w / 2;
    event.button.y = button.y + button.h / 2;
    CHECK(tv_frontend_event(&f, &event, 1280, 720) == TV_FRONT_SELECT_LEVEL);
    CHECK(f.screen == TV_FRONT_STORY && f.has_game && f.selected_level == 1);
    f.held_mouse = 0;
    f.screen = TV_FRONT_PLAY;
    /* With game + test_campaign: 0=New, 1=Resume, 2=Save, 3=Load, 4=Level Selection, 5=Back. */
    f.selection = 4;
    key(&f, SDLK_RETURN);
    CHECK(f.screen == TV_FRONT_LEVELS);
    key(&f, SDLK_ESCAPE);
    CHECK(f.screen == TV_FRONT_PLAY && f.has_game);
    return 0;
}

static int save_load_frontend_tests(void)
{
    TvObjects objects = {0};
    TvFrontend f;
    char dir[] = "/tmp/tv_front_save_XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    tv_frontend_init(&f, &objects);
    tv_frontend_set_save_dirs(&f, dir, NULL);
    f.has_game = 1;
    f.screen = TV_FRONT_PLAY;
    f.selection = 2; /* SAVE GAME */
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_SAVE && !f.save_editing);
    key(&f, SDLK_DOWN);
    CHECK(f.selection == 1);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.save_editing);
    text_input(&f, "Test Save");
    CHECK(!strcmp(f.save_description, "Test Save"));
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_SAVE_GAME && f.save_slot == 1 && !f.save_editing);
    /* Write a real save file in slot 1, open LOAD, verify selection & delete prompt. */
    TvSaveState state = {.info = {.occupied = 1, .pilot_name = "Ace", .description = "Test Save",
                                  .vox_file = "share.vox", .planet = 1, .stage = 1},
                         .shields = 65535};
    char path[1024];
    tv_savegame_slot_path(dir, 1, path, sizeof(path));
    CHECK(tv_savegame_write_file(path, &state));
    tv_frontend_open_load(&f, TV_FRONT_FLIGHT);
    CHECK(f.screen == TV_FRONT_LOAD && f.selection == 1 && f.save_slots[1].occupied);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_LOAD_GAME && f.save_slot == 1);
    key(&f, SDLK_DELETE);
    CHECK(f.save_confirm_delete);
    key(&f, SDLK_Y);
    CHECK(!f.save_confirm_delete && !f.save_slots[1].occupied);
    CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_RESUME && f.screen == TV_FRONT_FLIGHT);
    /* Scores/Credits menu flow: Main -> Scores (Top Aces) -> Credits -> Main. */
    f.screen = TV_FRONT_MAIN;
    f.selection = 3;
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_SCORES && f.scores_to_credits);
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_CREDITS);
    CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN);
    /* New #1 high score opens Words of Wisdom -> saves -> Top Aces -> Main. */
    SDL_strlcpy(f.profile.name, "Top Gun", sizeof(f.profile.name));
    SDL_strlcpy(f.profile.callsign, "Maverick", sizeof(f.profile.callsign));
    CHECK(tv_frontend_record_score(&f, 15, 10, 2) == 0 && f.screen == TV_FRONT_WISDOM);
    text_input(&f, "Check six!");
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_SCORES);
    CHECK(!strcmp(f.scores.wisdom, "Check six!") && !strcmp(f.scores.entries[0].callsign, "Maverick"));
    CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN);
    tv_scores_path(dir, path, sizeof(path));
    remove(path);
    rmdir(dir);
    return 0;
}

static void u32(unsigned char *p, uint32_t value)
{
    for (int i = 0; i < 4; ++i) p[i] = (unsigned char)(value >> (i * 8));
}

static int original_startup(char *path)
{
    const char *names[] = {"ART\\VGA.ACT", "ART\\PUBLISH.RAW", "ART\\PUBLISH.ACT",
        "ART\\TRILOGO.RAW", "ART\\TRILOGO.ACT", "ART\\TITLE.RAW",
        "ART\\BRIEF.RAW", "ART\\VEL2.RAW", "ART\\INST.RAW", "ART\\CONTROLS.RAW",
        "ART\\CREDITS.RAW", "ART\\REG1.RAW", "ART\\REG1.ACT", "ART\\REG2.RAW",
        "ART\\REG2.ACT", "ART\\SAVESC.RAW", "ART\\HELP1.RAW", "ART\\HELP2.RAW",
        "ART\\HELP3.RAW", "ART\\HELP4.RAW", "ART\\HELP5.RAW", "ART\\HELP6.RAW",
        "ART\\HELP7.RAW", "STARTUP\\FONT.NDX", "STARTUP\\FONT.BIN"};
    size_t count = sizeof(names) / sizeof(*names);
    TvPod pod = {0};
    unsigned char header[84] = {0}, record[40], pixels[65536];
    uint32_t offset = 84 + (uint32_t)count * 40;
    int fd = mkstemp(path);
    FILE *file = fd >= 0 ? fdopen(fd, "wb") : NULL;
    CHECK(file && tv_pod_read("TV/STARTUP.POD", &pod));
    u32(header, (uint32_t)count);
    CHECK(fwrite(header, 1, sizeof(header), file) == sizeof(header));
    for (size_t i = 0; i < count; ++i) {
        const TvPodEntry *entry = tv_pod_find(&pod, names[i]);
        CHECK(entry && entry->size <= sizeof(pixels));
        memset(record, 0, sizeof(record));
        memcpy(record, names[i], strlen(names[i]));
        u32(record + 32, entry->size); u32(record + 36, offset);
        CHECK(fwrite(record, 1, sizeof(record), file) == sizeof(record));
        offset += entry->size;
    }
    for (size_t i = 0; i < count; ++i) {
        const TvPodEntry *entry = tv_pod_find(&pod, names[i]);
        CHECK(tv_pod_read_entry("TV/STARTUP.POD", entry, pixels, sizeof(pixels)));
        CHECK(fwrite(pixels, 1, entry->size, file) == entry->size);
    }
    CHECK(!fclose(file));
    tv_pod_free(&pod);
    return 0;
}

static int original_picture_checks(SDL_Renderer *renderer, SDL_Texture *texture,
                                    const char *name, const char *palette_name)
{
    TvPod pod = {0};
    unsigned char palette[768], indices[64000], rgba[64000 * 4];
    SDL_Rect destination = {0, 0, 320, 200};
    CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
    const TvPodEntry *entry = tv_pod_find(&pod, palette_name);
    CHECK(entry && tv_pod_read_entry("TV/STARTUP.POD", entry, palette, sizeof(palette)));
    entry = tv_pod_find(&pod, name);
    CHECK(entry && tv_pod_read_entry("TV/STARTUP.POD", entry, indices, sizeof(indices)));
    CHECK(SDL_RenderTexture(renderer, texture, NULL, &(SDL_FRect){0, 0, 320, 200}));
    CHECK(tv_render_read_rgba(renderer, &destination, rgba, 320 * 4));
    for (size_t i = 0; i < 64000; ++i) {
        CHECK(!memcmp(rgba + i * 4, palette + indices[i] * 3, 3));
        CHECK(rgba[i * 4 + 3] == 255);
    }
    tv_pod_free(&pod);
    return 0;
}

static int render_size(int width, int height, int vulkan, const char *output)
{
    TvFrontend f;
    TvObjects scene = {0};
    SDL_Window *window = NULL;
    SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer;
    int i;
    size_t pixel, nonblack;
    CHECK(surface && tv_objects_load("TV/CDROM.POD", "ARTIC.LVL", &scene));
    if (vulkan) {
        CHECK(SDL_SetHintWithPriority("SDL_GPU_DRIVER", "vulkan", SDL_HINT_OVERRIDE));
        CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "gpu", SDL_HINT_OVERRIDE));
        window = SDL_CreateWindow("Menu test", width, height, SDL_WINDOW_HIDDEN);
        CHECK(window);
        renderer = SDL_CreateRenderer(window, "gpu");
    } else renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer);
    if (vulkan) {
        CHECK(!strcmp(SDL_GetRendererName(renderer), "gpu"));
    }
    tv_frontend_init(&f, &scene);
    SDL_strlcpy(f.profile.callsign, "TestPilot", sizeof(f.profile.callsign));
    char startup[] = "/tmp/velocitor-original-startup-XXXXXX";
    CHECK(!original_startup(startup));
    int loaded = tv_frontend_load(&f, startup, "TV/CDROM.POD", "ARTIC.LVL", renderer);
    CHECK(!unlink(startup));
    CHECK(loaded);
    for (i = 0; i < 11; ++i) {
        float w, h;
        CHECK(SDL_GetTextureSize(f.pictures[i], &w, &h));
        CHECK(w == (i == 6 ? 256 : 320) && h == (i == 6 ? 256 : 200));
    }
    CHECK(!original_picture_checks(renderer, f.pictures[0], "ART\\PUBLISH.RAW", "ART\\PUBLISH.ACT"));
    CHECK(!original_picture_checks(renderer, f.pictures[1], "ART\\TRILOGO.RAW", "ART\\TRILOGO.ACT"));
    CHECK(!original_picture_checks(renderer, f.pictures[2], "ART\\TITLE.RAW", "ART\\VGA.ACT"));
    CHECK(!original_picture_checks(renderer, f.pictures[3], "ART\\BRIEF.RAW", "ART\\VGA.ACT"));
    CHECK(!original_picture_checks(renderer, f.pictures[4], "ART\\VEL2.RAW", "ART\\VGA.ACT"));
    CHECK(f.font_data && f.glyph_width[0] && f.glyph_offset[0] == 0);
    CHECK(strstr(f.briefing, "OBJECTIVE: YMIR") && strlen(f.story) > 400);
    CHECK(!strcmp(f.briefing_model, "globe.bin") && !strcmp(f.briefing_texture, "mark32.raw"));
    TvVoxEntry entry = {.level_name = "canyon.lvl"};
    TvCampaign campaign = {.episodes = {
        {.entries = &entry, .entry_count = 1}, {.entries = &entry, .entry_count = 1},
        {.entries = &entry, .entry_count = 1}}};
    for (i = TV_FRONT_PUBLISHER; i <= TV_FRONT_PILOT; ++i) {
        if (i > TV_FRONT_LEVEL_ERROR && i < TV_FRONT_GAME_OVER) continue;
        if (i == TV_FRONT_FLIGHT) continue;
        f.screen = (TvFrontendScreen)i;
        f.test_campaign = i == TV_FRONT_LEVELS ? &campaign : NULL;
        f.time = 60;
        if (i == TV_FRONT_CREDITS) f.scroll = 260; /* mid-scroll capture */
        f.report_object = 0;
        f.debrief = (TvDebrief){10, 12, 0, 1};
        f.gamepad_active = 1;
        CHECK(tv_frontend_draw(&f, renderer, NULL, NULL));
        if (i == TV_FRONT_PILOT) {
            f.osk_open = 1;
            CHECK(tv_frontend_draw(&f, renderer, NULL, NULL));
            f.osk_open = 0;
        }
        f.gamepad_active = 0;
        CHECK(tv_frontend_draw(&f, renderer, NULL, NULL));
        CHECK(tv_render_read_rgba(renderer, NULL, surface->pixels, surface->pitch));
        nonblack = 0;
        for (pixel = 0; pixel < (size_t)width * height; ++pixel) {
            const unsigned char *p = (unsigned char *)surface->pixels + 4 * pixel;
            if (p[0] || p[1] || p[2]) ++nonblack;
        }
        CHECK(nonblack > (size_t)width * height / (i <= TV_FRONT_LOGO ? 100 : 5));
        if (output && width == 1920 && i == TV_FRONT_MAIN) CHECK(SDL_SaveBMP(surface, output));
        if (output && width == 1920 && (i == TV_FRONT_OPTIONS || i == TV_FRONT_QUIT)) {
            char path[1024];
            CHECK(snprintf(path, sizeof(path), "%s.%s.bmp", output,
                           i == TV_FRONT_OPTIONS ? "options" : "quit") < (int)sizeof(path));
            CHECK(SDL_SaveBMP(surface, path));
        }
        if (output && width == 1920 && i == TV_FRONT_CREDITS) {
            char path[1024];
            CHECK(snprintf(path, sizeof(path), "%s.credits.bmp", output) < (int)sizeof(path));
            CHECK(SDL_SaveBMP(surface, path));
        }
        if (output && width == 1920 && (i <= TV_FRONT_TITLE
                                       || i == TV_FRONT_STORY || i == TV_FRONT_BRIEFING)) {
            char path[1024];
            const char *name = i == TV_FRONT_PUBLISHER ? "publisher" : i == TV_FRONT_LOGO ? "logo" :
                i == TV_FRONT_TITLE ? "title" : i == TV_FRONT_STORY ? "story" : "briefing";
            CHECK(snprintf(path, sizeof(path), "%s.%s.bmp", output, name) < (int)sizeof(path));
            CHECK(SDL_SaveBMP(surface, path));
        }
        SDL_RenderPresent(renderer);
    }
    f.screen = TV_FRONT_BRIEFING;
    key(&f, SDLK_SPACE);
    while (f.screen == TV_FRONT_TACTICAL) {
        f.time = 60;
        CHECK(tv_frontend_draw(&f, renderer, NULL, NULL));
        key(&f, SDLK_SPACE);
    }
    f.screen = TV_FRONT_MAIN;
    for (i = 0; i < 6; ++i) {
        SDL_FRect b = tv_frontend_button(width, height, i, 6);
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        CHECK(b.x >= 0 && b.y >= 0 && b.x + b.w <= width && b.y + b.h < height - 20);
        e.button.button = SDL_BUTTON_LEFT;
        e.button.x = (int)(b.x + b.w / 2);
        e.button.y = (int)(b.y + b.h / 2);
        tv_frontend_event(&f, &e, width, height);
        CHECK(f.screen != TV_FRONT_MAIN);
        e.type = SDL_EVENT_MOUSE_BUTTON_UP;
        tv_frontend_event(&f, &e, width, height);
        f.screen = TV_FRONT_MAIN;
    }
    tv_frontend_free(&f);
    {
        const char *levels[] = {"ARTIC3.LVL", "DESERT3.LVL", "MCORE.LVL", "CORE.LVL"};
        for (i = 0; i < (int)(sizeof(levels) / sizeof(*levels)); ++i) {
            tv_frontend_init(&f, &scene);
            SDL_strlcpy(f.profile.callsign, "TestPilot", sizeof(f.profile.callsign));
            CHECK(tv_frontend_load(&f, "TV/STARTUP.POD", "TV/CDROM.POD", levels[i], renderer));
            if (!strcmp(levels[i], "CORE.LVL"))
                CHECK(strstr(f.briefing, "TESTPILOT") && !strchr(f.briefing, '$'));
            CHECK(f.story && f.briefing);
            if (i < 3) CHECK(!f.story[0]);
            if (i == 2) CHECK(!f.briefing[0] && !f.briefing_model[0]);
            else CHECK(f.briefing[0] && f.briefing_model[0]);
            if (i == 2) {
                CHECK(!SDL_strcasecmp(f.leave_movie, "lvcr.tvi") && strlen(f.closing) > 100);
                tv_frontend_complete(&f, (TvDebrief){0});
                CHECK(f.screen == TV_FRONT_OUTRO && !f.has_game);
                CHECK(tv_frontend_step(&f, 0) == TV_FRONT_PLAY_MOVIE);
                CHECK(tv_frontend_movie_done(&f) == TV_FRONT_NONE && f.screen == TV_FRONT_CLOSING);
                CHECK(tv_frontend_draw(&f, renderer, NULL, NULL));
                CHECK(key(&f, SDLK_ESCAPE) == TV_FRONT_NONE && f.screen == TV_FRONT_MISSION_COMPLETE);
                tv_frontend_step(&f, 2 * TV_GAME_SECOND);
                CHECK(f.screen == TV_FRONT_END_MOVIE);
                CHECK(tv_frontend_movie_done(&f) == TV_FRONT_NONE && f.screen == TV_FRONT_MAIN);
                f.has_next = 1;
                f.screen = TV_FRONT_OUTRO;
                CHECK(tv_frontend_movie_done(&f) == TV_FRONT_NONE && f.screen == TV_FRONT_CLOSING);
                CHECK(key(&f, SDLK_RETURN) == TV_FRONT_NEXT_LEVEL);
            }
            tv_frontend_free(&f);
        }
    }
    tv_objects_free(&scene);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_DestroySurface(surface);
    return 0;
}

int main(int argc, char **argv)
{
    int vulkan = argc > 1 && !strcmp(argv[1], "--vulkan");
    /* The pixel-exact artwork checks compare the original bitmaps; the AI
       upscaler stays off here (its own probe covers the scaled path). */
#ifdef _WIN32
    _putenv("TV_AI_SCALE=0");
#else
    setenv("TV_AI_SCALE", "0", 1);
#endif
    TvFrontend input = {0};
    SDL_Event event = { .type = SDL_EVENT_GAMEPAD_ADDED };
    tv_frontend_track_input(&input, &event);
    CHECK(!input.gamepad_active);
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.value = 1400;
    tv_frontend_track_input(&input, &event);
    CHECK(!input.gamepad_active);
    event.gaxis.value = -22000;
    tv_frontend_track_input(&input, &event);
    CHECK(input.gamepad_active);
    SDL_zero(event);
    event.type = SDL_EVENT_MOUSE_MOTION;
    tv_frontend_track_input(&input, &event);
    CHECK(input.gamepad_active);
    event.motion.xrel = 2;
    tv_frontend_track_input(&input, &event);
    CHECK(!input.gamepad_active);
    event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    tv_frontend_track_input(&input, &event);
    CHECK(input.gamepad_active);
    input.screen = TV_FRONT_PILOT;
    CHECK(tv_frontend_osk_button(&input, SDL_GAMEPAD_BUTTON_WEST, NULL) && input.osk_open);
    CHECK(tv_frontend_osk_button(&input, SDL_GAMEPAD_BUTTON_SOUTH, NULL));
    CHECK(!strcmp(input.draft.name, "A"));
    CHECK(tv_frontend_osk_button(&input, SDL_GAMEPAD_BUTTON_START, NULL));
    CHECK(input.selection == 1 && input.osk_open);
    CHECK(tv_frontend_osk_move(&input, -1, 0));
    CHECK(tv_frontend_osk_button(&input, SDL_GAMEPAD_BUTTON_SOUTH, NULL));
    CHECK(!strcmp(input.draft.callsign, "J"));
    event.type = SDL_EVENT_KEY_DOWN;
    tv_frontend_track_input(&input, &event);
    CHECK(!input.gamepad_active && !input.osk_open);
    CHECK(!state_tests());
    CHECK(!level_selection_tests());
    CHECK(!save_load_frontend_tests());
    if (argc > 1) {
        CHECK(SDL_Init(SDL_INIT_VIDEO));
        CHECK(!render_size(1024, 768, vulkan, NULL));
        CHECK(!render_size(1280, 800, vulkan, NULL));
        CHECK(!render_size(1920, 1080, vulkan, argc > 2 ? argv[2] : NULL));
        SDL_Quit();
    }
    return 0;
}
