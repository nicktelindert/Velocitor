#include "model.h"
#include "editor_internal.h"

void clear_mission_waypoints(TvMission *m)
{
    if (!m) return;
    for (size_t i = 0; i < m->waypoint_count; ++i) free(m->waypoints[i].target_ids);
    free(m->waypoints);
    m->waypoints = NULL;
    m->waypoint_count = 0;
}

int is_dun_model(const char *model_name)
{
    return model_name && SDL_strcasecmp(model_name, "JUMP-PNT.BIN") == 0;
}

int add_waypoint(TvMission *m, int type, double mx, double my, double mz, const char *desc,
                 int32_t target_obj_id)
{
    size_t insert_pos;
    if (!m) return 0;
    size_t existing_dun = 0;
    if (type == 3) {
        for (size_t i = 0; i < m->waypoint_count; ++i)
            if (m->waypoints[i].type == 3) ++existing_dun;
    }
    /* Enforce hard 25-waypoint limit; never silently drop or truncate entries. */
    if (m->waypoint_count - existing_dun >= EDITOR_MAX_WAYPOINTS) return 0;
    if (type == 3 && existing_dun > 0) {
        /* A DUN is always the unique mission endpoint at the end of the route. */
        for (size_t i = 0; i < m->waypoint_count;) {
            if (m->waypoints[i].type == 3) {
                free(m->waypoints[i].target_ids);
                if (i + 1 < m->waypoint_count)
                    memmove(&m->waypoints[i], &m->waypoints[i + 1],
                            (m->waypoint_count - i - 1) * sizeof(m->waypoints[0]));
                --m->waypoint_count;
            } else {
                ++i;
            }
        }
    }
    TvWaypoint *grown = realloc(m->waypoints, (m->waypoint_count + 1) * sizeof(*grown));
    if (!grown) return 0;
    m->waypoints = grown;
    insert_pos = m->waypoint_count++;
    if (type != 3) {
        /* Keep any existing DUN (type 3) at the very end of the mission route. */
        while (insert_pos > 0 && m->waypoints[insert_pos - 1].type == 3) {
            m->waypoints[insert_pos] = m->waypoints[insert_pos - 1];
            --insert_pos;
        }
    }
    TvWaypoint *w = &m->waypoints[insert_pos];
    memset(w, 0, sizeof(*w));
    w->type = type;
    w->x = (int32_t)(mx * 1048576.0);
    w->y = (int32_t)(my * 1048576.0);
    w->z = (int32_t)(mz * 1048576.0);
    SDL_strlcpy(w->description, desc ? desc : "WAYPOINT", sizeof(w->description));
    if (type == 0 && target_obj_id >= 0) {
        w->target_ids = malloc(sizeof(*w->target_ids));
        if (!w->target_ids) return 0;
        w->target_ids[0] = target_obj_id;
        w->target_count = 1;
    }
    return 1;
}

void remove_waypoint_at(TvMission *m, size_t idx)
{
    if (!m || idx >= m->waypoint_count) return;
    free(m->waypoints[idx].target_ids);
    if (idx + 1 < m->waypoint_count)
        memmove(&m->waypoints[idx], &m->waypoints[idx + 1],
                (m->waypoint_count - idx - 1) * sizeof(m->waypoints[0]));
    --m->waypoint_count;
}

void remove_object_from_mission(TvMission *m, int32_t obj_id)
{
    if (!m) return;
    for (size_t i = 0; i < m->waypoint_count;) {
        TvWaypoint *w = &m->waypoints[i];
        if (w->type == 5) {
            if (w->boss_id == obj_id) {
                remove_waypoint_at(m, i);
                continue;
            }
            if (w->boss_id > obj_id) --w->boss_id;
        }
        if (w->type == 0 || w->type == 5) {
            for (size_t j = 0; j < w->target_count;) {
                if (w->target_ids[j] == obj_id) {
                    if (j + 1 < w->target_count)
                        memmove(&w->target_ids[j], &w->target_ids[j + 1],
                                (w->target_count - j - 1) * sizeof(w->target_ids[0]));
                    --w->target_count;
                } else {
                    if (w->target_ids[j] > obj_id) --w->target_ids[j];
                    ++j;
                }
            }
            if (w->type == 0 && w->target_count == 0) {
                remove_waypoint_at(m, i);
                continue;
            }
        }
        ++i;
    }
}

int object_is_target(const TvMission *m, int32_t obj_id)
{
    if (!m) return 0;
    for (size_t i = 0; i < m->waypoint_count; ++i) {
        const TvWaypoint *w = &m->waypoints[i];
        if (w->type == 0 || w->type == 5) {
            for (size_t j = 0; j < w->target_count; ++j)
                if (w->target_ids[j] == obj_id) return 1;
        }
    }
    return 0;
}

