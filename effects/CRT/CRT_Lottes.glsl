//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Scanline Hardness
//!DEFAULT -8
//!MIN -20
//!MAX 0
//!STEP 1
int hardScan;

//!PARAMETER
//!LABEL Pixel Hardness
//!DEFAULT -3
//!MIN -20
//!MAX 0
//!STEP 1
int hardPix;

//!PARAMETER
//!LABEL Horizontal Display Warp
//!DEFAULT 0.031
//!MIN 0
//!MAX 0.125
//!STEP 0.001
float warpX;

//!PARAMETER
//!LABEL Vertical Display Warp
//!DEFAULT 0.041
//!MIN 0
//!MAX 0.125
//!STEP 0.001
float warpY;

//!PARAMETER
//!LABEL Mask Dark
//!DEFAULT 0.5
//!MIN 0
//!MAX 2
//!STEP 0.01
float maskDark;

//!PARAMETER
//!LABEL Mask Light
//!DEFAULT 1.5
//!MIN 0
//!MAX 2
//!STEP 0.01
float maskLight;

//!PARAMETER
//!LABEL Shadow Mask
//!DEFAULT 3
//!MIN 0
//!MAX 4
//!STEP 1
int shadowMask;

//!PARAMETER
//!LABEL Brightness Boost
//!DEFAULT 1
//!MIN 0
//!MAX 2
//!STEP 0.01
float brightBoost;

//!PARAMETER
//!LABEL Bloom-X Soft
//!DEFAULT -1.5
//!MIN -2
//!MAX -0.5
//!STEP 0.01
float hardBloomPix;

//!PARAMETER
//!LABEL Bloom-Y Soft
//!DEFAULT -2
//!MIN -4
//!MAX -1
//!STEP 0.01
float hardBloomScan;

//!PARAMETER
//!LABEL Bloom Amount
//!DEFAULT 0.15
//!MIN 0
//!MAX 1
//!STEP 0.01
float bloomAmount;

//!PARAMETER
//!LABEL Filter Kernel Shape
//!DEFAULT 2
//!MIN 0
//!MAX 10
//!STEP 0.01
float shape;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/CRT/CRT_Lottes.hlsl 机械转换，勿手改。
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

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 8
//!NUM_THREADS 64



#define DO_BLOOM 1
#define warp float2(warpX, warpY)


// Nearest emulated sample given floating point position and texel offset.
// Also zero's off screen.
float3 Fetch(float2 pos, float2 off, float2 texture_size) {
    pos = (floor(pos * texture_size.xy + off) + float2(0.5, 0.5)) / texture_size.xy;
    return brightBoost * mpPow(textureLod(INPUT, pos, 0.0).rgb, 2.2);
}


// Distance in emulated pixels to nearest texel.
float2 Dist(float2 pos, float2 texture_size) { pos = pos * texture_size.xy; return -((pos - floor(pos)) - float2(0.5, 0.5)); }


// 1D Gaussian.
float Gaus(float pos, float scale) { return exp2(scale * mpPow(abs(pos), shape)); }


// 3-tap Gaussian mp_filter along horz line.
float3 Horz3(float2 pos, float off, float2 texture_size) {
    float3 b = Fetch(pos, float2(-1.0, off), texture_size);
    float3 c = Fetch(pos, float2(0.0, off), texture_size);
    float3 d = Fetch(pos, float2(1.0, off), texture_size);
    float dst = Dist(pos, texture_size).x;
    // Convert distance to weight.
    float scale = hardPix;
    float wb = Gaus(dst - 1.0, scale);
    float wc = Gaus(dst + 0.0, scale);
    float wd = Gaus(dst + 1.0, scale);
    // Return filtered sample.
    return (b * wb + c * wc + d * wd) / (wb + wc + wd);
}


// 5-tap Gaussian mp_filter along horz line.
float3 Horz5(float2 pos, float off, float2 texture_size) {
    float3 a = Fetch(pos, float2(-2.0, off), texture_size);
    float3 b = Fetch(pos, float2(-1.0, off), texture_size);
    float3 c = Fetch(pos, float2(0.0, off), texture_size);
    float3 d = Fetch(pos, float2(1.0, off), texture_size);
    float3 e = Fetch(pos, float2(2.0, off), texture_size);
    float dst = Dist(pos, texture_size).x;
    // Convert distance to weight.
    float scale = hardPix;
    float wa = Gaus(dst - 2.0, scale);
    float wb = Gaus(dst - 1.0, scale);
    float wc = Gaus(dst + 0.0, scale);
    float wd = Gaus(dst + 1.0, scale);
    float we = Gaus(dst + 2.0, scale);
    // Return filtered sample.
    return (a * wa + b * wb + c * wc + d * wd + e * we) / (wa + wb + wc + wd + we);
}


