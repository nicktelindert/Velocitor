#include "editor_internal.h"

void tv_editor_draw_overlay(const TvEditor *ed, SDL_Renderer *renderer, const TvFlightCamera *camera)
{
    TvFlightProjection view;
    double cx, cz, radius;
    enum { SEGMENTS = 32 };
    float pts_x[SEGMENTS + 1], pts_y[SEGMENTS + 1];
    int pts_ok[SEGMENTS + 1];
    if (!ed || !ed->terrain || !renderer || !camera) return;
    view = tv_flight_projection(camera);
    if (ed->has_hit) {
        cx = ed->hit_tx + 0.5;
        cz = ed->hit_tz + 0.5;
        radius = ed->mode == TV_EDITOR_MODE_TERRAIN   ? (double)ed->brush_radius
                 : ed->mode == TV_EDITOR_MODE_TEXTURE ? ed->texture_radius - 0.5
                                                      : 0.7;

        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 255, 215, 64, 235);
        for (int i = 0; i <= SEGMENTS; ++i) {
            double a = (double)i * (6.283185307179586 / SEGMENTS);
            double wx = cx + cos(a) * radius;
            double wz = cz + sin(a) * radius;
            double wy = tv_terrain_height(ed->terrain, wx, wz) + 0.04;
            pts_ok[i] = project_world_point(camera, &view, wx, wy, wz, &pts_x[i], &pts_y[i]);
        }
        for (int i = 0; i < SEGMENTS; ++i) {
            if (pts_ok[i] && pts_ok[i + 1])
                SDL_RenderLine(renderer, pts_x[i], pts_y[i], pts_x[i + 1], pts_y[i + 1]);
        }
        /* Center crosshair on the targeted tile. */
        {
            double cy_h = tv_terrain_height(ed->terrain, cx, cz) + 0.05;
            float x0, y0, x1, y1;
            SDL_SetRenderDrawColor(renderer, 80, 240, 255, 240);
            if (project_world_point(camera, &view, cx - 0.35, cy_h, cz, &x0, &y0) &&
                project_world_point(camera, &view, cx + 0.35, cy_h, cz, &x1, &y1))
                SDL_RenderLine(renderer, x0, y0, x1, y1);
            if (project_world_point(camera, &view, cx, cy_h, cz - 0.35, &x0, &y0) &&
                project_world_point(camera, &view, cx, cy_h, cz + 0.35, &x1, &y1))
                SDL_RenderLine(renderer, x0, y0, x1, y1);
        }
    }
    /* Draw 3D markers for mission targets and waypoints. */
    if (ed->mission) {
        for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
            const TvWaypoint *w = &ed->mission->waypoints[i];
            double wx = tv_world_to_map(w->x), wz = tv_world_to_map(w->z);
            if (w->type == 0 && w->target_count > 0 && ed->objects) {
                int32_t id = w->target_ids[0];
                if (id >= 0 && (size_t)id < ed->objects->object_count) {
                    wx = tv_world_to_map(ed->objects->objects[id].x);
                    wz = tv_world_to_map(ed->objects->objects[id].z);
                }
            }
            double wy = tv_terrain_height(ed->terrain, wx, wz) + 0.15;
            float sx0, sy0, sx1, sy1, sx2, sy2, sx3, sy3;
            if (w->type == 6)
                SDL_SetRenderDrawColor(renderer, 80, 255, 100, 230);
            else if (w->type == 0 || w->type == 5)
                SDL_SetRenderDrawColor(renderer, 255, 70, 70, 240);
            else
                SDL_SetRenderDrawColor(renderer, 80, 220, 255, 230);
            if (project_world_point(camera, &view, wx, wy + 0.6, wz, &sx0, &sy0) &&
                project_world_point(camera, &view, wx - 0.35, wy, wz, &sx1, &sy1) &&
                project_world_point(camera, &view, wx + 0.35, wy, wz, &sx2, &sy2) &&
                project_world_point(camera, &view, wx, wy, wz + 0.35, &sx3, &sy3)) {
                SDL_RenderLine(renderer, sx0, sy0, sx1, sy1);
                SDL_RenderLine(renderer, sx0, sy0, sx2, sy2);
                SDL_RenderLine(renderer, sx0, sy0, sx3, sy3);
                SDL_RenderLine(renderer, sx1, sy1, sx2, sy2);
            }
        }
    }
    /* Draw linked tunnel connections and pending tunnel preview line. */
    SDL_SetRenderDrawColor(renderer, 0, 255, 220, 230);
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        const TvTunnelPortal *p = &ed->tunnels.portals[i];
        double x0 = tv_world_to_map(p->entrance[0]), z0 = tv_world_to_map(p->entrance[2]);
        double x1 = tv_world_to_map(p->exit[0]), z1 = tv_world_to_map(p->exit[2]);
        double y0 = tv_terrain_height(ed->terrain, x0, z0) + 0.35;
        double y1 = tv_terrain_height(ed->terrain, x1, z1) + 0.35;
        float sx0, sy0, sx1, sy1;
        if (project_world_point(camera, &view, x0, y0, z0, &sx0, &sy0) &&
            project_world_point(camera, &view, x1, y1, z1, &sx1, &sy1)) {
            SDL_RenderLine(renderer, sx0, sy0, sx1, sy1);
        }
    }
    if (ed->placing_tunnel == 2 && ed->has_hit) {
        double x0 = ed->pending_tunnel_in[0], y0 = ed->pending_tunnel_in[1] + 0.35,
               z0 = ed->pending_tunnel_in[2];
        double x1 = ed->hit_tx + 0.5, z1 = ed->hit_tz + 0.5;
        double y1 = tv_terrain_height(ed->terrain, x1, z1) + 0.35;
        float sx0, sy0, sx1, sy1;
        SDL_SetRenderDrawColor(renderer, 255, 140, 255, 240);
        if (project_world_point(camera, &view, x0, y0, z0, &sx0, &sy0) &&
            project_world_point(camera, &view, x1, y1, z1, &sx1, &sy1)) {
            SDL_RenderLine(renderer, sx0, sy0, sx1, sy1);
        }
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

static void terrain_panel(TvEditor *ed, struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 22, 2);
    if (nk_button_label(ctx, "Turn left (Q)")) editor_turn(ed, -1);
    if (nk_button_label(ctx, "Turn right (E)")) editor_turn(ed, 1);
    nk_layout_row_dynamic(ctx, 20, 1);
    nk_label(ctx, "Planet Theme Preset:", NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, 22, 3);
    for (int i = 0; i < (int)SDL_arraysize(kThemes); ++i) {
        if (nk_button_label(ctx, kThemes[i].label)) ed->confirm_theme_index = i;
    }
    if (ed->confirm_theme_index >= 0 && ed->confirm_theme_index < (int)SDL_arraysize(kThemes)) {
        char msg[128];
        snprintf(msg, sizeof(msg), "Switch to %s & create new flat terrain?",
                 kThemes[ed->confirm_theme_index].label);
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label_colored(ctx, msg, NK_TEXT_LEFT, nk_rgb(255, 200, 70));
        nk_layout_row_dynamic(ctx, 24, 2);
        if (nk_button_label(ctx, "Confirm")) editor_request_theme_switch(ed, ed->confirm_theme_index);
        if (nk_button_label(ctx, "Cancel")) ed->confirm_theme_index = -1;
    }
    nk_layout_row_dynamic(ctx, 24, 2);
    if (nk_option_label(ctx, "Raise", ed->sculpt_tool == TV_SCULPT_RAISE)) ed->sculpt_tool = TV_SCULPT_RAISE;
    if (nk_option_label(ctx, "Lower", ed->sculpt_tool == TV_SCULPT_LOWER)) ed->sculpt_tool = TV_SCULPT_LOWER;
    if (nk_option_label(ctx, "Smooth", ed->sculpt_tool == TV_SCULPT_SMOOTH))
        ed->sculpt_tool = TV_SCULPT_SMOOTH;
    if (nk_option_label(ctx, "Flatten", ed->sculpt_tool == TV_SCULPT_FLATTEN))
        ed->sculpt_tool = TV_SCULPT_FLATTEN;

    nk_layout_row_dynamic(ctx, 24, 2);
    if (nk_button_label(ctx, "New Flat Terrain")) reset_flat_terrain(ed);
    if (nk_button_label(ctx, "Generate Terrain")) generate_theme_terrain(ed);
    nk_layout_row_dynamic(ctx, 25, 1);
    nk_property_int(ctx, "Brush Radius:", 1, &ed->brush_radius, 16, 1, 0.2f);
    nk_property_int(ctx, "Brush Strength:", 1, &ed->brush_strength, 32, 1, 0.2f);
    if (ed->sculpt_tool == TV_SCULPT_FLATTEN)
        nk_property_int(ctx, "Target Height:", 0, &ed->flatten_target, 255, 1, 1.0f);
}

