#include "frontend.h"
#include "flight.h"
#include "hud.h"
#include "text_resource.h"

#include <png.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TITLE, MENU, BRIEF, STORY };
static const SDL_Color green = {172, 216, 164, 255}, orange = {226, 137, 65, 255};
static const TvDifficulty difficulties[] = {
    TV_DIFFICULTY_EASY, TV_DIFFICULTY_NORMAL, TV_DIFFICULTY_HARD, TV_DIFFICULTY_TERMINAL
};

static void screen(TvFrontend *f, TvFrontendScreen next)
{
    f->screen = next;
    f->selection = f->page = 0;
    f->time = f->scroll = 0;
}

void tv_frontend_controls(TvFrontend *f)
{
    if (f->screen == TV_FRONT_CONTROLS) return;
    f->controls_parent = f->screen;
    f->controls_selection = f->selection;
    screen(f, TV_FRONT_CONTROLS);
}

static TvFrontendAction close_controls(TvFrontend *f)
{
    screen(f, f->controls_parent);
    f->selection = f->controls_selection;
    return f->screen == TV_FRONT_FLIGHT ? TV_FRONT_RESUME : TV_FRONT_NONE;
}

void tv_frontend_init(TvFrontend *f, const TvObjects *objects)
{
    *f = (TvFrontend){.screen = TV_FRONT_INTRO, .objects = objects,
        .sound_volume = 100, .music_volume = 100, .fullscreen = 1, .enhanced_textures = 1};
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
    case TV_FRONT_INTRO: screen(f, TV_FRONT_TITLE); break;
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
    if (f->screen == TV_FRONT_INTRO && f->time >= 2) return advance(f);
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

static int item_count(const TvFrontend *f)
{
    switch (f->screen) {
    case TV_FRONT_MAIN: return 5;
    case TV_FRONT_PLAY: return (f->has_game ? 3 : 2) + (f->test_campaign != NULL);
    case TV_FRONT_GAME_OVER: return 2;
    case TV_FRONT_EPISODES: case TV_FRONT_PILOT: return 3;
    case TV_FRONT_DIFFICULTY: return 4;
    case TV_FRONT_LEVELS: return f->test_campaign ? 4 : 0;
    case TV_FRONT_OPTIONS: return 6;
    case TV_FRONT_QUIT: case TV_FRONT_RETURN: case TV_FRONT_RESTART: return 2;
    default: return 0;
    }
}

SDL_FRect tv_frontend_button(int width, int height, int index, int count)
{
    float scale = (float)fmin(width / 1280.0, height / 720.0);
    float h = height / scale;
    return (SDL_FRect){80 * scale, (h * .38f + index * fminf(66, (h * .52f) / count)) * scale,
        470 * scale, 54 * scale};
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

static const TvVoxEntry *selected_level(const TvFrontend *f)
{
    if (!f->test_campaign || f->selected_episode >= 3
        || f->selected_level >= f->test_campaign->episodes[f->selected_episode].entry_count) {
        fprintf(stderr, "Invalid test level selection\n");
        return NULL;
    }
    return &f->test_campaign->episodes[f->selected_episode].entries[f->selected_level];
}

static void change_level(TvFrontend *f, int direction)
{
    if (!selected_level(f)) return;
    if (f->selection == 0) {
        f->selected_episode = (f->selected_episode + (direction < 0 ? 2 : 1)) % 3;
        f->selected_level = 0;
    } else if (f->selection == 1) {
        size_t count = f->test_campaign->episodes[f->selected_episode].entry_count;
        f->selected_level = (f->selected_level + (direction < 0 ? count - 1 : 1)) % count;
    }
}

static TvFrontendAction choose(TvFrontend *f)
{
    switch (f->screen) {
    case TV_FRONT_EPISODES:
        f->draft.episode = (size_t)f->selection;
        screen(f, TV_FRONT_DIFFICULTY);
        f->selection = 1;
        break;
    case TV_FRONT_DIFFICULTY:
        f->draft.difficulty = difficulties[f->selection];
        screen(f, TV_FRONT_PILOT);
        break;
    case TV_FRONT_PILOT:
        f->input_error = 0;
        if (f->selection < 2) { ++f->selection; break; }
        if (!f->draft.name[0] || strspn(f->draft.name, " ") == strlen(f->draft.name))
            SDL_strlcpy(f->draft.name, "John Doe", sizeof(f->draft.name));
        if (!f->draft.callsign[0] || strspn(f->draft.callsign, " ") == strlen(f->draft.callsign))
            SDL_strlcpy(f->draft.callsign, "Ice Man", sizeof(f->draft.callsign));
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
            TV_FRONT_CONTROLS, TV_FRONT_CREDITS, TV_FRONT_QUIT};
        if (pages[f->selection] == TV_FRONT_CONTROLS) tv_frontend_controls(f);
        else screen(f, pages[f->selection]);
        if (f->screen == TV_FRONT_PLAY && f->has_game) f->selection = 1;
        if (f->screen == TV_FRONT_QUIT) f->selection = 1;
        break;
    }
    case TV_FRONT_PLAY:
        if (!f->selection) {
            if (f->has_game) {
                screen(f, TV_FRONT_RESTART);
                f->selection = 1;
            } else return new_game(f);
        } else if (f->has_game && f->selection == 1) {
            screen(f, TV_FRONT_FLIGHT);
            return TV_FRONT_RESUME;
        } else if (f->test_campaign && f->selection == (f->has_game ? 2 : 1)) {
            f->selected_episode = f->test_campaign->episode;
            f->selected_level = f->test_campaign->level;
            screen(f, TV_FRONT_LEVELS);
        } else screen(f, TV_FRONT_MAIN);
        break;
    case TV_FRONT_LEVELS:
        if (f->selection < 2) change_level(f, 1);
        else if (f->selection == 2) {
            if (!selected_level(f)) break;
            f->has_game = 1;
            screen(f, TV_FRONT_STORY);
            return TV_FRONT_SELECT_LEVEL;
        } else screen(f, TV_FRONT_PLAY);
        break;
    case TV_FRONT_OPTIONS:
        if (f->selection == 0) f->sound_volume = (f->sound_volume + 25) % 125;
        else if (f->selection == 1) f->music_volume = (f->music_volume + 25) % 125;
        else if (f->selection == 2) f->fullscreen = !f->fullscreen;
        else if (f->selection == 3) f->enhanced_textures = !f->enhanced_textures;
        else if (f->selection == 4) {
            tv_frontend_controls(f);
        }
        else screen(f, TV_FRONT_MAIN);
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
    case TV_FRONT_CONTROLS: return close_controls(f);
    case TV_FRONT_CREDITS: screen(f, TV_FRONT_MAIN); break;
    default: return advance(f);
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
    if (e->type == SDL_EVENT_KEY_UP && e->key.key == f->held_key) {
        f->held_key = SDLK_UNKNOWN;
        return TV_FRONT_NONE;
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        f->held_mouse = 0;
        return TV_FRONT_NONE;
    }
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
    if (f->screen <= TV_FRONT_TITLE) return advance(f);
    if (key == SDLK_F1 && f->screen >= TV_FRONT_MAIN && f->screen <= TV_FRONT_RESTART) {
        if (f->screen == TV_FRONT_CONTROLS) return close_controls(f);
        tv_frontend_controls(f);
        return TV_FRONT_NONE;
    }
    if (key == SDLK_ESCAPE) {
        switch (f->screen) {
        case TV_FRONT_EPISODES: screen(f, TV_FRONT_PLAY); break;
        case TV_FRONT_DIFFICULTY:
            screen(f, TV_FRONT_EPISODES); f->selection = (int)f->draft.episode; break;
        case TV_FRONT_PILOT:
            screen(f, TV_FRONT_DIFFICULTY);
            for (int i = 0; i < 4; ++i) if (difficulties[i] == f->draft.difficulty) f->selection = i;
            break;
        case TV_FRONT_MAIN: screen(f, TV_FRONT_QUIT); f->selection = 1; break;
        case TV_FRONT_FLIGHT: tv_frontend_return(f); break;
        case TV_FRONT_RETURN: screen(f, TV_FRONT_FLIGHT); return TV_FRONT_RESUME;
        case TV_FRONT_STORY: case TV_FRONT_CLOSING: case TV_FRONT_MISSION_COMPLETE:
            return advance(f);
        case TV_FRONT_OUTRO: case TV_FRONT_END_MOVIE: break;
        case TV_FRONT_BRIEFING: case TV_FRONT_TACTICAL:
            screen(f, TV_FRONT_FLIGHT); return TV_FRONT_RESUME;
        case TV_FRONT_DEBRIEF: return advance(f);
        case TV_FRONT_CONTROLS: return close_controls(f);
        case TV_FRONT_RESTART: screen(f, TV_FRONT_PLAY); break;
        case TV_FRONT_LEVELS: screen(f, TV_FRONT_PLAY); break;
        default: screen(f, TV_FRONT_MAIN); break;
        }
    } else if ((key == SDLK_Y || key == SDLK_N)
               && (f->screen == TV_FRONT_RETURN || f->screen == TV_FRONT_QUIT
                   || f->screen == TV_FRONT_RESTART)) {
        f->selection = key == SDLK_Y ? 0 : 1;
        return choose(f);
    } else if (f->screen == TV_FRONT_PILOT && key == SDLK_BACKSPACE && f->selection < 2) {
        char *field = f->selection ? f->draft.callsign : f->draft.name;
        size_t length = strlen(field);
        if (length) field[length - 1] = 0;
        f->input_error = 0;
    } else if (count && (key == SDLK_UP || key == SDLK_DOWN || (key == SDLK_TAB && f->screen == TV_FRONT_PILOT))) {
        f->selection = (f->selection + (key == SDLK_UP ? count - 1 : 1)) % count;
    } else if (f->screen == TV_FRONT_LEVELS && (key == SDLK_LEFT || key == SDLK_RIGHT)) {
        change_level(f, key == SDLK_LEFT ? -1 : 1);
    } else if (f->screen == TV_FRONT_BRIEFING && (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN)) {
        f->scroll = fmax(0, fmin(briefing_height(f) - 120,
                        f->scroll + (key == SDLK_PAGEUP ? -180 : 180)));
    } else if (key == SDLK_RETURN || (key == SDLK_SPACE && (f->screen != TV_FRONT_PILOT || f->selection == 2))
               || (key == SDLK_F1 && (f->screen == TV_FRONT_BRIEFING || f->screen == TV_FRONT_TACTICAL))) {
        return choose(f);
    }
    return TV_FRONT_NONE;
}

static SDL_Texture *picture(const char *path, const TvPod *pod, SDL_Renderer *renderer,
                             const char *name, const unsigned char *palette, int width, int height)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    unsigned char *pixels = NULL;
    SDL_Surface *surface = NULL;
    SDL_Texture *texture = NULL;
    int x, y;
    if (!entry || entry->size != (unsigned)width * height) goto done;
    pixels = malloc(entry->size);
    surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!pixels || !surface || !tv_pod_read_entry(path, entry, pixels, entry->size)) goto done;
    for (y = 0; y < height; ++y) {
        Uint32 *row = (Uint32 *)((unsigned char *)surface->pixels + y * surface->pitch);
        for (x = 0; x < width; ++x) {
            const unsigned char *rgb = &palette[pixels[y * width + x] * 3];
            row[x] = SDL_MapSurfaceRGBA(surface, rgb[0], rgb[1], rgb[2], 255);
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (texture && !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR)) {
        SDL_DestroyTexture(texture);
        texture = NULL;
    }
done:
    if (!texture) fprintf(stderr, "Cannot load menu image %s: %s\n", name, SDL_GetError());
    free(pixels);
    SDL_DestroySurface(surface);
    return texture;
}

