#version 450

/* Sharp-bilinear 2D UI upscale pass: prescales texel coordinates by the
   integer display factor before 4-tap premultiplied interpolation, keeping
   320x200 bitmap glyphs and artwork crisp without uneven nearest-neighbour
   pixel steps at non-integer window resolutions. The source is the 320x200
   UI target read back to the CPU (top-down rows) and re-uploaded, so
   texelFetch row 0 is the top row. */

layout(set = 2, binding = 0) uniform sampler2D ui_image;
layout(set = 3, binding = 0) uniform UiTransform {
    vec4 dst_rect;
    vec4 src_scale;
};
layout(location = 0) out vec4 color;

void main()
{
    vec2 pos = gl_FragCoord.xy;
    if (pos.x < dst_rect.x || pos.y < dst_rect.y
        || pos.x >= dst_rect.x + dst_rect.z || pos.y >= dst_rect.y + dst_rect.w) {
        color = vec4(0.0);
        return;
    }
    ivec2 size = textureSize(ui_image, 0);
    vec2 uv = (pos - dst_rect.xy) / dst_rect.zw;
    vec2 texel = uv * src_scale.xy - 0.5;
    ivec2 base = ivec2(floor(texel));
    vec2 f = fract(texel);
    vec2 sf = clamp((f - 0.5) * src_scale.zw + 0.5, 0.0, 1.0);
    ivec2 p00 = clamp(base, ivec2(0), size - 1);
    ivec2 p10 = clamp(base + ivec2(1, 0), ivec2(0), size - 1);
    ivec2 p01 = clamp(base + ivec2(0, 1), ivec2(0), size - 1);
    ivec2 p11 = clamp(base + ivec2(1, 1), ivec2(0), size - 1);
    vec4 top = mix(texelFetch(ui_image, p00, 0), texelFetch(ui_image, p10, 0), sf.x);
    vec4 bottom = mix(texelFetch(ui_image, p01, 0), texelFetch(ui_image, p11, 0), sf.x);
    color = mix(top, bottom, sf.y);
}