static int is_enemy_logic(int32_t logic)
{
    return logic == 1 || logic == 2 || logic == 3 || logic == 4 || logic == 6 || logic == 7 || logic == 8 ||
           logic == 10 || logic == 11 || logic == 12 || logic == 13 || logic == 14 || logic == 17 ||
           logic == 19 || logic == 22 || logic == 25 || logic == 29 || logic == 32 || logic == 35 ||
           logic == 38 || logic == 39;
}

int is_flying_enemy_logic(int32_t logic)
{
    return logic == 2 || logic == 4 || logic == 7 || logic == 14 || logic == 15 || logic == 17 ||
           logic == 19 || logic == 29 || logic == 32;
}

int is_boss_definition(const TvObjectDefinition *def)
{
    static const char *const kBossModels[] = { "ARCANI.BIN", "LAVAKNG.BIN",  "DBOSS.BIN",  "MOTHER.BIN",
                                               "ALIENB.BIN", "NAVICOMP.BIN", "HITZO1.BIN", "CGNOMFAC.BIN",
                                               "CBOSS.BIN",  "MINBOSS.BIN",  "CRITR.BIN",  "SPI.BIN" };
    if (!def) return 0;
    if (def->logic == 27 || def->logic == 28 || def->logic == 30 || def->logic == 31 || def->logic == 34)
        return 1;
    for (size_t i = 0; i < SDL_arraysize(kBossModels); ++i) {
        if (SDL_strcasecmp(def->model, kBossModels[i]) == 0) return 1;
    }
    return 0;
}

static int is_prop_definition(const TvObjectDefinition *def)
{
    static const char *const kPropModels[] = { "FIRSMALL.BIN", "FIRLARGE.BIN", "SKULL.BIN",   "VOLTOW.BIN",
                                               "VOLLY.BIN",    "COM.BIN",      "SUP1.BIN",    "TO.BIN",
                                               "CANN.BIN",     "STROID.BIN",   "STROID2.BIN", "CUBE.BIN" };
    if (!def) return 0;
    if (def->logic == 18 || def->logic == 23 || def->logic == 33) return 1;
    if (SDL_strncasecmp(def->model, "VOLROC", 6) == 0 || SDL_strncasecmp(def->model, "PBASE", 5) == 0)
        return 1;
    for (size_t i = 0; i < SDL_arraysize(kPropModels); ++i) {
        if (SDL_strcasecmp(def->model, kPropModels[i]) == 0) return 1;
    }
    return 0;
}

static int is_powerup_definition(const TvObjectDefinition *def)
{
    if (!def) return 0;
    return SDL_strcasecmp(def->model, "BUNKER.BIN") == 0 || (def->logic == 9 && def->attributes[2] >= 100);
}

static int is_theme_standard_target(int theme, const TvObjectDefinition *def)
{
    if (!def || is_dun_model(def->model) || is_boss_definition(def) || is_prop_definition(def) ||
        is_powerup_definition(def))
        return 0;
    switch (theme) {
    case 0: /* Arctic */
        return SDL_strcasecmp(def->model, "COMMLOWA.BIN") == 0 ||
               SDL_strcasecmp(def->model, "ICEBASEE.BIN") == 0;
    case 1: /* Lava */
        return SDL_strcasecmp(def->model, "LAVOH.BIN") == 0 ||
               SDL_strcasecmp(def->model, "VOLTOWR.BIN") == 0 ||
               SDL_strcasecmp(def->model, "REFINE.BIN") == 0;
    case 2: /* Desert */
        return (SDL_strcasecmp(def->model, "HELICOPT.BIN") == 0 && def->logic == 15);
    case 3: /* Canyon */
        return SDL_strcasecmp(def->model, "FILD.BIN") == 0;
    case 4: /* Alien */
        return SDL_strcasecmp(def->model, "DISHGUN2.BIN") == 0 ||
               SDL_strcasecmp(def->model, "DISHGUN.BIN") == 0;
    case 5: /* Asteroid */
        return SDL_strcasecmp(def->model, "ASSTWR.BIN") == 0;
    default:
        return 0;
    }
}

EntityCategory classify_definition(const TvObjectDefinition *def)
{
    if (!def) return ENT_CAT_TARGETS;
    if (SDL_strcasecmp(def->model, "FILD.BIN") == 0) return ENT_CAT_TARGETS;
    if (is_powerup_definition(def)) return ENT_CAT_POWERUPS;
    if (is_prop_definition(def)) return ENT_CAT_PROPS;
    if (is_enemy_logic(def->logic)) return ENT_CAT_ENEMIES;
    return ENT_CAT_TARGETS;
}

