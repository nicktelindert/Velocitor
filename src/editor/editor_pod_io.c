#include "editor_internal.h"

static void write_u32_le(unsigned char *dst, uint32_t v)
{
    dst[0] = (unsigned char)(v & 0xffu);
    dst[1] = (unsigned char)((v >> 8) & 0xffu);
    dst[2] = (unsigned char)((v >> 16) & 0xffu);
    dst[3] = (unsigned char)((v >> 24) & 0xffu);
}

typedef struct {
    char name[33];
    unsigned char *data;
    size_t size;
} PodWriteEntry;

static int write_archive_data(const char *out_path, const char *title, const PodWriteEntry *entries,
                              size_t count)
{
    if (count > (UINT32_MAX - 84) / 40) return 0;
    FILE *fp = fopen(out_path, "wbx");
    unsigned char header[84];
    uint32_t offset = (uint32_t)(84 + count * 40);
    if (!fp) return 0;
    memset(header, 0, sizeof(header));
    write_u32_le(header, (uint32_t)count);
    SDL_strlcpy((char *)(header + 4), title ? title : "Custom Episode", 64);
    if (fwrite(header, 1, sizeof(header), fp) != sizeof(header)) {
        fclose(fp);
        return 0;
    }
    for (size_t i = 0; i < count; ++i) {
        unsigned char rec[40];
        if (entries[i].size > UINT32_MAX - offset) {
            fclose(fp);
            return 0;
        }
        char pod_name[33];
        if (!editor_vfs_to_pod_path(entries[i].name, pod_name, sizeof(pod_name))) {
            fclose(fp);
            return 0;
        }
        memset(rec, 0, sizeof(rec));
        SDL_strlcpy((char *)rec, pod_name, 32);
        write_u32_le(rec + 32, (uint32_t)entries[i].size);
        write_u32_le(rec + 36, offset);
        if (fwrite(rec, 1, sizeof(rec), fp) != sizeof(rec)) {
            fclose(fp);
            return 0;
        }
        offset += (uint32_t)entries[i].size;
    }
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].size && fwrite(entries[i].data, 1, entries[i].size, fp) != entries[i].size) {
            fclose(fp);
            return 0;
        }
    }
    return fclose(fp) == 0;
}

static int write_pod_archive(const char *path, const char *title, const PodWriteEntry *entries, size_t count)
{
    char temp[1024];
    int n = snprintf(temp, sizeof temp, "%s.%llu.tmp", path, (unsigned long long)SDL_GetTicksNS());
    if (n < 0 || (size_t)n >= sizeof temp) return 0;
    if (write_archive_data(temp, title, entries, count) && SDL_RenamePath(temp, path)) return 1;
    SDL_RemovePath(temp);
    return 0;
}

