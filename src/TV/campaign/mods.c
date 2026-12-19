#include "mods.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ends_with_ci(const char *str, const char *suffix)
{
    size_t slen = strlen(str), suflen = strlen(suffix);
    return slen >= suflen && SDL_strcasecmp(str + slen - suflen, suffix) == 0;
}

int tv_mods_dir_path(const char *save_dir, char *out, size_t out_size)
{
    size_t len;
    const char *sep;
    if (!save_dir || !save_dir[0] || !out || !out_size) return 0;
    len = strlen(save_dir);
    sep = (save_dir[len - 1] == '/' || save_dir[len - 1] == '\\') ? "" : "/";
    if ((size_t)SDL_snprintf(out, out_size, "%s%smods", save_dir, sep) >= out_size)
        return 0;
    SDL_CreateDirectory(out);
    return 1;
}

static const TvPodEntry *find_vox_entry(const TvPod *pod)
{
    const TvPodEntry *custom = tv_pod_find(pod, "DATA\\CUSTOM.VOX");
    if (custom) return custom;
    for (size_t i = 0; i < pod->entry_count; ++i) {
        const char *name = pod->entries[i].name;
        if (SDL_strncasecmp(name, "DATA\\", 5) == 0 && ends_with_ci(name, ".vox"))
            return &pod->entries[i];
    }
    return NULL;
}

static int try_add_mod(TvModList *list, const char *full_path, const char *filename)
{
    TvPod pod = {0};
    const TvPodEntry *vox_entry;
    unsigned char *buf = NULL;
    TvVox vox = {0};
    TvModEpisode *grown;
    if (!tv_pod_read_raw(full_path, &pod)) return 0;
    vox_entry = find_vox_entry(&pod);
    if (!vox_entry || vox_entry->size == 0 || vox_entry->size > 65536) {
        tv_pod_free(&pod);
        return 0;
    }
    buf = malloc(vox_entry->size);
    if (!buf) {
        tv_pod_free(&pod);
        return 0;
    }
    /* Read directly from `full_path` (source_index == 0 from tv_pod_read_raw). */
    if (!tv_pod_read_entry(full_path, vox_entry, buf, vox_entry->size)
        || !tv_vox_read_buffer((const char *)buf, vox_entry->size, &vox)
        || vox.entry_count == 0) {
        free(buf);
        tv_vox_free(&vox);
        tv_pod_free(&pod);
        return 0;
    }
    free(buf);
    tv_pod_free(&pod);

    grown = realloc(list->items, (list->count + 1) * sizeof(*grown));
    if (!grown) {
        tv_vox_free(&vox);
        return 0;
    }
    list->items = grown;
    TvModEpisode *item = &list->items[list->count++];
    memset(item, 0, sizeof(*item));
    SDL_strlcpy(item->path, full_path, sizeof(item->path));
    SDL_strlcpy(item->filename, filename, sizeof(item->filename));
    SDL_strlcpy(item->title, vox.title[0] ? vox.title : filename, sizeof(item->title));
    item->vox = vox;
    return 1;
}

typedef struct {
    TvModList *list;
    const char *mods_dir;
} ModScanCtx;

static SDL_EnumerationResult SDLCALL scan_mod_cb(void *userdata, const char *dirname,
                                               const char *fname)
{
    ModScanCtx *ctx = (ModScanCtx *)userdata;
    char full_path[512];
    size_t dlen;
    const char *sep;
    (void)dirname;
    if (!fname || !ends_with_ci(fname, ".pod")) return SDL_ENUM_CONTINUE;
    dlen = strlen(ctx->mods_dir);
    sep = (dlen > 0 && (ctx->mods_dir[dlen - 1] == '/' || ctx->mods_dir[dlen - 1] == '\\'))
        ? "" : "/";
    if ((size_t)SDL_snprintf(full_path, sizeof(full_path), "%s%s%s",
                            ctx->mods_dir, sep, fname) < sizeof(full_path)) {
        try_add_mod(ctx->list, full_path, fname);
    }
    return SDL_ENUM_CONTINUE;
}

int tv_mods_scan(const char *mods_dir, TvModList *list)
{
    ModScanCtx ctx;
    if (!list) return 0;
    tv_mods_free(list);
    if (!mods_dir || !mods_dir[0]) return 1;
    ctx.list = list;
    ctx.mods_dir = mods_dir;
    SDL_EnumerateDirectory(mods_dir, scan_mod_cb, &ctx);
    return 1;
}

void tv_mods_free(TvModList *list)
{
    if (!list) return;
    for (size_t i = 0; i < list->count; ++i)
        tv_vox_free(&list->items[i].vox);
    free(list->items);
    memset(list, 0, sizeof(*list));
}
