//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME SMAA_3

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
Texture2D edgesTex;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D blendTex;

//!TEXTURE
//!SOURCE AreaTex.dds
//!FORMAT R8G8B8A8_UNORM
Texture2D areaTex;

//!TEXTURE
//!SOURCE SearchTex.dds
//!FORMAT R8_UNORM
Texture2D searchTex;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState PointSampler;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE edgesTex
SamplerState LinearSampler;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE blendTex
SamplerState LinearSampler_2;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE areaTex
SamplerState LinearSampler_3;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE searchTex
SamplerState LinearSampler_4;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/SMAA/SMAA_Ultra.hlsl 机械转换，勿手改。
// 手工修订：见 tools/hlsl2glsl.py 的 FIXUPS 表（本文件 0 处）。
// 采样器 PointSampler 在原 HLSL 里只配合 .Load（无滤波语义）；本方言要求绑定纹理，故挂到 INPUT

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

const int PointSampler = 0;

const int LinearSampler = 0;

#define SMAA_RT_METRICS vec4(GetInputPt(), vec2(GetInputSize()))
#define SMAA_LINEAR_SAMPLER LinearSampler
#define SMAA_POINT_SAMPLER PointSampler
#define SMAA_PRESET_ULTRA
// SMAA For Magpie
// 移植自 https://github.com/iryoku/smaa
// 根据 Magpie 的需求做了一些更改:
// 1. 将 VS 的计算移到 PS 中
// 2. 删除一些用不到的功能，如 predicated thresholding，temporal supersampling 等
// 3. 添加两个采样器的预定义 SMAA_LINEAR_SAMPLER 和 SMAA_POINT_SAMPLER
// 4. 删除跨平台相关的逻辑
// 5. EdgeDetection 中不再使用 discard