static int read_palette(const char *path, const TvPod *pod, const char *name, unsigned char palette[768])
{
    const TvPodEntry *e = tv_pod_find(pod, name);
    if (!e || e->size != 768 || !tv_pod_read_entry(path, e, palette, 768)) {
        fprintf(stderr, "Cannot load menu palette: %s\n", name);
        return 0;
    }
    return 1;
}

static SDL_Texture *bundled_picture(SDL_Renderer *renderer, const char *name)
{
    const char *base = SDL_GetBasePath();
    char *path = NULL;
    png_image image = {.version = PNG_IMAGE_VERSION};
    SDL_Surface *surface = NULL;
    SDL_Texture *texture = NULL;
    if (!base) {
        fprintf(stderr, "Cannot locate bundled artwork %s: %s\n", name, SDL_GetError()); goto done;
    }
    size_t size = strlen(base) + strlen("assets/") + strlen(name) + 1;
    path = malloc(size);
    if (!path) { fprintf(stderr, "Cannot allocate bundled artwork path\n"); goto done; }
    snprintf(path, size, "%sassets/%s", base, name);
    if (!png_image_begin_read_from_file(&image, path)) {
        fprintf(stderr, "Cannot read bundled artwork %s: %s\n", path, image.message); goto done;
    }
    if (!image.width || !image.height || image.width > 8192 || image.height > 8192) {
        fprintf(stderr, "Invalid bundled artwork dimensions: %s (%ux%u)\n", path, image.width, image.height);
        goto done;
    }
    image.format = PNG_FORMAT_RGBA;
    surface = SDL_CreateSurface((int)image.width, (int)image.height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot allocate bundled artwork %s: %s\n", path, SDL_GetError()); goto done;
    }
    if (!png_image_finish_read(&image, NULL, surface->pixels, surface->pitch, NULL)) {
        fprintf(stderr, "Cannot decode bundled artwork %s: %s\n", path, image.message); goto done;
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR)) {
        fprintf(stderr, "Cannot create bundled artwork %s: %s\n", path, SDL_GetError());
        SDL_DestroyTexture(texture); texture = NULL;
    }
