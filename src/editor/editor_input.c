#include "editor_internal.h"

void tv_editor_input_begin(TvEditor *ed)
{
    if (ed) tv_nk_sdl3_input_begin(ed->nk);
}

void tv_editor_input_end(TvEditor *ed)
{
    if (ed) tv_nk_sdl3_input_end(ed->nk);
}

static void mouse_to_drawable(const TvEditor *ed, int mx, int my, double *out_x, double *out_y)
{
    int ww = 0, wh = 0, rw = 0, rh = 0;
    SDL_GetWindowSize(ed->window, &ww, &wh);
    SDL_GetCurrentRenderOutputSize(ed->renderer, &rw, &rh);
    if (ww > 0 && wh > 0 && rw > 0 && rh > 0) {
        *out_x = (double)mx * ((double)rw / (double)ww);
        *out_y = (double)my * ((double)rh / (double)wh);
    } else {
        *out_x = (double)mx;
        *out_y = (double)my;
    }
}

int raycast_terrain(const TvEditor *ed, int mx, int my, int *out_tx, int *out_tz)
{
    TvFlightProjection view;
    double sx, sy_px;
    double right_d, up_d, forward_d;
    double cy, sy, cp, sp;
    double dx, dy, dz, len, prev_t;
    if (!ed || !ed->terrain) return 0;
    view = tv_flight_projection(&ed->camera);
    if (view.width <= 0 || view.height <= 0 || view.focal <= 0) return 0;
    mouse_to_drawable(ed, mx, my, &sx, &sy_px);

    right_d = (sx - view.width * 0.5) / view.focal;
    up_d = (view.height * 0.5 - sy_px) / view.focal;
    forward_d = 1.0;

    cy = cos(ed->camera.yaw);
    sy = sin(ed->camera.yaw);
    cp = cos(ed->camera.pitch);
    sp = sin(ed->camera.pitch);
    /* Inverse of flight.c camera basis:
       forward_horiz = depth * cp - up * sp; dy = depth * sp + up * cp; */
    {
        double f_horiz = forward_d * cp - up_d * sp;
        dy = forward_d * sp + up_d * cp;
        dx = right_d * cy + f_horiz * sy;
        dz = -right_d * sy + f_horiz * cy;
    }
    len = sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-6) return 0;
    dx /= len;
    dy /= len;
    dz /= len;

    prev_t = 0.0;
    for (double t = 0.4; t <= 160.0; t += 0.4) {
        double wx = ed->camera.x + dx * t;
        double wy = ed->camera.y + dy * t;
        double wz = ed->camera.z + dz * t;
        if (wx < 0 || wz < 0 || wx >= 256 || wz >= 256) return 0;
        double th = tv_terrain_height(ed->terrain, wx, wz);
        if (wy <= th) {
            for (int step = 0; step < 9; ++step) {
                double mid = (prev_t + t) * 0.5;
                double height =
                    tv_terrain_height(ed->terrain, ed->camera.x + dx * mid, ed->camera.z + dz * mid);
                if (ed->camera.y + dy * mid <= height)
                    t = mid;
                else
                    prev_t = mid;
            }
            *out_tx = (int)floor(ed->camera.x + dx * t);
            *out_tz = (int)floor(ed->camera.z + dz * t);
            return 1;
        }
        prev_t = t;
    }
    return 0;
}

void editor_turn(TvEditor *ed, int delta)
{
    ed->turns = (ed->turns + delta + 4) % 4;
    ed->camera.yaw = ed->turns * 1.5707963267948966;
    rebuild_tex_previews(ed);
}

/* Route the virtual pointer through the same hit testing and stroke history
   as the mouse, without warping the OS cursor or generating physical input. */
static void pad_motion(TvEditor *ed)
{
    SDL_Event event = { .type = SDL_EVENT_MOUSE_MOTION };
    event.motion.x = ed->cursor_x;
    event.motion.y = ed->cursor_y;
    tv_editor_handle_event(ed, &event);
}

