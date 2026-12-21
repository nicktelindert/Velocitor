#ifndef TV_FRONTEND_H
#define TV_FRONTEND_H

#include "objects.h"
#include "campaign.h"
#include "mods.h"
#include "controls.h"
#include "osk.h"
#include "fighter.h"
#include "savegame.h"
#include "scores.h"
#include <SDL3/SDL.h>

typedef enum {
    TV_FRONT_PUBLISHER, TV_FRONT_LOGO, TV_FRONT_TITLE,
    TV_FRONT_MAIN, TV_FRONT_PLAY, TV_FRONT_LEVELS, TV_FRONT_OPTIONS, TV_FRONT_CONTROLS,
    TV_FRONT_HELP, TV_FRONT_CREDITS,
    TV_FRONT_QUIT, TV_FRONT_RETURN, TV_FRONT_RESTART,
    TV_FRONT_STORY, TV_FRONT_BRIEFING, TV_FRONT_TACTICAL,
    TV_FRONT_FLIGHT, TV_FRONT_DEBRIEF, TV_FRONT_LEVEL_ERROR,
    TV_FRONT_OUTRO, TV_FRONT_CLOSING, TV_FRONT_MISSION_COMPLETE, TV_FRONT_END_MOVIE, TV_FRONT_GAME_OVER,
    TV_FRONT_EPISODES, TV_FRONT_CUSTOM_EPISODES, TV_FRONT_DIFFICULTY, TV_FRONT_PILOT,
    TV_FRONT_SAVE, TV_FRONT_LOAD, TV_FRONT_SCORES, TV_FRONT_WISDOM
} TvFrontendScreen;

/* Picture slots loaded from STARTUP.POD by tv_frontend_load(). The seven
   HELP pages are the original baked help screens shown in the monitor. */
enum { PUBLISHER, LOGO, TITLE, BRIEF, STORY, INST, CONTROLS, CREDITS, REG1, REG2,
       SAVESC, HELP1, HELP2, HELP3, HELP4, HELP5, HELP6, HELP7, TV_PICTURE_COUNT };
#define TV_HELP_PAGES 7

typedef enum {
    TV_FRONT_NONE, TV_FRONT_NEW_GAME, TV_FRONT_RESUME,
    TV_FRONT_EXIT, TV_FRONT_SETTINGS, TV_FRONT_NEXT_LEVEL, TV_FRONT_PLAY_MOVIE, TV_FRONT_SELECT_LEVEL,
    TV_FRONT_RETRY_LEVEL, TV_FRONT_SAVE_GAME, TV_FRONT_LOAD_GAME, TV_FRONT_EDITOR
} TvFrontendAction;

typedef struct {
    unsigned air, ground, organic, tunnels;
} TvDebrief;

#define TV_FRONT_GLYPHS 95
#define TV_FRONT_LINE_CACHE 64

typedef struct {
    size_t episode;
    int is_custom;
    size_t custom_mod_index;
    TvDifficulty difficulty;
    char name[10], callsign[10];
} TvPilotProfile;

typedef struct {
    char text[64];
    int chosen;
    SDL_Color color;
    SDL_Texture *texture;
    int width;
} TvFrontendLine;

