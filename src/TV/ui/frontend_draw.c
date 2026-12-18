/* Frontend rendering: the original bitmap font system and every frontend
   screen (menus, cockpit text screens and notices). */
#include "frontend_internal.h"
#include "credits.h"
#include "hud.h"
#include "texture.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const SDL_Color green = {172, 216, 164, 255}, orange = {226, 137, 65, 255};
static const SDL_Color dim_green = {111, 143, 123, 255}, white = {255, 255, 255, 255};

static void uppercase(char *text)
{
    for (; *text; ++text) *text = (char)toupper((unsigned char)*text);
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

static SDL_Texture *font_text(SDL_Renderer *renderer, const TvFrontend *f,
                              const char *text, int chosen, SDL_Color color,
                              int *texture_width)
{
    /* The 4x Catmull-Rom glyph atlas renders text smoothly at every output
       size; the native bitmap atlas remains as the fallback. */
    const int detail = f->font_data_4x ? 4 : 1;
    const unsigned char *data = f->font_data_4x ? f->font_data_4x : f->font_data;
    const size_t *offsets = f->font_data_4x ? f->glyph_offset_4x : f->glyph_offset;
    SDL_Surface *surface;
    SDL_Texture *texture;
    size_t i, width = 0;
    int x = detail;
    if (!f->font_data) return NULL;
    for (i = 0; text[i]; ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < FONT_FIRST || ch >= FONT_FIRST + TV_FRONT_GLYPHS) return NULL;
        width += f->glyph_width[ch - FONT_FIRST];
    }
    if (!width || width > 2048) return NULL;
    surface = SDL_CreateSurface((int)width * detail + 2 * detail, (FONT_HEIGHT + 2) * detail,
                                SDL_PIXELFORMAT_RGBA32);
    if (!surface) return NULL;
    if (!SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0))) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    /* Pass 1: for the palette-ramped menu font (color.a == 0), stamp the
       authentic 1-DOS-pixel black outline (GAME.EXE 0x13b10) before the
       colored glyph so text pops cleanly over TITLE.RAW and the title band. */
    if (!color.a) {
        int ox = detail;
        for (i = 0; text[i]; ++i) {
            const unsigned char ch = (unsigned char)text[i];
            size_t glyph = ch - FONT_FIRST, gw = (size_t)f->glyph_width[glyph] * detail;
            size_t goff = offsets[glyph], rows = (size_t)FONT_HEIGHT * detail;
            size_t row, col;
            for (row = 0; row < rows; ++row) {
                for (col = 0; col < gw; ++col) {
                    unsigned value = data[goff + row * gw + col];
                    if (value < 48) continue;
                    int cy = (int)row + detail;
                    int cx = ox + (int)col;
                    for (int dy = -detail; dy <= detail; dy += detail > 1 ? 2 : 1) {
                        Uint32 *dst = (Uint32 *)((unsigned char *)surface->pixels
                                      + (size_t)(cy + dy) * surface->pitch);
                        for (int dx = -detail; dx <= detail; dx += detail > 1 ? 2 : 1) {
                            Uint8 er, eg, eb, ea;
                            SDL_GetRGBA(dst[cx + dx], SDL_GetPixelFormatDetails(surface->format),
                                        NULL, &er, &eg, &eb, &ea);
                            if (value > ea)
                                dst[cx + dx] = SDL_MapSurfaceRGBA(surface, 0, 0, 0, (Uint8)value);
                        }
                    }
                }
            }
            ox += (int)gw;
        }
    }
    for (i = 0; text[i]; ++i) {
        const unsigned char ch = (unsigned char)text[i];
        size_t glyph = ch - FONT_FIRST, gw = (size_t)f->glyph_width[glyph] * detail;
        size_t goff = offsets[glyph], rows = (size_t)FONT_HEIGHT * detail;
        size_t row, col;
        for (row = 0; row < rows; ++row) {
            Uint32 *pixels = (Uint32 *)((unsigned char *)surface->pixels
                               + (row + detail) * surface->pitch);
            for (col = 0; col < gw; ++col) {
                unsigned value = data[goff + row * gw + col];
                unsigned index = chosen ? value >> 3 : value >> 4;
                SDL_Color ink = color.a ? color : (SDL_Color){
                    f->movie_palette[index * 3], f->movie_palette[index * 3 + 1],
                    f->movie_palette[index * 3 + 2], 255};
                if (!value) continue;
                if (!color.a) {
                    Uint8 er, eg, eb, ea;
                    SDL_GetRGBA(pixels[x + (int)col], SDL_GetPixelFormatDetails(surface->format),
                                NULL, &er, &eg, &eb, &ea);
                    unsigned out_a = value + (ea * (255 - value) + 127) / 255;
                    if (out_a > 0) {
                        Uint8 r_out = (Uint8)((ink.r * value) / out_a);
                        Uint8 g_out = (Uint8)((ink.g * value) / out_a);
                        Uint8 b_out = (Uint8)((ink.b * value) / out_a);
                        pixels[x + (int)col] = SDL_MapSurfaceRGBA(surface, r_out, g_out, b_out, (Uint8)out_a);
                    }
                } else {
                    pixels[x + (int)col] = SDL_MapSurfaceRGBA(surface,
                        ink.r, ink.g, ink.b, (Uint8)value);
                }
            }
        }
        x += (int)gw;
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) return NULL;
    if (!SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND)
        || !SDL_SetTextureScaleMode(texture,
                                    detail > 1 ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST)) {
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

/* One line of original bitmap font text at an arbitrary scale, with the HUD
   font as a fallback for when the original font resources are unavailable.
   HUD glyphs are about a third of the bitmap font size, hence the 3x scale. */
static int font_line(TvFrontend *f, SDL_Renderer *r, float x, float y, float scale,
                     const char *text, SDL_Color color)
{
    int width = 0;
    SDL_Texture *line = menu_line(f, r, text, 0, color, &width);
    if (line) {
        SDL_FRect dst = {x, y, width * scale, (FONT_HEIGHT + 2) * scale};
        return SDL_RenderTexture(r, line, NULL, &dst);
    }
    return label(r, x, y, scale * 3, text, color);
}

static int font_line_centered(TvFrontend *f, SDL_Renderer *r, float area, float y,
                              float scale, const char *text, SDL_Color color)
{
    int width = 0;
    SDL_Texture *line = menu_line(f, r, text, 0, color, &width);
    if (line) {
        float fit = fminf(scale, (area - 8) / width);
        SDL_FRect dst = {(area - width * fit) / 2, y, width * fit, (FONT_HEIGHT + 2) * fit};
        return SDL_RenderTexture(r, line, NULL, &dst);
    }
    return label(r, (area - strlen(text) * 7 * scale * 3) / 2, y, scale * 3, text, color);
}

/* Word-wrapping body text in the original bitmap font. */
static int bitmap_body(TvFrontend *f, SDL_Renderer *r, const char *text, float x, float y,
                       float width, float bottom, float scale, SDL_Color color)
{
    char line[128];
    size_t pos = 0;
    const float gap = (FONT_HEIGHT + 4) * scale;
    while (text[pos] && y + (FONT_HEIGHT + 2) * scale <= bottom) {
        size_t n = 0, last_space = 0, start = pos, w = 0;
        for (;;) {
            unsigned char ch = (unsigned char)text[pos];
            size_t gw;
            if (!ch || ch == '\n' || n >= sizeof(line) - 1) break;
            gw = ch >= FONT_FIRST && ch < FONT_FIRST + TV_FRONT_GLYPHS
                ? f->glyph_width[ch - FONT_FIRST] : 0;
            if (n && (w + gw) * scale > width) break;
            if (ch == ' ') last_space = n + 1;
            line[n++] = (char)ch;
            w += gw;
            ++pos;
        }
        if (text[pos] == ' ') ++pos;
        else if (text[pos] && text[pos] != '\n' && last_space && last_space <= n) {
            n = last_space;
            pos = start + n;
        }
        line[n] = 0;
        if (n && !font_line(f, r, x, y, scale, line, color)) return 0;
        if (text[pos] == '\n') ++pos;
        y += gap;
    }
    return 1;
}

static int font_body(TvFrontend *f, SDL_Renderer *r, const char *text, float x, float y,
                     float width, float bottom, float scale, SDL_Color color)
{
    if (f->font_data) return bitmap_body(f, r, text, x, y, width, bottom, scale, color);
    return body(r, text, x, y, width, bottom, scale * 3, SIZE_MAX, color);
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

/* The 640x360 text composition renders into a 4x target that is smoothed
   back down on presentation, so the fixed 8x8 glyphs lose their blocky edges
   while the original layout metrics stay identical. */
#define TV_PIXEL_TEXT_DETAIL 4

static int draw_pixel_text_layer(TvFrontend *f, SDL_Renderer *r, int width, int height,
                                 const char *text, size_t limit, int transmission,
                                 float scroll)
{
    /* The text composes at 2x the 320x200 artwork: 640x400 in the original
       presentation (the CRT pixel proportions, drawn onto the centred 4:3
       region) and 640x360 in the stretch presentation (the 16:9 composition
       drawn onto the full window). The y coordinates below scale with ly. */
    const float ly = f->ui_mode ? 1.f : 400 / 360.0f;
    const float region = f->ui_mode ? 0
        : (float)fmin(width, height * 4.0 / 3.0);
    const int layer_height = (int)(360 * ly);
    const SDL_FRect destination = f->ui_mode
        ? (SDL_FRect){0, 0, (float)width, (float)height}
        : (SDL_FRect){(width - region) / 2, 0, region, region * 0.75f};
    int ok = 0, target_active = 0;
    if (f->pixel_text_layer_height != layer_height) {
        SDL_DestroyTexture(f->pixel_text_layer); /* the presentation changed */
        f->pixel_text_layer = NULL;
        f->pixel_text_layer_height = layer_height;
    }
    if (!f->pixel_text_layer) {
        f->pixel_text_layer = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32,
                                                SDL_TEXTUREACCESS_TARGET,
                                                640 * TV_PIXEL_TEXT_DETAIL,
                                                layer_height * TV_PIXEL_TEXT_DETAIL);
        if (!f->pixel_text_layer
            || !SDL_SetTextureBlendMode(f->pixel_text_layer, SDL_BLENDMODE_BLEND)
            || !SDL_SetTextureScaleMode(f->pixel_text_layer, SDL_SCALEMODE_LINEAR)) {
            fprintf(stderr, "Cannot create original text overlay: %s\n", SDL_GetError());
            return 0;
        }
    }
    if (!SDL_SetRenderTarget(r, f->pixel_text_layer)) goto done;
    target_active = 1;
    if (!SDL_SetRenderViewport(r, NULL) || !SDL_SetRenderScale(r, TV_PIXEL_TEXT_DETAIL, TV_PIXEL_TEXT_DETAIL)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)
        || !SDL_SetRenderDrawColor(r, 0, 0, 0, 0) || !SDL_RenderClear(r)) goto done;
    if (transmission) {
        if (!pixel_body(r, text, 16, 13 * ly, 470, 350 * ly, limit,
                        (SDL_Color){205, 216, 240, 255})) goto done;
    } else {
        /* BRIEF.RAW's lower text aperture in the composed space. Keep
           scrolling lines clipped to this black display, never the bezel.
           The clip rect follows the render scale like the text itself. */
        SDL_Rect text_panel = {122, (int)(266 * ly), 398, (int)(58 * ly)};
        if (!SDL_SetRenderClipRect(r, &text_panel)
            || !pixel_body(r, text, 128, (268 - scroll * .5f) * ly, 392, 324 * ly,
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
    /* Enhanced textures swap in the 4x AI artwork here when enabled. */
    SDL_Texture *picture = tv_texture_resolve(f->pictures[image]);
    float w, h;
    if (!picture || !SDL_GetTextureSize(picture, &w, &h)) {
        fprintf(stderr, "Cannot query frontend artwork: %s\n", SDL_GetError()); return 0;
    }
    /* The original presentation letterboxes every screen into the centred
       4:3 region; the stretch presentation keeps the per-screen fill. */
    if (!f->ui_mode) contain = 1;
    /* Original 320x200 DOS artwork uses non-square pixels for a 4:3 presentation. */
    float scale = (float)(contain ? fmin(width / aspect, height) : fmax(width / aspect, height));
    SDL_FRect dst = {(float)((width - aspect * scale) / 2), (height - scale) / 2,
                     (float)(aspect * scale), scale};
    return SDL_SetRenderDrawColor(r, 0, 0, 0, 255) && SDL_RenderClear(r)
        && SDL_RenderTexture(r, picture, NULL, &dst);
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

/* Crisp native-resolution 8x8 VGA text in 320x200 frontend coordinates,
   matching GAME.EXE's small font (0x13aa0 / 0x14c90 / 0x14d40) with ~5.5px
   character advance and 8px line height. */
static int vga_text(SDL_Renderer *r, float origin_x, float origin_y,
                    float sx, float sy, float x, float y,
                    const char *text, SDL_Color color)
{
    const float gx = 0.68f * sx, gy = 0.80f * sy;
    if (!text || !text[0]) return 1;
    if (!SDL_SetRenderScale(r, gx, gy)
        || !SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a)
        || !SDL_RenderDebugText(r, (origin_x + x * sx) / gx, (origin_y + y * sy) / gy, text))
        return 0;
    return 1;
}

static float vga_text_width(const char *text)
{
    return (float)strlen(text) * (SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE * 0.68f);
}

/* Ten settings lines plus Controls: the options menu items in original
   Title Case, preserving all custom engine options. */
static void option_lines(const TvFrontend *f, char option[12][96], const char *items[12])
{
    static const char *const tex_labels[3] = {"Original", "High", "Ultra"};
    static const char *const rt_labels[3] = {"Off", "Medium", "High"};
    const char *dist_label = f->draw_distance <= 8 ? "Near"
        : f->draw_distance <= 10 ? "Normal"
        : f->draw_distance <= 16 ? "Far"
        : f->draw_distance <= 24 ? "Very Far" : "Ultra";
    int tm = f->texture_mode >= 0 && f->texture_mode <= 2 ? f->texture_mode : 0;
    int rt = f->raytracing_mode >= 0 && f->raytracing_mode <= 2 ? f->raytracing_mode : 0;
    snprintf(option[0], 96, "Sound FX: %d%%", f->sound_volume);
    snprintf(option[1], 96, "Music: %d%%", f->music_volume);
    if (f->resolution_width > 0 && f->resolution_height > 0)
        snprintf(option[2], 96, "Resolution: %dx%d", f->resolution_width, f->resolution_height);
    else
        snprintf(option[2], 96, "Resolution: Desktop");
    snprintf(option[3], 96, "Textures: %s", tex_labels[tm]);
    snprintf(option[4], 96, "UI: %s", f->ui_mode ? "Stretch" : "Original");
    snprintf(option[5], 96, "HUD: %s", f->hud_mode ? "Wide" : "Classic");
    snprintf(option[6], 96, "Draw Distance: %s", dist_label);
    snprintf(option[7], 96, "MSAA: %dx", f->filter_msaa);
    snprintf(option[8], 96, "Anisotropy: %dx", f->filter_anisotropy);
    snprintf(option[9], 96, "Raytracing: %s", rt_labels[rt]);
    items[0] = option[0];
    items[1] = option[1];
    items[2] = option[2];
    items[3] = option[3];
    items[4] = option[4];
    items[5] = option[5];
    items[6] = option[6];
    items[7] = option[7];
    items[8] = option[8];
    items[9] = option[9];
    items[10] = "Controls";
}

/* Reproduces the DOS front end (GAME.EXE 0x30590 / 0x30700): tight,
   vertically centred box with a 25px title band, 1px frame and centred
   23px font lines over title.raw mixed 50/50 with palette 8. */
static int original_menu(TvFrontend *f, SDL_Renderer *r, int width, int height,
                         const char *title, const char *const *items, int count,
                         const char *hint)
{
    const unsigned char *palette = f->movie_palette;
    SDL_Color mix = palette_color(palette, 8), band = palette_color(palette, 100);
    SDL_Color frame = palette_color(palette, 16), text = palette_color(palette, 7);
    const float band_h = 28, pad_x = 6, pad_bottom = 4;
    float line_gap, text_scale;
    SDL_Texture *heading, *lines[12] = {0};
    int heading_width = 0, line_width[12] = {0};
    float kx, ky, offset, x0, max_width = 0, box_x, box_y, box_w, line_y, box_h;
    int i, ok = 0;
    if (f->ui_mode) {
        kx = ky = (float)fmin(width / 320.0, height / 200.0);
        if (kx <= 0) return 0;
        offset = (float)((height / kx - 200) / 2);
        x0 = (float)((width / kx - 320) / 2);
    } else {
        float region = (float)fmin(width, height * 4.0 / 3.0);
        kx = region / 320.0f;
        ky = region * 0.75f / 200.0f;
        if (kx <= 0 || ky <= 0) return 0;
        offset = 0;
        x0 = (float)((width - region) / 2 / kx);
    }
    tv_menu_line_geometry(count, &line_gap, &text_scale);
    heading = menu_line(f, r, title, 1, (SDL_Color){0, 0, 0, 0}, &heading_width);
    if (heading_width > max_width) max_width = (float)heading_width;
    for (i = 0; i < count; ++i) {
        lines[i] = menu_line(f, r, items[i], i == f->selection, (SDL_Color){0, 0, 0, 0},
                             &line_width[i]);
        if (line_width[i] * text_scale > max_width) max_width = line_width[i] * text_scale;
    }
    box_w = max_width + 2 * pad_x;
    if (box_w > 312) box_w = 312;
    box_x = x0 + (320 - box_w) / 2;
    box_h = band_h + 4 + (count - 1) * line_gap + (FONT_HEIGHT + 2) * text_scale + pad_bottom;
    if (box_h > 176) box_h = 176;
    box_y = (178 - box_h) / 2;
    if (box_y < 4) box_y = 4;
    line_y = box_y + band_h + 4;
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        || !SDL_SetRenderScale(r, kx, ky)) return 0;
    mix.a = 128;
    if (!menu_rect(r, box_x, box_y + offset, box_w, box_h, mix)
        || !menu_rect(r, box_x, box_y + offset, box_w, band_h, band)
        || !menu_rect(r, box_x, box_y + offset, box_w, 1, frame)
        || !menu_rect(r, box_x, box_y + offset + band_h, box_w, 1, frame)
        || !menu_rect(r, box_x, box_y + offset + box_h - 1, box_w, 1, frame)
        || !menu_rect(r, box_x, box_y + offset, 1, box_h, frame)
        || !menu_rect(r, box_x + box_w - 1, box_y + offset, 1, box_h, frame)) goto done;
    {
        float y = box_y + offset + 1.0f + (band_h - 1.0f - (FONT_HEIGHT + 2)) / 2.0f;
        if (heading) {
            float fit = heading_width > box_w - 4 ? (box_w - 4) / heading_width : 1.0f;
            SDL_FRect dst = {box_x + (box_w - heading_width * fit) / 2.0f, y,
                heading_width * fit, (FONT_HEIGHT + 2) * fit};
            if (!SDL_RenderTexture(r, heading, NULL, &dst)) goto done;
        } else {
            float x = box_x + (box_w - strlen(title) * 7 * 2) / 2.0f;
            if (!label(r, x, y + 2, 2, title, text)) goto done;
        }
    }
    for (i = 0; i < count; ++i) {
        float y = line_y + offset + i * line_gap;
        if (lines[i]) {
            float w = line_width[i] * text_scale;
            float fit = w > box_w - 4 ? (box_w - 4) / w : 1.0f;
            SDL_FRect dst = {box_x + (box_w - w * fit) / 2.0f,
                y, w * fit, (FONT_HEIGHT + 2) * text_scale * fit};
            if (!SDL_RenderTexture(r, lines[i], NULL, &dst)) goto done;
        } else {
            float x = box_x + (box_w - strlen(items[i]) * 7 * 2 * text_scale) / 2.0f;
            if (!label(r, x, y + 4, 2 * text_scale, items[i],
                       i == f->selection ? orange : green)) goto done;
        }
    }
    {
        static const char footer[] = "Terminal Velocity (c) 1995 Terminal Reality, Inc.";
        float origin_x = x0 * kx, origin_y = offset * ky;
        float footer_y = 190.0f;
        if (hint) {
            float hx = (320.0f - vga_text_width(hint)) / 2.0f;
            if (!vga_text(r, origin_x, origin_y, kx, ky, hx, 174.0f, hint, white)) goto done;
        }
        if (f->screen == TV_FRONT_MAIN && f->version[0]) {
            char version[64];
            SDL_snprintf(version, sizeof(version), "Velocitor %s", f->version);
            float vx = (320.0f - vga_text_width(version)) / 2.0f;
            if (!vga_text(r, origin_x, origin_y, kx, ky, vx, 181.0f, version, white)) goto done;
        }
        {
            float fx = (320.0f - vga_text_width(footer)) / 2.0f;
            if (!vga_text(r, origin_x, origin_y, kx, ky, fx, footer_y, footer, text)) goto done;
        }
    }
    ok = 1;
done:
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    if (!ok) fprintf(stderr, "Cannot draw original menu: %s\n", SDL_GetError());
    return ok;
}

/* The 320x200 overlay space is scaled to fit the window and centred on it;
   x0/y0 are the space origin in overlay units. The original presentation
   maps the space onto the centred 4:3 region exactly. */
static int overlay_begin(const TvFrontend *f, SDL_Renderer *r, int width, int height,
                         float *scale, float *x0, float *y0)
{
    if (!f->ui_mode) {
        float region = (float)fmin(width, height * 4.0 / 3.0);
        float kx = region / 320.0f;
        *scale = kx;
        *x0 = (float)((width - region) / 2 / kx);
        *y0 = 0;
        return SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
            && SDL_SetRenderScale(r, *scale, region * 0.75f / 200.0f);
    }
    *scale = (float)fmin(width / 320.0, height / 200.0);
    *x0 = (float)((width / *scale - 320) / 2);
    *y0 = (float)((height / *scale - 200) / 2);
    return SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        && SDL_SetRenderScale(r, *scale, *scale);
}

static int overlay_end(SDL_Renderer *r, int ok)
{
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    return ok;
}

/* The SAVESC.RAW cockpit bezel: the original help and controls screens live
   inside this monitor frame, in the 320x200 frontend space. */
static int monitor_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    return background(f, r, SAVESC, width, height, 1, 4.0 / 3);
}

/* The device-space transform of the 320x200 frontend space exactly as
   background() presents it: 4:3 corrected, so frontend pixels are taller
   than wide. Content must be mapped through this or it drifts off the bezel
   at window aspects other than the capture resolution. */
static void bezel_transform(int width, int height, float *sx, float *sy, float *x0, float *y0)
{
    const double aspect = 4.0 / 3;
    float scale = (float)fmin(width / aspect, height);
    *sx = (float)(aspect * scale / 320.0);
    *sy = (float)(scale / 200.0);
    *x0 = (float)((width - aspect * scale) / 2);
    *y0 = (float)((height - scale) / 2);
}

/* Main menu INSTRUCTIONS: the seven original baked help pages shown in the
   cockpit monitor, upscaled along with the rest of the frontend artwork.
   UP/DOWN/LEFT/RIGHT flip pages, ENTER or ESC returns to the menu. */
static int help_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    SDL_Texture *page;
    float sx, sy, x0, y0;
    int ok;
    if (f->help_page < 0 || f->help_page >= TV_HELP_PAGES) f->help_page = 0;
    if (!monitor_screen(f, r, width, height)) return 0;
    bezel_transform(width, height, &sx, &sy, &x0, &y0);
    page = tv_texture_resolve(f->pictures[HELP1 + f->help_page]);
    ok = page && SDL_RenderTexture(r, page, NULL, &(SDL_FRect){
        x0 + (TV_MONITOR_X + (TV_MONITOR_W - TV_HELP_W) / 2.0f) * sx,
        y0 + (TV_MONITOR_Y + (TV_MONITOR_H - TV_HELP_H) / 2.0f) * sy,
        (float)TV_HELP_W * sx, (float)TV_HELP_H * sy});
    return ok;
}