static void pad_click(TvEditor *ed, int left, int down)
{
    int *held = left ? &ed->pad_left : &ed->pad_right;
    if (*held == down) return;
    *held = down;
    SDL_Event event = { .type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP };
    event.button.button = left ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
    event.button.x = ed->cursor_x;
    event.button.y = ed->cursor_y;
    tv_editor_handle_event(ed, &event);
}

void tv_editor_set_gamepad(TvEditor *ed, int active)
{
    if (ed->gamepad_active == active) return;
    ed->gamepad_active = active;
    if (active) {
        ed->cursor_x = ed->last_mouse_x;
        ed->cursor_y = ed->last_mouse_y;
        if (!ed->cursor_x && !ed->cursor_y) {
            ed->cursor_x = 170;
            ed->cursor_y = 32;
        }
        SDL_HideCursor();
        pad_motion(ed);
    } else {
        ed->osk_text = NULL;
        pad_click(ed, 1, 0);
        pad_click(ed, 0, 0);
        ed->pad_depth = 0;
        ed->pad_pan_x = ed->pad_pan_y = ed->pad_height = 0;
        SDL_ShowCursor();
    }
}

static double pad_axis(SDL_Gamepad *pad, SDL_GamepadAxis axis)
{
    double v = SDL_GetGamepadAxis(pad, axis) / 32767.0;
    double amount = SDL_max(0.0, (fabs(v) - 0.22) / 0.78);
    return copysign(amount * amount, v);
}

void tv_editor_update_gamepad(TvEditor *ed, SDL_Gamepad *pad, double dt)
{
    if (!ed->gamepad_active || !pad) return;
    if (ed->osk_text) {
        int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
        int y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        int dx = x > 18000 ? 1 : x < -18000 ? -1 : 0;
        int dy = y > 18000 ? 1 : y < -18000 ? -1 : 0;
        if (dx && dx != ed->osk_stick_x) tv_osk_move(&ed->osk, dx, 0);
        if (dy && dy != ed->osk_stick_y) tv_osk_move(&ed->osk, 0, dy);
        if (dx || SDL_abs(x) < 10000) ed->osk_stick_x = dx;
        if (dy || SDL_abs(y) < 10000) ed->osk_stick_y = dy;
        return;
    }
    int w, h;
    SDL_GetWindowSize(ed->window, &w, &h);
    double step = SDL_min(dt, 0.05) * SDL_max(480, h);
    double x = ed->cursor_x, y = ed->cursor_y;
    ed->cursor_x = SDL_clamp(x + step * pad_axis(pad, SDL_GAMEPAD_AXIS_LEFTX), 0, w - 1);
    ed->cursor_y = SDL_clamp(y + step * pad_axis(pad, SDL_GAMEPAD_AXIS_LEFTY), 0, h - 1);
    if (x != ed->cursor_x || y != ed->cursor_y) pad_motion(ed);
    ed->pad_pan_x = pad_axis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
    ed->pad_pan_y = -pad_axis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
    ed->pad_height = pad_axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
                   - pad_axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
}

static void pad_button(TvEditor *ed, SDL_GamepadButton button, int down)
{
    if (ed->osk_text && down) {
        TvOskAction act = tv_osk_button(&ed->osk, button, ed->osk_text, ed->osk_capacity);
        if (act == TV_OSK_CLOSE || act == TV_OSK_ACCEPT) ed->osk_text = NULL;
        return;
    }
    if (button == SDL_GAMEPAD_BUTTON_SOUTH || button == SDL_GAMEPAD_BUTTON_EAST) {
        pad_click(ed, button == SDL_GAMEPAD_BUTTON_SOUTH, down);
    } else if (button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) {
        ed->pad_depth = down;
    } else if (down) {
        switch (button) {
        case SDL_GAMEPAD_BUTTON_WEST: apply_undo(ed); break;
        case SDL_GAMEPAD_BUTTON_NORTH: apply_redo(ed); break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            if (ed->mode != TV_EDITOR_MODE_TUNNEL)
                editor_turn(ed, button == SDL_GAMEPAD_BUTTON_DPAD_LEFT ? -1 : 1);
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: {
            SDL_Event wheel = { .type = SDL_EVENT_MOUSE_WHEEL };
            wheel.wheel.y = button == SDL_GAMEPAD_BUTTON_DPAD_UP ? 1 : -1;
            tv_editor_handle_event(ed, &wheel);
            break;
        }
        default: break;
        }
    }
}