/**
 * Copyright (C) 2013 Jorge Jimenez (jorge@iryoku.com)
 * Copyright (C) 2013 Jose I. Echevarria (joseignacioechevarria@gmail.com)
 * Copyright (C) 2013 Belen Masia (bmasia@unizar.es)
 * Copyright (C) 2013 Fernando Navarro (fernandn@microsoft.com)
 * Copyright (C) 2013 Diego Gutierrez (diegog@unizar.es)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
 * of the Software, and to permit persons to whom the Software is furnished to
 * do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software. As clarification, there
 * is no requirement that the copyright notice and permission be included in
 * binary distributions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */


 /**
  *                  _______  ___  ___       ___           ___
  *                 /       ||   \/   |     /   \         /   \
  *                |   (---- |  \  /  |    /  ^  \       /  ^  \
  *                 \   \    |  |\/|  |   /  /_\  \     /  /_\  \
  *              ----)   |   |  |  |  |  /  _____  \   /  _____  \
  *             |_______/    |__|  |__| /__/     \__\ /__/     \__\
  *
  *                               E N H A N C E D
  *       S U B P I X E L   M O R P H O L O G I C A L   A N T I A L I A S I N G
  *
  *                         http://www.iryoku.com/smaa/
  *
  * Hi, welcome aboard!
  *
  * Here you'll find instructions to get the shader up and running as fast as
  * possible.
  *
  * IMPORTANTE NOTICE: when updating, remember to update both this file and the
  * precomputed textures! They may change from version to version.
  *
  * The shader has three passes, chained together as follows:
  *
  *                           |input|------------------·
  *                              v                     |
  *                    [ SMAA*EdgeDetection ]          |
  *                              v                     |
  *                          |edgesTex|                |
  *                              v                     |
  *              [ SMAABlendingWeightCalculation ]     |
  *                              v                     |
  *                          |blendTex|                |
  *                              v                     |
  *                [ SMAANeighborhoodBlending ] <------·
  *                              v
  *                           |output|
  *
  * Note that each [pass] has its own vertex and pixel shader. Remember to use
  * oversized triangles instead of quads to avoid overshading along the
  * diagonal.
  *
  * You've three edge detection methods to choose from: luma, color or depth.
  * They represent different quality/performance and anti-aliasing/sharpness
  * tradeoffs, so our recommendation is for you to choose the one that best
  * suits your particular scenario:
  *
  * - Depth edge detection is usually the fastest but it may miss some edges.
  *
  * - Luma edge detection is usually more expensive than depth edge detection,
  *   but catches visible edges that depth edge detection can miss.
  *
  * - Color edge detection is usually the most expensive one but catches
  *   chroma-only edges.
  *
  * For quickstarters: just use luma edge detection.
  *
  * The general advice is to not rush the integration process and ensure each
  * step is done correctly (don't try to integrate SMAA T2x with predicated edge
  * detection from the start!). Ok then, let's go!
  *
  *  1. The first step is to create two RGBA temporal render targets for holding
  *     |edgesTex| and |blendTex|.
  *
  *     In DX10 or DX11, you can use a RG render target for the edges texture.
  *     In the case of NVIDIA GPUs, using RG render targets seems to actually be
  *     slower.
  *
  *     On the Xbox 360, you can use the same render target for resolving both
  *     |edgesTex| and |blendTex|, as they aren't needed simultaneously.
  *
  *  2. Both temporal render targets |edgesTex| and |blendTex| must be cleared
  *     each frame. Do not forget to clear the alpha channel!
  *
  *  3. The next step is loading the two supporting precalculated textures,
  *     'areaTex' and 'searchTex'. You'll find them in the 'Textures' folder as
  *     C++ headers, and also as regular DDS files. They'll be needed for the
  *     'SMAABlendingWeightCalculation' pass.
  *
  *     If you use the C++ headers, be sure to load them in the format specified
  *     inside of them.
  *
  *     You can also compress 'areaTex' and 'searchTex' using BC5 and BC4
  *     respectively, if you have that option in your content processor pipeline.
  *     When compressing then, you get a non-perceptible quality decrease, and a
  *     marginal performance increase.
  *
  *  4. All samplers must be set to linear filtering and clamp.
  *
  *     After you get the technique working, remember that 64-bit inputs have
  *     float-rate linear filtering on GCN.
  *
  *     If SMAA is applied to 64-bit color buffers, switching to point filtering
  *     when accessing them will increase the performance. Search for
  *     'SMAASamplePoint' to see which textures may benefit from point
  *     filtering, and where (which is basically the color input in the edge
  *     detection and resolve passes).
  *
  *  5. All texture reads and buffer writes must be non-sRGB, with the exception
  *     of the input read and the output write in
  *     'SMAANeighborhoodBlending' (and only in this pass!). If sRGB reads in
  *     this last pass are not possible, the technique will work anyway, but
  *     will perform antialiasing in gamma space.
  *
  *     IMPORTANT: for best results the input read for the color/luma edge
  *     detection should *NOT* be sRGB.
  *
  *  6. Before including SMAA.h you'll have to setup the render target metrics,
  *     the target and any optional configuration defines. Optionally you can
  *     use a preset.
  *
  *     four presets:
  *         SMAA_PRESET_LOW          (%60 of the quality)
  *         SMAA_PRESET_MEDIUM       (%80 of the quality)
  *         SMAA_PRESET_HIGH         (%95 of the quality)
  *         SMAA_PRESET_ULTRA        (%99 of the quality)
  *
  *     For example:
  *         #define SMAA_RT_METRICS float4(1.0 / 1280.0, 1.0 / 720.0, 1280.0, 720.0)
  *         #define SMAA_LINEAR_SAMPLER LinearSampler
  *         #define SMAA_POINT_SAMPLER PointSampler
  *         #define SMAA_PRESET_HIGH
  *         #include "SMAA.h"
  *
  *     Note that SMAA_RT_METRICS doesn't need to be a macro, it can be a
  *     uniform variable. The code is designed to minimize the impact of not
  *     using a constant value, but it is still better to hardcode it.
  *
  *     Depending on how you encoded 'areaTex' and 'searchTex', you may have to
  *     add (and customize) the following defines before including SMAA.h:
  *          #define SMAA_AREATEX_SELECT(sample) sample.rg
  *          #define SMAA_SEARCHTEX_SELECT(sample) sample.r
  *
  *     If your engine is already using porting macros, you can define
  *     SMAA_CUSTOM_SL, and define the porting functions by yourself.
  *
  *  7. Then, you'll have to setup the passes as indicated in the scheme above.
  *     You can take a look into SMAA.fx, to see how we did it for our demo.
  *     Checkout the function wrappers, you may want to copy-paste them!
  *
  *  8. It's recommended to validate the produced |edgesTex| and |blendTex|.
  *     You can use a screenshot from your engine to compare the |edgesTex|
  *     and |blendTex| produced inside of the engine with the results obtained
  *     with the reference demo.
  *
  *  9. After you get the last pass to work, it's time to optimize. You'll have
  *     to initialize a stencil buffer in the first pass (discard is already in
  *     the code), then mask execution by using it the second pass. The last
  *     pass should be executed in all pixels.
  *
  * That's it!
  */

  //-----------------------------------------------------------------------------
  // SMAA Presets

  /**
   * Note that if you use one of these presets, the following configuration
   * macros will be ignored if set in the "Configurable Defines" section.
   */

#if defined(SMAA_PRESET_LOW)
#define SMAA_THRESHOLD 0.15
#define SMAA_MAX_SEARCH_STEPS 4
#define SMAA_DISABLE_DIAG_DETECTION
#define SMAA_DISABLE_CORNER_DETECTION
#elif defined(SMAA_PRESET_MEDIUM)
#define SMAA_THRESHOLD 0.1
#define SMAA_MAX_SEARCH_STEPS 8
#define SMAA_DISABLE_DIAG_DETECTION
#define SMAA_DISABLE_CORNER_DETECTION
#elif defined(SMAA_PRESET_HIGH)
#define SMAA_THRESHOLD 0.1
#define SMAA_MAX_SEARCH_STEPS 16
#define SMAA_MAX_SEARCH_STEPS_DIAG 8
#define SMAA_CORNER_ROUNDING 25
#elif defined(SMAA_PRESET_ULTRA)
#define SMAA_THRESHOLD 0.05
#define SMAA_MAX_SEARCH_STEPS 32
#define SMAA_MAX_SEARCH_STEPS_DIAG 16
#define SMAA_CORNER_ROUNDING 25
#endif

   //-----------------------------------------------------------------------------
   // Configurable Defines

   /**
    * SMAA_THRESHOLD specifies the threshold or sensitivity to edges.
    * Lowering this value you will be able to detect more edges at the expense of
    * performance.
    *
    * Range: [0, 0.5]
    *   0.1 is a reasonable value, and allows to catch most visible edges.
    *   0.05 is a rather overkill value, that allows to catch 'em all.
    *
    *   If temporal supersampling is used, 0.2 could be a reasonable value, as low
    *   contrast edges are properly filtered by just 2x.
    */
