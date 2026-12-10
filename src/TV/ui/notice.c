#include "notice.h"
#include "ai_scale.h"
#include "tv_data.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FONT_FIRST = 32, FONT_COUNT = 95, FONT_HEIGHT = 23, SCREEN_WIDTH = 320 };

typedef struct {
    size_t width, offset;
} Glyph;

struct TvNotice {
    SDL_Texture *target;
    SDL_Texture *checkpoint;
    SDL_Texture *shield, *ion, *afterburner;
    SDL_Texture *complete;
    SDL_Texture *core;
    SDL_Texture *boss, *boss_ahead;
    int target_width, checkpoint_width;
    int shield_width, ion_width, afterburner_width;
    int complete_width;
    int core_width;
    int boss_width, boss_ahead_width;
    SDL_Texture *extra[8];
    int extra_width[8];
    /* The flight UI presentation: 0 = original (the centred 4:3 region),
       1 = stretch (the full window). */
    int ui_stretch;
};

static int parse_font(const unsigned char *index, size_t index_size, size_t font_size,
                      Glyph glyphs[FONT_COUNT])
{
    size_t i = 0, count = 0, offset = 0;
    while (i < index_size) {
        size_t width = 0;
        while (i < index_size && isspace(index[i])) ++i;
        if (i == index_size) break;
        if (count == FONT_COUNT || !isdigit(index[i])) return 0;
        while (i < index_size && isdigit(index[i])) {
            width = width * 10 + (size_t)(index[i++] - '0');
            if (width > SCREEN_WIDTH) return 0;
        }
        if ((i < index_size && !isspace(index[i])) || !width
            || width * FONT_HEIGHT > font_size - offset) return 0;
        glyphs[count++] = (Glyph){width, offset};
        offset += width * FONT_HEIGHT;
    }
    return count == FONT_COUNT && offset == font_size;
}

static SDL_Texture *make_message(SDL_Renderer *renderer, const char *text, const Glyph *glyphs,
                                 const unsigned char *font, const unsigned char *palette,
                                 int *message_width)
{
    SDL_Surface *surface;
    SDL_Texture *texture;
    size_t i;
    int width = 0, x = 1;
    for (i = 0; text[i]; ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < FONT_FIRST || ch >= FONT_FIRST + FONT_COUNT) return NULL;
        width += (int)glyphs[ch - FONT_FIRST].width;
    }
    if (width > SCREEN_WIDTH - 2) {
        fprintf(stderr, "Mission notice is too wide for the original display\n");
        return NULL;
    }
    surface = SDL_CreateSurface(width + 2, FONT_HEIGHT + 2, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return NULL;
    if (!SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0))) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    for (i = 0; text[i]; ++i) {
        const Glyph *g = &glyphs[(unsigned char)text[i] - FONT_FIRST];
        size_t row, col;
        for (row = 0; row < FONT_HEIGHT; ++row) {
            for (col = 0; col < g->width; ++col) {
                int dx, dy;
                if (!font[g->offset + row * g->width + col]) continue;
                for (dy = -1; dy <= 1; ++dy)
                    for (dx = -1; dx <= 1; ++dx) {
                        Uint32 *pixels = (Uint32 *)((unsigned char *)surface->pixels
                                           + (row + 1 + dy) * surface->pitch);
                        pixels[x + (int)col + dx] = SDL_MapSurfaceRGBA(surface, 0, 0, 0, 255);
                    }
            }
        }
        for (row = 0; row < FONT_HEIGHT; ++row) {
            Uint32 *pixels = (Uint32 *)((unsigned char *)surface->pixels + (row + 1) * surface->pitch);
            for (col = 0; col < g->width; ++col) {
                unsigned value = font[g->offset + row * g->width + col];
                unsigned index = value >> 3;
                if (value) pixels[x + col] = SDL_MapSurfaceRGBA(surface, palette[3 * index],
                                                         palette[3 * index + 1], palette[3 * index + 2], 255);
            }
        }
        x += (int)g->width;
    }
    {
        /* AI-upscale the banner 2x at load time; the original bitmap is
           the fallback when the model is unavailable. */
        SDL_Surface *scaled = tv_ai_scale_2x(surface);
        if (scaled) {
            SDL_DestroySurface(surface);
            surface = scaled;
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) return NULL;
    if (!SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND)
        || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) {
        SDL_DestroyTexture(texture);
        return NULL;
    }
    *message_width = width;
    return texture;
}

