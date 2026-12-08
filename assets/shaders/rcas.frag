#version 450

/* The AMD FSR1 RCAS kernel: the 5-tap contrast-adaptive sharpening with the
   noise detection, an exact GLSL port of the verified CPU kernel in
   src/photex/render/xbrz_enhance.cpp (FsrRcasH, mild 0.5 stops). The edges
   wrap so tiling textures stay seamless. Operates on the same 0-255 scale
   as the CPU port. */

layout(set = 2, binding = 0) uniform sampler2D source_image;
layout(set = 3, binding = 0) uniform Parameters {
    vec4 source;   /* XY: source width/height, ZW: unused. */
    vec4 params;   /* X: the sharpness in stops (0 maximum, higher milder). */
};
layout(location = 0) out vec4 color;

vec3 channel(ivec2 position)
{
    ivec2 size = ivec2(source.xy);
    return texelFetch(source_image, (position % size + size) % size, 0).rgb * 255.0;
}

float luma(vec3 pixel)
{
    /* The luma times two, as in FsrRcasH. */
    return pixel.b * 0.5 + (pixel.r * 0.5 + pixel.g);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float sharp = exp2(-params.x);
    const float limit = 0.25 - 1.0 / 16.0;  /* FSR_RCAS_LIMIT */
    vec3 e = channel(pixel);
    vec3 b = channel(pixel + ivec2(0, -1));
    vec3 d = channel(pixel + ivec2(-1, 0));
    vec3 f = channel(pixel + ivec2(1, 0));
    vec3 h = channel(pixel + ivec2(0, 1));
    float bL = luma(b), dL = luma(d), eL = luma(e);
    float fL = luma(f), hL = luma(h);
    /* Noise detection: the local contrast against the ring range. */
    float nz = 0.25 * (bL + dL + fL + hL) - eL;
    float highest = max(max(bL, dL), max(max(eL, fL), hL));
    float lowest = min(min(bL, dL), min(min(eL, fL), hL));
    nz = clamp(abs(nz) / (highest - lowest + 1e-6), 0.0, 1.0);
    nz = -0.5 * nz + 1.0;
    vec3 mn4 = min(min(b, d), min(f, h));
    vec3 mx4 = max(max(b, d), max(f, h));
    vec3 hitMin = min(mn4, e) / (4.0 * mx4);
    vec3 hitMax = (1.0 - max(mx4, e)) / (4.0 * mn4 - 4.0);
    vec3 lobe = max(-hitMin, hitMax);
    lobe = clamp(lobe, -limit, 0.0) * sharp * nz;
    vec3 value = (lobe * (b + d + h + f) + e) / (4.0 * lobe + 1.0);
    float alpha = texelFetch(source_image, pixel, 0).a;
    color = vec4(clamp(value, 0.0, 255.0) / 255.0, alpha);
}
