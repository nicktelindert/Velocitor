/* Frontend state machine: screen flow, input handling and per-frame logic.
   Rendering lives in frontend_draw.c, resource loading in frontend_assets.c. */
#include "frontend.h"
#include "frontend_internal.h"
#include "credits.h"
#include "flight.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const TvDifficulty difficulties[] = {
    TV_DIFFICULTY_EASY, TV_DIFFICULTY_NORMAL, TV_DIFFICULTY_HARD, TV_DIFFICULTY_TERMINAL
};

static void screen(TvFrontend *f, TvFrontendScreen next)
{
    f->screen = next;
    f->selection = f->page = 0;
    f->time = f->scroll = 0;
    f->osk_open = 0;
    f->controls_listening = 0;
}

void tv_frontend_controls(TvFrontend *f)
{
    if (f->screen == TV_FRONT_CONTROLS) return;
    f->controls_parent = f->screen;
    f->controls_selection = f->selection;
    f->controls_editable = 0;
    screen(f, TV_FRONT_CONTROLS);
}

static void open_controls_editor(TvFrontend *f)
{
    f->controls_parent = f->screen;
    f->controls_selection = f->selection;
    f->controls_editable = 1;
    f->controls_tab = 0;
    screen(f, TV_FRONT_CONTROLS);
}

static TvFrontendAction close_controls(TvFrontend *f)
{
    f->controls_editable = 0;
    f->controls_listening = 0;
    screen(f, f->controls_parent);
    f->selection = f->controls_selection;
    return f->screen == TV_FRONT_FLIGHT ? TV_FRONT_RESUME : TV_FRONT_NONE;
}

static void load_version(TvFrontend *f)
{
    static const char *paths[] = {"version.txt", "src/version.txt", "../src/version.txt"};
    char line[64];
    FILE *file = NULL;
    size_t i;
    for (i = 0; i < sizeof(paths) / sizeof(*paths) && !file; ++i)
        file = fopen(paths[i], "r");
    if (!file) {
        const char *base = SDL_GetBasePath();
        if (base) {
            char path[1024];
            SDL_snprintf(path, sizeof(path), "%sversion.txt", base);
            file = fopen(path, "r");
            SDL_free((void *)base);
        }
    }
    if (!file) return;
    if (fgets(line, sizeof(line), file)) {
        char *start = line;
        size_t length;
        while (*start && isspace((unsigned char)*start)) ++start;
        length = strlen(start);
        while (length && isspace((unsigned char)start[length - 1])) start[--length] = 0;
        SDL_strlcpy(f->version, start, sizeof(f->version));
    }
    fclose(file);
}

void tv_frontend_set_save_dirs(TvFrontend *f, const char *primary_dir, const char *fallback_dir)
{
    SDL_strlcpy(f->save_dir, primary_dir ? primary_dir : "", sizeof(f->save_dir));
    SDL_strlcpy(f->save_fallback_dir, fallback_dir ? fallback_dir : "", sizeof(f->save_fallback_dir));
}

void tv_frontend_refresh_saves(TvFrontend *f)
{
    tv_savegame_list(f->save_dir, f->save_fallback_dir, f->save_slots);
}

void tv_frontend_open_save(TvFrontend *f, TvFrontendScreen parent)
{
    f->save_parent = parent;
    f->save_editing = 0;
    f->save_confirm_delete = 0;
    f->save_error[0] = '\0';
    tv_frontend_refresh_saves(f);
    screen(f, TV_FRONT_SAVE);
    if (f->last_save_slot >= 0 && f->last_save_slot < TV_SAVE_SLOTS)
        f->selection = f->last_save_slot;
}

void tv_frontend_open_load(TvFrontend *f, TvFrontendScreen parent)
{
    f->save_parent = parent;
    f->save_editing = 0;
    f->save_confirm_delete = 0;
    f->save_error[0] = '\0';
    tv_frontend_refresh_saves(f);
    screen(f, TV_FRONT_LOAD);
    if (f->last_save_slot >= 0 && f->last_save_slot < TV_SAVE_SLOTS
        && f->save_slots[f->last_save_slot].occupied) {
        f->selection = f->last_save_slot;
    } else {
        for (int i = 0; i < TV_SAVE_SLOTS; ++i) {
            if (f->save_slots[i].occupied) {
                f->selection = i;
                break;
            }
        }
    }
}

void tv_frontend_open_scores(TvFrontend *f, int to_credits)
{
    tv_scores_load(f->save_dir, f->save_fallback_dir, &f->scores);
    f->score_rank = -1;
    f->scores_to_credits = to_credits != 0;
    screen(f, TV_FRONT_SCORES);
}

int tv_frontend_record_score(TvFrontend *f, int32_t air, int32_t ground, int32_t green)
{
    int rank;
    tv_scores_load(f->save_dir, f->save_fallback_dir, &f->scores);
    rank = tv_scores_submit(&f->scores, f->profile.name, f->profile.callsign, air, ground, green);
    f->score_rank = rank;
    f->scores_to_credits = 0;
    if (rank < 0) return -1;
    tv_scores_save(f->save_dir, &f->scores);
    if (rank == 0) {
        f->wisdom_draft[0] = '\0';
        screen(f, TV_FRONT_WISDOM);
    } else {
        screen(f, TV_FRONT_SCORES);
    }
    return rank;
}

/* Widescreen-only display resolutions (no 4:3): (0, 0) = Desktop fullscreen. */
static const struct { int w, h; } widescreen_resolutions[] = {
    {0, 0},
    {1280, 720},
    {1280, 800},
    {1366, 768},
    {1600, 900},
    {1920, 1080},
    {1920, 1200},
    {2560, 1440},
    {2560, 1600},
    {3840, 2160}
};

static const int draw_distances[] = {8, 10, 16, 24, 32};

