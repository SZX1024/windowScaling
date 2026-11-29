//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME FXAA_0

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/FXAA/FXAA_Medium.hlsl 机械转换，勿手改。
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

const int sam = 0;

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64

#define FXAA_PRESET 3
// 移植自 https://github.com/libretro/slang-shaders/blob/master/anti-aliasing/shaders/fxaa.slang


/*
FXAA_PRESET - Choose compile-in knob preset 0-5.
------------------------------------------------------------------------------
FXAA_EDGE_THRESHOLD - The minimum amount of local contrast required
                      to apply algorithm.
                      1.0/3.0  - too little
                      1.0/4.0  - good start
                      1.0/8.0  - applies to more edges
                      1.0/16.0 - overkill
------------------------------------------------------------------------------
FXAA_EDGE_THRESHOLD_MIN - Trims the algorithm from processing darks.
                          Perf optimization.
                          1.0/32.0 - visible limit (smaller isn't visible)
                          1.0/16.0 - good compromise
                          1.0/12.0 - upper limit (seeing artifacts)
------------------------------------------------------------------------------
FXAA_SEARCH_STEPS - Maximum number of search steps for end of span.
------------------------------------------------------------------------------
FXAA_SEARCH_THRESHOLD - Controls when to stop searching.
                        1.0/4.0 - seems to be the best quality wise
------------------------------------------------------------------------------
FXAA_SUBPIX_TRIM - Controls sub-pixel aliasing removal.
                   1.0/2.0 - low removal
                   1.0/3.0 - medium removal
                   1.0/4.0 - default removal
                   1.0/8.0 - high removal
                   0.0 - complete removal
------------------------------------------------------------------------------
FXAA_SUBPIX_CAP - Insures fine detail is not completely removed.
                  This is important for the transition of sub-pixel detail,
                  like fences and wires.
                  3.0/4.0 - default (medium amount of filtering)
                  7.0/8.0 - high amount of filtering
                  1.0 - no capping of sub-pixel aliasing removal
*/

#ifndef FXAA_PRESET
#define FXAA_PRESET 5
#endif
#if (FXAA_PRESET == 3)
#define FXAA_EDGE_THRESHOLD      (1.0/8.0)
#define FXAA_EDGE_THRESHOLD_MIN  (1.0/16.0)
#define FXAA_SEARCH_STEPS        16
#define FXAA_SEARCH_THRESHOLD    (1.0/4.0)
#define FXAA_SUBPIX_CAP          (3.0/4.0)
#define FXAA_SUBPIX_TRIM         (1.0/4.0)
#endif
#if (FXAA_PRESET == 4)
#define FXAA_EDGE_THRESHOLD      (1.0/8.0)
#define FXAA_EDGE_THRESHOLD_MIN  (1.0/24.0)
#define FXAA_SEARCH_STEPS        24
#define FXAA_SEARCH_THRESHOLD    (1.0/4.0)
#define FXAA_SUBPIX_CAP          (3.0/4.0)
#define FXAA_SUBPIX_TRIM         (1.0/4.0)
#endif
#if (FXAA_PRESET == 5)
#define FXAA_EDGE_THRESHOLD      (1.0/8.0)
#define FXAA_EDGE_THRESHOLD_MIN  (1.0/24.0)
#define FXAA_SEARCH_STEPS        32
#define FXAA_SEARCH_THRESHOLD    (1.0/4.0)
#define FXAA_SUBPIX_CAP          (3.0/4.0)
#define FXAA_SUBPIX_TRIM         (1.0/4.0)
#endif

#define FXAA_SUBPIX_TRIM_SCALE (1.0/(1.0 - FXAA_SUBPIX_TRIM))

// Return the luma, the estimation of luminance from rgb inputs.
// This approximates luma using one FMA instruction,
// skipping normalization and tossing out blue.
// FxaaLuma() will range 0.0 to 2.963210702.
float FxaaLuma(float3 rgb) {
    return rgb.y * (0.587 / 0.299) + rgb.x;
}


float3 FxaaLerp3(float3 a, float3 b, float amountOfA) {
    return (a - b) * amountOfA + b;
}



