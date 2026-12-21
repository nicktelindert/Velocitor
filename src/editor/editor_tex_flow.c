#include "editor_internal.h"
#include <ctype.h>

int editor_normalize_vfs_path(const char *in, char *out, size_t out_size)
{
    if (!in || !out || out_size < 2) return 0;
    while (*in == '/' || *in == '\\') ++in;
    size_t pos = 0;
    for (const char *p = in; *p; ++p) {
        char c = (*p == '\\') ? '/' : (char)toupper((unsigned char)*p);
        if (c == '/' && pos > 0 && out[pos - 1] == '/') continue;
        if (pos + 1 >= out_size) return 0;
        out[pos++] = c;
    }
    out[pos] = '\0';
    return pos > 0;
}

int editor_vfs_to_pod_path(const char *canonical, char *out, size_t out_size)
{
    char norm[64];
    if (!editor_normalize_vfs_path(canonical, norm, sizeof(norm))) return 0;
    size_t len = strlen(norm);
    if (len + 1 > out_size) return 0;
    for (size_t i = 0; i < len; ++i) out[i] = (norm[i] == '/') ? '\\' : norm[i];
    out[len] = '\0';
    return 1;
}

int editor_map_custom_tex_name(size_t slot, int tex_idx, const char *working_name, char out[33])
{
    if (!out || tex_idx < 0 || tex_idx > 99) return 0;
    char base[64] = "";
    if (working_name && working_name[0]) {
        if (!editor_normalize_vfs_path(tex_base_name(working_name), base, sizeof(base))) return 0;
    }
    char canonical[64];
    int old_slot = 0, old_index = 0;
    if (slot > 1)
        snprintf(canonical, sizeof(canonical), "ART/L%zuC%02d.RAW", slot, tex_idx);
    else if (sscanf(base, "L%dC%d.RAW", &old_slot, &old_index) == 2)
        snprintf(canonical, sizeof(canonical), "ART/CUST%02d.RAW", tex_idx);
    else if (base[0])
        snprintf(canonical, sizeof(canonical), "ART/%s", base);
    else
        snprintf(canonical, sizeof(canonical), "ART/CUST%02d.RAW", tex_idx);
    return editor_vfs_to_pod_path(canonical, out, 33);
}

int editor_pod_has_collision(const TvPod *pod, const char *pod_path)
{
    if (!pod || !pod_path || !pod_path[0]) return 0;
    char target[64], entry[64];
    if (!editor_normalize_vfs_path(pod_path, target, sizeof(target))) return 0;
    for (size_t i = 0; i < pod->entry_count; ++i) {
        if (editor_normalize_vfs_path(pod->entries[i].name, entry, sizeof(entry)) &&
            strcmp(target, entry) == 0)
            return 1;
    }
    return 0;
}

void destroy_tex_previews(TvEditor *ed)
{
    if (!ed) return;
    for (size_t i = 0; i < ed->tex_preview_count; ++i) {
        if (ed->tex_previews[i]) {
            SDL_DestroyTexture(ed->tex_previews[i]);
            ed->tex_previews[i] = NULL;
        }
    }
    ed->tex_preview_count = 0;
}

void rebuild_tex_previews(TvEditor *ed)
{
    if (!ed || !ed->renderer || !ed->terrain || !ed->terrain->textures) return;
    destroy_tex_previews(ed);
    size_t count = ed->terrain->texture_count;
    if (count > TV_MAX_TEXTURES) count = TV_MAX_TEXTURES;
    for (size_t i = 0; i < count; ++i) {
        SDL_Surface *surf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
        if (!surf) break;
        SDL_Surface *preview = tv_terrain_preview(ed->terrain, ed->atlas, i);
        const unsigned char *src = ed->terrain->textures + i * 4096;
        for (int y = 0; y < 64; ++y) {
            unsigned char *row = (unsigned char *)surf->pixels + (size_t)y * surf->pitch;

            for (int x = 0; x < 64; ++x) {
                /* Terrain UVs map u along +z (bottom->top) and v along +x (left->right). */
                int u = 63 - y, v = x;
                for (int q = 0; q < ed->turns; ++q) {
                    int old = u;
                    u = 63 - v;
                    v = old;
                }
                const unsigned char *rgb = preview
                                               ? (unsigned char *)preview->pixels + v * preview->pitch + u * 4
                                               : ed->terrain->palette + src[v * 64 + u] * 3;
                memcpy(row + x * 4, rgb, 3);
                row[x * 4 + 3] = 255;
            }
        }
        SDL_DestroySurface(preview);
        SDL_Texture *tex = SDL_CreateTextureFromSurface(ed->renderer, surf);
        SDL_DestroySurface(surf);
        if (tex) {
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
            SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
        }
        ed->tex_previews[ed->tex_preview_count++] = tex;
    }
}

static SDL_EnumerationResult SDLCALL load_custom_tex_cb(void *userdata, const char *dirname,
                                                        const char *fname);

