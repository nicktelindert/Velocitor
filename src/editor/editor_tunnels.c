#include "editor_internal.h"

static void paint_tunnel_tile(TvEditor *ed, int tx, int tz, const char *mouth_name)
{
    int tex_idx = find_texture_index(ed->terrain, mouth_name);
    if (tex_idx < 0) {
        for (size_t i = 0; i < ed->terrain->texture_count; ++i) {
            if (is_tunnel_mouth_texture(ed->terrain->texture_names[i])) {
                tex_idx = (int)i;
                break;
            }
        }
    }
    if (tex_idx >= 0 && (unsigned)tx < 256 && (unsigned)tz < 256)
        ed->terrain->tiles[tz * 256 + tx] = (unsigned char)tex_idx;
}

static int anchor_tile(const EdAnchor *a) { return (int)a->z * TV_TERRAIN_SIZE + (int)a->x; }

static void stamp_endpoint(TvEditor *ed, size_t index, int out)
{
    EdPath *path = ed->paths + index;
    const TvTunnelPortal *portal = ed->tunnels.portals + index;
    const EdAnchor *a = &path->pins[out ? path->count - 1 : 0];
    path->underlay[out] = ed->terrain->tiles[anchor_tile(a)];
    paint_tunnel_tile(ed, (int)a->x, (int)a->z, out ? portal->exit_mouth : portal->entrance_mouth);
}

void editor_stamp_portals(TvEditor *ed, size_t index)
{
    stamp_endpoint(ed, index, 0);
    stamp_endpoint(ed, index, 1);
}

void editor_unstamp_portals(TvEditor *ed, size_t index)
{
    const EdPath *q = ed->paths + index;
    ed->terrain->tiles[anchor_tile(q->pins)] = q->underlay[0];
    ed->terrain->tiles[anchor_tile(q->pins + q->count - 1)] = q->underlay[1];
}

void apply_theme_to_portal(const TvEditor *ed, TvTunnelPortal *p)
{
    int idx =
        (ed && ed->theme_index >= 0 && ed->theme_index < (int)SDL_arraysize(kThemes)) ? ed->theme_index : 0;
    const ThemePreset *th = &kThemes[idx];
    if (!p) return;
    SDL_strlcpy(p->level, th->tunnel_level, sizeof(p->level));
    SDL_strlcpy(p->entrance_texture, "DBROWN.RAW", sizeof(p->entrance_texture));
    SDL_strlcpy(p->entrance_mouth, th->mouth_tex, sizeof(p->entrance_mouth));
    SDL_strlcpy(p->exit_texture, "DBROWN.RAW", sizeof(p->exit_texture));
    SDL_strlcpy(p->exit_mouth, th->mouth_tex, sizeof(p->exit_mouth));
    p->entrance_mode = 1;
    p->exit_mode = 1;
    p->cave_flag = 0;
}

static void init_path(EdPath *q, const TvTunnelPortal *p, const char *ref)
{
    *q = (EdPath){ .count = 2 };
    q->pins[0] = (EdAnchor){ .x = tv_world_to_map(p->entrance[0]),
                             .z = tv_world_to_map(p->entrance[2]),
                             .entity = -1 };
    q->pins[1] =
        (EdAnchor){ .x = tv_world_to_map(p->exit[0]), .z = tv_world_to_map(p->exit[2]), .entity = -1 };
    SDL_strlcpy(q->reference, ref, sizeof(q->reference));
}