/* One menu-font line centred inside the cockpit monitor opening, mapped
   through the bezel transform; HUD font fallback when the original font is
   unavailable. */
static int monitor_line_centered(TvFrontend *f, SDL_Renderer *r, int width, int height,
                                 float y, float scale, const char *text, SDL_Color color)
{
    float sx, sy, x0, y0, x, w, h;
    int text_width = 0;
    SDL_Texture *line = menu_line(f, r, text, 0, color, &text_width);
    bezel_transform(width, height, &sx, &sy, &x0, &y0);
    if (line) {
        x = x0 + (TV_MONITOR_X + (TV_MONITOR_W - text_width * scale) / 2) * sx;
        w = text_width * scale * sx;
        h = (FONT_HEIGHT + 2) * scale * sy;
        return SDL_RenderTexture(r, line, NULL, &(SDL_FRect){x, y0 + y * sy, w, h});
    }
    scale *= 3;
    w = (float)strlen(text) * 7 * scale;
    x = x0 + (TV_MONITOR_X + (TV_MONITOR_W - w) / 2) * sx;
    return label(r, x, y0 + y * sy, scale * sx, text, color);
}

/* Options CONTROLS (interactive remapping) and the in-flight F1 screen
   (quick reference): crisp 8x8 VGA text inside the SAVESC.RAW cockpit monitor. */
