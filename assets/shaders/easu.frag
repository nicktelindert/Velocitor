#version 450
#extension GL_GOOGLE_include_directive : require

/* FSR1 EASU frame upscale: the AMD FidelityFX-FSR1 reference (MIT, see
   ffx/ffx_fsr1.h) runs on the low-resolution 3D frame and upscales it to
   the window size. The scene colour is premultiplied, so the alpha channel
   (the transparent sky) is upscaled with bilinear filtering separately and
   the premultiplied RGB passes through EASU unchanged in behaviour. */
#define A_GPU 1
#define A_GLSL 1
#define FSR_EASU_F 1
#include "ffx/ffx_a.h"
#include "ffx/ffx_fsr1.h"

layout(set = 2, binding = 0) uniform sampler2D color_image;
layout(set = 3, binding = 0) uniform Constants { uvec4 con0, con1, con2, con3; };
layout(location = 0) out vec4 color;

AF4 FsrEasuRF(AF2 p){return AF4(textureGather(color_image, p, 0));}
AF4 FsrEasuGF(AF2 p){return AF4(textureGather(color_image, p, 1));}
AF4 FsrEasuBF(AF2 p){return AF4(textureGather(color_image, p, 2));}

void main()
{
    AF3 pix;
    FsrEasuF(pix, AU2(gl_FragCoord.xy), con0, con1, con2, con3);
    /* The continuous source position of this output pixel centre, in texel
       space: con0.xy is the output-to-input scale and con0.zw carries the
       half-texel centring. */
    vec2 source = (gl_FragCoord.xy - 0.5) * uintBitsToFloat(con0.xy)
                + uintBitsToFloat(con0.zw) + 0.5;
    vec2 st = source - 0.5;
    ivec2 size = textureSize(color_image, 0);
    ivec2 base = ivec2(floor(st)), top = min(base + 1, size - 1);
    vec2 f = fract(st);
    float alpha = mix(mix(texelFetch(color_image, clamp(base, ivec2(0), size - 1), 0).a,
                          texelFetch(color_image, ivec2(top.x, base.y), 0).a, f.x),
                      mix(texelFetch(color_image, ivec2(base.x, top.y), 0).a,
                          texelFetch(color_image, top, 0).a, f.x), f.y);
    color = vec4(pix, alpha);
}
