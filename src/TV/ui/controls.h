#ifndef TV_CONTROLS_H
#define TV_CONTROLS_H

#include <SDL3/SDL.h>
#include <stddef.h>

typedef enum {
    TV_ACT_PITCH_UP = 0,
    TV_ACT_PITCH_DOWN,
    TV_ACT_TURN_LEFT,
    TV_ACT_TURN_RIGHT,
    TV_ACT_THROTTLE_UP,
    TV_ACT_THROTTLE_DOWN,
    TV_ACT_FIRE,
    TV_ACT_AFTERBURNER,
    TV_ACT_PREV_WEAPON,
    TV_ACT_NEXT_WEAPON,
    TV_ACT_CAMERA,
    TV_ACT_SIGHT,
    TV_ACT_COUNT
} TvControlAction;

/* Gamepad binding values: 0..SDL_GAMEPAD_BUTTON_COUNT-1 map directly to
   SDL_GamepadButton; LT/RT represent the analog triggers. */
#define TV_PAD_NONE (-1)
#define TV_PAD_LT   100
#define TV_PAD_RT   101

/* Number of controller-rebindable actions (Fire through Sight). */
#define TV_PAD_ACTION_FIRST TV_ACT_FIRE
#define TV_PAD_ACTION_COUNT (TV_ACT_COUNT - TV_PAD_ACTION_FIRST)

typedef struct {
    SDL_Scancode keys[TV_ACT_COUNT];
    int pad[TV_ACT_COUNT];
    int invert_pitch;
} TvControlBindings;

void tv_controls_defaults(TvControlBindings *b);
const char *tv_controls_action_label(TvControlAction action);
void tv_controls_key_name(SDL_Scancode sc, char *buf, size_t size);
void tv_controls_pad_name(int bind, char *buf, size_t size);

/* Assigns a new keyboard scancode or gamepad binding to an action, swapping
   with any other action that already held that binding so no duplicates arise. */
void tv_controls_bind_key(TvControlBindings *b, TvControlAction action, SDL_Scancode sc);
void tv_controls_bind_pad(TvControlBindings *b, TvControlAction action, int bind);

/* Live gamepad polling helpers for flight loop. */
int tv_controls_pad_active(SDL_Gamepad *pad, int bind);
int tv_controls_pad_matches_button(int bind, SDL_GamepadButton button);

/* Persistence in <dir>/controls.cfg. */
int tv_controls_load(const char *dir, TvControlBindings *b);
int tv_controls_save(const char *dir, const TvControlBindings *b);

#endif
