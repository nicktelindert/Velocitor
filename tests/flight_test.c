#include "flight.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvFlightCamera camera = {0, 5, 255, 0, 0};
    CHECK(terrain != NULL);
    tv_flight_advance(&camera, terrain, 1, 0, 0, 3);
    CHECK(fabs(camera.x) < 1e-8 && fabs(camera.z - 2) < 1e-8);
    tv_flight_advance(&camera, terrain, 1, 1.5707963267948966, 0, 1);
    CHECK(fabs(camera.x - 1) < 1e-8 && fabs(camera.z - 2) < 1e-8);
    tv_flight_advance(&camera, terrain, 1, 0, 2, 0);
    CHECK(camera.pitch == 1);
    terrain->heights[2 * 256 + 1] = 160;
    camera.y = 0;
    tv_flight_advance(&camera, terrain, 1, 0, -3, 0);
    CHECK(camera.pitch == -1 && fabs(camera.y - 5.4) < 1e-8);
    free(terrain);
    return 0;
}
