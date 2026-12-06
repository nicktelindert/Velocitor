#include "test_pilot.h"

SDL_Keycode tv_test_pilot_frontend_key(const TvFrontend *front, size_t episode, int finishing)
{
    switch (front->screen) {
    case TV_FRONT_PUBLISHER: case TV_FRONT_LOGO: case TV_FRONT_MISSION_COMPLETE:
        return front->time > 1 ? SDLK_SPACE : SDLK_UNKNOWN;
    case TV_FRONT_TITLE:
        return front->time > 2 ? SDLK_SPACE : SDLK_UNKNOWN;
    case TV_FRONT_STORY: case TV_FRONT_BRIEFING: case TV_FRONT_TACTICAL:
    case TV_FRONT_CLOSING: case TV_FRONT_DEBRIEF:
        return front->time > 5 ? SDLK_SPACE : SDLK_UNKNOWN;
    case TV_FRONT_MAIN: case TV_FRONT_PLAY:
        return !finishing && front->time > 2 ? SDLK_SPACE : SDLK_UNKNOWN;
    case TV_FRONT_EPISODES:
        if (front->time <= 2) return SDLK_UNKNOWN;
        return (size_t)front->selection == episode ? SDLK_SPACE : SDLK_DOWN;
    case TV_FRONT_DIFFICULTY:
        return front->time > 2 ? SDLK_SPACE : SDLK_UNKNOWN;
    case TV_FRONT_PILOT:
        if (front->time <= 2 * (front->selection + 1)) return SDLK_UNKNOWN;
        return front->selection < 2 ? SDLK_RETURN : SDLK_SPACE;
    default:
        return SDLK_UNKNOWN;
    }
}