int load_textures_from_folder(TvEditor *ed, const char *folder, int replace_existing)
{
    size_t saved_count;
    int saved_custom, added;
    if (!ed || !ed->terrain || !folder || !folder[0]) return 0;
    saved_count = ed->terrain->texture_count;
    saved_custom = ed->custom_tex_count;
    if (replace_existing) {
        ed->terrain->texture_count = 0;
        ed->custom_tex_count = 0;
    }
    added = 0;
    {
        int before = ed->custom_tex_count;
        SDL_EnumerateDirectory(folder, load_custom_tex_cb, ed);
        added = ed->custom_tex_count - before;
        if (!added && ed->texture_dirty) added = 1;
    }
    if (replace_existing && added == 0) {
        ed->terrain->texture_count = saved_count;
        ed->custom_tex_count = saved_custom;
    }
    return added;
}

static unsigned char quantize_rgb(const unsigned char palette[768], unsigned char r, unsigned char g,
                                  unsigned char b)
{
    int best = 0;
    int best_dist = 0x7fffffff;
    for (int i = 0; i < 256; ++i) {
        int dr = (int)r - (int)palette[i * 3 + 0];
        int dg = (int)g - (int)palette[i * 3 + 1];
        int db = (int)b - (int)palette[i * 3 + 2];
        int dist = dr * dr + dg * dg + db * db;
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return (unsigned char)best;
}

static SDL_Surface *load_png_file(const char *path)
{
    png_image img;
    memset(&img, 0, sizeof(img));
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&img, path)) return NULL;
    img.format = PNG_FORMAT_RGBA;
    SDL_Surface *surf = SDL_CreateSurface((int)img.width, (int)img.height, SDL_PIXELFORMAT_RGBA32);
    if (!surf) {
        png_image_free(&img);
        return NULL;
    }
    if (!png_image_finish_read(&img, NULL, surf->pixels, surf->pitch, NULL)) {
        SDL_DestroySurface(surf);
        return NULL;
    }
    return surf;
}

static int ends_with_ci_ed(const char *s, const char *suf)
{
    size_t sl = strlen(s), sufl = strlen(suf);
    return sl >= sufl && SDL_strcasecmp(s + sl - sufl, suf) == 0;
}

static SDL_EnumerationResult SDLCALL load_custom_tex_cb(void *userdata, const char *dirname,
                                                        const char *fname)
{
    TvEditor *ed = (TvEditor *)userdata;
    char full[640];
    SDL_Surface *surf = NULL;
    if (!ed || !ed->terrain || !fname) return SDL_ENUM_CONTINUE;
    int idx = ed->custom_tex_count;
    size_t slot = ed->terrain->texture_count;
    for (int i = 0; i < ed->custom_tex_count; ++i) {
        if (SDL_strcasecmp(ed->custom_tex[i].label, fname)) continue;
        int existing = find_texture_index(ed->terrain, ed->custom_tex[i].name);
        if (existing >= 0) {
            idx = i;
            slot = (size_t)existing;
            break;
        }
    }
    if (idx >= MAX_CUSTOM_TEX || slot >= TV_MAX_TEXTURES) return SDL_ENUM_CONTINUE;
    snprintf(full, sizeof(full), "%s/%s", dirname, fname);
    if (ends_with_ci_ed(fname, ".png"))
        surf = load_png_file(full);
    else if (ends_with_ci_ed(fname, ".bmp"))
        surf = SDL_LoadBMP(full);
    else
        return SDL_ENUM_CONTINUE;
    if (!surf) return SDL_ENUM_CONTINUE;

    SDL_Surface *scaled = (surf->w == 64 && surf->h == 64 && surf->format == SDL_PIXELFORMAT_RGBA32)
                              ? surf
                              : SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    if (scaled != surf) {
        SDL_Surface *rgba = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(surf);
        if (!rgba || !SDL_BlitSurfaceScaled(rgba, NULL, scaled, NULL, SDL_SCALEMODE_LINEAR)) {
            SDL_DestroySurface(rgba);
            SDL_DestroySurface(scaled);
            return SDL_ENUM_CONTINUE;
        }
        SDL_DestroySurface(rgba);
    }

    CustomTexEntry *ce = &ed->custom_tex[idx];
    if (idx == ed->custom_tex_count) {
        unsigned char *grown = realloc(ed->terrain->textures, (slot + 1) * 4096);
        if (!grown) {
            SDL_DestroySurface(scaled);
            return SDL_ENUM_FAILURE;
        }
        ed->terrain->textures = grown;
        snprintf(ce->name, sizeof ce->name, "CUST%02d.RAW", idx);
        ++ed->custom_tex_count;
        ++ed->terrain->texture_count;
    }
    SDL_strlcpy(ce->label, fname, sizeof(ce->label));
    for (int y = 0; y < 64; ++y) {
        const unsigned char *row = (const unsigned char *)scaled->pixels + (size_t)y * scaled->pitch;
        for (int x = 0; x < 64; ++x) {
            unsigned char idx =
                quantize_rgb(ed->terrain->palette, row[x * 4 + 0], row[x * 4 + 1], row[x * 4 + 2]);
            ce->pixels[y * 64 + x] = idx;
            ed->terrain->textures[slot * 4096 + y * 64 + x] = idx;
        }
    }
    SDL_DestroySurface(scaled);
    snprintf(ed->terrain->texture_names[slot], sizeof(ed->terrain->texture_names[slot]), "ART\\%s", ce->name);
    ed->selected_texture = (int)slot;
    ed->texture_dirty = 1;
    editor_mark_textures_dirty(ed);
    return SDL_ENUM_CONTINUE;
}