static void texture_panel(TvEditor *ed, struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 25, 1);
    nk_property_int(ctx, "Brush Radius:", 1, &ed->texture_radius, 16, 1, 0.2f);
    nk_layout_row_dynamic(ctx, 24, 2);
    if (nk_button_label(ctx, "+ assets/textures")) {
        int added = load_textures_from_folder(ed, "assets/textures", 0);
        if (added == 0) added = load_textures_from_folder(ed, "../assets/textures", 0);
        if (added > 0) {
            set_status(ed, "Added assets/textures!");
        }
    }
    if (nk_button_label(ctx, "Load Folder...")) editor_dialog(ed, 0);
    {
        const char *cur_name =
            (ed->selected_texture >= 0 && (size_t)ed->selected_texture < ed->terrain->texture_count)
                ? ed->terrain->texture_names[ed->selected_texture]
                : "";
        for (int c = 0; c < ed->custom_tex_count; ++c) {
            if (SDL_strcasecmp(ed->custom_tex[c].name, tex_base_name(cur_name)) == 0 &&
                ed->custom_tex[c].label[0]) {
                cur_name = ed->custom_tex[c].label;
                break;
            }
        }
        char info[96];
        snprintf(info, sizeof(info), "#%d: %s", ed->selected_texture, cur_name);
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, info, NK_TEXT_LEFT);
    }
    nk_layout_row_dynamic(ctx, 230, 1);
    if (nk_group_begin(ctx, "Textures", NK_WINDOW_BORDER)) {
        struct nk_style_button sel_style = ctx->style.button;
        sel_style.border = 2.0f;
        sel_style.border_color = nk_rgb(255, 180, 40);
        sel_style.normal = nk_style_item_color(nk_rgb(90, 60, 20));
        sel_style.hover = nk_style_item_color(nk_rgb(110, 75, 25));
        nk_layout_row_dynamic(ctx, 72, 3);
        for (size_t i = 0; i < ed->terrain->texture_count; ++i) {
            if (is_tunnel_mouth_texture(ed->terrain->texture_names[i])) continue;
            const struct nk_style_button *st =
                (ed->selected_texture == (int)i) ? &sel_style : &ctx->style.button;
            if (i < ed->tex_preview_count && ed->tex_previews[i]) {
                if (nk_button_image_styled(ctx, st, nk_image_ptr(ed->tex_previews[i])))
                    ed->selected_texture = (int)i;
            } else {
                char num[16];
                snprintf(num, sizeof(num), "%zu", i);
                if (nk_button_label_styled(ctx, st, num)) ed->selected_texture = (int)i;
            }
        }
        nk_group_end(ctx);
    }
    nk_layout_row_dynamic(ctx, 18, 1);
    nk_label(ctx, (ed->gamepad_active ? "A: Paint | B: Reset tile 0" : "LMB: Paint | RMB: Reset tile 0"), NK_TEXT_LEFT);
}