int append_object_at(TvObjects *objs, TvTerrain *terrain, size_t def_idx, double wx, double wz)
{
    TvObject *grown, *obj;
    double h;
    if (!objs || !terrain || def_idx >= objs->definition_count) return -1;
    wx = SDL_clamp(wx, 0, 255.999);
    wz = SDL_clamp(wz, 0, 255.999);
    int32_t logic = objs->definitions[def_idx].logic;
    if (!is_enemy_logic(logic) || logic == 1 || logic == 3) flatten_ground_under(terrain, wx, wz, 1);
    grown = realloc(objs->objects, (objs->object_count + 1) * sizeof(*grown));
    if (!grown) return -1;
    objs->objects = grown;
    size_t obj_idx = objs->object_count++;
    obj = &objs->objects[obj_idx];
    memset(obj, 0, sizeof(*obj));
    obj->definition = (uint32_t)def_idx;
    obj->x = (int32_t)(wx * 1048576.0);
    obj->z = (int32_t)(wz * 1048576.0);
    h = tv_terrain_height(terrain, wx, wz);
    obj->y = (int32_t)(h * 1048576.0);
    obj->strength = obj->initial_strength = 40;
    return (int)obj_idx;
}

void place_entity_at(TvEditor *ed, int tx, int tz)
{
    int obj_idx;
    int target_rejected = 0;
    if (!ed || !ed->objects || ed->selected_def < 0 ||
        (size_t)ed->selected_def >= ed->objects->definition_count ||
        is_dun_model(ed->objects->definitions[ed->selected_def].model))
        return;
    obj_idx = append_object_at(ed->objects, ed->terrain, (size_t)ed->selected_def, tx + 0.5, tz + 0.5);
    if (obj_idx < 0) return;
    int32_t logic = ed->objects->definitions[ed->selected_def].logic;
    if (!is_enemy_logic(logic) || logic == 1 || logic == 3) {
        editor_mark_terrain_dirty(ed);
        sync_terrain_gpu(ed);
    }
    if (ed->auto_target && ed->mission) {
        const TvObjectDefinition *def = &ed->objects->definitions[ed->selected_def];
        if (classify_definition(def) == ENT_CAT_TARGETS) {
            double h = tv_terrain_height(ed->terrain, tx + 0.5, tz + 0.5);
            if (!add_waypoint(ed->mission, 0, tx + 0.5, h, tz + 0.5,
                              def->description[0] ? def->description : def->model, (int32_t)obj_idx))
                target_rejected = 1;
        }
    }
    {
        char msg[96];
        editor_mark_entities_dirty(ed);
        push_undo(ed);
        if (target_rejected)
            snprintf(msg, sizeof(msg), "Waypoint limit (%d) reached; placed %s without target",
                     EDITOR_MAX_WAYPOINTS, ed->objects->definitions[ed->selected_def].model);
        else
            snprintf(msg, sizeof(msg), "Placed %s (%zu total)",
                     ed->objects->definitions[ed->selected_def].model, ed->objects->object_count);
        set_status(ed, msg);
    }
}

/* Flight starts half a tile above the ground. Try nearby headings on the
   approach side of the first target, preferring a clear, level sightline. */
static void align_mission_start(TvEditor *ed, double approach)
{
    TvWaypoint *start = ed->mission->waypoints;
    if (ed->mission->waypoint_count < 2 || start->type != 6 || start[1].type != 0) return;
    double tx = tv_world_to_map(start[1].x), tz = tv_world_to_map(start[1].z);
    double target_y = tv_terrain_height(ed->terrain, tx, tz) + 0.25;
    double best = HUGE_VAL;
    /* Keep Desert's stationary helicopter within six seconds of normal flight. */
    const int desert = ed->theme_index == 2;
    const int max_distance = desert ? 3 : 8;
    const int min_distance = desert ? 3 : 4;
    for (int distance = max_distance; distance >= min_distance; --distance) {
        for (int i = -8; i <= 8; ++i) {
            double angle = approach + i * 0.15;
            double dx = distance * cos(angle), dz = distance * sin(angle);
            double x = tx - dx, z = tz - dz;
            double y = tv_terrain_height(ed->terrain, x, z) + 0.5;
            double score = fabs(y - target_y) + 0.05 * abs(i) + (max_distance - distance) * 0.5;
            for (int j = 1; j < 32; ++j) {
                double f = j / 32.0;
                double ground = tv_terrain_height(ed->terrain, x + f * dx, z + f * dz);
                double clearance = y + f * (target_y - y) - ground;
                if (clearance < 0.1) score += 100.0 * (0.1 - clearance);
            }
            if (score >= best) continue;
            best = score;
            start->x = (int32_t)(x * 1048576.0);
            start->y = (int32_t)(y * 1048576.0);
            start->z = (int32_t)(z * 1048576.0);
            start->yaw = (int32_t)lround(atan2(dx, dz) * (65536.0 / 6.283185307179586)) & 65535;
        }
    }
}