static int controls_screen_editor(TvFrontend *f, SDL_Renderer *r,
                                  float x0, float y0, float sx, float sy)
{
    const TvControlBindings *cb = &f->controls;
    const int is_pad = f->controls_tab != 0;
    const int action_rows = is_pad ? TV_PAD_ACTION_COUNT : TV_ACT_COUNT;
    const int total_rows = action_rows + 2; /* + Invert Pitch + Reset Defaults */
    const int visible_rows = is_pad ? 8 : 9;
    const float tab_y = TV_MONITOR_Y + 7.0f;
    const float row_top = TV_MONITOR_Y + (is_pad ? 28.0f : 20.0f);
    const float row_gap = 9.0f;
    const float col_label = TV_MONITOR_X + 10.0f;
    const float col_val = TV_MONITOR_X + 148.0f;
    int start = 0, i, ok = 1;
    if (f->selection >= visible_rows)
        start = f->selection - visible_rows + 1;
    if (start > total_rows - visible_rows)
        start = total_rows - visible_rows;
    if (start < 0) start = 0;

    /* Tab bar: [KEYBOARD]  [XBOX CONTROLLER] */
    {
        const float kb_x = TV_MONITOR_X + 10.0f, kb_w = 88.0f;
        const float pad_x = TV_MONITOR_X + 108.0f, pad_w = 132.0f;
        float ax = is_pad ? pad_x : kb_x, aw = is_pad ? pad_w : kb_w;
        SDL_FRect tab_rect = {x0 + ax * sx, y0 + (tab_y - 1.5f) * sy, aw * sx, 9.5f * sy};
        if (!SDL_SetRenderScale(r, 1, 1)
            || !SDL_SetRenderDrawColor(r, 190, 105, 30, 110)
            || !SDL_RenderFillRect(r, &tab_rect))
            return 0;
        ok = vga_text(r, x0, y0, sx, sy, kb_x + 4.0f, tab_y,
                      is_pad ? " KEYBOARD " : "[KEYBOARD]", is_pad ? dim_green : white)
          && vga_text(r, x0, y0, sx, sy, pad_x + 4.0f, tab_y,
                      is_pad ? "[XBOX CONTROLLER]" : " XBOX CONTROLLER ", is_pad ? white : dim_green);
    }
    if (ok && is_pad) {
        ok = vga_text(r, x0, y0, sx, sy, col_label, TV_MONITOR_Y + 18.5f,
                      "STEER: L-STK   THROTTLE: R-STK/DPAD", dim_green);
    }

    /* Action rows + Invert Pitch + Reset Defaults. */
    for (i = 0; ok && i < visible_rows && start + i < total_rows; ++i) {
        int idx = start + i;
        int selected = idx == f->selection;
        float y = row_top + i * row_gap;
        char val[32];
        const char *lbl;
        SDL_Color lbl_col = selected ? white : green;
        SDL_Color val_col = selected ? orange : white;

        if (idx < action_rows) {
            TvControlAction act = (TvControlAction)(is_pad ? TV_PAD_ACTION_FIRST + idx : idx);
            lbl = tv_controls_action_label(act);
            if (selected && f->controls_listening) {
                int blink = ((int)(f->time * 4.0)) & 1;
                SDL_strlcpy(val, is_pad ? "<PRESS BTN>" : "<PRESS KEY>", sizeof(val));
                val_col = blink ? white : orange;
            } else if (is_pad) {
                tv_controls_pad_name(cb->pad[act], val, sizeof(val));
            } else {
                tv_controls_key_name(cb->keys[act], val, sizeof(val));
            }
        } else if (idx == action_rows) {
            lbl = "INVERT PITCH";
            SDL_strlcpy(val, cb->invert_pitch ? "ON" : "OFF", sizeof(val));
        } else {
            lbl = "RESET DEFAULTS";
            val[0] = '\0';
            lbl_col = selected ? white : orange;
        }

        if (selected) {
            SDL_FRect bar = {x0 + (TV_MONITOR_X + 5.0f) * sx, y0 + (y - 1.0f) * sy,
                             (TV_MONITOR_W - 14.0f) * sx, 8.5f * sy};
            if (!SDL_SetRenderScale(r, 1, 1)
                || !SDL_SetRenderDrawColor(r, 180, 95, 25, 110)
                || !SDL_RenderFillRect(r, &bar))
                return 0;
            ok = vga_text(r, x0, y0, sx, sy, TV_MONITOR_X + 4.0f, y, ">", orange);
        }
        if (ok) ok = vga_text(r, x0, y0, sx, sy, col_label, y, lbl, lbl_col);
        if (ok && val[0]) ok = vga_text(r, x0, y0, sx, sy, col_val, y, val, val_col);
    }

    /* Scroll indicators when list extends beyond visible window. */
    if (ok && start > 0)
        ok = vga_text(r, x0, y0, sx, sy, TV_MONITOR_X + TV_MONITOR_W - 10.0f, row_top, "^", orange);
    if (ok && start + visible_rows < total_rows)
        ok = vga_text(r, x0, y0, sx, sy, TV_MONITOR_X + TV_MONITOR_W - 10.0f,
                      row_top + (visible_rows - 1) * row_gap, "v", orange);

    /* Footer hint. */
    if (ok) {
        const char *hint = f->controls_listening
            ? (is_pad ? "PRESS BUTTON/TRIGGER (START:CANCEL)" : "PRESS NEW KEY (ESC TO CANCEL)")
            : "ENTER/A:BIND  L/R:TAB  ESC/B:BACK";
        float hx = TV_MONITOR_X + (TV_MONITOR_W - vga_text_width(hint)) * 0.5f;
        ok = vga_text(r, x0, y0, sx, sy, hx, TV_MONITOR_Y + TV_MONITOR_H - 11.0f, hint,
                      f->controls_listening ? orange : dim_green);
    }
    return ok;
}

