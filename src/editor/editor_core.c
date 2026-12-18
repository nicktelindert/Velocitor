#include "editor_internal.h"

void set_status(TvEditor *ed, const char *msg)
{
    SDL_strlcpy(ed->status_msg, msg, sizeof(ed->status_msg));
    ed->status_timer = 4.0;
}

static void discard_snapshot(EditorSnapshot *snap)
{
    if (!snap) return;
    free(snap->objects.objects);
    clear_mission_waypoints(&snap->mission);
    tv_tunnel_portals_free(&snap->tunnels);
    free(snap->paths);
    free(snap);
}

static void *copy_array(const void *src, size_t count, size_t size)
{
    if (!count || !src || count > SIZE_MAX / size) return NULL;
    void *copy = malloc(count * size);
    if (copy) memcpy(copy, src, count * size);
    return copy;
}

/* Model definitions, palettes and texture resources belong to the level.
   Only clone mutable placements, route references and geometry. */
static EditorSnapshot *snapshot(const TvObjects *objects, const TvMission *mission,
                                const TvTunnelPortals *tunnels, const EdPath *paths)
{
    EditorSnapshot *snap = calloc(1, sizeof(*snap));
    if (!snap) return NULL;
    if (objects && objects->object_count) {
        snap->objects.object_count = objects->object_count;
        snap->objects.objects = copy_array(objects->objects, objects->object_count, sizeof(TvObject));
        if (!snap->objects.objects) goto fail;
    }
    if (mission && mission->waypoint_count) {
        snap->mission.waypoints = calloc(mission->waypoint_count, sizeof(TvWaypoint));
        if (!snap->mission.waypoints) goto fail;
        for (size_t i = 0; i < mission->waypoint_count; ++i) {
            TvWaypoint *w = &snap->mission.waypoints[i];
            *w = mission->waypoints[i];
            w->target_ids = copy_array(w->target_ids, w->target_count, sizeof(int32_t));
            if (w->target_count && !w->target_ids) goto fail;
            ++snap->mission.waypoint_count;
        }
    }
    if (tunnels->count) {
        snap->tunnels.count = tunnels->count;
        snap->tunnels.portals = copy_array(tunnels->portals, tunnels->count, sizeof(TvTunnelPortal));
        snap->paths = copy_array(paths, tunnels->count, sizeof(EdPath));
        if (!snap->paths || !snap->tunnels.portals) goto fail;
    }
    return snap;
fail:
    discard_snapshot(snap);
    return NULL;
}

void push_undo(TvEditor *ed)
{
    if (!ed || !ed->terrain) return;
    EditorSnapshot *snap = snapshot(ed->objects, ed->mission, &ed->tunnels, ed->paths);
    if (!snap) {
        set_status(ed, "Cannot allocate history");
        return;
    }
    while (ed->undo_count > ed->undo_pos) discard_snapshot(ed->undo_stack[--ed->undo_count]);
    if (ed->undo_count == EDITOR_UNDO_MAX) {
        discard_snapshot(ed->undo_stack[0]);
        --ed->undo_count;
        memmove(ed->undo_stack, ed->undo_stack + 1, ed->undo_count * sizeof(*ed->undo_stack));
    }
    memcpy(snap->heights, ed->terrain->heights, sizeof(snap->heights));
    memcpy(snap->tiles, ed->terrain->tiles, sizeof(snap->tiles));
    ed->undo_stack[ed->undo_count++] = snap;
    ed->undo_pos = ed->undo_count;
}

