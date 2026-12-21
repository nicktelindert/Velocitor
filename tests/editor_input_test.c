#include "editor_test_common.h"

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-input-test"));
    TvEditor *ed = fx.ed;

    /* Quarter-turn camera mapping (4 right turns return to 0). */
    CHECK(ed->turns == 0 && ed->camera.yaw == 0.0);
    for (int i = 1; i <= 4; ++i) {
        editor_turn(ed, 1);
        CHECK(ed->turns == (i % 4));
    }
    CHECK(ed->turns == 0 && fabs(ed->camera.yaw) < 1e-9);

    /* Gamepad D-pad quarter-turn and button routing. */
    tv_editor_input_begin(ed);
    tv_editor_set_gamepad(ed, 1);
    SDL_Event pad = { .type = SDL_EVENT_GAMEPAD_BUTTON_DOWN };
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    tv_editor_handle_event(ed, &pad);
    CHECK(ed->turns == 1);
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    tv_editor_handle_event(ed, &pad);
    CHECK(ed->turns == 0);
    tv_editor_input_end(ed);
    tv_editor_draw_ui(ed, fx.renderer);

    tv_editor_input_begin(ed);
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    tv_editor_handle_event(ed, &pad);
    CHECK(ed->pad_left && nk_input_is_mouse_down(&tv_nk_sdl3_context(ed->nk)->input, NK_BUTTON_LEFT));
    tv_editor_set_gamepad(ed, 0);
    CHECK(!ed->pad_left && !nk_input_is_mouse_down(&tv_nk_sdl3_context(ed->nk)->input, NK_BUTTON_LEFT));
    tv_editor_input_end(ed);

    /* Non-wrapping [0..255] camera clamping. */
    ed->camera.x = 0.5;
    ed->camera.z = 0.5;
    ed->move_left = 1;
    ed->move_back = 1;
    tv_editor_step(ed, 1.0, 1000, 700);
    CHECK(ed->camera.x >= 0.0 && ed->camera.z >= 0.0);
    ed->move_left = ed->move_back = 0;

    ed->camera.x = 255.5;
    ed->camera.z = 255.5;
    ed->move_right = 1;
    ed->move_fwd = 1;
    tv_editor_step(ed, 1.0, 1000, 700);
    CHECK(ed->camera.x <= 255.999 && ed->camera.z <= 255.999);
    ed->move_right = ed->move_fwd = 0;

    /* Bounded raycast outside [0..255] returns no hit (no toroidal wrap). */
    ed->camera.x = 1.0;
    ed->camera.z = 1.0;
    ed->camera.y = 6.0;
    ed->camera.yaw = 3.141592653589793; /* Looking toward -Z (off map) */
    ed->camera.pitch = -0.35;
    int tx = -1, tz = -1;
    CHECK(!raycast_terrain(ed, 650, 350, &tx, &tz));

    /* Bounded raycast toward interior [0..255] hits cleanly. */
    ed->camera.x = 128.0;
    ed->camera.z = 128.0;
    ed->camera.y = 8.0;
    ed->camera.yaw = 0.0;
    ed->camera.pitch = -0.5;
    CHECK(raycast_terrain(ed, 650, 350, &tx, &tz));
    CHECK(tx >= 0 && tx < 256 && tz >= 0 && tz < 256);

    ed_fixture_cleanup(&fx);
    return 0;
}
