#version 450

/* The edge-directed upscale pass: detect the dominant edge per source pixel,
   then blend along that edge and snap across it. A faithful port of the
   ScaleFX-style research pass in tools/scalefx_preview.c, operating on the
   same 0-255 scale with the same 10.0 threshold. Sampling wraps so tiling
   textures stay seamless. */

layout(set = 2, binding = 0) uniform sampler2D source_image;
layout(set = 3, binding = 0) uniform Parameters {
    vec4 source;   /* XY: source width/height, ZW: unused. */
    vec4 params;   /* X: the upscale factor, Y: the edge threshold. */
};
layout(location = 0) out vec4 color;

vec4 texel(ivec2 position)
{
    ivec2 size = ivec2(source.xy);
    return texelFetch(source_image, (position % size + size) % size, 0) * 255.0;
}

float luma(vec4 pixel)
{
    return 0.299 * pixel.r + 0.587 * pixel.g + 0.114 * pixel.b;
}

vec4 bilinear(vec2 position)
{
    vec2 base = floor(position);
    vec2 fraction = position - base;
    vec4 value = vec4(0.0);
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 2; ++col)
            value += texel(ivec2(base) + ivec2(col, row))
                * ((col != 0 ? fraction.x : 1.0 - fraction.x)
                * (row != 0 ? fraction.y : 1.0 - fraction.y));
    return value;
}

void main()
{
    ivec2 out_pixel = ivec2(gl_FragCoord.xy);
    vec2 position = (vec2(out_pixel) + 0.5) / params.x - 0.5;
    vec2 base = floor(position);
    vec2 fraction = position - base;
    ivec2 x = ivec2(base);
    float ex = abs(luma(texel(x + ivec2(1, 0))) - luma(texel(x - ivec2(1, 0))));
    float ey = abs(luma(texel(x + ivec2(0, 1))) - luma(texel(x - ivec2(0, 1))));
    float ed = abs(luma(texel(x + ivec2(1, 1))) - luma(texel(x - ivec2(1, 1))));
    float en = abs(luma(texel(x + ivec2(1, -1))) - luma(texel(x - ivec2(1, -1))));
    vec4 value;
    float threshold = params.y;
    if (ex > threshold && ex >= ey && ex >= ed && ex >= en) {
        /* A vertical edge: snap across it, blend along it. */
        value = bilinear(vec2(base.x + (fraction.x < 0.5 ? 0.0 : 1.0), position.y));
    } else if (ey > threshold && ey >= ed && ey >= en) {
        /* A horizontal edge: snap across it, blend along it. */
        value = bilinear(vec2(position.x, base.y + (fraction.y < 0.5 ? 0.0 : 1.0)));
    } else if (ed > threshold && ed >= en) {
        /* A NW-SE edge: blend along the edge diagonal. */
        float along = (fraction.x + fraction.y) / 2;
        vec4 a = bilinear(vec2(base.x - 1 + 2 * along, base.y - 1 + 2 * along));
        vec4 b = bilinear(vec2(base.x + 2 - 2 * along, base.y + 2 - 2 * along));
        value = along < 0.5 ? a : b;
    } else if (en > threshold) {
        /* A NE-SW edge: blend along the edge diagonal. */
        float along = (fraction.x + (1 - fraction.y)) / 2;
        vec4 a = bilinear(vec2(base.x - 1 + 2 * along, base.y + 2 - 2 * along));
        vec4 b = bilinear(vec2(base.x + 2 - 2 * along, base.y - 1 + 2 * along));
        value = along < 0.5 ? a : b;
    } else {
        /* No dominant edge: plain bilinear. */
        value = bilinear(position);
    }
    /* Alpha snaps to the nearest source texel so masked pixel art keeps
       crisp transparent edges. */
    float alpha = texel(ivec2(floor(position + 0.5))).a;
    color = vec4(clamp(value.rgb, 0.0, 255.0) / 255.0, alpha / 255.0);
}