void editor_restore_snapshot(TvEditor *ed)
{
    if (!ed->undo_pos) return;
    EditorSnapshot *src = ed->undo_stack[ed->undo_pos - 1];
    EditorSnapshot *copy = snapshot(&src->objects, &src->mission, &src->tunnels, src->paths);
    if (!copy) {
        set_status(ed, "Cannot restore history");
        return;
    }
    memcpy(ed->terrain->heights, src->heights, sizeof(src->heights));
    memcpy(ed->terrain->tiles, src->tiles, sizeof(src->tiles));
    if (ed->objects) {
        free(ed->objects->objects);
        ed->objects->objects = copy->objects.objects;
        ed->objects->object_count = copy->objects.object_count;
    }
    if (ed->mission) {
        clear_mission_waypoints(ed->mission);
        ed->mission->waypoints = copy->mission.waypoints;
        ed->mission->waypoint_count = copy->mission.waypoint_count;
    }
    int selected = ed->path_index;
    editor_tunnels_clear(ed);
    ed->paths = copy->paths;
    ed->tunnels = copy->tunnels;
    if ((size_t)selected < ed->tunnels.count) ed->path_index = selected;
    if (!ed->tunnels.count && ed->mode == TV_EDITOR_MODE_TUNNEL) ed->mode = TV_EDITOR_MODE_TARGETS;
    free(copy);
    if (!editor_tunnels_valid(ed) && ed->mode != TV_EDITOR_MODE_TUNNEL)
        editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL);
    sync_terrain_gpu(ed);
}

void sync_terrain_gpu(TvEditor *ed)
{
    if (!ed || !ed->terrain) return;
    int smooth = ed->terrain->smooth_enabled;
    free(ed->terrain->smooth_heights);
    ed->terrain->smooth_heights = NULL;
    ed->terrain->smooth_enabled = tv_terrain_smooth(ed->terrain) && smooth;
    if (ed->gpu_scene && ed->atlas) tv_upload_gpu_terrain(ed->gpu_scene, ed->terrain, ed->atlas);
}

void apply_undo(TvEditor *ed)
{
    if (!ed || !ed->terrain || ed->undo_pos <= 1) return;
    --ed->undo_pos;
    editor_restore_snapshot(ed);
    set_status(ed, "Undo");
}

void apply_redo(TvEditor *ed)
{
    if (!ed || !ed->terrain || ed->undo_pos >= ed->undo_count) return;
    ++ed->undo_pos;
    editor_restore_snapshot(ed);
    set_status(ed, "Redo");
}

void clear_undo(TvEditor *ed)
{
    for (int i = 0; i < ed->undo_count; ++i) {
        discard_snapshot(ed->undo_stack[i]);
        ed->undo_stack[i] = NULL;
    }
    ed->undo_count = ed->undo_pos = 0;
}

void refresh_existing_mods(TvEditor *ed)
{
    if (!ed) return;
    tv_mods_free(&ed->existing_mods);
    if (ed->mods_dir[0]) tv_mods_scan(ed->mods_dir, &ed->existing_mods);
    if (ed->custom_mod_loaded) {
        ed->loaded_mod_index = -1;
        for (size_t i = 0; i < ed->existing_mods.count; ++i)
            if (!strcmp(ed->existing_mods.items[i].path, ed->requested_mod_path))
                ed->loaded_mod_index = (int)i;
    }
    if (ed->selected_mod < 0) ed->selected_mod = 0;
    if (ed->selected_mod >= (int)ed->existing_mods.count)
        ed->selected_mod = ed->existing_mods.count > 0 ? (int)ed->existing_mods.count - 1 : 0;
}