static int controls_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    const TvControlBindings *cb = &f->controls;
    char kb_lines[8][32], pad_lines[8][32];
    char k1[16], k2[16], p1[16], p2[16];
    const float col_kb = TV_MONITOR_X + 6.0f;
    const float col_pad = TV_MONITOR_X + 138.0f;
    const float header_y = TV_MONITOR_Y + 12.0f;
    const float row_top = TV_MONITOR_Y + 25.0f;
    const float row_gap = 8.5f;
    float sx, sy, x0, y0;
    int i, ok = 1;
    if (!monitor_screen(f, r, width, height)) return 0;
    bezel_transform(width, height, &sx, &sy, &x0, &y0);
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)) return 0;
    if (f->controls_editable) {
        ok = controls_screen_editor(f, r, x0, y0, sx, sy);
        if (!SDL_SetRenderScale(r, 1, 1)
            || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
        return ok;
    }

    tv_controls_key_name(cb->keys[TV_ACT_PITCH_UP], k1, sizeof(k1));
    tv_controls_key_name(cb->keys[TV_ACT_TURN_LEFT], k2, sizeof(k2));
    if (cb->keys[TV_ACT_PITCH_UP] == SDL_SCANCODE_UP && cb->keys[TV_ACT_PITCH_DOWN] == SDL_SCANCODE_DOWN
        && cb->keys[TV_ACT_TURN_LEFT] == SDL_SCANCODE_LEFT && cb->keys[TV_ACT_TURN_RIGHT] == SDL_SCANCODE_RIGHT)
        snprintf(kb_lines[0], sizeof(kb_lines[0]), "STEER: ARROWS");
    else
        snprintf(kb_lines[0], sizeof(kb_lines[0]), "STEER: %s/%s..", k1, k2);
    tv_controls_key_name(cb->keys[TV_ACT_FIRE], k1, sizeof(k1));
    snprintf(kb_lines[1], sizeof(kb_lines[1]), "FIRE: %s", k1);
    tv_controls_key_name(cb->keys[TV_ACT_AFTERBURNER], k1, sizeof(k1));
    snprintf(kb_lines[2], sizeof(kb_lines[2]), "AFTERBURN: %s", k1);
    tv_controls_key_name(cb->keys[TV_ACT_THROTTLE_UP], k1, sizeof(k1));
    tv_controls_key_name(cb->keys[TV_ACT_THROTTLE_DOWN], k2, sizeof(k2));
    snprintf(kb_lines[3], sizeof(kb_lines[3]), "THROTTLE: %s / %s", k1, k2);
    tv_controls_key_name(cb->keys[TV_ACT_PREV_WEAPON], k1, sizeof(k1));
    tv_controls_key_name(cb->keys[TV_ACT_NEXT_WEAPON], k2, sizeof(k2));
    snprintf(kb_lines[4], sizeof(kb_lines[4]), "WEAP: 1-7 %s/%s", k1, k2);
    tv_controls_key_name(cb->keys[TV_ACT_CAMERA], k1, sizeof(k1));
    tv_controls_key_name(cb->keys[TV_ACT_SIGHT], k2, sizeof(k2));
    snprintf(kb_lines[5], sizeof(kb_lines[5]), "CAM/SIGHT: %s / %s", k1, k2);
    snprintf(kb_lines[6], sizeof(kb_lines[6]), "SAVE: F2/F3/F6");
    snprintf(kb_lines[7], sizeof(kb_lines[7]), "PAUSE/HELP: ESC/F1");

    snprintf(pad_lines[0], sizeof(pad_lines[0]), "STEER: L-STICK");
    tv_controls_pad_name(cb->pad[TV_ACT_FIRE], p1, sizeof(p1));
    snprintf(pad_lines[1], sizeof(pad_lines[1]), "FIRE: %s", p1);
    tv_controls_pad_name(cb->pad[TV_ACT_AFTERBURNER], p1, sizeof(p1));
    snprintf(pad_lines[2], sizeof(pad_lines[2]), "AFTERBURN: %s", p1);
    snprintf(pad_lines[3], sizeof(pad_lines[3]), "THROTTLE: R-STK/DPAD");
    tv_controls_pad_name(cb->pad[TV_ACT_PREV_WEAPON], p1, sizeof(p1));
    tv_controls_pad_name(cb->pad[TV_ACT_NEXT_WEAPON], p2, sizeof(p2));
    snprintf(pad_lines[4], sizeof(pad_lines[4]), "WEAPONS: %s / %s", p1, p2);
    tv_controls_pad_name(cb->pad[TV_ACT_CAMERA], p1, sizeof(p1));
    tv_controls_pad_name(cb->pad[TV_ACT_SIGHT], p2, sizeof(p2));
    snprintf(pad_lines[5], sizeof(pad_lines[5]), "CAM/SIGHT: %s / %s", p1, p2);
    snprintf(pad_lines[6], sizeof(pad_lines[6]), "MENU: A / B");
    snprintf(pad_lines[7], sizeof(pad_lines[7]), "PAUSE/HELP: STR/VIEW");

    ok = vga_text(r, x0, y0, sx, sy, col_kb, header_y, "KEYBOARD", orange)
      && vga_text(r, x0, y0, sx, sy, col_pad, header_y, "XBOX CONTROLLER", orange);
    for (i = 0; ok && i < 8; ++i) {
        float y = row_top + i * row_gap;
        ok = vga_text(r, x0, y0, sx, sy, col_kb, y, kb_lines[i], white)
          && vga_text(r, x0, y0, sx, sy, col_pad, y, pad_lines[i], green);
    }
    if (ok) {
        const char *hint = "PRESS ANY KEY OR B TO CLOSE";
        float hx = TV_MONITOR_X + (TV_MONITOR_W - vga_text_width(hint)) * 0.5f;
        ok = vga_text(r, x0, y0, sx, sy, hx, TV_MONITOR_Y + TV_MONITOR_H - 11.0f, hint, dim_green);
    }
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    return ok;
}

