//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Strength
//!DEFAULT 0.1
//!MIN 0.01
//!MAX 5
//!STEP 0.01
float intensitySigma;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Anime4K/Anime4K_Denoise_Bilateral_Median.hlsl 机械转换，勿手改。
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

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 8
//!NUM_THREADS 64

#define INTENSITY_SIGMA intensitySigma //Intensity window size, higher is stronger denoise, must be a positive real number
#define SPATIAL_SIGMA 1.0 //Spatial window size, higher is stronger denoise, must be a positive real number.
#define HISTOGRAM_REGULARIZATION 0.0 //Histogram regularization window size, higher values approximate a bilateral "closest-to-mean" mp_filter.

#define INTENSITY_POWER_CURVE 1.0 //Intensity window power curve. Setting it to 0 will make the intensity window treat all intensities equally, while increasing it will make the window narrower in darker intensities and wider in brighter intensities.

#define KERNELSIZE uint(max(uint(SPATIAL_SIGMA), 1) * 2 + 1) //Kernel size, must be an positive odd integer.
#define KERNELHALFSIZE (int(KERNELSIZE/2)) //Half of the kernel size without remainder. Must be equal to trunc(KERNELSIZE/2).
#define KERNELLEN (KERNELSIZE * KERNELSIZE) //Total area of kernel. Must be equal to KERNELSIZE * KERNELSIZE.

#define GETOFFSET(i) int2(int(i % KERNELSIZE) - KERNELHALFSIZE, int(i / KERNELSIZE) - KERNELHALFSIZE)

float get_luma(float3 rgb) {
    return mpDot(float3(0.299, 0.587, 0.114), rgb);
}


float gaussian(float x, float s, float m) {
    float scaled = (x - m) / s;
    return exp(-0.5 * scaled * scaled);
}


float3 getMedian(float3 v[KERNELLEN], float w[KERNELLEN], float n) {
    float3 result = float3(0, 0, 0);

    
    for (uint i = 0; i < KERNELLEN; i++) {
        float w_above = 0.0;
        float w_below = 0.0;
        
        for (uint j = 0; j < KERNELLEN; j++) {
            if (v[j].x > v[i].x) {
                w_above += w[j];
            } else if (v[j].x < v[i].x) {
                w_below += w[j];
            }
        }

        if ((n - w_above) / n >= 0.5 && w_below / n <= 0.5) {
            result = v[i];
            break;
        }
    }

    return result;
}


void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = Rmp8x8(threadId.x) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    float2 pos = (gxy + 0.5) * inputPt;

    float3 histogram_v[KERNELLEN];
    float histogram_l[KERNELLEN];
    float histogram_w[KERNELLEN];
    float n = 0.0;

    float vc = get_luma(textureLod(INPUT, pos, 0.0).rgb);

    float is = mpPow(vc + 0.0001, INTENSITY_POWER_CURVE) * INTENSITY_SIGMA;
    float ss = SPATIAL_SIGMA;

    uint i;

    
    for (i = 0; i < KERNELLEN; i++) {
        int2 ipos = GETOFFSET(i);
        histogram_v[i] = textureLod(INPUT, pos + ipos * inputPt, 0.0).rgb;
        histogram_l[i] = get_luma(histogram_v[i]);
        histogram_w[i] = gaussian(histogram_l[i], is, vc) * gaussian(length(ipos), ss, 0.0);
        n += histogram_w[i];
    }

    if (HISTOGRAM_REGULARIZATION > 0.0) {
        float histogram_wn[KERNELLEN];
        n = 0.0;

        
        for (i = 0; i < KERNELLEN; i++) {
            histogram_wn[i] = 0.0;
        }

        
        for (i = 0; i < KERNELLEN; i++) {
            histogram_wn[i] += gaussian(0.0, HISTOGRAM_REGULARIZATION, 0.0) * histogram_w[i];
            
            for (uint j = (i + 1); j < KERNELLEN; j++) {
                float d = gaussian(histogram_l[j], HISTOGRAM_REGULARIZATION, histogram_l[i]);
                histogram_wn[j] += d * histogram_w[i];
                histogram_wn[i] += d * histogram_w[j];
            }
            n += histogram_wn[i];
        }

        mpStore(OUTPUT, ivec2(gxy), float4(getMedian(histogram_v, histogram_wn, n), 1));
        return;
    }

    mpStore(OUTPUT, ivec2(gxy), float4(getMedian(histogram_v, histogram_w, n), 1));
}
