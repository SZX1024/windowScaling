//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Sharpness
//!DEFAULT 0.87
//!MIN 0
//!MAX 1
//!STEP 0.01
float sharpness;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
Texture2D OUTPUT;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/FSR/FSR_RCAS.hlsl 机械转换，勿手改。
// 手工修订：见 tools/hlsl2glsl.py 的 FIXUPS 表（本文件 0 处）。
// 采样器 sam 在原 HLSL 里只配合 .Load（无滤波语义）；本方言要求绑定纹理，故挂到 INPUT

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

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64

#define min3(a, b, c) min(a, min(b, c))
#define max3(a, b, c) max(a, max(b, c))

// This is set at the limit of providing unnatural results for sharpening.
#define FSR_RCAS_LIMIT (0.25-(1.0/16.0))


float3 FsrRcasF(float3 b, float3 d, float3 e, float3 f, float3 h) {
    // Algorithm uses minimal 3x3 pixel neighborhood.
    //    b
    //  d e f
    //    h

    // Rename (32-bit) or regroup (16-bit).
    float bR = b.r;
    float bG = b.g;
    float bB = b.b;
    float dR = d.r;
    float dG = d.g;
    float dB = d.b;
    float eR = e.r;
    float eG = e.g;
    float eB = e.b;
    float fR = f.r;
    float fG = f.g;
    float fB = f.b;
    float hR = h.r;
    float hG = h.g;
    float hB = h.b;

    float nz;

    // Luma times 2.
    float bL = bB * 0.5 + (bR * 0.5 + bG);
    float dL = dB * 0.5 + (dR * 0.5 + dG);
    float eL = eB * 0.5 + (eR * 0.5 + eG);
    float fL = fB * 0.5 + (fR * 0.5 + fG);
    float hL = hB * 0.5 + (hR * 0.5 + hG);

    // Noise detection.
    nz = 0.25 * bL + 0.25 * dL + 0.25 * fL + 0.25 * hL - eL;
    nz = clamp(abs(nz) * (1.0 / (max3(max3(bL, dL, eL), fL, hL) - min3(min3(bL, dL, eL), fL, hL))), 0.0, 1.0);
    nz = -0.5 * nz + 1.0;

    // Min and max of ring.
    float mn4R = min(min3(bR, dR, fR), hR);
    float mn4G = min(min3(bG, dG, fG), hG);
    float mn4B = min(min3(bB, dB, fB), hB);
    float mx4R = max(max3(bR, dR, fR), hR);
    float mx4G = max(max3(bG, dG, fG), hG);
    float mx4B = max(max3(bB, dB, fB), hB);
    // Immediate constants for peak range.
    float2 peakC = float2(1.0, -1.0 * 4.0);
    // Limiters, these need to be high precision RCPs.
    float hitMinR = min(mn4R, eR) * (1.0 / (4.0 * mx4R));
    float hitMinG = min(mn4G, eG) * (1.0 / (4.0 * mx4G));
    float hitMinB = min(mn4B, eB) * (1.0 / (4.0 * mx4B));
    float hitMaxR = (peakC.x - max(mx4R, eR)) * (1.0 / (4.0 * mn4R + peakC.y));
    float hitMaxG = (peakC.x - max(mx4G, eG)) * (1.0 / (4.0 * mn4G + peakC.y));
    float hitMaxB = (peakC.x - max(mx4B, eB)) * (1.0 / (4.0 * mn4B + peakC.y));
    float lobeR = max(-hitMinR, hitMaxR);
    float lobeG = max(-hitMinG, hitMaxG);
    float lobeB = max(-hitMinB, hitMaxB);
    float lobe = max(-FSR_RCAS_LIMIT, min(max3(lobeR, lobeG, lobeB), 0)) * sharpness;

    // Apply noise removal.
    lobe *= nz;

    // Resolve, which needs the medium precision rcp approximation to avoid visible tonality changes.
    float rcpL = (1.0 / (4.0 * lobe + 1.0));
    float3 c = float3((lobe * bR + lobe * dR + lobe * hR + lobe * fR + eR) * rcpL, (lobe * bG + lobe * dG + lobe * hG + lobe * fG + eG) * rcpL, (lobe * bB + lobe * dB + lobe * hB + lobe * fB + eB) * rcpL);

    return c;
}



void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = blockStart + (Rmp8x8(threadId.x) << 1);

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float3 src[4][4];
    
    for (uint i = 1; i < 3; ++i) {
        
        for (uint j = 0; j < 4; ++j) {
            src[i][j] = texelFetch(INPUT, clamp(ivec2(gxy.x + i - 1, gxy.y + j - 1), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
        }
    }

    src[0][1] = texelFetch(INPUT, clamp(ivec2(gxy.x - 1, gxy.y), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    src[0][2] = texelFetch(INPUT, clamp(ivec2(gxy.x - 1, gxy.y + 1), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    src[3][1] = texelFetch(INPUT, clamp(ivec2(gxy.x + 2, gxy.y), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    src[3][2] = texelFetch(INPUT, clamp(ivec2(gxy.x + 2, gxy.y + 1), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;

    mpStore(OUTPUT, ivec2(gxy), float4(FsrRcasF(src[1][0], src[0][1], src[1][1], src[2][1], src[1][2]), 1));

    ++gxy.x;
    if (gxy.x < outputSize.x && gxy.y < outputSize.y) {
        mpStore(OUTPUT, ivec2(gxy), float4(FsrRcasF(src[2][0], src[1][1], src[2][1], src[3][1], src[2][2]), 1));
    }

    ++gxy.y;
    if (gxy.x < outputSize.x && gxy.y < outputSize.y) {
        mpStore(OUTPUT, ivec2(gxy), float4(FsrRcasF(src[2][1], src[1][2], src[2][2], src[3][2], src[2][3]), 1));
    }

    --gxy.x;
    if (gxy.x < outputSize.x && gxy.y < outputSize.y) {
        mpStore(OUTPUT, ivec2(gxy), float4(FsrRcasF(src[1][1], src[0][2], src[1][2], src[2][2], src[1][3]), 1));
    }
}
