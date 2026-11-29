//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Sharpening Strength
//!DEFAULT 0.65
//!MIN 0
//!MAX 3
//!STEP 0.01
float sharpStrength;

//!PARAMETER
//!LABEL Sharpening Limit
//!DEFAULT 0.035
//!MIN 0
//!MAX 1
//!STEP 0.005
float sharpClamp;

//!PARAMETER
//!LABEL Sample Pattern
//!DEFAULT 1
//!MIN 0
//!MAX 3
//!STEP 1
int pattern;

//!PARAMETER
//!LABEL Offset Bias
//!DEFAULT 1
//!MIN 0
//!MAX 6
//!STEP 0.01
float offsetBias;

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
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Sharpen/LumaSharpen.hlsl 机械转换，勿手改。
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
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

   /*-----------------------------------------------------------.
  /                      Developer settings                     /
  '-----------------------------------------------------------*/
#define CoefLuma float3(0.2126, 0.7152, 0.0722)      // BT.709 & sRBG luma coefficient (Monitors and HD Television)
  //#define CoefLuma float3(0.299, 0.587, 0.114)       // BT.601 luma coefficient (SD Television)
  //#define CoefLuma float3(1.0/3.0, 1.0/3.0, 1.0/3.0) // Equal weight coefficient

float4 Pass1_PS(float2 pos) {
    float2 BUFFER_PIXEL_SIZE = GetInputPt();

    // -- Get the original pixel --
    float3 ori = textureLod(INPUT, pos, 0.0).rgb; // ori = original pixel

    // -- Combining the strength and luma multipliers --
    float3 sharp_strength_luma = (CoefLuma * sharpStrength); //I'll be combining even more multipliers with it later on

    /*-----------------------------------------------------------.
    /                       Sampling patterns                     /
    '-----------------------------------------------------------*/
    float3 blur_ori = float3(0, 0, 0);

    //   [ NW,   , NE ] Each texture lookup (except ori)
    //   [   ,ori,    ] samples 4 pixels
    //   [ SW,   , SE ]

    // -- Pattern 1 -- A (fast) 7 tap gaussian using only 2+1 texture fetches.
    if (pattern == 0) {
        // -- Gaussian mp_filter --
        //   [ 1/9, 2/9,    ]     [ 1 , 2 ,   ]
        //   [ 2/9, 8/9, 2/9]  =  [ 2 , 8 , 2 ]
        //   [    , 2/9, 1/9]     [   , 2 , 1 ]

        blur_ori = textureLod(INPUT, pos + (BUFFER_PIXEL_SIZE / 3.0) * offsetBias, 0.0).rgb;  // North West
        blur_ori += textureLod(INPUT, pos + (-BUFFER_PIXEL_SIZE / 3.0) * offsetBias, 0.0).rgb; // South East

        //blur_ori += tex2D(ReShade::BackBuffer, tex + (BUFFER_PIXEL_SIZE / 3.0) * offsetBias); // North East
        //blur_ori += tex2D(ReShade::BackBuffer, tex + (-BUFFER_PIXEL_SIZE / 3.0) * offsetBias); // South West

        blur_ori /= 2;  //Divide by the number of texture fetches

        sharp_strength_luma *= 1.5; // Adjust strength to aproximate the strength of pattern 2
    }

    // -- Pattern 2 -- A 9 tap gaussian using 4+1 texture fetches.
    if (pattern == 1) {
        // -- Gaussian mp_filter --
        //   [ .25, .50, .25]     [ 1 , 2 , 1 ]
        //   [ .50,   1, .50]  =  [ 2 , 4 , 2 ]
        //   [ .25, .50, .25]     [ 1 , 2 , 1 ]

        blur_ori = textureLod(INPUT, pos + float2(BUFFER_PIXEL_SIZE.x, -BUFFER_PIXEL_SIZE.y) * 0.5 * offsetBias, 0.0).rgb; // South East
        blur_ori += textureLod(INPUT, pos - BUFFER_PIXEL_SIZE * 0.5 * offsetBias, 0.0).rgb;  // South West
        blur_ori += textureLod(INPUT, pos + BUFFER_PIXEL_SIZE * 0.5 * offsetBias, 0.0).rgb; // North East
        blur_ori += textureLod(INPUT, pos - float2(BUFFER_PIXEL_SIZE.x, -BUFFER_PIXEL_SIZE.y) * 0.5 * offsetBias, 0.0).rgb; // North West

        blur_ori *= 0.25;  // ( /= 4) Divide by the number of texture fetches
    }

    // -- Pattern 3 -- An experimental 17 tap gaussian using 4+1 texture fetches.
    if (pattern == 2) {
        // -- Gaussian mp_filter --
        //   [   , 4 , 6 ,   ,   ]
        //   [   ,16 ,24 ,16 , 4 ]
        //   [ 6 ,24 ,   ,24 , 6 ]
        //   [ 4 ,16 ,24 ,16 ,   ]
        //   [   ,   , 6 , 4 ,   ]

        blur_ori = textureLod(INPUT, pos + BUFFER_PIXEL_SIZE * float2(0.4, -1.2) * offsetBias, 0.0).rgb;  // South South East
        blur_ori += textureLod(INPUT, pos - BUFFER_PIXEL_SIZE * float2(1.2, 0.4) * offsetBias, 0.0).rgb; // West South West
        blur_ori += textureLod(INPUT, pos + BUFFER_PIXEL_SIZE * float2(1.2, 0.4) * offsetBias, 0.0).rgb; // East North East
        blur_ori += textureLod(INPUT, pos - BUFFER_PIXEL_SIZE * float2(0.4, -1.2) * offsetBias, 0.0).rgb; // North North West

        blur_ori *= 0.25;  // ( /= 4) Divide by the number of texture fetches

        sharp_strength_luma *= 0.51;
    }

    // -- Pattern 4 -- A 9 tap high pass (pyramid mp_filter) using 4+1 texture fetches.
    if (pattern == 3) {
        // -- Gaussian mp_filter --
        //   [ .50, .50, .50]     [ 1 , 1 , 1 ]
        //   [ .50,    , .50]  =  [ 1 ,   , 1 ]
        //   [ .50, .50, .50]     [ 1 , 1 , 1 ]

        blur_ori = textureLod(INPUT, pos + float2(0.5 * BUFFER_PIXEL_SIZE.x, -BUFFER_PIXEL_SIZE.y * offsetBias), 0.0).rgb;  // South South East
        blur_ori += textureLod(INPUT, pos + float2(offsetBias * -BUFFER_PIXEL_SIZE.x, 0.5 * -BUFFER_PIXEL_SIZE.y), 0.0).rgb; // West South West
        blur_ori += textureLod(INPUT, pos + float2(offsetBias * BUFFER_PIXEL_SIZE.x, 0.5 * BUFFER_PIXEL_SIZE.y), 0.0).rgb; // East North East
        blur_ori += textureLod(INPUT, pos + float2(0.5 * -BUFFER_PIXEL_SIZE.x, BUFFER_PIXEL_SIZE.y * offsetBias), 0.0).rgb; // North North West

        //blur_ori += (2 * ori); // Probably not needed. Only serves to lessen the effect.

        blur_ori /= 4.0;  //Divide by the number of texture fetches

        sharp_strength_luma *= 0.666; // Adjust strength to aproximate the strength of pattern 2
    }

    /*-----------------------------------------------------------.
   /                            Sharpen                          /
   '-----------------------------------------------------------*/

   // -- Calculate the sharpening --
    float3 sharp = ori - blur_ori;  //Subtracting the blurred image from the original image

#if 0 //older 1.4 code (included here because the new code while faster can be difficult to understand)
    // -- Adjust strength of the sharpening --
    float sharp_luma = mpDot(sharp, sharp_strength_luma); //Calculate the luma and adjust the strength

    // -- Clamping the maximum amount of sharpening to prevent halo artifacts --
    sharp_luma = clamp(sharp_luma, -sharpClamp, sharpClamp);  //TODO Try a curve function instead of a clamp

#else //new code
    // -- Adjust strength of the sharpening and clamp it--
    float4 sharp_strength_luma_clamp = float4(sharp_strength_luma * (0.5 / sharpClamp), 0.5); //Roll part of the clamp into the dot

    //sharp_luma = saturate((0.5 / sharpClamp) * sharp_luma + 0.5); //scale up and clamp
    float sharp_luma = clamp(mpDot(float4(sharp, 1.0), sharp_strength_luma_clamp), 0.0, 1.0); //Calculate the luma, adjust the strength, scale up and clamp
    sharp_luma = (sharpClamp * 2.0) * sharp_luma - sharpClamp; //scale down
#endif

    // -- Combining the values to get the final sharpened pixel    --
    float3 outputcolor = ori + sharp_luma;    // Add the sharpening to the the original.

     /*-----------------------------------------------------------.
    /                     Returning the output                    /
    '-----------------------------------------------------------*/

    //if (show_sharpen) {
    //    //outputcolor = abs(sharp * 4.0);
    //    outputcolor = saturate(0.5 + (sharp_luma * 4.0)).rrr;
    //}

    return float4(clamp(outputcolor, 0.0, 1.0), 1);
}


void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(OUTPUT, ivec2(mpP), Pass1_PS(mpPos));
}
