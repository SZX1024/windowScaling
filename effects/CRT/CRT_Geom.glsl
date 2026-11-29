//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Target Gamma
//!DEFAULT 2.4
//!MIN 0.1
//!MAX 5
//!STEP 0.01
float CRTGamma;

//!PARAMETER
//!LABEL Monitor Gamma
//!DEFAULT 2.2
//!MIN 0.1
//!MAX 5
//!STEP 0.01
float monitorGamma;

//!PARAMETER
//!LABEL Distance
//!DEFAULT 1.5
//!MIN 0.1
//!MAX 3.0
//!STEP 0.01
float distance;

//!PARAMETER
//!LABEL Curvature
//!DEFAULT 1
//!MIN 0
//!MAX 1
//!STEP 1
int curvature;

//!PARAMETER
//!LABEL Curvature Radius
//!DEFAULT 2
//!MIN 0.1
//!MAX 10
//!STEP 0.1
float radius;

//!PARAMETER
//!LABEL Corner Size
//!DEFAULT 0.03
//!MIN 0
//!MAX 1.0
//!STEP 0.01
float cornerSize;

//!PARAMETER
//!LABEL Corner Smoothness
//!DEFAULT 1000
//!MIN 80
//!MAX 2000
//!STEP 1
int cornerSmooth;

//!PARAMETER
//!LABEL Horizontal Tilt
//!DEFAULT 0
//!MIN -0.5
//!MAX 0.5
//!STEP 0.01
float xTilt;

//!PARAMETER
//!LABEL Vertical Tilt
//!DEFAULT 0
//!MIN -0.5
//!MAX 0.5
//!STEP 0.01
float yTilt;

//!PARAMETER
//!LABEL Horizontal Overscan
//!DEFAULT 100
//!MIN -125
//!MAX 125
//!STEP 1
int overScanX;

//!PARAMETER
//!LABEL Vertical Overscan
//!DEFAULT 100
//!MIN -125
//!MAX 125
//!STEP 1
int overScanY;

//!PARAMETER
//!LABEL Dot Mask
//!DEFAULT 0.3
//!MIN 0
//!MAX 0.3
//!STEP 0.01
float dotMask;

//!PARAMETER
//!LABEL Sharpness
//!DEFAULT 1
//!MIN 1
//!MAX 3
//!STEP 1
int sharper;

//!PARAMETER
//!LABEL Scanline Weight
//!DEFAULT 0.3
//!MIN 0.1
//!MAX 0.5
//!STEP 0.01
float scanlineWeight;

//!PARAMETER
//!LABEL Luminance Boost
//!DEFAULT 0
//!MIN 0
//!MAX 1
//!STEP 0.01
float lum;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/CRT/CRT_Geom.hlsl 机械转换，勿手改。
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



// Use the older, purely gaussian beam profile; uncomment for speed
// #define USEGAUSSIAN

// Macros.
#define FIX(c) max(abs(c), 1e-5)
#define PI 3.141592653589

#define TEX2D(c) mpPow(textureLod(INPUT, (c), 0.0), CRTGamma)

// aspect ratio
#define aspect float2(1.0, 0.75)

float intersect(float2 xy, float4 sin_cos_angle) {
    float A = mpDot(xy, xy) + distance * distance;
    float B = 2.0 * (radius * (mpDot(xy, sin_cos_angle.xy) - distance * sin_cos_angle.zw.x * sin_cos_angle.zw.y) - distance * distance);
    float C = distance * distance + 2.0 * radius * distance * sin_cos_angle.zw.x * sin_cos_angle.zw.y;
    return (-B - sqrt(B * B - 4.0 * A * C)) / (2.0 * A);
}


float2 bkwtrans(float2 xy, float4 sin_cos_angle) {
    float c = intersect(xy, sin_cos_angle);
    float2 point_ = c * xy;
    point_ += radius * sin_cos_angle.xy;
    point_ /= radius;
    float2 tang = sin_cos_angle.xy / sin_cos_angle.zw;
    float2 poc = point_ / sin_cos_angle.zw;
    float A = mpDot(tang, tang) + 1.0;
    float B = -2.0 * mpDot(poc, tang);
    float C = mpDot(poc, poc) - 1.0;
    float a = (-B + sqrt(B * B - 4.0 * A * C)) / (2.0 * A);
    float2 uv = (point_ - a * sin_cos_angle.xy) / sin_cos_angle.zw;
    float r = FIX(radius * acos(a));
    return uv * r / sin(r / radius);
}