int editor_append_tunnel(TvEditor *ed, double in_x, double in_z, double out_x, double out_z)
{
    TvTunnelPortal *grown;
    TvTunnelPortal *p;
    if (!ed || !ed->mission) return 0;
    double distance = hypot(in_x - out_x, in_z - out_z);
    if (distance < 4 || distance > EDITOR_SEGMENTS || in_x < 0 || in_x >= 256 || in_z < 0 || in_z >= 256 ||
        out_x < 0 || out_x >= 256 || out_z < 0 || out_z >= 256)
        return 0;
    EdPath *paths = realloc(ed->paths, (ed->tunnels.count + 1) * sizeof(*paths));
    if (!paths) return 0;
    ed->paths = paths;
    grown = realloc(ed->tunnels.portals, (ed->tunnels.count + 1) * sizeof(*grown));
    if (!grown) return 0;
    ed->tunnels.portals = grown;
    flatten_ground_under(ed->terrain, in_x, in_z, 1);
    flatten_ground_under(ed->terrain, out_x, out_z, 1);
    /* Both pads are flat, but the smoothed height cache is still stale. */
    double in_y = ed->terrain->heights[(int)in_z * TV_TERRAIN_SIZE + (int)in_x] / 32.0;
    double out_y = ed->terrain->heights[(int)out_z * TV_TERRAIN_SIZE + (int)out_x] / 32.0;
    ed->path_index = (int)ed->tunnels.count;
    p = &ed->tunnels.portals[ed->tunnels.count++];
    memset(p, 0, sizeof(*p));
    apply_theme_to_portal(ed, p);

    p->entrance[0] = (int32_t)(in_x * 1048576.0);
    p->entrance[1] = (int32_t)(in_y * 1048576.0);
    p->entrance[2] = (int32_t)(in_z * 1048576.0);
    p->exit[0] = (int32_t)(out_x * 1048576.0);
    p->exit[1] = (int32_t)(out_y * 1048576.0);
    p->exit[2] = (int32_t)(out_z * 1048576.0);

    init_path(&ed->paths[ed->path_index], p, p->level);
    if (!add_waypoint(ed->mission, 1, in_x, in_y, in_z, "TUNNEL IN", -1) ||
        !add_waypoint(ed->mission, 4, out_x, out_y, out_z, "TUNNEL OUT", -1)) {
        return 0;
    }
    for (size_t i = ed->mission->waypoint_count; i-- > 0;) {
        TvWaypoint *win = &ed->mission->waypoints[i];
        if (win->type != 1) continue;
        SDL_strlcpy(win->destination, p->level, sizeof(win->destination));
        break;
    }
    editor_stamp_portals(ed, ed->path_index);
    return 1;
}

int add_linked_tunnel(TvEditor *ed, double in_x, double in_y, double in_z, double out_x, double out_y,
                      double out_z)
{
    (void)in_y;
    (void)out_y;
    if (!ed) return 0;
    size_t before = ed->tunnels.count;
    if (!editor_append_tunnel(ed, in_x, in_z, out_x, out_z)) {
        if (ed->tunnels.count != before) editor_restore_snapshot(ed);
        return 0;
    }
    sync_terrain_gpu(ed);
    push_undo(ed);
    return 1;
}

void editor_clear_portals(TvEditor *ed)
{
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        editor_unstamp_portals(ed, i);
    }
    editor_tunnels_clear(ed);
}

void editor_tunnels_clear(TvEditor *ed)
{
    tv_tunnel_portals_free(&ed->tunnels);
    free(ed->paths);
    ed->paths = NULL;
    ed->path_index = ed->dragging = 0;
    ed->anchor = -1;
}

int editor_steps(const EdAnchor *a, const EdAnchor *b) { return (int)round(hypot(a->x - b->x, a->z - b->z)); }

/* An ordered chain has no detached edges. Check both ends, clearance for the
   chamber transitions, grade and bend at each interior pin. */