TvNotice *tv_notice_load(const char *path, SDL_Renderer *renderer)
{
    TvPod pod = {0};
    const TvPodEntry *index_entry, *font_entry, *palette_entry;
    unsigned char *index = NULL, *font = NULL, palette[768];
    Glyph glyphs[FONT_COUNT];
    TvNotice *notice = calloc(1, sizeof(*notice));
    if (!notice) {
        fprintf(stderr, "Cannot allocate mission notices\n");
        return NULL;
    }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open mission notice archive %s\n", path);
        goto fail;
    }
    index_entry = tv_pod_find(&pod, "STARTUP\\FONT.NDX");
    font_entry = tv_pod_find(&pod, "STARTUP\\FONT.BIN");
    palette_entry = tv_pod_find(&pod, "ART\\VGA.ACT");
    if (!index_entry || !font_entry || !palette_entry || palette_entry->size != sizeof(palette)
        || index_entry->size > 4096 || font_entry->size > FONT_COUNT * SCREEN_WIDTH * FONT_HEIGHT) {
        fprintf(stderr, "Missing or invalid mission notice font resources in %s\n", path);
        goto fail;
    }
    index = malloc(index_entry->size ? index_entry->size : 1);
    font = malloc(font_entry->size ? font_entry->size : 1);
    if (!index || !font || !tv_pod_read_entry(path, index_entry, index, index_entry->size)
        || !tv_pod_read_entry(path, font_entry, font, font_entry->size)
        || !tv_pod_read_entry(path, palette_entry, palette, sizeof(palette))) {
        fprintf(stderr, "Cannot read mission notice font resources from %s\n", path);
        goto fail;
    }
    if (!parse_font(index, index_entry->size, font_entry->size, glyphs)) {
        fprintf(stderr, "Invalid mission notice font index in %s\n", path);
        goto fail;
    }
    notice->target = make_message(renderer, "Target Destroyed", glyphs, font, palette, &notice->target_width);
    notice->checkpoint = make_message(renderer, "Checkpoint", glyphs, font, palette, &notice->checkpoint_width);
    notice->shield = make_message(renderer, "Shield Restore", glyphs, font, palette, &notice->shield_width);
    notice->ion = make_message(renderer, "I.O.N. (2)", glyphs, font, palette, &notice->ion_width);
    notice->afterburner = make_message(renderer, "Afterburner!", glyphs, font, palette, &notice->afterburner_width);
    notice->complete = make_message(renderer, "Mission Complete", glyphs, font, palette, &notice->complete_width);
    notice->core = make_message(renderer, "Power Core!", glyphs, font, palette, &notice->core_width);
    notice->boss = make_message(renderer, "Boss Destroyed", glyphs, font, palette, &notice->boss_width);
    notice->boss_ahead = make_message(renderer, "Mission Goal Ahead!", glyphs, font, palette, &notice->boss_ahead_width);
    {
        static const char *names[] = {"R.T.L. (3)", "P.A.C. (1)", "M.A.M. (4)", "S.A.D. (5)",
                                      "S.W.T. (6)", "Invisibility!", "Invincibility!", "D.A.M. (7)"};
        size_t i;
        for (i = 0; i < 8; ++i) {
            notice->extra[i] = make_message(renderer, names[i], glyphs, font, palette, &notice->extra_width[i]);
            if (!notice->extra[i]) {
                fprintf(stderr, "Cannot create pickup notice %s: %s\n", names[i], SDL_GetError());
                goto fail;
            }
        }
    }
    if (!notice->target || !notice->checkpoint || !notice->shield || !notice->ion || !notice->afterburner
        || !notice->complete || !notice->core || !notice->boss || !notice->boss_ahead) {
        fprintf(stderr, "Cannot create mission notice textures: %s\n", SDL_GetError());
        goto fail;
    }
    free(index);
    free(font);
    tv_pod_free(&pod);
    return notice;