static void cycle_resolution(TvFrontend *f, int direction)
{
    int count = (int)(sizeof(widescreen_resolutions) / sizeof(*widescreen_resolutions));
    int index = 0;
    for (int i = 0; i < count; ++i) {
        if (widescreen_resolutions[i].w == f->resolution_width
            && widescreen_resolutions[i].h == f->resolution_height) {
            index = i;
            break;
        }
    }
    for (int step = 0; step < count; ++step) {
        index = (index + (direction < 0 ? count - 1 : 1)) % count;
        int w = widescreen_resolutions[index].w;
        int h = widescreen_resolutions[index].h;
        if (w == 0 || f->desktop_width <= 0 || f->desktop_height <= 0
            || (w <= f->desktop_width && h <= f->desktop_height)) {
            f->resolution_width = w;
            f->resolution_height = h;
            return;
        }
    }
    f->resolution_width = 0;
    f->resolution_height = 0;
}

static void cycle_draw_distance(TvFrontend *f, int direction)
{
    int count = (int)(sizeof(draw_distances) / sizeof(*draw_distances));
    int index = 1; /* Normal (10) */
    for (int i = 0; i < count; ++i) {
        if (draw_distances[i] == f->draw_distance) {
            index = i;
            break;
        }
    }
    index = (index + (direction < 0 ? count - 1 : 1)) % count;
    f->draw_distance = draw_distances[index];
}

void tv_frontend_init(TvFrontend *f, const TvObjects *objects)
{
    *f = (TvFrontend){.screen = TV_FRONT_PUBLISHER, .objects = objects,
        .sound_volume = 100, .music_volume = 100,
        .resolution_width = 0, .resolution_height = 0,
        .draw_distance = TV_FLIGHT_TERRAIN_RADIUS,
        .ui_mode = 0, .hud_mode = 1, .filter_msaa = 8, .filter_anisotropy = 0,
        .raytracing_mode = 0, .last_save_slot = -1, .score_rank = -1};
    tv_controls_defaults(&f->controls);
    tv_scores_default(&f->scores);
    load_version(f);
}

static int report_next(TvFrontend *f)
{
    size_t d, o;
    for (d = f->report_definition; d < f->objects->definition_count; ++d) {
        if (!f->objects->definitions[d].attributes[0]) continue;
        for (o = 0; o < f->objects->object_count; ++o)
            if ((size_t)f->objects->objects[o].definition == d) {
                f->report_definition = d + 1;
                f->report_object = o;
                screen(f, TV_FRONT_TACTICAL);
                return 1;
            }
    }
    return 0;
}

static TvFrontendAction finish_level(TvFrontend *f)
{
    if (f->has_next) return TV_FRONT_NEXT_LEVEL;
    screen(f, TV_FRONT_MISSION_COMPLETE);
    return TV_FRONT_NONE;
}

static TvFrontendAction after_movie(TvFrontend *f)
{
    if (f->closing && f->closing[0]) {
        screen(f, TV_FRONT_CLOSING);
        return TV_FRONT_NONE;
    }
    return finish_level(f);
}

TvFrontendAction tv_frontend_movie_done(TvFrontend *f)
{
    if (f->screen == TV_FRONT_OUTRO) return after_movie(f);
    if (f->screen == TV_FRONT_END_MOVIE) screen(f, TV_FRONT_MAIN);
    return TV_FRONT_NONE;
}

static TvFrontendAction advance(TvFrontend *f)
{
    switch (f->screen) {
    case TV_FRONT_PUBLISHER: screen(f, TV_FRONT_LOGO); break;
    case TV_FRONT_LOGO: screen(f, TV_FRONT_TITLE); break;
    case TV_FRONT_TITLE: screen(f, TV_FRONT_MAIN); break;
    case TV_FRONT_STORY: screen(f, TV_FRONT_BRIEFING); break;
    case TV_FRONT_BRIEFING:
        f->report_definition = 0;
        if (report_next(f)) break;
        screen(f, TV_FRONT_FLIGHT);
        return TV_FRONT_RESUME;
    case TV_FRONT_TACTICAL:
        if (report_next(f)) break;
        screen(f, TV_FRONT_FLIGHT);
        return TV_FRONT_RESUME;
    case TV_FRONT_DEBRIEF:
        if (f->leave_movie[0]) screen(f, TV_FRONT_OUTRO);
        else return after_movie(f);
        break;
    case TV_FRONT_CLOSING: return finish_level(f);
    case TV_FRONT_MISSION_COMPLETE:
        screen(f, TV_FRONT_END_MOVIE);
        break;
    case TV_FRONT_LEVEL_ERROR:
        screen(f, TV_FRONT_MAIN);
        break;
    default: break;
    }
    return TV_FRONT_NONE;
}

void tv_frontend_begin_level(TvFrontend *f, int show_briefing)
{
    f->has_game = 1;
    screen(f, show_briefing && f->story && f->story[0] ? TV_FRONT_STORY :
              show_briefing && f->briefing && f->briefing[0] ? TV_FRONT_BRIEFING : TV_FRONT_FLIGHT);
}

static double briefing_height(const TvFrontend *f)
{
    const char *p;
    double height = 120;
    for (p = f->briefing; p && *p; ++p) if (*p == '\n') height += 30;
    return height;
}

TvFrontendAction tv_frontend_step(TvFrontend *f, double dt)
{
    f->time += dt / TV_GAME_SECOND;
    if ((f->screen == TV_FRONT_PUBLISHER || f->screen == TV_FRONT_LOGO) && f->time >= 2)
        return advance(f);
    if (f->screen == TV_FRONT_TITLE && f->time >= 4) return advance(f);
    if (f->screen == TV_FRONT_STORY && f->time >= 45) return advance(f);
    if (f->screen == TV_FRONT_CLOSING
        && f->time >= fmax(45, strlen(f->closing) / 70.0 + 5)) return advance(f);
    if (f->screen == TV_FRONT_MISSION_COMPLETE && f->time >= 2) return advance(f);
    if (f->screen == TV_FRONT_OUTRO)
        return f->leave_movie[0] ? TV_FRONT_PLAY_MOVIE : after_movie(f);
    if (f->screen == TV_FRONT_END_MOVIE) return TV_FRONT_PLAY_MOVIE;
    if (f->screen == TV_FRONT_BRIEFING) {
        f->scroll += dt * 20;
        if (f->scroll >= briefing_height(f)) return advance(f);
    }
    if (f->screen == TV_FRONT_CREDITS) {
        /* The original credits scroll by and return to the main menu. */
        f->scroll += dt * tv_credits_scroll_speed;
        if (f->scroll >= tv_credits_scroll_end()) screen(f, TV_FRONT_MAIN);
    }
    if (f->screen == TV_FRONT_TACTICAL) {
        const char *description = f->objects->definitions[
            f->objects->objects[f->report_object].definition].description;
        if (f->time >= fmax(8, strlen(description) / 24.0)) return advance(f);
    }
    return TV_FRONT_NONE;
}