static int path_length(const EdPath *q, const TvTunnelPortal *p)
{
    if (!q || q->count < 2 || q->count > EDITOR_ANCHORS) return 0;
    const EdAnchor *first = q->pins, *last = first + q->count - 1;
    if (first->x != tv_world_to_map(p->entrance[0]) || first->z != tv_world_to_map(p->entrance[2]) ||
        last->x != tv_world_to_map(p->exit[0]) || last->z != tv_world_to_map(p->exit[2]) || first->cave ||
        last->cave || first->y || last->y)
        return 0;
    /* Wide, shallow Alien corridors need gentler turns and transitions. */
    if (q->native && q->count == 2) return 1;
    int wide = !SDL_strcasecmp(q->reference, "ALIEN-T1.LVL");
    double max_grade = wide ? 1.0 / 3 : 0.5;
    double min_cos = wide ? 0.5 : 0;
    int total = 0;
    for (const EdAnchor *a = first; a <= last; ++a) {
        if (!(a->x >= 0 && a->x < 256 && a->z >= 0 && a->z < 256 && a->y >= -32 && a->y <= 0)) return 0;
        if (a == first) continue;
        const EdAnchor *b = a - 1;
        int n = editor_steps(a, b);
        if (!n || fabs(a->y - b->y) > n * max_grade) return 0;
        if (a->cave) {
            /* Room portals are two separate pins, one grid step on each
               side. They move with the room, never with adjoining links. */
            if (a - first < 2 || last - a < 2 || n != 1 || editor_steps(a, a + 1) != 1 || b->cave ||
                a[1].cave || a[-2].cave || a[2].cave || b->y != a->y || a[1].y != a->y ||
                b->x + a[1].x != 2 * a->x || b->z + a[1].z != 2 * a->z)
                return 0;
        }
        if (a != last) {
            double dot = (a->x - b->x) * (a[1].x - a->x) + (a->z - b->z) * (a[1].z - a->z);
            if (dot < min_cos * hypot(a->x - b->x, a->z - b->z) * hypot(a[1].x - a->x, a[1].z - a->z))
                return 0;
        }
        total += n;
    }
    return total >= 4 && total <= EDITOR_SEGMENTS ? total : 0;
}

int editor_tunnels_valid(const TvEditor *ed)
{
    if (ed->tunnels.count && (!ed->paths || !ed->tunnels.portals)) return 0;
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        const EdPath *q = &ed->paths[i];
        if (!path_length(q, &ed->tunnels.portals[i])) return 0;
        for (int j = 0; j < q->count; ++j)
            if (q->pins[j].cave && !q->pins[j].walls_closed) return 0;
    }
    return 1;
}

void tv_editor_bind_tunnels(TvEditor *ed, const TvTunnelPortals *portals)
{
    editor_tunnels_clear(ed);
    if (!portals || !portals->count) return;
    ed->paths = calloc(portals->count, sizeof(EdPath));
    ed->tunnels.portals = calloc(portals->count, sizeof(TvTunnelPortal));
    if (!ed->paths || !ed->tunnels.portals) {
        editor_tunnels_clear(ed);
        return;
    }
    memcpy(ed->tunnels.portals, portals->portals, portals->count * sizeof(TvTunnelPortal));
    ed->tunnels.count = portals->count;
    for (size_t i = 0; i < portals->count; ++i) {
        const TvTunnelPortal *p = portals->portals + i;
        EdPath *q = ed->paths + i;
        init_path(q, p, kThemes[ed->theme_index].tunnel_level);
        q->native = 1;
        char name[64];
        snprintf(name, sizeof name, "DATA\\%.*s.TNL", (int)strcspn(p->level, "."), p->level);
        char *data = (char *)editor_read_resource(ed->pod_path, name, NULL);
        char *line = data ? strstr(data, ";EDPATH ") : NULL;
        EdPath saved = { 0 };
        unsigned in_tile = 0, out_tile = 0;
        if (line && sscanf(line, ";EDPATH %d %u %u", &saved.count, &in_tile, &out_tile) >= 1 &&
            saved.count >= 2 && saved.count <= EDITOR_ANCHORS) {
            int j;
            for (j = 0; j < saved.count; ++j) {
                EdAnchor *a = &saved.pins[j];
                line = strstr(line + 1, ";PIN ");
                if (!line ||
                    sscanf(line, ";PIN %lf %lf %lf %d %d %d %d %d", &a->x, &a->y, &a->z, &a->cave,
                           &a->walls_closed, &a->wall_group, &a->floor_group, &a->entity) != 8 ||
                    (unsigned)a->wall_group > 2 || (unsigned)a->floor_group > 2 || a->entity < -1 ||
                    a->entity > 1)
                    break;
            }
            if (j == saved.count && path_length(&saved, p)) {
                if (in_tile < ed->terrain->texture_count) saved.underlay[0] = in_tile;
                if (out_tile < ed->terrain->texture_count) saved.underlay[1] = out_tile;
                SDL_strlcpy(saved.reference, q->reference, sizeof saved.reference);
                *q = saved;
            }
        }
        free(data);
    }
    clear_undo(ed);
    push_undo(ed);
}

/* TNL uses longitudinal progress, with lateral and vertical offsets in
   1/4096 units. Sample each shared ring once to avoid cracks. */
