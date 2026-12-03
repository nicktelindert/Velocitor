#include "particle.h"

#include <string.h>

void photex_particles_clear(PhotexParticles *system)
{
    memset(system, 0, sizeof(*system));
}

void photex_particles_add(PhotexParticles *system, const PhotexParticle *particle)
{
    size_t index;
    if (system->count < PHOTEX_PARTICLE_LIMIT) {
        index = system->count++;
    } else {
        index = system->replacement++ % PHOTEX_PARTICLE_LIMIT;
    }
    system->particles[index] = *particle;
}

void photex_particles_step(PhotexParticles *system, double dt)
{
    size_t write = 0;
    for (size_t i = 0; i < system->count; ++i) {
        PhotexParticle p = system->particles[i];
        double active_dt = dt;
        /* Negative age delays activation without advancing the particle's motion. */
        if (p.age < 0) active_dt = p.age + dt > 0 ? p.age + dt : 0;
        p.age += dt;
        if (p.age >= p.lifetime) continue;
        for (int axis = 0; axis < 3; ++axis) {
            p.position[axis] += p.velocity[axis] * active_dt
                              + .5 * p.acceleration[axis] * active_dt * active_dt;
            p.velocity[axis] += p.acceleration[axis] * active_dt;
        }
        p.angle += p.angular_velocity * active_dt;
        system->particles[write++] = p;
    }
    system->count = write;
}
