//!MAGPIE EFFECT
//!VERSION 1

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!TEXTURE
//!SOURCE ravu_zoom_lut2_f16.dds
//!FORMAT R16G16B16A16_FLOAT
Texture2D ravu_zoom_lut2;

//!TEXTURE
//!SOURCE ravu_zoom_lut2_ar_f16.dds
//!FORMAT R16G16B16A16_FLOAT
Texture2D ravu_zoom_lut2_ar;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam_INPUT;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE ravu_zoom_lut2
SamplerState sam_ravu_zoom_lut2;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE ravu_zoom_lut2_ar
SamplerState sam_ravu_zoom_lut2_ar;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/RAVU/RAVU_Zoom_AR_R2_RGB.hlsl 机械转换，勿手改。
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

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.

// Conversion from GLSL to HLSL is done through defines as much as possible to ease synchronization and comparison with upstream




// mod deals only with positive numbers here and it could be substituted by fmod

// lerp handles bools as the third argument differently from mix




#define OUTPUT_pt float2(GetOutputPt())
#define frag_pos(id) (vec2(id) + vec2(0.5, 0.5))
#define frag_map(id) (OUTPUT_pt * frag_pos(id))
#define HOOKED_map(id) frag_map(id)


// disable warning about unknown pragma

// disable warning about too many threads (ravu-r4-rgb triggers it)


// https://www.itu.int/dms_pubrec/itu-r/rec/bt/R-REC-BT.709-6-201506-I!!PDF-E.pdf
const float3 rgb2y = float3(0.2126, 0.7152, 0.0722);
const mat3x2 rgb2uv = mat3x2(-0.2126/1.8556, 0.7874/1.5748, -0.7152/1.8556, -0.7152/1.5748, 0.9278/1.8556, -0.0722/1.5748);
const mat3x3 yuv2rgb = mat3x3(1, 1, 1, 0, -0.187324, 1.8556, 1.5748, -0.468124, 0);

#define LAST_PASS 1

//!PASS 1
//!DESC RAVU-Zoom-AR (rgb, r2, compute)
//!IN INPUT, ravu_zoom_lut2, ravu_zoom_lut2_ar
//!OUT OUTPUT
//!BLOCK_SIZE 32, 8
//!NUM_THREADS 32, 8
const vec3 color_primary = vec3(0.2126, 0.7152, 0.0722);
#define LUTPOS(x, lut_size) mix(0.5 / (lut_size), 1.0 - 0.5 / (lut_size), (x))
shared vec3 samples[432];

#define CURRENT_PASS 1

#define GET_SAMPLE(x) x
#define imageStore(out_image, pos, val) imageStoreOverride(pos, val)
float imageStoreOverride(uint2 pos, float4 value) { mpStore(OUTPUT, ivec2(pos), value);     return 0.0;
}


#define INPUT_tex(pos) GET_SAMPLE(vec4(texture(INPUT, pos)))
#define INPUT_size (float2(GetInputSize()))
#define INPUT_pt (float2(GetInputPt()))

#define ravu_zoom_lut2_tex(pos) (vec4(texture(ravu_zoom_lut2, pos)))

#define ravu_zoom_lut2_ar_tex(pos) (vec4(texture(ravu_zoom_lut2_ar, pos)))

#define HOOKED_tex(pos) INPUT_tex(pos)
#define HOOKED_size INPUT_size
#define HOOKED_pt INPUT_pt

