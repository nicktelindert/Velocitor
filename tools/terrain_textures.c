/* Diagnostic: list the terrain texture names of a level, so comparison and
   preview tools can pick valid texture arguments.
   Usage: terrain_textures [pod] [level] */
#include "terrain.h"
#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    const char *pod = argc > 1 ? argv[1] : "TV/CDROM.POD";
    const char *level = argc > 2 ? argv[2] : "artic.lvl";
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    size_t i;
    if (!terrain || !tv_terrain_load_level(pod, level, terrain)) return 1;
    for (i = 0; i < terrain->texture_count; ++i)
        printf("%-24s %s\n", terrain->texture_names[i],
               terrain->texture_sources[i] ? "256x256 native" : "64x64");
    tv_terrain_free(terrain);
    free(terrain);
    return 0;
}
