//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!DEFAULT 2.0
//!MIN 0
//!MAX 8
//!STEP 0.01
float sstr;

//!PARAMETER
//!DEFAULT 0.9
//!MIN 0
//!MAX 2
//!STEP 0.01
float cstr;

//!PARAMETER
//!DEFAULT 0.19
//!MIN 0
//!MAX 1
//!STEP 0.01
float xstr;

//!PARAMETER
//!DEFAULT 0.25
//!MIN 0
//!MAX 1
//!STEP 0.01
float xrep;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
Texture2D OUTPUT;

//!TEXTURE
//!WIDTH OUTPUT_WIDTH
//!HEIGHT OUTPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D tex1;

//!TEXTURE
//!WIDTH OUTPUT_WIDTH
//!HEIGHT OUTPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D tex2;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE tex1
SamplerState sam_2;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE tex2
SamplerState sam_3;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Sharpen/FineSharp.hlsl 机械转换，勿手改。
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
//!DESC RemoveGrain11
//!IN INPUT
//!OUT tex1
//!BLOCK_SIZE 16
//!NUM_THREADS 64


#define _mp_RGBtoYUV(Kb,Kr) mat3x3(float3(Kr, 1 - Kr - Kb, Kb), float3(-Kr, Kr + Kb - 1, 1 - Kb) / (2*(1 - Kb)), float3(1 - Kr, Kr + Kb - 1, -Kb) / (2*(1 - Kr)))
#define RGBtoYUV (GetInputSize().y <= 576 ? _mp_RGBtoYUV(0.114, 0.299) : _mp_RGBtoYUV(0.0722, 0.2126))

void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    float3 src[4][4];
    
    for (i = 0; i < 3; i += 2) {
        
        for (j = 0; j < 3; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const float4 sr = mpGatherRed(INPUT, tpos);
            const float4 sg = mpGatherGreen(INPUT, tpos);
            const float4 sb = mpGatherBlue(INPUT, tpos);

            // w z
            // x y
            src[i][j] = ((RGBtoYUV) * (float3(sr.w, sg.w, sb.w))) + float3(0, 0.5, 0.5);
            src[i][j + 1] = ((RGBtoYUV) * (float3(sr.x, sg.x, sb.x))) + float3(0, 0.5, 0.5);
            src[i + 1][j] = ((RGBtoYUV) * (float3(sr.z, sg.z, sb.z))) + float3(0, 0.5, 0.5);
            src[i + 1][j + 1] = ((RGBtoYUV) * (float3(sr.y, sg.y, sb.y))) + float3(0, 0.5, 0.5);
        }
    }

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            float4 o = src[i][j].rgbr;

            o.x += o.x;
            o.x += src[i][j - 1].x + src[i - 1][j].x + src[i + 1][j].x + src[i][j + 1].x;
            o.x += o.x;
            o.x += src[i - 1][j - 1].x + src[i + 1][j - 1].x + src[i - 1][j + 1].x + src[i + 1][j + 1].x;
            o.x *= 0.0625;

            mpStore(tex1, ivec2(gxy + uint2(i - 1, j - 1)), o);
        }
    }
}

//!PASS 2
//!DESC RemoveGrain4
//!IN tex1
//!OUT tex2
//!BLOCK_SIZE 16
//!NUM_THREADS 64

// The variables passed to these median macros will be swapped around as part of the process. A temporary variable t of the same type is also required.
#define sort(a1,a2)                         (t=min(a1,a2),a2=max(a1,a2),a1=t)
#define median3(a1,a2,a3)                   (sort(a2,a3),sort(a1,a2),min(a2,a3))
#define median5(a1,a2,a3,a4,a5)             (sort(a1,a2),sort(a3,a4),sort(a1,a3),sort(a2,a4),median3(a2,a3,a5))
#define median9(a1,a2,a3,a4,a5,a6,a7,a8,a9) (sort(a1,a2),sort(a3,a4),sort(a5,a6),sort(a7,a8),\
                                             sort(a1,a3),sort(a5,a7),sort(a1,a5),sort(a3,a5),sort(a3,a7),\
                                             sort(a2,a4),sort(a6,a8),sort(a4,a8),sort(a4,a6),sort(a2,a6),median5(a2,a4,a5,a7,a9))