int tv_editor_build_tunnel(const TvEditor *ed, size_t index, TvTunnel *out)
{
    if (!out || index >= ed->tunnels.count || !editor_tunnels_valid(ed)) return 0;
    const EdPath *q = ed->paths + index;
    if (q->native) return tv_tunnel_load(ed->pod_path, ed->tunnels.portals[index].level, out);
    const EdAnchor *start = q->pins, *end = start + q->count - 1;
    double dx = end->x - start->x, dz = end->z - start->z, span = hypot(dx, dz);
    TvTunnel base = { 0 };
    if (!span || !tv_tunnel_load(ed->pod_path, q->reference, &base)) return 0;
    if (!base.count) {
        tv_tunnel_free(&base);
        return 0;
    }
    int count = path_length(q, &ed->tunnels.portals[index]);
    *out = (TvTunnel){ .segments = calloc(count, sizeof(TvTunnelSegment)) };
    if (!out->segments) {
        tv_tunnel_free(&base);
        return 0;
    }
    const TvTunnelSegment *pattern = base.segments;
    int x = pattern->x0, y = pattern->y0, rx = pattern->start_rx, ry = pattern->start_ry;
    for (const EdAnchor *a = start; a < end; ++a) {
        const EdAnchor *b = a + 1;
        int steps = editor_steps(a, b);
        for (int j = 1; j <= steps; ++j) {
            double t = (double)j / steps;
            double wx = a->x - start->x + t * (b->x - a->x);
            double wz = a->z - start->z + t * (b->z - a->z);
            TvTunnelSegment *s = &out->segments[out->count++];
            *s = *pattern;
            s->x0 = x;
            s->y0 = y;
            s->start_rx = rx;
            s->start_ry = ry;
            x = pattern->x0 + (int)round(4096 * (wx * dz - wz * dx) / span);
            y = pattern->y0 + (int)round(4096 * (a->y + t * (b->y - a->y)));
            const EdAnchor *room = b->cave ? b : a->cave ? a : NULL;
            int extra = b->cave ? 2048 : (b < end && b[1].cave) || a->cave ? 1024 : 0;
            if (j != steps) extra = 0;
            rx = pattern->start_rx + SDL_min(pattern->start_rx, extra);
            ry = pattern->start_ry + SDL_min(pattern->start_ry, extra);
            s->x1 = x;
            s->y1 = y;
            s->end_rx = rx;
            s->end_ry = ry;
            s->rotation = s->missing = s->obstacle = s->obstacle_texture = 0;
            s->exit_start_angle = s->start_angle;
            s->exit_end_angle = s->end_angle;
            if (room) {
                for (int f = 0; f < s->face_count; ++f) {
                    int floor_face =
                        sin((s->start_angle / 65536.0 + (f + 0.5) / s->face_count) * 6.28318530718) < -0.7;
                    int group = floor_face ? room->floor_group : room->wall_group;
                    const TvTunnelSegment *sample = &base.segments[group * base.count / 3];
                    s->faces[f] = sample->faces[f % sample->face_count];
                }
            }
        }
    }
    tv_tunnel_free(&base);
    return 1;
}

static int editor_pin(TvEditor *ed, int leg, double x, double z, int cave)
{
    EdPath *q = &ed->paths[ed->path_index];
    int added = cave ? 3 : 1;
    if (leg < 0 || leg >= q->count - 1 || q->count + added > EDITOR_ANCHORS) return 0;
    EdPath next = *q;
    EdAnchor *a = next.pins + leg, *b = a + 1;
    double span = hypot(b->x - a->x, b->z - a->z);
    if (!span || a->cave || b->cave) return 0;
    double t = hypot(x - a->x, z - a->z) / span;
    double dx = round((b->x - a->x) / span), dz = round((b->z - a->z) / span);
    EdAnchor center = { .x = floor(x) + .5,
                        .z = floor(z) + .5,
                        .y = round(a->y + t * (b->y - a->y)),
                        .walls_closed = 1,
                        .entity = -1 };
    memmove(b + added, b, (q->count - leg - 1) * sizeof(*b));
    *b = center;
    if (cave) {
        b->x -= dx;
        b->z -= dz;
        b[1] = b[2] = center;
        b[1].cave = 1;
        b[2].x += dx;
        b[2].z += dz;
    }
    next.native = 0;
    next.count += added;
    if (!path_length(&next, &ed->tunnels.portals[ed->path_index])) return 0;
    *q = next;
    ed->anchor = leg + 1 + !!cave;
    return 1;
}

