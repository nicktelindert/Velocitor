#include "controls.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const action_labels[TV_ACT_COUNT] = {
    "PITCH UP",
    "PITCH DOWN",
    "TURN LEFT",
    "TURN RIGHT",
    "THROTTLE UP",
    "THROTTLE DN",
    "FIRE WEAPON",
    "AFTERBURNER",
    "PREV WEAPON",
    "NEXT WEAPON",
    "CAMERA VIEW",
    "TARGET SIGHT"
};

static const char *const action_cfg_keys[TV_ACT_COUNT] = {
    "pitch_up",
    "pitch_down",
    "turn_left",
    "turn_right",
    "throttle_up",
    "throttle_down",
    "fire",
    "afterburner",
    "prev_weapon",
    "next_weapon",
    "camera",
    "sight"
};

void tv_controls_defaults(TvControlBindings *b)
{
    int i;
    if (!b) return;
    memset(b, 0, sizeof(*b));
    for (i = 0; i < TV_ACT_COUNT; ++i)
        b->pad[i] = TV_PAD_NONE;

    b->keys[TV_ACT_PITCH_UP]      = SDL_SCANCODE_UP;
    b->keys[TV_ACT_PITCH_DOWN]    = SDL_SCANCODE_DOWN;
    b->keys[TV_ACT_TURN_LEFT]     = SDL_SCANCODE_LEFT;
    b->keys[TV_ACT_TURN_RIGHT]    = SDL_SCANCODE_RIGHT;
    b->keys[TV_ACT_THROTTLE_UP]   = SDL_SCANCODE_W;
    b->keys[TV_ACT_THROTTLE_DOWN] = SDL_SCANCODE_S;
    b->keys[TV_ACT_FIRE]          = SDL_SCANCODE_SPACE;
    b->keys[TV_ACT_AFTERBURNER]   = SDL_SCANCODE_LALT;
    b->keys[TV_ACT_PREV_WEAPON]   = SDL_SCANCODE_Q;
    b->keys[TV_ACT_NEXT_WEAPON]   = SDL_SCANCODE_E;
    b->keys[TV_ACT_CAMERA]        = SDL_SCANCODE_C;
    b->keys[TV_ACT_SIGHT]         = SDL_SCANCODE_X;

    b->pad[TV_ACT_FIRE]           = TV_PAD_RT;
    b->pad[TV_ACT_AFTERBURNER]    = TV_PAD_LT;
    b->pad[TV_ACT_PREV_WEAPON]    = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    b->pad[TV_ACT_NEXT_WEAPON]    = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    b->pad[TV_ACT_CAMERA]         = SDL_GAMEPAD_BUTTON_NORTH;
    b->pad[TV_ACT_SIGHT]          = SDL_GAMEPAD_BUTTON_WEST;

    b->invert_pitch = 0;
}

const char *tv_controls_action_label(TvControlAction action)
{
    if (action < 0 || action >= TV_ACT_COUNT) return "";
    return action_labels[action];
}

void tv_controls_key_name(SDL_Scancode sc, char *buf, size_t size)
{
    const char *short_name = NULL;
    if (!buf || !size) return;
    switch (sc) {
    case SDL_SCANCODE_UNKNOWN:   short_name = "---"; break;
    case SDL_SCANCODE_UP:        short_name = "UP"; break;
    case SDL_SCANCODE_DOWN:      short_name = "DOWN"; break;
    case SDL_SCANCODE_LEFT:      short_name = "LEFT"; break;
    case SDL_SCANCODE_RIGHT:     short_name = "RIGHT"; break;
    case SDL_SCANCODE_SPACE:     short_name = "SPACE"; break;
    case SDL_SCANCODE_LALT:      short_name = "LALT"; break;
    case SDL_SCANCODE_RALT:      short_name = "RALT"; break;
    case SDL_SCANCODE_LCTRL:     short_name = "LCTRL"; break;
    case SDL_SCANCODE_RCTRL:     short_name = "RCTRL"; break;
    case SDL_SCANCODE_LSHIFT:    short_name = "LSHIFT"; break;
    case SDL_SCANCODE_RSHIFT:    short_name = "RSHIFT"; break;
    case SDL_SCANCODE_RETURN:    short_name = "ENTER"; break;
    case SDL_SCANCODE_KP_ENTER:  short_name = "KP ENT"; break;
    case SDL_SCANCODE_BACKSPACE: short_name = "BKSP"; break;
    case SDL_SCANCODE_TAB:       short_name = "TAB"; break;
    case SDL_SCANCODE_PAGEUP:    short_name = "PGUP"; break;
    case SDL_SCANCODE_PAGEDOWN:  short_name = "PGDN"; break;
    case SDL_SCANCODE_INSERT:    short_name = "INS"; break;
    case SDL_SCANCODE_DELETE:    short_name = "DEL"; break;
    default: break;
    }
    if (short_name) {
        SDL_strlcpy(buf, short_name, size);
        return;
    }
    {
        const char *name = SDL_GetScancodeName(sc);
        size_t i = 0;
        if (!name || !name[0]) {
            SDL_strlcpy(buf, "---", size);
            return;
        }
        while (name[i] && i + 1 < size && i < 10) {
            buf[i] = (char)toupper((unsigned char)name[i]);
            ++i;
        }
        buf[i] = '\0';
    }
}

