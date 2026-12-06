#ifndef PHOTEX_CAMERA_H
#define PHOTEX_CAMERA_H

#include "gpu_scene.h"
#include "terrain.h"

typedef struct {
    double x, y, z, yaw, pitch, roll;
    int width, height; /* Drawable pixels; zero preserves the 1024x768 reference view. */
    double focal_scale; /* Zero preserves the default 330/768 focal ratio. */
    double clip_z_min, clip_z_max; /* World-space slice, enabled when max > min. */
    double clip_x_min, clip_x_max;
    double near_clip; /* Zero preserves the normal 0.15-tile near plane. */
    const TvOutdoorLight *light; /* Set only by the outdoor scene, never inherited by tunnel rendering. */
    TvGpuScene *gpu;
    const double *depth_plane; /* Optional world plane for painter-composited tunnel mouths. */
} TvFlightCamera;

#endif