void tv_frontend_return(TvFrontend *f)
{
    screen(f, TV_FRONT_RETURN);
    f->selection = 1;
}

void tv_frontend_complete(TvFrontend *f, TvDebrief stats)
{
    f->debrief = stats;
    f->has_game = 0;
    screen(f, !SDL_strcasecmp(f->briefing_file, "null.txt") ? TV_FRONT_OUTRO : TV_FRONT_DEBRIEF);
}

void tv_frontend_game_over(TvFrontend *f)
{
    f->has_game = 0;
    screen(f, TV_FRONT_GAME_OVER);
}

static int hidden_planet_unlocked(const TvFrontend *f)
{
    if (!f->has_hidden_episode) return 0;
    return SDL_strcasecmp(f->profile.name, "Terminal") == 0
        && (SDL_strcasecmp(f->profile.callsign, "Velocity") == 0
            || SDL_strcasecmp(f->profile.callsign, "Reality") == 0);
}

static int item_count(const TvFrontend *f)
{
    switch (f->screen) {
    case TV_FRONT_MAIN: return 6;
    case TV_FRONT_PLAY: return (f->has_game ? 5 : 3) + (f->test_campaign != NULL);
    case TV_FRONT_SAVE: case TV_FRONT_LOAD: return TV_SAVE_SLOTS;
    case TV_FRONT_GAME_OVER: return 2;
    case TV_FRONT_EPISODES: return (hidden_planet_unlocked(f) ? 4 : 3) + 1;
    case TV_FRONT_CUSTOM_EPISODES:
        return (f->mods && f->mods->count > 0)
            ? (int)(f->mods->count < 60 ? f->mods->count : 60) + 1
            : 2;
    case TV_FRONT_PILOT: return 2;
    case TV_FRONT_DIFFICULTY: return 4;
    case TV_FRONT_LEVELS: return f->test_campaign ? 4 : 0;
    /* The options grew by the two native-resolution filter lines (bug list
       3): MSAA and anisotropic filtering. */
    case TV_FRONT_OPTIONS: return 11;
    case TV_FRONT_CONTROLS:
        if (!f->controls_editable) return 0;
        return (f->controls_tab ? TV_PAD_ACTION_COUNT : TV_ACT_COUNT) + 2;
    case TV_FRONT_QUIT: case TV_FRONT_RETURN: case TV_FRONT_RESTART: return 2;
    default: return 0;
    }
}

/* The menu line geometry shared with the renderer: the original 23px grid
   holds six lines between the title band and the footer; menus with more
   items shrink their lines to fit. */
void tv_menu_line_geometry(int count, float *gap, float *scale)
{
    const float line = FONT_HEIGHT + 2;
    *scale = 1;
    *gap = count == 6 ? 20 : 23;
    if (count > 6) {
        *scale = 140.f / ((count - 1) * (line + 2) + line);
        *gap = (line + 2) * *scale;
    }
}

static SDL_FRect original_button(int width, int height, int index, int count)
{
    /* Original menus: vertically centred 23px lines inside the 320x200 art,
       matching original_menu() in frontend_draw.c. */
    float scale = (float)fmin(width / 320.0, height / 200.0);
    float offset = (float)((height / scale - 200) / 2);
    float gap, text_scale, box_h, box_y, line_y;
    tv_menu_line_geometry(count, &gap, &text_scale);
    box_h = 28.0f + 4.0f + (count - 1) * gap + (FONT_HEIGHT + 2) * text_scale + 4.0f;
    if (box_h > 176.0f) box_h = 176.0f;
    box_y = (178.0f - box_h) * 0.5f;
    if (box_y < 4.0f) box_y = 4.0f;
    line_y = box_y + 28.0f + 4.0f;
    return (SDL_FRect){20 * scale, (offset + line_y + index * gap) * scale,
                        280 * scale, (FONT_HEIGHT + 2) * text_scale * scale};
}

SDL_FRect tv_frontend_button(int width, int height, int index, int count)
{
    return original_button(width, height, index, count);
}

static TvFrontendAction new_game(TvFrontend *f)
{
    f->draft = f->profile;
    f->draft.episode = 0;
    f->draft.difficulty = TV_DIFFICULTY_NORMAL;
    f->input_error = 0;
    screen(f, TV_FRONT_EPISODES);
    return TV_FRONT_NONE;
}

const TvVoxEntry *frontend_selected_level(const TvFrontend *f)
{
    size_t max_ep = (f->test_campaign && f->test_campaign->has_hidden)
        ? TV_CAMPAIGN_MAX_EPISODES : TV_CAMPAIGN_MAIN_EPISODES;
    if (!f->test_campaign || f->selected_episode >= max_ep
        || f->selected_level >= f->test_campaign->episodes[f->selected_episode].entry_count) {
        fprintf(stderr, "Invalid test level selection\n");
        return NULL;
    }
    return &f->test_campaign->episodes[f->selected_episode].entries[f->selected_level];
}

static void change_level(TvFrontend *f, int direction)
{
    if (!frontend_selected_level(f)) return;
    if (f->selection == 0) {
        size_t ep_count = f->test_campaign->has_hidden
            ? TV_CAMPAIGN_MAX_EPISODES : TV_CAMPAIGN_MAIN_EPISODES;
        f->selected_episode = (f->selected_episode + (direction < 0 ? ep_count - 1 : 1)) % ep_count;
        f->selected_level = 0;
    } else if (f->selection == 1) {
        size_t count = f->test_campaign->episodes[f->selected_episode].entry_count;
        f->selected_level = (f->selected_level + (direction < 0 ? count - 1 : 1)) % count;
    }
}