void Pass2(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    float4 src[4][4];
    
    for (i = 0; i < 3; i += 2) {
        
        for (j = 0; j < 3; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const float4 sr = mpGatherRed(tex1, tpos);

            // w z
            // x y
            src[i][j].r = sr.w;
            src[i][j + 1].r = sr.x;
            src[i + 1][j].r = sr.z;
            src[i + 1][j + 1].r = sr.y;
        }
    }

    float2 tpos = (gxy + 1) * inputPt;
    const float4 sg = mpGatherGreen(tex1, tpos);
    const float4 sb = mpGatherBlue(tex1, tpos);
    const float4 sa = mpGatherAlpha(tex1, tpos);
    src[1][1].gba = float3(sg.w, sb.w, sa.w);
    src[1][2].gba = float3(sg.x, sb.x, sa.x);
    src[2][1].gba = float3(sg.z, sb.z, sa.z);
    src[2][2].gba = float3(sg.y, sb.y, sa.y);

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            float4 o = src[i][j];

            o.x += o.x;
            o.x += src[i][j - 1].x + src[i - 1][j].x + src[i + 1][j].x + src[i][j + 1].x;
            o.x += o.x;
            o.x += src[i - 1][j - 1].x + src[i + 1][j - 1].x + src[i - 1][j + 1].x + src[i + 1][j + 1].x;
            o.x *= 0.0625;

            float t;
            float t1 = src[i - 1][j - 1].x;
            float t2 = src[i][j - 1].x;
            float t3 = src[i + 1][j - 1].x;
            float t4 = src[i - 1][j].x;
            float t5 = o.x;
            float t6 = src[i + 1][j].x;
            float t7 = src[i - 1][j + 1].x;
            float t8 = src[i][j + 1].x;
            float t9 = src[i + 1][j + 1].x;
            o.x = median9(t1, t2, t3, t4, t5, t6, t7, t8, t9);

            mpStore(tex2, ivec2(gxy + uint2(i - 1, j - 1)), o);
        }
    }
}

//!PASS 3
//!DESC Part A
//!IN tex2
//!OUT tex1
//!BLOCK_SIZE 16
//!NUM_THREADS 64

#define lstr 1.49  // Modifier for non-linear sharpening
#define pstr 1.272 // Exponent for non-linear sharpening
#define ldmp (sstr+0.1) // "Low damp", to not over-enhance very small differences (noise coming out of flat areas)

// To use the "mode" setting in original you must change shaders earlier in chain: mode=1->RG11 RG4, mode=2->RG4 RG11, mode=3->RG4 RG11 RG4
// Negative modes are not supported
// XSharpen settings are in Part C

float SharpDiff(float4 c) {
    float t = c.a - c.x;
    return sign(t) * (sstr / 255.0) * mpPow(abs(t) / (lstr / 255.0), 1.0 / pstr) * ((t * t) / (t * t + ldmp / (255.0 * 255.0)));
}