done:
    png_image_free(&image);
    SDL_DestroySurface(surface);
    free(path);
    return texture;
}

static char *read_body(TextFile *text, const char *callsign)
{
    char line[522];
    size_t length = 0, capacity = text->size + 1;
    char *body = calloc(capacity, 1);
    if (!body) { fprintf(stderr, "Cannot allocate briefing text\n"); return NULL; }
    for (;;) {
        size_t start = text->position;
        size_t i;
        if (!tv_next_line(text, line, sizeof(line) - 10)) {
            if (text->position == start
                || (text->position > start && text->data[text->position - 1] == 0x1a)) break;
            fprintf(stderr, "Malformed or overlong briefing text line\n");
            free(body);
            return NULL;
        }
        if (!strcmp(line, ".")) break;
        char *marker = callsign ? strchr(line, '$') : NULL;
        if (marker) SDL_strlcpy(marker, callsign, sizeof(line) - (size_t)(marker - line));
        size_t needed = length + strlen(line) + 2;
        if (needed > capacity) {
            char *grown = realloc(body, needed);
            if (!grown) { fprintf(stderr, "Cannot expand briefing text\n"); free(body); return NULL; }
            body = grown; capacity = needed;
        }
        for (i = 0; line[i]; ++i) {
            unsigned char c = (unsigned char)line[i];
            if (c < 32 || c > 126) {
                fprintf(stderr, "Unsupported briefing text character: %u\n", c);
                free(body);
                return NULL;
            }
            body[length++] = (char)toupper(c);
        }
        body[length++] = '\n';
    }
    body[length] = 0;
    return body;
}

