#version 450
#extension GL_GOOGLE_include_directive : require

/* FSR1 RCAS frame sharpening: the AMD FidelityFX-FSR1 reference (MIT, see
   ffx/ffx_fsr1.h) sharpens the EASU-upscaled frame at the output
   resolution. The alpha channel passes through untouched. */
#define A_GPU 1
#define A_GLSL 1
#define FSR_RCAS_F 1
#define FSR_RCAS_PASSTHROUGH_ALPHA 1
#include "ffx/ffx_a.h"
#include "ffx/ffx_fsr1.h"

layout(set = 2, binding = 0) uniform sampler2D color_image;
layout(set = 3, binding = 0) uniform Constants { uvec4 con; };
layout(location = 0) out vec4 color;

AF4 FsrRcasLoadF(ASU2 p){return texelFetch(color_image, ASU2(p), 0);}
void FsrRcasInputF(inout AF1 r,inout AF1 g,inout AF1 b){}

void main()
{
    AF1 pixR, pixG, pixB, pixA;
    FsrRcasF(pixR, pixG, pixB, pixA, AU2(gl_FragCoord.xy), con);
    color = vec4(pixR, pixG, pixB, pixA);
}
