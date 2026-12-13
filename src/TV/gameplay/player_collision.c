#include "player_collision.h"
#include "cave.h"

#include <math.h>

static double delta(double x)
{
    return x - floor((x + 128) / 256) * 256;
}

typedef struct { double x, y, z; } Vec;

static Vec subtract(Vec a, Vec b) { return (Vec){a.x - b.x, a.y - b.y, a.z - b.z}; }
static Vec along(Vec a, Vec b, double t) { return (Vec){a.x + t * b.x, a.y + t * b.y, a.z + t * b.z}; }
static double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec cross(Vec a, Vec b)
{
    return (Vec){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static int inside_triangle(Vec p, const Vec v[3], Vec normal)
{
    for (int i = 0; i < 3; ++i)
        if (dot(cross(subtract(v[(i + 1) % 3], v[i]), subtract(p, v[i])), normal) < -1e-12) return 0;
    return 1;
}

static void mesh_hit(TvTargetContact *hit, double t, Vec normal, double depth, Vec movement)
{
    double length = sqrt(dot(normal, normal));
    if (t < 0 || t > 1 || t >= hit->fraction || length < 1e-12) return;
    normal = along((Vec){0}, normal, 1 / length);
    if (depth <= 1e-9 && dot(movement, normal) >= -1e-12) return;
    *hit = (TvTargetContact){.fraction = t, .depth = depth, .normal = {normal.x, normal.y, normal.z}};
}

static void round_hit(TvTargetContact *hit, Vec start, Vec movement, Vec relative, Vec velocity,
                       double radius, Vec center, Vec edge, double edge_length)
{
    double a = dot(velocity, velocity), b = dot(relative, velocity);
    double c = dot(relative, relative) - radius * radius, discriminant = b * b - a * c;
    if (a < 1e-20 || discriminant < 0) return;
    double t = (-b - sqrt(discriminant)) / a;
    Vec position = along(start, movement, t);
    if (edge_length > 0) {
        double u = dot(subtract(position, center), edge) / edge_length;
        if (u < 0 || u > 1) return;
        center = along(center, edge, u);
    }
    mesh_hit(hit, t, subtract(position, center), 0, movement);
}

static void triangle_contact(const Vec v[3], Vec start, Vec movement, double radius, TvTargetContact *hit)
{
    Vec normal = cross(subtract(v[1], v[0]), subtract(v[2], v[0]));
    double length = sqrt(dot(normal, normal));
    if (length < 1e-14) return;
    normal = along((Vec){0}, normal, 1 / length);
    double distance = dot(subtract(start, v[0]), normal), velocity = dot(movement, normal);
    Vec projection = along(start, normal, -distance), closest = projection;
    if (!inside_triangle(projection, v, normal)) {
        double best = INFINITY;
        for (int i = 0; i < 3; ++i) {
            Vec edge = subtract(v[(i + 1) % 3], v[i]);
            double size = dot(edge, edge);
            double u = size > 0 ? fmax(0, fmin(1, dot(subtract(start, v[i]), edge) / size)) : 0;
            Vec p = along(v[i], edge, u), d = subtract(start, p);
            if (dot(d, d) < best) { best = dot(d, d); closest = p; }
        }
    }
    Vec separation = subtract(start, closest);
    double gap = sqrt(dot(separation, separation));
    if (gap <= radius + 1e-9) {
        Vec n = gap > 1e-12 ? separation : along((Vec){0}, normal, velocity > 0 ? -1 : 1);
        mesh_hit(hit, 0, n, fmax(0, radius - gap), movement);
    }
    if (fabs(velocity) > 1e-12) {
        for (int side = -1; side <= 1; side += 2) {
            double t = (side * radius - distance) / velocity;
            Vec p = along(along(start, movement, t), normal, -side * radius);
            if (inside_triangle(p, v, normal))
                mesh_hit(hit, t, along((Vec){0}, normal, side), 0, movement);
        }
    }
    for (int i = 0; i < 3; ++i) {
        Vec edge = subtract(v[(i + 1) % 3], v[i]), relative = subtract(start, v[i]);
        double size = dot(edge, edge);
        round_hit(hit, start, movement, relative, movement, radius, v[i], (Vec){0}, 0);
        if (size > 1e-20)
            round_hit(hit, start, movement, along(relative, edge, -dot(relative, edge) / size),
                along(movement, edge, -dot(movement, edge) / size), radius, v[i], edge, size);
    }
}

static int mesh_contact(const TvWeaponTarget *target, const TvFlightCamera *from, const TvFlightCamera *to,
                         double margin, TvTargetContact *contact)
{
    const TvModel *model = target->body_model;
    double cy = cos(target->yaw), sy = sin(target->yaw), cp = cos(target->pitch), sp = sin(target->pitch);
    double dx = delta(from->x - target->x), dy = from->y - target->y, dz = delta(from->z - target->z);
    double vx = delta(to->x - from->x), vy = to->y - from->y, vz = delta(to->z - from->z);
    double forward = dx * sy + dz * cy, movement = vx * sy + vz * cy;
    Vec start = {dx * cy - dz * sy, dy * cp - forward * sp, dy * sp + forward * cp};
    Vec move = {vx * cy - vz * sy, vy * cp - movement * sp, vy * sp + movement * cp};
    TvTargetContact hit = {.fraction = 2};
    for (size_t face = 0; face < model->face_count; ++face) {
        const TvModelFace *f = &model->faces[face];
        Vec vertices[8];
        for (size_t j = 0; j < f->corner_count; ++j) {
            const TvModelVertex *v = &model->vertices[f->corners[j].vertex];
            vertices[j] = (Vec){v->x / (model->scale * 16.0), v->y / (model->scale * 16.0),
                v->z / (model->scale * 16.0)};
        }
        for (size_t j = 1; j + 1 < f->corner_count; ++j) {
            Vec v[] = {vertices[0], vertices[j], vertices[j + 1]};
            if (fmax(start.x, start.x + move.x) + margin < fmin(v[0].x, fmin(v[1].x, v[2].x))
                || fmin(start.x, start.x + move.x) - margin > fmax(v[0].x, fmax(v[1].x, v[2].x))
                || fmax(start.y, start.y + move.y) + margin < fmin(v[0].y, fmin(v[1].y, v[2].y))
                || fmin(start.y, start.y + move.y) - margin > fmax(v[0].y, fmax(v[1].y, v[2].y))
                || fmax(start.z, start.z + move.z) + margin < fmin(v[0].z, fmin(v[1].z, v[2].z))
                || fmin(start.z, start.z + move.z) - margin > fmax(v[0].z, fmax(v[1].z, v[2].z))) continue;
            triangle_contact(v, start, move, margin, &hit);
        }
    }
    if (hit.fraction > 1) return 0;
    forward = hit.normal[2] * cp - hit.normal[1] * sp;
    *contact = (TvTargetContact){.fraction = hit.fraction, .depth = hit.depth,
        .normal = {hit.normal[0] * cy + forward * sy, hit.normal[1] * cp + hit.normal[2] * sp,
            -hit.normal[0] * sy + forward * cy}};
    return 1;
}

int tv_player_collision_damage(TvPlayerHealth *health, double impact_speed)
{
    if (health->shields <= 0 || health->grace > 0 || impact_speed <= 0) return 0;
    int32_t damage = tv_player_damage_amount(health, (int32_t)lround(65535 * fmin(1, impact_speed * impact_speed)));
    if (!damage) return 0;
    if (!health->invulnerable && health->invincibility_time <= 0)
        health->shields = damage >= health->shields ? 0 : health->shields - damage;
    health->grace = 1;
    /* The terrain or object contact jolts the view (bug list 2). */
    health->shake_time = TV_PLAYER_HIT_SHAKE;
    return 1;
}

static double boundary_distance(const TvTerrain *terrain, const TvFlightCamera *p,
                                 int ceiling, double clearance)
{
    if (ceiling && clearance < 0) clearance = TV_CAVE_CLEARANCE;
    return ceiling ? tv_cave_ceiling(terrain, p->x, p->z) - clearance - p->y :
        p->y - tv_terrain_height(terrain, p->x, p->z) - clearance;
}

/* Ground structures plus stationary/boss objects collide solidly with the
   player ship (while small air fighters keep passing without ground-style
   bounces). */
static int player_collides_logic(int logic)
{
    return tv_weapon_impact_type(logic) == TV_IMPACT_GROUND
        || logic == 6 || logic == 12 || logic == 13 || logic == 22
        || logic == 26 || logic == 27 || logic == 28 || logic == 30
        || logic == 31 || logic == 35;
}

int tv_player_object_contact(const TvWeaponTarget *target, const TvPlayerOpening *opening,
                              const TvFlightCamera *previous, const TvFlightCamera *camera,
                              double margin, TvTargetContact *contact)
{
    if (!tv_weapon_target_contact(target, previous, camera, 1, margin, contact)) return 0;
    if (!opening) {
        if (target->body_model && target->body_model->face_count)
            return mesh_contact(target, previous, camera, margin, contact);
        return 1;
    }
    TvFlightCamera origin = {.x = opening->origin[0], .y = opening->origin[1], .z = opening->origin[2]};
    TvTargetContact housing;
    /* Only the static housing that contains the portal gets a passage. */
    if (!tv_weapon_target_contact(target, &origin, &origin, 1, 1e-6, &housing)) return 1;
    if (target->body_model && target->body_model->face_count
        && !mesh_contact(target, previous, camera, margin, contact)) return 0;
    double p[3] = {delta(previous->x - origin.x), previous->y - origin.y, delta(previous->z - origin.z)};
    double move[3] = {delta(camera->x - previous->x), camera->y - previous->y, delta(camera->z - previous->z)};
    const double *axes[] = {opening->right, opening->up};
    double half[] = {opening->half_width - margin, opening->half_height - margin};
    double lo = 0, hi = 1, normal[3] = {0};
    for (int axis = 0; axis < 2; ++axis) {
        const double *a = axes[axis];
        double start = p[0] * a[0] + p[1] * a[1] + p[2] * a[2];
        double velocity = move[0] * a[0] + move[1] * a[1] + move[2] * a[2];
        if (half[axis] <= 0) return 1;
        if (fabs(velocity) < 1e-12) {
            if (fabs(start) > half[axis]) return 1;
        } else {
            double enter = (-half[axis] - start) / velocity;
            double exit = (half[axis] - start) / velocity;
            if (enter > exit) { double t = enter; enter = exit; exit = t; }
            lo = fmax(lo, enter);
            if (exit < hi) {
                hi = exit;
                for (int j = 0; j < 3; ++j) normal[j] = velocity > 0 ? -a[j] : a[j];
            }
            if (lo > hi) return 1;
        }
    }
    if (contact->fraction < lo || contact->fraction > hi) return 1;
    if (hi >= 1) return 0;
    TvFlightCamera rim = {.x = previous->x + hi * move[0], .y = previous->y + hi * move[1],
        .z = previous->z + hi * move[2]};
    if (target->body_model && target->body_model->face_count) {
        if (!mesh_contact(target, &rim, camera, margin, &housing)) return 0;
        housing.fraction = hi + (1 - hi) * housing.fraction;
        *contact = housing;
        return 1;
    }
    if (!tv_weapon_target_contact(target, &rim, &rim, 1, margin, &housing)) return 0;
    *contact = (TvTargetContact){.fraction = hi, .normal = {normal[0], normal[1], normal[2]}};
    return 1;
}

int tv_player_collide_world(const TvTerrain *terrain, int cave, double clearance,
                             const TvPlayerOpening *opening,
                             const TvObjects *objects, const TvWeaponTarget *targets,
                             const TvFlightCamera *previous, TvFlightCamera *camera,
                             TvPlayerHealth *health, double speed)
{
    double dx = delta(camera->x - previous->x), dy = camera->y - previous->y;
    double dz = delta(camera->z - previous->z), closest = 2, depth = 0, normal[3] = {0};
    int samples = (int)ceil(hypot(hypot(dx, dy), dz) * 128);
    if (samples < 1) samples = 1;
    for (int ceiling = 0; ceiling <= cave; ++ceiling) {
        for (int sample = 0; sample <= samples; ++sample) {
            double t = (double)sample / samples;
            TvFlightCamera p = {.x = previous->x + t * dx, .y = previous->y + t * dy,
                .z = previous->z + t * dz};
            double gap = boundary_distance(terrain, &p, ceiling, clearance);
            if (gap >= -1e-9) continue;
            double lo = fmax(0, (double)(sample - 1) / samples), hi = t;
            for (int i = 0; i < 16; ++i) {
                double mid = (lo + hi) * .5;
                TvFlightCamera q = {.x = previous->x + mid * dx, .y = previous->y + mid * dy,
                    .z = previous->z + mid * dz};
                if (boundary_distance(terrain, &q, ceiling, clearance) < 0) hi = mid;
                else lo = mid;
            }
            if (hi < closest) {
                closest = hi;
                p.x = previous->x + hi * dx; p.z = previous->z + hi * dz;
                double gx = (tv_terrain_height(terrain, p.x + .001, p.z)
                    - tv_terrain_height(terrain, p.x - .001, p.z)) / .002;
                double gz = (tv_terrain_height(terrain, p.x, p.z + .001)
                    - tv_terrain_height(terrain, p.x, p.z - .001)) / .002;
                double length = sqrt(gx * gx + gz * gz + 1);
                normal[0] = -gx / length; normal[1] = (ceiling ? -1 : 1) / length;
                normal[2] = -gz / length;
                depth = sample == 0 ? -gap : 0;
            }
            break;
        }
    }
    for (size_t i = 0; targets && i < objects->object_count; ++i) {
        const TvObject *object = &objects->objects[i];
        int logic = objects->definitions[object->definition].logic;
        /* Indestructible logic-0 props (initial_strength <= 0) stay solid,
           while destructible logic-0 targets (hitzo1, bases) stop colliding
           once destroyed so they never leave invisible walls behind. */
        if (!player_collides_logic(logic)
            || (object->strength <= 0
                && (logic != 0 || object->destroyed || object->initial_strength > 0))) continue;
        TvTargetContact contact;
        if (!tv_player_object_contact(&targets[i], logic == 0 ? opening : NULL,
                                        previous, camera, TV_PLAYER_COLLISION_RADIUS, &contact)
            || contact.fraction >= closest) continue;
        closest = contact.fraction;
        depth = contact.depth;
        for (int axis = 0; axis < 3; ++axis) normal[axis] = contact.normal[axis];
    }
    if (closest > 1) return 0;
    double vx = sin(camera->yaw) * cos(camera->pitch), vy = sin(camera->pitch);
    double vz = cos(camera->yaw) * cos(camera->pitch);
    double dot = vx * normal[0] + vy * normal[1] + vz * normal[2];
    tv_player_collision_damage(health, fmax(0, -dot * speed));
    double t = fmax(0, closest - 1e-5), push = depth + 1e-5;
    camera->x = previous->x + t * dx + push * normal[0];
    camera->y = previous->y + t * dy + push * normal[1];
    camera->z = previous->z + t * dz + push * normal[2];
    camera->x -= floor(camera->x / 256) * 256;
    camera->z -= floor(camera->z / 256) * 256;
    if (dot < 0) {
        vx -= 2 * dot * normal[0]; vy -= 2 * dot * normal[1]; vz -= 2 * dot * normal[2];
        camera->yaw = atan2(vx, vz);
        camera->pitch = atan2(vy, hypot(vx, vz));
    }
    return 1;
}