#ifndef SMAA_THRESHOLD
#define SMAA_THRESHOLD 0.1
#endif

    /**
     * SMAA_DEPTH_THRESHOLD specifies the threshold for depth edge detection.
     *
     * Range: depends on the depth range of the scene.
     */
#ifndef SMAA_DEPTH_THRESHOLD
#define SMAA_DEPTH_THRESHOLD (0.1 * SMAA_THRESHOLD)
#endif

     /**
      * SMAA_MAX_SEARCH_STEPS specifies the maximum steps performed in the
      * horizontal/vertical pattern searches, at each side of the pixel.
      *
      * In number of pixels, it's actually the double. So the maximum line length
      * perfectly handled by, for example 16, is 64 (by perfectly, we meant that
      * longer lines won't look as good, but still antialiased).
      *
      * Range: [0, 112]
      */
#ifndef SMAA_MAX_SEARCH_STEPS
#define SMAA_MAX_SEARCH_STEPS 16
#endif

      /**
       * SMAA_MAX_SEARCH_STEPS_DIAG specifies the maximum steps performed in the
       * diagonal pattern searches, at each side of the pixel. In this case we jump
       * one pixel at time, instead of two.
       *
       * Range: [0, 20]
       *
       * On high-end machines it is cheap (between a 0.8x and 0.9x slower for 16
       * steps), but it can have a significant impact on older machines.
       *
       * Define SMAA_DISABLE_DIAG_DETECTION to disable diagonal processing.
       */
#ifndef SMAA_MAX_SEARCH_STEPS_DIAG
#define SMAA_MAX_SEARCH_STEPS_DIAG 8
#endif

       /**
        * SMAA_CORNER_ROUNDING specifies how much sharp corners will be rounded.
        *
        * Range: [0, 100]
        *
        * Define SMAA_DISABLE_CORNER_DETECTION to disable corner processing.
        */
#ifndef SMAA_CORNER_ROUNDING
#define SMAA_CORNER_ROUNDING 25
#endif

        /**
         * If there is an neighbor edge that has SMAA_LOCAL_CONTRAST_FACTOR times
         * bigger contrast than current edge, current edge will be discarded.
         *
         * This allows to eliminate spurious crossing edges, and is based on the fact
         * that, if there is too much contrast in a direction, that will hide
         * perceptually contrast in the other neighbors.
         */
#ifndef SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR
#define SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR 2.0
#endif

                //-----------------------------------------------------------------------------
                // Texture Access Defines

#ifndef SMAA_AREATEX_SELECT
#define SMAA_AREATEX_SELECT(sample) sample.rg
#endif

#ifndef SMAA_SEARCHTEX_SELECT
#define SMAA_SEARCHTEX_SELECT(sample) sample.r
#endif

#ifndef SMAA_DECODE_VELOCITY
#define SMAA_DECODE_VELOCITY(sample) sample.rg
#endif

//-----------------------------------------------------------------------------
// Non-Configurable Defines

#define SMAA_AREATEX_MAX_DISTANCE 16
#define SMAA_AREATEX_MAX_DISTANCE_DIAG 20
#define SMAA_AREATEX_PIXEL_SIZE (1.0 / float2(160.0, 560.0))
#define SMAA_AREATEX_SUBTEX_SIZE (1.0 / 7.0)
#define SMAA_SEARCHTEX_SIZE float2(66.0, 33.0)
#define SMAA_SEARCHTEX_PACKED_SIZE float2(64.0, 16.0)
#define SMAA_CORNER_ROUNDING_NORM (float(SMAA_CORNER_ROUNDING) / 100.0)

//-----------------------------------------------------------------------------
// Porting Functions


#define SMAATexture2D(tex) sampler2Dtex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) textureLodOffset(tex, coord, 0.0, ivec2(offset))
#define SMAASample(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASamplePoint(tex, coord) textureLod(tex, coord, 0.0)
#define SMAA_FLATTEN 
#define SMAA_BRANCH 


//-----------------------------------------------------------------------------
// Misc functions

/**
 * Conditional move:
 */
void SMAAMovc(bvec2 cond, inout float2 variable, float2 value) {
    SMAA_FLATTEN if (cond.x) variable.x = value.x;
    SMAA_FLATTEN if (cond.y) variable.y = value.y;
}

void SMAAMovc(bvec4 cond, inout float4 variable, float4 value) {
    SMAAMovc(cond.xy, variable.xy, value.xy);
    SMAAMovc(cond.zw, variable.zw, value.zw);
}


//-----------------------------------------------------------------------------
// Edge Detection Pixel Shaders (First Pass)

/**
 * Luma Edge Detection
 *
 * IMPORTANT NOTICE: luma edge detection requires gamma-corrected colors, and
 * thus 'colorTex' should be a non-sRGB texture.
 */