/* Nearby objects also flatten terrain. Finish the target pads last, then
   rebuild smoothing before sampling heights for the DEF and NAV files. */
void editor_finish_placements(TvEditor *ed)
{
    size_t count = ed->objects ? ed->objects->object_count : 0;
    for (size_t i = 0; i < count; ++i) {
        const TvObject *o = &ed->objects->objects[i];
        if (object_is_target(ed->mission, (int32_t)i))
            flatten_ground_under(ed->terrain, tv_world_to_map(o->x), tv_world_to_map(o->z), 2);
    }
    sync_terrain_gpu(ed);
    for (size_t i = 0; i < count; ++i) {
        TvObject *o = &ed->objects->objects[i];
        if (is_flying_enemy_logic(ed->objects->definitions[o->definition].logic) &&
            !object_is_target(ed->mission, (int32_t)i))
            continue;
        double h = tv_terrain_height(ed->terrain, tv_world_to_map(o->x), tv_world_to_map(o->z));
        o->y = (int32_t)(h * 1048576.0);
    }
    if (!ed->mission) return;
    for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
        TvWaypoint *w = &ed->mission->waypoints[i];
        if (w->type == 3 || w->type == 2) {
            double h = tv_terrain_height(ed->terrain, tv_world_to_map(w->x), tv_world_to_map(w->z));
            w->y = (int32_t)((h + (w->type == 3 ? 2.0 : 0.0)) * 1048576.0);
        }
        if (w->type != 0 || w->target_count != 1) continue;
        size_t id = (size_t)w->target_ids[0];
        if (id < count) w->y = ed->objects->objects[id].y;
    }
}

static double distance_from_start(const TvWaypoint *start, const TvWaypoint *target)
{
    return hypot((double)target->x - start->x, (double)target->z - start->z);
}

/* At this stage the route contains only START and the generated targets. */
static void sort_generated_targets(TvMission *mission)
{
    TvWaypoint *w = mission->waypoints;
    for (size_t i = 2; i < mission->waypoint_count; ++i) {
        TvWaypoint target = w[i];
        double distance = distance_from_start(w, &target);
        size_t j = i;
        while (j > 1 && distance_from_start(w, &w[j - 1]) > distance) {
            w[j] = w[j - 1];
            --j;
        }
        w[j] = target;
    }
}

static int clear_portal_site(const TvEditor *ed, double x, double z)
{
    for (size_t i = 0; i < ed->objects->object_count; ++i) {
        const TvObject *obj = &ed->objects->objects[i];
        double distance = hypot(tv_world_to_map(obj->x) - x, tv_world_to_map(obj->z) - z);
        if (distance < 2.5 || (distance < 5.5 && object_is_target(ed->mission, (int32_t)i))) return 0;
    }
    return 1;
}

static int link_sectors(TvEditor *ed, size_t next)
{
    TvMission *m = ed->mission;
    const TvWaypoint *from = &m->waypoints[next - 1], *to = &m->waypoints[next];
    double x = tv_world_to_map(from->x), z = tv_world_to_map(from->z);
    double dx = tv_world_to_map(to->x) - x, dz = tv_world_to_map(to->z) - z;
    double span = hypot(dx, dz);
    if (span < 4) return 0;
    /* Search both sides of the route independently so a guard near one
       mouth cannot force the entire tunnel far off course. */
    for (int i = 0; i <= 16; ++i) {
        double side = (i % 2 ? 1 : -1) * ((i + 1) / 2) / span;
        double ix = floor(x + 0.35 * dx - side * dz) + 0.5;
        double iz = floor(z + 0.35 * dz + side * dx) + 0.5;
        if (hypot(ix - x, iz - z) > 10 || !clear_portal_site(ed, ix, iz)) continue;
        for (int j = 0; j <= 16; ++j) {
            double other = (j % 2 ? 1 : -1) * ((j + 1) / 2) / span;
            double ox = floor(x + 0.65 * dx - other * dz) + 0.5;
            double oz = floor(z + 0.65 * dz + other * dx) + 0.5;
            double length = hypot(ox - ix, oz - iz);
            if (length < 4 || length > 10 || hypot(ox - x - dx, oz - z - dz) > 10 ||
                !clear_portal_site(ed, ox, oz)) continue;
            size_t end = m->waypoint_count;
            if (!editor_append_tunnel(ed, ix, iz, ox, oz)) return 0;
            /* Guide the player from the last exit into the final sector. Keep
               the final target adjacent to DUN for the mission-complete notice. */
            if (ed->tunnels.count == 2 &&
                !add_waypoint(m, 2, (ox + x + dx) / 2, 0, (oz + z + dz) / 2, "NAV", -1))
                return 0;
            TvWaypoint *w = m->waypoints;
            TvWaypoint crossing[3];
            size_t count = m->waypoint_count - end;
            memcpy(crossing, w + end, count * sizeof(*w));
            memmove(w + next + count, w + next, (end - next) * sizeof(*w));
            memcpy(w + next, crossing, count * sizeof(*w));
            return 1;
        }
    }
    return 0;
}

