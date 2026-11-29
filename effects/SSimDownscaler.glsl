//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Oversharp
//!DEFAULT 1
//!MIN 1
//!MAX 3
//!STEP 0.1
float oversharp;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT OUTPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D L2;

//!TEXTURE
//!WIDTH OUTPUT_WIDTH
//!HEIGHT OUTPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D L2_2;

//!TEXTURE
//!WIDTH OUTPUT_WIDTH
//!HEIGHT OUTPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D MR;

//!TEXTURE
//!WIDTH OUTPUT_WIDTH
//!HEIGHT OUTPUT_HEIGHT
//!FORMAT R8G8B8A8_UNORM
Texture2D POSTKERNEL;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE L2
SamplerState sam;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE POSTKERNEL
SamplerState sam_2;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE L2_2
SamplerState sam_3;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE MR
SamplerState sam_4;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam1;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/SSimDownscaler.hlsl 机械转换，勿手改。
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
//!DESC CatumllRom
//!IN INPUT
//!OUT POSTKERNEL
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

// 模拟 mpv 的内置缩放 (CatmullRom)

float4 weight4(float x) {
    // Sharper version.  May look better in some cases. B=0, C=0.75
    return float4(
        ((-0.75 * x + 1.5) * x - 0.75) * x,
        (1.25 * x - 2.25) * x * x + 1.0,
        ((-1.25 * x + 1.5) * x + 0.75) * x,
        (0.75 * x - 0.75) * x * x
    );
}