/* One credits line centred in the 320x200 overlay space; a name^call-sign
   pair renders in the two columns of the original beta tester list. */
static int credits_line(TvFrontend *f, SDL_Renderer *r, float x0, float y,
                        const char *text, SDL_Color color)
{
    const float scale = .4f;
    char name[64];
    const char *callsign = strchr(text, '^');
    size_t length = callsign ? (size_t)(callsign - text) : strlen(text);
    if (!text[0]) return 1;
    if (length >= sizeof(name)) length = sizeof(name) - 1;
    memcpy(name, text, length);
    name[length] = '\0';
    if (callsign) {
        /* The two columns of the original beta tester list: the names start
           at x=20, the call signs at x=190; each column shrinks to fit. */
        int name_width = 0, sign_width = 0;
        SDL_Texture *left = menu_line(f, r, name, 0, color, &name_width);
        SDL_Texture *right = menu_line(f, r, callsign + 1, 0, color, &sign_width);
        if (left && right) {
            float name_fit = fminf(scale, 160.f / name_width);
            float sign_fit = fminf(scale, 110.f / sign_width);
            return SDL_RenderTexture(r, left, NULL, &(SDL_FRect){
                       x0 + 20, y, name_width * name_fit, (FONT_HEIGHT + 2) * name_fit})
                && SDL_RenderTexture(r, right, NULL, &(SDL_FRect){
                       x0 + 190, y, sign_width * sign_fit, (FONT_HEIGHT + 2) * sign_fit});
        }
        return label(r, x0 + 20, y, scale * 3, name, color)
            && label(r, x0 + 190, y, scale * 3, callsign + 1, color);
    }
    {
        int width = 0;
        SDL_Texture *line = menu_line(f, r, name, 0, color, &width);
        if (line) {
            float fit = fminf(scale, 312.f / width);
            return SDL_RenderTexture(r, line, NULL, &(SDL_FRect){
                x0 + (320 - width * fit) / 2, y, width * fit, (FONT_HEIGHT + 2) * fit});
        }
        return label(r, x0 + (320 - strlen(name) * 7 * scale * 3) / 2, y, scale * 3, name, color);
    }
}

/* The original credits: the GAME.EXE text scrolls over the CREDITS.RAW
   artwork, like the 1995 front end, using amber-gold for section headings
   and white for names. */
static int credits_overlay(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    const float gap = TV_CREDITS_LINE_GAP;
    float scale, x0, y0, scroll = (float)f->scroll;
    size_t i;
    int ok;
    SDL_Rect clip;
    if (!overlay_begin(f, r, width, height, &scale, &x0, &y0)) return 0;
    clip.x = (int)x0; clip.y = (int)y0; clip.w = 320; clip.h = 200;
    ok = SDL_SetRenderClipRect(r, &clip);
    for (i = 0; ok && i < tv_credits_line_count; ++i) {
        float y = y0 + 200 - scroll + i * gap;
        if (y > y0 + 200) break;
        if (y + (FONT_HEIGHT + 2) * .4f > y0) {
            int is_header = (i == 0)
                || (i > 0 && tv_credits_lines[i - 1][0] == '\0')
                || (strcmp(tv_credits_lines[i], "Test Pilot^Call Sign") == 0);
            ok = credits_line(f, r, x0, y, tv_credits_lines[i], is_header ? orange : white);
        }
    }
    if (!SDL_SetRenderClipRect(r, NULL)) ok = 0;
    return overlay_end(r, ok);
}

/* Cockpit selection menus (Select Mission and Select Difficulty Level):
   reproduces GAME.EXE 0x2e200 / 0x2e3d0 with the crisp 8x8 VGA font centred
   inside the SAVESC.RAW monitor opening, 8px row pitch, bright highlight. */
static int cockpit_menu(TvFrontend *f, SDL_Renderer *r, int width, int height,
                        const char *title, const char *const *items, int count)
{
    float sx, sy, x0, y0;
    float center_x = TV_MONITOR_X + TV_MONITOR_W * 0.5f;
    float total_h = 16.0f + count * 8.0f;
    float top = TV_MONITOR_Y + (TV_MONITOR_H - total_h) * 0.5f;
    int i, ok = 1;
    bezel_transform(width, height, &sx, &sy, &x0, &y0);
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)) return 0;
    ok = vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(title) * 0.5f,
                  top, title, white);
    for (i = 0; ok && i < count; ++i) {
        SDL_Color color = i == f->selection ? green : dim_green;
        float x = center_x - vga_text_width(items[i]) * 0.5f;
        ok = vga_text(r, x0, y0, sx, sy, x, top + 16.0f + i * 8.0f, items[i], color);
    }
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    return ok;
}