void generate_mission_route(TvEditor *ed)
{
    size_t tgt_defs[64], fallback_tgts[64], pwr_defs[64], air_defs[64], ground_defs[64], prop_defs[64];
    size_t n_tgt = 0, n_fb_tgt = 0, n_pwr = 0, n_air = 0, n_ground = 0, n_prop = 0;
    uint32_t s;
    double base_ang;
    int placed_tgt = 0, placed_pwr = 0, placed_enm = 0;
    if (!ed || !ed->terrain || !ed->objects || !ed->mission || ed->objects->definition_count == 0) return;

    for (size_t i = 0; i < ed->objects->definition_count; ++i) {
        const TvObjectDefinition *d = &ed->objects->definitions[i];
        if (is_dun_model(d->model) || is_boss_definition(d)) continue;
        if (SDL_strcasecmp(d->model, "CUBE.BIN") == 0) continue;
        if (is_theme_standard_target(ed->theme_index, d) && n_tgt < 64) {
            tgt_defs[n_tgt++] = i;
        }
        EntityCategory cat = classify_definition(d);
        if (cat == ENT_CAT_TARGETS && n_fb_tgt < 64)
            fallback_tgts[n_fb_tgt++] = i;
        else if (cat == ENT_CAT_POWERUPS && n_pwr < 64)
            pwr_defs[n_pwr++] = i;
        else if (cat == ENT_CAT_ENEMIES) {
            if (d->logic == 25) continue; /* Scripted missile launch prop, no attacks. */
            if (is_flying_enemy_logic(d->logic)) {
                if (n_air < 64) air_defs[n_air++] = i;
            } else if (n_ground < 64) {
                ground_defs[n_ground++] = i;
            }
        } else if (cat == ENT_CAT_PROPS && n_prop < 64)
            prop_defs[n_prop++] = i;
    }
    if (n_tgt == 0) {
        for (size_t i = 0; i < n_fb_tgt; ++i) tgt_defs[n_tgt++] = fallback_tgts[i];
    }
    if (n_tgt == 0 && n_ground) tgt_defs[n_tgt++] = ground_defs[0];
    if (n_tgt == 0 && n_air) tgt_defs[n_tgt++] = air_defs[0];
    if (n_tgt == 0) return;

    ed->objects->object_count = 0;
    clear_mission_waypoints(ed->mission);
    editor_clear_portals(ed);
    ed->placing_tunnel = 0;
    ed->placing_dun = 0;

    s = ++ed->gen_seed * 2654435761u + 4242u;
    base_ang = (double)(hash2i(1, 0, s) % 360) * 0.017453292519943295;
    add_waypoint(ed->mission, 6, 128.0, 0, 128.0, "START", -1);

    static const double radii[3] = { 8.0, 24.0, 40.0 };
    static const double ang_off[3] = { 0.0, 0.1, 0.38 };
    static const int sector_tgts[3] = { 1, 2, 2 };
    double last_x = 128.0, last_z = 128.0;

    for (int sec = 0; sec < 3; ++sec) {
        double a = base_ang + ang_off[sec];
        double cx = 128.0 + cos(a) * radii[sec];
        double cz = 128.0 + sin(a) * radii[sec];
        for (int t = 0; t < sector_tgts[sec]; ++t) {
            size_t def_i = tgt_defs[hash2i(sec, t + 10, s) % n_tgt];
            double tx = cx - t * 9.0 * sin(a);
            double tz = cz + t * 9.0 * cos(a);
            int oid = append_object_at(ed->objects, ed->terrain, def_i, tx, tz);
            if (oid >= 0) {
                const TvObjectDefinition *def = &ed->objects->definitions[def_i];
                if (add_waypoint(ed->mission, 0, tx, tv_terrain_height(ed->terrain, tx, tz), tz,
                                 def->description[0] ? def->description : def->model, (int32_t)oid))
                    ++placed_tgt;
            }
        }
        if (n_pwr > 0) {
            size_t pdef = pwr_defs[hash2i(sec, 20, s) % n_pwr];
            double px = cx + 7.0 * sin(a), pz = cz - 7.0 * cos(a);
            if (append_object_at(ed->objects, ed->terrain, pdef, px, pz) >= 0) ++placed_pwr;
        }
        if (n_air || n_ground) {
            /* Ground defenses behind each target, aircraft on both flanks. */
            static const double angles[] = { -0.55, 0.55, -1.65, 1.65 };
            int guards = sector_tgts[sec] * 4;
            int patrols = sec > 0 ? 2 : 0;
            for (int e = 0; e < guards + patrols; ++e) {
                int patrol = e >= guards;
                int flying = n_air && (patrol || e % 4 >= 2 || !n_ground);
                uint32_t pick = hash2i(sec, 30 + e, s);
                size_t edef = flying ? air_defs[pick % n_air] : ground_defs[pick % n_ground];
                double ex, ez;
                if (patrol) {
                    double heading = atan2(cz - last_z, cx - last_x);
                    double side = e == guards ? -1.5 : 1.5;
                    ex = (last_x + cx) * 0.5 - side * sin(heading);
                    ez = (last_z + cz) * 0.5 + side * cos(heading);
                } else {
                    double angle = a + angles[e % 4];
                    double offset = (e / 4) * 9.0;
                    ex = cx - offset * sin(a) + 3.3 * cos(angle);
                    ez = cz + offset * cos(a) + 3.3 * sin(angle);
                }
                int oid = append_object_at(ed->objects, ed->terrain, edef, ex, ez);
                if (oid >= 0) {
                    ed->objects->objects[oid].yaw = (int32_t)(hash2i(sec * 10 + e, 91, s) % 65536);
                    ++placed_enm;
                }
            }
        }
        if (n_prop > 0) {
            size_t rdef = prop_defs[hash2i(sec, 40, s) % n_prop];
            append_object_at(ed->objects, ed->terrain, rdef, cx + 12.0 * sin(a), cz - 12.0 * cos(a));
        }
        last_x = cx - (sector_tgts[sec] - 1) * 9.0 * sin(a);
        last_z = cz + (sector_tgts[sec] - 1) * 9.0 * cos(a);
    }

    if (n_pwr > 0) {
        for (int b = 0; b < 6; ++b) {
            double bx = 16.0 + (double)(hash2i(b, 200, s) % 224);
            double bz = 16.0 + (double)(hash2i(b, 201, s) % 224);
            if (hypot(bx - 128.0, bz - 128.0) < 48.0) continue;
            size_t pdef = pwr_defs[hash2i(b, 202, s) % n_pwr];
            if (append_object_at(ed->objects, ed->terrain, pdef, bx, bz) >= 0) ++placed_pwr;
        }
    }
    if (n_prop > 0) {
        for (int p = 0; p < 14; ++p) {
            double px = 12.0 + (double)(hash2i(p, 300, s) % 232);
            double pz = 12.0 + (double)(hash2i(p, 301, s) % 232);
            if (hypot(px - 128.0, pz - 128.0) < 48.0) continue;
            size_t rdef = prop_defs[hash2i(p, 302, s) % n_prop];
            append_object_at(ed->objects, ed->terrain, rdef, px, pz);
        }
    }

    TvMission *m = ed->mission;
    if (placed_tgt != 5 || m->waypoint_count != 6 || m->waypoints[0].type != 6) {
        editor_restore_snapshot(ed);
        set_status(ed, "Could not generate mission targets");
        return;
    }
    editor_finish_placements(ed);
    align_mission_start(ed, base_ang);
    sort_generated_targets(m);

    size_t next = 1;
    for (int sec = 0; sec < 2; ++sec) {
        next += sector_tgts[sec];
        if (!link_sectors(ed, next)) {
            editor_restore_snapshot(ed);
            set_status(ed, "Could not link mission sectors");
            return;
        }
        next += 2;
    }
    const TvWaypoint *last = &m->waypoints[m->waypoint_count - 1];
    last_x = tv_world_to_map(last->x);
    last_z = tv_world_to_map(last->z);
    double da = base_ang + ang_off[2];
    double dx = last_x + cos(da) * 7.0, dz = last_z + sin(da) * 7.0;
    flatten_ground_under(ed->terrain, dx, dz, 2);
    if (!add_waypoint(m, 3, dx, 0, dz, "DUN", -1)) {
        editor_restore_snapshot(ed);
        set_status(ed, "Could not finish mission route");
        return;
    }
    editor_finish_placements(ed);
    {
        char msg[96];
        editor_mark_terrain_dirty(ed);
        editor_mark_entities_dirty(ed);
        editor_mark_tunnels_dirty(ed);
        push_undo(ed);
        snprintf(msg, sizeof(msg), "Mission: %d targets, %d powerups, %d enemies, 2 tunnels + DUN", placed_tgt,
                 placed_pwr, placed_enm);
        set_status(ed, msg);
    }
}