TvEditor *tv_editor_create(SDL_Window *window, SDL_Renderer *renderer, const char *pod_path,
                           const char *mods_dir)
{
    TvEditor *ed = calloc(1, sizeof(*ed));
    if (!ed) return NULL;
    ed->window = window;
    ed->renderer = renderer;
    ed->nk = tv_nk_sdl3_init(window, renderer);
    if (!ed->nk) {
        free(ed);
        return NULL;
    }
    if (pod_path) SDL_strlcpy(ed->pod_path, pod_path, sizeof(ed->pod_path));
    if (mods_dir) SDL_strlcpy(ed->mods_dir, mods_dir, sizeof(ed->mods_dir));
    refresh_existing_mods(ed);
    ed->brush_radius = ed->texture_radius = 1;
    ed->brush_strength = 1;
    ed->zoom = 8;
    SDL_strlcpy(ed->transmission, "PILOT, YOUR ORDERS ARE READY.", sizeof(ed->transmission));
    ed->flatten_target = 64;
    ed->entity_cat = ENT_CAT_TARGETS;
    ed->auto_target = 1;
    ed->confirm_theme_index = -1;
    SDL_strlcpy(ed->episode_title, "My Custom Episode", sizeof(ed->episode_title));
    SDL_strlcpy(ed->mod_filename, "custom", sizeof(ed->mod_filename));
    SDL_strlcpy(ed->briefing_text, "DESTROY ALL TARGETS AND SECURE THE SECTOR.", sizeof(ed->briefing_text));
    ed->camera = (TvFlightCamera){ .x = 128.0, .y = 18.0, .z = 128.0, .pitch = -0.45 };
    return ed;
}

void tv_editor_destroy(TvEditor *ed)
{
    if (!ed) return;
    editor_finish_dialog(ed, 1);
    editor_tunnels_clear(ed);
    editor_free_entities(ed);
    tv_mods_free(&ed->existing_mods);
    destroy_tex_previews(ed);
    clear_undo(ed);
    tv_nk_sdl3_shutdown(ed->nk);
    free(ed);
}