/* The group scrolls horizontally when the longest row exceeds its viewport. */
static void list_row(struct nk_context *ctx, const char *label, int image)
{
    const struct nk_user_font *font = ctx->style.font;
    float width = font->width(font->userdata, font->height, label, (int)strlen(label));
    float padding = image ? 42 + 2 * ctx->style.selectable.padding.x
                          : 2 * (ctx->style.button.padding.x + ctx->style.button.border);
    int available = (int)nk_window_get_content_region_size(ctx).x;
    nk_layout_row_static(ctx, image ? 42 : 22, SDL_max(available, (int)ceilf(width + padding + 8)), 1);
}

static void entities_panel(TvEditor *ed, struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 22, 3);
    if (nk_option_label(ctx, "All", ed->entity_cat == ENT_CAT_ALL)) ed->entity_cat = ENT_CAT_ALL;
    if (nk_option_label(ctx, "Targets", ed->entity_cat == ENT_CAT_TARGETS)) ed->entity_cat = ENT_CAT_TARGETS;
    if (nk_option_label(ctx, "Powerup", ed->entity_cat == ENT_CAT_POWERUPS))
        ed->entity_cat = ENT_CAT_POWERUPS;
    if (nk_option_label(ctx, "Enemies", ed->entity_cat == ENT_CAT_ENEMIES)) ed->entity_cat = ENT_CAT_ENEMIES;
    if (nk_option_label(ctx, "Props", ed->entity_cat == ENT_CAT_PROPS)) ed->entity_cat = ENT_CAT_PROPS;

    nk_layout_row_dynamic(ctx, 20, 1);
    nk_checkbox_label(ctx, "Auto-target (Targets only)", &ed->auto_target);

    nk_layout_row_dynamic(ctx, 22, 2);
    if (nk_button_label(ctx, "Undo Entity") && ed->objects->object_count > 0) {
        editor_remove_last(ed);
    }
    if (nk_button_label(ctx, "Clear Entities")) {
        editor_clear_entities(ed);
    }
    nk_layout_row_dynamic(ctx, 20, 1);
    nk_label(ctx, (ed->gamepad_active ? "A: Place | B: Remove" : "LMB: Place | RMB click: Remove"), NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, 210, 1);
    if (nk_group_begin(ctx, "Definitions", NK_WINDOW_BORDER)) {

        for (size_t i = 0; i < ed->objects->definition_count; ++i) {
            char label[320];
            const TvObjectDefinition *d = &ed->objects->definitions[i];
            if (is_dun_model(d->model) || is_boss_definition(d) || SDL_strcasecmp(d->model, "CUBE.BIN") == 0)
                continue;
            EntityCategory cat = classify_definition(d);
            if (ed->entity_cat != ENT_CAT_ALL && cat != ed->entity_cat) continue;
            const char *ctag = cat == ENT_CAT_ENEMIES    ? "ENM"
                               : cat == ENT_CAT_POWERUPS ? "PWR"
                               : cat == ENT_CAT_PROPS    ? "PRP"
                                                         : "TGT";
            int sel = (ed->selected_def == (int)i);
            snprintf(label, sizeof(label), "[%s] %s (%s)", ctag, d->model,
                     d->description[0] ? d->description : "obj");
            list_row(ctx, label, 1);
            if (i < ed->entity_count && ed->entity_images[i]
                    ? nk_selectable_image_label(ctx, nk_image_ptr(ed->entity_images[i]), label, NK_TEXT_LEFT,
                                                &sel)
                    : nk_selectable_label(ctx, label, NK_TEXT_LEFT, &sel))
                ed->selected_def = (int)i;
        }
        nk_group_end(ctx);
    }
}