int tv_editor_handle_event(TvEditor *ed, const SDL_Event *ev)
{
    struct nk_context *ctx;
    int ui_hovered;
    if (!ed || !ev) return 0;
    if (ed->gamepad_active && (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                               ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP)) {
        pad_button(ed, ev->gbutton.button, ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        return 1;
    }
    ctx = tv_nk_sdl3_context(ed->nk);
    /* A physical click can follow a virtual cursor without a motion event. */
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev->type == SDL_EVENT_MOUSE_MOTION) {
        ed->last_mouse_x = (int)(ev->type == SDL_EVENT_MOUSE_MOTION ? ev->motion.x : ev->button.x);
        ed->last_mouse_y = (int)(ev->type == SDL_EVENT_MOUSE_MOTION ? ev->motion.y : ev->button.y);
        if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN)
            nk_input_motion(ctx, ed->last_mouse_x, ed->last_mouse_y);
    }
    tv_nk_sdl3_handle_event(ed->nk, ev);
    ui_hovered = nk_window_is_any_hovered(ctx);
    if (ed->mode == TV_EDITOR_MODE_TUNNEL && ev->type >= SDL_EVENT_MOUSE_MOTION &&
        ev->type <= SDL_EVENT_MOUSE_WHEEL) {
        SDL_Event local = *ev;
        double x, y;
        if (ev->type == SDL_EVENT_MOUSE_MOTION) {
            mouse_to_drawable(ed, ev->motion.x, ev->motion.y, &x, &y);
            local.motion.x = x;
            local.motion.y = y;
        } else if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            mouse_to_drawable(ed, ev->button.x, ev->button.y, &x, &y);
            local.button.x = x;
            local.button.y = y;
        }
        editor_tunnel_event(ed, &local, ui_hovered);
        return 1;
    }

    if (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP) {
        int down = (ev->type == SDL_EVENT_KEY_DOWN);
        SDL_Keycode key = ev->key.key;
        int ctrl = (ev->key.mod & SDL_KMOD_CTRL) != 0;
        if (down && ctrl && key == SDLK_Z) {
            apply_undo(ed);
            return 1;
        }
        if (down && ctrl && key == SDLK_Y) {
            apply_redo(ed);
            return 1;
        }
        if (down && key == SDLK_ESCAPE) {
            if (ed->mode == TV_EDITOR_MODE_TUNNEL)
                editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN);
            else
                ed->pending_action = TV_EDITOR_EXIT;
            return 1;
        }
        if (!down || !nk_item_is_any_active(ctx)) {
            if (ed->mode != TV_EDITOR_MODE_TUNNEL && down && !ev->key.repeat &&
                (key == SDLK_Q || key == SDLK_E))
                editor_turn(ed, key == SDLK_E ? 1 : -1);
            if (key == SDLK_W || key == SDLK_UP)
                ed->move_fwd = down;
            else if (key == SDLK_S || key == SDLK_DOWN)
                ed->move_back = down;
            else if (key == SDLK_A || key == SDLK_LEFT)
                ed->move_left = down;
            else if (key == SDLK_D || key == SDLK_RIGHT)
                ed->move_right = down;
            else if (key == SDLK_SPACE)
                ed->move_up = down;
            else if (key == SDLK_C)
                ed->move_down = down;
            else if (key == SDLK_LSHIFT || key == SDLK_RSHIFT)
                ed->move_fast = down;
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        ed->has_hit = raycast_terrain(ed, ed->last_mouse_x, ed->last_mouse_y, &ed->hit_tx, &ed->hit_tz);
        if (ev->button.button == SDL_BUTTON_RIGHT && !ui_hovered) {
            if (ed->mode == TV_EDITOR_MODE_TEXTURE && ed->has_hit) {
                ed->paint_dragging = 1;
                ed->paint_button = SDL_BUTTON_RIGHT;
                ed->stroke_dirty = 0;
                ed->drag_timer = 0.0;
                apply_brush(ed, ed->hit_tx, ed->hit_tz, 1);
            } else if (ed->mode == TV_EDITOR_MODE_ENTITIES && ed->has_hit) {
                remove_entity_near(ed, ed->hit_tx + .5, ed->hit_tz + .5);
            }
        } else if (ev->button.button == SDL_BUTTON_LEFT && !ui_hovered) {
            if (ed->placing_dun && ed->has_hit && ed->terrain && ed->mission) {
                int had_dun = 0;
                for (size_t i = 0; i < ed->mission->waypoint_count; ++i) {
                    if (ed->mission->waypoints[i].type == 3) {
                        had_dun = 1;
                        break;
                    }
                }
                double px = ed->hit_tx + 0.5, pz = ed->hit_tz + 0.5;
                if (!had_dun && ed->mission->waypoint_count >= EDITOR_MAX_WAYPOINTS) {
                    set_status(ed, "Waypoint limit (25) reached");
                    ed->placing_dun = 0;
                    return 1;
                }
                flatten_ground_under(ed->terrain, px, pz, 2);
                editor_mark_terrain_dirty(ed);
                sync_terrain_gpu(ed);
                double py = tv_terrain_height(ed->terrain, px, pz) + 2.0;
                if (!add_waypoint(ed->mission, 3, px, py, pz, "DUN", -1)) {
                    set_status(ed, "Waypoint limit (25) reached");
                    ed->placing_dun = 0;
                    return 1;
                }
                editor_mark_entities_dirty(ed);
                push_undo(ed);
                ed->placing_dun = 0;
                set_status(ed, had_dun ? "Replaced previous DUN endpoint!" : "DUN endpoint placed!");
            } else if (ed->placing_tunnel == 1 && ed->has_hit && ed->terrain) {
                double px = ed->hit_tx + 0.5, pz = ed->hit_tz + 0.5;
                ed->pending_tunnel_in[0] = px;
                ed->pending_tunnel_in[1] = tv_terrain_height(ed->terrain, px, pz);
                ed->pending_tunnel_in[2] = pz;
                ed->placing_tunnel = 2;
                set_status(ed, "Entrance placed! Choose exit on map");
            } else if (ed->placing_tunnel == 2 && ed->has_hit && ed->terrain) {
                double px = ed->hit_tx + 0.5, pz = ed->hit_tz + 0.5;
                double py = tv_terrain_height(ed->terrain, px, pz);
                if (ed->mission && ed->mission->waypoint_count + 2 > EDITOR_MAX_WAYPOINTS) {
                    set_status(ed, "Waypoint limit (25) reached");
                    ed->placing_tunnel = 0;
                    return 1;
                }
                if (!add_linked_tunnel(ed, ed->pending_tunnel_in[0], ed->pending_tunnel_in[1],
                                       ed->pending_tunnel_in[2], px, py, pz)) {
                    set_status(ed, "Choose an exit at least 4 tiles away inside map bounds");
                    return 1;
                }
                editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL);
                ed->placing_tunnel = 0;
                set_status(ed, "Tunnel Entrance & Exit linked!");
            } else if (ed->mode == TV_EDITOR_MODE_ENTITIES && ed->has_hit) {
                place_entity_at(ed, ed->hit_tx, ed->hit_tz);
            } else if (ed->has_hit &&
                       (ed->mode == TV_EDITOR_MODE_TERRAIN || ed->mode == TV_EDITOR_MODE_TEXTURE)) {
                ed->paint_dragging = 1;
                ed->paint_button = SDL_BUTTON_LEFT;
                ed->stroke_dirty = 0;
                ed->drag_timer = 0.0;
                apply_brush(ed, ed->hit_tx, ed->hit_tz, 0);
            }
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (ev->button.button == ed->paint_button) {
            ed->paint_dragging = 0;
            if (ed->stroke_dirty) {
                push_undo(ed);
                ed->stroke_dirty = 0;
            }
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_MOTION) return 1;
    if (ev->type == SDL_EVENT_MOUSE_WHEEL && !ui_hovered) {
        double cy = cos(ed->camera.yaw), sy = sin(ed->camera.yaw);
        double cp = cos(ed->camera.pitch), sp = sin(ed->camera.pitch);
        double step = ev->wheel.y * 2.5;
        ed->camera.x += sy * cp * step;
        ed->camera.y += sp * step;
        ed->camera.z += cy * cp * step;
        if (ed->terrain) {
            double min_y = tv_terrain_height(ed->terrain, ed->camera.x, ed->camera.z) + 0.4;
            if (ed->camera.y < min_y) ed->camera.y = min_y;
        }
        return 1;
    }
    return 0;
}

