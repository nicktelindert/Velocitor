/* Diagnostic: dump the raw texture coordinates of the HUD navigation marker
   model, so the fixed-point interpretation can be verified.
   Usage: nav_uv_dump [pod] [model] */
#include "tv_data.h"
#include "model.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    const char *pod_path = argc > 1 ? argv[1] : "TV/STARTUP.POD";
    const char *model_name = argc > 2 ? argv[2] : "NAVTARG.BIN";
    TvModel model = {0};
    TvPod pod = {0};
    if (!tv_pod_read(pod_path, &pod)) return 1;
    if (!tv_model_load(pod_path, &pod, model_name, &model)) { tv_pod_free(&pod); return 1; }
    printf("model %s: scale %u, vertices %zu, faces %zu\n", model_name,
           model.scale, model.vertex_count, model.face_count);
    for (size_t f = 0; f < model.face_count; ++f) {
        const TvModelFace *face = &model.faces[f];
        printf("face %zu: texture %s, textured %d, corners %u\n", f,
               face->texture, face->textured, face->corner_count);
        for (unsigned c = 0; c < face->corner_count; ++c)
            printf("  corner %u: u %d (0x%x) v %d (0x%x)  u/2^24 %.6f v/2^24 %.6f"
                   "  u/2^16 %.6f v/2^16 %.6f\n",
                   c, face->corners[c].u, (unsigned)face->corners[c].u,
                   face->corners[c].v, (unsigned)face->corners[c].v,
                   face->corners[c].u / 16777216.0, face->corners[c].v / 16777216.0,
                   face->corners[c].u / 65536.0, face->corners[c].v / 65536.0);
    }
    tv_model_free(&model);
    tv_pod_free(&pod);
    return 0;
}