static TvFrontendAction choose(TvFrontend *f)
{
    switch (f->screen) {
    case TV_FRONT_EPISODES: {
        int custom_idx = 3;
        if (f->selection == custom_idx) {
            screen(f, TV_FRONT_CUSTOM_EPISODES);
            break;
        }
        f->draft.is_custom = 0;
        f->draft.episode = f->selection == 4 ? 3 : (size_t)f->selection;
        screen(f, TV_FRONT_DIFFICULTY);
        f->selection = 1;
        break;
    }
    case TV_FRONT_CUSTOM_EPISODES: {
        int has_mods = f->mods && f->mods->count > 0;
        int back_idx = has_mods ? (int)(f->mods->count < 60 ? f->mods->count : 60) : 1;
        if (!has_mods || f->selection >= back_idx) {
            screen(f, TV_FRONT_EPISODES);
            f->selection = 3;
            break;
        }
        f->draft.is_custom = 1;
        f->draft.custom_mod_index = (size_t)f->selection;
        screen(f, TV_FRONT_DIFFICULTY);
        f->selection = 1;
        break;
    }
    case TV_FRONT_DIFFICULTY:
        f->draft.difficulty = difficulties[f->selection];
        screen(f, TV_FRONT_PILOT);
        break;
    case TV_FRONT_PILOT:
        f->input_error = 0;
        if (f->selection < 1) { ++f->selection; break; }
        if (!f->draft.name[0] || strspn(f->draft.name, " ") == strlen(f->draft.name))
            SDL_strlcpy(f->draft.name, "John Doe", sizeof(f->draft.name));
        if (!f->draft.callsign[0] || strspn(f->draft.callsign, " ") == strlen(f->draft.callsign))
            SDL_strlcpy(f->draft.callsign, "Ice Man", sizeof(f->draft.callsign));
        /* Secret Hidden Planet episode (GEIGER.VOX): unlocked by registering as
           Terminal / Velocity (or DOS GAME.EXE's Terminal / Reality). */
        if (!f->draft.is_custom && f->has_hidden_episode
            && SDL_strcasecmp(f->draft.name, "Terminal") == 0
            && (SDL_strcasecmp(f->draft.callsign, "Velocity") == 0
                || SDL_strcasecmp(f->draft.callsign, "Reality") == 0)) {
            f->draft.episode = TV_CAMPAIGN_HIDDEN_EPISODE;
        }
        f->profile = f->draft;
        f->has_game = 1;
        screen(f, TV_FRONT_STORY);
        return TV_FRONT_NEW_GAME;
    case TV_FRONT_GAME_OVER:
        if (!f->selection) {
            screen(f, TV_FRONT_STORY);
            return TV_FRONT_RETRY_LEVEL;
        }
        screen(f, TV_FRONT_MAIN);
        break;
    case TV_FRONT_MAIN: {
        static const TvFrontendScreen pages[] = {TV_FRONT_PLAY, TV_FRONT_OPTIONS,
            TV_FRONT_HELP, TV_FRONT_SCORES, TV_FRONT_FLIGHT, TV_FRONT_QUIT};
        if (f->selection == 4) {
            screen(f, TV_FRONT_FLIGHT);
            return TV_FRONT_EDITOR;
        }
        if (pages[f->selection] == TV_FRONT_HELP) {
            f->help_page = 0;
            screen(f, TV_FRONT_HELP);
        } else if (pages[f->selection] == TV_FRONT_SCORES) {
            tv_frontend_open_scores(f, 1);
        } else screen(f, pages[f->selection]);
        if (f->screen == TV_FRONT_PLAY && f->has_game) f->selection = 1;
        if (f->screen == TV_FRONT_QUIT) f->selection = 1;
        break;
    }
    case TV_FRONT_SCORES:
        screen(f, f->scores_to_credits ? TV_FRONT_CREDITS : TV_FRONT_MAIN);
        break;
    case TV_FRONT_WISDOM:
        SDL_strlcpy(f->scores.wisdom,
                    f->wisdom_draft[0] ? f->wisdom_draft : "Order the game today!",
                    sizeof(f->scores.wisdom));
        tv_scores_save(f->save_dir, &f->scores);
        screen(f, TV_FRONT_SCORES);
        break;
    case TV_FRONT_HELP:
        screen(f, TV_FRONT_MAIN);
        break;
    case TV_FRONT_PLAY: {
        int slot = 0;
        if (f->selection == slot++) {
            if (f->has_game) {
                screen(f, TV_FRONT_RESTART);
                f->selection = 1;
            } else return new_game(f);
            break;
        }
        if (f->has_game && f->selection == slot++) {
            screen(f, TV_FRONT_FLIGHT);
            return TV_FRONT_RESUME;
        }
        if (f->has_game && f->selection == slot++) {
            tv_frontend_open_save(f, TV_FRONT_PLAY);
            if (f->save_in_tunnel)
                SDL_strlcpy(f->save_error, "CANNOT SAVE IN TUNNEL!", sizeof(f->save_error));
            break;
        }
        if (f->selection == slot++) {
            tv_frontend_open_load(f, TV_FRONT_PLAY);
            break;
        }
        if (f->test_campaign && f->selection == slot++) {
            f->selected_episode = f->test_campaign->episode;
            f->selected_level = f->test_campaign->level;
            screen(f, TV_FRONT_LEVELS);
            break;
        }
        screen(f, TV_FRONT_MAIN);
        break;
    }
    case TV_FRONT_SAVE:
        if (f->save_in_tunnel) {
            SDL_strlcpy(f->save_error, "CANNOT SAVE IN TUNNEL!", sizeof(f->save_error));
            break;
        }
        if (!f->save_editing) {
            f->save_editing = 1;
            f->save_error[0] = '\0';
            if (f->save_slots[f->selection].occupied)
                SDL_strlcpy(f->save_description, f->save_slots[f->selection].description,
                            sizeof(f->save_description));
            else
                f->save_description[0] = '\0';
        } else {
            f->save_slot = f->selection;
            f->last_save_slot = f->selection;
            f->save_editing = 0;
            return TV_FRONT_SAVE_GAME;
        }
        break;
    case TV_FRONT_LOAD:
        if (f->save_slots[f->selection].occupied) {
            f->save_slot = f->selection;
            f->last_save_slot = f->selection;
            return TV_FRONT_LOAD_GAME;
        }
        break;
    case TV_FRONT_LEVELS:
        if (f->selection < 2) change_level(f, 1);
        else if (f->selection == 2) {
            if (!frontend_selected_level(f)) break;
            f->has_game = 1;
            screen(f, TV_FRONT_STORY);
            return TV_FRONT_SELECT_LEVEL;
        } else screen(f, TV_FRONT_PLAY);
        break;
    case TV_FRONT_OPTIONS:
        if (f->selection == 0) f->sound_volume = (f->sound_volume + 25) % 125;
        else if (f->selection == 1) f->music_volume = (f->music_volume + 25) % 125;
        else if (f->selection == 2) cycle_resolution(f, 1);
        else if (f->selection == 3)  /* Textures: Original, High, Ultra. */
            f->texture_mode = (f->texture_mode + 1) % 3;
        else if (f->selection == 4)  /* The front end: original 4:3 or stretched. */
            f->ui_mode = !f->ui_mode;
        else if (f->selection == 5)  /* The flight HUD: classic or wide. */
            f->hud_mode = !f->hud_mode;
        else if (f->selection == 6)  /* Outdoor draw distance: 8..32 tiles. */
            cycle_draw_distance(f, 1);
        else if (f->selection == 7)  /* The MSAA sample count: 1, 2, 4, 8. */
            f->filter_msaa = f->filter_msaa >= 8 ? 1 : f->filter_msaa * 2;
        else if (f->selection == 8)  /* The anisotropic filtering: 0, 2, 4, 8, 16. */
            f->filter_anisotropy = f->filter_anisotropy >= 16 ? 0
                : f->filter_anisotropy ? f->filter_anisotropy * 2 : 2;
        else if (f->selection == 9)  /* Hybrid raytracing: Off, Medium, High. */
            f->raytracing_mode = (f->raytracing_mode + 1) % 3;
        else if (f->selection == 10) {
            open_controls_editor(f);
            return TV_FRONT_NONE;
        }
        return TV_FRONT_SETTINGS;
    case TV_FRONT_QUIT:
        if (!f->selection) return TV_FRONT_EXIT;
        screen(f, TV_FRONT_MAIN);
        break;
    case TV_FRONT_RETURN:
        if (!f->selection) screen(f, TV_FRONT_MAIN);
        else {
            screen(f, TV_FRONT_FLIGHT);
            return TV_FRONT_RESUME;
        }
        break;
    case TV_FRONT_RESTART:
        if (!f->selection) return new_game(f);
        screen(f, TV_FRONT_PLAY);
        f->selection = 1;
        break;
    case TV_FRONT_CONTROLS:
        if (!f->controls_editable) return close_controls(f);
        {
            int action_rows = f->controls_tab ? TV_PAD_ACTION_COUNT : TV_ACT_COUNT;
            if (f->selection < action_rows) {
                f->controls_listening = 1;
                return TV_FRONT_NONE;
            }
            if (f->selection == action_rows) {
                f->controls.invert_pitch = !f->controls.invert_pitch;
                return TV_FRONT_SETTINGS;
            }
            tv_controls_defaults(&f->controls);
            return TV_FRONT_SETTINGS;
        }
    case TV_FRONT_CREDITS: screen(f, TV_FRONT_MAIN); break;
    default: return advance(f);
    }
    return TV_FRONT_NONE;
}

