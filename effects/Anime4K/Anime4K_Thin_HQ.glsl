//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Strength
//!DEFAULT 0.6
//!MIN 0.1
//!MAX 10
//!STEP 0.1
float strength;

//!PARAMETER
//!LABEL Iterations
//!DEFAULT 1
//!MIN 1
//!MAX 10
//!STEP 1
int iterations;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
Texture2D OUTPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16_FLOAT
Texture2D tex1;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16_FLOAT
Texture2D tex2;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE tex2
SamplerState sam;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam1;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE tex1
SamplerState sam1_2;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Anime4K/Anime4K_Thin_HQ.hlsl 机械转换，勿手改。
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


#ifdef MP_INLINE_PARAMS

#endif

//!PASS 1
//!DESC Sobel
//!IN INPUT
//!OUT tex2
//!BLOCK_SIZE 16
//!NUM_THREADS 64

float GetLuma(float3 rgb) {
    return mpDot(float3(0.299, 0.587, 0.114), rgb);
}


void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }
    float2 inputPt = GetInputPt();

    uint i, j;

    float src[4][4];
    
    for (i = 0; i <= 2; i += 2) {
        
        for (j = 0; j <= 2; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const float4 sr = mpGatherRed(INPUT, tpos);
            const float4 sg = mpGatherGreen(INPUT, tpos);
            const float4 sb = mpGatherBlue(INPUT, tpos);

            // w z
            // x y
            src[i][j] = GetLuma(float3(sr.w, sg.w, sb.w));
            src[i][j + 1] = GetLuma(float3(sr.x, sg.x, sb.x));
            src[i + 1][j] = GetLuma(float3(sr.z, sg.z, sb.z));
            src[i + 1][j + 1] = GetLuma(float3(sr.y, sg.y, sb.y));
        }
    }

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            uint2 destPos = gxy + uint2(i - 1, j - 1);

            float xgrad = (-src[i - 1][j - 1] + src[i + 1][j - 1] - src[i - 1][j] + src[i + 1][j] - src[i - 1][j] + src[i + 1][j] - src[i - 1][j + 1] + src[i + 1][j + 1]) / 8.0;
            float ygrad = (-src[i - 1][j - 1] - src[i][j - 1] - src[i][j - 1] - src[i + 1][j - 1] + src[i - 1][j + 1] + src[i][j + 1] + src[i][j + 1] + src[i + 1][j + 1]) / 8.0;

            // Computes the luminance's gradient
            float norm = sqrt(xgrad * xgrad + ygrad * ygrad);
            mpStore(tex2, ivec2(destPos), float2(mpPow(norm, 0.7), 0));
        }
    }
}

//!PASS 2
//!DESC Gaussian-X
//!IN tex2
//!OUT tex1
//!BLOCK_SIZE 16
//!NUM_THREADS 64

float gaussian(float x, float s, float m) {
    float scaled = (x - m) / s;
    return exp(-0.5 * scaled * scaled);
}


void Pass2(uint2 blockStart, uint3 threadId) {
    const uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    const uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }
    const float2 inputPt = GetInputPt();

    // Spatial window size, must be a positive real number.
    const float SPATIAL_SIGMA = 2.0 * GetInputSize().y / 1080.0;
    // Kernel size, must be an positive odd integer.
    const int KERNELSIZE = max(int(ceil(SPATIAL_SIGMA * 2.0)), 1) * 2 + 1;
    //Half of the kernel size without remainder. Must be equal to trunc(KERNELSIZE/2).
    const int KERNELHALFSIZE = KERNELSIZE >> 1;

    
    for (uint i = 0; i <= 1; ++i) {
        
        for (uint j = 0; j <= 1; ++j) {
            const uint2 destPos = gxy + uint2(i, j);

            if (i != 0 || j != 0) {
                if (destPos.x >= inputSize.x || destPos.y >= inputSize.y) {
                    continue;
                }
            }

            const float2 pos = (destPos + 0.5) * inputPt;

            float g = 0.0;
            float gn = 0.0;

            for (int k = 0; k < KERNELSIZE; ++k) {
                int di = k - KERNELHALFSIZE;
                float gf = gaussian(di, SPATIAL_SIGMA, 0.0);
                g = g + textureLod(tex2, pos + float2(di * inputPt.x, 0.0), 0.0).x * gf;
                gn = gn + gf;
            }

            mpStore(tex1, ivec2(destPos), float2(g / gn, 0));
        }
    }
}

