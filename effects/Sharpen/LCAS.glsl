//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Sharpness
//!DEFAULT 0.5
//!MIN 0
//!MAX 1
//!STEP 0.01
float sharpness;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Sharpen/LCAS.hlsl 机械转换，勿手改。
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
//!BLOCK_SIZE 16
//!NUM_THREADS 64

float3 LCAS(uint2 ip, float peak) {

    float2 pos = (ip + 0.5) * GetOutputPt();
    float2 inputPt = GetInputPt();

    // fetch a 3x3 neighborhood around the pixel 'e',
    //    a b c
    //    d(e)f
    //    g h i
    float3 a = textureLod(INPUT, pos + float2(-inputPt.x, -inputPt.y), 0.0).rgb;
    float3 b = textureLod(INPUT, pos + float2(0, -inputPt.y), 0.0).rgb;
    float3 c = textureLod(INPUT, pos + float2(inputPt.x, -inputPt.y), 0.0).rgb;
    float3 d = textureLod(INPUT, pos + float2(-inputPt.x, 0), 0.0).rgb;
    float3 f = textureLod(INPUT, pos + float2(inputPt.x, 0), 0.0).rgb;
    float3 g = textureLod(INPUT, pos + float2(-inputPt.x, inputPt.y), 0.0).rgb;
    float3 h = textureLod(INPUT, pos + float2(0, inputPt.y), 0.0).rgb;
    float3 i = textureLod(INPUT, pos + float2(inputPt.x, inputPt.y), 0.0).rgb;

    float3 x = a + c + g + i;
    float3 y = b + d + f + h;

    float3 e = textureLod(INPUT, pos + float2(inputPt.x * 0.25, inputPt.y * 0.5), 0.0).rgb;
    e += textureLod(INPUT, pos + float2(-inputPt.x * 0.25, -inputPt.y * 0.5), 0.0).rgb;
    e += textureLod(INPUT, pos + float2(inputPt.x * 0.5, -inputPt.y * 0.25), 0.0).rgb;
    e += textureLod(INPUT, pos + float2(-inputPt.x * 0.5, inputPt.y * 0.25), 0.0).rgb;
    e /= 4;

    // Soft min and max.
    //  a b c
    //  d e f
    //  g h i
    float3 mnRGB = min(min(min(min(d, e), min(f, b)), h), min(min(a, i), min(c, g)));

    float3 mxRGB = max(max(max(max(d, e), max(f, b)), h), max(max(a, i), max(c, g)));

    // Shaping amount of sharpening.
    float3 wRGB = sqrt(min(mnRGB, 1.0 - mxRGB) / mxRGB) * peak;

    // Filter shape.
    //  w w w
    //  w 1 w
    //  w w w
    float3 color = ((x + y) * wRGB + (e * 5.0 - (x + y * 2.0 + e * 4.0) / 4.0)) / (1.0 + 8.0 * wRGB);
    return (color + clamp(color, mnRGB, mxRGB) * 4.0) / 5.0;
}


void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = blockStart + Rmp8x8(threadId.x);

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    const float peak = mpMix(0, -0.1111111111111111, sharpness);

    mpStore(OUTPUT, ivec2(gxy), float4(LCAS(gxy, peak), 1));

    gxy.x += 8u;
    mpStore(OUTPUT, ivec2(gxy), float4(LCAS(gxy, peak), 1));

    gxy.y += 8u;
    mpStore(OUTPUT, ivec2(gxy), float4(LCAS(gxy, peak), 1));

    gxy.x -= 8u;
    mpStore(OUTPUT, ivec2(gxy), float4(LCAS(gxy, peak), 1));
}