static TvFrontendAction escape(TvFrontend *f)
{
    switch (f->screen) {
    case TV_FRONT_EPISODES: screen(f, TV_FRONT_PLAY); break;
    case TV_FRONT_CUSTOM_EPISODES:
        screen(f, TV_FRONT_EPISODES);
        f->selection = 3;
        break;
    case TV_FRONT_DIFFICULTY:
        if (f->draft.is_custom) {
            screen(f, TV_FRONT_CUSTOM_EPISODES);
            f->selection = (int)f->draft.custom_mod_index;
        } else {
            screen(f, TV_FRONT_EPISODES);
            f->selection = f->draft.episode == TV_CAMPAIGN_HIDDEN_EPISODE ? 4 : (int)f->draft.episode;
        }
        break;
    case TV_FRONT_PILOT:
        screen(f, TV_FRONT_DIFFICULTY);
        for (int i = 0; i < 4; ++i) if (difficulties[i] == f->draft.difficulty) f->selection = i;
        break;
    case TV_FRONT_MAIN: screen(f, TV_FRONT_QUIT); f->selection = 1; break;
    case TV_FRONT_FLIGHT: tv_frontend_return(f); break;
    case TV_FRONT_RETURN: screen(f, TV_FRONT_FLIGHT); return TV_FRONT_RESUME;
    case TV_FRONT_STORY: case TV_FRONT_CLOSING: case TV_FRONT_MISSION_COMPLETE:
    case TV_FRONT_DEBRIEF: return advance(f);
    case TV_FRONT_OUTRO: case TV_FRONT_END_MOVIE: break;
    case TV_FRONT_BRIEFING: case TV_FRONT_TACTICAL:
        screen(f, TV_FRONT_FLIGHT); return TV_FRONT_RESUME;
    case TV_FRONT_CONTROLS:
        if (f->controls_listening) { f->controls_listening = 0; return TV_FRONT_NONE; }
        return close_controls(f);
    case TV_FRONT_SAVE:
        if (f->save_confirm_delete) { f->save_confirm_delete = 0; break; }
        if (f->save_editing) { f->save_editing = 0; break; }
        screen(f, f->save_parent);
        return f->screen == TV_FRONT_FLIGHT ? TV_FRONT_RESUME : TV_FRONT_NONE;
    case TV_FRONT_LOAD:
        if (f->save_confirm_delete) { f->save_confirm_delete = 0; break; }
        screen(f, f->save_parent);
        return f->screen == TV_FRONT_FLIGHT ? TV_FRONT_RESUME : TV_FRONT_NONE;
    case TV_FRONT_SCORES:
        screen(f, TV_FRONT_MAIN);
        break;
    case TV_FRONT_WISDOM:
        SDL_strlcpy(f->scores.wisdom,
                    f->wisdom_draft[0] ? f->wisdom_draft : "Order the game today!",
                    sizeof(f->scores.wisdom));
        tv_scores_save(f->save_dir, &f->scores);
        screen(f, TV_FRONT_SCORES);
        break;
    case TV_FRONT_HELP: screen(f, TV_FRONT_MAIN); break;
    case TV_FRONT_RESTART: case TV_FRONT_LEVELS: screen(f, TV_FRONT_PLAY); break;
    default: screen(f, TV_FRONT_MAIN); break;
    }
    return TV_FRONT_NONE;
}