float3 FXAA(float3 src[4][4], uint i, uint j, sampler2D INPUT, int sam, float2 pos, float2 inputPt) {
    float lumaN = FxaaLuma(src[i][j - 1]);
    float lumaW = FxaaLuma(src[i - 1][j]);
    float lumaM = FxaaLuma(src[i][j]);
    float lumaE = FxaaLuma(src[i + 1][j]);
    float lumaS = FxaaLuma(src[i][j + 1]);
    float rangeMin = min(lumaM, min(min(lumaN, lumaW), min(lumaS, lumaE)));
    float rangeMax = max(lumaM, max(max(lumaN, lumaW), max(lumaS, lumaE)));

    float range = rangeMax - rangeMin;
    if (range < max(FXAA_EDGE_THRESHOLD_MIN, rangeMax * FXAA_EDGE_THRESHOLD)) {
        return src[i][j];
    } else {
        float3 rgbL = src[i][j - 1] + src[i - 1][j] + src[i][j] + src[i + 1][j] + src[i][j + 1];

        float lumaL = (lumaN + lumaW + lumaE + lumaS) * 0.25;
        float rangeL = abs(lumaL - lumaM);
        float blendL = max(0.0, (rangeL / range) - FXAA_SUBPIX_TRIM) * FXAA_SUBPIX_TRIM_SCALE;
        blendL = min(FXAA_SUBPIX_CAP, blendL);

        rgbL += (src[i - 1][j - 1] + src[i + 1][j - 1] + src[i - 1][j + 1] + src[i + 1][j + 1]);
        rgbL *= 1.0 / 9.0;

        float lumaNW = FxaaLuma(src[i - 1][j - 1]);
        float lumaNE = FxaaLuma(src[i + 1][j - 1]);
        float lumaSW = FxaaLuma(src[i - 1][j + 1]);
        float lumaSE = FxaaLuma(src[i + 1][j + 1]);

        float edgeVert =
            abs((0.25 * lumaNW) + (-0.5 * lumaN) + (0.25 * lumaNE)) +
            abs((0.50 * lumaW) + (-1.0 * lumaM) + (0.50 * lumaE)) +
            abs((0.25 * lumaSW) + (-0.5 * lumaS) + (0.25 * lumaSE));
        float edgeHorz =
            abs((0.25 * lumaNW) + (-0.5 * lumaW) + (0.25 * lumaSW)) +
            abs((0.50 * lumaN) + (-1.0 * lumaM) + (0.50 * lumaS)) +
            abs((0.25 * lumaNE) + (-0.5 * lumaE) + (0.25 * lumaSE));

        bool horzSpan = edgeHorz >= edgeVert;
        float lengthSign = horzSpan ? -inputPt.y : -inputPt.x;

        if (!horzSpan) {
            lumaN = lumaW;
            lumaS = lumaE;
        }

        float gradientN = abs(lumaN - lumaM);
        float gradientS = abs(lumaS - lumaM);
        lumaN = (lumaN + lumaM) * 0.5;
        lumaS = (lumaS + lumaM) * 0.5;

        if (gradientN < gradientS) {
            lumaN = lumaS;
            lumaN = lumaS;
            gradientN = gradientS;
            lengthSign *= -1.0;
        }

        float2 posN;
        posN.x = pos.x + (horzSpan ? 0.0 : lengthSign * 0.5);
        posN.y = pos.y + (horzSpan ? lengthSign * 0.5 : 0.0);

        gradientN *= FXAA_SEARCH_THRESHOLD;

        float2 posP = posN;
        float2 offNP = horzSpan ? float2(inputPt.x, 0.0) : float2(0.0, inputPt.y);
        float lumaEndN = lumaN;
        float lumaEndP = lumaN;
        bool doneN = false;
        bool doneP = false;
        posN += offNP * float2(-1.0, -1.0);
        posP += offNP * float2(1.0, 1.0);

        for (int i = 0; i < FXAA_SEARCH_STEPS; i++) {
            if (!doneN) {
                lumaEndN = FxaaLuma(textureLod(INPUT, posN.xy, 0.0).xyz);
            }
            if (!doneP) {
                lumaEndP = FxaaLuma(textureLod(INPUT, posP.xy, 0.0).xyz);
            }

            doneN = doneN || (abs(lumaEndN - lumaN) >= gradientN);
            doneP = doneP || (abs(lumaEndP - lumaN) >= gradientN);

            if (doneN && doneP) {
                break;
            }
            if (!doneN) {
                posN -= offNP;
            }
            if (!doneP) {
                posP += offNP;
            }
        }

        float dstN = horzSpan ? pos.x - posN.x : pos.y - posN.y;
        float dstP = horzSpan ? posP.x - pos.x : posP.y - pos.y;
        bool directionN = dstN < dstP;
        lumaEndN = directionN ? lumaEndN : lumaEndP;

        if (((lumaM - lumaN) < 0.0) == ((lumaEndN - lumaN) < 0.0)) {
            lengthSign = 0.0;
        }

        float spanLength = (dstP + dstN);
        dstN = directionN ? dstN : dstP;
        float subPixelOffset = (0.5 + (dstN * (-1.0 / spanLength))) * lengthSign;
        float3 rgbF = textureLod(INPUT, float2(
            pos.x + (horzSpan ? 0.0 : subPixelOffset),
            pos.y + (horzSpan ? subPixelOffset : 0.0)), 0.0).xyz;
        return FxaaLerp3(rgbL, rgbF, blendL);
    }
}


void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    float3 src[4][4];
    
    for (i = 0; i <= 2; i += 2) {
        
        for (j = 0; j <= 2; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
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

    
    for (i = 0; i <= 1; ++i) {
        
        for (j = 0; j <= 1; ++j) {
            uint2 destPos = gxy + uint2(i, j);
            mpStore(OUTPUT, ivec2(destPos), float4(FXAA(src, i + 1, j + 1, INPUT, sam, (destPos + 0.5) * inputPt, inputPt), 1));
        }
    }
}