float4 Pass1_PS(float2 pos) {
    const float2 inputPt = GetInputPt();
    const float2 inputSize = GetInputSize();

    pos *= inputSize;
    float2 pos1 = floor(pos - 0.5) + 0.5;
    float2 f = pos - pos1;

    float4 rowtaps = weight4(f.x);
    float4 coltaps = weight4(f.y);

    float2 uv1 = pos1 * inputPt;
    float2 uv0 = uv1 - inputPt;
    float2 uv2 = uv1 + inputPt;
    float2 uv3 = uv2 + inputPt;

    float u_weight_sum = rowtaps.y + rowtaps.z;
    float u_middle_offset = rowtaps.z * inputPt.x / u_weight_sum;
    float u_middle = uv1.x + u_middle_offset;

    float v_weight_sum = coltaps.y + coltaps.z;
    float v_middle_offset = coltaps.z * inputPt.y / v_weight_sum;
    float v_middle = uv1.y + v_middle_offset;

    int2 coord_top_left = int2(max(uv0 * inputSize, 0.5));
    int2 coord_bottom_right = int2(min(uv3 * inputSize, inputSize - 0.5));

    float3 top = texelFetch(INPUT, clamp(ivec2(coord_top_left), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb * rowtaps.x;
    top += textureLod(INPUT, float2(u_middle, uv0.y), 0.0).rgb * u_weight_sum;
    top += texelFetch(INPUT, clamp(ivec2(coord_bottom_right.x, coord_top_left.y), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb * rowtaps.w;
    float3 total = top * coltaps.x;

    float3 middle = textureLod(INPUT, float2(uv0.x, v_middle), 0.0).rgb * rowtaps.x;
    middle += textureLod(INPUT, float2(u_middle, v_middle), 0.0).rgb * u_weight_sum;
    middle += textureLod(INPUT, float2(uv3.x, v_middle), 0.0).rgb * rowtaps.w;
    total += middle * v_weight_sum;

    float3 bottom = texelFetch(INPUT, clamp(ivec2(coord_top_left.x, coord_bottom_right.y), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb * rowtaps.x;
    bottom += textureLod(INPUT, float2(u_middle, uv3.y), 0.0).rgb * u_weight_sum;
    bottom += texelFetch(INPUT, clamp(ivec2(coord_bottom_right), ivec2(0), textureSize(INPUT, 0) - 1), 0).rgb * rowtaps.w;
    total += bottom * coltaps.w;

    return float4(total, 1);
}


void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(POSTKERNEL, ivec2(mpP), Pass1_PS(mpPos));
}

//!PASS 2
//!DESC L2 pass 1
//!IN INPUT
//!OUT L2
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

#define MN(B,C,x)   (x < 1.0 ? ((2.-1.5*B-(C))*x + (-3.+2.*B+C))*x*x + (1.-(B)/3.) : (((-(B)/6.-(C))*x + (B+5.*C))*x + (-2.*B-8.*C))*x+((4./3.)*B+4.*C))
#define Kernel(x)   MN(0.0, 0.5, abs(x))
#define taps        2.0

float4 Pass2_PS(float2 pos) {
    const float inputPtY = GetInputPt().y;
    const uint inputHeight = GetInputSize().y;
    const float outputPtY = GetOutputPt().y;
    const uint outputHeight = GetOutputSize().y;

    const int low = int(ceil((pos.y - taps * outputPtY) * inputHeight - 0.5));
    const int high = int(floor((pos.y + taps * outputPtY) * inputHeight - 0.5));

    float W = 0;
    float3 avg = float3(0);
    const float baseY = pos.y;

    for (int k = low; k <= high; k++) {
        pos.y = inputPtY * (k + 0.5);
        float rel = (pos.y - baseY) * outputHeight;
        float w = Kernel(rel);

        float3 tex = textureLod(INPUT, pos, 0.0).rgb;
        avg += w * tex * tex;
        W += w;
    }
    avg /= W;

    return float4(avg, 1);
}


void Pass2(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(L2, ivec2(mpP), Pass2_PS(mpPos));
}

//!PASS 3
//!DESC L2 pass 2
//!IN L2
//!OUT L2_2
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

#define MN(B,C,x)   (x < 1.0 ? ((2.-1.5*B-(C))*x + (-3.+2.*B+C))*x*x + (1.-(B)/3.) : (((-(B)/6.-(C))*x + (B+5.*C))*x + (-2.*B-8.*C))*x+((4./3.)*B+4.*C))
#define Kernel(x)   MN(0.0, 0.5, abs(x))
#define taps        2.0

float4 Pass3_PS(float2 pos) {
    const float inputPtX = GetInputPt().x;
    const uint inputWidth = GetInputSize().x;
    const float outputPtX = GetOutputPt().x;
    const uint outputWidth = GetOutputSize().x;

    const int low = int(ceil((pos.x - taps * outputPtX) * inputWidth - 0.5));
    const int high = int(floor((pos.x + taps * outputPtX) * inputWidth - 0.5));

    float W = 0;
    float3 avg = float3(0);
    const float baseX = pos.x;

    for (int k = low; k <= high; k++) {
        pos.x = inputPtX * (k + 0.5);
        float rel = (pos.x - baseX) * outputWidth;
        float w = Kernel(rel);

        avg += w * textureLod(L2, pos, 0.0).rgb;
        W += w;
    }
    avg /= W;

    return float4(avg, 1);
}


void Pass3(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(L2_2, ivec2(mpP), Pass3_PS(mpPos));
}

//!PASS 4
//!DESC mean & R
//!IN L2_2, POSTKERNEL
//!OUT MR
//!BLOCK_SIZE 16
//!NUM_THREADS 64

#define sigma_nsq   10. / (255.*255.)
#define locality    2.0

#define Kernel(x)   mpPow(1.0 / locality, abs(x))
// taps 需为奇数
#define taps        3

#define Luma(rgb)   ( mpDot(rgb, float3(0.2126, 0.7152, 0.0722)) )

void Pass4(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 outputPt = GetOutputPt();
    uint i, j;

    float3 src1[taps + 1][taps + 1];
    float3 src2[taps + 1][taps + 1];
    
    for (i = 0; i < taps; i += 2) {
        
        for (j = 0; j < taps; j += 2) {
            const float2 tpos = (int2(gxy + uint2(i, j)) - taps / 2 + 1) * outputPt;
            float4 sr = mpGatherRed(POSTKERNEL, tpos);
            float4 sg = mpGatherGreen(POSTKERNEL, tpos);
            float4 sb = mpGatherBlue(POSTKERNEL, tpos);

            // w z
            // x y
            src1[i][j] = float3(sr.w, sg.w, sb.w);
            src1[i][j + 1] = float3(sr.x, sg.x, sb.x);
            src1[i + 1][j] = float3(sr.z, sg.z, sb.z);
            src1[i + 1][j + 1] = float3(sr.y, sg.y, sb.y);

            sr = mpGatherRed(L2_2, tpos);
            sg = mpGatherGreen(L2_2, tpos);
            sb = mpGatherBlue(L2_2, tpos);

            src2[i][j] = float3(sr.w, sg.w, sb.w);
            src2[i][j + 1] = float3(sr.x, sg.x, sb.x);
            src2[i + 1][j] = float3(sr.z, sg.z, sb.z);
            src2[i + 1][j + 1] = float3(sr.y, sg.y, sb.y);
        }
    }

    float kernels[taps];
    
    for (i = 0; i < taps; ++i) {
        kernels[i] = Kernel(int(i) - taps / 2);
    }

    
    for (i = 0; i <= 1; ++i) {
        
        for (j = 0; j <= 1; ++j) {
            uint2 destPos = gxy + uint2(i, j);

            float W = 0.0;
            mat3x3 avg = mat3x3(0);

            
            for (int i1 = 0; i1 < taps; ++i1) {
                float W1 = 0;
                mat3x3 avg1 = mat3x3(0);

                
                for (int j1 = 0; j1 < taps; ++j1) {
                    float3 L = src1[j1 + i][i1 + j];
                    avg1 += kernels[j1] * mat3x3(L, L * L, src2[j1 + i][i1 + j]);
                    W1 += kernels[j1];
                }
                avg1 /= W1;

                avg += kernels[i1] * avg1;
                W += kernels[i1];
            }
            avg /= W;

            float Sl = Luma(max(avg[1] - avg[0] * avg[0], 0.));
            float Sh = Luma(max(avg[2] - avg[0] * avg[0], 0.));
            mpStore(MR, ivec2(destPos), float4(avg[0], mpMix(sqrt((Sh + sigma_nsq) / (Sl + sigma_nsq)) * oversharp, clamp(Sh / Sl, 0., 1.), int(Sl > Sh))));
        }
    }
}

//!PASS 5
//!DESC final pass
//!IN MR, POSTKERNEL
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64

#define locality    2.0

#define Kernel(x)   mpPow(1.0 / locality, abs(x))
// taps 需为奇数
#define taps        3

void Pass5(uint2 blockStart, uint3 threadId) {
    const uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 outputPt = GetOutputPt();
    uint i, j;

    float4 src1[taps + 1][taps + 1];
    
    for (i = 0; i < taps; i += 2) {
        
        for (j = 0; j < taps; j += 2) {
            const float2 tpos = (int2(gxy + uint2(i, j)) - taps / 2 + 1) * outputPt;
            const float4 sr = mpGatherRed(MR, tpos);
            const float4 sg = mpGatherGreen(MR, tpos);
            const float4 sb = mpGatherBlue(MR, tpos);
            const float4 sa = mpGatherAlpha(MR, tpos);

            // w z
            // x y
            src1[i][j] = float4(sr.w, sg.w, sb.w, sa.w);
            src1[i][j + 1] = float4(sr.x, sg.x, sb.x, sa.x);
            src1[i + 1][j] = float4(sr.z, sg.z, sb.z, sa.z);
            src1[i + 1][j + 1] = float4(sr.y, sg.y, sb.y, sa.y);
        }
    }

    float3 src2[2][2];
    const float2 tpos = (gxy + 1) * outputPt;
    const float4 sr = mpGatherRed(POSTKERNEL, tpos);
    const float4 sg = mpGatherGreen(POSTKERNEL, tpos);
    const float4 sb = mpGatherBlue(POSTKERNEL, tpos);

    // w z
    // x y
    src2[0][0] = float3(sr.w, sg.w, sb.w);
    src2[0][1] = float3(sr.x, sg.x, sb.x);
    src2[1][0] = float3(sr.z, sg.z, sb.z);
    src2[1][1] = float3(sr.y, sg.y, sb.y);

    float kernels[taps];
    
    for (i = 0; i < taps; ++i) {
        kernels[i] = Kernel(int(i) - taps / 2);
    }

    
    for (i = 0; i <= 1; ++i) {
        
        for (j = 0; j <= 1; ++j) {
            uint2 destPos = gxy + uint2(i, j);

            float W = 0;
            mat3x3 avg = mat3x3(0);

            
            for (int i1 = 0; i1 < taps; ++i1) {
                float W1 = 0;
                mat3x3 avg1 = mat3x3(0);

                
                for (int j1 = 0; j1 < taps; ++j1) {
                    float4 MRc = src1[j1 + i][i1 + j];
                    avg1 += kernels[j1] * mat3x3(MRc.a * MRc.rgb, MRc.rgb, MRc.aaa);
                    W1 += kernels[j1];
                }
                avg1 /= W1;

                avg += kernels[i1] * avg1;
                W += kernels[i1];
            }
            avg /= W;

            mpStore(OUTPUT, ivec2(destPos), float4(avg[1] + avg[2] * src2[i][j] - avg[0], 1));
        }
    }
}
