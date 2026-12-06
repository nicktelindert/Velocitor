#include "frontend.h"
#include "flight.h"
#include "hud.h"
#include "text_resource.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PUBLISHER, LOGO, TITLE, BRIEF, STORY, INST, CONTROLS, CREDITS, REG1, REG2, SAVESC };
enum { FONT_FIRST = 32, FONT_HEIGHT = 23 };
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

void tv_frontend_init(TvFrontend *f, const TvObjects *objects)
{
    *f = (TvFrontend){.screen = TV_FRONT_PUBLISHER, .objects = objects,
        .sound_volume = 100, .music_volume = 100, .fullscreen = 1, .enhanced_textures = 1};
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
    case TV_FRONT_EPISODES: return 3;
    case TV_FRONT_PILOT: return 2;
    case TV_FRONT_DIFFICULTY: return 4;
    case TV_FRONT_LEVELS: return f->test_campaign ? 4 : 0;
    case TV_FRONT_OPTIONS: return 5;
    case TV_FRONT_QUIT: case TV_FRONT_RETURN: case TV_FRONT_RESTART: return 2;
    default: return 0;
    }
}

static SDL_FRect original_button(int width, int height, int index)
{
    /* Original menus: centered 23px lines inside the 320x200 art. */
    float scale = (float)fmin(width / 320.0, height / 200.0);
    float offset = (float)((height / scale - 200) / 2);
    return (SDL_FRect){20 * scale, (offset + 48 + index * 23) * scale, 280 * scale, 25 * scale};
}

SDL_FRect tv_frontend_button(int width, int height, int index, int count)
{
    (void)count;
    return original_button(width, height, index);
}

static SDL_FRect menu_button(const TvFrontend *f, int width, int height, int index, int count)
{
    (void)f;
    return tv_frontend_button(width, height, index, count);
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
        if (f->selection < 1) { ++f->selection; break; }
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
        else if (f->selection == 4) tv_frontend_controls(f);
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
            SDL_FRect r = menu_button(f, w, h, i, count);
            if (SDL_PointInRectFloat(&point, &r)) f->selection = i;
        }
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.button == SDL_BUTTON_LEFT && !f->held_mouse) {
        f->held_mouse = 1;
        if (count) {
            int i;
            SDL_FPoint p = {(float)e->button.x, (float)e->button.y};
            for (i = 0; i < count; ++i) {
                SDL_FRect r = menu_button(f, w, h, i, count);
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

static int parse_font(const unsigned char *index, size_t index_size, size_t font_size,
                      unsigned short widths[TV_FRONT_GLYPHS], size_t offsets[TV_FRONT_GLYPHS])
{
    size_t i = 0, count = 0, offset = 0;
    while (i < index_size) {
        size_t width = 0;
        while (i < index_size && isspace(index[i])) ++i;
        if (i == index_size) break;
        if (count == TV_FRONT_GLYPHS || !isdigit(index[i])) return 0;
        while (i < index_size && isdigit(index[i])) {
            width = width * 10 + (size_t)(index[i++] - '0');
            if (width > 320) return 0;
        }
        if ((i < index_size && !isspace(index[i])) || !width
            || width * FONT_HEIGHT > font_size - offset) return 0;
        widths[count] = (unsigned short)width;
        offsets[count] = offset;
        ++count;
        offset += width * FONT_HEIGHT;
    }
    return count == TV_FRONT_GLYPHS && offset == font_size;
}

static int load_font(TvFrontend *f, const char *startup, const TvPod *pod)
{
    const TvPodEntry *index_entry = tv_pod_find(pod, "STARTUP\\FONT.NDX");
    const TvPodEntry *font_entry = tv_pod_find(pod, "STARTUP\\FONT.BIN");
    unsigned char *index = NULL, *font = NULL;
    if (!index_entry || !font_entry || index_entry->size > 4096
        || font_entry->size > TV_FRONT_GLYPHS * 320 * FONT_HEIGHT) {
        fprintf(stderr, "Missing or invalid original menu font resources\n");
        return 0;
    }
    index = malloc(index_entry->size ? index_entry->size : 1);
    font = malloc(font_entry->size ? font_entry->size : 1);
    if (!index || !font
        || !tv_pod_read_entry(startup, index_entry, index, index_entry->size)
        || !tv_pod_read_entry(startup, font_entry, font, font_entry->size)
        || !parse_font(index, index_entry->size, font_entry->size,
                       f->glyph_width, f->glyph_offset)) {
        fprintf(stderr, "Cannot read original menu font resources\n");
        free(index);
        free(font);
        return 0;
    }
    free(f->font_data);
    f->font_data = font;
    f->font_size = font_entry->size;
    free(index);
    return 1;
}

static SDL_Texture *font_text(SDL_Renderer *renderer, const TvFrontend *f,
                              const char *text, int chosen, SDL_Color color,
                              int *texture_width)
{
    SDL_Surface *surface;
    SDL_Texture *texture;
    size_t i, width = 0;
    int x = 1;
    if (!f->font_data) return NULL;
    for (i = 0; text[i]; ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < FONT_FIRST || ch >= FONT_FIRST + TV_FRONT_GLYPHS) return NULL;
        width += f->glyph_width[ch - FONT_FIRST];
    }
    if (!width || width > 2048) return NULL;
    surface = SDL_CreateSurface((int)width + 2, FONT_HEIGHT + 2, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return NULL;
    if (!SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0))) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    for (i = 0; text[i]; ++i) {
        const unsigned char ch = (unsigned char)text[i];
        size_t glyph = ch - FONT_FIRST, gw = f->glyph_width[glyph], goff = f->glyph_offset[glyph];
        size_t row, col;
        for (row = 0; row < FONT_HEIGHT; ++row) {
            for (col = 0; col < gw; ++col) {
                int dx, dy;
                if (!f->font_data[goff + row * gw + col]) continue;
                if (!color.a) {
                    for (dy = -1; dy <= 1; ++dy)
                        for (dx = -1; dx <= 1; ++dx) {
                            Uint32 *pixels = (Uint32 *)((unsigned char *)surface->pixels
                                               + (row + 1 + dy) * surface->pitch);
                            pixels[x + (int)col + dx] = SDL_MapSurfaceRGBA(surface, 0, 0, 0, 255);
                        }
                }
            }
        }
        for (row = 0; row < FONT_HEIGHT; ++row) {
            Uint32 *pixels = (Uint32 *)((unsigned char *)surface->pixels + (row + 1) * surface->pitch);
            for (col = 0; col < gw; ++col) {
                unsigned value = f->font_data[goff + row * gw + col];
                unsigned index = chosen ? value >> 3 : value >> 4;
                SDL_Color ink = color.a ? color : (SDL_Color){
                    f->movie_palette[index * 3], f->movie_palette[index * 3 + 1],
                    f->movie_palette[index * 3 + 2], 255};
                if (value) pixels[x + (int)col] = SDL_MapSurfaceRGBA(surface,
                    ink.r, ink.g, ink.b, value);
            }
        }
        x += (int)gw;
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) return NULL;
    if (!SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND)
        || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) {
        SDL_DestroyTexture(texture);
        return NULL;
    }
    *texture_width = (int)width + 2;
    return texture;
}