void Pass3(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    float4 src[4][4];
    float sharpDiffs[4][4];

    
    for (i = 0; i < 3; i += 2) {
        
        for (j = 0; j < 3; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const float4 sr = mpGatherRed(tex2, tpos);
            const float4 sa = mpGatherAlpha(tex2, tpos);

            // w z
            // x y
            src[i][j].ra = float2(sr.w, sa.w);
            src[i][j + 1].ra = float2(sr.x, sa.x);
            src[i + 1][j].ra = float2(sr.z, sa.z);
            src[i + 1][j + 1].ra = float2(sr.y, sa.y);

            sharpDiffs[i][j] = SharpDiff(src[i][j]);
            sharpDiffs[i][j + 1] = SharpDiff(src[i][j + 1]);
            sharpDiffs[i + 1][j] = SharpDiff(src[i + 1][j]);
            sharpDiffs[i + 1][j + 1] = SharpDiff(src[i + 1][j + 1]);
        }
    }

    float2 tpos = (gxy + 1) * inputPt;
    const float4 sg = mpGatherGreen(tex2, tpos);
    const float4 sb = mpGatherBlue(tex2, tpos);
    src[1][1].gb = float2(sg.w, sb.w);
    src[1][2].gb = float2(sg.x, sb.x);
    src[2][1].gb = float2(sg.z, sb.z);
    src[2][2].gb = float2(sg.y, sb.y);

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            float4 o = src[i][j];

            float sd = sharpDiffs[i][j];
            o.x = o.a + sd;
            sd += sd;
            sd += sharpDiffs[i][j - 1] + sharpDiffs[i - 1][j] + sharpDiffs[i + 1][j] + sharpDiffs[i][j + 1];
            sd += sd;
            sd += sharpDiffs[i - 1][j - 1] + sharpDiffs[i + 1][j - 1] + sharpDiffs[i - 1][j + 1] + sharpDiffs[i + 1][j + 1];
            sd *= 0.0625;
            o.x -= cstr * sd;
            o.a = o.x;

            mpStore(tex1, ivec2(gxy + uint2(i - 1, j - 1)), o);
        }
    }
}

//!PASS 4
//!DESC Part B
//!IN tex1
//!OUT tex2
//!BLOCK_SIZE 16
//!NUM_THREADS 64

// The variables passed to these sorting macros will be swapped around as part of the process. A temporary variable t of the same type is also required.
#define sort(a1,a2)                               (t=min(a1,a2),a2=max(a1,a2),a1=t)
#define sort_min_max3(a1,a2,a3)                   (sort(a1,a2),sort(a1,a3),sort(a2,a3))
#define sort_min_max5(a1,a2,a3,a4,a5)             (sort(a1,a2),sort(a3,a4),sort(a1,a3),sort(a2,a4),sort(a1,a5),sort(a4,a5))
#define sort_min_max7(a1,a2,a3,a4,a5,a6,a7)       (sort(a1,a2),sort(a3,a4),sort(a5,a6),sort(a1,a3),sort(a1,a5),sort(a2,a6),sort(a4,a5),sort(a1,a7),sort(a6,a7))
#define sort_min_max9(a1,a2,a3,a4,a5,a6,a7,a8,a9) (sort(a1,a2),sort(a3,a4),sort(a5,a6),sort(a7,a8),sort(a1,a3),sort(a5,a7),sort(a1,a5),sort(a2,a4),sort(a6,a7),sort(a4,a8),sort(a1,a9),sort(a8,a9))
// sort9_partial1 only sorts the min and max into place (at the ends), sort9_partial2 sorts the top two max and min values, etc. Used for avisynth "Repair" script equivalent
#define sort9_partial1(a1,a2,a3,a4,a5,a6,a7,a8,a9) (sort_min_max9(a1,a2,a3,a4,a5,a6,a7,a8,a9))
#define sort9_partial2(a1,a2,a3,a4,a5,a6,a7,a8,a9) (sort_min_max9(a1,a2,a3,a4,a5,a6,a7,a8,a9),sort_min_max7(a2,a3,a4,a5,a6,a7,a8))
#define sort9_partial3(a1,a2,a3,a4,a5,a6,a7,a8,a9) (sort_min_max9(a1,a2,a3,a4,a5,a6,a7,a8,a9),sort_min_max7(a2,a3,a4,a5,a6,a7,a8),sort_min_max5(a3,a4,a5,a6,a7))
#define sort9(a1,a2,a3,a4,a5,a6,a7,a8,a9)          (sort_min_max9(a1,a2,a3,a4,a5,a6,a7,a8,a9),sort_min_max7(a2,a3,a4,a5,a6,a7,a8),sort_min_max5(a3,a4,a5,a6,a7),sort_min_max3(a4,a5,a6))


