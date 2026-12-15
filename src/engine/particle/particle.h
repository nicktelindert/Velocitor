#ifndef ENGINE_PARTICLE_H
#define ENGINE_PARTICLE_H

#include <stddef.h>

enum { ENGINE_PARTICLE_LIMIT = 2048 };

typedef struct {
    double position[3], velocity[3], acceleration[3];
    float start_color[4], end_color[4];
    double age, lifetime, start_size, end_size, angle, angular_velocity;
    double color_fade_start; /* Fraction of lifetime before color/alpha interpolation begins. */
    unsigned sprite;
} EngineParticle;

typedef struct {
    EngineParticle particles[ENGINE_PARTICLE_LIMIT];
    size_t count, replacement;
} EngineParticles;

void engine_particles_clear(EngineParticles *system);
void engine_particles_add(EngineParticles *system, const EngineParticle *particle);
void engine_particles_step(EngineParticles *system, double dt);

#endif