static SDL_Texture *menu_line(TvFrontend *f, SDL_Renderer *renderer, const char *text,
                              int chosen, SDL_Color color, int *width)
{
    size_t i, slot;
    SDL_Texture *texture;
    for (i = 0; i < f->line_count; ++i)
        if (f->lines[i].chosen == chosen && f->lines[i].color.r == color.r
            && f->lines[i].color.g == color.g && f->lines[i].color.b == color.b
            && f->lines[i].color.a == color.a && !strcmp(f->lines[i].text, text)) {
            *width = f->lines[i].width;
            return f->lines[i].texture;
        }
    texture = font_text(renderer, f, text, chosen, color, width);
    if (!texture) return NULL;
    if (f->line_count < TV_FRONT_LINE_CACHE) {
        slot = f->line_count++;
    } else {
        slot = f->line_next;
        f->line_next = (f->line_next + 1) % TV_FRONT_LINE_CACHE;
        SDL_DestroyTexture(f->lines[slot].texture);
    }
    SDL_strlcpy(f->lines[slot].text, text, sizeof(f->lines[slot].text));
    f->lines[slot].chosen = chosen;
    f->lines[slot].color = color;
    f->lines[slot].texture = texture;
    f->lines[slot].width = *width;
    return texture;
}

static char *read_body(TextFile *text, const char *callsign, int uppercase)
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
            body[length++] = (char)(uppercase ? toupper(c) : c);
        }
        body[length++] = '\n';
    }
    body[length] = 0;
    return body;
}