static void targets_panel(TvEditor *ed, struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 24, 1);
    if (nk_button_label(ctx, "Generate Mission")) generate_mission_route(ed);
    nk_layout_row_dynamic(ctx, 24, 4);
    if (nk_button_label(ctx, "Spawn")) {
        editor_set_spawn(ed);
    }
    if (nk_button_label(ctx, "+ Nav")) {
        editor_add_nav(ed);
    }
    if (nk_button_label(ctx, ed->placing_dun ? "Cancel DUN" : "Add DUN")) {
        if (ed->placing_dun) {
            ed->placing_dun = 0;
            set_status(ed, "Cancelled DUN placement");
        } else {
            ed->placing_tunnel = 0;
            ed->placing_dun = 1;
            set_status(ed, "Choose DUN endpoint on map");
        }
    }
    if (nk_button_label(ctx, ed->placing_tunnel ? "Cancel" : "+ Tunnel")) {
        if (ed->placing_tunnel) {
            ed->placing_tunnel = 0;
            set_status(ed, "Cancelled tunnel placement");
        } else {
            ed->placing_dun = 0;
            ed->placing_tunnel = 1;
            set_status(ed, "Choose tunnel entrance on map");
        }
    }
    if (ed->placing_dun) {
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label_colored(ctx, (ed->gamepad_active ? "A on map: Place DUN (endpoint)" : "Click map to place DUN (endpoint)"), NK_TEXT_LEFT, nk_rgb(255, 160, 255));
    } else if (ed->placing_tunnel > 0) {
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label_colored(ctx,
                         ed->placing_tunnel == 1 ? (ed->gamepad_active ? "STEP 1/2: A on map for Entrance" : "STEP 1/2: Click map for Tunnel Entrance")
                                                 : (ed->gamepad_active ? "STEP 2/2: A on map for Exit" : "STEP 2/2: Click map for Tunnel Exit!"),
                         NK_TEXT_LEFT, nk_rgb(0, 240, 255));
    }
    nk_layout_row_dynamic(ctx, 18, 1);
    nk_label(ctx, (ed->gamepad_active ? "Placed Objects (A to make target):" : "Placed Objects (click to make target):"), NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, 115, 1);
    if (nk_group_begin(ctx, "PlacedObjs", NK_WINDOW_BORDER)) {

        for (size_t i = 0; i < ed->objects->object_count; ++i) {
            const TvObject *o = &ed->objects->objects[i];
            const TvObjectDefinition *d = &ed->objects->definitions[o->definition];
            int is_t = object_is_target(ed->mission, (int32_t)i);
            char label[320];
            snprintf(label, sizeof(label), "%s#%zu: %s", is_t ? "[T] " : "+ ", i, d->model);
            list_row(ctx, label, 0);
            if (nk_button_label(ctx, label) && !is_t) {
                editor_promote(ed, i);
            }
        }
        nk_group_end(ctx);
    }
    nk_layout_row_dynamic(ctx, 18, 1);
    nk_label(ctx, (ed->gamepad_active ? "Mission Route (A to remove):" : "Mission Route (click to remove):"), NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, 115, 1);
    if (nk_group_begin(ctx, "Waypoints", NK_WINDOW_BORDER)) {

        for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
            const TvWaypoint *w = &ed->mission->waypoints[i];
            const char *tag = w->type == 6   ? "START"
                              : w->type == 0 ? "TARGET"
                              : w->type == 1 ? "TUN-IN"
                              : w->type == 4 ? "TUN-OUT"
                              : w->type == 2 ? "NAV"
                              : w->type == 3 ? "DUN"
                              : w->type == 5 ? "BOSS"
                                             : "WP";
            char label[320];
            if (w->type == 0 && w->target_count > 0)
                snprintf(label, sizeof(label), "%zu: [%s #%d] %s", i, tag, w->target_ids[0], w->description);
            else
                snprintf(label, sizeof(label), "%zu: [%s] %s", i, tag, w->description);
            list_row(ctx, label, 0);
            if (nk_button_label(ctx, label)) {
                editor_remove_route(ed, i);
                break;
            }
        }
        nk_group_end(ctx);
    }
}

static void episode_field(TvEditor *ed, struct nk_context *ctx, const char *name,
                          char *text, int capacity, int multiline, nk_plugin_filter filter)
{
    nk_layout_row_dynamic(ctx, 20, 1);
    nk_label(ctx, name, NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, multiline ? 70 : 26, 1);
    nk_flags flags = multiline ? NK_EDIT_BOX : NK_EDIT_FIELD;
    if (ed->gamepad_active) {
        flags |= NK_EDIT_READ_ONLY;
        if (!ed->osk_text && nk_input_is_mouse_released(&ctx->input, NK_BUTTON_LEFT)
            && nk_input_is_mouse_hovering_rect(&ctx->input, nk_widget_bounds(ctx))
            && nk_input_is_mouse_hovering_rect(&ctx->input, nk_window_get_content_region(ctx))) {
            nk_edit_unfocus(ctx);
            ed->osk = (TvOsk){.multiline = multiline};
            ed->osk_text = text;
            ed->osk_capacity = capacity;
            ed->osk_stick_x = ed->osk_stick_y = 0;
            ed->pad_pan_x = ed->pad_pan_y = ed->pad_height = 0;
        }
    }
    char before[512];
    SDL_strlcpy(before, text, sizeof(before));
    nk_edit_string_zero_terminated(ctx, flags, text, capacity, filter);
    if (strcmp(before, text) != 0) editor_mark_episode_meta_dirty(ed);
}

