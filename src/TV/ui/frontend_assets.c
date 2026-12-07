/* Frontend resource loading: menu artwork, palettes, the original bitmap
   font and the briefing/story/closing text bodies, all from the game PODs. */
#include "frontend_internal.h"
#include "text_resource.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* Loads a DATA\ text body; a "null" resource yields an empty string. */
static char *load_plain_body(const char *path, const TvPod *data, const char *file,
                             TextFile *text)
{
    char name[33];
    char *body;
    if (!SDL_strcasecmp(file, "null")) return calloc(1, 1);
    if (!tv_resource_name(name, "DATA\\", file) || !tv_read_text(path, data, name, text))
        return NULL;
    body = read_body(text, NULL, 0);
    free(text->data);
    *text = (TextFile){0};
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
    if (SDL_strcasecmp(briefing, "null.txt")) {
        if (!tv_resource_name(name, "DATA\\", briefing)
            || !tv_read_text(path, &data, name, &text)
            || !tv_next_line(&text, f->briefing_model, sizeof(f->briefing_model))
            || !tv_next_line(&text, f->briefing_texture, sizeof(f->briefing_texture))) goto done;
        f->briefing = read_body(&text, f->profile.callsign[0] ? f->profile.callsign : "Ice Man", 1);
    } else f->briefing = calloc(1, 1);
    free(text.data);
    text = (TextFile){0};
    if (!f->briefing) goto done;
    f->story = load_plain_body(path, &data, story, &text);
    if (!f->story) goto done;
    f->closing = load_plain_body(path, &data, closing, &text);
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
