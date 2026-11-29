//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Phosphor
//!DEFAULT 1
//!MIN 0
//!MAX 1
//!STEP 1
int phosphor;

//!PARAMETER
//!LABEL Vertical Scanlines
//!DEFAULT 0
//!MIN 0
//!MAX 1
//!STEP 1
int vScanlines;

//!PARAMETER
//!LABEL Input Gamma
//!DEFAULT 2.5
//!MIN 0
//!MAX 5
//!STEP 0.01
float inputGamma;

//!PARAMETER
//!LABEL Output Gamma
//!DEFAULT 2.2
//!MIN 0
//!MAX 5
//!STEP 0.01
float outputGamma;

//!PARAMETER
//!LABEL Sharpness
//!DEFAULT 1
//!MIN 1
//!MAX 5
//!STEP 1
int sharpness;

//!PARAMETER
//!LABEL Color Boost
//!DEFAULT 1.5
//!MIN 1
//!MAX 2
//!STEP 0.01
float colorBoost;

//!PARAMETER
//!LABEL Red Boost
//!DEFAULT 1
//!MIN 1
//!MAX 2
//!STEP 0.01
float redBoost;

//!PARAMETER
//!LABEL Green Boost
//!DEFAULT 1
//!MIN 1
//!MAX 2
//!STEP 0.01
float greenBoost;

//!PARAMETER
//!LABEL Blue Boost
//!DEFAULT 1
//!MIN 1
//!MAX 2
//!STEP 0.01
float blueBoost;

//!PARAMETER
//!LABEL Scanline Strength
//!DEFAULT 0.5
//!MIN 0
//!MAX 1
//!STEP 0.01
float scanlinesStrength;

//!PARAMETER
//!LABEL Min Beam Width
//!DEFAULT 0.86
//!MIN 0
//!MAX 1
//!STEP 0.01
float beamMinWidth;

//!PARAMETER
//!LABEL Max Beam Width
//!DEFAULT 1
//!MIN 0
//!MAX 1
//!STEP 0.01
float beamMaxWidth;

//!PARAMETER
//!LABEL Anti-Ringing
//!DEFAULT 0.8
//!MIN 0
//!MAX 1
//!STEP 0.01
float crtAntiRinging;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/CRT/CRT_Hyllian.hlsl 机械转换，勿手改。
// 手工修订：见 tools/hlsl2glsl.py 的 FIXUPS 表（本文件 0 处）。

// ---- HLSL 兼容层（tools/hlsl2glsl.py 注入，对应 docs/MAGPIEFX-GLSL.md §7）----
#ifndef MF
#define MF float
#endif
#ifndef MP_MAT2x2
#define MP_MAT2x2 mat2x2
#define MP_MAT3x2 mat3x2
#define MP_MAT4x2 mat4x2
#define MP_MAT2x3 mat2x3
#define MP_MAT3x3 mat3x3
#define MP_MAT4x3 mat4x3
#define MP_MAT2x4 mat2x4
#define MP_MAT3x4 mat3x4
#define MP_MAT4x4 mat4x4
#endif