static void episode_panel(TvEditor *ed, struct nk_context *ctx)
{
    if (ed->loaded_slot > 0 && ed->loaded_mod_index >= 0 &&
        (size_t)ed->loaded_mod_index < ed->existing_mods.count) {
        const TvModEpisode *loaded = &ed->existing_mods.items[ed->loaded_mod_index];
        char save_lbl[96];
        snprintf(save_lbl, sizeof(save_lbl), "Save Changes (LEVEL1-%zu)", ed->loaded_slot);
        nk_layout_row_dynamic(ctx, 26, 1);
        if (nk_button_label(ctx, save_lbl)) {
            if (write_episode_pod(ed, loaded->path, loaded, ed->loaded_slot)) {
                editor_clear_dirty(ed);
                refresh_existing_mods(ed);
                set_status(ed, "Updated loaded level!");
            } else {
                set_status(ed, "Update failed!");
            }
        }
    }
    nk_layout_row_dynamic(ctx, 24, 2);
    if (nk_option_label(ctx, "New Episode", !editor_is_narrative_locked(ed))) editor_set_episode_mode(ed, 0);
    if (nk_option_label(ctx, "Add to Existing", editor_is_narrative_locked(ed))) editor_set_episode_mode(ed, 1);
    if (!editor_is_narrative_locked(ed)) {
        episode_field(ed, ctx, "Episode Title:", ed->episode_title, sizeof ed->episode_title, 0, nk_filter_default);
        episode_field(ed, ctx, "Mod Filename (.pod):", ed->mod_filename, sizeof ed->mod_filename, 0, nk_filter_ascii);
        episode_field(ed, ctx, "Briefing", ed->briefing_text, sizeof ed->briefing_text, 1, nk_filter_default);
        episode_field(ed, ctx, "Transmission", ed->transmission, sizeof ed->transmission, 1, nk_filter_default);
        nk_layout_row_dynamic(ctx, 28, 2);
        if (nk_button_label(ctx, "Save to mods/")) {
            char out_path[640];
            if (ed->mods_dir[0]) SDL_CreateDirectory(ed->mods_dir);
            const char *name = ed->mod_filename[0] ? ed->mod_filename : "custom";
            size_t len = strlen(name);
            if (len > 4 && !SDL_strcasecmp(name + len - 4, ".pod")) len -= 4;
            snprintf(out_path, sizeof out_path, "%s/%.*s.pod", ed->mods_dir, (int)len, name);
            if (strpbrk(name, "/\\:") || name[0] == '.')
                set_status(ed, "Enter a filename without a path");
            else if (SDL_GetPathInfo(out_path, NULL))
                set_status(ed, "File exists. Choose a new name");
            else if (tv_editor_write_pod(ed, out_path)) {
                editor_clear_dirty(ed);
                refresh_existing_mods(ed);
                set_status(ed, "Saved to mods/!");
            } else {
                set_status(ed, "Save failed!");
            }
        }
        if (nk_button_label(ctx, "Export...")) {
            editor_dialog(ed, 1);
        }
    } else {
        nk_layout_row_dynamic(ctx, 22, 2);
        nk_label(ctx, "Existing Episodes:", NK_TEXT_LEFT);
        if (nk_button_label(ctx, "Refresh")) refresh_existing_mods(ed);
        if (ed->existing_mods.count == 0) {
            nk_layout_row_dynamic(ctx, 22, 1);
            nk_label(ctx, "No episodes found in mods/", NK_TEXT_LEFT);
        } else {
            nk_layout_row_dynamic(ctx, 96, 1);
            if (nk_group_begin(ctx, "Existing Episodes", NK_WINDOW_BORDER)) {

                for (size_t i = 0; i < ed->existing_mods.count; ++i) {
                    const TvModEpisode *m = &ed->existing_mods.items[i];
                    char label[320];
                    snprintf(label, sizeof(label), "%s%s (%zu lvls)", (int)i == ed->selected_mod ? "> " : "",
                             m->title[0] ? m->title : m->filename, m->vox.entry_count);
                    list_row(ctx, label, 0);
                    if (nk_button_label(ctx, label)) ed->selected_mod = (int)i;
                }
                nk_group_end(ctx);
            }
            const TvModEpisode *sel = &ed->existing_mods.items[ed->selected_mod];
            size_t next_slot = sel->vox.entry_count + 1;
            char info[192];
            nk_layout_row_dynamic(ctx, 18, 1);
            snprintf(info, sizeof(info), "Episode: %s (locked)", sel->title[0] ? sel->title : sel->filename);
            nk_label(ctx, info, NK_TEXT_LEFT);
            snprintf(info, sizeof(info), "File: %s -> LEVEL1-%zu.LVL", sel->filename, next_slot);
            nk_label(ctx, info, NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 20, 1);
            nk_label(ctx, "Briefing and transmission locked", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 28, 1);
            snprintf(info, sizeof(info), "Save Level 1-%zu to Episode", next_slot);
            if (nk_button_label(ctx, info)) {
                if (write_episode_pod(ed, sel->path, sel, 0)) {
                    char msg[96];
                    snprintf(msg, sizeof(msg), "Added LEVEL1-%zu to episode!", next_slot);
                    editor_clear_dirty(ed);
                    refresh_existing_mods(ed);
                    set_status(ed, msg);
                } else {
                    set_status(ed, "Failed to append level!");
                }
            }
        }
    }
}

static void load_panel(TvEditor *ed, struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 22, 2);
    nk_label(ctx, "Custom Episodes (mods/):", NK_TEXT_LEFT);
    if (nk_button_label(ctx, "Refresh")) refresh_existing_mods(ed);
    if (ed->existing_mods.count == 0) {
        nk_layout_row_dynamic(ctx, 22, 1);
        nk_label(ctx, "No episodes found in mods/", NK_TEXT_LEFT);
    } else {
        if (ed->load_selected_mod >= (int)ed->existing_mods.count)
            ed->load_selected_mod = (int)ed->existing_mods.count - 1;
        nk_layout_row_dynamic(ctx, 130, 1);
        if (nk_group_begin(ctx, "LoadEpisodes", NK_WINDOW_BORDER)) {

            for (size_t i = 0; i < ed->existing_mods.count; ++i) {
                const TvModEpisode *m = &ed->existing_mods.items[i];
                char label[320];
                snprintf(label, sizeof(label), "%s%s (%zu lvls)", (int)i == ed->load_selected_mod ? "> " : "",
                         m->title[0] ? m->title : m->filename, m->vox.entry_count);
                list_row(ctx, label, 0);
                if (nk_button_label(ctx, label)) {
                    ed->load_selected_mod = (int)i;
                    ed->load_selected_level = 0;
                }
            }
            nk_group_end(ctx);
        }
        const TvModEpisode *sel = &ed->existing_mods.items[ed->load_selected_mod];
        if (ed->load_selected_level >= (int)sel->vox.entry_count)
            ed->load_selected_level = sel->vox.entry_count > 0 ? (int)sel->vox.entry_count - 1 : 0;
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, "Levels in Episode:", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 120, 1);
        if (nk_group_begin(ctx, "LoadLevels", NK_WINDOW_BORDER)) {

            for (size_t i = 0; i < sel->vox.entry_count; ++i) {
                const TvVoxEntry *ve = &sel->vox.entries[i];
                char label[320];
                snprintf(label, sizeof(label), "%s%u-%u: %s", (int)i == ed->load_selected_level ? "> " : "",
                         ve->episode, ve->sector, ve->level_name);
                list_row(ctx, label, 0);
                if (nk_button_label(ctx, label)) ed->load_selected_level = (int)i;
            }
            nk_group_end(ctx);
        }
        if (sel->vox.entry_count > 0) {
            nk_layout_row_dynamic(ctx, 28, 1);
            if (nk_button_label(ctx, "Load Selected Level"))
                editor_request_load_level(ed, ed->load_selected_mod, ed->load_selected_level);
        }
    }
}

