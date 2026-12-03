#ifndef PHOTEX_PARTICLE_H
#define PHOTEX_PARTICLE_H

#include <stddef.h>

enum { PHOTEX_PARTICLE_LIMIT = 2048 };

typedef struct {
    double position[3], velocity[3], acceleration[3];
    float start_color[4], end_color[4];
    double age, lifetime, start_size, end_size, angle, angular_velocity;
    double color_fade_start; /* Fraction of lifetime before color/alpha interpolation begins. */
    unsigned sprite;
} PhotexParticle;

typedef struct {
    PhotexParticle particles[PHOTEX_PARTICLE_LIMIT];
    size_t count, replacement;
} PhotexParticles;

void photex_particles_clear(PhotexParticles *system);
void photex_particles_add(PhotexParticles *system, const PhotexParticle *particle);
void photex_particles_step(PhotexParticles *system, double dt);

#endif
