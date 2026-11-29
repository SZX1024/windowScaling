//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Sharpness
//!DEFAULT 0.8
//!MIN 0
//!MAX 2
//!STEP 0.01
float curveHeight;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Sharpen/AdaptiveSharpen.hlsl 机械转换，勿手改。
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
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64

// Defined values under this row are "optimal" DO NOT CHANGE IF YOU DO NOT KNOW WHAT YOU ARE DOING!

#define curveslope      (curveHeight*1.5)   // Sharpening curve slope, edge region
#define D_overshoot     0.016                // Max dark overshoot before max compression
#define D_comp_ratio    0.250                // Max compression ratio, dark overshoot (1/0.25=4x)
#define L_overshoot     0.004                // Max light overshoot before max compression
#define L_comp_ratio    0.167                // Max compression ratio, light overshoot (1/0.167=6x)
#define max_scale_lim   10.0                 // Abs change before max compression (1/10=±10%)

// Colour to greyscale, fast approx gamma
float CtG(float3 RGB) { return  sqrt((1.0 / 3.0) * ((RGB * RGB).r + (RGB * RGB).g + (RGB * RGB).b)); }



void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    int i, j;

    float4 src[8][8];
    
    for (i = 0; i <= 6; i += 2) {
        
        for (j = 0; j <= 6; j += 2) {
            // 四角共 16 个纹素无需采样
            if ((i == 0 && j == 0) || (i == 6 && j == 0) || (i == 0 && j == 6) || (i == 6 && j == 6)) {
                continue;
            }

            float2 tpos = (int2(gxy) + int2(i, j) - 2) * inputPt;
            const float4 sr = mpGatherRed(INPUT, tpos);
            const float4 sg = mpGatherGreen(INPUT, tpos);
            const float4 sb = mpGatherBlue(INPUT, tpos);

            // w z
            // x y
            src[i][j].rgb = float3(sr.w, sg.w, sb.w);
            src[i][j].w = CtG(src[i][j].rgb);
            src[i][j + 1].rgb = float3(sr.x, sg.x, sb.x);
            src[i][j + 1].w = CtG(src[i][j + 1].rgb);
            src[i + 1][j].rgb = float3(sr.z, sg.z, sb.z);
            src[i + 1][j].w = CtG(src[i + 1][j].rgb);
            src[i + 1][j + 1].rgb = float3(sr.y, sg.y, sb.y);
            src[i + 1][j + 1].w = CtG(src[i + 1][j + 1].rgb);
        }
    }

    
    for (i = 0; i <= 1; ++i) {
        
        for (j = 0; j <= 1; ++j) {
            const uint2 destPos = gxy + uint2(i, j);

            float2 pos = (destPos + 0.5) * inputPt;

            // Get points and saturate out of range values (BTB & WTW)
            // [                c22               ]
            // [           c24, c9,  c23          ]
            // [      c21, c1,  c2,  c3, c18      ]
            // [ c19, c10, c4,  c0,  c5, c11, c16 ]
            // [      c20, c6,  c7,  c8, c17      ]
            // [           c15, c12, c14          ]
            // [                c13               ]

            // Blur, gauss 3x3
            float3    blur = (2 * (src[i + 3][j + 2].rgb + src[i + 2][j + 3].rgb + src[i + 4][j + 3].rgb + src[i + 3][j + 4].rgb) + (src[i + 2][j + 2].rgb + src[i + 4][j + 2].rgb + src[i + 2][j + 4].rgb + src[i + 4][j + 4].rgb) + 4 * src[i + 3][j + 3].rgb) / 16;
            float    blur_Y = (blur.r * (1.0 / 3.0) + blur.g * (1.0 / 3.0) + blur.b * (1.0 / 3.0));

            // Edge detection
            // Matrix, relative weights
            // [           1          ]
            // [       4,  4,  4      ]
            // [   1,  4,  4,  4,  1  ]
            // [       4,  4,  4      ]
            // [           1          ]
            float    edge = length(abs(blur - src[i + 3][j + 3].rgb) + abs(blur - src[i + 2][j + 2].rgb) + abs(blur - src[i + 3][j + 2].rgb) + abs(blur - src[i + 4][j + 2].rgb)
                + abs(blur - src[i + 2][j + 3].rgb) + abs(blur - src[i + 4][j + 3].rgb) + abs(blur - src[i + 2][j + 4].rgb) + abs(blur - src[i + 3][j + 4].rgb) + abs(blur - src[i + 4][j + 4].rgb)
                + 0.25 * (abs(blur - src[i + 3][j + 1].rgb) + abs(blur - src[i + 1][j + 3].rgb) + abs(blur - src[i + 5][j + 3].rgb) + abs(blur - src[i + 3][j + 5].rgb))) * (1.0 / 3.0);

            // Edge detect contrast compression, center = 0.5
            edge *= min((0.8 + 2.7 * mpPow(2, (-7.4 * blur_Y))), 3.2);

            // RGB to greyscale
            float    c0_Y = src[i + 3][j + 3].w;

            float    kernel[25] = float[25](c0_Y, src[i + 2][j + 2].w, src[i + 3][j + 2].w, src[i + 4][j + 2].w, src[i + 2][j + 3].w, src[i + 4][j + 3].w, src[i + 2][j + 4].w, src[i + 3][j + 4].w, src[i + 4][j + 4].w, src[i + 3][j + 1].w, src[i + 1][j + 3].w, src[i + 5][j + 3].w, src[i + 3][j + 5].w, src[i + 3][j + 6].w, src[i + 4][j + 5].w, src[i + 2][j + 5].w, src[i + 6][j + 3].w, src[i + 5][j + 4].w, src[i + 5][j + 2].w, src[i][j + 3].w, src[i + 1][j + 4].w, src[i + 1][j + 2].w, src[i + 3][j].w, src[i + 4][j + 1].w, src[i + 2][j + 1].w);

            // Partial laplacian outer pixel weighting scheme
            float    mdiff_c0 = 0.03 + 4 * (abs(kernel[0] - kernel[2]) + abs(kernel[0] - kernel[4])
                + abs(kernel[0] - kernel[5]) + abs(kernel[0] - kernel[7])
                + 0.25 * (abs(kernel[0] - kernel[1]) + abs(kernel[0] - kernel[3])
                    + abs(kernel[0] - kernel[6]) + abs(kernel[0] - kernel[8])));

            float    mdiff_c9 = (abs(kernel[9] - kernel[2]) + abs(kernel[9] - kernel[24])
                + abs(kernel[9] - kernel[23]) + abs(kernel[9] - kernel[22])
                + 0.5 * (abs(kernel[9] - kernel[1]) + abs(kernel[9] - kernel[3])));

            float    mdiff_c10 = (abs(kernel[10] - kernel[20]) + abs(kernel[10] - kernel[19])
                + abs(kernel[10] - kernel[21]) + abs(kernel[10] - kernel[4])
                + 0.5 * (abs(kernel[10] - kernel[1]) + abs(kernel[10] - kernel[6])));

            float    mdiff_c11 = (abs(kernel[11] - kernel[17]) + abs(kernel[11] - kernel[5])
                + abs(kernel[11] - kernel[18]) + abs(kernel[11] - kernel[16])
                + 0.5 * (abs(kernel[11] - kernel[3]) + abs(kernel[11] - kernel[8])));

            float    mdiff_c12 = (abs(kernel[12] - kernel[13]) + abs(kernel[12] - kernel[15])
                + abs(kernel[12] - kernel[7]) + abs(kernel[12] - kernel[14])
                + 0.5 * (abs(kernel[12] - kernel[6]) + abs(kernel[12] - kernel[8])));

            float4    weights = float4((min((mdiff_c0 / mdiff_c9), 2.0)), (min((mdiff_c0 / mdiff_c10), 2.0)),
                (min((mdiff_c0 / mdiff_c11), 2.0)), (min((mdiff_c0 / mdiff_c12), 2.0)));

            // Negative laplace matrix
             // Matrix, relative weights, *Varying 0<->8
             // [          8*         ]
             // [      4,  1,  4      ]
             // [  8*, 1,      1,  8* ]
             // [      4,  1,  4      ]
             // [          8*         ]
            float    neg_laplace = (0.25 * (kernel[2] + kernel[4] + kernel[5] + kernel[7])
                + (kernel[1] + kernel[3] + kernel[6] + kernel[8])
                + ((kernel[9] * weights.x) + (kernel[10] * weights.y)
                    + (kernel[11] * weights.z) + (kernel[12] * weights.w)))
                / (5 + weights.x + weights.y + weights.z + weights.w);

            // Compute sharpening magnitude function, x = edge mag, y = laplace operator mag
            float    sharpen_val = 0.01 + (curveHeight / (curveslope * mpPow(edge, 3.5) + 0.5))
                - (curveHeight / (8192 * mpPow((edge * 2.2), 4.5) + 0.5));

            // Calculate sharpening diff and scale
            float    sharpdiff = (c0_Y - neg_laplace) * (sharpen_val * 0.8);

            // Calculate local near min & max, partial cocktail sort (No branching!)
            
            for (int k = 0; k < 2; ++k) {
                
                for (int i1 = 1 + k; i1 < 25 - k; ++i1) {
                    float temp = kernel[i1 - 1];
                    kernel[i1 - 1] = min(kernel[i1 - 1], kernel[i1]);
                    kernel[i1] = max(temp, kernel[i1]);
                }

                
                for (int i2 = 23 - k; i2 > k; --i2) {
                    float temp = kernel[i2 - 1];
                    kernel[i2 - 1] = min(kernel[i2 - 1], kernel[i2]);
                    kernel[i2] = max(temp, kernel[i2]);
                }
            }

            float    nmax = max(((kernel[23] + kernel[24]) / 2), c0_Y);
            float    nmin = min(((kernel[0] + kernel[1]) / 2), c0_Y);

            // Calculate tanh scale factor, pos/neg
            float    nmax_scale = max((1 / ((nmax - c0_Y) + L_overshoot)), max_scale_lim);
            float    nmin_scale = max((1 / ((c0_Y - nmin) + D_overshoot)), max_scale_lim);

            // Soft limit sharpening with tanh, mix to control maximum compression
            sharpdiff = mpMix((tanh((max(sharpdiff, 0.0)) * nmax_scale) / nmax_scale), (max(sharpdiff, 0.0)), L_comp_ratio)
                + mpMix((tanh((min(sharpdiff, 0.0)) * nmin_scale) / nmin_scale), (min(sharpdiff, 0.0)), D_comp_ratio);

            mpStore(OUTPUT, ivec2(destPos), float4(src[i + 3][j + 3].rgb + sharpdiff, 1));
        }
    }
}