void tv_editor_bind_level(TvEditor *ed, TvTerrain *terrain, const TvTerrainAtlas *atlas,
                          TvGpuScene *gpu_scene, TvObjects *objects, TvMission *mission,
                          const char *level_name, int reset_camera)
{
    if (!ed) return;
    ed->terrain = terrain;
    if (terrain) terrain->bounded = 1;
    if (reset_camera && terrain) {
        editor_tunnels_clear(ed);
        editor_finish_dialog(ed, 1);
        ed->turns = 0;
        ed->camera.yaw = 0;
        ed->mode = TV_EDITOR_MODE_TERRAIN;
        ed->selected_texture = ed->selected_def = ed->custom_tex_count = 0;
        ed->placing_dun = ed->placing_tunnel = ed->paint_dragging = 0;
        size_t panels = 0;
        for (size_t i = 0; i < sizeof terrain->tiles; ++i) {
            const char *name = tex_base_name(terrain->texture_names[terrain->tiles[i]]);
            if (!SDL_strncasecmp(name, "APANEL", 6)) ++panels;
        }
        ed->structure_dominant = panels > sizeof terrain->tiles / 2;
    }
    ed->atlas = atlas;
    ed->gpu_scene = gpu_scene;
    ed->objects = objects;
    ed->mission = mission;
    if (ed->objects && ed->selected_def >= 0 && (size_t)ed->selected_def < ed->objects->definition_count &&
        (is_dun_model(ed->objects->definitions[ed->selected_def].model) ||
         is_boss_definition(&ed->objects->definitions[ed->selected_def]) ||
         SDL_strcasecmp(ed->objects->definitions[ed->selected_def].model, "CUBE.BIN") == 0)) {
        for (size_t i = 0; i < ed->objects->definition_count; ++i) {
            const TvObjectDefinition *d = &ed->objects->definitions[i];
            if (!is_dun_model(d->model) && !is_boss_definition(d) &&
                SDL_strcasecmp(d->model, "CUBE.BIN") != 0) {
                ed->selected_def = (int)i;
                break;
            }
        }
    }
    if (level_name) SDL_strlcpy(ed->active_level, level_name, sizeof(ed->active_level));
    if (ed->loading_custom) {
        ed->loading_custom = 0;
        ed->custom_mod_loaded = 1;
        char name[96];
        snprintf(name, sizeof name, "LEVELS\\%s", ed->active_level);
        char *descriptor = (char *)editor_read_resource(ed->pod_path, name, NULL);
        char *tag = descriptor ? strstr(descriptor, ";EDTHEME ") : NULL;
        int theme;
        if (tag && sscanf(tag, ";EDTHEME %d", &theme) == 1 && (unsigned)theme < SDL_arraysize(kThemes))
            ed->theme_index = theme;
        TvPod mod = { 0 };
        tv_pod_read_raw(ed->requested_mod_path, &mod);
        ed->custom_tex_count = 0;
        if (terrain && terrain->textures) {
            for (size_t i = 0; i < terrain->texture_count && ed->custom_tex_count < MAX_CUSTOM_TEX; ++i) {
                const char *tn = tex_base_name(terrain->texture_names[i]);
                snprintf(name, sizeof name, "ART\\%s", tn);
                if (tv_pod_find(&mod, name)) {
                    CustomTexEntry *ce = &ed->custom_tex[ed->custom_tex_count++];
                    SDL_strlcpy(ce->name, tn, sizeof(ce->name));
                    SDL_strlcpy(ce->label, tn, sizeof(ce->label));
                    if (descriptor) {
                        char key[64];
                        snprintf(key, sizeof key, ";EDTEX %zu ", i);
                        const char *label = strstr(descriptor, key);
                        if (label) {
                            label += strlen(key);
                            snprintf(ce->label, sizeof ce->label, "%.*s", (int)strcspn(label, "\r\n"), label);
                        }
                    }
                    memcpy(ce->pixels, terrain->textures + i * 4096, 4096);
                }
            }
        }
        tv_pod_free(&mod);
        free(descriptor);
        if (reset_camera && terrain) {
            clear_undo(ed);
            push_undo(ed);
            if (mission && mission->waypoint_count > 0 && mission->waypoints[0].type == 6) {
                ed->camera.x = tv_world_to_map(mission->waypoints[0].x);
                ed->camera.z = tv_world_to_map(mission->waypoints[0].z);
                ed->camera.y = tv_terrain_height(terrain, ed->camera.x, ed->camera.z) + 4.5;
            } else {
                ed->camera.x = 128.0;
                ed->camera.z = 128.0;
                ed->camera.y = tv_terrain_height(terrain, 128.0, 128.0) + 4.5;
            }
            ed->camera.pitch = -0.35;
            ed->camera.near_clip = 0.05;
        }
    } else if (reset_camera && terrain) {
        ed->custom_mod_loaded = 0;
        ed->loaded_slot = 0;
        clear_undo(ed);
        reset_flat_terrain(ed);
        ed->camera.x = ed->camera.z = 128.0;
        ed->camera.y = tv_terrain_height(terrain, 128, 128) + 4.5;
        ed->camera.pitch = -0.35;
        ed->camera.near_clip = 0.05;
    }
    rebuild_tex_previews(ed);
    if (reset_camera) editor_entity_previews(ed);
}

const TvFlightCamera *tv_editor_camera(const TvEditor *ed) { return ed ? &ed->camera : NULL; }

const char *tv_editor_requested_theme_level(const TvEditor *ed)
{
    if (!ed || ed->theme_index < 0 || ed->theme_index >= (int)SDL_arraysize(kThemes)) return "ARTIC.LVL";
    return kThemes[ed->theme_index].base_level;
}

const TvTunnelPortals *tv_editor_tunnels(const TvEditor *ed) { return ed ? &ed->tunnels : NULL; }

const char *tv_editor_requested_mod_path(const TvEditor *ed) { return ed ? ed->requested_mod_path : ""; }

const char *tv_editor_requested_mod_level(const TvEditor *ed)
{
    return ed ? ed->requested_mod_level : "LEVEL1-1.LVL";
}

int tv_editor_has_loaded_mod(const TvEditor *ed) { return ed ? ed->custom_mod_loaded : 0; }