typedef struct {
    TvFrontendScreen screen;
    TvFrontendScreen controls_parent;
    int selection, page, has_game, controls_selection;
    int sound_volume, music_volume;
    /* Widescreen display resolution (no 4:3): (0, 0) = Desktop fullscreen,
       or a widescreen W x H preset. desktop_width/height cap the list to
       the active display when non-zero. */
    int resolution_width, resolution_height;
    int desktop_width, desktop_height;
    /* Outdoor terrain & object draw distance in tiles (8/10/16/24/32). */
    int draw_distance;
    /* The native-resolution filter levels (bug list 3): the MSAA sample
       count (1/2/4/8) and the anisotropic filtering level (0..16) that the
       GPU scene renders with while the frame upscale is off. */
    int filter_msaa, filter_anisotropy;
    /* Optional hybrid raytracing: 0 = Off, 1 = Medium, 2 = High. */
    int raytracing_mode;
    /* VSync: 1 = On (Mailbox with FIFO fallback), 0 = Off (Immediate). */
    int vsync;
    /* Optional AI texture quality: 0 = Original (64x64), 1 = High (256x256),
       2 = Ultra (512x512, 2-pass AI downsampled from 1024x1024). */
    int texture_mode;
    /* The front end presentation: 0 = original (the 4:3 letterbox),
       1 = stretch (the per-screen fill). */
    int ui_mode;
    /* The flight HUD style: 0 = classic (the centred original status bar),
       1 = wide (the widescreen atlas HUD). */
    int hud_mode;
    int has_next;
    int has_hidden_episode;
    char level_name[64], briefing_file[64];
    char version[32];
    char load_error[64];
    double time, scroll;
    size_t report_definition, report_object;
    int help_page;
    const TvObjects *objects;
    const TvCampaign *test_campaign;
    const TvModList *mods;
    size_t selected_episode, selected_level;
    TvPilotProfile profile, draft;
    int input_error;
    char *story, *briefing, *closing;
    char leave_movie[64];
    unsigned char movie_palette[768];
    char briefing_model[32], briefing_texture[32];
    unsigned char *font_data;
    size_t font_size;
    unsigned short glyph_width[TV_FRONT_GLYPHS];
    size_t glyph_offset[TV_FRONT_GLYPHS];
    unsigned char *font_data_4x;
    size_t glyph_offset_4x[TV_FRONT_GLYPHS];
    TvFrontendLine lines[TV_FRONT_LINE_CACHE];
    size_t line_count, line_next;
    SDL_Texture *pictures[TV_PICTURE_COUNT];
    SDL_Texture *pixel_text_layer;
    int pixel_text_layer_height;
    TvDebrief debrief;
    int gamepad_active;
    SDL_Keycode held_key;
    int held_mouse;
    /* Original 8-slot DOS save%d.dat browser state (SAVESC.RAW). */
    TvFrontendScreen save_parent;
    int save_slot, last_save_slot;
    int save_editing, save_confirm_delete, save_in_tunnel;
    char save_description[20];
    char save_error[64];
    char save_dir[512];
    char save_fallback_dir[512];
    TvSaveSlotInfo save_slots[TV_SAVE_SLOTS];
    /* Original Top Aces high-score table (score.dat) and Words of Wisdom. */
    TvScoreTable scores;
    int score_rank;
    int scores_to_credits;
    char wisdom_draft[TV_SCORE_WISDOM_SIZE];
    /* Controller on-screen keyboard (OSK) state for text-entry screens. */
    int osk_open;
    TvOsk osk;
    /* Configurable keyboard & Xbox controller bindings (controls.cfg). */
    TvControlBindings controls;
    int controls_editable;
    int controls_tab;
    int controls_listening;
} TvFrontend;

typedef int (*TvFrontendPreview)(void *context, SDL_Renderer *renderer,
                                  const TvFrontend *front, SDL_Rect viewport);

void tv_frontend_track_input(TvFrontend *f, const SDL_Event *event);
void tv_frontend_init(TvFrontend *front, const TvObjects *objects);
int tv_frontend_load(TvFrontend *front, const char *startup, const char *pod,
                      const char *level, SDL_Renderer *renderer);
void tv_frontend_free(TvFrontend *front);
/* Controller on-screen keyboard helpers for Pilot / Save / Wisdom text entry. */
int tv_frontend_text_active(const TvFrontend *front);
int tv_frontend_osk_move(TvFrontend *front, int dx, int dy);
int tv_frontend_osk_button(TvFrontend *front, SDL_GamepadButton button, TvFrontendAction *action_out);
/* Interactive Options -> Controls binding helpers for gamepad input. */
int tv_frontend_controls_listening(const TvFrontend *front);
int tv_frontend_controls_gamepad_button(TvFrontend *front, SDL_GamepadButton button,
                                        TvFrontendAction *action_out);
int tv_frontend_controls_gamepad_axis(TvFrontend *front, SDL_GamepadAxis axis,
                                      int value, TvFrontendAction *action_out);
TvFrontendAction tv_frontend_event(TvFrontend *front, const SDL_Event *event,
                                    int width, int height);
TvFrontendAction tv_frontend_step(TvFrontend *front, double dt);
void tv_frontend_return(TvFrontend *front);
void tv_frontend_controls(TvFrontend *front);
void tv_frontend_set_save_dirs(TvFrontend *front, const char *primary_dir, const char *fallback_dir);
void tv_frontend_refresh_saves(TvFrontend *front);
void tv_frontend_open_save(TvFrontend *front, TvFrontendScreen parent);
void tv_frontend_open_load(TvFrontend *front, TvFrontendScreen parent);
void tv_frontend_open_scores(TvFrontend *front, int to_credits);
int tv_frontend_record_score(TvFrontend *front, int32_t air, int32_t ground, int32_t green);
void tv_frontend_complete(TvFrontend *front, TvDebrief stats);
void tv_frontend_game_over(TvFrontend *front);
TvFrontendAction tv_frontend_movie_done(TvFrontend *front);
void tv_frontend_begin_level(TvFrontend *front, int show_briefing);
int tv_frontend_draw(TvFrontend *front, SDL_Renderer *renderer,
                      TvFrontendPreview preview, void *context);
SDL_FRect tv_frontend_button(int width, int height, int index, int count);

#endif