void Pass1(uint2 blockStart, uint3 threadId) {
    ivec2 group_begin = ivec2(gl_WorkGroupID) * ivec2(gl_WorkGroupSize);
    ivec2 group_end = group_begin + ivec2(gl_WorkGroupSize) - ivec2(1, 1);
    ivec2 rectl = ivec2(floor(HOOKED_size * HOOKED_map(group_begin) - 0.5001)) - 1;
    ivec2 rectr = ivec2(floor(HOOKED_size * HOOKED_map(group_end) - 0.4999)) + 2;
    ivec2 rect = rectr - rectl + 1;
    for (int id = int(gl_LocalInvocationIndex); id < rect.x * rect.y;
         id += int(gl_WorkGroupSize.x * gl_WorkGroupSize.y)) {
        uint y = uint(id) / rect.x, x = uint(id) % rect.x;
        samples[x + y * 36] = HOOKED_tex(HOOKED_pt * (vec2(rectl + ivec2(x, y)) + vec2(0.5, 0.5))).xyz;
    }
    barrier();
#if CURRENT_PASS == LAST_PASS
    uint2 destPos = blockStart + threadId.xy;
    uint2 outputSize = GetOutputSize();
    if (destPos.x >= outputSize.x || destPos.y >= outputSize.y) {
        return;
    }
#endif
    vec2 pos = HOOKED_size * HOOKED_map(ivec2(gl_GlobalInvocationID));
    vec2 subpix = fract(pos - 0.5);
    pos -= subpix;
    subpix = LUTPOS(subpix, vec2(9.0, 9.0));
    vec2 subpix_inv = 1.0 - subpix;
    subpix /= vec2(2.0, 288.0);
    subpix_inv /= vec2(2.0, 288.0);
    ivec2 ipos = ivec2(floor(pos)) - rectl;
    int lpos = ipos.x + ipos.y * 36;
    vec3 sample0 = samples[-37 + lpos];
    vec3 sample1 = samples[-1 + lpos];
    vec3 sample2 = samples[35 + lpos];
    vec3 sample3 = samples[71 + lpos];
    vec3 sample4 = samples[-36 + lpos];
    vec3 sample5 = samples[0 + lpos];
    vec3 sample6 = samples[36 + lpos];
    vec3 sample7 = samples[72 + lpos];
    vec3 sample8 = samples[-35 + lpos];
    vec3 sample9 = samples[1 + lpos];
    vec3 sample10 = samples[37 + lpos];
    vec3 sample11 = samples[73 + lpos];
    vec3 sample12 = samples[-34 + lpos];
    vec3 sample13 = samples[2 + lpos];
    vec3 sample14 = samples[38 + lpos];
    vec3 sample15 = samples[74 + lpos];
    float luma0 = mpDot(sample0, color_primary);
    float luma1 = mpDot(sample1, color_primary);
    float luma2 = mpDot(sample2, color_primary);
    float luma3 = mpDot(sample3, color_primary);
    float luma4 = mpDot(sample4, color_primary);
    float luma5 = mpDot(sample5, color_primary);
    float luma6 = mpDot(sample6, color_primary);
    float luma7 = mpDot(sample7, color_primary);
    float luma8 = mpDot(sample8, color_primary);
    float luma9 = mpDot(sample9, color_primary);
    float luma10 = mpDot(sample10, color_primary);
    float luma11 = mpDot(sample11, color_primary);
    float luma12 = mpDot(sample12, color_primary);
    float luma13 = mpDot(sample13, color_primary);
    float luma14 = mpDot(sample14, color_primary);
    float luma15 = mpDot(sample15, color_primary);
    vec3 abd = vec3(0.0, 0.0, 0.0);
    float gx, gy;
    gx = (luma4 - luma0);
    gy = (luma1 - luma0);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04792235409415088;
    gx = (luma5 - luma1);
    gy = (luma2 - luma0) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma6 - luma2);
    gy = (luma3 - luma1) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma7 - luma3);
    gy = (luma3 - luma2);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04792235409415088;
    gx = (luma8 - luma0) / 2.0;
    gy = (luma5 - luma4);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma9 - luma1) / 2.0;
    gy = (luma6 - luma4) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.07901060453704994;
    gx = (luma10 - luma2) / 2.0;
    gy = (luma7 - luma5) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.07901060453704994;
    gx = (luma11 - luma3) / 2.0;
    gy = (luma7 - luma6);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma12 - luma4) / 2.0;
    gy = (luma9 - luma8);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma13 - luma5) / 2.0;
    gy = (luma10 - luma8) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.07901060453704994;
    gx = (luma14 - luma6) / 2.0;
    gy = (luma11 - luma9) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.07901060453704994;
    gx = (luma15 - luma7) / 2.0;
    gy = (luma11 - luma10);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma12 - luma8);
    gy = (luma13 - luma12);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04792235409415088;
    gx = (luma13 - luma9);
    gy = (luma14 - luma12) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma14 - luma10);
    gy = (luma15 - luma13) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06153352068439959;
    gx = (luma15 - luma11);
    gy = (luma15 - luma14);
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04792235409415088;
    float a = abd.x, b = abd.y, d = abd.z;
    float T = a + d, D = a * d - b * b;
    float delta = sqrt(max(T * T / 4.0 - D, 0.0));
    float L1 = T / 2.0 + delta, L2 = T / 2.0 - delta;
    float sqrtL1 = sqrt(L1), sqrtL2 = sqrt(L2);
    float theta = mix(mod(atan(L1 - a, b) + 3.141592653589793, 3.141592653589793), 0.0, abs(b) < 1.192092896e-7);
    float lambda = sqrtL1;
    float mu = mix((sqrtL1 - sqrtL2) / (sqrtL1 + sqrtL2), 0.0, sqrtL1 + sqrtL2 < 1.192092896e-7);
    float angle = floor(theta * 24.0 / 3.141592653589793);
    float strength = mix(mix(0.0, 1.0, lambda >= 0.004), mix(2.0, 3.0, lambda >= 0.05), lambda >= 0.016);
    float coherence = mix(mix(0.0, 1.0, mu >= 0.25), 2.0, mu >= 0.5);
    float coord_y = ((angle * 4.0 + strength) * 3.0 + coherence) / 288.0;
    vec3 res = vec3(0.0, 0.0, 0.0);
    vec4 w;
    mat4x3 cg, cg1;
    vec3 lo = vec3(0.0, 0.0, 0.0), hi = vec3(0.0, 0.0, 0.0);
    vec3 lo2 = vec3(0.0, 0.0, 0.0), hi2 = vec3(0.0, 0.0, 0.0);
    w = texture(ravu_zoom_lut2, vec2(0.0, coord_y) + subpix);
    res += sample0 * w[0];
    res += sample1 * w[1];
    res += sample2 * w[2];
    res += sample3 * w[3];
    w = texture(ravu_zoom_lut2, vec2(0.5, coord_y) + subpix);
    res += sample4 * w[0];
    res += sample5 * w[1];
    res += sample6 * w[2];
    res += sample7 * w[3];
    w = texture(ravu_zoom_lut2, vec2(0.0, coord_y) + subpix_inv);
    res += sample15 * w[0];
    res += sample14 * w[1];
    res += sample13 * w[2];
    res += sample12 * w[3];
    w = texture(ravu_zoom_lut2, vec2(0.5, coord_y) + subpix_inv);
    res += sample11 * w[0];
    res += sample10 * w[1];
    res += sample9 * w[2];
    res += sample8 * w[3];
    w = texture(ravu_zoom_lut2_ar, vec2(0.0, coord_y) + subpix);
    cg = mat4x3(0.1 + sample0, 1.1 - sample0, 0.1 + sample1, 1.1 - sample1);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[0] + cg[2] * w[1];
    lo += cg[1] * w[0] + cg[3] * w[1];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[0] + cg[2] * w[1];
    lo2 += cg[1] * w[0] + cg[3] * w[1];
    cg = mat4x3(0.1 + sample2, 1.1 - sample2, 0.1 + sample3, 1.1 - sample3);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[2] + cg[2] * w[3];
    lo += cg[1] * w[2] + cg[3] * w[3];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[2] + cg[2] * w[3];
    lo2 += cg[1] * w[2] + cg[3] * w[3];
    w = texture(ravu_zoom_lut2_ar, vec2(0.5, coord_y) + subpix);
    cg = mat4x3(0.1 + sample4, 1.1 - sample4, 0.1 + sample5, 1.1 - sample5);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[0] + cg[2] * w[1];
    lo += cg[1] * w[0] + cg[3] * w[1];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[0] + cg[2] * w[1];
    lo2 += cg[1] * w[0] + cg[3] * w[1];
    cg = mat4x3(0.1 + sample6, 1.1 - sample6, 0.1 + sample7, 1.1 - sample7);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[2] + cg[2] * w[3];
    lo += cg[1] * w[2] + cg[3] * w[3];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[2] + cg[2] * w[3];
    lo2 += cg[1] * w[2] + cg[3] * w[3];
    w = texture(ravu_zoom_lut2_ar, vec2(0.0, coord_y) + subpix_inv);
    cg = mat4x3(0.1 + sample15, 1.1 - sample15, 0.1 + sample14, 1.1 - sample14);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[0] + cg[2] * w[1];
    lo += cg[1] * w[0] + cg[3] * w[1];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[0] + cg[2] * w[1];
    lo2 += cg[1] * w[0] + cg[3] * w[1];
    cg = mat4x3(0.1 + sample13, 1.1 - sample13, 0.1 + sample12, 1.1 - sample12);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[2] + cg[2] * w[3];
    lo += cg[1] * w[2] + cg[3] * w[3];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[2] + cg[2] * w[3];
    lo2 += cg[1] * w[2] + cg[3] * w[3];
    w = texture(ravu_zoom_lut2_ar, vec2(0.5, coord_y) + subpix_inv);
    cg = mat4x3(0.1 + sample11, 1.1 - sample11, 0.1 + sample10, 1.1 - sample10);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[0] + cg[2] * w[1];
    lo += cg[1] * w[0] + cg[3] * w[1];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[0] + cg[2] * w[1];
    lo2 += cg[1] * w[0] + cg[3] * w[1];
    cg = mat4x3(0.1 + sample9, 1.1 - sample9, 0.1 + sample8, 1.1 - sample8);
    cg1 = cg;
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    cg = matrixCompMult(cg, cg);
    hi += cg[0] * w[2] + cg[2] * w[3];
    lo += cg[1] * w[2] + cg[3] * w[3];
    cg = matrixCompMult(cg, cg1);
    hi2 += cg[0] * w[2] + cg[2] * w[3];
    lo2 += cg[1] * w[2] + cg[3] * w[3];
    hi = hi2 / hi - 0.1;
    lo = 1.1 - lo2 / lo;
    res = mix(res, clamp(res, lo, hi), 0.800000);
    imageStore(out_image, ivec2(gl_GlobalInvocationID), vec4(res, 1.0));
}
