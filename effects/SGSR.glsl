//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Edge Sharpness
//!DEFAULT 2.0
//!MIN 0.0
//!MAX 10.0
//!STEP 0.1
float EdgeSharpness;

//!PARAMETER
//!LABEL Edge Threshold
//!DEFAULT 8.0
//!MIN 0.0
//!MAX 16.0
//!STEP 0.1
float EdgeThreshold;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/SGSR.hlsl 机械转换，勿手改。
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

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

#define UseEdgeDirection

float fastLanczos2(float x)
{
    float wA = x- float(4.0);
    float wB = x*wA-wA;
    wA *= wA;
    return wB*wA;
}


#if defined(UseEdgeDirection)
float2 weightY(float dx, float dy, float c, float3 data)
#else
float2 weightY(float dx, float dy, float c, float data)
#endif
{
#if defined(UseEdgeDirection)
    float std = data.x;
    float2 dir = data.yz;

    float edgeDis = ((dx*dir.y)+(dy*dir.x));
    float x = (((dx*dx)+(dy*dy))+((edgeDis*edgeDis)*((clamp(((c*c)*std),0.0,1.0)*0.7)+-1.0)));
#else
    float std = data;
    float x = ((dx*dx)+(dy* dy))* float(0.5) + clamp(abs(c)*std, 0.0, 1.0);
#endif

    float w = fastLanczos2(x);
    return float2(w, w * c);
}


float2 edgeDirection(float4 left, float4 right)
{
    float2 dir;
    float RxLz = (right.x + (-left.z));
    float RwLy = (right.w + (-left.y));
    float2 delta;
    delta.x = (RxLz + RwLy);
    delta.y = (RxLz + (-RwLy));
    float lengthInv = inversesqrt((delta.x * delta.x+ 3.075740e-05) + (delta.y * delta.y));
    dir.x = (delta.x * lengthInv);
    dir.y = (delta.y * lengthInv);
    return dir;
}


float4 SGSRH(float2 p)
{
    return mpGatherGreen(INPUT, p);
}


float4 SGSRRGBH(float2 p)
{
    return textureLod(INPUT, p, 0.0);
}


float3 SgsrYuvH(float2 uv, float4 con1)
{
    float3 pix;
    float edgeThreshold = EdgeThreshold / 255.0;
    float edgeSharpness = EdgeSharpness;
    pix = SGSRRGBH(uv).xyz;
    float xCenter;
    xCenter = abs(uv.x+-0.5);
    float yCenter;
    yCenter = abs(uv.y+-0.5);

    float2 imgCoord = ((uv.xy*con1.zw)+ float2(-0.5,0.5));
    float2 imgCoordPixel = floor(imgCoord);
    float2 coord = (imgCoordPixel*con1.xy);
    float2 pl = (imgCoord+(-imgCoordPixel));
    float4  left = SGSRH(coord);

    float edgeVote = abs(left.z - left.y) + abs(pix[1] - left.y)  + abs(pix[1] - left.z) ;
    if (edgeVote > edgeThreshold)
    {
        coord.x += con1.x;

        float4 right = SGSRH(coord + float2(con1.x,  0.0));
        float4 upDown;
        upDown.xy = SGSRH(coord + float2(0.0, -con1.y)).wz;
        upDown.zw = SGSRH(coord + float2(0.0,  con1.y)).yx;

        float mean = (left.y+left.z+right.x+right.w)* float(0.25);
        left = left - float4(mean,mean,mean,mean);
        right = right - float4(mean, mean, mean, mean);
        upDown = upDown - float4(mean, mean, mean, mean);
        float pix_G = pix[1] - mean;

        float sum = (((((abs(left.x)+abs(left.y))+abs(left.z))+abs(left.w))+(((abs(right.x)+abs(right.y))+abs(right.z))+abs(right.w)))+(((abs(upDown.x)+abs(upDown.y))+abs(upDown.z))+abs(upDown.w)));
        float sumMean = 1.014185e+01/sum;
        float std = (sumMean*sumMean);

#if defined(UseEdgeDirection)
        float3 data = float3(std, edgeDirection(left, right));
#else
        float data = std;
#endif

        float2 aWY = weightY(pl.x, pl.y+1.0, upDown.x,data);
        aWY += weightY(pl.x-1.0, pl.y+1.0, upDown.y,data);
        aWY += weightY(pl.x-1.0, pl.y-2.0, upDown.z,data);
        aWY += weightY(pl.x, pl.y-2.0, upDown.w,data);
        aWY += weightY(pl.x+1.0, pl.y-1.0, left.x,data);
        aWY += weightY(pl.x, pl.y-1.0, left.y,data);
        aWY += weightY(pl.x, pl.y, left.z,data);
        aWY += weightY(pl.x+1.0, pl.y, left.w,data);
        aWY += weightY(pl.x-1.0, pl.y-1.0, right.x,data);
        aWY += weightY(pl.x-2.0, pl.y-1.0, right.y,data);
        aWY += weightY(pl.x-2.0, pl.y, right.z,data);
        aWY += weightY(pl.x-1.0, pl.y, right.w,data);

        float finalY = aWY.y/aWY.x;

        float max4 = max(max(left.y,left.z),max(right.x,right.w));
        float min4 = min(min(left.y,left.z),min(right.x,right.w));
        finalY = clamp(edgeSharpness*finalY, min4, max4);

        float deltaY = finalY - pix_G;

        pix = clamp(pix+deltaY, 0.0, 1.0);
    }
    return pix;
}


vec4 Pass1_PS(float2 texCoord)
{
    float2 inputSize = GetInputSize();
    float2 inputPt = GetInputPt();
    float4 viewportInfo = float4(inputPt.x, inputPt.y, inputSize.x, inputSize.y);

    return float4(SgsrYuvH(texCoord, viewportInfo), 1);
}



void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(OUTPUT, ivec2(mpP), Pass1_PS(mpPos));
}