void remove_entity_near(TvEditor *ed, double wx, double wz)
{
    int best = -1;
    double best_d2 = 2.5 * 2.5;
    if (!ed || !ed->objects || ed->objects->object_count == 0) return;
    for (size_t i = 0; i < ed->objects->object_count; ++i) {
        const TvObject *o = &ed->objects->objects[i];
        double dx = tv_world_to_map(o->x) - wx;
        double dz = tv_world_to_map(o->z) - wz;

        double d2 = dx * dx + dz * dz;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best = (int)i;
        }
    }
    if (best < 0) return;
    {
        const TvObjectDefinition *def = &ed->objects->definitions[ed->objects->objects[best].definition];
        char msg[64];
        snprintf(msg, sizeof(msg), "Removed %s", def->model);
        set_status(ed, msg);
    }
    if ((size_t)best + 1 < ed->objects->object_count) {
        memmove(&ed->objects->objects[best], &ed->objects->objects[best + 1],
                (ed->objects->object_count - (size_t)best - 1) * sizeof(ed->objects->objects[0]));
    }
    --ed->objects->object_count;
    remove_object_from_mission(ed->mission, best);
    editor_mark_entities_dirty(ed);
    push_undo(ed);
}

void editor_free_entities(TvEditor *ed)
{
    for (size_t i = 0; i < ed->entity_count; ++i)
        if (ed->entity_images[i]) SDL_DestroyTexture(ed->entity_images[i]);
    free(ed->entity_images);
    ed->entity_images = NULL;
    ed->entity_count = 0;
}