int tv_frontend_load(TvFrontend *f, const char *startup, const char *path,
                      const char *level, SDL_Renderer *renderer)
{
    static const char *names[] = {"ART\\PUBLISH.RAW", "ART\\TRILOGO.RAW", "ART\\TITLE.RAW",
        "ART\\BRIEF.RAW", "ART\\VEL2.RAW", "ART\\INST.RAW", "ART\\CONTROLS.RAW",
        "ART\\CREDITS.RAW", "ART\\REG1.RAW", "ART\\REG2.RAW", "ART\\SAVESC.RAW"};
    TvPod pod = {0}, data = {0};
    TextFile descriptor = {0}, text = {0};
    unsigned char palette[768], special[768];
    char name[33], line[128], briefing[64] = "", story[64] = "null", closing[64] = "null";
    int i, ok = 0;
    if (!tv_pod_read(startup, &pod) || !tv_pod_read(path, &data)) {
        fprintf(stderr, "Cannot open frontend archives\n"); goto done;
    }
    if (!read_palette(startup, &pod, "ART\\VGA.ACT", palette)) goto done;
    memcpy(f->movie_palette, palette, sizeof(f->movie_palette));
    for (i = 0; i < 11; ++i) {
        const unsigned char *colors = palette;
        int w = 320, h = 200;
        if (i == PUBLISHER || i == LOGO || i == REG1 || i == REG2) {
            const char *act = i == PUBLISHER ? "ART\\PUBLISH.ACT" :
                i == LOGO ? "ART\\TRILOGO.ACT" : i == REG1 ? "ART\\REG1.ACT" : "ART\\REG2.ACT";
            if (!read_palette(startup, &pod, act, special)) goto done;
            colors = special;
        }
        if (i == CONTROLS) { w = 256; h = 256; }
        f->pictures[i] = picture(startup, &pod, renderer, names[i], colors, w, h);
        if (!f->pictures[i]) goto done;
    }
    if (!load_font(f, startup, &pod))
        fprintf(stderr, "Original menu font unavailable; using fallback text\n");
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
        f->briefing = read_body(&text, f->profile.callsign[0] ? f->profile.callsign : "Ice Man", 1);
        free(text.data);
        text = (TextFile){0};
    }
    if (!f->briefing) goto done;
    if (!SDL_strcasecmp(story, "null")) {
        f->story = calloc(1, 1);
    } else {
        if (!tv_resource_name(name, "DATA\\", story)
            || !tv_read_text(path, &data, name, &text)) goto done;
        f->story = read_body(&text, NULL, 0);
    }
    if (!f->story) goto done;
    free(text.data);
    text = (TextFile){0};
    if (!SDL_strcasecmp(closing, "null")) {
        f->closing = calloc(1, 1);
    } else {
        if (!tv_resource_name(name, "DATA\\", closing)
            || !tv_read_text(path, &data, name, &text)) goto done;
        f->closing = read_body(&text, NULL, 0);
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
    for (i = 0; i < 11; ++i) SDL_DestroyTexture(f->pictures[i]);
    SDL_DestroyTexture(f->pixel_text_layer);
    for (i = 0; i < (int)f->line_count; ++i) SDL_DestroyTexture(f->lines[i].texture);
    free(f->font_data);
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
                 float width, float bottom, float scale, size_t limit, SDL_Color color)
{
    char line[128];
    size_t pos = 0;
    int columns = (int)(width / (7 * scale));
    if (columns > 126) columns = 126;
    while (text[pos] && pos < limit && y < bottom) {
        size_t n = 0, last_space = 0, start = pos;
        while (text[pos] && text[pos] != '\n' && n < (size_t)columns && pos < limit) {
            if (text[pos] == ' ') last_space = n + 1;
            line[n++] = text[pos++];
        }
        if (n == (size_t)columns && text[pos] && text[pos] != '\n' && last_space) {
            n = last_space;
            pos = start + n;
        }
        line[n] = 0;
        if (y >= 0 && !label(r, x, y, scale, line, color)) return 0;
        if (text[pos] == '\n') ++pos;
        y += scale * 10;
    }
    return 1;
}

/* Render original-style fixed-width VGA text into a 640x360 16:9 overlay.
   The overlay is scaled as a texture afterwards, so the native 8x8 glyphs
   retain their DOS pixel proportions at every output resolution. */
static int pixel_body(SDL_Renderer *r, const char *text, float x, float y,
                      float width, float bottom, size_t limit, SDL_Color color)
{
    char line[256];
    size_t pos = 0;
    int columns = (int)(width / SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE);
    if (columns > (int)sizeof(line) - 1) columns = (int)sizeof(line) - 1;
    if (columns < 1) columns = 1;
    if (!SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a)) return 0;
    while (pos < limit && text[pos] && y + 8 <= bottom) {
        size_t n = 0, last_space = 0, start = pos;
        while (pos < limit && text[pos] && text[pos] != '\n' && n < (size_t)columns) {
            if (text[pos] == ' ') last_space = n + 1;
            line[n++] = text[pos++];
        }
        if (n == (size_t)columns && pos < limit && text[pos] && text[pos] != '\n' && last_space) {
            n = last_space;
            pos = start + n;
        }
        line[n] = '\0';
        if (n && !SDL_RenderDebugText(r, x, y, line)) return 0;
        if (text[pos] == '\n') ++pos;
        y += 11;
    }
    return 1;
}

static int draw_pixel_text_layer(TvFrontend *f, SDL_Renderer *r, int width, int height,
                                 const char *text, size_t limit, int transmission,
                                 float scroll)
{
    int ok = 0, target_active = 0;
    SDL_FRect destination = {0, 0, (float)width, (float)height};
    if (!f->pixel_text_layer) {
        f->pixel_text_layer = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32,
                                                SDL_TEXTUREACCESS_TARGET, 640, 360);
        if (!f->pixel_text_layer
            || !SDL_SetTextureBlendMode(f->pixel_text_layer, SDL_BLENDMODE_BLEND)) {
            fprintf(stderr, "Cannot create original text overlay: %s\n", SDL_GetError());
            return 0;
        }
    }
    if (!SDL_SetRenderTarget(r, f->pixel_text_layer)) goto done;
    target_active = 1;
    if (!SDL_SetRenderViewport(r, NULL) || !SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)
        || !SDL_SetRenderDrawColor(r, 0, 0, 0, 0) || !SDL_RenderClear(r)) goto done;
    if (transmission) {
        if (!pixel_body(r, text, 16, 13, 470, 350, limit,
                        (SDL_Color){205, 216, 240, 255})) goto done;
    } else {
        /* BRIEF.RAW's lower text aperture in the 640x360 composition. Keep
           scrolling lines clipped to this black display, never the bezel. */
        SDL_Rect text_panel = {122, 266, 398, 58};
        if (!SDL_SetRenderClipRect(r, &text_panel)
            || !pixel_body(r, text, 128, 268 - scroll * .5f, 392, 324,
                           limit, green)
            || !SDL_SetRenderClipRect(r, NULL)) goto done;
    }
    if (!SDL_SetRenderTarget(r, NULL)) goto done;
    target_active = 0;
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        || !SDL_RenderTexture(r, f->pixel_text_layer, NULL, &destination)) goto done;
    ok = 1;
