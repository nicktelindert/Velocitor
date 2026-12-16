#define NK_IMPLEMENTATION
#include "nk_sdl3.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    float pos[2];
    float uv[2];
    SDL_FColor col;
} NkSdl3Vertex;

struct TvNkSdl3 {
    SDL_Window *window;
    SDL_Renderer *renderer;
    struct nk_context ctx;
    struct nk_font_atlas atlas;
    struct nk_buffer cmds;
    struct nk_draw_null_texture tex_null;
    SDL_Texture *font_tex;
    Uint64 last_ticks;
};

static void nk_sdl3_clip_copy(nk_handle usr, const char *text, int len)
{
    char *buf;
    (void)usr;
    if (!text || len <= 0) return;
    buf = malloc((size_t)len + 1);
    if (!buf) return;
    memcpy(buf, text, (size_t)len);
    buf[len] = '\0';
    SDL_SetClipboardText(buf);
    free(buf);
}

static void nk_sdl3_clip_paste(nk_handle usr, struct nk_text_edit *edit)
{
    char *text = SDL_GetClipboardText();
    (void)usr;
    if (text) {
        nk_textedit_paste(edit, text, (int)strlen(text));
        SDL_free(text);
    }
}

TvNkSdl3 *tv_nk_sdl3_init(SDL_Window *window, SDL_Renderer *renderer)
{
    TvNkSdl3 *nk = calloc(1, sizeof(*nk));
    const void *image;
    int w = 0, h = 0;
    if (!nk) return NULL;
    nk->window = window;
    nk->renderer = renderer;
    nk->last_ticks = SDL_GetTicks();

    nk_init_default(&nk->ctx, 0);
    nk->ctx.clip.copy = nk_sdl3_clip_copy;
    nk->ctx.clip.paste = nk_sdl3_clip_paste;
    nk->ctx.clip.userdata = nk_handle_ptr(0);
    nk_buffer_init_default(&nk->cmds);

    nk_font_atlas_init_default(&nk->atlas);
    nk_font_atlas_begin(&nk->atlas);
    struct nk_font *font = nk_font_atlas_add_default(&nk->atlas, 15.0f, NULL);
    image = nk_font_atlas_bake(&nk->atlas, &w, &h, NK_FONT_ATLAS_RGBA32);
    if (image && w > 0 && h > 0) {
        SDL_Surface *surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32,
                                                  (void *)image, w * 4);
        if (surf) {
            nk->font_tex = SDL_CreateTextureFromSurface(renderer, surf);
            SDL_DestroySurface(surf);
            if (nk->font_tex) {
                SDL_SetTextureBlendMode(nk->font_tex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(nk->font_tex, SDL_SCALEMODE_LINEAR);
            }
        }
    }
    nk_font_atlas_end(&nk->atlas, nk_handle_ptr(nk->font_tex), &nk->tex_null);
    if (font) nk_style_set_font(&nk->ctx, &font->handle);
    return nk;
}

struct nk_context *tv_nk_sdl3_context(TvNkSdl3 *nk)
{
    return nk ? &nk->ctx : NULL;
}

void tv_nk_sdl3_input_begin(TvNkSdl3 *nk)
{
    Uint64 now;
    if (!nk) return;
    now = SDL_GetTicks();
    nk->ctx.delta_time_seconds = (float)(now - nk->last_ticks) / 1000.0f;
    nk->last_ticks = now;
    nk_input_begin(&nk->ctx);
}

void tv_nk_sdl3_input_end(TvNkSdl3 *nk)
{
    if (nk) nk_input_end(&nk->ctx);
}

