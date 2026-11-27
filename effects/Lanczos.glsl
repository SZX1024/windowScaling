//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Anti-ringing Strength
//!DEFAULT 0.5
//!MIN 0
//!MAX 1
//!STEP 0.01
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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Lanczos.hlsl 机械转换，勿手改。
// 手工修订：见 tools/hlsl2glsl.py 的 FIXUPS 表（本文件 0 处）。

// ---- HLSL 兼容层（tools/hlsl2glsl.py 注入，对应 docs/MAGPIEFX-GLSL.md §7）----
#define MF float

// 纹理写入：越界写丢弃（等价 D3D 对 RWTexture2D 越界写的处理）
void mpStore(image2D dst, ivec2 p, vec4 v)
{
    if (all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, ivec2(imageSize(dst))))) {
        imageStore(dst, p, v);
    }
}

// HLSL Gather4 模拟。D3D 的 2x2 footprint 与双线性一致（纹素 floor(uv*size-0.5) 起），
// 返回分量顺序为 (x, y, z, w) = (左下, 右下, 右上, 左上)：
//   w z        左上 w = base           右上 z = base + (1, 0)
//   x y        左下 x = base + (0, 1)  右下 y = base + (1, 1)
struct MpGather4 {
    vec4 x, y, z, w;
};

MpGather4 mpGather(sampler2D t, vec2 uv)
{
    ivec2 size = textureSize(t, 0);
    ivec2 base = ivec2(floor(uv * vec2(size) - 0.5));
    ivec2 hi = size - 1;
    MpGather4 g;
    g.w = texelFetch(t, clamp(base, ivec2(0), hi), 0);
    g.z = texelFetch(t, clamp(base + ivec2(1, 0), ivec2(0), hi), 0);
    g.x = texelFetch(t, clamp(base + ivec2(0, 1), ivec2(0), hi), 0);
    g.y = texelFetch(t, clamp(base + ivec2(1, 1), ivec2(0), hi), 0);
    return g;
}

vec4 mpGatherRed(sampler2D t, vec2 uv)
{
    MpGather4 g = mpGather(t, uv);
    return vec4(g.x.r, g.y.r, g.z.r, g.w.r);
}

vec4 mpGatherGreen(sampler2D t, vec2 uv)
{
    MpGather4 g = mpGather(t, uv);
    return vec4(g.x.g, g.y.g, g.z.g, g.w.g);
}

vec4 mpGatherBlue(sampler2D t, vec2 uv)
{
    MpGather4 g = mpGather(t, uv);
    return vec4(g.x.b, g.y.b, g.z.b, g.w.b);
}

vec4 mpGatherAlpha(sampler2D t, vec2 uv)
{
    MpGather4 g = mpGather(t, uv);
    return vec4(g.x.a, g.y.a, g.z.a, g.w.a);
}

//!PASS 1
//!STYLE PS
//!IN INPUT
//!OUT OUTPUT

#define FIX(c) max(abs(c), 1e-5)
#define PI 3.14159265359
#define min4(a, b, c, d) min(min(a, b), min(c, d))
#define max4(a, b, c, d) max(max(a, b), max(c, d))

float3 weight3(float x) {
    const float rcpRadius = 1.0 / 3.0;
    float3 s = FIX(2.0 * PI * float3(x - 1.5, x - 0.5, x + 0.5));
    // Lanczos3. Note: we normalize outside this function, so no point in multiplying by radius.
    return /*radius **/ sin(s) * sin(s * rcpRadius) * (1.0 / (s * s));
}

float4 Pass1(float2 pos) {
    pos *= GetInputSize();
    float2 inputPt = GetInputPt();

    uint i, j;

    float2 f = fract(pos.xy + 0.5);
    float3 linetaps1 = weight3(0.5 - f.x * 0.5);
    float3 linetaps2 = weight3(1.0 - f.x * 0.5);
    float3 columntaps1 = weight3(0.5 - f.y * 0.5);
    float3 columntaps2 = weight3(1.0 - f.y * 0.5);

    // make sure all taps added together is exactly 1.0, otherwise some
    // (very small) distortion can occur
    float suml = dot(linetaps1, float3(1, 1, 1)) + dot(linetaps2, float3(1, 1, 1));
    float sumc = dot(columntaps1, float3(1, 1, 1)) + dot(columntaps2, float3(1, 1, 1));
    linetaps1 /= suml;
    linetaps2 /= suml;
    columntaps1 /= sumc;
    columntaps2 /= sumc;

    pos -= f + 1.5;

    float3 src[6][6];

    
    for (i = 0; i <= 4; i += 2) {
        
        for (j = 0; j <= 4; j += 2) {
            float2 tpos = (pos + uint2(i, j)) * inputPt;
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

    // final sum and weight normalization

    float3 color = float3(0, 0, 0);
    
    for (i = 0; i <= 4; i += 2) {
        // HLSL 的 vec * float3x3(a,b,c) 等价于 vec.x*a + vec.y*b + vec.z*c（转换器不支持该构造器，此处手工展开）
        color += (linetaps1.x * src[0][i] + linetaps1.y * src[2][i] + linetaps1.z * src[4][i]
                  + linetaps2.x * src[1][i] + linetaps2.y * src[3][i] + linetaps2.z * src[5][i])
                 * columntaps1[i / 2];
        color += (linetaps1.x * src[0][i + 1] + linetaps1.y * src[2][i + 1] + linetaps1.z * src[4][i + 1]
                  + linetaps2.x * src[1][i + 1] + linetaps2.y * src[3][i + 1] + linetaps2.z * src[5][i + 1])
                 * columntaps2[i / 2];
    }

    // 抗振铃
    float3 min_sample = min4(src[2][2], src[3][2], src[2][3], src[3][3]);
    float3 max_sample = max4(src[2][2], src[3][2], src[2][3], src[3][3]);
    color = mix(color, clamp(color, min_sample, max_sample), ARStrength);

    return float4(color, 1);
}
