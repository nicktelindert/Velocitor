#include "model.h"

#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static void u32(unsigned char *p, uint32_t value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

int main(void)
{
    unsigned char data[144] = {0};
    TvModel model = {0};
    u32(data, 0x14); u32(data + 4, 4096); u32(data + 8, 2);
    u32(data + 12, 4); u32(data + 16, 3);
    u32(data + 20, 100);
    u32(data + 36, 200);
    u32(data + 52, 300);
    u32(data + 56, 13);
    memcpy(data + 64, "test.raw", 8);
    u32(data + 80, 24);
    u32(data + 84, 3);
    u32(data + 104, 4);
    u32(data + 116, 5);
    u32(data + 120, 65536);
    u32(data + 128, 6);
    u32(data + 136, 131072);
    CHECK(tv_model_parse(data, sizeof(data), &model));
    CHECK(model.scale == 4096 && model.vertex_count == 3 && model.face_count == 1);
    CHECK(model.vertices[0].x == 100 && model.vertices[1].y == 200);
    CHECK(model.vertices[2].z == 300);
    CHECK(model.faces[0].textured && strcmp(model.faces[0].texture, "test.raw") == 0);
    CHECK(model.faces[0].corners[1].vertex == 1 && model.faces[0].corners[1].u == 65536);
    CHECK(model.faces[0].corners[2].v == 131072);
    tv_model_free(&model);
    {
        unsigned char inherited[sizeof(data)];
        memcpy(inherited, data, sizeof(data));
        memmove(inherited + 56, inherited + 80, sizeof(data) - 80);
        CHECK(tv_model_parse(inherited, sizeof(data) - 24, &model));
        CHECK(model.faces[0].textured && !model.faces[0].texture[0]);
        CHECK(model.faces[0].corners[1].u == 65536);
        tv_model_free(&model);
    }
    CHECK(!tv_model_parse(data, sizeof(data) - 1, &model));
    CHECK(model.vertices == NULL && model.faces == NULL);
    u32(data + 128, 7);
    CHECK(!tv_model_parse(data, sizeof(data), &model));
    CHECK(model.vertices == NULL && model.faces == NULL);
    u32(data + 128, 6);
    u32(data + 80, 0x77);
    CHECK(!tv_model_parse(data, sizeof(data), &model));
    CHECK(model.vertices == NULL && model.faces == NULL);
    {
        unsigned char sprite[164] = {0};
        u32(sprite, 0x14); u32(sprite + 4, 65536); u32(sprite + 8, 2);
        u32(sprite + 12, 4); u32(sprite + 16, 3);
        u32(sprite + 56, 4); u32(sprite + 60, 4); u32(sprite + 64, 3);
        u32(sprite + 68, 0x40000); u32(sprite + 72, 0x80000);
        u32(sprite + 76, 0xfc0000); u32(sprite + 80, 0x80000);
        u32(sprite + 84, 0xfc0000); u32(sprite + 88, 0xfc0000);
        u32(sprite + 92, 0x0d); memcpy(sprite + 100, "sprite.raw", 10);
        u32(sprite + 116, 0x0f); u32(sprite + 120, 3);
        u32(sprite + 140, 4); u32(sprite + 144, 5); u32(sprite + 148, 6);
        CHECK(tv_model_parse(sprite, sizeof(sprite), &model));
        CHECK(model.face_count == 1 && model.faces[0].masked);
        CHECK(model.faces[0].corners[1].u == 0xfc0000);
        CHECK(model.faces[0].corners[2].v == 0xfc0000);
        tv_model_free(&model);
        u32(sprite + 64, 2);
        CHECK(!tv_model_parse(sprite, sizeof(sprite), &model));
    }
    return 0;
}