unsigned char *editor_read_resource(const char *pod_path, const char *res_name, size_t *out_size)
{
    TvPod pod = { 0 };
    const TvPodEntry *entry;
    unsigned char *buf = NULL;
    if (!pod_path || !pod_path[0] || !res_name) return NULL;
    if (!tv_pod_read(pod_path, &pod)) return NULL;
    entry = tv_pod_find(&pod, res_name);
    if (entry && entry->size > 0) {
        buf = malloc(entry->size + 1);
        if (buf && tv_pod_read_entry(pod_path, entry, buf, entry->size)) {
            buf[entry->size] = '\0';
            if (out_size) *out_size = entry->size;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    tv_pod_free(&pod);
    return buf;
}

static size_t split_text_lines(char *buf, char *lines[], size_t max_lines)
{
    size_t count = 0;
    char *p = buf;
    while (p && *p && count < max_lines) {
        lines[count++] = p;
        char *nl = strchr(p, '\n');
        if (!nl) break;
        *nl = '\0';
        size_t len = strlen(p);
        if (len > 0 && p[len - 1] == '\r') p[len - 1] = '\0';
        p = nl + 1;
    }
    return count;
}

static int entry_name_matches(const char *name, const PodWriteEntry *entries, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (SDL_strcasecmp(name, entries[i].name) == 0) return 1;
    }
    return 0;
}

static int build_tunnel_files(const TvEditor *ed, size_t slot, size_t idx, const EdPath *path,
                              PodWriteEntry *files, size_t *file_count, unsigned char **owned_bufs,
                              size_t *owned_count, char out_lvl_short[32])
{
    char tun_tnl_short[32], tun_pup_short[32], tun_def_short[32];
    char base_lvl_res[64], base_def_name[64] = "";
    unsigned char *base_lvl_raw = NULL, *base_def_raw = NULL;
    char *lvl_buf = NULL, *tnl_buf = NULL, *pup_buf = NULL, *def_buf = NULL;
    TvTunnel gen_tun = { 0 };
    size_t tnl_cap, tnl_pos = 0;

    snprintf(out_lvl_short, 32, "L%zuT%zu.LVL", slot, idx + 1);
    snprintf(tun_tnl_short, sizeof(tun_tnl_short), "L%zuT%zu.TNL", slot, idx + 1);
    snprintf(tun_pup_short, sizeof(tun_pup_short), "L%zuT%zu.PUP", slot, idx + 1);
    snprintf(tun_def_short, sizeof(tun_def_short), "L%zuT%zu.DEF", slot, idx + 1);

    snprintf(base_lvl_res, sizeof(base_lvl_res), "LEVELS\\%s",
             path->native ? ed->tunnels.portals[idx].level : path->reference);
    base_lvl_raw = editor_read_resource(ed->pod_path, base_lvl_res, NULL);
    lvl_buf = malloc(2048);
    if (!lvl_buf) {
        free(base_lvl_raw);
        return 0;
    }
    if (base_lvl_raw) {
        char *lines[64];
        size_t nlines = split_text_lines((char *)base_lvl_raw, lines, 64);
        size_t lpos = 0;
        if (nlines <= 12) {
            free(base_lvl_raw);
            free(lvl_buf);
            return 0;
        }
        SDL_strlcpy(base_def_name, lines[12], sizeof(base_def_name));
        if (path->native) {
            /* Older editors didn't store anchors. Keep their geometry,
               obstacles, pickups and defenders intact on a surface edit. */
            const int fields[] = { 2, 7, 12 };
            const char *names[] = { tun_tnl_short, tun_pup_short, tun_def_short };
            for (size_t j = 0; j < SDL_arraysize(fields); ++j) {
                char res[96];
                snprintf(res, sizeof res, "DATA\\%s", lines[fields[j]]);
                PodWriteEntry *file = files + *file_count;
                file->data = editor_read_resource(ed->pod_path, res, &file->size);
                if (!file->data) {
                    free(base_lvl_raw);
                    free(lvl_buf);
                    return 0;
                }
                owned_bufs[(*owned_count)++] = file->data;
                snprintf(file->name, sizeof file->name, "DATA\\%s", names[j]);
                ++*file_count;
            }
        }
        for (size_t i = 0; i < nlines && lpos + 96 < 2048; ++i) {
            const char *val = lines[i];
            if (i == 2)
                val = tun_tnl_short;
            else if (i == 7)
                val = tun_pup_short;
            else if (i == 12)
                val = tun_def_short;
            lpos += (size_t)snprintf(lvl_buf + lpos, 2048 - lpos, "%s\r\n", val);
        }
    } else {
        free(lvl_buf);
        return 0;
    }
    free(base_lvl_raw);
    if (path->native) {
        owned_bufs[(*owned_count)++] = (unsigned char *)lvl_buf;
        PodWriteEntry *file = files + (*file_count)++;
        snprintf(file->name, sizeof file->name, "LEVELS\\%s", out_lvl_short);
        file->data = (unsigned char *)lvl_buf;
        file->size = strlen(lvl_buf);
        return 1;
    }

    if (!tv_editor_build_tunnel(ed, idx, &gen_tun)) {
        free(lvl_buf);
        return 0;
    }

    tnl_cap = 64 + gen_tun.count * 512 + (size_t)path->count * 160 + gen_tun.count * 64 +
              (size_t)path->enemy_count * 128;
    tnl_buf = malloc(tnl_cap);
    pup_buf = malloc(16);
    if (!tnl_buf || !pup_buf) {
        tv_tunnel_free(&gen_tun);
        free(lvl_buf);
        free(tnl_buf);
        free(pup_buf);
        return 0;
    }
    tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos, "%zu\r\n", gen_tun.count);
    for (size_t s = 0; s < gen_tun.count && tnl_pos + 240 < tnl_cap; ++s) {
        const TvTunnelSegment *seg = &gen_tun.segments[s];
        tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos,
                                    "%d,%d,%d,%d,%d\r\n%d,%d,%d\r\n%d,%d\r\n%d,%d\r\n%d,%d\r\n"
                                    "%d\r\n%d\r\n%d\r\n%d\r\n%d\r\n",
                                    seg->x0, seg->y0, seg->x1, seg->y1, seg->face_count, seg->start_angle,
                                    seg->end_angle, seg->rotation, seg->start_rx, seg->start_ry,
                                    seg->exit_start_angle, seg->exit_end_angle, seg->end_rx, seg->end_ry,
                                    seg->health, seg->light_face, seg->missing, seg->obstacle,
                                    seg->obstacle_texture);
        for (int f = 0; f < seg->face_count; ++f) {
            tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos, "%d\r\n", seg->faces[f]);
        }
        tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos, "%d\r\n%d\r\n%d\r\n",
                                    seg->light_mode, seg->light_intensity, seg->ambient);
    }
    /* The native loader stops after the segment count. Preserve pins, texture
       groups, obstacles, and free enemies there for lossless round-trips. */
    tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos, ";EDPATH %d %u %u\r\n", path->count,
                                path->underlay[0], path->underlay[1]);
    int entities = path->enemy_count;
    for (int i = 0; i < path->count; ++i) {
        const EdAnchor *a = path->pins + i;
        tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos,
                                    ";PIN %.17g %.17g %.17g %d %d %d %d %d\r\n", a->x, a->y, a->z, a->cave,
                                    a->walls_closed, a->wall_group, a->floor_group, a->entity);
        if (a->cave && a->entity >= 0) ++entities;
    }
    for (size_t s = 0; s < gen_tun.count && s < EDITOR_SEGMENTS && tnl_pos + 48 < tnl_cap; ++s) {
        if (path->seg_group[s] > 0)
            tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos, ";SEGGRP %zu %u\r\n", s,
                                        (unsigned)path->seg_group[s]);
        if (path->obs_type[s] > 0)
            tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos, ";OBS %zu %d %d\r\n", s,
                                        (int)path->obs_type[s], (int)path->obs_tex[s]);
    }
    for (int i = 0; i < path->enemy_count && tnl_pos + 112 < tnl_cap; ++i) {
        const EdTunnelEnemy *e = &path->enemies[i];
        tnl_pos += (size_t)snprintf(tnl_buf + tnl_pos, tnl_cap - tnl_pos,
                                    ";ENM %.17g %.17g %.17g %d %d %.17g %.17g\r\n", e->x, e->y, e->z,
                                    e->def_index, e->seg_index, e->lateral, e->depth_t);
    }
    snprintf(pup_buf, 16, "0\r\n");
    char def_res[80];
    size_t def_sz = 0;
    snprintf(def_res, sizeof def_res, "DATA\\%s", base_def_name);
    base_def_raw = editor_read_resource(ed->pod_path, def_res, &def_sz);
    size_t header = base_def_raw ? tv_objects_definition_bytes(base_def_raw, def_sz) : 0;
    size_t cap = header + 32 + (size_t)entities * 100;
    if (header) def_buf = malloc(cap);
    if (!def_buf) {
        free(base_def_raw);
        free(lvl_buf);
        free(tnl_buf);
        free(pup_buf);
        tv_tunnel_free(&gen_tun);
        return 0;
    }
    memcpy(def_buf, base_def_raw, header);
    free(base_def_raw);
    size_t pos = header + (size_t)snprintf(def_buf + header, cap - header, "%d\r\n", entities);
    int z = 0;
    for (int i = 1; i < path->count; ++i) {
        const EdAnchor *a = path->pins + i;
        z += editor_steps(a - 1, a);
        if (!a->cave || a->entity < 0) continue;
        double x, y;
        tv_tunnel_center_at(&gen_tun, z, &x, &y, NULL, NULL);
        pos += (size_t)snprintf(def_buf + pos, cap - pos, "%d,100,%d,%d,%d,0,0,32768\r\n", a->entity,
                                (int)(x * 1048576), (int)(y * 1048576), z * 1048576);
    }
    for (int i = 0; i < path->enemy_count; ++i) {
        const EdTunnelEnemy *e = &path->enemies[i];
        double seg_z = SDL_clamp((double)e->seg_index + e->depth_t, 0.05, (double)gen_tun.count - 0.05);
        double cx = 0.0, cy = 0.0;
        tv_tunnel_center_at(&gen_tun, seg_z, &cx, &cy, NULL, NULL);
        double ex = cx + e->lateral * 0.5;
        double ey = cy;
        pos += (size_t)snprintf(def_buf + pos, cap - pos, "%d,100,%d,%d,%d,0,0,32768\r\n", e->def_index,
                                (int)(ex * 1048576), (int)(ey * 1048576), (int)(seg_z * 1048576));
    }
    tv_tunnel_free(&gen_tun);

    owned_bufs[(*owned_count)++] = (unsigned char *)lvl_buf;
    snprintf(files[*file_count].name, sizeof(files[*file_count].name), "LEVELS\\%s", out_lvl_short);
    files[*file_count].data = (unsigned char *)lvl_buf;
    files[(*file_count)++].size = strlen(lvl_buf);

    owned_bufs[(*owned_count)++] = (unsigned char *)tnl_buf;
    snprintf(files[*file_count].name, sizeof(files[*file_count].name), "DATA\\%s", tun_tnl_short);
    files[*file_count].data = (unsigned char *)tnl_buf;
    files[(*file_count)++].size = tnl_pos;

    owned_bufs[(*owned_count)++] = (unsigned char *)pup_buf;
    snprintf(files[*file_count].name, sizeof(files[*file_count].name), "DATA\\%s", tun_pup_short);
    files[*file_count].data = (unsigned char *)pup_buf;
    files[(*file_count)++].size = strlen(pup_buf);

    if (def_buf) {
        owned_bufs[(*owned_count)++] = (unsigned char *)def_buf;
        snprintf(files[*file_count].name, sizeof(files[*file_count].name), "DATA\\%s", tun_def_short);
        files[*file_count].data = (unsigned char *)def_buf;
        files[(*file_count)++].size = strlen(def_buf);
    }
    return 1;
}

