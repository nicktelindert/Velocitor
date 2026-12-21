#include "editor_test_common.h"

static void editor_button(TvEditor *ed, SDL_GamepadButton button)
{
    SDL_Event event = { .type = SDL_EVENT_GAMEPAD_BUTTON_DOWN };
    event.gbutton.button = button;
    tv_editor_handle_event(ed, &event);
    event.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    tv_editor_handle_event(ed, &event);
}

static int list_scroll_test(TvEditor *ed)
{
    struct nk_context *ctx = tv_nk_sdl3_context(ed->nk);
    TvObjectDefinition def = { 0 };
    SDL_strlcpy(def.model, "TEST.BIN", sizeof(def.model));
    memset(def.description, 'W', sizeof(def.description) - 1);
    ed->objects->definitions = &def;
    ed->objects->definition_count = 1;
    ed->entity_cat = ENT_CAT_ALL;
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_ENTITIES));
    for (int pass = 0; pass < 3; ++pass) {
        tv_editor_input_begin(ed);
        tv_editor_input_end(ed);
        tv_editor_draw_ui(ed, ed->renderer);
        nk_uint x = 0, y = 0;
        CHECK(nk_begin(ctx, "Level Editor", nk_rect(12, 12, 330, 676),
                       NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR));
        nk_group_get_scroll(ctx, "Definitions", &x, &y);
        if (!pass) nk_group_set_scroll(ctx, "Definitions", 500, 0);
        nk_end(ctx);
        tv_nk_sdl3_render(ed->nk, ed->renderer);
        if (pass == 1) {
            CHECK(x == 500);
            def.description[0] = 0;
        }
        if (pass == 2) CHECK(x == 0);
    }
    ed->objects->definitions = NULL;
    ed->objects->definition_count = 0;
    return 0;
}

static int episode_keyboard_test(TvEditor *ed)
{
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_EPISODE));
    tv_editor_input_begin(ed);
    tv_editor_set_gamepad(ed, 1);
    tv_editor_input_end(ed);
    tv_editor_draw_ui(ed, ed->renderer);
    char *fields[] = { ed->episode_title, ed->mod_filename, ed->briefing_text, ed->transmission };
    const int centers[] = { 310, 364, 440, 538 };
    for (int i = 0; i < 4; ++i) {
        size_t n = strlen(fields[i]);
        tv_editor_input_begin(ed);
        ed->cursor_x = 110;
        ed->cursor_y = centers[i];
        editor_button(ed, SDL_GAMEPAD_BUTTON_SOUTH);
        tv_editor_input_end(ed);
        tv_editor_draw_ui(ed, ed->renderer);
        CHECK(ed->osk_text == fields[i]);
        CHECK(ed->osk.multiline == (i >= 2));
        tv_editor_input_begin(ed);
        editor_button(ed, SDL_GAMEPAD_BUTTON_NORTH);
        editor_button(ed, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        editor_button(ed, SDL_GAMEPAD_BUTTON_SOUTH);
        editor_button(ed, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        CHECK(!strcmp(fields[i] + n, "b ") && !ed->turns);
        editor_button(ed, SDL_GAMEPAD_BUTTON_WEST);
        editor_button(ed, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        CHECK(strlen(fields[i]) == n);
        editor_button(ed, i % 2 ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_START);
        CHECK(!ed->osk_text && !ed->pad_left && !ed->pad_right);
        tv_editor_input_end(ed);
        tv_editor_draw_ui(ed, ed->renderer);
    }
    tv_editor_input_begin(ed);
    tv_editor_set_gamepad(ed, 0);
    tv_editor_input_end(ed);
    return !editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN);
}

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-ui-test"));
    TvEditor *ed = fx.ed;

    /* 1. Narrative-locking state: editable in New Episode, locked in Add to Existing. */
    editor_set_episode_mode(ed, 0);
    CHECK(!editor_is_narrative_locked(ed));
    editor_set_episode_mode(ed, 1);
    CHECK(editor_is_narrative_locked(ed));
    editor_set_episode_mode(ed, 0);

    /* 2. Conditional bottom-right Tunnel toggle visibility. */
    CHECK(!editor_show_tunnel_toggle(ed));
    CHECK(add_linked_tunnel(ed, 10.5, 0, 10.5, 20.5, 0, 10.5));
    CHECK(editor_show_tunnel_toggle(ed)); /* Terrain mode + tunnel exists */
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_EPISODE));
    CHECK(!editor_show_tunnel_toggle(ed)); /* Hidden outside Terrain/Tunnel modes */
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
    CHECK(editor_show_tunnel_toggle(ed)); /* Visible in Tunnel mode */

    /* 3. Emitted TV_EDITOR_* actions via core UI helpers. */
    editor_request_playtest(ed);
    CHECK(tv_editor_step(ed, 0.01, 1000, 700) == TV_EDITOR_PLAYTEST);
    editor_request_theme_switch(ed, 2);
    CHECK(ed->theme_index == 2 && tv_editor_step(ed, 0.01, 1000, 700) == TV_EDITOR_SWITCH_THEME);
    editor_request_exit(ed);
    CHECK(tv_editor_step(ed, 0.01, 1000, 700) == TV_EDITOR_EXIT);

    /* 4. Render every tab including all Tunnel tools without error. */
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
    for (int tool = TUNNEL_TOOL_MOVE; tool <= TUNNEL_TOOL_ENEMY; ++tool) {
        editor_set_tunnel_tool(ed, tool);
        tv_editor_input_begin(ed);
        tv_editor_input_end(ed);
        tv_editor_draw_tunnel(ed);
        tv_editor_draw_ui(ed, fx.renderer);
    }
    for (int mode = 0; mode <= TV_EDITOR_MODE_LOAD; ++mode) {
        CHECK(editor_change_mode(ed, (TvEditorMode)mode));
        tv_editor_input_begin(ed);
        tv_editor_input_end(ed);
        tv_editor_step(ed, 0.01, 1000, 700);
        tv_editor_draw_ui(ed, fx.renderer);
    }

    CHECK(!list_scroll_test(ed));
    CHECK(!episode_keyboard_test(ed));

    ed_fixture_cleanup(&fx);
    return 0;
}