int tv_nk_sdl3_handle_event(TvNkSdl3 *nk, const SDL_Event *ev)
{
    struct nk_context *ctx;
    if (!nk || !ev) return 0;
    ctx = &nk->ctx;
    switch (ev->type) {
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_KEY_DOWN: {
        int down = (ev->type == SDL_EVENT_KEY_DOWN);
        SDL_Keycode sym = ev->key.key;
        SDL_Keymod mod = ev->key.mod;
        int ctrl = (mod & SDL_KMOD_CTRL) != 0;
        if (sym == SDLK_RSHIFT || sym == SDLK_LSHIFT) nk_input_key(ctx, NK_KEY_SHIFT, down);
        else if (sym == SDLK_DELETE) nk_input_key(ctx, NK_KEY_DEL, down);
        else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) nk_input_key(ctx, NK_KEY_ENTER, down);
        else if (sym == SDLK_TAB) nk_input_key(ctx, NK_KEY_TAB, down);
        else if (sym == SDLK_BACKSPACE) nk_input_key(ctx, NK_KEY_BACKSPACE, down);
        else if (sym == SDLK_HOME) {
            nk_input_key(ctx, NK_KEY_TEXT_START, down);
            nk_input_key(ctx, NK_KEY_SCROLL_START, down);
        } else if (sym == SDLK_END) {
            nk_input_key(ctx, NK_KEY_TEXT_END, down);
            nk_input_key(ctx, NK_KEY_SCROLL_END, down);
        } else if (sym == SDLK_PAGEDOWN) nk_input_key(ctx, NK_KEY_SCROLL_DOWN, down);
        else if (sym == SDLK_PAGEUP) nk_input_key(ctx, NK_KEY_SCROLL_UP, down);
        else if (sym == SDLK_Z && ctrl) nk_input_key(ctx, NK_KEY_TEXT_UNDO, down);
        else if (sym == SDLK_R && ctrl) nk_input_key(ctx, NK_KEY_TEXT_REDO, down);
        else if (sym == SDLK_C && ctrl) nk_input_key(ctx, NK_KEY_COPY, down);
        else if (sym == SDLK_V && ctrl) nk_input_key(ctx, NK_KEY_PASTE, down);
        else if (sym == SDLK_X && ctrl) nk_input_key(ctx, NK_KEY_CUT, down);
        else if (sym == SDLK_B && ctrl) nk_input_key(ctx, NK_KEY_TEXT_LINE_START, down);
        else if (sym == SDLK_E && ctrl) nk_input_key(ctx, NK_KEY_TEXT_LINE_END, down);
        else if (sym == SDLK_UP) nk_input_key(ctx, NK_KEY_UP, down);
        else if (sym == SDLK_DOWN) nk_input_key(ctx, NK_KEY_DOWN, down);
        else if (sym == SDLK_LEFT) {
            nk_input_key(ctx, ctrl ? NK_KEY_TEXT_WORD_LEFT : NK_KEY_LEFT, down);
        } else if (sym == SDLK_RIGHT) {
            nk_input_key(ctx, ctrl ? NK_KEY_TEXT_WORD_RIGHT : NK_KEY_RIGHT, down);
        } else {
            return 0;
        }
        return 1;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        int down = (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN);
        int x = (int)ev->button.x, y = (int)ev->button.y;
        if (ev->button.button == SDL_BUTTON_LEFT) {
            if (down && ev->button.clicks > 1)
                nk_input_button(ctx, NK_BUTTON_DOUBLE, x, y, nk_true);
            nk_input_button(ctx, NK_BUTTON_LEFT, x, y, down);
        } else if (ev->button.button == SDL_BUTTON_MIDDLE) {
            nk_input_button(ctx, NK_BUTTON_MIDDLE, x, y, down);
        } else if (ev->button.button == SDL_BUTTON_RIGHT) {
            nk_input_button(ctx, NK_BUTTON_RIGHT, x, y, down);
        }
        return 1;
    }
    case SDL_EVENT_MOUSE_MOTION:
        nk_input_motion(ctx, (int)ev->motion.x, (int)ev->motion.y);
        return 1;
    case SDL_EVENT_TEXT_INPUT: {
        const char *p = ev->text.text;
        int rem = p ? (int)strlen(p) : 0;
        while (rem > 0) {
            nk_rune rune = 0;
            int dec = nk_utf_decode(p, &rune, rem);
            if (dec <= 0) break;
            nk_input_unicode(ctx, rune);
            p += dec;
            rem -= dec;
        }
        return 1;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        nk_input_scroll(ctx, nk_vec2(ev->wheel.x, ev->wheel.y));
        return 1;
    default:
        return 0;
    }
}