/* Original 8-slot Save / Restore Game screen inside the SAVESC.RAW monitor,
   matching GAME.EXE 0x2dbe0 with the crisp 8x8 VGA font and 8px row spacing. */
static int save_load_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    const char *title = f->screen == TV_FRONT_SAVE ? "SAVE GAME" : "RESTORE GAME";
    const float col_name = TV_MONITOR_X + 10.0f;
    const float col_desc = TV_MONITOR_X + 76.0f;
    const float col_stage = TV_MONITOR_X + 216.0f;
    const float header_y = TV_MONITOR_Y + 20.0f;
    const float row_top = TV_MONITOR_Y + 32.0f;
    const float row_gap = 8.5f;
    const float center_x = TV_MONITOR_X + TV_MONITOR_W * 0.5f;
    const char *hint;
    SDL_Color hint_color;
    float sx, sy, x0, y0;
    int i, ok;
    if (!monitor_screen(f, r, width, height)) return 0;
    bezel_transform(width, height, &sx, &sy, &x0, &y0);
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)) return 0;
    ok = vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(title) * 0.5f,
                  TV_MONITOR_Y + 6.0f, title, orange)
      && vga_text(r, x0, y0, sx, sy, col_name, header_y, "Name", dim_green)
      && vga_text(r, x0, y0, sx, sy, col_desc, header_y, "Description", dim_green)
      && vga_text(r, x0, y0, sx, sy, col_stage, header_y, "Stage", dim_green);
    for (i = 0; ok && i < TV_SAVE_SLOTS; ++i) {
        const TvSaveSlotInfo *slot = &f->save_slots[i];
        int selected = i == f->selection;
        int editing = selected && f->screen == TV_FRONT_SAVE && f->save_editing;
        SDL_Color color = editing ? orange : (selected ? green : (slot->occupied ? white : dim_green));
        float y = row_top + i * row_gap;
        char name_buf[32], desc_buf[32], stage_buf[24];
        if (editing) {
            SDL_strlcpy(name_buf, f->profile.name[0] ? f->profile.name : "John Doe", sizeof(name_buf));
            snprintf(desc_buf, sizeof(desc_buf), "%s_", f->save_description);
            if (slot->occupied)
                snprintf(stage_buf, sizeof(stage_buf), "(%d-%d)", slot->planet, slot->stage);
            else
                stage_buf[0] = '\0';
        } else if (slot->occupied) {
            SDL_strlcpy(name_buf, slot->pilot_name[0] ? slot->pilot_name : "John Doe", sizeof(name_buf));
            SDL_strlcpy(desc_buf, slot->description[0] ? slot->description : "- No description -",
                        sizeof(desc_buf));
            snprintf(stage_buf, sizeof(stage_buf), "(%d-%d)", slot->planet, slot->stage);
        } else {
            SDL_strlcpy(name_buf, "- Empty -", sizeof(name_buf));
            desc_buf[0] = '\0';
            stage_buf[0] = '\0';
        }
        ok = vga_text(r, x0, y0, sx, sy, col_name, y, name_buf, color)
          && vga_text(r, x0, y0, sx, sy, col_desc, y, desc_buf, color)
          && vga_text(r, x0, y0, sx, sy, col_stage, y, stage_buf, color);
    }
    if (f->save_confirm_delete) {
        hint = "Delete this slot (Y/N) ?";
        hint_color = orange;
    } else if (f->screen == TV_FRONT_SAVE && f->save_editing) {
        hint = "ENTER: Save   ESC: Cancel";
        hint_color = green;
    } else if (f->save_error[0]) {
        hint = f->save_error;
        hint_color = orange;
    } else {
        hint = "Press DEL to erase   ESC: Back";
        hint_color = dim_green;
    }
    if (ok)
        ok = vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(hint) * 0.5f,
                      TV_MONITOR_Y + TV_MONITOR_H - 11.0f, hint, hint_color);
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    return ok;
}

/* Original pilot registration (GAME.EXE 0x4b750): the BRIEF cockpit frame
   with the rotating player ship in the upper monitor and the two prompts
   in the crisp 8x8 VGA font at x=62, y=148/156/164/172 in mixed case. */
/* Sleek cockpit On-Screen Keyboard (OSK) for controller text entry on Pilot
   Registration, Save Game description, and Top Ace Words of Wisdom. */
static int draw_osk_overlay(const TvFrontend *f, SDL_Renderer *r,
                            float x0, float y0, float sx, float sy,
                            float panel_x, float panel_y)
{
    static const char *const upper_labels[4][10] = {
        {"A","B","C","D","E","F","G","H","I","J"},
        {"K","L","M","N","O","P","Q","R","S","T"},
        {"U","V","W","X","Y","Z","0","1","2","3"},
        {"4","5","6","7","8","9","-","SP","BS","OK"}
    };
    static const char *const lower_labels[4][10] = {
        {"a","b","c","d","e","f","g","h","i","j"},
        {"k","l","m","n","o","p","q","r","s","t"},
        {"u","v","w","x","y","z","0","1","2","3"},
        {"4","5","6","7","8","9","-","SP","BS","OK"}
    };
    const float panel_w = 204.0f, panel_h = 74.0f;
    const float cell_w = 19.0f, cell_h = 13.0f;
    const float grid_x = panel_x + 7.0f, grid_y = panel_y + 7.0f;
    SDL_FRect bg = {x0 + panel_x * sx, y0 + panel_y * sy, panel_w * sx, panel_h * sy};
    SDL_FRect border = {bg.x - sx, bg.y - sy, bg.w + 2.0f * sx, bg.h + 2.0f * sy};
    if (!SDL_SetRenderScale(r, 1, 1)) return 0;
    if (!SDL_SetRenderDrawColor(r, 140, 172, 140, 255) || !SDL_RenderFillRect(r, &border)) return 0;
    if (!SDL_SetRenderDrawColor(r, 10, 16, 18, 240) || !SDL_RenderFillRect(r, &bg)) return 0;

    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 10; ++col) {
            const char *lbl = f->osk_lower ? lower_labels[row][col] : upper_labels[row][col];
            int sel = (row == f->osk_row && col == f->osk_col);
            float cx = grid_x + col * cell_w;
            float cy = grid_y + row * cell_h;
            if (sel) {
                SDL_FRect hi = {x0 + (cx - 1.5f) * sx, y0 + (cy - 1.5f) * sy,
                                (cell_w - 1.0f) * sx, (cell_h - 1.5f) * sy};
                if (!SDL_SetRenderScale(r, 1, 1)
                    || !SDL_SetRenderDrawColor(r, 226, 137, 65, 255)
                    || !SDL_RenderFillRect(r, &hi))
                    return 0;
            }
            float lw = vga_text_width(lbl);
            float tx = cx + (cell_w - 2.0f - lw) * 0.5f;
            SDL_Color ink = sel ? (SDL_Color){10, 12, 14, 255}
                          : (row == 3 && col >= 7) ? orange : white;
            if (!vga_text(r, x0, y0, sx, sy, tx, cy + 1.0f, lbl, ink)) return 0;
        }
    }
    {
        const char *hint = f->osk_lower
            ? "A:TYPE X:DEL Y:ABC START:OK"
            : "A:TYPE X:DEL Y:abc START:OK";
        float hx = panel_x + (panel_w - vga_text_width(hint)) * 0.5f;
        if (!vga_text(r, x0, y0, sx, sy, hx, panel_y + panel_h - 11.0f, hint, green))
            return 0;
    }
    return 1;
}