TvFrontendAction tv_frontend_event(TvFrontend *f, const SDL_Event *e, int w, int h)
{
    SDL_Keycode key;
    int count = item_count(f);
    if (e->type == SDL_EVENT_QUIT) return TV_FRONT_EXIT;
    if (f->screen == TV_FRONT_PILOT && f->selection < 2 && e->type == SDL_EVENT_TEXT_INPUT) {
        char *field = f->selection ? f->draft.callsign : f->draft.name;
        for (const unsigned char *p = (const unsigned char *)e->text.text; *p; ++p)
            if (*p > 126 || (!isalnum(*p) && !strchr(" -._'", *p))) {
                f->input_error = 1; return TV_FRONT_NONE;
            }
        f->input_error = 0;
        size_t used = strlen(field);
        SDL_strlcpy(field + used, e->text.text, sizeof(f->draft.name) - used);
        return TV_FRONT_NONE;
    }
    if (f->screen == TV_FRONT_SAVE && f->save_editing && e->type == SDL_EVENT_TEXT_INPUT) {
        for (const unsigned char *p = (const unsigned char *)e->text.text; *p; ++p) {
            if (*p < 32 || *p > 126) continue;
            size_t used = strlen(f->save_description);
            if (used + 1 < sizeof(f->save_description)) {
                f->save_description[used] = (char)*p;
                f->save_description[used + 1] = '\0';
            }
        }
        return TV_FRONT_NONE;
    }
    if (f->screen == TV_FRONT_WISDOM && e->type == SDL_EVENT_TEXT_INPUT) {
        for (const unsigned char *p = (const unsigned char *)e->text.text; *p; ++p) {
            if (*p < 32 || *p > 126) continue;
            size_t used = strlen(f->wisdom_draft);
            if (used + 1 < sizeof(f->wisdom_draft)) {
                f->wisdom_draft[used] = (char)*p;
                f->wisdom_draft[used + 1] = '\0';
            }
        }
        return TV_FRONT_NONE;
    }
    if (e->type == SDL_EVENT_KEY_UP && e->key.key == f->held_key) {
        f->held_key = SDLK_UNKNOWN;
        return TV_FRONT_NONE;
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        f->held_mouse = 0;
        return TV_FRONT_NONE;
    }
    if ((f->screen == TV_FRONT_SAVE || f->screen == TV_FRONT_LOAD)
        && (f->save_editing || f->save_confirm_delete)
        && (e->type == SDL_EVENT_MOUSE_MOTION || e->type == SDL_EVENT_MOUSE_BUTTON_DOWN))
        return TV_FRONT_NONE;
    if (f->screen == TV_FRONT_CONTROLS && f->controls_editable
        && (e->type == SDL_EVENT_MOUSE_MOTION || e->type == SDL_EVENT_MOUSE_BUTTON_DOWN))
        return TV_FRONT_NONE;
    if (e->type == SDL_EVENT_MOUSE_MOTION && count) {
        int i;
        SDL_FPoint point = {(float)e->motion.x, (float)e->motion.y};
        for (i = 0; i < count; ++i) {
            SDL_FRect r = tv_frontend_button(w, h, i, count);
            if (SDL_PointInRectFloat(&point, &r)) f->selection = i;
        }
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.button == SDL_BUTTON_LEFT && !f->held_mouse) {
        f->held_mouse = 1;
        if (count) {
            int i;
            SDL_FPoint p = {(float)e->button.x, (float)e->button.y};
            for (i = 0; i < count; ++i) {
                SDL_FRect r = tv_frontend_button(w, h, i, count);
                if (SDL_PointInRectFloat(&p, &r)) {
                    f->selection = i;
                    if (f->screen == TV_FRONT_PILOT && i < 2) return TV_FRONT_NONE;
                    return choose(f);
                }
            }
            return TV_FRONT_NONE;
        }
        return choose(f);
    }
    if (e->type != SDL_EVENT_KEY_DOWN || e->key.repeat || e->key.key == f->held_key)
        return TV_FRONT_NONE;
    key = e->key.key;
    f->held_key = key;
    if (f->screen == TV_FRONT_CONTROLS && f->controls_editable && f->controls_listening) {
        if (key == SDLK_ESCAPE) {
            f->controls_listening = 0;
            return TV_FRONT_NONE;
        }
        if (f->controls_tab == 0 && e->key.scancode != SDL_SCANCODE_UNKNOWN) {
            tv_controls_bind_key(&f->controls, (TvControlAction)f->selection, e->key.scancode);
            f->controls_listening = 0;
            return TV_FRONT_SETTINGS;
        }
        return TV_FRONT_NONE;
    }
    if (f->screen <= TV_FRONT_TITLE) return advance(f);
    if (key == SDLK_F1 && f->screen >= TV_FRONT_MAIN && f->screen <= TV_FRONT_RESTART) {
        if (f->screen == TV_FRONT_CONTROLS) return close_controls(f);
        tv_frontend_controls(f);
        return TV_FRONT_NONE;
    }
    if (key == SDLK_ESCAPE) return escape(f);
    if ((f->screen == TV_FRONT_SAVE || f->screen == TV_FRONT_LOAD) && f->save_confirm_delete) {
        if (key == SDLK_Y) {
            tv_savegame_delete(f->save_dir, f->save_fallback_dir, f->selection);
            tv_frontend_refresh_saves(f);
            f->save_confirm_delete = 0;
        } else if (key == SDLK_N) {
            f->save_confirm_delete = 0;
        }
        return TV_FRONT_NONE;
    }
    if (f->screen == TV_FRONT_SAVE && f->save_editing) {
        if (key == SDLK_BACKSPACE) {
            size_t length = strlen(f->save_description);
            if (length) f->save_description[length - 1] = '\0';
        } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            return choose(f);
        }
        return TV_FRONT_NONE;
    }
    if (f->screen == TV_FRONT_WISDOM) {
        if (key == SDLK_BACKSPACE) {
            size_t length = strlen(f->wisdom_draft);
            if (length) f->wisdom_draft[length - 1] = '\0';
        } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            return choose(f);
        }
        return TV_FRONT_NONE;
    }
    if ((f->screen == TV_FRONT_SAVE || f->screen == TV_FRONT_LOAD) && key == SDLK_DELETE) {
        if (f->save_slots[f->selection].occupied) f->save_confirm_delete = 1;
        return TV_FRONT_NONE;
    }
    if ((key == SDLK_Y || key == SDLK_N)
               && (f->screen == TV_FRONT_RETURN || f->screen == TV_FRONT_QUIT
                   || f->screen == TV_FRONT_RESTART)) {
        f->selection = key == SDLK_Y ? 0 : 1;
        return choose(f);
    } else if (f->screen == TV_FRONT_PILOT && key == SDLK_BACKSPACE && f->selection < 2) {
        char *field = f->selection ? f->draft.callsign : f->draft.name;
        size_t length = strlen(field);
        if (length) field[length - 1] = 0;
        f->input_error = 0;
    } else if (f->screen == TV_FRONT_HELP
               && (key == SDLK_UP || key == SDLK_DOWN || key == SDLK_LEFT || key == SDLK_RIGHT)) {
        f->help_page = (f->help_page + (key == SDLK_UP || key == SDLK_LEFT
                        ? TV_HELP_PAGES - 1 : 1)) % TV_HELP_PAGES;
    } else if (count && (key == SDLK_UP || key == SDLK_DOWN || (key == SDLK_TAB && f->screen == TV_FRONT_PILOT))) {
        f->selection = (f->selection + (key == SDLK_UP ? count - 1 : 1)) % count;
    } else if (f->screen == TV_FRONT_OPTIONS && (key == SDLK_LEFT || key == SDLK_RIGHT)) {
        int dir = key == SDLK_LEFT ? -1 : 1;
        if (f->selection == 0) f->sound_volume = (f->sound_volume + (dir < 0 ? 100 : 25)) % 125;
        else if (f->selection == 1) f->music_volume = (f->music_volume + (dir < 0 ? 100 : 25)) % 125;
        else if (f->selection == 2) cycle_resolution(f, dir);
        else if (f->selection == 3) f->texture_mode = (f->texture_mode + (dir < 0 ? 2 : 1)) % 3;
        else if (f->selection == 4) f->ui_mode = !f->ui_mode;
        else if (f->selection == 5) f->hud_mode = !f->hud_mode;
        else if (f->selection == 6) cycle_draw_distance(f, dir);
        else if (f->selection == 7)
            f->filter_msaa = dir < 0 ? (f->filter_msaa <= 1 ? 8 : f->filter_msaa / 2)
                                     : (f->filter_msaa >= 8 ? 1 : f->filter_msaa * 2);
        else if (f->selection == 8)
            f->filter_anisotropy = dir < 0
                ? (f->filter_anisotropy <= 0 ? 16 : f->filter_anisotropy <= 2 ? 0 : f->filter_anisotropy / 2)
                : (f->filter_anisotropy >= 16 ? 0 : f->filter_anisotropy ? f->filter_anisotropy * 2 : 2);
        else if (f->selection == 9) f->raytracing_mode = (f->raytracing_mode + (dir < 0 ? 2 : 1)) % 3;
        else return TV_FRONT_NONE;
        return TV_FRONT_SETTINGS;
    } else if (f->screen == TV_FRONT_CONTROLS && f->controls_editable
               && (key == SDLK_LEFT || key == SDLK_RIGHT)) {
        int action_rows = f->controls_tab ? TV_PAD_ACTION_COUNT : TV_ACT_COUNT;
        if (f->selection == action_rows) {
            f->controls.invert_pitch = !f->controls.invert_pitch;
            return TV_FRONT_SETTINGS;
        }
        f->controls_tab = !f->controls_tab;
        f->selection = 0;
    } else if (f->screen == TV_FRONT_LEVELS && (key == SDLK_LEFT || key == SDLK_RIGHT)) {
        change_level(f, key == SDLK_LEFT ? -1 : 1);
    } else if (f->screen == TV_FRONT_BRIEFING && (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN)) {
        f->scroll = fmax(0, fmin(briefing_height(f) - 120,
                        f->scroll + (key == SDLK_PAGEUP ? -180 : 180)));
    } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER
               || (key == SDLK_SPACE && (f->screen != TV_FRONT_PILOT || f->selection == 2)
                   && f->screen != TV_FRONT_SAVE && f->screen != TV_FRONT_LOAD)
               || (key == SDLK_F1 && (f->screen == TV_FRONT_BRIEFING || f->screen == TV_FRONT_TACTICAL))) {
        return choose(f);
    }
    return TV_FRONT_NONE;
}

