#include "osk.h"
#include <string.h>

enum { COLS = 10, ROWS = 4 };
static const char keys[][COLS + 1] = {
    "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ0123", "456789- \b\r", ".,!?':;()\n"
};

void tv_osk_move(TvOsk *osk, int dx, int dy)
{
    int rows = ROWS + osk->multiline;
    osk->col = (osk->col + COLS + SDL_clamp(dx, -1, 1)) % COLS;
    osk->row = (osk->row + rows + SDL_clamp(dy, -1, 1)) % rows;
}

static char key_at(const TvOsk *osk, int row, int col)
{
    char ch = keys[row][col];
    return osk->lower ? (char)SDL_tolower(ch) : ch;
}

TvOskAction tv_osk_button(TvOsk *osk, SDL_GamepadButton button, char *text, size_t capacity)
{
    char ch;
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:    tv_osk_move(osk, 0, -1); return TV_OSK_NONE;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  tv_osk_move(osk, 0, 1); return TV_OSK_NONE;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  tv_osk_move(osk, -1, 0); return TV_OSK_NONE;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: tv_osk_move(osk, 1, 0); return TV_OSK_NONE;
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: ch = '\b'; break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: ch = ' '; break;
    case SDL_GAMEPAD_BUTTON_NORTH: osk->lower = !osk->lower; return TV_OSK_NONE;
    case SDL_GAMEPAD_BUTTON_EAST: return TV_OSK_CLOSE;
    case SDL_GAMEPAD_BUTTON_START: return TV_OSK_ACCEPT;
    case SDL_GAMEPAD_BUTTON_SOUTH: ch = key_at(osk, osk->row, osk->col); break;
    default: return TV_OSK_NONE;
    }
    if (ch == '\r') return TV_OSK_ACCEPT;
    if (!text || !capacity) return TV_OSK_NONE;
    size_t n = strlen(text);
    if (ch == '\b') {
        if (!n) return TV_OSK_NONE;
        do { --n; } while (n && ((unsigned char)text[n] & 0xc0) == 0x80);
        text[n] = '\0';
    } else {
        if (n + 1 >= capacity) return TV_OSK_NONE;
        text[n] = ch;
        text[n + 1] = '\0';
    }
    return TV_OSK_EDIT;
}

static int label(SDL_Renderer *r, float x, float y, float sx, float sy,
                 const char *text, SDL_Color color)
{
    float gx = 0.68f * sx, gy = 0.80f * sy;
    return SDL_SetRenderScale(r, gx, gy)
        && SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a)
        && SDL_RenderDebugText(r, x / gx - strlen(text) * 4.0f, y / gy, text);
}

int tv_osk_draw(const TvOsk *osk, SDL_Renderer *r, float x, float y, float sx, float sy)
{
    const SDL_Color orange = {226, 137, 65, 255}, green = {172, 216, 164, 255};
    const SDL_Color white = {255, 255, 255, 255}, dark = {10, 12, 14, 255};
    int rows = ROWS + osk->multiline;
    SDL_FRect bg = {x, y, 204 * sx, (22 + rows * 13) * sy};
    SDL_FRect border = {x - sx, y - sy, bg.w + 2 * sx, bg.h + 2 * sy};
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawColor(r, 140, 172, 140, 255) || !SDL_RenderFillRect(r, &border)
        || !SDL_SetRenderDrawColor(r, 10, 16, 18, 240) || !SDL_RenderFillRect(r, &bg)) return 0;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < COLS; ++col) {
            char ch = key_at(osk, row, col);
            char single[] = {ch, 0};
            const char *name = ch == ' ' ? "SP" : ch == '\b' ? "BS" :
                               ch == '\r' ? "OK" : ch == '\n' ? "NL" : single;
            int selected = row == osk->row && col == osk->col;
            float cx = x + (7 + col * 19) * sx, cy = y + (7 + row * 13) * sy;
            if (selected) {
                SDL_FRect hi = {cx - 1.5f * sx, cy - 1.5f * sy, 18 * sx, 11.5f * sy};
                if (!SDL_SetRenderScale(r, 1, 1)
                    || !SDL_SetRenderDrawColor(r, orange.r, orange.g, orange.b, 255)
                    || !SDL_RenderFillRect(r, &hi)) return 0;
            }
            if (!label(r, cx + 8.5f * sx, cy + sy, sx, sy, name,
                       selected ? dark : name[1] ? orange : white)) return 0;
        }
    }
    const char *hint = osk->lower ? "A:TYPE X:DEL Y:ABC B:BACK MENU:OK"
                                  : "A:TYPE X:DEL Y:abc B:BACK MENU:OK";
    return label(r, x + bg.w / 2, y + bg.h - 11 * sy, sx, sy, hint, green)
        && SDL_SetRenderScale(r, 1, 1);
}