static int pilot_screen(TvFrontend *f, SDL_Renderer *r, int width, int height,
                        TvFrontendPreview preview, void *context)
{
    const double aspect = f->ui_mode ? 16.0 / 9 : 4.0 / 3;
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
    int i, ok = 0;
    if (!SDL_SetRenderScale(r, 1, 1)) return 0;
    if (!background(f, r, BRIEF, width, height, 1, aspect)) return 0;
    if (preview && !preview(context, r, f, ship_view)) return 0;
    snprintf(name, sizeof(name), "%s%s",
             f->draft.name[0] ? f->draft.name : (f->osk_open ? "" : "John Doe"),
             f->selection == 0 ? "_" : "");
    snprintf(callsign, sizeof(callsign), "%s%s",
             f->draft.callsign[0] ? f->draft.callsign : (f->osk_open ? "" : "Ice Man"),
             f->selection == 1 ? "_" : "");
    items[0] = "Enter your name, pilot";
    items[1] = name;
    items[2] = "Enter your call sign";
    items[3] = callsign;
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)) return 0;
    for (i = 0; i < 4; ++i) {
        SDL_Color color = ((i == 1 && f->selection == 0) || (i == 3 && f->selection == 1))
            ? white : (i == 0 || i == 2 ? green : dim_green);
        if (!vga_text(r, img_x, img_y, scale_x, scale_y, 62.0f, 148.0f + i * 8.0f, items[i], color))
            goto done;
    }
    if (f->osk_open) {
        if (!draw_osk_overlay(f, r, img_x, img_y, scale_x, scale_y, 58.0f, 26.0f))
            goto done;
    } else {
        const char *hint = "X: ON-SCREEN KEYBOARD   A: ACCEPT";
        float hx = (320.0f - vga_text_width(hint)) * 0.5f;
        if (!vga_text(r, img_x, img_y, scale_x, scale_y, hx, 184.0f, hint, dim_green))
            goto done;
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
    /* The 320x200 BRIEF/VEL2 artwork presents at its 4:3 shape in the
       original presentation; the stretch presentation keeps 16:9. */
    const double aspect = f->ui_mode ? 16.0 / 9 : 4.0 / 3;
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

static int intro_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    return background(f, r, f->screen == TV_FRONT_PUBLISHER ? PUBLISHER :
                      f->screen == TV_FRONT_LOGO ? LOGO : TITLE, width, height, 1, 4.0 / 3);
}


static int credits_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    /* The original credits share the transmission screen's VEL2 artwork. */
    const double aspect = f->ui_mode ? 16.0 / 9 : 4.0 / 3;
    if (!background(f, r, STORY, width, height, 1, aspect)) return 0;
    return credits_overlay(f, r, width, height);
}

static int cockpit_select_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    static const char *const episodes[] = {"Episode One: Tactical Strike",
        "Episode Two: Heavy Fire", "Episode Three: The Mad God", "Hidden Planet"};
    static const char *const difficulty_names[] = {"Easy", "Normal", "Hard", "Terminal"};
    int hidden = (f->has_hidden_episode
        && SDL_strcasecmp(f->profile.name, "Terminal") == 0
        && (SDL_strcasecmp(f->profile.callsign, "Velocity") == 0
            || SDL_strcasecmp(f->profile.callsign, "Reality") == 0));
    if (!monitor_screen(f, r, width, height)) return 0;
    if (f->screen == TV_FRONT_EPISODES) {
        const char *items[5];
        int count = 3;
        for (int i = 0; i < count; ++i) items[i] = episodes[i];
        items[count++] = "Custom Episodes";
        if (hidden) items[count++] = episodes[3];
        return cockpit_menu(f, r, width, height, "Select Mission", items, count);
    }
    if (f->screen == TV_FRONT_CUSTOM_EPISODES) {
        const char *items[62];
        int count = 0;
        if (f->mods && f->mods->count > 0) {
            size_t n = f->mods->count < 60 ? f->mods->count : 60;
            for (size_t i = 0; i < n; ++i) items[count++] = f->mods->items[i].title;
        } else {
            items[count++] = "No Custom Episodes";
        }
        items[count++] = "Back";
        return cockpit_menu(f, r, width, height, "Custom Episodes", items, count);
    }
    return cockpit_menu(f, r, width, height, "Select Difficulty Level", difficulty_names, 4);
}

/* Builds the debrief statistics text shown on the cockpit screen. */
static void debrief_text(const TvFrontend *f, char *stats, size_t size)
{
    char organic[64] = "";
    char level[64];
    if (f->debrief.organic)
        snprintf(organic, sizeof(organic), "ORGANIC ENTITIES DESTROYED: %u\n\n", f->debrief.organic);
    SDL_strlcpy(level, f->level_name, sizeof(level));
    uppercase(level);
    snprintf(stats, size, "AIR TARGETS DESTROYED: %u\n\nGROUND TARGETS DESTROYED: %u\n\n%s"
        "TUNNELS FOUND: %u\n\n%s COMPLETE.\n%s",
        f->debrief.air, f->debrief.ground, organic, f->debrief.tunnels, level,
        f->has_next ? "CONTINUE TO THE NEXT LEVEL." : "CAMPAIGN COMPLETE.");
}

static int cockpit_text(TvFrontend *f, SDL_Renderer *r, int width, int height,
                        TvFrontendPreview preview, void *context)
{
    switch (f->screen) {
    case TV_FRONT_STORY:
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   f->story, (size_t)(f->time * 70), 1, 0);
    case TV_FRONT_CLOSING:
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   f->closing, (size_t)(f->time * 70), 1, 0);
    case TV_FRONT_BRIEFING:
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   f->briefing, SIZE_MAX, 0, f->scroll);
    case TV_FRONT_TACTICAL:
        return cockpit_text_screen(f, r, width, height, preview, context,
            f->objects->definitions[f->objects->objects[f->report_object].definition].description,
            (size_t)(f->time * 24), 0, 0);
    default: {
        char stats[512];
        debrief_text(f, stats, sizeof(stats));
        return cockpit_text_screen(f, r, width, height, preview, context,
                                   stats, SIZE_MAX, 0, 0);
    }
    }
}

/* Fills title, items and optional hint for the current original_menu screen.
   Returns the item count, or 0 when the screen has no menu content. */
static int menu_content(const TvFrontend *f, char option[12][96], const char *items[12],
                        const char **title, const char **hint)
{
    *hint = NULL;
    switch (f->screen) {
    case TV_FRONT_MAIN: {
        static const char *const main_items[] = {"Play Game", "Options", "Instructions",
                                                 "Scores/Credits", "Level Editor", "Quit"};
        *title = "Main Menu";
        memcpy(items, main_items, sizeof(main_items));
        return 6;
    }
    case TV_FRONT_OPTIONS:
        *title = "Options Menu";
        option_lines(f, option, items);
        return 11;
    case TV_FRONT_PLAY: {
        int count = 0;
        *title = "Play Game";
        items[count++] = "New Game";
        if (f->has_game) items[count++] = "Resume Game";
        if (f->has_game) items[count++] = "Save Game";
        items[count++] = "Restore Game";
        if (f->test_campaign) items[count++] = "Level Selection";
        items[count++] = "Back";
        return count;
    }
    case TV_FRONT_LEVELS: {
        const TvVoxEntry *entry = frontend_selected_level(f);
        if (!entry) return 0;
        *title = "Level Selection";
        *hint = "Left / Right or Enter: Change Selection";
        if (f->selected_episode == TV_CAMPAIGN_HIDDEN_EPISODE)
            snprintf(option[0], sizeof(option[0]), "Episode: Hidden Planet");
        else
            snprintf(option[0], sizeof(option[0]), "Episode: %zu / 3", f->selected_episode + 1);
        snprintf(option[1], sizeof(option[1]), "Level: %s", entry->level_name);
        items[0] = option[0]; items[1] = option[1];
        items[2] = "Start Level"; items[3] = "Back";
        return 4;
    }
    case TV_FRONT_QUIT: {
        static const char *const quit_items[] = {"Yes", "No"};
        *title = "Quit Game";
        memcpy(items, quit_items, sizeof(quit_items));
        return 2;
    }
    case TV_FRONT_GAME_OVER: {
        static const char *const game_over_items[] = {"Retry Mission", "Main Menu"};
        *title = "Game Over";
        memcpy(items, game_over_items, sizeof(game_over_items));
        return 2;
    }
    case TV_FRONT_RETURN: {
        static const char *const return_items[] = {"Yes", "No"};
        *title = "Return to Menu?";
        memcpy(items, return_items, sizeof(return_items));
        return 2;
    }
    case TV_FRONT_RESTART: {
        static const char *const restart_items[] = {"Yes", "No"};
        *title = "Replace Current Game?";
        memcpy(items, restart_items, sizeof(restart_items));
        return 2;
    }
    default: return 0;
    }
}