/* --- Controller On-Screen Keyboard (OSK) for Pilot / Save / Wisdom --- */

enum { OSK_ROWS = 4, OSK_COLS = 10 };

/* Special key codes in row 3 columns 7..9: ' ' = space, '\b' = backspace, '\n' = OK. */
static const char osk_grid_upper[OSK_ROWS][OSK_COLS] = {
    {'A','B','C','D','E','F','G','H','I','J'},
    {'K','L','M','N','O','P','Q','R','S','T'},
    {'U','V','W','X','Y','Z','0','1','2','3'},
    {'4','5','6','7','8','9','-',' ','\b','\n'}
};

static const char osk_grid_lower[OSK_ROWS][OSK_COLS] = {
    {'a','b','c','d','e','f','g','h','i','j'},
    {'k','l','m','n','o','p','q','r','s','t'},
    {'u','v','w','x','y','z','0','1','2','3'},
    {'4','5','6','7','8','9','-',' ','\b','\n'}
};

int tv_frontend_text_active(const TvFrontend *f)
{
    if (!f) return 0;
    return f->screen == TV_FRONT_PILOT
        || f->screen == TV_FRONT_WISDOM
        || (f->screen == TV_FRONT_SAVE && f->save_editing);
}

static char *active_text_field(TvFrontend *f, size_t *limit_out)
{
    if (f->screen == TV_FRONT_PILOT && f->selection < 2) {
        *limit_out = sizeof(f->draft.name);
        return f->selection ? f->draft.callsign : f->draft.name;
    }
    if (f->screen == TV_FRONT_SAVE && f->save_editing) {
        *limit_out = sizeof(f->save_description);
        return f->save_description;
    }
    if (f->screen == TV_FRONT_WISDOM) {
        *limit_out = sizeof(f->wisdom_draft);
        return f->wisdom_draft;
    }
    *limit_out = 0;
    return NULL;
}

