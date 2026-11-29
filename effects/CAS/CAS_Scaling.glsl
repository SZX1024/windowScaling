//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Sharpness
//!DEFAULT 0.4
//!MIN 0
//!MAX 1
//!STEP 0.01
float sharpness;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/CAS/CAS_Scaling.hlsl 机械转换，勿手改。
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

// 取消注释此行将降低速度并提高输出质量
// #define CAS_BETTER_DIAGONALS

#define min3(x, y, z) (min(x, min(y, z)))
#define max3(x, y, z) (max(x, max(y, z)))


float3 CasFilter(uint2 ip, float4 const0, float peak) {
    // Scaling algorithm adaptively interpolates between nearest 4 results of the non-scaling algorithm.
    //  a b c d
    //  e f g h
    //  i j k l
    //  m n o p
    // Working these 4 results.
    //  +-----+-----+
    //  |     |     |
    //  |  f..|..g  |
    //  |  .  |  .  |
    //  +-----+-----+
    //  |  .  |  .  |
    //  |  j..|..k  |
    //  |     |     |
    //  +-----+-----+
    float2 pp = float2(ip) * const0.xy + const0.zw;
    float2 fp = floor(pp);
    pp -= fp;
    int2 sp = int2(fp);
    float3 a = texelFetch(INPUT, clamp(ivec2(sp + int2(-1, -1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 b = texelFetch(INPUT, clamp(ivec2(sp + int2(0, -1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 e = texelFetch(INPUT, clamp(ivec2(sp + int2(-1, 0)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 f = texelFetch(INPUT, clamp(ivec2(sp), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 c = texelFetch(INPUT, clamp(ivec2(sp + int2(1, -1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 d = texelFetch(INPUT, clamp(ivec2(sp + int2(2, -1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 g = texelFetch(INPUT, clamp(ivec2(sp + int2(1, 0)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 h = texelFetch(INPUT, clamp(ivec2(sp + int2(2, 0)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 i = texelFetch(INPUT, clamp(ivec2(sp + int2(-1, 1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 j = texelFetch(INPUT, clamp(ivec2(sp + int2(0, 1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 m = texelFetch(INPUT, clamp(ivec2(sp + int2(-1, 2)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 n = texelFetch(INPUT, clamp(ivec2(sp + int2(0, 2)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 k = texelFetch(INPUT, clamp(ivec2(sp + int2(1, 1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 l = texelFetch(INPUT, clamp(ivec2(sp + int2(2, 1)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 o = texelFetch(INPUT, clamp(ivec2(sp + int2(1, 2)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;
    float3 p = texelFetch(INPUT, clamp(ivec2(sp + int2(2, 2)), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb;

    // Soft min and max.
    // These are 2.0x bigger (factored out the extra multiply).
    //  a b c             b
    //  e f g * 0.5  +  e f g * 0.5  [F]
    //  i j k             j
    float mnfR = min3(min3(b.r, e.r, f.r), g.r, j.r);
    float mnfG = min3(min3(b.g, e.g, f.g), g.g, j.g);
    float mnfB = min3(min3(b.b, e.b, f.b), g.b, j.b);
#ifdef CAS_BETTER_DIAGONALS
    float mnfR2 = min3(min3(mnfR, a.r, c.r), i.r, k.r);
    float mnfG2 = min3(min3(mnfG, a.g, c.g), i.g, k.g);
    float mnfB2 = min3(min3(mnfB, a.b, c.b), i.b, k.b);
    mnfR = mnfR + mnfR2;
    mnfG = mnfG + mnfG2;
    mnfB = mnfB + mnfB2;
#endif
    float mxfR = max3(max3(b.r, e.r, f.r), g.r, j.r);
    float mxfG = max3(max3(b.g, e.g, f.g), g.g, j.g);
    float mxfB = max3(max3(b.b, e.b, f.b), g.b, j.b);
#ifdef CAS_BETTER_DIAGONALS
    float mxfR2 = max3(max3(mxfR, a.r, c.r), i.r, k.r);
    float mxfG2 = max3(max3(mxfG, a.g, c.g), i.g, k.g);
    float mxfB2 = max3(max3(mxfB, a.b, c.b), i.b, k.b);
    mxfR = mxfR + mxfR2;
    mxfG = mxfG + mxfG2;
    mxfB = mxfB + mxfB2;
#endif
    //  b c d             c
    //  f g h * 0.5  +  f g h * 0.5  [G]
    //  j k l             k
    float mngR = min3(min3(c.r, f.r, g.r), h.r, k.r);
    float mngG = min3(min3(c.g, f.g, g.g), h.g, k.g);
    float mngB = min3(min3(c.b, f.b, g.b), h.b, k.b);
#ifdef CAS_BETTER_DIAGONALS
    float mngR2 = min3(min3(mngR, b.r, d.r), j.r, l.r);
    float mngG2 = min3(min3(mngG, b.g, d.g), j.g, l.g);
    float mngB2 = min3(min3(mngB, b.b, d.b), j.b, l.b);
    mngR = mngR + mngR2;
    mngG = mngG + mngG2;
    mngB = mngB + mngB2;
#endif
    float mxgR = max3(max3(c.r, f.r, g.r), h.r, k.r);
    float mxgG = max3(max3(c.g, f.g, g.g), h.g, k.g);
    float mxgB = max3(max3(c.b, f.b, g.b), h.b, k.b);
#ifdef CAS_BETTER_DIAGONALS
    float mxgR2 = max3(max3(mxgR, b.r, d.r), j.r, l.r);
    float mxgG2 = max3(max3(mxgG, b.g, d.g), j.g, l.g);
    float mxgB2 = max3(max3(mxgB, b.b, d.b), j.b, l.b);
    mxgR = mxgR + mxgR2;
    mxgG = mxgG + mxgG2;
    mxgB = mxgB + mxgB2;
#endif
    //  e f g             f
    //  i j k * 0.5  +  i j k * 0.5  [J]
    //  m n o             n
    float mnjR = min3(min3(f.r, i.r, j.r), k.r, n.r);
    float mnjG = min3(min3(f.g, i.g, j.g), k.g, n.g);
    float mnjB = min3(min3(f.b, i.b, j.b), k.b, n.b);
#ifdef CAS_BETTER_DIAGONALS
    float mnjR2 = min3(min3(mnjR, e.r, g.r), m.r, o.r);
    float mnjG2 = min3(min3(mnjG, e.g, g.g), m.g, o.g);
    float mnjB2 = min3(min3(mnjB, e.b, g.b), m.b, o.b);
    mnjR = mnjR + mnjR2;
    mnjG = mnjG + mnjG2;
    mnjB = mnjB + mnjB2;
#endif
    float mxjR = max3(max3(f.r, i.r, j.r), k.r, n.r);
    float mxjG = max3(max3(f.g, i.g, j.g), k.g, n.g);
    float mxjB = max3(max3(f.b, i.b, j.b), k.b, n.b);
#ifdef CAS_BETTER_DIAGONALS
    float mxjR2 = max3(max3(mxjR, e.r, g.r), m.r, o.r);
    float mxjG2 = max3(max3(mxjG, e.g, g.g), m.g, o.g);
    float mxjB2 = max3(max3(mxjB, e.b, g.b), m.b, o.b);
    mxjR = mxjR + mxjR2;
    mxjG = mxjG + mxjG2;
    mxjB = mxjB + mxjB2;
#endif
    //  f g h             g
    //  j k l * 0.5  +  j k l * 0.5  [K]
    //  n o p             o
    float mnkR = min3(min3(g.r, j.r, k.r), l.r, o.r);
    float mnkG = min3(min3(g.g, j.g, k.g), l.g, o.g);
    float mnkB = min3(min3(g.b, j.b, k.b), l.b, o.b);
#ifdef CAS_BETTER_DIAGONALS
    float mnkR2 = min3(min3(mnkR, f.r, h.r), n.r, p.r);
    float mnkG2 = min3(min3(mnkG, f.g, h.g), n.g, p.g);
    float mnkB2 = min3(min3(mnkB, f.b, h.b), n.b, p.b);
    mnkR = mnkR + mnkR2;
    mnkG = mnkG + mnkG2;
    mnkB = mnkB + mnkB2;
#endif
    float mxkR = max3(max3(g.r, j.r, k.r), l.r, o.r);
    float mxkG = max3(max3(g.g, j.g, k.g), l.g, o.g);
    float mxkB = max3(max3(g.b, j.b, k.b), l.b, o.b);
#ifdef CAS_BETTER_DIAGONALS
    float mxkR2 = max3(max3(mxkR, f.r, h.r), n.r, p.r);
    float mxkG2 = max3(max3(mxkG, f.g, h.g), n.g, p.g);
    float mxkB2 = max3(max3(mxkB, f.b, h.b), n.b, p.b);
    mxkR = mxkR + mxkR2;
    mxkG = mxkG + mxkG2;
    mxkB = mxkB + mxkB2;
#endif
    // Smooth minimum distance to signal limit divided by smooth max.
    float rcpMfR = (1.0 / (mxfR));
    float rcpMfG = (1.0 / (mxfG));
    float rcpMfB = (1.0 / (mxfB));
    float rcpMgR = (1.0 / (mxgR));
    float rcpMgG = (1.0 / (mxgG));
    float rcpMgB = (1.0 / (mxgB));
    float rcpMjR = (1.0 / (mxjR));
    float rcpMjG = (1.0 / (mxjG));
    float rcpMjB = (1.0 / (mxjB));
    float rcpMkR = (1.0 / (mxkR));
    float rcpMkG = (1.0 / (mxkG));
    float rcpMkB = (1.0 / (mxkB));

#ifdef CAS_BETTER_DIAGONALS
    float ampfR = clamp(min(mnfR, 2.0 - mxfR) * rcpMfR, 0.0, 1.0);
    float ampfG = clamp(min(mnfG, 2.0 - mxfG) * rcpMfG, 0.0, 1.0);
    float ampfB = clamp(min(mnfB, 2.0 - mxfB) * rcpMfB, 0.0, 1.0);
    float ampgR = clamp(min(mngR, 2.0 - mxgR) * rcpMgR, 0.0, 1.0);
    float ampgG = clamp(min(mngG, 2.0 - mxgG) * rcpMgG, 0.0, 1.0);
    float ampgB = clamp(min(mngB, 2.0 - mxgB) * rcpMgB, 0.0, 1.0);
    float ampjR = clamp(min(mnjR, 2.0 - mxjR) * rcpMjR, 0.0, 1.0);
    float ampjG = clamp(min(mnjG, 2.0 - mxjG) * rcpMjG, 0.0, 1.0);
    float ampjB = clamp(min(mnjB, 2.0 - mxjB) * rcpMjB, 0.0, 1.0);
    float ampkR = clamp(min(mnkR, 2.0 - mxkR) * rcpMkR, 0.0, 1.0);
    float ampkG = clamp(min(mnkG, 2.0 - mxkG) * rcpMkG, 0.0, 1.0);
    float ampkB = clamp(min(mnkB, 2.0 - mxkB) * rcpMkB, 0.0, 1.0);
#else
    float ampfR = clamp(min(mnfR, 1.0 - mxfR) * rcpMfR, 0.0, 1.0);
    float ampfG = clamp(min(mnfG, 1.0 - mxfG) * rcpMfG, 0.0, 1.0);
    float ampfB = clamp(min(mnfB, 1.0 - mxfB) * rcpMfB, 0.0, 1.0);
    float ampgR = clamp(min(mngR, 1.0 - mxgR) * rcpMgR, 0.0, 1.0);
    float ampgG = clamp(min(mngG, 1.0 - mxgG) * rcpMgG, 0.0, 1.0);
    float ampgB = clamp(min(mngB, 1.0 - mxgB) * rcpMgB, 0.0, 1.0);
    float ampjR = clamp(min(mnjR, 1.0 - mxjR) * rcpMjR, 0.0, 1.0);
    float ampjG = clamp(min(mnjG, 1.0 - mxjG) * rcpMjG, 0.0, 1.0);
    float ampjB = clamp(min(mnjB, 1.0 - mxjB) * rcpMjB, 0.0, 1.0);
    float ampkR = clamp(min(mnkR, 1.0 - mxkR) * rcpMkR, 0.0, 1.0);
    float ampkG = clamp(min(mnkG, 1.0 - mxkG) * rcpMkG, 0.0, 1.0);
    float ampkB = clamp(min(mnkB, 1.0 - mxkB) * rcpMkB, 0.0, 1.0);
#endif
    // Shaping amount of sharpening.
    ampfR = sqrt(ampfR);
    ampfG = sqrt(ampfG);
    ampfB = sqrt(ampfB);
    ampgR = sqrt(ampgR);
    ampgG = sqrt(ampgG);
    ampgB = sqrt(ampgB);
    ampjR = sqrt(ampjR);
    ampjG = sqrt(ampjG);
    ampjB = sqrt(ampjB);
    ampkR = sqrt(ampkR);
    ampkG = sqrt(ampkG);
    ampkB = sqrt(ampkB);

    // Filter shape.
    //  0 w 0
    //  w 1 w
    //  0 w 0
    float wfR = ampfR * peak;
    float wfG = ampfG * peak;
    float wfB = ampfB * peak;
    float wgR = ampgR * peak;
    float wgG = ampgG * peak;
    float wgB = ampgB * peak;
    float wjR = ampjR * peak;
    float wjG = ampjG * peak;
    float wjB = ampjB * peak;
    float wkR = ampkR * peak;
    float wkG = ampkG * peak;
    float wkB = ampkB * peak;
    // Blend between 4 results.
    //  s t
    //  u v
    float s = (1.0 - pp.x) * (1.0 - pp.y);
    float t = pp.x * (1.0 - pp.y);
    float u = (1.0 - pp.x) * pp.y;
    float v = pp.x * pp.y;
    // Thin edges to hide bilinear interpolation (helps diagonals).
    float thinB = 1.0 / 32.0;

    s *= (1.0 / (thinB + (mxfG - mnfG)));
    t *= (1.0 / (thinB + (mxgG - mngG)));
    u *= (1.0 / (thinB + (mxjG - mnjG)));
    v *= (1.0 / (thinB + (mxkG - mnkG)));

    // Final weighting.
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    //  _____  _____  _____  _____
    //         fs        gt
    //
    //  _____  _____  _____  _____
    //  fs      s gt  fs  t     gt
    //         ju        kv
    //  _____  _____  _____  _____
    //         fs        gt
    //  ju      u kv  ju  v     kv
    //  _____  _____  _____  _____
    //
    //         ju        kv
    float qbeR = wfR * s;
    float qbeG = wfG * s;
    float qbeB = wfB * s;
    float qchR = wgR * t;
    float qchG = wgG * t;
    float qchB = wgB * t;
    float qfR = wgR * t + wjR * u + s;
    float qfG = wgG * t + wjG * u + s;
    float qfB = wgB * t + wjB * u + s;
    float qgR = wfR * s + wkR * v + t;
    float qgG = wfG * s + wkG * v + t;
    float qgB = wfB * s + wkB * v + t;
    float qjR = wfR * s + wkR * v + u;
    float qjG = wfG * s + wkG * v + u;
    float qjB = wfB * s + wkB * v + u;
    float qkR = wgR * t + wjR * u + v;
    float qkG = wgG * t + wjG * u + v;
    float qkB = wgB * t + wjB * u + v;
    float qinR = wjR * u;
    float qinG = wjG * u;
    float qinB = wjB * u;
    float qloR = wkR * v;
    float qloG = wkG * v;
    float qloB = wkB * v;
    // Filter.
    // Using green coef only, depending on dead code removal to strip out the extra overhead.
    float rcpWG = (1.0 / (2.0 * qbeG + 2.0 * qchG + 2.0 * qinG + 2.0 * qloG + qfG + qgG + qjG + qkG));

    return float3(
        clamp((b.r * qbeG + e.r * qbeG + c.r * qchG + h.r * qchG + i.r * qinG + n.r * qinG + l.r * qloG + o.r * qloG + f.r * qfG + g.r * qgG + j.r * qjG + k.r * qkG) * rcpWG, 0.0, 1.0),
        clamp((b.g * qbeG + e.g * qbeG + c.g * qchG + h.g * qchG + i.g * qinG + n.g * qinG + l.g * qloG + o.g * qloG + f.g * qfG + g.g * qgG + j.g * qjG + k.g * qkG) * rcpWG, 0.0, 1.0),
        clamp((b.b * qbeG + e.b * qbeG + c.b * qchG + h.b * qchG + i.b * qinG + n.b * qinG + l.b * qloG + o.b * qloG + f.b * qfG + g.b * qgG + j.b * qjG + k.b * qkG) * rcpWG, 0.0, 1.0)
    );
}



void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = blockStart + Rmp8x8(threadId.x);

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float4 const0;
    const0.xy = GetInputSize() * GetOutputPt();
    const0.zw = 0.5 * const0.xy - 0.5;

    const float peak = float(-(1.0 / (mpMix(8.0, 5.0, sharpness))));

    mpStore(OUTPUT, ivec2(gxy), float4(CasFilter(gxy, const0, peak), 1));

    gxy.x += 8u;
    mpStore(OUTPUT, ivec2(gxy), float4(CasFilter(gxy, const0, peak), 1));

    gxy.y += 8u;
    mpStore(OUTPUT, ivec2(gxy), float4(CasFilter(gxy, const0, peak), 1));

    gxy.x -= 8u;
    mpStore(OUTPUT, ivec2(gxy), float4(CasFilter(gxy, const0, peak), 1));
}