fail:
    free(index);
    free(font);
    tv_pod_free(&pod);
    tv_notice_free(notice);
    return NULL;
}

void tv_notice_set_ui_stretch(TvNotice *notice, int stretch)
{
    if (notice) notice->ui_stretch = stretch ? 1 : 0;
}

int tv_notice_draw(const TvNotice *notice, SDL_Renderer *renderer, TvRouteNotice message)
{
    int width, height, text_width;
    SDL_Texture *texture;
    SDL_FRect dst;
    if (message == TV_ROUTE_NO_NOTICE) return 1;
    if (message == TV_ROUTE_TARGET_DESTROYED) {
        texture = notice->target;
        text_width = notice->target_width;
    } else if (message == TV_ROUTE_CHECKPOINT) {
        texture = notice->checkpoint;
        text_width = notice->checkpoint_width;
    } else if (message == TV_ROUTE_SHIELD_RESTORE) {
        texture = notice->shield;
        text_width = notice->shield_width;
    } else if (message == TV_ROUTE_ION) {
        texture = notice->ion;
        text_width = notice->ion_width;
    } else if (message == TV_ROUTE_AFTERBURNER) {
        texture = notice->afterburner;
        text_width = notice->afterburner_width;
    } else if (message == TV_ROUTE_MISSION_COMPLETE) {
        texture = notice->complete;
        text_width = notice->complete_width;
    } else if (message == TV_ROUTE_POWER_CORE) {
        texture = notice->core;
        text_width = notice->core_width;
    } else if (message == TV_ROUTE_BOSS_DESTROYED) {
        texture = notice->boss;
        text_width = notice->boss_width;
    } else if (message == TV_ROUTE_BOSS_AHEAD) {
        texture = notice->boss_ahead;
        text_width = notice->boss_ahead_width;
    } else if (message >= TV_ROUTE_RTL && message <= TV_ROUTE_DAM) {
        size_t index = (size_t)(message - TV_ROUTE_RTL);
        texture = notice->extra[index];
        text_width = notice->extra_width[index];
    } else {
        fprintf(stderr, "Unknown mission notice %d\n", (int)message);
        return 0;
    }
    if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto fail;
    {
        /* The original presentation scales the banner with the centred 4:3
           region (the vertical scale 1.2x the horizontal one, like the DOS
           front end); the stretch presentation with the full window. */
        double sx = notice->ui_stretch
            ? fmin(width / (double)SCREEN_WIDTH, height / 200.0)
            : fmin(width, height * 4.0 / 3.0) / (double)SCREEN_WIDTH;
        double sy = notice->ui_stretch ? sx : sx * 1.2;
        dst = (SDL_FRect){(width - (int)((text_width + 2) * sx)) / 2,
                         height / 4 - (int)sy,
                         (int)((text_width + 2) * sx), (int)((FONT_HEIGHT + 2) * sy)};
    }
    if (!SDL_RenderTexture(renderer, texture, NULL, &dst)) goto fail;
    return 1;
fail:
    fprintf(stderr, "Cannot draw mission notice: %s\n", SDL_GetError());
    return 0;
}

void tv_notice_free(TvNotice *notice)
{
    size_t i;
    if (!notice) return;
    if (notice->target) SDL_DestroyTexture(notice->target);
    if (notice->checkpoint) SDL_DestroyTexture(notice->checkpoint);
    if (notice->shield) SDL_DestroyTexture(notice->shield);
    if (notice->ion) SDL_DestroyTexture(notice->ion);
    if (notice->afterburner) SDL_DestroyTexture(notice->afterburner);
    if (notice->complete) SDL_DestroyTexture(notice->complete);
    if (notice->core) SDL_DestroyTexture(notice->core);
    if (notice->boss) SDL_DestroyTexture(notice->boss);
    if (notice->boss_ahead) SDL_DestroyTexture(notice->boss_ahead);
    for (i = 0; i < 8; ++i) if (notice->extra[i]) SDL_DestroyTexture(notice->extra[i]);
    free(notice);
}