done:
    if (target_active && !SDL_SetRenderTarget(r, NULL)) ok = 0;
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderViewport(r, NULL)
        || !SDL_SetRenderClipRect(r, NULL)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    if (!ok) fprintf(stderr, "Cannot draw original pixel text: %s\n", SDL_GetError());
    return ok;
}

static int background(const TvFrontend *f, SDL_Renderer *r, int image, int width, int height,
                      int contain, double aspect)
{
    float w, h;
    if (!SDL_GetTextureSize(f->pictures[image], &w, &h)) {
        fprintf(stderr, "Cannot query frontend artwork: %s\n", SDL_GetError()); return 0;
    }
    /* Original 320x200 DOS artwork uses non-square pixels for a 4:3 presentation. */
    float scale = (float)(contain ? fmin(width / aspect, height) : fmax(width / aspect, height));
    SDL_FRect dst = {(float)((width - aspect * scale) / 2), (height - scale) / 2,
                     (float)(aspect * scale), scale};
    return SDL_SetRenderDrawColor(r, 0, 0, 0, 255) && SDL_RenderClear(r)
        && SDL_RenderTexture(r, f->pictures[image], NULL, &dst);
}

static SDL_Color palette_color(const unsigned char *palette, unsigned index)
{
    return (SDL_Color){palette[index * 3], palette[index * 3 + 1],
                       palette[index * 3 + 2], 255};
}

static int menu_rect(SDL_Renderer *r, float x, float y, float w, float h, SDL_Color color)
{
    SDL_FRect rect = {x, y, w, h};
    return SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a)
        && SDL_RenderFillRect(r, &rect);
}

static void option_lines(const TvFrontend *f, char option[4][96], const char *items[5])
{
    snprintf(option[0], 96, "SOUND FX: %d%%", f->sound_volume);
    snprintf(option[1], 96, "MUSIC: %d%%", f->music_volume);
    snprintf(option[2], 96, "DISPLAY: %s", f->fullscreen ? "Full" : "Window");
    snprintf(option[3], 96, "TEXTURES: %s", f->enhanced_textures ? "Modern" : "Classic");
    items[0] = option[0];
    items[1] = option[1];
    items[2] = option[2];
    items[3] = option[3];
    items[4] = "CONTROLS";
}

/* Reproduces the DOS front end: a title band, frame and centred 23px font
   lines over title.raw, with the picture mixed 50/50 with palette 8. */