static int menu_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    char option[12][96];
    const char *items[12];
    const char *title, *hint;
    int count = menu_content(f, option, items, &title, &hint);
    if (!count) return 0;
    if (!background(f, r, TITLE, width, height, 0, 4.0 / 3)) return 0;
    return original_menu(f, r, width, height, title, items, count, hint);
}

/* Darkened artwork with a centred bitmap-font notice; also the fallback for
   screens without their own layout (flight and movie hand-offs). */
static int notice_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    /* The original presentation scales the notice with the centred 4:3
       region; the stretch presentation with the full window. */
    float scale = f->ui_mode ? (float)fmin(width / 1280.0, height / 720.0)
        : (float)fmin(width, height * 4.0 / 3.0) / 1280.0f;
    float vw = width / scale, vh = height / scale;
    int ok = 1;
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)
        || !SDL_SetRenderDrawColor(r, 4, 12, 14, 180) || !SDL_RenderFillRect(r, NULL)
        || !SDL_SetRenderScale(r, scale, scale)) return 0;
    if (f->screen == TV_FRONT_LEVEL_ERROR) {
        char stats[512];
        snprintf(stats, sizeof(stats),
            "CANNOT LOAD: %s\n\nTHIS LEVEL COULD NOT BE INITIALIZED.\n"
            "SEE THE TERMINAL OUTPUT FOR THE EXACT ERROR.\nNO LEVELS HAVE BEEN SKIPPED.\n\n"
            "ENTER OR ESC: RETURN TO MENU", f->load_error);
        ok = font_line_centered(f, r, vw, 205, 1.6f, "LEVEL LOADING STOPPED", orange)
            && font_body(f, r, stats, 80, 290, vw - 160, vh - 70, 1.1f, green);
    } else if (f->screen == TV_FRONT_MISSION_COMPLETE) {
        ok = font_line_centered(f, r, vw, 205, 1.6f, "MISSION COMPLETE", orange);
    }
    if (!SDL_SetRenderClipRect(r, NULL) || !SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    if (!ok) fprintf(stderr, "Cannot draw frontend screen %d: %s\n", f->screen, SDL_GetError());
    return ok;
}

/* Original Top Aces high-score screen (GAME.EXE 0x2f140) inside SAVESC.RAW:
   title, #1 pilot's Words of Wisdom quote, and the 5-row Callsign/Air/Ground/
   Green/Score table in the crisp 8x8 VGA font. */
static int scores_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    const float center_x = TV_MONITOR_X + TV_MONITOR_W * 0.5f;
    char wisdom_by[64], wisdom_quote[64];
    float sx, sy, x0, y0;
    int i, ok;
    if (!monitor_screen(f, r, width, height)) return 0;
    bezel_transform(width, height, &sx, &sy, &x0, &y0);
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)) return 0;
    snprintf(wisdom_by, sizeof(wisdom_by), "Words of Wisdom from %s",
             f->scores.entries[0].callsign[0] ? f->scores.entries[0].callsign : "Ice Man");
    snprintf(wisdom_quote, sizeof(wisdom_quote), "\"%s\"", f->scores.wisdom);
    ok = vga_text(r, x0, y0, sx, sy, center_x - vga_text_width("Top Aces") * 0.5f,
                  32.0f, "Top Aces", white)
      && vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(wisdom_by) * 0.5f,
                  46.0f, wisdom_by, dim_green)
      && vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(wisdom_quote) * 0.5f,
                  58.0f, wisdom_quote, orange)
      && vga_text(r, x0, y0, sx, sy, 36.0f, 74.0f, "Callsign", white)
      && vga_text(r, x0, y0, sx, sy, 122.0f, 74.0f, "Air", white)
      && vga_text(r, x0, y0, sx, sy, 158.0f, 74.0f, "Ground", white)
      && vga_text(r, x0, y0, sx, sy, 204.0f, 74.0f, "Green", green)
      && vga_text(r, x0, y0, sx, sy, 248.0f, 74.0f, "Score", white);
    for (i = 0; ok && i < TV_SCORE_ENTRIES; ++i) {
        const TvScoreEntry *e = &f->scores.entries[i];
        SDL_Color color = i == f->score_rank ? green : white;
        float y = 88.0f + i * 9.0f;
        char air_s[16], ground_s[16], green_s[16], score_s[16];
        snprintf(air_s, sizeof(air_s), "%d", e->air);
        snprintf(ground_s, sizeof(ground_s), "%d", e->ground);
        snprintf(green_s, sizeof(green_s), "%d", e->green);
        snprintf(score_s, sizeof(score_s), "%d", e->score);
        ok = vga_text(r, x0, y0, sx, sy, 36.0f, y, e->callsign, color)
          && vga_text(r, x0, y0, sx, sy, 122.0f, y, air_s, color)
          && vga_text(r, x0, y0, sx, sy, 158.0f, y, ground_s, color)
          && vga_text(r, x0, y0, sx, sy, 204.0f, y, green_s, green)
          && vga_text(r, x0, y0, sx, sy, 248.0f, y, score_s, color);
    }
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    return ok;
}

/* Original Words of Wisdom prompt (GAME.EXE 0x2f5d0) when setting a new #1. */
static int wisdom_screen(TvFrontend *f, SDL_Renderer *r, int width, int height)
{
    const float center_x = TV_MONITOR_X + TV_MONITOR_W * 0.5f;
    static const char line1[] = "You have the high score.";
    static const char line2[] = "Please type some words of wisdom";
    char draft[TV_SCORE_WISDOM_SIZE + 4];
    float sx, sy, x0, y0;
    int ok;
    if (!monitor_screen(f, r, width, height)) return 0;
    bezel_transform(width, height, &sx, &sy, &x0, &y0);
    if (!SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND)) return 0;
    snprintf(draft, sizeof(draft), "%s_", f->wisdom_draft);
    ok = vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(line1) * 0.5f, 48.0f, line1, orange)
      && vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(line2) * 0.5f, 64.0f, line2, white)
      && vga_text(r, x0, y0, sx, sy, center_x - vga_text_width(draft) * 0.5f, 84.0f, draft, green);
    if (!SDL_SetRenderScale(r, 1, 1)
        || !SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE)) ok = 0;
    return ok;
}

static int draw_screen(TvFrontend *f, SDL_Renderer *r, int width, int height,
                       TvFrontendPreview preview, void *context)
{
    switch (f->screen) {
    case TV_FRONT_PUBLISHER: case TV_FRONT_LOGO: case TV_FRONT_TITLE:
        return intro_screen(f, r, width, height);
    case TV_FRONT_CONTROLS: return controls_screen(f, r, width, height);
    case TV_FRONT_HELP: return help_screen(f, r, width, height);
    case TV_FRONT_CREDITS: return credits_screen(f, r, width, height);
    case TV_FRONT_EPISODES: case TV_FRONT_CUSTOM_EPISODES: case TV_FRONT_DIFFICULTY:
        return cockpit_select_screen(f, r, width, height);
    case TV_FRONT_SAVE: case TV_FRONT_LOAD:
        return save_load_screen(f, r, width, height);
    case TV_FRONT_SCORES:
        return scores_screen(f, r, width, height);
    case TV_FRONT_WISDOM:
        return wisdom_screen(f, r, width, height);
    case TV_FRONT_STORY: case TV_FRONT_CLOSING: case TV_FRONT_BRIEFING:
    case TV_FRONT_TACTICAL: case TV_FRONT_DEBRIEF:
        return cockpit_text(f, r, width, height, preview, context);
    case TV_FRONT_PILOT: return pilot_screen(f, r, width, height, preview, context);
    case TV_FRONT_MAIN: case TV_FRONT_PLAY: case TV_FRONT_LEVELS: case TV_FRONT_OPTIONS:
    case TV_FRONT_QUIT: case TV_FRONT_RETURN: case TV_FRONT_RESTART: case TV_FRONT_GAME_OVER:
        return menu_screen(f, r, width, height);
    default:
        if (!background(f, r, BRIEF, width, height, 0, 4.0 / 3)) return 0;
        return notice_screen(f, r, width, height);
    }
}

int tv_frontend_draw(TvFrontend *f, SDL_Renderer *r, TvFrontendPreview preview, void *context)
{
    int width, height;
    if (!SDL_GetCurrentRenderOutputSize(r, &width, &height)) return 0;
    return draw_screen(f, r, width, height, preview, context);
}