float2 SMAALumaEdgeDetectionPS(float2 texcoord, sampler2D colorTex) {
    float4 offset[3];
    offset[0] = ((SMAA_RT_METRICS.xyxy) * (float4(-1.0, 0.0, 0.0, -1.0)) + (texcoord.xyxy));
    offset[1] = ((SMAA_RT_METRICS.xyxy) * (float4(1.0, 0.0, 0.0, 1.0)) + (texcoord.xyxy));
    offset[2] = ((SMAA_RT_METRICS.xyxy) * (float4(-2.0, 0.0, 0.0, -2.0)) + (texcoord.xyxy));

    // Calculate the threshold:
    float2 threshold = float2(SMAA_THRESHOLD, SMAA_THRESHOLD);

    // Calculate lumas:
    float3 weights = float3(0.2126, 0.7152, 0.0722);
    float L = mpDot(SMAASamplePoint(colorTex, texcoord).rgb, weights);

    float Lleft = mpDot(SMAASamplePoint(colorTex, offset[0].xy).rgb, weights);
    float Ltop = mpDot(SMAASamplePoint(colorTex, offset[0].zw).rgb, weights);

    // We do the usual threshold:
    float4 delta;
    delta.xy = abs(L - float2(Lleft, Ltop));
    float2 edges = step(threshold, delta.xy);

    // Then discard if there is no edge:
    if (mpDot(edges, float2(1.0, 1.0)) == 0.0) {
        return float2(0, 0);    // 不使用 discard
    } else {
        // Calculate right and bottom deltas:
        float Lright = mpDot(SMAASamplePoint(colorTex, offset[1].xy).rgb, weights);
        float Lbottom = mpDot(SMAASamplePoint(colorTex, offset[1].zw).rgb, weights);
        delta.zw = abs(L - float2(Lright, Lbottom));

        // Calculate the maximum delta in the direct neighborhood:
        float2 maxDelta = max(delta.xy, delta.zw);

        // Calculate left-left and top-top deltas:
        float Lleftleft = mpDot(SMAASamplePoint(colorTex, offset[2].xy).rgb, weights);
        float Ltoptop = mpDot(SMAASamplePoint(colorTex, offset[2].zw).rgb, weights);
        delta.zw = abs(float2(Lleft, Ltop) - float2(Lleftleft, Ltoptop));

        // Calculate the final maximum delta:
        maxDelta = max(maxDelta.xy, delta.zw);
        float finalDelta = max(maxDelta.x, maxDelta.y);

        // Local contrast adaptation:
        edges.xy *= step(finalDelta, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta.xy);

        return edges;
    }
}


//-----------------------------------------------------------------------------
// Diagonal Search Functions

#if !defined(SMAA_DISABLE_DIAG_DETECTION)

/**
 * Allows to decode two binary values from a bilinear-filtered access.
 */
float2 SMAADecodeDiagBilinearAccess(float2 e) {
    // Bilinear access for fetching 'e' have a 0.25 offset, and we are
    // interested in the R and G edges:
    //
    // +---G---+-------+
    // |   x o R   x   |
    // +-------+-------+
    //
    // Then, if one of these edge is enabled:
    //   Red:   (0.75 * X + 0.25 * 1) => 0.25 or 1.0
    //   Green: (0.75 * 1 + 0.25 * X) => 0.75 or 1.0
    //
    // This function will unpack the values (mad + mul + round):
    // wolframalpha.com: round(x * abs(5 * x - 5 * 0.75)) plot 0 to 1
    e.r = e.r * abs(5.0 * e.r - 5.0 * 0.75);
    return round(e);
}

float4 SMAADecodeDiagBilinearAccess(float4 e) {
    e.rb = e.rb * abs(5.0 * e.rb - 5.0 * 0.75);
    return round(e);
}

/**
 * These functions allows to perform diagonal pattern searches.
 */
float2 SMAASearchDiag1(sampler2D edgesTex, float2 texcoord, float2 dir, out float2 e) {
    float4 coord = float4(texcoord, -1.0, 1.0);
    float3 t = float3(SMAA_RT_METRICS.xy, 1.0);
    while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) &&
        coord.w > 0.9) {
        coord.xyz = ((t) * (float3(dir, 1.0)) + (coord.xyz));
        e = SMAASampleLevelZero(edgesTex, coord.xy).rg;
        coord.w = mpDot(e, float2(0.5, 0.5));
    }
    return coord.zw;
}

float2 SMAASearchDiag2(sampler2D edgesTex, float2 texcoord, float2 dir, out float2 e) {
    float4 coord = float4(texcoord, -1.0, 1.0);
    coord.x += 0.25 * SMAA_RT_METRICS.x; // See @SearchDiag2Optimization
    float3 t = float3(SMAA_RT_METRICS.xy, 1.0);
    while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) &&
        coord.w > 0.9) {
        coord.xyz = ((t) * (float3(dir, 1.0)) + (coord.xyz));

        // @SearchDiag2Optimization
        // Fetch both edges at once using bilinear filtering:
        e = SMAASampleLevelZero(edgesTex, coord.xy).rg;
        e = SMAADecodeDiagBilinearAccess(e);

        // Non-optimized version:
        // e.g = SMAASampleLevelZero(edgesTex, coord.xy).g;
        // e.r = SMAASampleLevelZeroOffset(edgesTex, coord.xy, int2(1, 0)).r;

        coord.w = mpDot(e, float2(0.5, 0.5));
    }
    return coord.zw;
}