float2 fwtrans(float2 uv, float4 sin_cos_angle) {
    float r = FIX(sqrt(mpDot(uv, uv)));
    uv *= sin(r / radius) / r;
    float x = 1.0 - cos(r / radius);
    float D = distance / radius + x * sin_cos_angle.z * sin_cos_angle.w + mpDot(uv, sin_cos_angle.xy);
    return distance * (uv * sin_cos_angle.zw - x * sin_cos_angle.xy) / D;
}


float3 maxscale(float4 sin_cos_angle) {
    float2 c = bkwtrans(-radius * sin_cos_angle.xy / (1.0 + radius / distance * sin_cos_angle.z * sin_cos_angle.w), sin_cos_angle);
    float2 a = 0.5 * aspect;
    float2 lo = float2(fwtrans(float2(-a.x, c.y), sin_cos_angle).x,
        fwtrans(float2(c.x, -a.y), sin_cos_angle).y) / aspect;
    float2 hi = float2(fwtrans(float2(+a.x, c.y), sin_cos_angle).x,
        fwtrans(float2(c.x, +a.y), sin_cos_angle).y) / aspect;
    return float3((hi + lo) * aspect * 0.5, max(hi.x - lo.x, hi.y - lo.y));
}


// Calculate the influence of a scanline on the current pixel.
//
// 'distance' is the distance in texture coordinates from the current
// pixel to the scanline in question.
// 'color' is the colour of the scanline at the horizontal location of
// the current pixel.
float4 scanlineWeights(float distance1, float4 color) {
    // "wid" controls the width of the scanline beam, for each RGB
    // channel The "weights" lines basically specify the formula
    // that gives you the profile of the beam, i.e. the intensity as
    // a function of distance from the vertical center of the
    // scanline. In this case, it is gaussian if width=2, and
    // becomes nongaussian for larger widths. Ideally this should
    // be normalized so that the integral across the beam is
    // independent of its width. That is, for a narrower beam
    // "weights" should have a higher peak at the center of the
    // scanline than for a wider beam.
#ifdef USEGAUSSIAN
    float4 wid = 0.3 + 0.1 * mpPow(color, 3.0);
    float v = distance1 / (wid * scanline_weight / 0.3);
    float4 weights = float4(v, v, v, v);
    return (lum + 0.4) * exp(-weights * weights) / wid;
#else
    float4 wid = 2.0 + 2.0 * mpPow(color, 4.0);
    float v = distance1 / scanlineWeight;
    float4 weights = float4(v, v, v, v);
    return (lum + 1.4) * exp(-mpPow(weights * inversesqrt(0.5 * wid), wid)) / (0.6 + 0.2 * wid);
#endif
}


