//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Sharpness Horizontal
//!DEFAULT 0.5
//!MIN 0
//!MAX 1
//!STEP 0.01
float sharpnessH;

//!PARAMETER
//!LABEL Sharpness Vertical
//!DEFAULT 1
//!MIN 0
//!MAX 1
//!STEP 0.01
float sharpnessV;

//!PARAMETER
//!LABEL Mask Strength
//!DEFAULT 0.3
//!MIN 0
//!MAX 1
//!STEP 0.01
float maskStrength;

//!PARAMETER
//!LABEL Mask Dot Width
//!DEFAULT 1
//!MIN 1
//!MAX 100
//!STEP 1
int maskDotWidth;

//!PARAMETER
//!LABEL Mask Dot Height
//!DEFAULT 1
//!MIN 1
//!MAX 100
//!STEP 1
int maskDotHeight;

//!PARAMETER
//!LABEL Mask Stagger
//!DEFAULT 0
//!MIN 0
//!MAX 100
//!STEP 1
int maskStagger;

//!PARAMETER
//!LABEL Mask Size
//!DEFAULT 1
//!MIN 1
//!MAX 100
//!STEP 1
int maskSize;

//!PARAMETER
//!LABEL Scanline Strength
//!DEFAULT 1
//!MIN 0
//!MAX 1
//!STEP 1
float scanlineStrength;

//!PARAMETER
//!LABEL Scanline Beam Width Min
//!DEFAULT 1.5
//!MIN 0.5
//!MAX 5
//!STEP 0.1
float scanlineBeamWidthMin;

//!PARAMETER
//!LABEL Scanline Beam Width Max
//!DEFAULT 1.5
//!MIN 0.5
//!MAX 5
//!STEP 0.1
float scanlineBeamWidthMax;

//!PARAMETER
//!LABEL Scanline Brightness Min
//!DEFAULT 0.35
//!MIN 0
//!MAX 1
//!STEP 0.01
float scanlineBrightMin;

//!PARAMETER
//!LABEL Scanline Brightness Max
//!DEFAULT 0.65
//!MIN 0
//!MAX 1
//!STEP 0.01
float scanlineBrightMax;

//!PARAMETER
//!LABEL Scanline Cutoff
//!DEFAULT 400
//!MIN 1
//!MAX 1000
//!STEP 1
int scanlineCutoff;

//!PARAMETER
//!LABEL Gamma Input
//!DEFAULT 2
//!MIN 0.1
//!MAX 5
//!STEP 0.01
float gammaInput;

//!PARAMETER
//!LABEL Gamma Output
//!DEFAULT 1.8
//!MIN 0.1
//!MAX 5
//!STEP 0.01
float gammaOutput;

//!PARAMETER
//!LABEL Brightness Boost
//!DEFAULT 1.2
//!MIN 1
//!MAX 2
//!STEP 0.01
float brightBoost;

//!PARAMETER
//!LABEL Dilation
//!DEFAULT 1
//!MIN 0
//!MAX 1
//!STEP 1
int dilation;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/CRT/CRT_Easymode.hlsl 机械转换，勿手改。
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



#define FIX(c) max(abs(c), 1e-5)
#define PI 3.141592653589
#define TEX2D(c) dilate(textureLod(INPUT, c, 0.0))
#define mod(x,y) (x - y * trunc(x/y))

// Set to 0 to use linear mp_filter and gain speed
#define ENABLE_LANCZOS 1

float4 dilate(float4 col) {
    float4 x = mpMix(float4(1, 1, 1, 1), col, dilation);

    return col * x;
}


float curve_distance(float x, float sharp) {
    /*
        apply float-circle s-curve to distance for sharper (more pixelated) interpolation
        single line formula for Graph Toy:
        0.5 - sqrt(0.25 - (x - step(0.5, x)) * (x - step(0.5, x))) * sign(0.5 - x)
    */

    float x_step = step(0.5, x);
    float curve = 0.5 - sqrt(0.25 - (x - x_step) * (x - x_step)) * sign(0.5 - x);

    return mpMix(x, curve, sharp);
}