/* Project the model itself, including untextured props and animated meshes.
   A fixed three-quarter view keeps dissimilar models at a comparable scale. */
SDL_Texture *editor_model_thumbnail(SDL_Renderer *renderer, const TvModel *model)
{
    if (!model->vertex_count) return NULL;
    SDL_FPoint *v = calloc(model->vertex_count, sizeof(*v));
    if (!v) return NULL;
    float left = 1e30f, right = -1e30f, top = 1e30f, bottom = -1e30f;
    for (size_t i = 0; i < model->vertex_count; ++i) {
        TvModelVertex p = model->vertices[i];
        v[i].x = .8 * p.x - .6 * p.z;
        v[i].y = -.85 * p.y + .3 * p.x + .4 * p.z;
        left = fminf(left, v[i].x);
        right = fmaxf(right, v[i].x);
        top = fminf(top, v[i].y);
        bottom = fmaxf(bottom, v[i].y);
    }
    float scale = 56 / fmaxf(1, fmaxf(right - left, bottom - top));
    for (size_t i = 0; i < model->vertex_count; ++i) {
        v[i].x = 32 + (v[i].x - (left + right) * .5f) * scale;
        v[i].y = 32 + (v[i].y - (top + bottom) * .5f) * scale;
    }
    SDL_Surface *surface = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *r = surface ? SDL_CreateSoftwareRenderer(surface) : NULL;
    SDL_Texture *image = NULL;
    if (r) {
        SDL_SetRenderDrawColor(r, 18, 27, 38, 255);
        SDL_RenderClear(r);
        SDL_SetRenderDrawColor(r, 123, 212, 226, 255);
        for (size_t i = 0; i < model->face_count; ++i) {
            const TvModelFace *f = &model->faces[i];
            for (size_t j = 0; j < f->corner_count; ++j) {
                unsigned a = f->corners[j].vertex, b = f->corners[(j + 1) % f->corner_count].vertex;
                if (a < model->vertex_count && b < model->vertex_count)
                    SDL_RenderLine(r, v[a].x, v[a].y, v[b].x, v[b].y);
            }
        }
        SDL_DestroyRenderer(r);
        image = SDL_CreateTextureFromSurface(renderer, surface);
    }
    SDL_DestroySurface(surface);
    free(v);
    return image;
}

void editor_entity_previews(TvEditor *ed)
{
    editor_free_entities(ed);
    TvPod pod = { 0 };
    if (!ed->renderer || !ed->objects || !tv_pod_read(ed->pod_path, &pod)) return;
    ed->entity_images = calloc(ed->objects->definition_count, sizeof(*ed->entity_images));
    if (ed->entity_images) {
        ed->entity_count = ed->objects->definition_count;
        for (size_t i = 0; i < ed->entity_count; ++i) {
            TvModel model = { 0 };
            const TvObjectDefinition *def = &ed->objects->definitions[i];
            if (is_dun_model(def->model) || is_boss_definition(def) ||
                !SDL_strcasecmp(def->model, "CUBE.BIN"))
                continue;
            if (tv_model_load(ed->pod_path, &pod, def->model, &model))
                ed->entity_images[i] = editor_model_thumbnail(ed->renderer, &model);
            tv_model_free(&model);
        }
    }
    tv_pod_free(&pod);
}