float4 Pass1_PS(float2 pos) {
    const uint2 outputSize = GetOutputSize();
    const uint2 inputSize = GetInputSize();

    float4 sin_cos_angle = float4(sin(float2(xTilt, yTilt)), cos(float2(xTilt, yTilt)));
    float3 stretch = maxscale(sin_cos_angle);
    float2 TextureSize = float2(sharper * inputSize.x, inputSize.y);
    // Resulting X pixel-coordinate of the pixel we're drawing.
    float mod_factor = pos.x * outputSize.x;
    float2 ilfac = float2(1.0, clamp(floor(inputSize.y / 1000.0), 1.0, 2.0));
    float2 one = ilfac / TextureSize;

    // Here's a helpful diagram to keep in mind while trying to
    // understand the code:
    //
    //  |      |      |      |      |
    // -------------------------------
    //  |      |      |      |      |
    //  |  01  |  11  |  21  |  31  | <-- current scanline
    //  |      | @    |      |      |
    // -------------------------------
    //  |      |      |      |      |
    //  |  02  |  12  |  22  |  32  | <-- next scanline
    //  |      |      |      |      |
    // -------------------------------
    //  |      |      |      |      |
    //
    // Each character-cell represents a pixel on the output
    // surface, "@" represents the current pixel (always somewhere
    // in the bottom float of the current scan-line, or the top-float
    // of the next scanline). The grid of lines represents the
    // edges of the texels of the underlying texture.

    // Texture coordinates of the texel containing the active pixel.
    float2 xy = float2(0.0);
    if (curvature > 0) {
        float2 cd = pos;
        cd = (cd - 0.5) * aspect * stretch.z + stretch.xy;
        xy = bkwtrans(cd, sin_cos_angle) / float2(overScanX / 100.0, overScanY / 100.0) / aspect + float2(0.5, 0.5);
    } else {
        xy = pos;
    }

    float2 cd2 = xy;
    cd2 = (cd2 - 0.5) * float2(overScanX, overScanY) / 100.0 + 0.5;
    cd2 = min(cd2, 1.0 - cd2) * aspect;
    float2 cdist = float2(cornerSize, cornerSize);
    cd2 = (cdist - min(cd2, cdist));
    float dist = sqrt(mpDot(cd2, cd2));
    float cval = clamp((cdist.x - dist) * cornerSmooth, 0.0, 1.0);

    float2 ratio_scale = (xy * TextureSize - 0.5) / ilfac;

    float mp_filter = (1.0 / (GetScale().y));
    float2 uv_ratio = fract(ratio_scale);

    // Snap to the center of the underlying texel.

    xy = (floor(ratio_scale) * ilfac + 0.5) / TextureSize;

    // Calculate Lanczos scaling coefficients describing the effect
    // of various neighbour texels in a scanline on the current
    // pixel.
    float4 coeffs = PI * float4(1.0 + uv_ratio.x, uv_ratio.x, 1.0 - uv_ratio.x, 2.0 - uv_ratio.x);

    // Prevent division by zero.
    coeffs = FIX(coeffs);

    // Lanczos2 kernel.
    coeffs = 2.0 * sin(coeffs) * sin(coeffs / 2.0) / (coeffs * coeffs);

    // Normalize.
    coeffs /= mpDot(coeffs, float4(1.0, 1.0, 1.0, 1.0));

    // Calculate the effective colour of the current and next
    // scanlines at the horizontal location of the current pixel,
    // using the Lanczos coefficients above.
    float4 col = clamp(((coeffs) * (mat4x4(TEX2D(xy + float2(-one.x, 0.0)), TEX2D(xy), TEX2D(xy + float2(one.x, 0.0)), TEX2D(xy + float2(2.0 * one.x, 0.0))))),
        0.0, 1.0);
    float4 col2 = clamp(((coeffs) * (mat4x4(TEX2D(xy + float2(-one.x, one.y)), TEX2D(xy + float2(0.0, one.y)), TEX2D(xy + one), TEX2D(xy + float2(2.0 * one.x, one.y))))),
        0.0, 1.0);

    col = mpPow(col, CRTGamma);
    col2 = mpPow(col2, CRTGamma);

    // Calculate the influence of the current and next scanlines on
    // the current pixel.
    float4 weights = scanlineWeights(uv_ratio.y, col);
    float4 weights2 = scanlineWeights(1.0 - uv_ratio.y, col2);

    uv_ratio.y = uv_ratio.y + 1.0 / 3.0 * mp_filter;
    weights = (weights + scanlineWeights(uv_ratio.y, col)) / 3.0;
    weights2 = (weights2 + scanlineWeights(abs(1.0 - uv_ratio.y), col2)) / 3.0;
    uv_ratio.y = uv_ratio.y - 2.0 / 3.0 * mp_filter;
    weights = weights + scanlineWeights(abs(uv_ratio.y), col) / 3.0;
    weights2 = weights2 + scanlineWeights(abs(1.0 - uv_ratio.y), col2) / 3.0;

    float3 mul_res = (col * weights + col2 * weights2).rgb;
    mul_res *= float3(cval, cval, cval);

    // dot-mask emulation:
    // Output pixels are alternately tinted green and magenta.
    float3 dotMaskWeights = mpMix(float3(1.0, 1.0 - dotMask, 1.0), float3(1.0 - dotMask, 1.0, 1.0 - dotMask), floor(mod(mod_factor, 2.0)));
    mul_res *= dotMaskWeights;

    // Convert the image gamma for display on our output device.
    mul_res = mpPow(mul_res, 1.0 / monitorGamma);

    // Color the texel.
    return float4(mul_res, 1.0);
}


void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(OUTPUT, ivec2(mpP), Pass1_PS(mpPos));
}