// 纹理写入：越界写丢弃（等价 D3D 对 RWTexture2D 越界写的处理）
void mpStore(writeonly image2D dst, ivec2 p, vec4 v)
{
    if (all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, ivec2(imageSize(dst))))) {
        imageStore(dst, p, v);
    }
}
void mpStore(writeonly image2D dst, ivec2 p, vec3 v) { mpStore(dst, p, vec4(v, 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, vec2 v) { mpStore(dst, p, vec4(v, 0.0, 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, float v) { mpStore(dst, p, vec4(v, 0.0, 0.0, 0.0)); }
#ifdef MP_FP16
void mpStore(writeonly image2D dst, ivec2 p, MF4 v) { mpStore(dst, p, vec4(v)); }
void mpStore(writeonly image2D dst, ivec2 p, MF3 v) { mpStore(dst, p, vec4(vec3(v), 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, MF2 v) { mpStore(dst, p, vec4(vec2(v), 0.0, 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, MF v)  { mpStore(dst, p, vec4(float(v), 0.0, 0.0, 0.0)); }
#endif

// HLSL pow 标量指数广播兼容
float mpPow(float a, float b) { return pow(a, b); }
vec2  mpPow(vec2 a, vec2 b)   { return pow(a, b); }
vec2  mpPow(vec2 a, float b)  { return pow(a, vec2(b)); }
vec3  mpPow(vec3 a, vec3 b)   { return pow(a, b); }
vec3  mpPow(vec3 a, float b)  { return pow(a, vec3(b)); }
vec4  mpPow(vec4 a, vec4 b)   { return pow(a, b); }
vec4  mpPow(vec4 a, float b)  { return pow(a, vec4(b)); }

// HLSL lerp 标量/向量混合兼容
float mpMix(float a, float b, float t) { return mix(a, b, t); }
float mpMix(float a, float b, bool t)  { return t ? b : a; }
vec2  mpMix(vec2 a, vec2 b, float t)   { return mix(a, b, t); }
vec2  mpMix(vec2 a, vec2 b, vec2 t)    { return mix(a, b, t); }
vec2  mpMix(float a, float b, vec2 t)  { return mix(vec2(a), vec2(b), t); }
vec2  mpMix(float a, vec2 b, float t)  { return mix(vec2(a), b, t); }
vec2  mpMix(vec2 a, float b, float t)  { return mix(a, vec2(b), t); }
vec2  mpMix(float a, vec2 b, vec2 t)   { return mix(vec2(a), b, t); }
vec2  mpMix(vec2 a, float b, vec2 t)   { return mix(a, vec2(b), t); }
vec3  mpMix(vec3 a, vec3 b, float t)   { return mix(a, b, t); }
vec3  mpMix(vec3 a, vec3 b, vec3 t)    { return mix(a, b, t); }
vec3  mpMix(float a, float b, vec3 t)  { return mix(vec3(a), vec3(b), t); }
vec3  mpMix(float a, vec3 b, float t)  { return mix(vec3(a), b, t); }
vec3  mpMix(vec3 a, float b, float t)  { return mix(a, vec3(b), t); }
vec3  mpMix(float a, vec3 b, vec3 t)   { return mix(vec3(a), b, t); }
vec3  mpMix(vec3 a, float b, vec3 t)   { return mix(a, vec3(b), t); }
vec4  mpMix(vec4 a, vec4 b, float t)   { return mix(a, b, t); }
vec4  mpMix(vec4 a, vec4 b, vec4 t)    { return mix(a, b, t); }
vec4  mpMix(float a, float b, vec4 t)  { return mix(vec4(a), vec4(b), t); }
vec4  mpMix(float a, vec4 b, float t)  { return mix(vec4(a), b, t); }
vec4  mpMix(vec4 a, float b, float t)  { return mix(a, vec4(b), t); }
vec4  mpMix(float a, vec4 b, vec4 t)   { return mix(vec4(a), b, t); }
vec4  mpMix(vec4 a, float b, vec4 t)   { return mix(a, vec4(b), t); }

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1



#define GAMMA_IN(color)     mpPow(color, float3(inputGamma, inputGamma, inputGamma))
#define GAMMA_OUT(color)    mpPow(color, float3(1.0 / outputGamma, 1.0 / outputGamma, 1.0 / outputGamma))

// Horizontal cubic mp_filter.

// Some known filters use these values:

//    B = 0.0, C = 0.0  =>  Hermite cubic mp_filter.
//    B = 1.0, C = 0.0  =>  Cubic B-Spline mp_filter.
//    B = 0.0, C = 0.5  =>  Catmull-Rom Spline mp_filter. This is the default used in this shader.
//    B = C = 1.0/3.0   =>  Mitchell-Netravali cubic mp_filter.
//    B = 0.3782, C = 0.3109  =>  Robidoux mp_filter.
//    B = 0.2620, C = 0.3690  =>  Robidoux Sharp mp_filter.
//    B = 0.36, C = 0.28  =>  My best config for ringing elimination in pixel art (Hyllian).


// For more info, see: http://www.imagemagick.org/Usage/img_diagrams/cubic_survey.gif

// Change these params to configure the horizontal mp_filter.
const float  B = 0.0;
const float  C = 0.5;

const mat4x4 invX = mat4x4((-B - 6.0 * C) / 6.0, (12.0 - 9.0 * B - 6.0 * C) / 6.0, -(12.0 - 9.0 * B - 6.0 * C) / 6.0, (B + 6.0 * C) / 6.0, (3.0 * B + 12.0 * C) / 6.0, (-18.0 + 12.0 * B + 6.0 * C) / 6.0, (18.0 - 15.0 * B - 12.0 * C) / 6.0, -C, (-3.0 * B - 6.0 * C) / 6.0, 0.0, (3.0 * B + 6.0 * C) / 6.0, 0.0, B / 6.0, (6.0 - 2.0 * B) / 6.0, B / 6.0, 0.0);

float4 Pass1_PS(float2 pos) {
    uint2 inputSize = GetInputSize();
    uint2 outputSize = GetOutputSize();
    float3 color;

    float2 TextureSize = float2(sharpness * inputSize.x, inputSize.y);

    float2 dx = mpMix(float2(1.0 / TextureSize.x, 0.0), float2(0.0, 1.0 / TextureSize.y), vScanlines);
    float2 dy = mpMix(float2(0.0, 1.0 / TextureSize.y), float2(1.0 / TextureSize.x, 0.0), vScanlines);

    float2 pix_coord = pos * TextureSize + float2(-0.5, 0.5);

    float2 tc = mpMix((floor(pix_coord) + float2(0.5, 0.5)) / TextureSize, (floor(pix_coord) + float2(1.0, -0.5)) / TextureSize, vScanlines);

    float2 fp = mpMix(fract(pix_coord), fract(pix_coord.yx), vScanlines);

    float3 c00 = GAMMA_IN(textureLod(INPUT, tc - dx - dy, 0.0).xyz);
    float3 c01 = GAMMA_IN(textureLod(INPUT, tc - dy, 0.0).xyz);
    float3 c02 = GAMMA_IN(textureLod(INPUT, tc + dx - dy, 0.0).xyz);
    float3 c03 = GAMMA_IN(textureLod(INPUT, tc + 2.0 * dx - dy, 0.0).xyz);
    float3 c10 = GAMMA_IN(textureLod(INPUT, tc - dx, 0.0).xyz);
    float3 c11 = GAMMA_IN(textureLod(INPUT, tc, 0.0).xyz);
    float3 c12 = GAMMA_IN(textureLod(INPUT, tc + dx, 0.0).xyz);
    float3 c13 = GAMMA_IN(textureLod(INPUT, tc + 2.0 * dx, 0.0).xyz);

    //  Get min/max samples
    float3 min_sample = min(min(c01, c11), min(c02, c12));
    float3 max_sample = max(max(c01, c11), max(c02, c12));

    mat3x4 color_matrix0 = mat3x4(c00, c01, c02, c03);
    mat3x4 color_matrix1 = mat3x4(c10, c11, c12, c13);

    float4 invX_Px = ((invX) * (float4(fp.x * fp.x * fp.x, fp.x * fp.x, fp.x, 1.0)));
    float3 color0 = ((invX_Px) * (color_matrix0));
    float3 color1 = ((invX_Px) * (color_matrix1));

    // Anti-ringing
    float3 aux = color0;
    color0 = clamp(color0, min_sample, max_sample);
    color0 = mpMix(aux, color0, crtAntiRinging);
    aux = color1;
    color1 = clamp(color1, min_sample, max_sample);
    color1 = mpMix(aux, color1, crtAntiRinging);

    float pos0 = fp.y;
    float pos1 = 1 - fp.y;

    float3 lum0 = mpMix(beamMinWidth, beamMaxWidth, color0);
    float3 lum1 = mpMix(beamMinWidth, beamMaxWidth, color1);

    float3 d0 = clamp(pos0 / (lum0 + 0.0000001), 0.0, 1.0);
    float3 d1 = clamp(pos1 / (lum1 + 0.0000001), 0.0, 1.0);

    d0 = exp(-10.0 * scanlinesStrength * d0 * d0);
    d1 = exp(-10.0 * scanlinesStrength * d1 * d1);

    color = clamp(color0 * d0 + color1 * d1, 0.0, 1.0);

    color *= colorBoost * float3(redBoost, greenBoost, blueBoost);

    float mod_factor = mpMix(pos.x * outputSize.x, pos.y * outputSize.y, vScanlines);

    float3 dotMaskWeights = mpMix(float3(1.0, 0.7, 1.0), float3(0.7, 1.0, 0.7), floor(mod(mod_factor, 2.0)));

    color.rgb *= mpMix(1.0, dotMaskWeights, phosphor);

    color = GAMMA_OUT(color);

    return float4(color, 1.0);
}


void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(OUTPUT, ivec2(mpP), Pass1_PS(mpPos));
}