void Pass4(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    float4 src[4][4];
    
    for (i = 0; i < 3; i += 2) {
        
        for (j = 0; j < 3; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const float4 sa = mpGatherAlpha(tex1, tpos);

            // w z
            // x y
            src[i][j].a = sa.w;
            src[i][j + 1].a = sa.x;
            src[i + 1][j].a = sa.z;
            src[i + 1][j + 1].a = sa.y;
        }
    }

    float2 tpos = (gxy + 1) * inputPt;
    const float4 sr = mpGatherRed(tex1, tpos);
    const float4 sg = mpGatherGreen(tex1, tpos);
    const float4 sb = mpGatherBlue(tex1, tpos);
    src[1][1].rgb = float3(sr.w, sg.w, sb.w);
    src[1][2].rgb = float3(sr.x, sg.x, sb.x);
    src[2][1].rgb = float3(sr.z, sg.z, sb.z);
    src[2][2].rgb = float3(sr.y, sg.y, sb.y);

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            float4 o = src[i][j];

            float t;
            float t1 = src[i - 1][j - 1].a;
            float t2 = src[i][j - 1].a;
            float t3 = src[i + 1][j - 1].a;
            float t4 = src[i - 1][j].a;
            float t5 = o.a;
            float t6 = src[i + 1][j].a;
            float t7 = src[i - 1][j + 1].a;
            float t8 = src[i][j + 1].a;
            float t9 = src[i + 1][j + 1].a;

            o.x += t1 + t2 + t3 + t4 + t6 + t7 + t8 + t9;
            o.x /= 9.0;
            o.x = o.a + 9.9 * (o.a - o.x);

            sort9_partial2(t1, t2, t3, t4, t5, t6, t7, t8, t9);
            o.x = max(o.x, min(t2, o.a));
            o.x = min(o.x, max(t8, o.a));

            mpStore(tex2, ivec2(gxy + uint2(i - 1, j - 1)), o);
        }
    }
}

//!PASS 5
//!DESC Part C
//!IN tex2
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64


#define _mp_YUVtoRGB(Kb,Kr) mat3x3(float3(1, 0, 2*(1 - Kr)), float3(Kb + Kr - 1, 2*(1 - Kb)*Kb, 2*Kr*(1 - Kr)) / (Kb + Kr - 1), float3(1, 2*(1 - Kb),0))
#define YUVtoRGB (GetInputSize().y <= 576 ? _mp_YUVtoRGB(0.114, 0.299) : _mp_YUVtoRGB(0.0722, 0.2126))


void Pass5(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    float4 src[4][4];
    
    for (i = 0; i < 3; i += 2) {
        
        for (j = 0; j < 3; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const float4 sr = mpGatherRed(tex2, tpos);

            // w z
            // x y
            src[i][j].r = sr.w;
            src[i][j + 1].r = sr.x;
            src[i + 1][j].r = sr.z;
            src[i + 1][j + 1].r = sr.y;
        }
    }

    float2 tpos = (gxy + 1) * inputPt;
    const float4 sg = mpGatherGreen(tex2, tpos);
    const float4 sb = mpGatherBlue(tex2, tpos);
    const float4 sa = mpGatherAlpha(tex2, tpos);
    src[1][1].gba = float3(sg.w, sb.w, sa.w);
    src[1][2].gba = float3(sg.x, sb.x, sa.x);
    src[2][1].gba = float3(sg.z, sb.z, sa.z);
    src[2][2].gba = float3(sg.y, sb.y, sa.y);

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            uint2 destPos = gxy + uint2(i - 1, j - 1);

            float4 o = src[i][j];

            float edge = abs(src[i][j - 1].x + src[i - 1][j].x + src[i + 1][j].x + src[i][j + 1].x - 4 * o.x);
            o.x = mpMix(o.a, o.x, xstr * (1 - clamp(edge * xrep, 0.0, 1.0)));

            mpStore(OUTPUT, ivec2(destPos), float4(((YUVtoRGB) * (o.xyz - float3(0.0, 0.5, 0.5))), 1));
        }
    }
}