int tv_frontend_load(TvFrontend *f, const char *startup, const char *path,
                      const char *level, SDL_Renderer *renderer)
{
    static const char *names[] = {"ART\\BRIEF.RAW", "ART\\VEL2.RAW"};
    TvPod pod = {0}, data = {0};
    TextFile descriptor = {0}, text = {0};
    unsigned char palette[768];
    char name[33], line[128], briefing[64] = "", story[64] = "null", closing[64] = "null";
    int i, ok = 0;
    if (!tv_pod_read(startup, &pod) || !tv_pod_read(path, &data)) {
        fprintf(stderr, "Cannot open frontend archives\n"); goto done;
    }
    if (!read_palette(startup, &pod, "ART\\VGA.ACT", palette)) goto done;
    memcpy(f->movie_palette, palette, sizeof(f->movie_palette));
    f->pictures[TITLE] = bundled_picture(renderer, "velocitor-title.png");
    f->pictures[MENU] = bundled_picture(renderer, "velocitor-menu.png");
    if (!f->pictures[TITLE] || !f->pictures[MENU]) goto done;
    for (i = 0; i < 2; ++i) {
        f->pictures[BRIEF + i] = picture(startup, &pod, renderer, names[i], palette, 320, 200);
        if (!f->pictures[BRIEF + i]) goto done;
    }
    if (!tv_resource_name(name, "LEVELS\\", level)
        || !tv_read_text(path, &data, name, &descriptor)) goto done;
    SDL_strlcpy(f->level_name, level, sizeof(f->level_name));
    f->leave_movie[0] = 0;
    for (i = 0; i <= 27; ++i) {
        if (!tv_next_line(&descriptor, line, sizeof(line))) {
            if (i >= 22) break;
            fprintf(stderr, "Invalid frontend level descriptor: %s\n", level); goto done;
        }
        if (i == 1) SDL_strlcpy(briefing, line, sizeof(briefing));
        if (i == 24 && SDL_strcasecmp(line, "null"))
            SDL_strlcpy(f->leave_movie, line, sizeof(f->leave_movie));
        if (i == 26) SDL_strlcpy(story, line, sizeof(story));
        if (i == 27) SDL_strlcpy(closing, line, sizeof(closing));
    }
    SDL_strlcpy(f->briefing_file, briefing, sizeof(f->briefing_file));
    if (!SDL_strcasecmp(briefing, "null.txt")) {
        f->briefing = calloc(1, 1);
        if (!f->briefing) goto done;
    } else {
        if (!tv_resource_name(name, "DATA\\", briefing)
            || !tv_read_text(path, &data, name, &text)
            || !tv_next_line(&text, f->briefing_model, sizeof(f->briefing_model))
            || !tv_next_line(&text, f->briefing_texture, sizeof(f->briefing_texture))) goto done;
        f->briefing = read_body(&text, f->profile.callsign[0] ? f->profile.callsign : "Ice Man");
        free(text.data);
        text = (TextFile){0};
    }
    if (!f->briefing) goto done;
    if (!SDL_strcasecmp(story, "null")) {
        f->story = calloc(1, 1);
    } else {
        if (!tv_resource_name(name, "DATA\\", story)
            || !tv_read_text(path, &data, name, &text)) goto done;
        f->story = read_body(&text, NULL);
    }
    if (!f->story) goto done;
    free(text.data);
    text = (TextFile){0};
    if (!SDL_strcasecmp(closing, "null")) {
        f->closing = calloc(1, 1);
    } else {
        if (!tv_resource_name(name, "DATA\\", closing)
            || !tv_read_text(path, &data, name, &text)) goto done;
        f->closing = read_body(&text, NULL);
    }
    if (!f->closing) goto done;
    ok = 1;
done:
    free(text.data);
    free(descriptor.data);
    tv_pod_free(&pod);
    tv_pod_free(&data);
    if (!ok) {
        fprintf(stderr, "Cannot load frontend resources for %s\n", level);
        tv_frontend_free(f);
    }
    return ok;
}