static double origin_x(TvEditor *ed) { return (ed->camera.width + 340) * .5; }
static double origin_z(TvEditor *ed) { return ed->camera.height * .5; }

static int endpoint(const EdPath *q, int pin) { return pin == 0 || pin == q->count - 1; }

/* Commit the terrain change only on release. The intervening tiles should
   retain their height and texture, even during a long drag. */
static void commit_endpoint(TvEditor *ed, const EdAnchor *a)
{
    int out = ed->anchor != 0;
    TvTunnelPortal *portal = ed->tunnels.portals + ed->path_index;
    int32_t *position = out ? portal->exit : portal->entrance;
    ed->terrain->tiles[anchor_tile(&ed->drag_origin)] = ed->paths[ed->path_index].underlay[out];
    flatten_ground_under(ed->terrain, a->x, a->z, 1);
    stamp_endpoint(ed, ed->path_index, out);
    sync_terrain_gpu(ed);
    position[1] = (int32_t)(tv_terrain_height(ed->terrain, a->x, a->z) * 1048576.0);
    int ordinal = 0;
    for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
        TvWaypoint *w = ed->mission->waypoints + i;
        if (w->type != (out ? 4 : 1) || ordinal++ != ed->path_index) continue;
        w->x = position[0];
        w->y = position[1];
        w->z = position[2];
        break;
    }
}

static int move_endpoint(TvEditor *ed, EdPath *next, const EdAnchor *a)
{
    if (a->x < 0 || a->x >= 256 || a->z < 0 || a->z >= 256) return 0;
    for (size_t i = 0; i < ed->tunnels.count; ++i) {
        const EdPath *other = ed->paths + i;
        for (int j = 0; j < other->count; j += other->count - 1) {
            if (i == (size_t)ed->path_index && j == ed->anchor) continue;
            if (anchor_tile(a) == anchor_tile(other->pins + j)) return 0;
        }
    }
    TvTunnelPortal portal = ed->tunnels.portals[ed->path_index];
    int32_t *position = ed->anchor ? portal.exit : portal.entrance;
    position[0] = (int32_t)(a->x * 1048576.0);
    position[2] = (int32_t)(a->z * 1048576.0);
    if (!path_length(next, &portal)) return 0;
    ed->tunnels.portals[ed->path_index] = portal;
    return 1;
}

void editor_finish_drag(TvEditor *ed)
{
    if (!ed->dragging) return;
    EdPath *q = ed->paths + ed->path_index;
    ed->dragging = 0;
    const EdAnchor *a = q->pins + ed->anchor;
    if (ed->drag_inserted || a->x != ed->drag_origin.x || a->z != ed->drag_origin.z ||
        a->y != ed->drag_origin.y) {
        if (endpoint(q, ed->anchor)) commit_endpoint(ed, a);
        push_undo(ed);
    }
}