/**
 * Similar to SMAAArea, this calculates the area corresponding to a certain
 * diagonal distance and crossing edges 'e'.
 */
float2 SMAAAreaDiag(sampler2D areaTex, float2 dist, float2 e, float offset) {
    float2 texcoord = ((float2(SMAA_AREATEX_MAX_DISTANCE_DIAG, SMAA_AREATEX_MAX_DISTANCE_DIAG)) * (e) + (dist));

    // We do a scale and bias for mapping to texel space:
    texcoord = ((SMAA_AREATEX_PIXEL_SIZE) * (texcoord) + (0.5 * SMAA_AREATEX_PIXEL_SIZE));

    // Diagonal areas are on the second float of the texture:
    texcoord.x += 0.5;

    // Move to proper place, according to the subpixel offset:
    texcoord.y += SMAA_AREATEX_SUBTEX_SIZE * offset;

    // Do it!
    return SMAA_AREATEX_SELECT(SMAASampleLevelZero(areaTex, texcoord));
}

/**
 * This searches for diagonal patterns and returns the corresponding weights.
 */
float2 SMAACalculateDiagWeights(sampler2D edgesTex, sampler2D areaTex, float2 texcoord, float2 e, float4 subsampleIndices) {
    float2 weights = float2(0.0, 0.0);

    // Search for the line ends:
    float4 d;
    float2 end;
    if (e.r > 0.0) {
        d.xz = SMAASearchDiag1(SMAATexturePass2D(edgesTex), texcoord, float2(-1.0, 1.0), end);
        d.x += float(end.y > 0.9);
    } else
        d.xz = float2(0.0, 0.0);
    d.yw = SMAASearchDiag1(SMAATexturePass2D(edgesTex), texcoord, float2(1.0, -1.0), end);

    SMAA_BRANCH
        if (d.x + d.y > 2.0) { // d.x + d.y + 1 > 3
            // Fetch the crossing edges:
            float4 coords = ((float4(-d.x + 0.25, d.x, d.y, -d.y - 0.25)) * (SMAA_RT_METRICS.xyxy) + (texcoord.xyxy));
            float4 c;
            c.xy = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2(-1, 0)).rg;
            c.zw = SMAASampleLevelZeroOffset(edgesTex, coords.zw, int2(1, 0)).rg;
            c.yxwz = SMAADecodeDiagBilinearAccess(c.xyzw);

            // Non-optimized version:
            // float4 coords = mad(float4(-d.x, d.x, d.y, -d.y), SMAA_RT_METRICS.xyxy, texcoord.xyxy);
            // float4 c;
            // c.x = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2(-1,  0)).g;
            // c.y = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2( 0,  0)).r;
            // c.z = SMAASampleLevelZeroOffset(edgesTex, coords.zw, int2( 1,  0)).g;
            // c.w = SMAASampleLevelZeroOffset(edgesTex, coords.zw, int2( 1, -1)).r;

            // Merge crossing edges at each side into a single value:
            float2 cc = ((float2(2.0, 2.0)) * (c.xz) + (c.yw));

            // Remove the crossing edge if we didn't found the end of the line:
            SMAAMovc(bvec2(step(0.9, d.zw)), cc, float2(0.0, 0.0));

            // Fetch the areas for this line:
            weights += SMAAAreaDiag(SMAATexturePass2D(areaTex), d.xy, cc, subsampleIndices.z);
        }

    // Search for the line ends:
    d.xz = SMAASearchDiag2(SMAATexturePass2D(edgesTex), texcoord, float2(-1.0, -1.0), end);
    if (SMAASampleLevelZeroOffset(edgesTex, texcoord, int2(1, 0)).r > 0.0) {
        d.yw = SMAASearchDiag2(SMAATexturePass2D(edgesTex), texcoord, float2(1.0, 1.0), end);
        d.y += float(end.y > 0.9);
    } else
        d.yw = float2(0.0, 0.0);

    SMAA_BRANCH
        if (d.x + d.y > 2.0) { // d.x + d.y + 1 > 3
            // Fetch the crossing edges:
            float4 coords = ((float4(-d.x, -d.x, d.y, d.y)) * (SMAA_RT_METRICS.xyxy) + (texcoord.xyxy));
            float4 c;
            c.x = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2(-1, 0)).g;
            c.y = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2(0, -1)).r;
            c.zw = SMAASampleLevelZeroOffset(edgesTex, coords.zw, int2(1, 0)).gr;
            float2 cc = ((float2(2.0, 2.0)) * (c.xz) + (c.yw));

            // Remove the crossing edge if we didn't found the end of the line:
            SMAAMovc(bvec2(step(0.9, d.zw)), cc, float2(0.0, 0.0));

            // Fetch the areas for this line:
            weights += SMAAAreaDiag(SMAATexturePass2D(areaTex), d.xy, cc, subsampleIndices.w).gr;
        }

    return weights;
}
#endif

//-----------------------------------------------------------------------------
// Horizontal/Vertical Search Functions