void editor_remove_route(TvEditor *ed, size_t index)
{
    TvMission *m = ed->mission;
    if (index >= m->waypoint_count || m->waypoints[index].type == 6) return;
    int type = m->waypoints[index].type;
    if (type == 1 || type == 4) {
        size_t ordinal = 0, in = 0, out = 0;
        for (size_t i = 0; i < index; ++i) ordinal += m->waypoints[i].type == type;
        if (ordinal >= ed->tunnels.count) return;
        for (size_t i = 0; i < m->waypoint_count;) {
            int t = m->waypoints[i].type;
            if ((t == 1 && in++ == ordinal) || (t == 4 && out++ == ordinal))
                remove_waypoint_at(m, i);
            else
                ++i;
        }
        TvTunnelPortal *p = ed->tunnels.portals + ordinal;
        editor_unstamp_portals(ed,ordinal);
        size_t remaining = --ed->tunnels.count - ordinal;
        memmove(p, p + 1, remaining * sizeof(*p));
        memmove(ed->paths + ordinal, ed->paths + ordinal + 1, remaining * sizeof(EdPath));
        ed->path_index = 0;
        editor_mark_tunnels_dirty(ed);
        sync_terrain_gpu(ed);
    } else
        remove_waypoint_at(m, index);
    editor_mark_entities_dirty(ed);
    push_undo(ed);
}

void editor_remove_last(TvEditor *ed)
{
    if (!ed || !ed->objects || ed->objects->object_count == 0) return;
    int32_t removed = (int32_t)(--ed->objects->object_count);
    remove_object_from_mission(ed->mission, removed);
    editor_mark_entities_dirty(ed);
    push_undo(ed);
    set_status(ed, "Removed last entity");
}

void editor_clear_entities(TvEditor *ed)
{
    editor_clear_portals(ed);
    sync_terrain_gpu(ed);
    ed->objects->object_count = 0;
    if (ed->mission) {
        clear_mission_waypoints(ed->mission);
        add_waypoint(ed->mission, 6, ed->camera.x, ed->camera.y, ed->camera.z, "START", -1);
    }
    editor_mark_entities_dirty(ed);
    editor_mark_tunnels_dirty(ed);
    push_undo(ed);
    set_status(ed, "Cleared all entities");
}

void editor_set_spawn(TvEditor *ed)
{
    if (ed->mission->waypoint_count > 0 && ed->mission->waypoints[0].type == 6) {
        ed->mission->waypoints[0].x = (int32_t)(ed->camera.x * 1048576.0);
        ed->mission->waypoints[0].y = (int32_t)(ed->camera.y * 1048576.0);
        ed->mission->waypoints[0].z = (int32_t)(ed->camera.z * 1048576.0);
    } else if (!add_waypoint(ed->mission, 6, ed->camera.x, ed->camera.y, ed->camera.z, "START", -1)) {
        set_status(ed, "Waypoint limit (25) reached");
        return;
    }
    if (ed->mission->waypoint_count) ed->mission->waypoints[0].yaw = ed->turns * 16384;
    editor_mark_entities_dirty(ed);
    push_undo(ed);
    set_status(ed, "Spawn set to camera");
}

void editor_add_nav(TvEditor *ed)
{
    double px = ed->has_hit ? ed->hit_tx + 0.5 : ed->camera.x;
    double pz = ed->has_hit ? ed->hit_tz + 0.5 : ed->camera.z;
    if (!add_waypoint(ed->mission, 2, px, tv_terrain_height(ed->terrain, px, pz), pz, "NAV", -1)) {
        set_status(ed, "Waypoint limit (25) reached");
        return;
    }
    editor_mark_entities_dirty(ed);
    push_undo(ed);
    set_status(ed, "Added nav checkpoint");
}

void editor_promote(TvEditor *ed, size_t i)
{
    if (!ed || !ed->objects || !ed->mission || i >= ed->objects->object_count) return;
    const TvObject *o = ed->objects->objects + i;
    const TvObjectDefinition *d = ed->objects->definitions + o->definition;
    double ox = tv_world_to_map(o->x), oz = tv_world_to_map(o->z);
    if (!add_waypoint(ed->mission, 0, ox, tv_terrain_height(ed->terrain, ox, oz), oz,
                      d->description[0] ? d->description : d->model, (int32_t)i)) {
        set_status(ed, "Waypoint limit (25) reached");
        return;
    }
    editor_mark_entities_dirty(ed);
    push_undo(ed);
    set_status(ed, "Added mission target");
}