void tv_frontend_free(TvFrontend *f)
{
    int i;
    for (i = 0; i < 4; ++i) SDL_DestroyTexture(f->pictures[i]);
    free(f->story);
    free(f->briefing);
    free(f->closing);
    *f = (TvFrontend){0};
}

static int label(SDL_Renderer *r, float x, float y, float scale, const char *text, SDL_Color color)
{
    return tv_hud_draw_text(r, x, y, scale, text, color);
}

static int body(SDL_Renderer *r, const char *text, float x, float y,
                 float width, float bottom, float scale, size_t limit)
{
    char line[128];
    size_t pos = 0;
    int columns = (int)(width / (7 * scale));
    if (columns > 126) columns = 126;
    while (text[pos] && pos < limit && y < bottom) {
        size_t n = 0, last_space = 0, start = pos;
        while (text[pos] && text[pos] != '\n' && n < (size_t)columns && pos < limit) {
            if (text[pos] == ' ') last_space = n + 1;
            line[n++] = (char)toupper((unsigned char)text[pos++]);
        }
        if (n == (size_t)columns && text[pos] && text[pos] != '\n' && last_space) {
            n = last_space;
            pos = start + n;
        }
        line[n] = 0;
        if (y >= 0 && !label(r, x, y, scale, line, green)) return 0;
        if (text[pos] == '\n') ++pos;
        y += scale * 10;
    }
    return 1;
}

static int background(const TvFrontend *f, SDL_Renderer *r, int image, int width, int height, int contain)
{
    float w, h;
    if (!SDL_GetTextureSize(f->pictures[image], &w, &h)) {
        fprintf(stderr, "Cannot query frontend artwork: %s\n", SDL_GetError()); return 0;
    }
    /* Original 320x200 DOS artwork uses non-square pixels for a 4:3 presentation. */
    double aspect = image == BRIEF || image == STORY ? 4.0 / 3 : (double)w / h;
    float scale = (float)(contain ? fmin(width / aspect, height) : fmax(width / aspect, height));
    SDL_FRect dst = {(float)((width - aspect * scale) / 2), (height - scale) / 2,
                     (float)(aspect * scale), scale};
    return SDL_SetRenderDrawColor(r, 0, 0, 0, 255) && SDL_RenderClear(r)
        && SDL_RenderTexture(r, f->pictures[image], NULL, &dst);
}