/**
 * This allows to determine how much length should we add in the last step
 * of the searches. It takes the bilinearly interpolated edge (see
 * @PSEUDO_GATHER4), and adds 0, 1 or 2, depending on which edges and
 * crossing edges are active.
 */
float SMAASearchLength(sampler2D searchTex, float2 e, float offset) {
    // The texture is flipped vertically, with left and right cases taking float
    // of the space horizontally:
    float2 scale = SMAA_SEARCHTEX_SIZE * float2(0.5, -1.0);
    float2 bias = SMAA_SEARCHTEX_SIZE * float2(offset, 1.0);

    // Scale and bias to access texel centers:
    scale += float2(-1.0, 1.0);
    bias += float2(0.5, -0.5);

    // Convert from pixel coordinates to texcoords:
    // (We use SMAA_SEARCHTEX_PACKED_SIZE because the texture is cropped)
    scale *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    bias *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;

    // Lookup the search texture:
    return SMAA_SEARCHTEX_SELECT(SMAASampleLevelZero(searchTex, ((scale) * (e) + (bias))));
}

/**
 * Horizontal/vertical search functions for the 2nd pass.
 */
float SMAASearchXLeft(sampler2D edgesTex, sampler2D searchTex, float2 texcoord, float end) {
    /**
     * @PSEUDO_GATHER4
     * This texcoord has been offset by (-0.25, -0.125) in the vertex shader to
     * sample between edge, thus fetching four edges in a row.
     * Sampling with different offsets in each direction allows to disambiguate
     * which edges are active from the four fetched ones.
     */
    float2 e = float2(0.0, 1.0);
    while (texcoord.x > end &&
        e.g > 0.8281 && // Is there some edge not activated?
        e.r == 0.0) { // Or is there a crossing edge that breaks the line?
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = ((-float2(2.0, 0.0)) * (SMAA_RT_METRICS.xy) + (texcoord));
    }

    float offset = ((-(255.0 / 127.0)) * (SMAASearchLength(SMAATexturePass2D(searchTex), e, 0.0)) + (3.25));
    return ((SMAA_RT_METRICS.x) * (offset) + (texcoord.x));

    // Non-optimized version:
    // We correct the previous (-0.25, -0.125) offset we applied:
    // texcoord.x += 0.25 * SMAA_RT_METRICS.x;

    // The searches are bias by 1, so adjust the coords accordingly:
    // texcoord.x += SMAA_RT_METRICS.x;

    // Disambiguate the length added by the last step:
    // texcoord.x += 2.0 * SMAA_RT_METRICS.x; // Undo last step
    // texcoord.x -= SMAA_RT_METRICS.x * (255.0 / 127.0) * SMAASearchLength(SMAATexturePass2D(searchTex), e, 0.0);
    // return mad(SMAA_RT_METRICS.x, offset, texcoord.x);
}

float SMAASearchXRight(sampler2D edgesTex, sampler2D searchTex, float2 texcoord, float end) {
    float2 e = float2(0.0, 1.0);
    while (texcoord.x < end &&
        e.g > 0.8281 && // Is there some edge not activated?
        e.r == 0.0) { // Or is there a crossing edge that breaks the line?
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = ((float2(2.0, 0.0)) * (SMAA_RT_METRICS.xy) + (texcoord));
    }
    float offset = ((-(255.0 / 127.0)) * (SMAASearchLength(SMAATexturePass2D(searchTex), e, 0.5)) + (3.25));
    return ((-SMAA_RT_METRICS.x) * (offset) + (texcoord.x));
}

float SMAASearchYUp(sampler2D edgesTex, sampler2D searchTex, float2 texcoord, float end) {
    float2 e = float2(1.0, 0.0);
    while (texcoord.y > end &&
        e.r > 0.8281 && // Is there some edge not activated?
        e.g == 0.0) { // Or is there a crossing edge that breaks the line?
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = ((-float2(0.0, 2.0)) * (SMAA_RT_METRICS.xy) + (texcoord));
    }
    float offset = ((-(255.0 / 127.0)) * (SMAASearchLength(SMAATexturePass2D(searchTex), e.gr, 0.0)) + (3.25));
    return ((SMAA_RT_METRICS.y) * (offset) + (texcoord.y));
}

float SMAASearchYDown(sampler2D edgesTex, sampler2D searchTex, float2 texcoord, float end) {
    float2 e = float2(1.0, 0.0);
    while (texcoord.y < end &&
        e.r > 0.8281 && // Is there some edge not activated?
        e.g == 0.0) { // Or is there a crossing edge that breaks the line?
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = ((float2(0.0, 2.0)) * (SMAA_RT_METRICS.xy) + (texcoord));
    }
    float offset = ((-(255.0 / 127.0)) * (SMAASearchLength(SMAATexturePass2D(searchTex), e.gr, 0.5)) + (3.25));
    return ((-SMAA_RT_METRICS.y) * (offset) + (texcoord.y));
}

/**
 * Ok, we have the distance and both crossing edges. So, what are the areas
 * at each side of current edge?
 */