mat4x4 get_color_matrix(float2 co) {
    float2 inputPt = GetInputPt();
    return mat4x4(TEX2D(co - float2(inputPt.x, 0)), TEX2D(co), TEX2D(co + float2(inputPt.x, 0)), TEX2D(co + float2(2.0 * inputPt.x, 0)));
}


float3 filter_lanczos(float4 coeffs, mat4x4 color_matrix) {
    float4 col = ((coeffs) * (color_matrix));
    float4 sample_min = min(color_matrix[1], color_matrix[2]);
    float4 sample_max = max(color_matrix[1], color_matrix[2]);

    col = clamp(col, sample_min, sample_max);

    return col.rgb;
}


float4 Pass1_PS(float2 pos) {
    float2 inputPt = GetInputPt();
    int2 inputSize = ivec2(GetInputSize());
    int2 outputSize = ivec2(GetOutputSize());
    float2 outputPt = GetOutputPt();

    float2 pix_co = pos * inputSize - 0.5;

    float2 tex_co = (floor(pix_co) + 0.5) * inputPt;
    float2 dist = fract(pix_co);
    float curve_x;
    float3 col, col2;

#if ENABLE_LANCZOS
    curve_x = curve_distance(dist.x, sharpnessH * sharpnessH);

    float4 coeffs = PI * float4(1.0 + curve_x, curve_x, 1.0 - curve_x, 2.0 - curve_x);

    coeffs = FIX(coeffs);
    coeffs = 2.0 * sin(coeffs) * sin(coeffs / 2.0) / (coeffs * coeffs);
    coeffs /= mpDot(coeffs, 1.0);

    col = filter_lanczos(coeffs, get_color_matrix(tex_co));
    col2 = filter_lanczos(coeffs, get_color_matrix(tex_co + float2(0, inputPt.y)));
#else
    curve_x = curve_distance(dist.x, sharpnessH);

    col = mpMix(TEX2D(tex_co).rgb, TEX2D(tex_co + float2(inputPt.x, 0)).rgb, curve_x);
    col2 = mpMix(TEX2D(tex_co + float2(0, inputPt.y)).rgb, TEX2D(tex_co + float2(inputPt.x, inputPt.y)).rgb, curve_x);
#endif

    col = mpMix(col, col2, curve_distance(dist.y, sharpnessV));
    col = mpPow(col, gammaInput / (dilation + 1.0));

    float luma = mpDot(float3(0.2126, 0.7152, 0.0722), col);
    float bright = (max(col.r, max(col.g, col.b)) + luma) / 2.0;
    float scan_bright = clamp(bright, scanlineBrightMin, scanlineBrightMax);
    float scan_beam = clamp(bright * scanlineBeamWidthMax, scanlineBeamWidthMin, scanlineBeamWidthMax);
    float scan_weight = 1.0 - mpPow(cos(pos.y * 2.0 * PI * inputSize.y) * 0.5 + 0.5, scan_beam) * scanlineStrength;

    float mask = 1.0 - maskStrength;
    float2 mod_fac = floor(pos * outputSize / float2(maskSize, maskDotHeight * maskSize));
    int dot_no = int(mod((mod_fac.x + mod(mod_fac.y, 2.0) * maskStagger) / maskDotWidth, 3.0));
    float3 mask_weight;

    if (dot_no == 0) mask_weight = float3(1.0, mask, mask);
    else if (dot_no == 1) mask_weight = float3(mask, 1.0, mask);
    else mask_weight = float3(mask, mask, 1.0);

    if (inputSize.y >= scanlineCutoff) scan_weight = 1.0;

    col2 = col.rgb;
    col *= scan_weight;
    col = mpMix(col, col2, scan_bright);
    col *= mask_weight;
    col = mpPow(col, 1.0 / gammaOutput);

    return float4(col * brightBoost, 1);
}


void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(OUTPUT, ivec2(mpP), Pass1_PS(mpPos));
}