int tv_frontend_draw(const TvFrontend *f, SDL_Renderer *r, TvFrontendPreview preview, void *context)
{
    int width, height, count = item_count(f), i, ok = 0;
    float scale, vw, vh;
    const char *title = "MAIN MENU";
    char option[4][96], stats[512];
    const char *items[6] = {0};
    SDL_Rect clip = {0};
    if (!SDL_GetCurrentRenderOutputSize(r, &width, &height)) return 0;
    if (f->screen == TV_FRONT_INTRO) {
        scale = (float)fmin(width / 1280.0, height / 720.0);
        return SDL_SetRenderDrawColor(r, 4, 12, 14, 255) && SDL_RenderClear(r)
            && label(r, (width - 9 * 7 * 10 * scale) / 2, height / 2 - 35 * scale,
                     10 * scale, "VELOCITOR", green);
    }
    if (f->screen == TV_FRONT_TITLE) return background(f, r, TITLE, width, height, 1);
    if (!background(f, r, f->screen == TV_FRONT_STORY || f->screen == TV_FRONT_CLOSING
            || f->screen == TV_FRONT_CREDITS ? STORY :
            f->screen >= TV_FRONT_BRIEFING && f->screen != TV_FRONT_GAME_OVER
                && f->screen != TV_FRONT_EPISODES && f->screen != TV_FRONT_DIFFICULTY ? BRIEF : MENU,
            width, height, 0)) return 0;
    scale = (float)fmin(width / 1280.0, height / 720.0);
    vw = width / scale; vh = height / scale;
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        || !SDL_SetRenderDrawColor(r, 4, 12, 14, 180) || !SDL_RenderFillRect(r, NULL)
        || !SDL_SetRenderScale(r, scale, scale)) return 0;
    if (!label(r, 80, 60, 7, "VELOCITOR", green)
        || !label(r, 82, 116, 2, "FLIGHT OPERATIONS", orange)) goto done;
    switch (f->screen) {
    case TV_FRONT_EPISODES:
        title = "SELECT MISSION";
        items[0] = "ONE: TACTICAL STRIKE";
        items[1] = "TWO: HEAVY FIRE";
        items[2] = "THREE: THE MAD GOD";
        break;
    case TV_FRONT_DIFFICULTY:
        title = "SELECT DIFFICULTY LEVEL";
        items[0] = "EASY"; items[1] = "NORMAL"; items[2] = "HARD"; items[3] = "TERMINAL";
        break;
    case TV_FRONT_PILOT: {
        title = "PILOT REGISTRATION";
        snprintf(option[0], sizeof(option[0]), "NAME: %s%s", f->draft.name, f->selection == 0 ? "_" : "");
        snprintf(option[1], sizeof(option[1]), "CALL SIGN: %s%s", f->draft.callsign, f->selection == 1 ? "_" : "");
        for (int field = 0; field < 2; ++field)
            for (size_t c = 0; option[field][c]; ++c) option[field][c] = (char)toupper((unsigned char)option[field][c]);
        items[0] = option[0]; items[1] = option[1]; items[2] = "START MISSION";
        SDL_FRect frame = {vw - 480, 210, 400, 260};
        SDL_Rect viewport = {(int)((frame.x + 14) * scale), (int)((frame.y + 14) * scale),
            (int)((frame.w - 28) * scale), (int)((frame.h - 28) * scale)};
        if (!tv_hud_draw_panel(r, frame) || !SDL_SetRenderScale(r, 1, 1)) goto done;
        if (preview && !preview(context, r, f, viewport)) goto done;
        if (!SDL_SetRenderScale(r, scale, scale)
            || !label(r, 80, vh - 110, 2, f->input_error
                ? "USE LETTERS, NUMBERS, SPACES OR - . _ '."
                : "UP TO 9 CHARACTERS PER FIELD. BACKSPACE TO EDIT.", f->input_error ? orange : green)
            || !label(r, 80, vh - 80, 2, "ENTER / TAB - NEXT FIELD   EMPTY - USE DEFAULT NAME", green)) goto done;
        break;
    }
    case TV_FRONT_GAME_OVER:
        title = "GAME OVER";
        items[0] = "RETRY LEVEL"; items[1] = "MAIN MENU";
        break;
    case TV_FRONT_MAIN:
        items[0] = "PLAY GAME"; items[1] = "OPTIONS"; items[2] = "INSTRUCTIONS";
        items[3] = "CREDITS"; items[4] = "QUIT";
        break;
    case TV_FRONT_PLAY:
        title = "PLAY GAME";
        items[0] = "NEW GAME";
        items[1] = f->has_game ? "RESUME GAME" : "BACK";
        items[2] = "BACK";
        if (f->test_campaign) {
            items[f->has_game ? 2 : 1] = "LEVEL SELECTION";
            items[f->has_game ? 3 : 2] = "BACK";
        }
        break;
    case TV_FRONT_LEVELS: {
        const TvVoxEntry *entry = selected_level(f);
        if (!entry) goto done;
        title = "TEST LEVEL SELECTION";
        snprintf(option[0], sizeof(option[0]), "EPISODE: %zu / 3", f->selected_episode + 1);
        snprintf(option[1], sizeof(option[1]), "LEVEL: %s", entry->level_name);
        for (size_t n = 0; option[1][n]; ++n) option[1][n] = (char)toupper((unsigned char)option[1][n]);
        items[0] = option[0]; items[1] = option[1]; items[2] = "START LEVEL"; items[3] = "BACK";
        if (!label(r, 80, vh - 100, 2, "LEFT / RIGHT OR ENTER: CHANGE SELECTION", green)) goto done;
        break;
    }
    case TV_FRONT_OPTIONS:
        title = "OPTIONS";
        snprintf(option[0], sizeof(option[0]), "SOUND FX: %d%%", f->sound_volume);
        snprintf(option[1], sizeof(option[1]), "MUSIC: %d%%", f->music_volume);
        snprintf(option[2], sizeof(option[2]), "DISPLAY: %s", f->fullscreen ? "FULLSCREEN" : "WINDOWED");
        snprintf(option[3], sizeof(option[3]), "TEXTURES: %s", f->enhanced_textures ? "ENHANCED" : "ORIGINAL");
        items[0] = option[0]; items[1] = option[1]; items[2] = option[2];
        items[3] = option[3]; items[4] = "CONTROLS"; items[5] = "BACK";
        break;
    case TV_FRONT_QUIT: title = "QUIT GAME?"; items[0] = "YES - QUIT"; items[1] = "NO - BACK"; break;
    case TV_FRONT_RETURN: title = "RETURN TO MENU?"; items[0] = "YES"; items[1] = "NO"; break;
    case TV_FRONT_RESTART: title = "REPLACE CURRENT GAME?"; items[0] = "YES - NEW GAME"; items[1] = "NO - BACK"; break;
    case TV_FRONT_CONTROLS:
        title = "CURRENT CONTROLS";
        if (!body(r, "ARROWS: TURN AND PITCH\nW / S: THROTTLE\nALT: AFTERBURNER\nSPACE: FIRE\n1 - 7: SELECT WEAPON\nC: COCKPIT / CHASE CAMERA\nX: CROSSHAIR   N: NEXT NAV POINT\nF6: TEXTURES   F7: ROUNDED TERRAIN\nF1: CONTROLS   ESC: RETURN TO MENU\n\nF1 / ENTER / ESC: BACK",
                  80, 270, vw - 160, vh - 70, 2.4f, SIZE_MAX)) goto done;
        break;
    case TV_FRONT_CREDITS:
        title = "CREDITS";
        if (!body(r, "TERMINAL VELOCITY\nORIGINAL GAME: TERMINAL REALITY, INC.\nCOPYRIGHT 1995 TERMINAL REALITY, INC.\n\nVELOCITOR\nA MODERN PORT USING YOUR ORIGINAL GAME DATA.\n\nHIGH SCORES ARE NOT IMPLEMENTED YET.\n\nENTER OR ESC: BACK",
                  80, 280, vw - 160, vh - 70, 2.5f, SIZE_MAX)) goto done;
        break;
    case TV_FRONT_LEVEL_ERROR:
        title = "LEVEL LOADING STOPPED";
        snprintf(stats, sizeof(stats), "CANNOT LOAD: %s\n\nTHIS LEVEL COULD NOT BE INITIALIZED.\nSEE THE TERMINAL OUTPUT FOR THE EXACT ERROR.\nNO LEVELS HAVE BEEN SKIPPED.\n\nENTER OR ESC: RETURN TO MENU", f->load_error);
        if (!body(r, stats, 80, 280, vw - 160, vh - 70, 2.5f, SIZE_MAX)) goto done;
        break;
    case TV_FRONT_STORY: case TV_FRONT_CLOSING:
        title = "TRANSMISSION";
        if (!body(r, f->screen == TV_FRONT_CLOSING ? f->closing : f->story,
                  80, 265, vw - 160, vh - 90, f->screen == TV_FRONT_CLOSING ? 2.2f : 2.6f,
                  (size_t)(f->time * 70))) goto done;
        break;
    case TV_FRONT_MISSION_COMPLETE:
        title = "MISSION COMPLETE";
        break;
    case TV_FRONT_BRIEFING: case TV_FRONT_TACTICAL: case TV_FRONT_DEBRIEF: {
        SDL_FRect frame = {vw - 480, 210, 400, 260};
        SDL_Rect viewport = {(int)((frame.x + 14) * scale), (int)((frame.y + 14) * scale),
            (int)((frame.w - 28) * scale), (int)((frame.h - 28) * scale)};
        const char *text = f->briefing;
        float y = 282, text_width = vw - 620, text_scale = 3;
        size_t limit = SIZE_MAX;
        title = f->screen == TV_FRONT_BRIEFING ? "MISSION BRIEFING" :
            f->screen == TV_FRONT_TACTICAL ? "TACTICAL REPORT" : "MISSION DEBRIEFING";
        if (!tv_hud_draw_panel(r, frame)) goto done;
        if (!SDL_SetRenderScale(r, 1, 1)) goto done;
        if (preview && (f->screen == TV_FRONT_TACTICAL || f->briefing_model[0])
            && !preview(context, r, f, viewport)) goto done;
        if (!SDL_SetRenderScale(r, scale, scale)) goto done;
        if (f->screen == TV_FRONT_TACTICAL) {
            text = f->objects->definitions[f->objects->objects[f->report_object].definition].description;
            limit = (size_t)(f->time * 24);
        } else if (f->screen == TV_FRONT_DEBRIEF) {
            char organic[64] = "";
            if (f->debrief.organic)
                snprintf(organic, sizeof(organic), "ORGANIC ENTITIES DESTROYED: %u\n\n", f->debrief.organic);
            char level[64];
            size_t n;
            SDL_strlcpy(level, f->level_name, sizeof(level));
            for (n = 0; level[n]; ++n) level[n] = (char)toupper((unsigned char)level[n]);
            snprintf(stats, sizeof(stats), "AIR TARGETS DESTROYED: %u\n\nGROUND TARGETS DESTROYED: %u\n\n%sTUNNELS FOUND: %u\n\n%s COMPLETE.\n%s",
                f->debrief.air, f->debrief.ground, organic, f->debrief.tunnels, level,
                f->has_next ? "CONTINUE TO THE NEXT LEVEL." : "CAMPAIGN COMPLETE.");
            text = stats;
            text_scale = 2.6f;
        } else {
            y -= (float)f->scroll;
        }
        clip = (SDL_Rect){80, 270, (int)text_width, (int)(vh - 370)};
        if (!SDL_SetRenderClipRect(r, &clip)
            || !body(r, text, 80, y, text_width, vh - 100, text_scale, limit)
            || !SDL_SetRenderClipRect(r, NULL)) goto done;
        break;
    }
    default: break;
    }
    if (!label(r, 80, 205, 2.4f, title, orange)) goto done;
    for (i = 0; i < count; ++i) {
        SDL_FRect b = tv_frontend_button(width, height, i, count);
        b.x /= scale; b.y /= scale; b.w /= scale; b.h /= scale;
        if (!tv_hud_draw_panel(r, b)
            || !label(r, b.x + 26, b.y + 20, 3, items[i], i == f->selection ? orange : green))
            goto done;
        if (i == f->selection) {
            if (!tv_hud_draw_panel_outline(r, b, orange)) goto done;
        }
    }
    if (f->screen == TV_FRONT_STORY || f->screen == TV_FRONT_CLOSING || f->screen == TV_FRONT_BRIEFING
        || f->screen == TV_FRONT_TACTICAL || f->screen == TV_FRONT_DEBRIEF) {
        if (!label(r, 80, vh - 60, 2, f->screen == TV_FRONT_DEBRIEF ?
                (f->has_next ? "ENTER / SPACE - NEXT LEVEL" : "ENTER / SPACE - RETURN TO MENU")
                : "SPACE - CONTINUE   ESC - SKIP", green)) goto done;
    } else if (count && !label(r, 80, vh - 32, 1.8f,
                              "UP / DOWN - SELECT   ENTER - CONFIRM   ESC - BACK", green)) goto done;
    ok = 1;
done:
    if (!SDL_SetRenderClipRect(r, NULL) || !SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    if (!ok) fprintf(stderr, "Cannot draw frontend screen %d: %s\n", f->screen, SDL_GetError());
    return ok;
}