static void osk_append_char(TvFrontend *f, char ch)
{
    size_t limit = 0;
    char *field = active_text_field(f, &limit);
    if (!field || limit < 2) return;
    size_t len = strlen(field);
    if (len + 1 < limit) {
        field[len] = ch;
        field[len + 1] = '\0';
        f->input_error = 0;
    }
}

static void osk_backspace(TvFrontend *f)
{
    size_t limit = 0;
    char *field = active_text_field(f, &limit);
    if (!field) return;
    size_t len = strlen(field);
    if (len > 0) field[len - 1] = '\0';
    f->input_error = 0;
}

int tv_frontend_osk_move(TvFrontend *f, int dx, int dy)
{
    if (!f || !f->osk_open || !tv_frontend_text_active(f)) return 0;
    if (dx) f->osk_col = (f->osk_col + (dx < 0 ? OSK_COLS - 1 : 1)) % OSK_COLS;
    if (dy) f->osk_row = (f->osk_row + (dy < 0 ? OSK_ROWS - 1 : 1)) % OSK_ROWS;
    return 1;
}

int tv_frontend_osk_button(TvFrontend *f, SDL_GamepadButton button, TvFrontendAction *action_out)
{
    if (action_out) *action_out = TV_FRONT_NONE;
    if (!f || !tv_frontend_text_active(f)) return 0;
    if (!f->osk_open) {
        if (button == SDL_GAMEPAD_BUTTON_WEST) {
            f->osk_open = 1;
            f->osk_row = 0;
            f->osk_col = 0;
            f->osk_lower = 0;
            return 1;
        }
        return 0;
    }
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:    tv_frontend_osk_move(f, 0, -1); return 1;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  tv_frontend_osk_move(f, 0, 1);  return 1;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  tv_frontend_osk_move(f, -1, 0); return 1;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: tv_frontend_osk_move(f, 1, 0);  return 1;
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        osk_backspace(f);
        return 1;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        osk_append_char(f, ' ');
        return 1;
    case SDL_GAMEPAD_BUTTON_NORTH:
        f->osk_lower = !f->osk_lower;
        return 1;
    case SDL_GAMEPAD_BUTTON_EAST:
        f->osk_open = 0;
        return 1;
    case SDL_GAMEPAD_BUTTON_START: {
        TvFrontendAction act = choose(f);
        if (action_out) *action_out = act;
        if (!tv_frontend_text_active(f)) f->osk_open = 0;
        return 1;
    }
    case SDL_GAMEPAD_BUTTON_SOUTH: {
        char ch = f->osk_lower
            ? osk_grid_lower[f->osk_row][f->osk_col]
            : osk_grid_upper[f->osk_row][f->osk_col];
        if (ch == '\b') {
            osk_backspace(f);
        } else if (ch == '\n') {
            TvFrontendAction act = choose(f);
            if (action_out) *action_out = act;
            if (!tv_frontend_text_active(f)) f->osk_open = 0;
        } else {
            osk_append_char(f, ch);
        }
        return 1;
    }
    default:
        return 1;
    }
}

/* --- Interactive Controls Binding Screen (Gamepad helpers) --- */

int tv_frontend_controls_listening(const TvFrontend *f)
{
    return f && f->screen == TV_FRONT_CONTROLS && f->controls_editable && f->controls_listening;
}

int tv_frontend_controls_gamepad_button(TvFrontend *f, SDL_GamepadButton button,
                                        TvFrontendAction *action_out)
{
    if (action_out) *action_out = TV_FRONT_NONE;
    if (!f || f->screen != TV_FRONT_CONTROLS || !f->controls_editable) return 0;
    if (!f->controls_listening) {
        if (button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
            f->controls_tab = !f->controls_tab;
            f->selection = 0;
            return 1;
        }
        return 0;
    }
    if (f->controls_tab == 0) {
        if (button == SDL_GAMEPAD_BUTTON_EAST || button == SDL_GAMEPAD_BUTTON_START)
            f->controls_listening = 0;
        return 1;
    }
    if (button == SDL_GAMEPAD_BUTTON_START) {
        f->controls_listening = 0;
        return 1;
    }
    if (button == SDL_GAMEPAD_BUTTON_BACK)
        return 1;
    if (f->selection >= 0 && f->selection < TV_PAD_ACTION_COUNT) {
        tv_controls_bind_pad(&f->controls,
                             (TvControlAction)(TV_PAD_ACTION_FIRST + f->selection),
                             (int)button);
        f->controls_listening = 0;
        if (action_out) *action_out = TV_FRONT_SETTINGS;
    }
    return 1;
}

int tv_frontend_controls_gamepad_axis(TvFrontend *f, SDL_GamepadAxis axis,
                                      int value, TvFrontendAction *action_out)
{
    if (action_out) *action_out = TV_FRONT_NONE;
    if (!tv_frontend_controls_listening(f) || f->controls_tab != 1) return 0;
    if ((axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
        && value > 16000) {
        int bind = axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? TV_PAD_LT : TV_PAD_RT;
        if (f->selection >= 0 && f->selection < TV_PAD_ACTION_COUNT) {
            tv_controls_bind_pad(&f->controls,
                                 (TvControlAction)(TV_PAD_ACTION_FIRST + f->selection),
                                 bind);
            f->controls_listening = 0;
            if (action_out) *action_out = TV_FRONT_SETTINGS;
        }
        return 1;
    }
    return 0;
}