// 7-tap Gaussian mp_filter along horz line.
float3 Horz7(float2 pos, float off, float2 texture_size) {
    float3 a = Fetch(pos, float2(-3.0, off), texture_size);
    float3 b = Fetch(pos, float2(-2.0, off), texture_size);
    float3 c = Fetch(pos, float2(-1.0, off), texture_size);
    float3 d = Fetch(pos, float2(0.0, off), texture_size);
    float3 e = Fetch(pos, float2(1.0, off), texture_size);
    float3 f = Fetch(pos, float2(2.0, off), texture_size);
    float3 g = Fetch(pos, float2(3.0, off), texture_size);
    float dst = Dist(pos, texture_size).x;
    // Convert distance to weight.
    float scale = hardBloomPix;
    float wa = Gaus(dst - 3.0, scale);
    float wb = Gaus(dst - 2.0, scale);
    float wc = Gaus(dst - 1.0, scale);
    float wd = Gaus(dst + 0.0, scale);
    float we = Gaus(dst + 1.0, scale);
    float wf = Gaus(dst + 2.0, scale);
    float wg = Gaus(dst + 3.0, scale);
    // Return filtered sample.
    return (a * wa + b * wb + c * wc + d * wd + e * we + f * wf + g * wg) / (wa + wb + wc + wd + we + wf + wg);
}


// Return scanline weight.
float Scan(float2 pos, float off, float2 texture_size) {
    float dst = Dist(pos, texture_size).y;
    return Gaus(dst + off, hardScan);
}


// Return scanline weight for bloom.
float BloomScan(float2 pos, float off, float2 texture_size) {
    float dst = Dist(pos, texture_size).y;
    return Gaus(dst + off, hardBloomScan);
}


// Allow nearest three lines to effect pixel.
float3 Tri(float2 pos, float2 texture_size) {
    float3 a = Horz3(pos, -1.0, texture_size);
    float3 b = Horz5(pos, 0.0, texture_size);
    float3 c = Horz3(pos, 1.0, texture_size);
    float wa = Scan(pos, -1.0, texture_size);
    float wb = Scan(pos, 0.0, texture_size);
    float wc = Scan(pos, 1.0, texture_size);
    return a * wa + b * wb + c * wc;
}


// Small bloom.
float3 Bloom(float2 pos, float2 texture_size) {
    float3 a = Horz5(pos, -2.0, texture_size);
    float3 b = Horz7(pos, -1.0, texture_size);
    float3 c = Horz7(pos, 0.0, texture_size);
    float3 d = Horz7(pos, 1.0, texture_size);
    float3 e = Horz5(pos, 2.0, texture_size);
    float wa = BloomScan(pos, -2.0, texture_size);
    float wb = BloomScan(pos, -1.0, texture_size);
    float wc = BloomScan(pos, 0.0, texture_size);
    float wd = BloomScan(pos, 1.0, texture_size);
    float we = BloomScan(pos, 2.0, texture_size);
    return a * wa + b * wb + c * wc + d * wd + e * we;
}


// Distortion of scanlines, and end of screen alpha.
float2 Warp(float2 pos) {
    pos = pos * 2.0 - 1.0;
    pos *= float2(1.0 + (pos.y * pos.y) * warp.x, 1.0 + (pos.x * pos.x) * warp.y);
    return pos * 0.5 + 0.5;
}


// Shadow mask
float3 Mask(float2 pos) {
    float3 mask = float3(maskDark, maskDark, maskDark);

    // Very compressed TV style shadow mask.
    if (shadowMask == 1) {
        float mask_line = maskLight;
        float odd = 0.0;
        if (fract(pos.x / 6.0) < 0.5) odd = 1.0;
        if (fract((pos.y + odd) / 2.0) < 0.5) mask_line = maskDark;
        pos.x = fract(pos.x / 3.0);

        if (pos.x < 0.333)mask.r = maskLight;
        else if (pos.x < 0.666)mask.g = maskLight;
        else mask.b = maskLight;
        mask *= mask_line;
    }

    // Aperture-grille.
    else if (shadowMask == 2) {
        pos.x = fract(pos.x / 3.0);

        if (pos.x < 0.333)mask.r = maskLight;
        else if (pos.x < 0.666)mask.g = maskLight;
        else mask.b = maskLight;
    }

    // Stretched VGA style shadow mask (same as prior shaders).
    else if (shadowMask == 3) {
        pos.x += pos.y * 3.0;
        pos.x = fract(pos.x / 6.0);

        if (pos.x < 0.333)mask.r = maskLight;
        else if (pos.x < 0.666)mask.g = maskLight;
        else mask.b = maskLight;
    }

    // VGA style shadow mask.
    else if (shadowMask == 4) {
        pos.xy = floor(pos.xy * float2(1.0, 0.5));
        pos.x += pos.y * 3.0;
        pos.x = fract(pos.x / 6.0);

        if (pos.x < 0.333)mask.r = maskLight;
        else if (pos.x < 0.666)mask.g = maskLight;
        else mask.b = maskLight;
    }

    return mask;
}


void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = Rmp8x8(threadId.x) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 pos = (gxy + 0.5) * GetOutputPt();

    uint2 inputSize = GetInputSize();
    float2 pos1 = Warp(pos);
    float3 outColor = Tri(pos1, inputSize);

#ifdef DO_BLOOM
    //Add Bloom
    outColor.rgb += Bloom(pos1, inputSize) * bloomAmount;
#endif

    if (shadowMask != 0) {
        outColor.rgb *= Mask(gxy + 0.5);
    }

    mpStore(OUTPUT, ivec2(gxy), float4(mpPow(outColor.rgb, 1.0 / 2.2), 1));
}