void tv_editor_draw_ui(TvEditor *ed, SDL_Renderer *renderer)
{
    struct nk_context *ctx;
    if (!ed || !renderer) return;
    ctx = tv_nk_sdl3_context(ed->nk);
    int width = 0, height = 0;
    SDL_GetWindowSize(ed->window, &width, &height);

    if (nk_begin(ctx, "Level Editor", nk_rect(12, 12, 330, height - 24),
                 NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_layout_row_dynamic(ctx, 24, 4);
        if (nk_button_label(ctx, "Terrain")) editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN);
        if (nk_button_label(ctx, "Texture")) editor_change_mode(ed, TV_EDITOR_MODE_TEXTURE);
        if (nk_button_label(ctx, "Entity")) editor_change_mode(ed, TV_EDITOR_MODE_ENTITIES);
        if (nk_button_label(ctx, "Mission")) editor_change_mode(ed, TV_EDITOR_MODE_TARGETS);
        nk_layout_row_dynamic(ctx, 24, 3);
        if (nk_button_label(ctx, "Tunnel")) editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL);
        if (nk_button_label(ctx, "Episode")) {
            editor_change_mode(ed, TV_EDITOR_MODE_EPISODE);
            refresh_existing_mods(ed);
        }
        if (nk_button_label(ctx, "Load")) {
            editor_change_mode(ed, TV_EDITOR_MODE_LOAD);
            refresh_existing_mods(ed);
        }

        nk_layout_row_dynamic(ctx, 22, 2);
        if (nk_button_label(ctx, (ed->gamepad_active ? "Undo (X)" : "Undo (Ctrl+Z)"))) apply_undo(ed);
        if (nk_button_label(ctx, (ed->gamepad_active ? "Redo (Y)" : "Redo (Ctrl+Y)"))) apply_redo(ed);

        nk_layout_row_dynamic(ctx, 22, 1);
        if (ed->gamepad_active) {
            const char *hint = "LS: Cursor   A: Select / use   RS: Pan";
            if (ed->mode == TV_EDITOR_MODE_EPISODE && !ed->append_existing)
                hint = ed->osk_text ? "D-pad: Move   LB: Delete   RB: Space" : "A on a text field: Open keyboard";
            nk_label_colored(ctx, hint, NK_TEXT_LEFT, nk_rgb(135, 235, 160));
            nk_label(ctx, ed->osk_text ? "Y: Case   Menu: Done   B: Close"
                : ed->mode == TV_EDITOR_MODE_TUNNEL
                ? "D-pad up/down: Zoom   LB+A: Depth"
                : "D-pad: Zoom / turn   LT/RT: Height", NK_TEXT_LEFT);
        }
        if (ed->has_hit) {
            char pos[64];
            snprintf(pos, sizeof(pos), "Tile: (%d, %d)  H: %u", ed->hit_tx, ed->hit_tz,
                     ed->terrain ? ed->terrain->heights[ed->hit_tz * TV_TERRAIN_SIZE + ed->hit_tx] : 0u);
            nk_label(ctx, pos, NK_TEXT_LEFT);
        } else {
            const char *help = ed->gamepad_active ? "D-pad up/down: Scroll tools"
                                                  : "Arrows move, Q/E turn, Space/C height";
            if (ed->osk_text) help = ed->osk.multiline ? "NL: New line" : "SP: Space   BS: Delete";
            nk_label(ctx, help, NK_TEXT_LEFT);
        }
        nk_layout_row_dynamic(ctx, 32, 1);
        if (ed->status_timer > 0.0)
            nk_label_colored_wrap(ctx, ed->status_msg, nk_rgb(240, 200, 80));
        else
            nk_spacing(ctx, 1);

        nk_layout_row_dynamic(ctx, 28, 2);
        if (nk_button_label(ctx, ed->gamepad_active ? "Playtest (Menu: End)" : "Playtest"))
            editor_request_playtest(ed);
        if (nk_button_label(ctx, "Exit Editor"))
            editor_request_exit(ed);

        nk_layout_row_dynamic(ctx, SDL_max(120, height - (ed->gamepad_active ? 277 : 225)), 1);
        if (nk_group_begin(ctx, "Tools", 0)) {
            switch (ed->mode) {
            case TV_EDITOR_MODE_TUNNEL:
                editor_tunnel_panel(ed, ctx);
                break;
            case TV_EDITOR_MODE_TERRAIN:
                terrain_panel(ed, ctx);
                break;
            case TV_EDITOR_MODE_TEXTURE:
                if (ed->terrain) texture_panel(ed, ctx);
                break;
            case TV_EDITOR_MODE_ENTITIES:
                if (ed->objects) entities_panel(ed, ctx);
                break;
            case TV_EDITOR_MODE_TARGETS:
                if (ed->mission && ed->objects) targets_panel(ed, ctx);
                break;
            case TV_EDITOR_MODE_EPISODE:
                episode_panel(ed, ctx);
                break;
            case TV_EDITOR_MODE_LOAD:
                load_panel(ed, ctx);
                break;
            }
            nk_group_end(ctx);
        }
    }
    nk_end(ctx);

    if (editor_show_tunnel_toggle(ed)) {
        if (nk_begin(ctx, "Mode", nk_rect(width - 186, height - 60, 174, 48),
                     NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
            int tunnel = ed->mode == TV_EDITOR_MODE_TUNNEL;
            nk_layout_row_dynamic(ctx, 28, 1);
            if (nk_button_label(ctx, tunnel ? "Terrain Mode" : "Tunnel Mode"))
                editor_change_mode(ed, tunnel ? TV_EDITOR_MODE_TERRAIN : TV_EDITOR_MODE_TUNNEL);
        }
        nk_end(ctx);
    }
    tv_nk_sdl3_render(ed->nk, renderer);
    if (ed->gamepad_active && width && height) {
        int rw, rh;
        SDL_GetCurrentRenderOutputSize(renderer, &rw, &rh);
        if (ed->osk_text && rw > 0 && rh > 0) {
            /* Keep the end of long fields visible while typing. */
            float left = width >= 800 ? 350.0f * rw / width : 0;
            float scale = (float)fmin((rw - left) / 222.0, rh / 180.0);
            float x = (rw + left - 204 * scale) / 2, y = (rh - 64 * scale) / 2;
            SDL_FRect preview = {x, y - 16 * scale, 204 * scale, 15 * scale};
            SDL_SetRenderDrawColor(renderer, 10, 16, 18, 255);
            SDL_RenderFillRect(renderer, &preview);
            const char *line = strrchr(ed->osk_text, '\n');
            line = line ? line + 1 : ed->osk_text;
            size_t len = strlen(line);
            if (len > 31) {
                line += len - 31;
                while (((unsigned char)*line & 0xc0) == 0x80) ++line;
            }
            SDL_SetRenderScale(renderer, scale * 0.75f, scale * 0.75f);
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            SDL_RenderDebugTextFormat(renderer, (x + 4 * scale) / (scale * 0.75f),
                                      (y - 12 * scale) / (scale * 0.75f), "%s_", line);
            tv_osk_draw(&ed->osk, renderer, x, y, scale, scale);
            return;
        }
        float x = ed->cursor_x * rw / width, y = ed->cursor_y * rh / height;
        SDL_FRect outline = {x - 6, y - 6, 13, 13}, ring = {x - 5, y - 5, 11, 11};
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderRect(renderer, &outline);
        SDL_SetRenderDrawColor(renderer, 140, 255, 170, 255);
        SDL_RenderRect(renderer, &ring);
        SDL_RenderPoint(renderer, x, y);
    }
}

