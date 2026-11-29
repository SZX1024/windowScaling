//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Window Sinc Param
//!DEFAULT 0.5
//!MIN 0
//!MAX 1
//!STEP 0.01
float windowSinc;

//!PARAMETER
//!LABEL Sinc Param
//!DEFAULT 0.825
//!MIN 0
//!MAX 1
//!STEP 0.01
float sinc;

//!PARAMETER
//!LABEL Anti-ringing Strength
//!DEFAULT 0.5
//!MIN 0
//!MAX 1
//!STEP 0.1
float ARStrength;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Jinc.hlsl 机械转换，勿手改。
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

// HLSL Gather4 映射为 OpenGL 4.0+ 硬件 textureGather()（组件顺序 (x,y,z,w) 与 D3D 一致：左下/右下/右上/左上）。
vec4 mpGatherRed(sampler2D t, vec2 uv)   { return textureGather(t, uv, 0); }
vec4 mpGatherGreen(sampler2D t, vec2 uv) { return textureGather(t, uv, 1); }
vec4 mpGatherBlue(sampler2D t, vec2 uv)  { return textureGather(t, uv, 2); }
vec4 mpGatherAlpha(sampler2D t, vec2 uv) { return textureGather(t, uv, 3); }

// MulAdd(x, M, a) = x * M + a（矩阵类型按 MFRxC -> matCxR / f16matCxR 映射）
MF2 MulAdd(MF2 x, MP_MAT2x2 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF2 x, MP_MAT3x2 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF2 x, MP_MAT4x2 y, MF4 a) { return x * y + a; }
MF2 MulAdd(MF3 x, MP_MAT2x3 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF3 x, MP_MAT3x3 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF3 x, MP_MAT4x3 y, MF4 a) { return x * y + a; }
MF2 MulAdd(MF4 x, MP_MAT2x4 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF4 x, MP_MAT3x4 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF4 x, MP_MAT4x4 y, MF4 a) { return x * y + a; }
// HLSL 允许标量累加器（标量到向量广播），例如 MulAdd(x, M, 0.0)
MF2 MulAdd(MF2 x, MP_MAT2x2 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF2 x, MP_MAT3x2 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF2 x, MP_MAT4x2 y, MF a) { return x * y + MF4(a); }
MF2 MulAdd(MF3 x, MP_MAT2x3 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF3 x, MP_MAT3x3 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF3 x, MP_MAT4x3 y, MF a) { return x * y + MF4(a); }
MF2 MulAdd(MF4 x, MP_MAT2x4 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF4 x, MP_MAT3x4 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF4 x, MP_MAT4x4 y, MF a) { return x * y + MF4(a); }

// HLSL dot 标量广播兼容
float mpDot(float a, float b) { return dot(a, b); }
float mpDot(vec2 a, vec2 b)   { return dot(a, b); }
float mpDot(vec2 a, float b)  { return dot(a, vec2(b)); }
float mpDot(float a, vec2 b)  { return dot(vec2(a), b); }
float mpDot(vec3 a, vec3 b)   { return dot(a, b); }
float mpDot(vec3 a, float b)  { return dot(a, vec3(b)); }
float mpDot(float a, vec3 b)  { return dot(vec3(a), b); }
float mpDot(vec4 a, vec4 b)   { return dot(a, b); }
float mpDot(vec4 a, float b)  { return dot(a, vec4(b)); }
float mpDot(float a, vec4 b)  { return dot(vec4(a), b); }
#ifdef MP_FP16
MF mpDot(MF a, MF b)    { return dot(a, b); }
MF mpDot(MF2 a, MF2 b)  { return dot(a, b); }
MF mpDot(MF2 a, MF b)   { return dot(a, MF2(b)); }
MF mpDot(MF a, MF2 b)   { return dot(MF2(a), b); }
MF mpDot(MF3 a, MF3 b)  { return dot(a, b); }
MF mpDot(MF3 a, MF b)   { return dot(a, MF3(b)); }
MF mpDot(MF a, MF3 b)   { return dot(MF3(a), b); }
MF mpDot(MF4 a, MF4 b)  { return dot(a, b); }
MF mpDot(MF4 a, MF b)   { return dot(a, MF4(b)); }
MF mpDot(MF a, MF4 b)   { return dot(MF4(a), b); }
#endif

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
//!BLOCK_SIZE 8
//!NUM_THREADS 64