void editor_tunnel_event(TvEditor *ed, const SDL_Event *ev, int hovered)
{
    EdPath *q = &ed->paths[ed->path_index];
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_UP && ev->button.button == SDL_BUTTON_LEFT && ed->dragging) {
        editor_finish_drag(ed);
        return;
    }
    if (hovered || (ed->dragging && ev->type != SDL_EVENT_MOUSE_MOTION)) return;
    if (ev->type == SDL_EVENT_MOUSE_WHEEL) {
        ed->zoom = SDL_clamp(ed->zoom * pow(1.15, ev->wheel.y), 3, 64);
        return;
    }
    int motion = ev->type == SDL_EVENT_MOUSE_MOTION;
    if (!motion && ev->type != SDL_EVENT_MOUSE_BUTTON_DOWN) return;
    double mx = motion ? ev->motion.x : ev->button.x;
    double my = motion ? ev->motion.y : ev->button.y;
    double x = ed->center_x + (mx - origin_x(ed)) / ed->zoom;
    double z = ed->center_z - (my - origin_z(ed)) / ed->zoom;
    if (motion) {
        if (!ed->dragging) return;
        EdPath next = *q;
        EdAnchor *a = next.pins + ed->anchor, prev = *a;
        if (ed->drag_height)
            a->y = SDL_clamp(ed->drag_origin.y + round((ed->drag_y - my) / ed->zoom), -32, 0);
        else {
            a->x = floor(x) + .5;
            a->z = floor(z) + .5;
        }
        if (a->cave) {
            for (int d = -1; d <= 1; d += 2) {
                a[d].x += a->x - prev.x;
                a[d].z += a->z - prev.z;
                a[d].y = a->y;
            }
        }
        if (endpoint(q, ed->anchor) ? move_endpoint(ed, &next, a)
                                    : path_length(&next, &ed->tunnels.portals[ed->path_index]))
            *q = next;
        else
            set_status(ed, "Bend, slope or length exceeds the limit");
        return;
    }
    int leg = -1, pin = -1;
    int nearest = ed->path_index, selected = ed->path_index;
    double best = 1e9, distance = 1e9, px = 0, pz = 0;
    for (size_t route = 0; route < ed->tunnels.count; ++route) {
        const EdPath *path = ed->paths + route;
        for (int i = 0; i < path->count; ++i) {
            const EdAnchor *a = path->pins + i;
            double d = hypot(a->x - x, a->z - z);
            if (d < distance && (d * ed->zoom < 9 || (a->cave && d < 1.5))) {
                pin = i;
                distance = d;
                selected = (int)route;
            }
            if (i + 1 == path->count) break;
            double dx = a[1].x - a->x, dz = a[1].z - a->z;
            double len2 = dx * dx + dz * dz;
            if (len2 == 0) continue;
            double t = SDL_clamp(((x - a->x) * dx + (z - a->z) * dz) / len2, 0, 1);
            d = hypot(x - a->x - t * dx, z - a->z - t * dz);
            if (d < best) {
                best = d;
                nearest = (int)route;
                leg = i;
                px = a->x + t * dx;
                pz = a->z + t * dz;
            }
        }
    }
    if ((ed->tunnel_tool == 2 || (ed->tunnel_tool == 1 && pin < 0)) && ev->button.button == SDL_BUTTON_LEFT) {
        selected = nearest;
        pin = -1;
    } else if (pin < 0 && best * ed->zoom < 10)
        selected = nearest;
    ed->path_index = selected;
    q = ed->paths + selected;
    if (pin > 0 && q->pins[pin - 1].cave)
        --pin;
    else if (pin >= 0 && pin + 1 < q->count && q->pins[pin + 1].cave)
        ++pin;
    ed->anchor = pin;
    if (ev->button.button == SDL_BUTTON_RIGHT) {
        if (pin <= 0 || pin >= q->count - 1) return;
        EdPath next = *q;
        int removed = q->pins[pin].cave ? 3 : 1;
        if (removed == 3) --pin;
        memmove(next.pins + pin, next.pins + pin + removed, (q->count - pin - removed) * sizeof(EdAnchor));
        next.count -= removed;
        if (path_length(&next, &ed->tunnels.portals[ed->path_index])) {
            *q = next;
            ed->anchor = -1;
            push_undo(ed);
        }
    } else if (ev->button.button == SDL_BUTTON_LEFT) {
        ed->drag_inserted = 0;
        if (pin < 0) {
            int cave = ed->tunnel_tool == 2;
            if (!cave && best * ed->zoom > 12) return;
            if (!editor_pin(ed, leg, px, pz, cave)) {
                set_status(ed, "Choose a longer straight stretch of tunnel");
                return;
            }
            ed->tunnel_tool = 0;
            if (cave) {
                push_undo(ed);
                return;
            }
            ed->drag_inserted = 1;
            pin = ed->anchor;
        }
        ed->dragging = 1;
        ed->drag_height = !endpoint(q, pin) && (ed->pad_depth || (SDL_GetModState() & SDL_KMOD_SHIFT));
        ed->drag_y = (int)my;
        ed->drag_origin = q->pins[pin];
        ed->tunnel_tool = 0;
    }
}