static int original_menu(TvFrontend *f, SDL_Renderer *r, int width, int height,
                         const char *title, const char *const *items, int count,
                         const char *body_text, const char *hint, const char *hint2)
{
    const unsigned char *palette = f->movie_palette;
    SDL_Color mix = palette_color(palette, 8), band = palette_color(palette, 100);
    SDL_Color frame = palette_color(palette, 16), text = palette_color(palette, 7);
    const float band_h = 32, line_gap = 23, box_y = 10, margin = 8;
    SDL_Texture *heading, *lines[6] = {0};
    int heading_width = 0, line_width[6] = {0};
    float scale = (float)fmin(width / 320.0, height / 200.0);
    float offset, max_width = 0, box_x, box_w, line_y, box_h;
    int i, ok = 0;
    if (scale <= 0) return 0;
    if (count > 6) count = 6;
    offset = (float)((height / scale - 200) / 2);
    heading = menu_line(f, r, title, 1, (SDL_Color){0, 0, 0, 0}, &heading_width);
    if (heading_width > max_width) max_width = (float)heading_width;
    for (i = 0; i < count; ++i) {
        lines[i] = menu_line(f, r, items[i], i == f->selection, (SDL_Color){0, 0, 0, 0},
                             &line_width[i]);
        if (line_width[i] > max_width) max_width = (float)line_width[i];
    }
    if (body_text) {
        box_w = 300;
    } else {
        box_w = fmaxf(240, max_width + 2 * margin);
        if (box_w > 312) box_w = 312;
    }
    box_x = (320 - box_w) / 2;
    line_y = box_y + band_h + 6;
    if (body_text) {
        box_h = 188 - box_y;
    } else {
        box_h = line_y + (count - 1) * line_gap + FONT_HEIGHT + 2 + margin - box_y;
        if (box_h < 140) box_h = 140;
        if (box_h > 188 - box_y) box_h = 188 - box_y;
    }
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        || !SDL_SetRenderScale(r, scale, scale)) return 0;
    mix.a = 128;
    if (!menu_rect(r, box_x, box_y + offset, box_w, box_h, mix)
        || !menu_rect(r, box_x, box_y + offset, box_w, band_h, band)
        || !menu_rect(r, box_x, box_y + offset, box_w, 2, frame)
        || !menu_rect(r, box_x, box_y + offset + band_h, box_w, 2, frame)
        || !menu_rect(r, box_x, box_y + offset + box_h - 2, box_w, 2, frame)
        || !menu_rect(r, box_x, box_y + offset, 2, box_h, frame)
        || !menu_rect(r, box_x + box_w - 2, box_y + offset, 2, box_h, frame)) goto done;
    {
        float y = box_y + offset + (band_h - (FONT_HEIGHT + 2)) / 2;
        if (heading) {
            SDL_FRect dst = {box_x + (box_w - heading_width) / 2.0f, y,
                (float)heading_width, FONT_HEIGHT + 2};
            if (!SDL_RenderTexture(r, heading, NULL, &dst)) goto done;
        } else {
            float x = box_x + (box_w - strlen(title) * 7 * 2) / 2.0f;
            if (!label(r, x, y + 2, 2, title, text)) goto done;
        }
    }
    if (body_text) {
        if (!body(r, body_text, box_x + margin, line_y + offset,
                  box_w - 2 * margin, box_y + offset + box_h - margin, 1.1f, SIZE_MAX,
                  (SDL_Color){255, 255, 255, 255}))
            goto done;
    } else {
        for (i = 0; i < count; ++i) {
            float y = line_y + offset + i * line_gap;
            if (lines[i]) {
                SDL_FRect dst = {box_x + (box_w - line_width[i]) / 2.0f,
                    y - 1, (float)line_width[i], FONT_HEIGHT + 2};
                if (!SDL_RenderTexture(r, lines[i], NULL, &dst)) goto done;
            } else {
                float x = box_x + (box_w - strlen(items[i]) * 7 * 2) / 2.0f;
                if (!label(r, x, y + 4, 2, items[i], i == f->selection ? orange : green)) goto done;
            }
        }
    }
    if (hint) {
        float x = (320 - strlen(hint) * 7 * .8f) / 2.0f;
        if (!label(r, x, 168 + offset, .8f, hint, (SDL_Color){255, 255, 255, 255})) goto done;
    }
    if (hint2) {
        float x = (320 - strlen(hint2) * 7 * .8f) / 2.0f;
        if (!label(r, x, 178 + offset, .8f, hint2, (SDL_Color){255, 255, 255, 255})) goto done;
    }
    {
        static const char footer[] = "TERMINAL VELOCITY (C) 1995 TERMINAL REALITY, INC.";
        float footer_scale = .8f;
        float footer_y = 190 + offset;
        if (f->screen == TV_FRONT_MAIN && f->version[0]) {
            char version[64];
            SDL_snprintf(version, sizeof(version), "VELOCITOR VERSION %s", f->version);
            float x = (320 - strlen(version) * 7 * footer_scale) / 2.0f;
            if (!label(r, x, 190 + offset, footer_scale, version, (SDL_Color){255, 255, 255, 255}))
                goto done;
            footer_y = 181 + offset;
        }
        float x = (320 - strlen(footer) * 7 * footer_scale) / 2.0f;
        if (!label(r, x, footer_y, footer_scale, footer, text)) goto done;
    }
    ok = 1;
done:
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    if (!ok) fprintf(stderr, "Cannot draw original menu: %s\n", SDL_GetError());
    return ok;
}

static int overlay_begin(SDL_Renderer *r, int width, int height, float *scale)
{
    *scale = (float)fmin(width / 320.0, height / 200.0);
    return SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        && SDL_SetRenderScale(r, *scale, *scale);
}

static int overlay_end(SDL_Renderer *r, int ok)
{
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    return ok;
}

static int controls_overlay(SDL_Renderer *r, int width, int height)
{
    float scale;
    int ok = overlay_begin(r, width, height, &scale)
        && menu_rect(r, 30, 30, 260, 150, (SDL_Color){0, 0, 0, 170})
        && body(r, "ARROWS: TURN AND PITCH\nW / S: THROTTLE\nALT: AFTERBURNER\nSPACE: FIRE\n"
                   "1 - 7: SELECT WEAPON\nC: COCKPIT / CHASE CAMERA\nX: CROSSHAIR   N: NEXT NAV POINT\n"
                   "F6: TEXTURES   F7: ROUNDED TERRAIN\nF1: CONTROLS   ESC: RETURN TO MENU\n\n"
                   "F1 / ENTER / ESC: BACK",
                40, 40, 240, 170, .9f, SIZE_MAX, (SDL_Color){255, 255, 255, 255});
    return overlay_end(r, ok);
}

static int credits_overlay(SDL_Renderer *r, int width, int height)
{
    float scale;
    int ok = overlay_begin(r, width, height, &scale)
        && menu_rect(r, 30, 30, 260, 150, (SDL_Color){0, 0, 0, 170})
        && body(r, "TERMINAL VELOCITY\nORIGINAL GAME: TERMINAL REALITY, INC.\n"
                   "COPYRIGHT 1995 TERMINAL REALITY, INC.\n\n"
                   "A MODERN PORT USING YOUR ORIGINAL GAME DATA.\n\n"
                   "HIGH SCORES ARE NOT IMPLEMENTED YET.\n\nENTER OR ESC: BACK",
                40, 40, 240, 170, 1.0f, SIZE_MAX, (SDL_Color){255, 255, 255, 255});
    return overlay_end(r, ok);
}