#define PI 3.1415926535897932384626433832795

#define min4(a, b, c, d) min(min(a, b), min(c, d))
#define max4(a, b, c, d) max(max(a, b), max(c, d))


float d(float2 pt1, float2 pt2) {
    float2 v = pt2 - pt1;
    return sqrt(mpDot(v, v));
}


float4 resampler(float4 x, float wa, float wb) {
    return (x == float4(0.0, 0.0, 0.0, 0.0))
        ? float4(wa * wb, wa * wb, wa * wb, wa * wb)
        : sin(x * wa) * sin(x * wb) * (1.0 / (x * x));
}


void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = Rmp8x8(threadId.x) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();

    float2 dx = float2(1.0, 0.0);
    float2 dy = float2(0.0, 1.0);

    float2 pc = (gxy + 0.5) * GetOutputPt() * GetInputSize();
    float2 tc = floor(pc - 0.5) + 0.5;

    float wa = windowSinc * PI;
    float wb = sinc * PI;
    mat4x4 weights = mat4x4(resampler(float4(d(pc, tc - dx - dy), d(pc, tc - dy), d(pc, tc + dx - dy), d(pc, tc + 2.0 * dx - dy)), wa, wb), resampler(float4(d(pc, tc - dx), d(pc, tc), d(pc, tc + dx), d(pc, tc + 2.0 * dx)), wa, wb), resampler(float4(d(pc, tc - dx + dy), d(pc, tc + dy), d(pc, tc + dx + dy), d(pc, tc + 2.0 * dx + dy)), wa, wb), resampler(float4(d(pc, tc - dx + 2.0 * dy), d(pc, tc + 2.0 * dy), d(pc, tc + dx + 2.0 * dy), d(pc, tc + 2.0 * dx + 2.0 * dy)), wa, wb));

    tc -= 0.5;

    float3 src[4][4];

    
    for (uint i = 0; i <= 2; i += 2) {
        
        for (uint j = 0; j <= 2; j += 2) {
            float2 tpos = (tc + uint2(i, j)) * inputPt;
            const float4 sr = mpGatherRed(INPUT, tpos);
            const float4 sg = mpGatherGreen(INPUT, tpos);
            const float4 sb = mpGatherBlue(INPUT, tpos);

            // w z
            // x y
            src[i][j] = float3(sr.w, sg.w, sb.w);
            src[i][j + 1] = float3(sr.x, sg.x, sb.x);
            src[i + 1][j] = float3(sr.z, sg.z, sb.z);
            src[i + 1][j + 1] = float3(sr.y, sg.y, sb.y);
        }
    }

    float3 color = MulAdd(weights[0], mat3x4(src[0][0], src[1][0], src[2][0], src[3][0]), 0.0);
    color = MulAdd(weights[1], mat3x4(src[0][1], src[1][1], src[2][1], src[3][1]), color);
    color = MulAdd(weights[2], mat3x4(src[0][2], src[1][2], src[2][2], src[3][2]), color);
    color = MulAdd(weights[3], mat3x4(src[0][3], src[2][3], src[2][3], src[3][3]), color);
    color *= (1.0 / (mpDot(((weights) * (float4(1, 1, 1, 1))), 1)));

    // 抗振铃
    // Get min/max samples
    float3 min_sample = min4(src[1][1], src[2][1], src[1][2], src[2][2]);
    float3 max_sample = max4(src[1][1], src[2][1], src[1][2], src[2][2]);
    color = mpMix(color, clamp(color, min_sample, max_sample), ARStrength);

    // final sum and weight normalization
    mpStore(OUTPUT, ivec2(gxy), float4(color, 1));
}