void tv_nk_sdl3_render(TvNkSdl3 *nk, SDL_Renderer *renderer)
{
    static const struct nk_draw_vertex_layout_element vertex_layout[] = {
        {NK_VERTEX_POSITION, NK_FORMAT_FLOAT, NK_OFFSETOF(NkSdl3Vertex, pos)},
        {NK_VERTEX_TEXCOORD, NK_FORMAT_FLOAT, NK_OFFSETOF(NkSdl3Vertex, uv)},
        {NK_VERTEX_COLOR, NK_FORMAT_R32G32B32A32_FLOAT, NK_OFFSETOF(NkSdl3Vertex, col)},
        {NK_VERTEX_LAYOUT_END}
    };
    struct nk_convert_config cfg;
    struct nk_buffer vbuf, ebuf;
    const struct nk_draw_command *cmd;
    const nk_draw_index *offset;
    const NkSdl3Vertex *verts;
    int out_w = 0, out_h = 0, win_w = 0, win_h = 0;
    float sx = 1.0f, sy = 1.0f;

    if (!nk || !renderer) return;
    SDL_GetCurrentRenderOutputSize(renderer, &out_w, &out_h);
    SDL_GetWindowSize(nk->window, &win_w, &win_h);
    if (win_w > 0 && win_h > 0 && out_w > 0 && out_h > 0) {
        sx = (float)out_w / (float)win_w;
        sy = (float)out_h / (float)win_h;
        SDL_SetRenderScale(renderer, sx, sy);
    }

    memset(&cfg, 0, sizeof(cfg));
    cfg.vertex_layout = vertex_layout;
    cfg.vertex_size = sizeof(NkSdl3Vertex);
    cfg.vertex_alignment = NK_ALIGNOF(NkSdl3Vertex);
    cfg.tex_null = nk->tex_null;
    cfg.circle_segment_count = 22;
    cfg.curve_segment_count = 22;
    cfg.arc_segment_count = 22;
    cfg.global_alpha = 1.0f;
    cfg.shape_AA = NK_ANTI_ALIASING_ON;
    cfg.line_AA = NK_ANTI_ALIASING_ON;

    nk_buffer_init_default(&vbuf);
    nk_buffer_init_default(&ebuf);
    nk_convert(&nk->ctx, &nk->cmds, &vbuf, &ebuf, &cfg);

    verts = (const NkSdl3Vertex *)nk_buffer_memory_const(&vbuf);
    offset = (const nk_draw_index *)nk_buffer_memory_const(&ebuf);

    nk_draw_foreach(cmd, &nk->ctx, &nk->cmds) {
        if (cmd->elem_count) {
            SDL_Rect clip = {
                (int)(cmd->clip_rect.x),
                (int)(cmd->clip_rect.y),
                (int)(cmd->clip_rect.w),
                (int)(cmd->clip_rect.h)
            };
            SDL_Texture *tex = (SDL_Texture *)cmd->texture.ptr;
            int num_verts = (int)(vbuf.needed / sizeof(NkSdl3Vertex));
            SDL_SetRenderClipRect(renderer, &clip);
            SDL_RenderGeometryRaw(renderer, tex,
                &verts->pos[0], sizeof(NkSdl3Vertex),
                &verts->col, sizeof(NkSdl3Vertex),
                &verts->uv[0], sizeof(NkSdl3Vertex),
                num_verts, offset, (int)cmd->elem_count, sizeof(nk_draw_index));
            offset += cmd->elem_count;
        }
    }
    SDL_SetRenderClipRect(renderer, NULL);
    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    nk_buffer_free(&vbuf);
    nk_buffer_free(&ebuf);
    nk_clear(&nk->ctx);
}

void tv_nk_sdl3_shutdown(TvNkSdl3 *nk)
{
    if (!nk) return;
    nk_font_atlas_clear(&nk->atlas);
    nk_buffer_free(&nk->cmds);
    nk_free(&nk->ctx);
    if (nk->font_tex) SDL_DestroyTexture(nk->font_tex);
    free(nk);
}
