#include "pickup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

typedef struct {
    int calls;
    int fail;
} OtherGame;

static int apply(void *context, int type)
{
    OtherGame *game = context;
    ++game->calls;
    if (game->fail) return -1;
    return type == 23;
}

static void u32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

int main(void)
{
    TvPickup items[] = {
        {.x = 0, .radius = 0.1, .type = 12, .active = 1},
        {.x = 0, .radius = 0.1, .type = 23, .active = 1}
    };
    TvPickups pickups = {items, 2};
    TvFlightCamera start = {.x = 255.8}, end = {.x = 0.2};
    OtherGame game = {0};
    CHECK(photex_pickups_collect_path(&pickups, &start, &end, 1, apply, &game) == 24);
    CHECK(game.calls == 2 && items[0].active && !items[1].active);
    items[1].active = 1;
    game.fail = 1;
    CHECK(photex_pickups_collect_path(&pickups, &start, &end, 1, apply, &game) == -1);
    CHECK(items[0].active && items[1].active);
    game.fail = 0;
    CHECK(photex_pickups_collect_path(&pickups, &start, &end, 0, apply, &game) == 0);
    CHECK(items[0].active && items[1].active);
    end.x = 0;
    CHECK(photex_pickups_collect_path(&pickups, &start, &end, 0, apply, &game) == 24);
    {
        static const char level[] = "0\n0\n0\n0\n0\n0\n0\nEXTRA.PUP\n";
        static const char data[] = "1\n0,0,0,23\n";
        unsigned char archive[164 + sizeof(level) - 1 + sizeof(data) - 1] = {0};
        char path[] = "/tmp/velocitor-photex-pickup-XXXXXX";
        TvPickups loaded = {0};
        int fd = mkstemp(path);
        FILE *file;
        CHECK(fd >= 0);
        file = fdopen(fd, "wb");
        CHECK(file);
        u32(archive, 2);
        memcpy(archive + 84, "LEVELS\\TEST.LVL", sizeof("LEVELS\\TEST.LVL"));
        u32(archive + 116, sizeof(level) - 1);
        u32(archive + 120, 164);
        memcpy(archive + 124, "DATA\\EXTRA.PUP", sizeof("DATA\\EXTRA.PUP"));
        u32(archive + 156, sizeof(data) - 1);
        u32(archive + 160, 164 + sizeof(level) - 1);
        memcpy(archive + 164, level, sizeof(level) - 1);
        memcpy(archive + 164 + sizeof(level) - 1, data, sizeof(data) - 1);
        CHECK(fwrite(archive, 1, sizeof(archive), file) == sizeof(archive));
        CHECK(fclose(file) == 0);
        CHECK(photex_pickups_load(path, "TEST.LVL", 24, &loaded));
        CHECK(loaded.count == 1 && loaded.items[0].type == 23);
        tv_pickups_free(&loaded);
        CHECK(!photex_pickups_load(path, "TEST.LVL", 12, &loaded));
        CHECK(!loaded.items && !loaded.count);
        CHECK(unlink(path) == 0);
    }
    return 0;
}