void tv_editor_begin_playtest(TvEditor *ed, const TvTunnelPortals *portals)
{
    /* The preview POD assigns a unique level name to each tunnel. Match
       entrances in the same order as the NAV writer, even for a loaded slot. */
    size_t index = 0;
    for (size_t i = 0; i < ed->mission->waypoint_count && index < portals->count; ++i) {
        TvWaypoint *w = &ed->mission->waypoints[i];
        if (w->type != 1) continue;
        SDL_strlcpy(w->destination, portals->portals[index++].level, sizeof(w->destination));
    }
    ed->terrain->bounded = 0;
    sync_terrain_gpu(ed);
}

void tv_editor_end_playtest(TvEditor *ed)
{
    ed->terrain->bounded = 1;
    editor_restore_snapshot(ed);
}

int editor_change_mode(TvEditor *ed, TvEditorMode mode)
{
    if (mode == TV_EDITOR_MODE_TUNNEL && !ed->tunnels.count) {
        set_status(ed, "Place a tunnel entrance and exit first");
        return 0;
    }
    if (mode != TV_EDITOR_MODE_TUNNEL && !editor_tunnels_valid(ed)) {
        set_status(ed, "Close red cave walls and repair invalid links first");
        return 0;
    }
    editor_finish_drag(ed);
    ed->placing_dun = ed->placing_tunnel = 0;
    ed->mode = mode;
    if (mode == TV_EDITOR_MODE_TUNNEL) {
        EdPath *path = &ed->paths[ed->path_index];
        EdAnchor a = path->pins[0], b = path->pins[path->count - 1];
        ed->center_x = (a.x + b.x) / 2;
        ed->center_z = (a.z + b.z) / 2;
        ed->zoom = SDL_clamp(
            fmin((ed->camera.width - 380) / (fabs(a.x - b.x) + 4), ed->camera.height / (fabs(a.z - b.z) + 4)),
            3, 32);
        ed->anchor = -1;
        ed->tunnel_tool = 0;
    }
    return 1;
}

/* The native picker can finish on a different thread, even after a level
   switch. The callback owns one reference and never touches game state. */
typedef struct EditorDialog {
    SDL_AtomicInt refs, ready;
    int exporting;
    char *result;
} EditorDialog;

static void release_dialog(EditorDialog *dialog)
{
    if (SDL_AtomicDecRef(&dialog->refs)) {
        SDL_free(dialog->result);
        free(dialog);
    }
}

static void SDLCALL dialog_done(void *userdata, const char *const *files, int filter)
{
    EditorDialog *d = userdata;
    (void)filter;
    if (files && files[0]) d->result = SDL_strdup(files[0]);
    SDL_SetAtomicInt(&d->ready, 1);
    release_dialog(d);
}

void editor_dialog(TvEditor *ed, int exporting)
{
    static const SDL_DialogFileFilter filter = { "POD Archive", "pod" };
    if (ed->dialog) return;
    EditorDialog *d = calloc(1, sizeof *d);
    if (!d) return;
    d->exporting = exporting;
    SDL_SetAtomicInt(&d->refs, 2);
    ed->dialog = d;
    if (exporting)
        SDL_ShowSaveFileDialog(dialog_done, d, ed->window, &filter, 1, NULL);
    else
        SDL_ShowOpenFolderDialog(dialog_done, d, ed->window, NULL, false);
}

void editor_finish_dialog(TvEditor *ed, int cancel)
{
    EditorDialog *d = ed->dialog;
    if (!d || (!cancel && !SDL_GetAtomicInt(&d->ready))) return;
    if (!cancel && d->result) {
        if (d->exporting) {
            set_status(ed, tv_editor_write_pod(ed, d->result) ? "Episode exported" : "Export failed");
            refresh_existing_mods(ed);
        } else {
            set_status(ed, load_textures_from_folder(ed, d->result, 0) ? "Texture palette updated"
                                                                       : "No usable PNG or BMP files");
        }
    }
    ed->dialog = NULL;
    release_dialog(d);
}
