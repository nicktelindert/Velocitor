#include "model.h"

#include <math.h>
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

int main(int argc, char **argv)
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
        unsigned char colored[116] = {0};
        u32(colored, 0x14); u32(colored + 4, 65536); u32(colored + 8, 2);
        u32(colored + 12, 4); u32(colored + 16, 3);
        u32(colored + 56, 0x1f); u32(colored + 60, 4); u32(colored + 64, 3);
        u32(colored + 68, 42); u32(colored + 72, 43); u32(colored + 76, 44);
        u32(colored + 80, 0x06); u32(colored + 84, 3);
        u32(colored + 104, 5); u32(colored + 108, 6); u32(colored + 112, 4);
        CHECK(tv_model_parse(colored, sizeof(colored), &model) == 0);
        {
            unsigned char complete[120] = {0};
            memcpy(complete, colored, sizeof(colored));
            CHECK(tv_model_parse(complete, sizeof(complete), &model));
            CHECK(model.face_count == 1 && !model.faces[0].textured
                  && model.faces[0].color == -299);
            tv_model_free(&model);
            u32(complete + 64, 4);
            CHECK(!tv_model_parse(complete, sizeof(complete), &model));
        }
    }
    {
        unsigned char inherited[sizeof(data)];
        memcpy(inherited, data, sizeof(data));
        memmove(inherited + 56, inherited + 80, sizeof(data) - 80);
        CHECK(tv_model_parse(inherited, sizeof(data) - 24, &model));
        CHECK(model.faces[0].textured && !model.faces[0].texture[0]);
        CHECK(model.faces[0].corners[1].u == 65536);
        tv_model_free(&model);
    }
    {
        unsigned char branches[208] = {0};
        memcpy(branches, data, 140);
        memcpy(branches + 144, data + 80, 60);
        CHECK(tv_model_parse(branches, sizeof(branches), &model));
        CHECK(model.face_count == 2);
        tv_model_free(&model);
        CHECK(!tv_model_parse(branches, sizeof(branches) - 4, &model));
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
        unsigned char tree[180] = {0};
        memcpy(tree, data, 80);
        u32(tree + 80, 0x12); u32(tree + 84, 68);
        memcpy(tree + 88, data + 80, 60);
        u32(tree + 148, 0x0c);
        u32(tree + 168, (uint32_t)-60); u32(tree + 172, (uint32_t)-60);
        const uint32_t opcodes[] = {0x11, 0x15, 0x1e};
        for (size_t i = 0; i < sizeof(opcodes) / sizeof(*opcodes); ++i) {
            u32(tree + 88, opcodes[i]);
            CHECK(tv_model_parse(tree, sizeof(tree), &model));
            CHECK(model.face_count == 1 && model.faces[0].masked == (opcodes[i] == 0x11));
            CHECK(model.faces[0].unlit == (opcodes[i] == 0x11));
            CHECK(model.faces[0].corners[1].u == 65536);
            tv_model_free(&model);
        }
        u32(tree + 84, 12);
        CHECK(!tv_model_parse(tree, sizeof(tree), &model));
        u32(tree + 84, 4096);
        CHECK(!tv_model_parse(tree, sizeof(tree), &model));
        u32(tree + 84, 68);
        CHECK(!tv_model_parse(tree, sizeof(tree) - 8, &model));
        u32(tree + 168, (uint32_t)-1);
        CHECK(!tv_model_parse(tree, sizeof(tree), &model));
    }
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
    /* Opcode 0x1d animated textures preserve native frame list and 16.16 delay,
       while a subsequent 0x0d reverts later faces to static textures. */
    {
        unsigned char anim[360] = {0};
        size_t p = 56;
        u32(anim, 0x14); u32(anim + 4, 4456); u32(anim + 8, 2);
        u32(anim + 12, 0); u32(anim + 16, 3);
        /* 0x1d: count=4, delay=16384 (0.25s = 4 fps) */
        u32(anim + p, 0x1d); p += 4;
        u32(anim + p + 4, 4); u32(anim + p + 12, 16384); p += 24;
        memcpy(anim + p, "f0.raw", 6); p += 32;
        memcpy(anim + p, "f1.raw", 6); p += 32;
        memcpy(anim + p, "f2.raw", 6); p += 32;
        memcpy(anim + p, "f3.raw", 6); p += 32;
        /* face 0 (animated) */
        u32(anim + p, 0x18); u32(anim + p + 4, 3); p += 24;
        u32(anim + p, 0); u32(anim + p + 12, 1); u32(anim + p + 24, 2); p += 36;
        /* static 0x0d overrides 0x1d for face 1 */
        u32(anim + p, 0x0d); memcpy(anim + p + 8, "static.raw", 10); p += 24;
        u32(anim + p, 0x18); u32(anim + p + 4, 3); p += 24;
        u32(anim + p, 0); u32(anim + p + 12, 1); u32(anim + p + 24, 2); p += 36;
        /* trailing 0x00 terminator (4 bytes) -> total 356 */
        CHECK(p + 4 == sizeof(anim));
        CHECK(tv_model_parse(anim, sizeof(anim), &model));
        CHECK(model.animation_count == 1 && model.animations[0].frame_count == 4);
        CHECK(fabs(model.animations[0].frame_delay - 0.25) < 1e-10);
        CHECK(model.face_count == 2 && model.faces[0].animation == 1 && model.faces[1].animation == 0);
        CHECK(strcmp(tv_model_face_texture(&model, &model.faces[0], 0.00), "f0.raw") == 0);
        CHECK(strcmp(tv_model_face_texture(&model, &model.faces[0], 0.24), "f0.raw") == 0);
        CHECK(strcmp(tv_model_face_texture(&model, &model.faces[0], 0.26), "f1.raw") == 0);
        CHECK(strcmp(tv_model_face_texture(&model, &model.faces[0], 0.51), "f2.raw") == 0);
        CHECK(strcmp(tv_model_face_texture(&model, &model.faces[0], 0.76), "f3.raw") == 0);
        CHECK(strcmp(tv_model_face_texture(&model, &model.faces[0], 1.01), "f0.raw") == 0);
        CHECK(strcmp(tv_model_face_texture(&model, &model.faces[1], 0.51), "static.raw") == 0);
        tv_model_free(&model);
    }
    /* Catmull-Rom morph interpolation (GAME.EXE FUN_00040f70). */
    {
        TvModelVertex k0v[] = {{0, 0, 0}}, k1v[] = {{1000, 0, 0}},
                      k2v[] = {{2000, 1000, 0}}, k3v[] = {{1000, 1000, 0}};
        TvModel keys[3] = {
            {.scale = 1, .vertices = k1v, .vertex_count = 1},
            {.scale = 1, .vertices = k2v, .vertex_count = 1},
            {.scale = 1, .vertices = k3v, .vertex_count = 1}
        };
        TvModel morph = {.scale = 1, .vertices = k0v, .vertex_count = 1,
                         .key_count = 4, .key_ticks = 65536.0, .keys = keys};
        TvModelVertex out[1];
        CHECK(tv_model_morph_eval(&morph, 0.0, out) && out[0].x == 0 && out[0].y == 0);
        CHECK(tv_model_morph_eval(&morph, 0.5, out) && out[0].x == 375 && out[0].y == -125);
        CHECK(tv_model_morph_eval(&morph, 1.0, out) && out[0].x == 1000 && out[0].y == 0);
        CHECK(tv_model_morph_eval(&morph, 1.5, out) && out[0].x == 1625 && out[0].y == 500);
        CHECK(tv_model_morph_eval(&morph, 2.0, out) && out[0].x == 2000 && out[0].y == 1000);
    }
    if (argc > 1 && !strcmp(argv[1], "--real-data")) {
        TvPod pod = {0}, startup = {0};
        CHECK(tv_pod_read("TV/CDROM.POD", &pod));
        CHECK(tv_model_load("TV/CDROM.POD", &pod, "HELICOPT.BIN", &model));
        CHECK(model.face_count == 147 && model.animation_count == 1);
        size_t masked = 0;
        for (size_t i = 0; i < model.face_count; ++i) masked += model.faces[i].masked;
        CHECK(masked == 4);
        tv_model_free(&model);
        CHECK(tv_model_load("TV/CDROM.POD", &pod, "RADAR.BIN", &model));
        CHECK(model.face_count > 0);
        tv_model_free(&model);
        tv_pod_free(&pod);
        CHECK(tv_pod_read("TV/STARTUP.POD", &startup));
        CHECK(tv_model_load("TV/STARTUP.POD", &startup, "POWERLAS.BIN", &model));
        CHECK(model.animation_count == 1 && model.animations[0].frame_count == 4);
        CHECK(fabs(model.animations[0].frame_delay - 16384.0 / 65536.0) < 1e-10);
        tv_model_free(&model);
        CHECK(tv_model_load("TV/STARTUP.POD", &startup, "POWERPLA.BIN", &model));
        CHECK(model.animation_count == 1 && model.animations[0].frame_count == 4);
        CHECK(fabs(model.animations[0].frame_delay - 4096.0 / 65536.0) < 1e-10);
        tv_model_free(&model);
        tv_pod_free(&startup);
    }
    return 0;
}