TvEditorAction tv_editor_step(TvEditor *ed, double dt, int width, int height)
{
    TvEditorAction action;
    double speed;
    double cy, sy;
    if (!ed) return TV_EDITOR_NONE;
    editor_finish_dialog(ed, 0);
    ed->camera.width = width;
    ed->camera.height = height;
    if (ed->camera.near_clip <= 0.0) ed->camera.near_clip = 0.05;
    if (ed->status_timer > 0.0) {
        ed->status_timer -= dt;
        if (ed->status_timer < 0.0) ed->status_timer = 0.0;
    }
    speed = (ed->move_fast ? 54.0 : 20.0) * dt;
    cy = cos(ed->camera.yaw);
    sy = sin(ed->camera.yaw);
    double right = speed * (ed->move_right - ed->move_left + ed->pad_pan_x);
    double forward = (ed->move_fwd - ed->move_back + ed->pad_pan_y) * speed;
    if (ed->mode != TV_EDITOR_MODE_TUNNEL) {
        ed->camera.x += sy * forward;
        ed->camera.z += cy * forward;
        ed->camera.x += cy * right;
        ed->camera.z -= sy * right;
        ed->camera.y += speed * (ed->move_up - ed->move_down + ed->pad_height);
        ed->camera.x = SDL_clamp(ed->camera.x, 0, 255.999);
        ed->camera.z = SDL_clamp(ed->camera.z, 0, 255.999);
        ed->camera.y = SDL_min(ed->camera.y, 48);
    } else {
        ed->center_x = SDL_clamp(ed->center_x + right, 0, 255);
        ed->center_z = SDL_clamp(ed->center_z + forward, 0, 255);
    }
    if (ed->terrain) {
        double min_y = tv_terrain_height(ed->terrain, ed->camera.x, ed->camera.z) + 0.4;
        if (ed->camera.y < min_y) ed->camera.y = min_y;
    }

    ed->has_hit = ed->mode != TV_EDITOR_MODE_TUNNEL &&
                  raycast_terrain(ed, ed->last_mouse_x, ed->last_mouse_y, &ed->hit_tx, &ed->hit_tz);
    if (ed->paint_dragging && ed->has_hit && !nk_window_is_any_hovered(tv_nk_sdl3_context(ed->nk))) {
        ed->drag_timer += dt;
        if (ed->drag_timer >= 0.04) {
            ed->drag_timer = 0.0;
            apply_brush(ed, ed->hit_tx, ed->hit_tz, ed->paint_button == SDL_BUTTON_RIGHT);
        }
    }

    if (ed->texture_dirty) {
        ed->texture_dirty = 0;
        return TV_EDITOR_REBUILD_ATLAS;
    }
    action = ed->pending_action;
    ed->pending_action = TV_EDITOR_NONE;
    return action;
}

int project_world_point(const TvFlightCamera *cam, const TvFlightProjection *view, double wx, double wy,
                        double wz, float *sx, float *sy)
{
    double dx = wx - cam->x;
    double dz = wz - cam->z;
    double dy = wy - cam->y;
    double cy = cos(cam->yaw), s_y = sin(cam->yaw);
    double cp = cos(cam->pitch), sp = sin(cam->pitch);
    double right, forward, up, depth;
    if (wx < 0 || wz < 0 || wx > 256 || wz > 256) return 0;
    right = dx * cy - dz * s_y;
    forward = dx * s_y + dz * cy;
    up = dy * cp - forward * sp;
    depth = dy * sp + forward * cp;
    if (depth <= 0.05) return 0;
    *sx = (float)(view->width * 0.5 + right * view->focal / depth);
    *sy = (float)(view->height * 0.5 - up * view->focal / depth);
    return 1;
}