void editor_tunnel_panel(TvEditor *ed, struct nk_context *ctx)
{
    char text[96];
    const TvEditor *view = ed;
    nk_layout_row_dynamic(ctx, 24, 2);
    if (nk_button_label(ctx, "Previous")) editor_select_tunnel(ed, -1);
    if (nk_button_label(ctx, "Next")) editor_select_tunnel(ed, 1);
    if (!view->paths || !view->tunnels.count) return;
    const EdPath *q = view->paths + view->path_index;
    int steps = editor_tunnel_segment_count(q);
    nk_layout_row_dynamic(ctx, 22, 1);
    snprintf(text, sizeof text, "Tunnel %d / %zu   %d segs  %d enemies", view->path_index + 1,
             view->tunnels.count, steps, q->enemy_count);
    nk_label(ctx, text, NK_TEXT_LEFT);

    nk_layout_row_dynamic(ctx, 24, 3);
    static const char *const kTools[6] = { "Move", "Pin", "Cave", "Paint", "Obstacle", "Enemy" };
    for (int i = 0; i < 6; ++i)
        if (nk_option_label(ctx, kTools[i], view->tunnel_tool == i)) editor_set_tunnel_tool(ed, i);

    if (view->tunnel_tool == TUNNEL_TOOL_TEXTURE) {
        int gcount = editor_tunnel_group_count(view);
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, "Theme Texture Groups:", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 46, 1);
        for (int g = 0; g < gcount; ++g) {
            TunnelTexGroup grp;
            if (!editor_tunnel_get_group(view, g, &grp)) continue;
            SDL_Texture *prev = editor_tunnel_group_preview(view, g);
            int sel = (view->tunnel_tex_group == g);
            if (prev) {
                if (nk_selectable_image_label(ctx, nk_image_ptr(prev), grp.label, NK_TEXT_LEFT, &sel))
                    editor_set_tunnel_tex_group(ed, g);
            } else {
                struct nk_style_button st = ctx->style.button;
                st.normal = nk_style_item_color(nk_rgb(grp.r / 2, grp.g / 2, grp.b / 2));
                st.hover = nk_style_item_color(nk_rgb(grp.r * 2 / 3, grp.g * 2 / 3, grp.b * 2 / 3));
                if (sel) {
                    st.border = 2.0f;
                    st.border_color = nk_rgb(255, 220, 80);
                }
                if (nk_button_label_styled(ctx, &st, grp.label)) editor_set_tunnel_tex_group(ed, g);
            }
        }
        nk_layout_row_dynamic(ctx, 26, 1);
        if (nk_button_label(ctx, "Apply to Entire Tunnel"))
            editor_tunnel_apply_group_to_all(ed, (size_t)view->path_index, view->tunnel_tex_group);
    } else if (view->tunnel_tool == TUNNEL_TOOL_OBSTACLE) {
        int ocount = editor_tunnel_obstacle_count(view->theme_index);
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, "Obstacle Palette:", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 180, 1);
        if (nk_group_begin(ctx, "TunnelObstacles", NK_WINDOW_BORDER)) {
            nk_layout_row_dynamic(ctx, 44, 1);
            for (int i = 0; i < ocount; ++i) {
                const TunnelObstaclePreset *p = editor_tunnel_obstacle_at(view->theme_index, i);
                if (!p) continue;
                int sel = (view->tunnel_obstacle_idx == i);
                SDL_Texture *icon =
                    (i < view->tunnel_obs_preview_count) ? view->tunnel_obs_previews[i] : NULL;
                if (icon ? nk_selectable_image_label(ctx, nk_image_ptr(icon), p->label, NK_TEXT_LEFT, &sel)
                         : nk_selectable_label(ctx, p->label, NK_TEXT_LEFT, &sel))
                    editor_set_tunnel_obstacle(ed, i);
            }
            nk_group_end(ctx);
        }
    } else if (view->tunnel_tool == TUNNEL_TOOL_ENEMY) {
        int ecount = editor_tunnel_enemy_preset_count(view->theme_index);
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, "Tunnel Enemies (theme-matched):", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 46, 1);
        for (int i = 0; i < ecount; ++i) {
            const TunnelEnemyPreset *p = editor_tunnel_enemy_preset_at(view->theme_index, i);
            if (!p) continue;
            char lbl[128];
            if (i < view->tunnel_enemy_count && view->tunnel_enemy_models[i][0])
                snprintf(lbl, sizeof(lbl), "%s (%s)", p->label, view->tunnel_enemy_models[i]);
            else
                snprintf(lbl, sizeof(lbl), "%s", p->label);
            int sel = (view->tunnel_enemy_idx == i);
            SDL_Texture *img = (i < view->tunnel_enemy_count) ? view->tunnel_enemy_images[i] : NULL;
            if (img ? nk_selectable_image_label(ctx, nk_image_ptr(img), lbl, NK_TEXT_LEFT, &sel)
                    : nk_selectable_label(ctx, lbl, NK_TEXT_LEFT, &sel))
                editor_set_tunnel_enemy(ed, i);
        }
    }

    nk_layout_row_dynamic(ctx, 18, 1);
    if (view->tunnel_tool == TUNNEL_TOOL_TEXTURE)
        nk_label(ctx, "LMB/drag: Paint element texture group", NK_TEXT_LEFT);
    else if (view->tunnel_tool == TUNNEL_TOOL_OBSTACLE)
        nk_label(ctx, "LMB: Place obstacle | RMB: Remove", NK_TEXT_LEFT);
    else if (view->tunnel_tool == TUNNEL_TOOL_ENEMY)
        nk_label(ctx, "LMB: Place | Shift+drag: Y | RMB: Remove", NK_TEXT_LEFT);
    else {
        nk_label(ctx, (view->gamepad_active ? "Hold A: Move IN, OUT or line" : "Drag IN, OUT or the tunnel line"), NK_TEXT_LEFT);
        nk_label(ctx, (view->gamepad_active ? "Hold LB + A: Adjust depth" : "Shift + drag inside for depth"), NK_TEXT_LEFT);
        nk_label(ctx, (view->gamepad_active ? "B: Remove item, pin or chamber" : "Right-click removes item, pin or chamber"), NK_TEXT_LEFT);
    }
    nk_label(ctx, (view->gamepad_active ? "D-pad up/down: Zoom | RS: Pan" : "Wheel zooms, arrows pan"), NK_TEXT_LEFT);
    if (q->native) nk_label(ctx, "Editing replaces native geometry", NK_TEXT_LEFT);
    if (!editor_tunnels_valid(view))
        nk_label_colored(ctx, "Check red walls and links", NK_TEXT_LEFT, nk_rgb(255, 85, 75));
    if (view->anchor < 0 || view->anchor >= q->count) return;
    const EdAnchor *a = q->pins + view->anchor;
    snprintf(text, sizeof text, "X %.1f   Z %.1f   Depth %.0f", a->x, a->z, -a->y);
    nk_label(ctx, text, NK_TEXT_LEFT);
    if (!a->cave) return;
    int walls_closed = a->walls_closed;
    int wall_group = a->wall_group;
    int floor_group = a->floor_group;
    int entity = a->entity;
    int max_grp = SDL_max(0, editor_tunnel_group_count(view) - 1);
    nk_checkbox_label(ctx, "Walls closed", &walls_closed);
    nk_layout_row_dynamic(ctx, 24, 1);
    nk_property_int(ctx, "Wall group", 0, &wall_group, max_grp, 1, 1);
    nk_property_int(ctx, "Floor group", 0, &floor_group, max_grp, 1, 1);
    nk_label(ctx, "Chamber center", NK_TEXT_LEFT);
    if (nk_option_label(ctx, "Empty", entity < 0)) entity = -1;
    {
        int ecount = editor_tunnel_enemy_preset_count(view->theme_index);
        for (int i = 0; i < ecount; ++i) {
            const TunnelEnemyPreset *p = editor_tunnel_enemy_preset_at(view->theme_index, i);
            if (p && nk_option_label(ctx, p->label, entity == p->def_index)) entity = p->def_index;
        }
    }
    editor_update_cave_anchor(ed, walls_closed, wall_group, floor_group, entity);
}