//!PASS 3
//!DESC Gaussian-Y
//!IN tex1
//!OUT tex2
//!BLOCK_SIZE 16
//!NUM_THREADS 64

float gaussian(float x, float s, float m) {
    float scaled = (x - m) / s;
    return exp(-0.5 * scaled * scaled);
}


void Pass3(uint2 blockStart, uint3 threadId) {
    const uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    const uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }
    const float2 inputPt = GetInputPt();

    // Spatial window size, must be a positive real number.
    const float SPATIAL_SIGMA = 2.0 * GetInputSize().y / 1080.0;
    // Kernel size, must be an positive odd integer.
    const int KERNELSIZE = max(int(ceil(SPATIAL_SIGMA * 2.0)), 1) * 2 + 1;
    //Half of the kernel size without remainder. Must be equal to trunc(KERNELSIZE/2).
    const int KERNELHALFSIZE = KERNELSIZE >> 1;

    
    for (uint i = 0; i <= 1; ++i) {
        
        for (uint j = 0; j <= 1; ++j) {
            const uint2 destPos = gxy + uint2(i, j);

            if (i != 0 || j != 0) {
                if (destPos.x >= inputSize.x || destPos.y >= inputSize.y) {
                    continue;
                }
            }

            const float2 pos = (destPos + 0.5) * inputPt;

            float g = 0.0;
            float gn = 0.0;

            for (int k = 0; k < KERNELSIZE; ++k) {
                int di = k - KERNELHALFSIZE;
                float gf = gaussian(di, SPATIAL_SIGMA, 0.0);

                g = g + textureLod(tex1, pos + float2(0, di * inputPt.y), 0.0).x * gf;
                gn = gn + gf;
            }

            mpStore(tex2, ivec2(destPos), float2(g / gn, 0));
        }
    }
}

//!PASS 4
//!DESC Kernel
//!IN tex2
//!OUT tex1
//!BLOCK_SIZE 16
//!NUM_THREADS 64

void Pass4(uint2 blockStart, uint3 threadId) {
    const uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    const uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }
    const float2 inputPt = GetInputPt();

    uint i, j;

    float src[4][4];
    
    for (i = 0; i <= 2; i += 2) {
        
        for (j = 0; j <= 2; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const float4 sr = mpGatherRed(tex2, tpos);

            // w z
            // x y
            src[i][j] = sr.w;
            src[i][j + 1] = sr.x;
            src[i + 1][j] = sr.z;
            src[i + 1][j + 1] = sr.y;
        }
    }

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            uint2 destPos = gxy + uint2(i - 1, j - 1);

            float xgrad = -src[i - 1][j - 1] + src[i + 1][j - 1] - src[i - 1][j] + src[i + 1][j] - src[i - 1][j] + src[i + 1][j] - src[i - 1][j + 1] + src[i + 1][j + 1];
            float ygrad = -src[i - 1][j - 1] - src[i][j - 1] - src[i][j - 1] - src[i + 1][j - 1] + src[i - 1][j + 1] + src[i][j + 1] + src[i][j + 1] + src[i + 1][j + 1];

            // Computes the luminance's gradient
            mpStore(tex1, ivec2(destPos), float2(xgrad, ygrad) / 8.0);
        }
    }
}

//!PASS 5
//!DESC Warp
//!IN tex1, INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64

void Pass5(uint2 blockStart, uint3 threadId) {
    const uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    const float2 inputPt = GetInputPt();
    const float relstr = GetInputSize().y / 1080.0 * strength;

    
    for (uint i = 0; i <= 1; ++i) {
        
        for (uint j = 0; j <= 1; ++j) {
            const uint2 destPos = gxy + uint2(i, j);

            float2 pos = (destPos + 0.5) * inputPt;

            for (int i = 0; i < iterations; ++i) {
                float2 dn = textureLod(tex1, pos, 0.0).xy;
                float2 dd = (dn / (length(dn) + 0.01)) * inputPt * relstr; //Quasi-normalization for large vectors, avoids divide by zero
                pos -= dd;
            }

            mpStore(OUTPUT, ivec2(destPos), textureLod(INPUT, pos, 0.0));
        }
    }
}