int tv_editor_draw_tunnel(TvEditor *ed)
{
    if (ed->mode != TV_EDITOR_MODE_TUNNEL) return 0;
    SDL_Renderer *r = ed->renderer;
    double k = ed->zoom, ox = origin_x(ed) - k * ed->center_x, oy = origin_z(ed) + k * ed->center_z;
    SDL_SetRenderDrawColor(r, 13, 22, 32, 255);
    SDL_RenderClear(r);
    for (int z = SDL_max(0, (int)((oy - ed->camera.height) / k)); z < 256 && oy - z * k >= 0; ++z)
        for (int x = SDL_max(0, (int)(-ox / k)); x < 256 && ox + x * k < ed->camera.width; ++x) {
            SDL_FRect rect = { ox + x * k, oy - (z + 1) * k, k - 1, k - 1 };
            SDL_Texture *tex = ed->tex_previews[ed->terrain->tiles[z * 256 + x]];
            if (!tex) continue;
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureAlphaMod(tex, 94);
            SDL_RenderTexture(r, tex, NULL, &rect);
            SDL_SetTextureAlphaMod(tex, 255);
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
        }
    for (size_t route = 0; route < ed->tunnels.count; ++route) {
        if (route == (size_t)ed->path_index) continue;
        const EdPath *other = ed->paths + route;
        for (int i = 1; i < other->count; ++i) {
            const EdAnchor *a = other->pins + i - 1, *b = a + 1;
            SDL_SetRenderDrawColor(r, 114, 144, 157, 255);
            SDL_RenderLine(r, ox + k * a->x, oy - k * a->z, ox + k * b->x, oy - k * b->z);
            if (a->cave && !a->walls_closed) {
                SDL_SetRenderDrawColor(r, 255, 50, 45, 255);
                SDL_FRect gap = { ox + k * (a->x - 1), oy - k * (a->z + 1), 2 * k, 2 * k };
                SDL_RenderRect(r, &gap);
            }
        }
    }
    EdPath *q = ed->paths + ed->path_index;
    int valid = path_length(q, &ed->tunnels.portals[ed->path_index]);
    for (int i = 1; i < q->count; ++i) {
        EdAnchor *a = q->pins + i - 1, *b = a + 1;
        if (valid)
            SDL_SetRenderDrawColor(r, 74, 222, 230, 255);
        else
            SDL_SetRenderDrawColor(r, 255, 50, 45, 255);
        SDL_RenderLine(r, ox + k * a->x, oy - k * a->z, ox + k * b->x, oy - k * b->z);
        int n = editor_steps(a, b);
        for (int j = 1; j < n; ++j) {
            double t = (double)j / n;
            SDL_FRect dot = { ox + k * (a->x + t * (b->x - a->x)) - 2,
                              oy - k * (a->z + t * (b->z - a->z)) - 2, 4, 4 };
            SDL_RenderFillRect(r, &dot);
        }
    }
    for (int i = 0; i < q->count; ++i) {
        EdAnchor *a = q->pins + i;
        float x = ox + k * a->x, y = oy - k * a->z;
        if (a->cave) {
            SDL_FRect room = { x - k, y - k, 2 * k, 2 * k };
            SDL_SetRenderDrawColor(r, 37, 60 + 40 * a->floor_group, 88, 255);
            SDL_RenderFillRect(r, &room);
            if (a->walls_closed)
                SDL_SetRenderDrawColor(r, 170, 160 + 40 * a->wall_group, 240, 255);
            else
                SDL_SetRenderDrawColor(r, 255, 30, 30, 255);
            SDL_RenderRect(r, &room);
            for (int d = -1; d <= 1; d += 2) {
                SDL_FRect mouth = { ox + k * a[d].x - 4, oy - k * a[d].z - 4, 8, 8 };
                SDL_RenderFillRect(r, &mouth);
            }
        }
        SDL_SetRenderDrawColor(r, 255, i == ed->anchor ? 255 : 174, i == ed->anchor ? 255 : 40, 255);
        SDL_FRect node = { x - 5, y - 5, 10, 10 };
        SDL_RenderFillRect(r, &node);
        if (a->entity >= 0) SDL_RenderDebugText(r, x - 4, y - 15, "*");
        if (!i || i == q->count - 1) SDL_RenderDebugText(r, x + 7, y - 4, i ? "OUT" : "IN");
    }
    return 1;
}