float2 SMAAArea(sampler2D areaTex, float2 dist, float e1, float e2, float offset) {
    // Rounding prevents precision errors of bilinear filtering:
    float2 texcoord = ((float2(SMAA_AREATEX_MAX_DISTANCE, SMAA_AREATEX_MAX_DISTANCE)) * (round(4.0 * float2(e1, e2))) + (dist));

    // We do a scale and bias for mapping to texel space:
    texcoord = ((SMAA_AREATEX_PIXEL_SIZE) * (texcoord) + (0.5 * SMAA_AREATEX_PIXEL_SIZE));

    // Move to proper place, according to the subpixel offset:
    texcoord.y = ((SMAA_AREATEX_SUBTEX_SIZE) * (offset) + (texcoord.y));

    // Do it!
    return SMAA_AREATEX_SELECT(SMAASampleLevelZero(areaTex, texcoord));
}

//-----------------------------------------------------------------------------
// Corner Detection Functions

void SMAADetectHorizontalCornerPattern(sampler2D edgesTex, inout float2 weights, float4 texcoord, float2 d) {
#if !defined(SMAA_DISABLE_CORNER_DETECTION)
    float2 leftRight = step(d.xy, d.yx);
    float2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;

    rounding /= leftRight.x + leftRight.y; // Reduce blending for pixels in the center of a line.

    float2 factor = float2(1.0, 1.0);
    factor.x -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2(0, 1)).r;
    factor.x -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2(1, 1)).r;
    factor.y -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2(0, -2)).r;
    factor.y -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2(1, -2)).r;

    weights *= clamp(factor, 0.0, 1.0);
#endif
}

void SMAADetectVerticalCornerPattern(sampler2D edgesTex, inout float2 weights, float4 texcoord, float2 d) {
#if !defined(SMAA_DISABLE_CORNER_DETECTION)
    float2 leftRight = step(d.xy, d.yx);
    float2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;

    rounding /= leftRight.x + leftRight.y;

    float2 factor = float2(1.0, 1.0);
    factor.x -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2(1, 0)).g;
    factor.x -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2(1, 1)).g;
    factor.y -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2(-2, 0)).g;
    factor.y -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2(-2, 1)).g;

    weights *= clamp(factor, 0.0, 1.0);
#endif
}

//-----------------------------------------------------------------------------
// Blending Weight Calculation Pixel Shader (Second Pass)

float4 SMAABlendingWeightCalculationPS(
    float2 texcoord,
    sampler2D edgesTex,
    sampler2D areaTex,
    sampler2D searchTex,
    float4 subsampleIndices    // Just pass zero for SMAA 1x, see @SUBSAMPLE_INDICES.
) {
    float2 pixcoord = texcoord * SMAA_RT_METRICS.zw;

    float4 offset[3];
    // We will use these offsets for the searches later on (see @PSEUDO_GATHER4):
    offset[0] = ((SMAA_RT_METRICS.xyxy) * (float4(-0.25, -0.125, 1.25, -0.125)) + (texcoord.xyxy));
    offset[1] = ((SMAA_RT_METRICS.xyxy) * (float4(-0.125, -0.25, -0.125, 1.25)) + (texcoord.xyxy));

    // And these for the searches, they indicate the ends of the loops:
    offset[2] = ((SMAA_RT_METRICS.xxyy) * (float4(-2.0, 2.0, -2.0, 2.0) * float(SMAA_MAX_SEARCH_STEPS)) + (float4(offset[0].xz, offset[1].yw)));

    float4 weights = float4(0.0, 0.0, 0.0, 0.0);

    float2 e = SMAASample(edgesTex, texcoord).rg;

    SMAA_BRANCH
        if (e.g > 0.0) { // Edge at north
#if !defined(SMAA_DISABLE_DIAG_DETECTION)
// Diagonals have both north and west edges, so searching for them in
// one of the boundaries is enough.
            weights.rg = SMAACalculateDiagWeights(SMAATexturePass2D(edgesTex), SMAATexturePass2D(areaTex), texcoord, e, subsampleIndices);

            // We give priority to diagonals, so if we find a diagonal we skip
            // horizontal/vertical processing.
            SMAA_BRANCH
                if (weights.r == -weights.g) { // weights.r + weights.g == 0.0
#endif

                    float2 d;

                    // Find the distance to the left:
                    float3 coords;
                    coords.x = SMAASearchXLeft(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[0].xy, offset[2].x);
                    coords.y = offset[1].y; // offset[1].y = texcoord.y - 0.25 * SMAA_RT_METRICS.y (@CROSSING_OFFSET)
                    d.x = coords.x;

                    // Now fetch the left crossing edges, two at a time using bilinear
                    // filtering. Sampling at -0.25 (see @CROSSING_OFFSET) enables to
                    // discern what value each edge has:
                    float e1 = SMAASampleLevelZero(edgesTex, coords.xy).r;

                    // Find the distance to the right:
                    coords.z = SMAASearchXRight(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[0].zw, offset[2].y);
                    d.y = coords.z;

                    // We want the distances to be in pixel units (doing this here allow to
                    // better interleave arithmetic and memory accesses):
                    d = abs(round(((SMAA_RT_METRICS.zz) * (d) + (-pixcoord.xx))));

                    // SMAAArea below needs a sqrt, as the areas texture is compressed
                    // quadratically:
                    float2 sqrt_d = sqrt(d);

                    // Fetch the right crossing edges:
                    float e2 = SMAASampleLevelZeroOffset(edgesTex, coords.zy, int2(1, 0)).r;

                    // Ok, we know how this pattern looks like, now it is time for getting
                    // the actual area:
                    weights.rg = SMAAArea(SMAATexturePass2D(areaTex), sqrt_d, e1, e2, subsampleIndices.y);

                    // Fix corners:
                    coords.y = texcoord.y;
                    SMAADetectHorizontalCornerPattern(SMAATexturePass2D(edgesTex), weights.rg, coords.xyzy, d);

#if !defined(SMAA_DISABLE_DIAG_DETECTION)
                } else
                    e.r = 0.0; // Skip vertical processing.
#endif
        }

    SMAA_BRANCH
        if (e.r > 0.0) { // Edge at west
            float2 d;

            // Find the distance to the top:
            float3 coords;
            coords.y = SMAASearchYUp(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[1].xy, offset[2].z);
            coords.x = offset[0].x; // offset[1].x = texcoord.x - 0.25 * SMAA_RT_METRICS.x;
            d.x = coords.y;

            // Fetch the top crossing edges:
            float e1 = SMAASampleLevelZero(edgesTex, coords.xy).g;

            // Find the distance to the bottom:
            coords.z = SMAASearchYDown(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[1].zw, offset[2].w);
            d.y = coords.z;

            // We want the distances to be in pixel units:
            d = abs(round(((SMAA_RT_METRICS.ww) * (d) + (-pixcoord.yy))));

            // SMAAArea below needs a sqrt, as the areas texture is compressed
            // quadratically:
            float2 sqrt_d = sqrt(d);

            // Fetch the bottom crossing edges:
            float e2 = SMAASampleLevelZeroOffset(edgesTex, coords.xz, int2(0, 1)).g;

            // Get the area for this direction:
            weights.ba = SMAAArea(SMAATexturePass2D(areaTex), sqrt_d, e1, e2, subsampleIndices.x);

            // Fix corners:
            coords.x = texcoord.x;
            SMAADetectVerticalCornerPattern(SMAATexturePass2D(edgesTex), weights.ba, coords.xyxz, d);
        }

    return weights;
}