static int cockpit_menu(TvFrontend *f, SDL_Renderer *r, int width, int height,
                        const char *title, const char *const *items, int count)
{
    static const SDL_Color white = {255, 255, 255, 255};
    static const SDL_Color green = {111, 143, 123, 255};
    const float text_scale = .4f;
    float scale;
    int i, ok = overlay_begin(r, width, height, &scale);
    if (!ok) return 0;
    {
        int title_width = 0;
        SDL_Texture *heading = menu_line(f, r, title, 0, white, &title_width);
        if (heading) {
            SDL_FRect dst = {(320 - title_width * text_scale) / 2.0f, 68,
                             title_width * text_scale, (FONT_HEIGHT + 2) * text_scale};
            ok = SDL_RenderTexture(r, heading, NULL, &dst);
        } else ok = 0;
    }
    for (i = 0; ok && i < count; ++i) {
        int line_width = 0;
        SDL_Texture *line = menu_line(f, r, items[i], 0,
                                      i == f->selection ? green : white, &line_width);
        if (!line) { ok = 0; break; }
        SDL_FRect dst = {(320 - line_width * text_scale) / 2.0f, 88 + i * 15.0f,
                         line_width * text_scale, (FONT_HEIGHT + 2) * text_scale};
        ok = SDL_RenderTexture(r, line, NULL, &dst);
    }
    return overlay_end(r, ok);
}

/* Original pilot registration: the BRIEF cockpit frame with the rotating
   player ship (and procedural stars) in the upper monitor and the two
   registration prompts in the black text screen below it. */
static int pilot_screen(TvFrontend *f, SDL_Renderer *r, int width, int height,
                        TvFrontendPreview preview, void *context)
{
    static const SDL_Color text_green = {111, 143, 123, 255};
    static const SDL_Color text_bright = {172, 216, 164, 255};
    const double aspect = 16.0 / 9;
    const float text_scale = 0.35f;
    float img_h = (float)fmin(width / aspect, height);
    float img_w = (float)(aspect * img_h);
    float img_x = (width - img_w) / 2, img_y = (height - img_h) / 2;
    float scale_x = img_w / 320.0f, scale_y = img_h / 200.0f;
    SDL_Rect ship_view = {
        (int)(img_x + 84 * scale_x), (int)(img_y + 25 * scale_y),
        (int)((238 - 84) * scale_x), (int)((97 - 25) * scale_y)
    };
    char name[96], callsign[96];
    const char *items[4];
    size_t c;
    int i, ok = 0;
    if (!SDL_SetRenderScale(r, 1, 1)) return 0;
    if (!background(f, r, BRIEF, width, height, 1, aspect)) return 0;
    if (preview && !preview(context, r, f, ship_view)) return 0;
    snprintf(name, sizeof(name), "%s%s", f->draft.name, f->selection == 0 ? "_" : "");
    snprintf(callsign, sizeof(callsign), "%s%s", f->draft.callsign,
             f->selection == 1 ? "_" : "");
    if (!name[0]) SDL_strlcpy(name, " ", sizeof(name));
    if (!callsign[0]) SDL_strlcpy(callsign, " ", sizeof(callsign));
    for (c = 0; name[c]; ++c) name[c] = (char)toupper((unsigned char)name[c]);
    for (c = 0; callsign[c]; ++c) callsign[c] = (char)toupper((unsigned char)callsign[c]);
    items[0] = "Enter your name, pilot";
    items[1] = name;
    items[2] = "Enter your call sign";
    items[3] = callsign;
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)) return 0;
    for (i = 0; i < 4; ++i) {
        int line_width = 0;
        SDL_Color color = ((i == 1 && f->selection == 0) || (i == 3 && f->selection == 1))
            ? text_bright : text_green;
        SDL_Texture *line = menu_line(f, r, items[i], 0, color, &line_width);
        if (!line) goto done;
        SDL_FRect dst = {img_x + 64 * scale_x, img_y + (148 + i * 8.0f) * scale_y,
                         line_width * text_scale * scale_x,
                         (FONT_HEIGHT + 2) * text_scale * scale_y};
        if (!SDL_RenderTexture(r, line, NULL, &dst)) goto done;
    }
    ok = 1;
done:
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    if (!ok) fprintf(stderr, "Cannot draw pilot screen: %s\n", SDL_GetError());
    return ok;
}

/* Original cockpit text screens (transmission, briefing, tactical, debrief):
   the BRIEF cockpit frame with the preview in the upper monitor and the text
   in the black screen below it. The transmission screen instead uses the
   VEL2 planet/ship artwork as its full background. */