void tv_controls_pad_name(int bind, char *buf, size_t size)
{
    const char *name = "---";
    if (!buf || !size) return;
    switch (bind) {
    case TV_PAD_LT:                          name = "LT"; break;
    case TV_PAD_RT:                          name = "RT"; break;
    case SDL_GAMEPAD_BUTTON_SOUTH:           name = "A"; break;
    case SDL_GAMEPAD_BUTTON_EAST:            name = "B"; break;
    case SDL_GAMEPAD_BUTTON_WEST:            name = "X"; break;
    case SDL_GAMEPAD_BUTTON_NORTH:           name = "Y"; break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:   name = "LB"; break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:  name = "RB"; break;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:      name = "L3"; break;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:     name = "R3"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_UP:         name = "D-UP"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:       name = "D-DN"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:       name = "D-LT"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:      name = "D-RT"; break;
    case SDL_GAMEPAD_BUTTON_BACK:            name = "VIEW"; break;
    case SDL_GAMEPAD_BUTTON_START:           name = "MENU"; break;
    default: break;
    }
    SDL_strlcpy(buf, name, size);
}

static int parse_pad_name(const char *s)
{
    if (!s || !s[0] || !SDL_strcasecmp(s, "---") || !SDL_strcasecmp(s, "NONE"))
        return TV_PAD_NONE;
    if (!SDL_strcasecmp(s, "LT"))    return TV_PAD_LT;
    if (!SDL_strcasecmp(s, "RT"))    return TV_PAD_RT;
    if (!SDL_strcasecmp(s, "A"))     return SDL_GAMEPAD_BUTTON_SOUTH;
    if (!SDL_strcasecmp(s, "B"))     return SDL_GAMEPAD_BUTTON_EAST;
    if (!SDL_strcasecmp(s, "X"))     return SDL_GAMEPAD_BUTTON_WEST;
    if (!SDL_strcasecmp(s, "Y"))     return SDL_GAMEPAD_BUTTON_NORTH;
    if (!SDL_strcasecmp(s, "LB"))    return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    if (!SDL_strcasecmp(s, "RB"))    return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    if (!SDL_strcasecmp(s, "L3"))    return SDL_GAMEPAD_BUTTON_LEFT_STICK;
    if (!SDL_strcasecmp(s, "R3"))    return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    if (!SDL_strcasecmp(s, "D-UP"))  return SDL_GAMEPAD_BUTTON_DPAD_UP;
    if (!SDL_strcasecmp(s, "D-DN"))  return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    if (!SDL_strcasecmp(s, "D-LT"))  return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    if (!SDL_strcasecmp(s, "D-RT"))  return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    if (!SDL_strcasecmp(s, "VIEW"))  return SDL_GAMEPAD_BUTTON_BACK;
    if (!SDL_strcasecmp(s, "MENU"))  return SDL_GAMEPAD_BUTTON_START;
    return TV_PAD_NONE;
}

void tv_controls_bind_key(TvControlBindings *b, TvControlAction action, SDL_Scancode sc)
{
    int i;
    SDL_Scancode prev;
    if (!b || action < 0 || action >= TV_ACT_COUNT || sc == SDL_SCANCODE_UNKNOWN) return;
    prev = b->keys[action];
    if (prev == sc) return;
    for (i = 0; i < TV_ACT_COUNT; ++i) {
        if (i != (int)action && b->keys[i] == sc) {
            b->keys[i] = prev;
            break;
        }
    }
    b->keys[action] = sc;
}