//-----------------------------------------------------------------------------
// Neighborhood Blending Pixel Shader (Third Pass)

float4 SMAANeighborhoodBlendingPS(
    float2 texcoord,
    sampler2D colorTex,
    sampler2D blendTex
) {
    float4 offset = ((SMAA_RT_METRICS.xyxy) * (float4(1.0, 0.0, 0.0, 1.0)) + (texcoord.xyxy));

    // Fetch the blending weights for current pixel:
    float4 a;
    a.x = SMAASample(blendTex, offset.xy).a; // Right
    a.y = SMAASample(blendTex, offset.zw).g; // Top
    a.wz = SMAASample(blendTex, texcoord).xz; // Bottom / Left

    // Is there any blending weight with a value greater than 0.0?
    SMAA_BRANCH
        if (mpDot(a, float4(1.0, 1.0, 1.0, 1.0)) < 1e-5) {
            float4 color = SMAASampleLevelZero(colorTex, texcoord);

            return color;
        } else {
            bool h = max(a.x, a.z) > max(a.y, a.w); // max(horizontal) > max(vertical)

            // Calculate the blending offsets:
            float4 blendingOffset = float4(0.0, a.y, 0.0, a.w);
            float2 blendingWeight = a.yw;
            SMAAMovc(bvec4(h, h, h, h), blendingOffset, float4(a.x, 0.0, a.z, 0.0));
            SMAAMovc(bvec2(h, h), blendingWeight, a.xz);
            blendingWeight /= mpDot(blendingWeight, float2(1.0, 1.0));

            // Calculate the texture coordinates:
            float4 blendingCoord = ((blendingOffset) * (float4(SMAA_RT_METRICS.xy, -SMAA_RT_METRICS.xy)) + (texcoord.xyxy));

            // We exploit bilinear filtering to mix current pixel with the chosen
            // neighbor:
            float4 color = blendingWeight.x * SMAASampleLevelZero(colorTex, blendingCoord.xy);
            color += blendingWeight.y * SMAASampleLevelZero(colorTex, blendingCoord.zw);

            return color;
        }
}

//!PASS 1
//!DESC Luma Edge Detection
//!IN INPUT
//!OUT edgesTex
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

float2 Pass1_PS(float2 pos) {
    return SMAALumaEdgeDetectionPS(pos, INPUT);
}


void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(edgesTex, ivec2(mpP), vec4(Pass1_PS(mpPos), 0.0, 1.0));
}

//!PASS 2
//!DESC Blending Weight Calculation
//!IN edgesTex, areaTex, searchTex
//!OUT blendTex
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

float4 Pass2_PS(float2 pos) {
    return SMAABlendingWeightCalculationPS(pos, edgesTex, areaTex, searchTex, vec4(0.0));
}


void Pass2(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(blendTex, ivec2(mpP), Pass2_PS(mpPos));
}

//!PASS 3
//!DESC Neighborhood Blending
//!IN INPUT, blendTex
//!OUT OUTPUT
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

float4 Pass3_PS(float2 pos) {
    return SMAANeighborhoodBlendingPS(pos, INPUT, blendTex);
}


void Pass3(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(OUTPUT, ivec2(mpP), Pass3_PS(mpPos));
}