static int cockpit_text_screen(TvFrontend *f, SDL_Renderer *r, int width, int height,
                               TvFrontendPreview preview, void *context,
                               const char *text, size_t limit,
                               int transmission, float scroll)
{
    const double aspect = 16.0 / 9;
    float img_h = (float)fmin(width / aspect, height);
    float img_w = (float)(aspect * img_h);
    float img_x = (width - img_w) / 2, img_y = (height - img_h) / 2;
    float scale_x = img_w / 320.0f, scale_y = img_h / 200.0f;
    int ok = 0;
    if (!SDL_SetRenderScale(r, 1, 1)) return 0;
    if (transmission) {
        if (!background(f, r, STORY, width, height, 1, aspect)) return 0;
        /* Original full-screen VEL2 transmission with native 8x8 text. */
        if (!draw_pixel_text_layer(f, r, width, height, text, limit, 1, 0)) goto done;
        ok = 1;
        goto done;
    } else {
        SDL_Rect monitor = {
            (int)(img_x + 83 * scale_x), (int)(img_y + 24 * scale_y),
            (int)((239 - 83) * scale_x), (int)((98 - 24) * scale_y)
        };
        if (!background(f, r, BRIEF, width, height, 1, aspect)) return 0;
        if (preview && !preview(context, r, f, monitor)) return 0;
    }
    if (!draw_pixel_text_layer(f, r, width, height, text, limit, 0, scroll)) goto done;
    ok = 1;
done:
    if (!SDL_SetRenderClipRect(r, NULL) || !SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    if (!ok) fprintf(stderr, "Cannot draw cockpit text screen: %s\n", SDL_GetError());
    return ok;
}

int tv_frontend_draw(TvFrontend *f, SDL_Renderer *r, TvFrontendPreview preview, void *context)
{
    int width, height, count = item_count(f), i, ok = 0;
    float scale, vw, vh;
    const char *title = "MAIN MENU";
    char option[4][96], stats[512];
    const char *items[6] = {0};
    if (!SDL_GetCurrentRenderOutputSize(r, &width, &height)) return 0;
    if (f->screen <= TV_FRONT_TITLE)
        return background(f, r, f->screen == TV_FRONT_PUBLISHER ? PUBLISHER :
            f->screen == TV_FRONT_LOGO ? LOGO : TITLE, width, height, 1, 4.0 / 3);
    if (f->screen == TV_FRONT_CONTROLS) {
        if (f->controls_parent == TV_FRONT_MAIN)
            return background(f, r, INST, width, height, 1, 4.0 / 3);
        if (!background(f, r, CONTROLS, width, height, 0, 1.0)) return 0;
        return controls_overlay(r, width, height);
    }
    if (f->screen == TV_FRONT_CREDITS) {
        if (!background(f, r, CREDITS, width, height, 0, 4.0 / 3)) return 0;
        return credits_overlay(r, width, height);
    }
    if (f->screen == TV_FRONT_EPISODES) {
        static const char *names[] = {"Episode One: Tactical Strike", "Episode Two: Heavy Fire",
                                      "Episode Three: The Mad God"};
        if (!background(f, r, SAVESC, width, height, 0, 4.0 / 3)) return 0;
        return cockpit_menu(f, r, width, height, "Select Mission", names, 3);
    }
    if (f->screen == TV_FRONT_DIFFICULTY) {
        static const char *names[] = {"Easy", "Normal", "Hard", "Terminal"};
        if (!background(f, r, SAVESC, width, height, 0, 4.0 / 3)) return 0;
        return cockpit_menu(f, r, width, height, "Select Difficulty Level", names, 4);
    }
    if (f->screen == TV_FRONT_STORY || f->screen == TV_FRONT_CLOSING)
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   f->screen == TV_FRONT_CLOSING ? f->closing : f->story,
                                   (size_t)(f->time * 70), 1, 0);
    if (f->screen == TV_FRONT_BRIEFING)
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   f->briefing, SIZE_MAX, 0, f->scroll);
    if (f->screen == TV_FRONT_TACTICAL)
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   f->objects->definitions[f->objects->objects[f->report_object].definition].description,
                                   (size_t)(f->time * 24), 0, 0);
    if (f->screen == TV_FRONT_DEBRIEF) {
        char organic[64] = "";
        char level[64];
        size_t n;
        if (f->debrief.organic)
            snprintf(organic, sizeof(organic), "ORGANIC ENTITIES DESTROYED: %u\n\n", f->debrief.organic);
        SDL_strlcpy(level, f->level_name, sizeof(level));
        for (n = 0; level[n]; ++n) level[n] = (char)toupper((unsigned char)level[n]);
        snprintf(stats, sizeof(stats), "AIR TARGETS DESTROYED: %u\n\nGROUND TARGETS DESTROYED: %u\n\n%sTUNNELS FOUND: %u\n\n%s COMPLETE.\n%s",
            f->debrief.air, f->debrief.ground, organic, f->debrief.tunnels, level,
            f->has_next ? "CONTINUE TO THE NEXT LEVEL." : "CAMPAIGN COMPLETE.");
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   stats, SIZE_MAX, 0, 0);
    }
    if (!background(f, r, f->screen == TV_FRONT_STORY || f->screen == TV_FRONT_CLOSING ? STORY :
            f->screen >= TV_FRONT_BRIEFING && f->screen != TV_FRONT_GAME_OVER
                && f->screen != TV_FRONT_DIFFICULTY ? BRIEF : TITLE,
            width, height, 0, 4.0 / 3)) return 0;
    if (f->screen == TV_FRONT_MAIN) {
        static const char *main_items[] = {"PLAY GAME", "OPTIONS", "INSTRUCTIONS",
                                           "SCORES / CREDITS", "QUIT"};
        return original_menu(f, r, width, height, "MAIN MENU", main_items, 5, NULL, NULL, NULL);
    }
    if (f->screen == TV_FRONT_OPTIONS) {
        char lines[4][96];
        const char *options[5];
        option_lines(f, lines, options);
        return original_menu(f, r, width, height, "OPTIONS", options, 5, NULL, NULL, NULL);
    }
    if (f->screen == TV_FRONT_QUIT) {
        static const char *quit_items[] = {"YES - QUIT", "NO - BACK"};
        return original_menu(f, r, width, height, "QUIT GAME?", quit_items, 2, NULL, NULL, NULL);
    }
    if (f->screen == TV_FRONT_PLAY) {
        const char *play_items[4];
        int play_count = 0;
        play_items[play_count++] = "NEW GAME";
        if (f->has_game) play_items[play_count++] = "RESUME GAME";
        if (f->test_campaign) play_items[play_count++] = "LEVEL SELECTION";
        play_items[play_count++] = "BACK";
        return original_menu(f, r, width, height, "PLAY GAME", play_items, play_count,
                             NULL, NULL, NULL);
    }
    if (f->screen == TV_FRONT_PILOT)
        return pilot_screen(f, r, width, height, preview, context);
    if (f->screen == TV_FRONT_LEVELS) {
        const TvVoxEntry *entry = selected_level(f);
        char episode[96], level[96];
        const char *level_items[4];
        size_t n;
        if (!entry) return 0;
        snprintf(episode, sizeof(episode), "EPISODE: %zu / 3", f->selected_episode + 1);
        snprintf(level, sizeof(level), "LEVEL: %s", entry->level_name);
        for (n = 0; level[n]; ++n) level[n] = (char)toupper((unsigned char)level[n]);
        level_items[0] = episode; level_items[1] = level;
        level_items[2] = "START LEVEL"; level_items[3] = "BACK";
        return original_menu(f, r, width, height, "TEST LEVEL SELECTION", level_items, 4, NULL,
                             "LEFT / RIGHT OR ENTER: CHANGE SELECTION", NULL);
    }
    if (f->screen == TV_FRONT_GAME_OVER) {
        static const char *game_over_items[] = {"RETRY LEVEL", "MAIN MENU"};
        return original_menu(f, r, width, height, "GAME OVER", game_over_items, 2,
                             NULL, NULL, NULL);
    }
    if (f->screen == TV_FRONT_RETURN) {
        static const char *return_items[] = {"YES", "NO"};
        return original_menu(f, r, width, height, "RETURN TO MENU?", return_items, 2,
                             NULL, NULL, NULL);
    }
    if (f->screen == TV_FRONT_RESTART) {
        static const char *restart_items[] = {"YES - NEW GAME", "NO - BACK"};
        return original_menu(f, r, width, height, "REPLACE CURRENT GAME?", restart_items, 2,
                             NULL, NULL, NULL);
    }
    scale = (float)fmin(width / 1280.0, height / 720.0);
    vw = width / scale; vh = height / scale;
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        || !SDL_SetRenderDrawColor(r, 4, 12, 14, 180) || !SDL_RenderFillRect(r, NULL)
        || !SDL_SetRenderScale(r, scale, scale)) return 0;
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
        items[3] = "SCORES / CREDITS"; items[4] = "QUIT";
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
    case TV_FRONT_RETURN: title = "RETURN TO MENU?"; items[0] = "YES"; items[1] = "NO"; break;
    case TV_FRONT_RESTART: title = "REPLACE CURRENT GAME?"; items[0] = "YES - NEW GAME"; items[1] = "NO - BACK"; break;
    case TV_FRONT_CONTROLS:
        title = "CURRENT CONTROLS";
        if (!body(r, "ARROWS: TURN AND PITCH\nW / S: THROTTLE\nALT: AFTERBURNER\nSPACE: FIRE\n1 - 7: SELECT WEAPON\nC: COCKPIT / CHASE CAMERA\nX: CROSSHAIR   N: NEXT NAV POINT\nF6: TEXTURES   F7: ROUNDED TERRAIN\nF1: CONTROLS   ESC: RETURN TO MENU\n\nF1 / ENTER / ESC: BACK",
                  80, 270, vw - 160, vh - 70, 2.4f, SIZE_MAX, green)) goto done;
        break;
    case TV_FRONT_CREDITS:
        title = "CREDITS";
        if (!body(r, "TERMINAL VELOCITY\nORIGINAL GAME: TERMINAL REALITY, INC.\nCOPYRIGHT 1995 TERMINAL REALITY, INC.\n\nA MODERN PORT USING YOUR ORIGINAL GAME DATA.\n\nHIGH SCORES ARE NOT IMPLEMENTED YET.\n\nENTER OR ESC: BACK",
                  80, 280, vw - 160, vh - 70, 2.5f, SIZE_MAX, green)) goto done;
        break;
    case TV_FRONT_LEVEL_ERROR:
        title = "LEVEL LOADING STOPPED";
        snprintf(stats, sizeof(stats), "CANNOT LOAD: %s\n\nTHIS LEVEL COULD NOT BE INITIALIZED.\nSEE THE TERMINAL OUTPUT FOR THE EXACT ERROR.\nNO LEVELS HAVE BEEN SKIPPED.\n\nENTER OR ESC: RETURN TO MENU", f->load_error);
        if (!body(r, stats, 80, 280, vw - 160, vh - 70, 2.5f, SIZE_MAX, green)) goto done;
        break;
    case TV_FRONT_MISSION_COMPLETE:
        title = "MISSION COMPLETE";
        break;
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