void tv_controls_bind_pad(TvControlBindings *b, TvControlAction action, int bind)
{
    int i, prev;
    if (!b || action < TV_PAD_ACTION_FIRST || action >= TV_ACT_COUNT || bind == TV_PAD_NONE)
        return;
    prev = b->pad[action];
    if (prev == bind) return;
    for (i = TV_PAD_ACTION_FIRST; i < TV_ACT_COUNT; ++i) {
        if (i != (int)action && b->pad[i] == bind) {
            b->pad[i] = prev;
            break;
        }
    }
    b->pad[action] = bind;
}

int tv_controls_pad_active(SDL_Gamepad *pad, int bind)
{
    if (!pad || bind == TV_PAD_NONE) return 0;
    if (bind == TV_PAD_LT)
        return SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8000;
    if (bind == TV_PAD_RT)
        return SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000;
    if (bind >= 0 && bind < SDL_GAMEPAD_BUTTON_COUNT)
        return SDL_GetGamepadButton(pad, (SDL_GamepadButton)bind) ? 1 : 0;
    return 0;
}

int tv_controls_pad_matches_button(int bind, SDL_GamepadButton button)
{
    return bind >= 0 && bind < SDL_GAMEPAD_BUTTON_COUNT && bind == (int)button;
}

static void controls_cfg_path(const char *dir, char *out, size_t size)
{
    size_t len;
    if (!dir || !dir[0] || !out || !size) {
        if (out && size) out[0] = '\0';
        return;
    }
    len = strlen(dir);
    if (dir[len - 1] == '/' || dir[len - 1] == '\\')
        snprintf(out, size, "%scontrols.cfg", dir);
    else
        snprintf(out, size, "%s/controls.cfg", dir);
}

int tv_controls_load(const char *dir, TvControlBindings *b)
{
    char path[1024], line[128];
    FILE *f;
    if (!b) return 0;
    tv_controls_defaults(b);
    if (!dir || !dir[0]) return 1;
    controls_cfg_path(dir, path, sizeof(path));
    f = fopen(path, "r");
    if (!f) return 1;
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '='), *val;
        size_t vlen;
        int i;
        if (!eq) continue;
        *eq = '\0';
        val = eq + 1;
        vlen = strlen(val);
        while (vlen && (val[vlen - 1] == '\n' || val[vlen - 1] == '\r' || val[vlen - 1] == ' '))
            val[--vlen] = '\0';
        if (!strcmp(line, "invert_pitch")) {
            b->invert_pitch = atoi(val) ? 1 : 0;
            continue;
        }
        for (i = 0; i < TV_ACT_COUNT; ++i) {
            char kbuf[48];
            snprintf(kbuf, sizeof(kbuf), "%s_key", action_cfg_keys[i]);
            if (!strcmp(line, kbuf)) {
                SDL_Scancode sc = SDL_GetScancodeFromName(val);
                if (sc != SDL_SCANCODE_UNKNOWN) b->keys[i] = sc;
                break;
            }
            if (i >= TV_PAD_ACTION_FIRST) {
                snprintf(kbuf, sizeof(kbuf), "%s_pad", action_cfg_keys[i]);
                if (!strcmp(line, kbuf)) {
                    int pb = parse_pad_name(val);
                    if (pb != TV_PAD_NONE) b->pad[i] = pb;
                    break;
                }
            }
        }
    }
    fclose(f);
    return 1;
}

int tv_controls_save(const char *dir, const TvControlBindings *b)
{
    char path[1024];
    FILE *f;
    int i;
    if (!b) return 0;
    if (!dir || !dir[0]) return 1;
    SDL_CreateDirectory(dir);
    controls_cfg_path(dir, path, sizeof(path));
    f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "invert_pitch=%d\n", b->invert_pitch ? 1 : 0);
    for (i = 0; i < TV_ACT_COUNT; ++i) {
        const char *kname = SDL_GetScancodeName(b->keys[i]);
        if (kname && kname[0])
            fprintf(f, "%s_key=%s\n", action_cfg_keys[i], kname);
        if (i >= TV_PAD_ACTION_FIRST) {
            char pbuf[16];
            tv_controls_pad_name(b->pad[i], pbuf, sizeof(pbuf));
            fprintf(f, "%s_pad=%s\n", action_cfg_keys[i], pbuf);
        }
    }
    fclose(f);
    return 1;
}