int write_episode_pod(const TvEditor *ed, const char *out_path, const TvModEpisode *append_mod,
                      size_t overwrite_slot)
{
    size_t slot = 1;
    const char *ep_title;
    char lvl_buf[8192], tex_buf[9216], brief_buf[768];
    char *vox_buf = NULL, *def_buf = NULL, *nav_buf = NULL, *tdf_buf = NULL;
    unsigned char *base_lvl_raw = NULL, *base_def_raw = NULL, *base_brief_raw = NULL;
    size_t vox_pos = 0, vox_cap = 0, tex_pos = 0, def_total = 0, nav_pos = 0, nav_cap = 0, tdf_pos = 0,
           tdf_cap = 0;
    char theme_lvl_res[48], theme_def_name[64] = "", theme_brief_name[64] = "";
    char brief_hdr1[64] = "globe.bin", brief_hdr2[64] = "mark32.raw";
    char brief_short[32], raw_short[32], clr_short[32], tex_short[32], tdf_short[32], def_short[32],
        nav_short[32], lvl_short[32];
    char res_brief[40], res_lvl[40], res_raw[40], res_clr[40], res_tex[40], res_tdf[40], res_nav[40],
        res_def[40];
    char custom_names[MAX_CUSTOM_TEX][33];
    PodWriteEntry *files = NULL;
    unsigned char **owned_bufs = NULL;
    size_t file_count = 0, owned_count = 0, new_count = 0;
    TvPod orig_pod = { 0 };
    int have_orig = 0, ok = 0;
    if (!ed || !ed->terrain || !out_path || !out_path[0] || !editor_tunnels_valid(ed)) return 0;
    char pup_short[32], original_pup[64] = "";
    char intro[520], ending[520];
    snprintf(intro, sizeof intro, "%s\r\n", ed->transmission);
    snprintf(ending, sizeof ending, "%s\r\n", ed->briefing_text);

    if (ed->tunnels.count > 4096) return 0;
    if (ed->objects && ed->mission && !tv_objects_validate_targets(ed->objects, ed->mission)) return 0;
    if (append_mod && append_mod->vox.entry_count > 0) {
        slot = overwrite_slot > 0 ? overwrite_slot : (append_mod->vox.entry_count + 1);
        ep_title = append_mod->title[0] ? append_mod->title : append_mod->vox.title;
        if (overwrite_slot > append_mod->vox.entry_count) return 0;
        have_orig = tv_pod_read_raw(append_mod->path, &orig_pod);
        if (!have_orig) return 0;
        if (slot > 65535) goto cleanup;
    } else {
        ep_title = ed->episode_title[0] ? ed->episode_title : "Custom Episode";
    }

    snprintf(pup_short, sizeof pup_short, "LEVEL1-%zu.PUP", slot);
    snprintf(lvl_short, sizeof(lvl_short), "LEVEL1-%zu.LVL", slot);
    if (overwrite_slot && append_mod) {
        const char *original = append_mod->vox.entries[overwrite_slot - 1].level_name;
        if (strlen(original) > 24) goto cleanup;
        SDL_strlcpy(lvl_short, original, sizeof lvl_short);
    }
    snprintf(brief_short, sizeof(brief_short), "BRIEF1-%zu.TXT", slot);
    snprintf(raw_short, sizeof(raw_short), "LEVEL1-%zu.RAW", slot);
    snprintf(clr_short, sizeof(clr_short), "LEVEL1-%zu.CLR", slot);
    snprintf(tex_short, sizeof(tex_short), "LEVEL1-%zu.TEX", slot);
    snprintf(tdf_short, sizeof(tdf_short), "LEVEL1-%zu.TDF", slot);
    snprintf(def_short, sizeof(def_short), "LEVEL1-%zu.DEF", slot);
    snprintf(nav_short, sizeof(nav_short), "LEVEL1-%zu.NAV", slot);

    snprintf(res_brief, sizeof(res_brief), "DATA\\%s", brief_short);
    snprintf(res_lvl, sizeof(res_lvl), "LEVELS\\%s", lvl_short);
    snprintf(res_raw, sizeof(res_raw), "DATA\\%s", raw_short);
    snprintf(res_clr, sizeof(res_clr), "DATA\\%s", clr_short);
    snprintf(res_tex, sizeof(res_tex), "DATA\\%s", tex_short);
    snprintf(res_tdf, sizeof(res_tdf), "DATA\\%s", tdf_short);
    snprintf(res_nav, sizeof(res_nav), "DATA\\%s", nav_short);
    snprintf(res_def, sizeof(res_def), "DATA\\%s", def_short);

    snprintf(theme_lvl_res, sizeof(theme_lvl_res), "LEVELS\\%s",
             ed->active_level[0] ? ed->active_level : "ARTIC.LVL");
    base_lvl_raw = editor_read_resource(ed->pod_path, theme_lvl_res, NULL);
    if (!base_lvl_raw && append_mod)
        base_lvl_raw = editor_read_resource(append_mod->path, theme_lvl_res, NULL);
    if (!base_lvl_raw) {
        snprintf(theme_lvl_res, sizeof(theme_lvl_res), "LEVELS\\%s", tv_editor_requested_theme_level(ed));
        base_lvl_raw = editor_read_resource(ed->pod_path, theme_lvl_res, NULL);
    }
    if (base_lvl_raw) {
        char *lines[64];
        size_t nlines = split_text_lines((char *)base_lvl_raw, lines, 64);
        size_t lpos = 0;
        if (nlines > 1) SDL_strlcpy(theme_brief_name, lines[1], sizeof(theme_brief_name));
        if (nlines > 12) SDL_strlcpy(theme_def_name, lines[12], sizeof(theme_def_name));
        for (size_t i = 0; i < nlines && lpos + 96 < sizeof(lvl_buf); ++i) {
            const char *val = lines[i];
            if (i == 1)
                val = brief_short;
            else if (i == 2)
                val = raw_short;
            else if (i == 3)
                val = clr_short;
            else if (i == 5)
                val = tex_short;
            else if (i == 7) {
                if (ed->custom_mod_loaded) snprintf(original_pup, sizeof original_pup, "DATA\\%s", val);
                val = pup_short;
            } else if (i == 9)
                val = tdf_short;
            else if (i == 12)
                val = def_short;
            else if (i == 13)
                val = nav_short;
            else if (i == 26)
                val = slot == 1 && (!have_orig || tv_pod_find(&orig_pod, "DATA\\EP1INTRO.TXT"))
                          ? "EP1INTRO.TXT"
                          : "null";
            else if (i == 27)
                val = !have_orig || tv_pod_find(&orig_pod, "DATA\\EP1END.TXT") ? "EP1END.TXT" : "null";
            if (val[0] == 26 || !strncmp(val, ";EDTHEME", 8)) break;
            lpos += (size_t)snprintf(lvl_buf + lpos, sizeof(lvl_buf) - lpos, "%s\r\n", val);
        }
        if (lpos >= sizeof lvl_buf - 32) goto cleanup;
        lpos += snprintf(lvl_buf + lpos, sizeof lvl_buf - lpos, ";EDTHEME %d\r\n", ed->theme_index);
        for (int c = 0; c < ed->custom_tex_count; ++c) {
            const CustomTexEntry *tex = &ed->custom_tex[c];
            int idx = find_texture_index(ed->terrain, tex->name);
            if (idx < 0 || lpos + 96 >= sizeof lvl_buf) goto cleanup;
            lpos += snprintf(lvl_buf + lpos, sizeof lvl_buf - lpos, ";EDTEX %d %.*s\r\n", idx,
                             (int)strcspn(tex->label, "\r\n"), tex->label);
        }
    } else
        goto cleanup;

    if (theme_brief_name[0]) {
        char brief_res[80];
        snprintf(brief_res, sizeof(brief_res), "DATA\\%s", theme_brief_name);
        base_brief_raw = editor_read_resource(ed->pod_path, brief_res, NULL);
        if (!base_brief_raw && append_mod)
            base_brief_raw = editor_read_resource(append_mod->path, brief_res, NULL);
        if (base_brief_raw) {
            char *blines[8];
            size_t nb = split_text_lines((char *)base_brief_raw, blines, 8);
            if (nb >= 1 && blines[0][0]) SDL_strlcpy(brief_hdr1, blines[0], sizeof(brief_hdr1));
            if (nb >= 2 && blines[1][0]) SDL_strlcpy(brief_hdr2, blines[1], sizeof(brief_hdr2));
        }
    }
    size_t targets = 0, enemies = 0, bosses = 0;
    if (ed->objects)
        for (size_t i = 0; i < ed->objects->object_count; ++i) {
            const TvObject *obj = ed->objects->objects + i;
            if (obj->definition >= ed->objects->definition_count) goto cleanup;
            const TvObjectDefinition *def = ed->objects->definitions + obj->definition;
            targets += object_is_target(ed->mission, (int)i);
            bosses += !!is_boss_definition(def);
            enemies += classify_definition(def) == ENT_CAT_ENEMIES;
        }
    snprintf(brief_buf, sizeof brief_buf,
             "%s\r\n%s\r\nSECTOR 1-%zu\r\n"
             "DESTROY %zu TARGETS. EXPECT %zu ENEMIES AND %zu BOSSES.\r\n",
             brief_hdr1, brief_hdr2, slot, targets, enemies, bosses);

    size_t existing_vox_count = append_mod ? append_mod->vox.entry_count : 0;
    size_t total_vox = (append_mod && overwrite_slot > 0) ? existing_vox_count : (existing_vox_count + 1);
    vox_cap = 256 + total_vox * 96;
    if (strpbrk(ep_title, "\r\n")) goto cleanup;
    vox_buf = malloc(vox_cap);
    if (!vox_buf) goto cleanup;
    vox_pos += (size_t)snprintf(vox_buf + vox_pos, vox_cap - vox_pos, "%zu\r\n%s\r\n", total_vox, ep_title);
    for (size_t i = 0; i < existing_vox_count && vox_pos + 96 < vox_cap; ++i) {
        const TvVoxEntry *ve = &append_mod->vox.entries[i];
        vox_pos += (size_t)snprintf(vox_buf + vox_pos, vox_cap - vox_pos, "%u,%u,%s\r\n", ve->episode,
                                    ve->sector, ve->level_name);
    }
    if (!(append_mod && overwrite_slot > 0))
        snprintf(vox_buf + vox_pos, vox_cap - vox_pos, "1,%zu,%s\r\n", slot, lvl_short);

    if (strlen(vox_buf) > 65536) goto cleanup;
    for (int c = 0; c < ed->custom_tex_count; ++c) {
        if (!editor_map_custom_tex_name(slot, c, ed->custom_tex[c].name, custom_names[c])) goto cleanup;
        if (have_orig && overwrite_slot == 0 && editor_pod_has_collision(&orig_pod, custom_names[c]))
            goto cleanup;
    }
    tex_pos += (size_t)snprintf(tex_buf + tex_pos, sizeof(tex_buf) - tex_pos, "%u\r\n",
                                (unsigned)ed->terrain->texture_count);
    for (size_t i = 0; i < ed->terrain->texture_count && tex_pos + 64 < sizeof(tex_buf); ++i) {
        const char *tname = ed->terrain->texture_names[i];
        char mapped[33];
        if (SDL_strncasecmp(tname, "ART\\", 4) == 0) tname += 4;
        SDL_strlcpy(mapped, tname, sizeof(mapped));
        for (int c = 0; c < ed->custom_tex_count; ++c) {
            if (!SDL_strcasecmp(tname, ed->custom_tex[c].name)) {
                SDL_strlcpy(mapped, custom_names[c] + 4, sizeof mapped);
                break;
            }
        }
        tex_pos += (size_t)snprintf(tex_buf + tex_pos, sizeof(tex_buf) - tex_pos, "%s\r\n", mapped);
    }

    if (ed->mission && ed->mission->waypoint_count > 0) {
        nav_cap = 128 + ed->mission->waypoint_count * 512;
        for (size_t i = 0; i < ed->mission->waypoint_count; ++i)
            nav_cap += ed->mission->waypoints[i].target_count * 16;
        nav_buf = malloc(nav_cap);
        if (nav_buf) {
            nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos, "%zu\r\n",
                                        ed->mission->waypoint_count);
            size_t nav_tun_idx = 0;
            for (size_t i = 0; i < ed->mission->waypoint_count && nav_pos + 160 < nav_cap; ++i) {
                const TvWaypoint *w = &ed->mission->waypoints[i];
                nav_pos +=
                    (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos, "%d\r\n%d,%d,%d\r\n%s\r\n",
                                     w->type, w->x, w->y, w->z, w->description[0] ? w->description : "POINT");
                if (w->type == 6) {
                    nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos, "%d,%d,%d\r\n",
                                                w->pitch, w->roll, w->yaw);
                } else if (w->type == 1) {
                    char dest[32];
                    if (nav_tun_idx < ed->tunnels.count)
                        snprintf(dest, sizeof(dest), "L%zuT%zu.LVL", slot, nav_tun_idx + 1);
                    else
                        SDL_strlcpy(dest, w->destination[0] ? w->destination : "ARTIC-T1.LVL", sizeof(dest));
                    ++nav_tun_idx;
                    nav_pos +=
                        (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos, "%s\r\n0,0,0\r\n", dest);
                } else if (w->type == 4) {
                    nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos, "0\r\n0,0,0\r\n");
                } else if (w->type == 0 || w->type == 5) {
                    if (w->type == 5)
                        nav_pos += snprintf(nav_buf + nav_pos, nav_cap - nav_pos,
                                            "%d\r\n%s\r\n0,0,0\r\n!NewH\r\n", w->boss_id, w->boss_music);
                    nav_pos +=
                        (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos, "%zu\r\n", w->target_count);
                    for (size_t j = 0; j < w->target_count && nav_pos + 32 < nav_cap; ++j) {
                        nav_pos += (size_t)snprintf(nav_buf + nav_pos, nav_cap - nav_pos, "%d\r\n",
                                                    w->target_ids[j]);
                    }
                }
            }
        }
    } else {
        nav_cap = 128;
        nav_buf = malloc(nav_cap);
        if (nav_buf) {
            nav_pos = (size_t)snprintf(nav_buf, nav_cap, "1\r\n6\r\n%d,%d,%d\r\nSTART\r\n0,0,0\r\n",
                                       (int)(ed->camera.x * 1048576.0), (int)(ed->camera.y * 1048576.0),
                                       (int)(ed->camera.z * 1048576.0));
        }
    }

    if (theme_def_name[0] && ed->objects) {
        char def_res[80];
        size_t def_size = 0;
        snprintf(def_res, sizeof(def_res), "DATA\\%s", theme_def_name);
        base_def_raw = editor_read_resource(ed->pod_path, def_res, &def_size);
        if (!base_def_raw && append_mod)
            base_def_raw = editor_read_resource(append_mod->path, def_res, &def_size);
        if (base_def_raw && def_size > 0) {
            size_t hdr_len = tv_objects_definition_bytes(base_def_raw, def_size);
            if (!hdr_len) goto cleanup;
            size_t obj_cap = 64 + ed->objects->object_count * 96;
            def_buf = malloc(hdr_len + obj_cap);
            if (def_buf) {
                memcpy(def_buf, base_def_raw, hdr_len);
                def_total = hdr_len;
                def_total +=
                    (size_t)snprintf(def_buf + def_total, obj_cap, "%zu\r\n", ed->objects->object_count);
                for (size_t i = 0; i < ed->objects->object_count; ++i) {
                    const TvObject *o = &ed->objects->objects[i];
                    def_total += (size_t)snprintf(def_buf + def_total, hdr_len + obj_cap - def_total,
                                                  "%u,%d,%d,%d,%d,%d,%d,%d\r\n", o->definition, o->strength,
                                                  o->x, o->y, o->z, o->pitch, o->roll, o->yaw);
                }
            }
        }
    }

    if (!nav_buf || !def_buf) goto cleanup;
    size_t owned_cap = 1 + ed->tunnels.count * 4 + (have_orig ? orig_pod.entry_count : 0);
    size_t max_entries = 16 + MAX_CUSTOM_TEX + ed->tunnels.count * 4 + (have_orig ? orig_pod.entry_count : 0);
    files = calloc(max_entries, sizeof(*files));
    if (owned_cap > 0) owned_bufs = calloc(owned_cap, sizeof(*owned_bufs));
    if (!files || (owned_cap > 0 && !owned_bufs)) goto cleanup;

    {
        tdf_cap = 64 + ed->tunnels.count * 256;
        tdf_buf = malloc(tdf_cap);
        if (tdf_buf) {
            tdf_pos += (size_t)snprintf(tdf_buf + tdf_pos, tdf_cap - tdf_pos, "%zu\r\n", ed->tunnels.count);
            for (size_t i = 0; i < ed->tunnels.count && tdf_pos + 220 < tdf_cap; ++i) {
                const TvTunnelPortal *p = &ed->tunnels.portals[i];
                char gen_lvl[32];
                if (!build_tunnel_files(ed, slot, i, &ed->paths[i], files, &file_count, owned_bufs,
                                        &owned_count, gen_lvl))
                    goto cleanup;
                tdf_pos += (size_t)snprintf(tdf_buf + tdf_pos, tdf_cap - tdf_pos,
                                            "%s\r\n%d,%d,%d\r\n%d,%d,%d\r\n"
                                            "%d\r\n%s\r\n%s\r\n%d\r\n%s\r\n%s\r\n%d\r\n",
                                            gen_lvl, p->entrance[0], p->entrance[1], p->entrance[2],
                                            p->exit[0], p->exit[1], p->exit[2], p->entrance_mode,
                                            p->entrance_texture, p->entrance_mouth, p->exit_mode,
                                            p->exit_texture, p->exit_mouth, p->cave_flag);
            }
        }
    }

    if (!tdf_buf) goto cleanup;
    snprintf(files[file_count].name, 33, "DATA\\%s", pup_short);
    if (original_pup[0]) {
        PodWriteEntry *pup = files + file_count++;
        pup->data = editor_read_resource(ed->pod_path, original_pup, &pup->size);
        if (!pup->data) goto cleanup;
        owned_bufs[owned_count++] = pup->data;
    } else {
        files[file_count].data = (unsigned char *)"0\r\n";
        files[file_count++].size = 3;
    }
    if (!append_mod) {
        files[file_count++] = (PodWriteEntry){ "DATA\\EP1INTRO.TXT", (unsigned char *)intro, strlen(intro) };
        files[file_count++] = (PodWriteEntry){ "DATA\\EP1END.TXT", (unsigned char *)ending, strlen(ending) };
    }
    SDL_strlcpy(files[file_count].name, "DATA\\CUSTOM.VOX", sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)vox_buf;
    files[file_count++].size = strlen(vox_buf);

    SDL_strlcpy(files[file_count].name, res_brief, sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)brief_buf;
    files[file_count++].size = strlen(brief_buf);

    SDL_strlcpy(files[file_count].name, res_lvl, sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)lvl_buf;
    files[file_count++].size = strlen(lvl_buf);

    SDL_strlcpy(files[file_count].name, res_raw, sizeof(files[file_count].name));
    files[file_count].data = ed->terrain->heights;
    files[file_count++].size = TV_TERRAIN_SIZE * TV_TERRAIN_SIZE;

    SDL_strlcpy(files[file_count].name, res_clr, sizeof(files[file_count].name));
    files[file_count].data = ed->terrain->tiles;
    files[file_count++].size = TV_TERRAIN_SIZE * TV_TERRAIN_SIZE;

    SDL_strlcpy(files[file_count].name, res_tex, sizeof(files[file_count].name));
    files[file_count].data = (unsigned char *)tex_buf;
    files[file_count++].size = tex_pos;

    if (nav_buf && nav_pos > 0) {
        SDL_strlcpy(files[file_count].name, res_nav, sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)nav_buf;
        files[file_count++].size = nav_pos;
    }
    if (def_buf && def_total > 0) {
        SDL_strlcpy(files[file_count].name, res_def, sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)def_buf;
        files[file_count++].size = def_total;
    }
    if (tdf_buf && tdf_pos > 0) {
        SDL_strlcpy(files[file_count].name, res_tdf, sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)tdf_buf;
        files[file_count++].size = tdf_pos;
    }

    /* Pack only user-supplied custom 64x64 textures (never original game assets). */
    for (int i = 0; i < ed->custom_tex_count && i < MAX_CUSTOM_TEX; ++i) {
        SDL_strlcpy(files[file_count].name, custom_names[i], sizeof(files[file_count].name));
        files[file_count].data = (unsigned char *)ed->custom_tex[i].pixels;
        files[file_count++].size = 4096;
    }

    new_count = file_count;
    if (have_orig) {
        for (size_t i = 0; i < orig_pod.entry_count; ++i) {
            const TvPodEntry *oe = &orig_pod.entries[i];
            if (entry_name_matches(oe->name, files, new_count)) continue;
            unsigned char *buf = oe->size > 0 ? malloc(oe->size) : NULL;
            if (oe->size > 0 && (!buf || !tv_pod_read_entry(append_mod->path, oe, buf, oe->size))) {
                free(buf);
                goto cleanup;
            }
            if (buf) owned_bufs[owned_count++] = buf;
            SDL_strlcpy(files[file_count].name, oe->name, sizeof(files[file_count].name));
            files[file_count].data = buf;
            files[file_count++].size = oe->size;
        }
        tv_pod_free(&orig_pod);
        have_orig = 0;
    }

    ok = write_pod_archive(out_path, ep_title, files, file_count);

cleanup:
    if (have_orig) tv_pod_free(&orig_pod);
    for (size_t i = 0; i < owned_count; ++i) free(owned_bufs[i]);
    free(owned_bufs);
    free(files);
    free(vox_buf);
    free(tdf_buf);
    free(nav_buf);
    free(def_buf);
    free(base_def_raw);
    free(base_lvl_raw);
    free(base_brief_raw);
    return ok;
}

int tv_editor_write_pod(const TvEditor *ed, const char *out_path)
{
    return write_episode_pod(ed, out_path, NULL, 0);
}
