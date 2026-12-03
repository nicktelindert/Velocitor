#include "player_collision.h"
#include "cave.h"

#include <math.h>

static double delta(double x)
{
    return x - floor((x + 128) / 256) * 256;
}

int tv_player_collision_damage(TvPlayerHealth *health, double impact_speed)
{
    if (health->shields <= 0 || health->grace > 0 || impact_speed <= 0) return 0;
    int32_t damage = tv_player_damage_amount(health, (int32_t)lround(65535 * fmin(1, impact_speed * impact_speed)));
    if (!damage) return 0;
    if (!health->invulnerable && health->invincibility_time <= 0)
        health->shields = damage >= health->shields ? 0 : health->shields - damage;
    health->grace = 1;
    return 1;
}

static double boundary_distance(const TvTerrain *terrain, const TvFlightCamera *p,
                                 int ceiling, double clearance)
{
    if (ceiling && clearance < 0) clearance = TV_CAVE_CLEARANCE;
    return ceiling ? tv_cave_ceiling(terrain, p->x, p->z) - clearance - p->y :
        p->y - tv_terrain_height(terrain, p->x, p->z) - clearance;
}

int tv_player_collide_world(const TvTerrain *terrain, int cave, double clearance,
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
        if (tv_weapon_impact_type(logic) != TV_IMPACT_GROUND
            || (object->strength <= 0 && (logic != 0 || object->destroyed))) continue;
        TvTargetContact contact;
        if (!tv_weapon_target_contact(&targets[i], previous, camera, 1, TV_PLAYER_COLLISION_RADIUS, &contact)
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
