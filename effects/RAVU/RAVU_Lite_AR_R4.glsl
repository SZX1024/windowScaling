//!MAGPIE EFFECT
//!VERSION 1

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH * 2
//!HEIGHT INPUT_HEIGHT * 2
Texture2D OUTPUT;

//!TEXTURE
//!SOURCE ravu_lite_lut4_f16.dds
//!FORMAT R16G16B16A16_FLOAT
Texture2D ravu_lite_lut4;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam_INPUT_LINEAR;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE ravu_lite_lut4
SamplerState sam_ravu_lite_lut4;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/RAVU/RAVU_Lite_AR_R4.hlsl 机械转换，勿手改。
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
//!DESC RAVU-Lite-AR (r4, compute)
//!IN INPUT, ravu_lite_lut4
//!OUT OUTPUT
//!BLOCK_SIZE 64, 16
//!NUM_THREADS 32, 8
shared float inp[532];

#define CURRENT_PASS 1

#define GET_SAMPLE(x) mpDot(x.rgb, rgb2y)
#define imageStore(out_image, pos, val) imageStoreOverride(pos, val.x)
float imageStoreOverride(uint2 pos, float value) {
    float2 UV = ((rgb2uv) * (textureLod(INPUT, HOOKED_map(pos), 0.0).rgb));
    mpStore(OUTPUT, ivec2(pos), float4(((yuv2rgb) * (float3(value.x, UV))), 1.0));
    return 0.0;
}


#define INPUT_tex(pos) GET_SAMPLE(vec4(texture(INPUT, pos)))
#define INPUT_size (float2(GetInputSize()))
#define INPUT_pt (float2(GetInputPt()))

#define ravu_lite_lut4_tex(pos) (vec4(texture(ravu_lite_lut4, pos)))

#define HOOKED_tex(pos) INPUT_tex(pos)
#define HOOKED_size INPUT_size
#define HOOKED_pt INPUT_pt

void Pass1(uint2 blockStart, uint3 threadId) {
    ivec2 group_base = ivec2(gl_WorkGroupID) * ivec2(gl_WorkGroupSize);
    int local_pos = int(gl_LocalInvocationID.x) * 14 + int(gl_LocalInvocationID.y);

    for (int id = int(gl_LocalInvocationIndex); id < 532; id += int(gl_WorkGroupSize.x * gl_WorkGroupSize.y)) {
        uint x = uint(id) / 14, y = uint(id) % 14;
        inp[id] = HOOKED_tex(HOOKED_pt * vec2(float(group_base.x + x) + (-2.5), float(group_base.y + y) + (-2.5))).x;
    }
    barrier();
#if CURRENT_PASS == LAST_PASS
    uint2 destPos = blockStart + threadId.xy * 2;
    uint2 outputSize = GetOutputSize();
    if (destPos.x >= outputSize.x || destPos.y >= outputSize.y) {
        return;
    }
#endif
    vec3 abd = vec3(0.0, 0.0, 0.0);
    float gx, gy;
    gx = (inp[local_pos + 29] - inp[local_pos + 1]) / 2.0;
    gy = (inp[local_pos + 16] - inp[local_pos + 14]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.02324683987829437;
    gx = (inp[local_pos + 30] - inp[local_pos + 2]) / 2.0;
    gy = (inp[local_pos + 17] - inp[local_pos + 15]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 31] - inp[local_pos + 3]) / 2.0;
    gy = (inp[local_pos + 18] - inp[local_pos + 16]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.038327559383903906;
    gx = (inp[local_pos + 32] - inp[local_pos + 4]) / 2.0;
    gy = (inp[local_pos + 19] - inp[local_pos + 17]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 33] - inp[local_pos + 5]) / 2.0;
    gy = (inp[local_pos + 20] - inp[local_pos + 18]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.02324683987829437;
    gx = (inp[local_pos + 43] - inp[local_pos + 15]) / 2.0;
    gy = (inp[local_pos + 30] - inp[local_pos + 28]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 44] - inp[local_pos + 16]) / 2.0;
    gy = (inp[local_pos + 31] - inp[local_pos + 29]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04921356040854137;
    gx = (inp[local_pos + 45] - inp[local_pos + 17]) / 2.0;
    gy = (inp[local_pos + 32] - inp[local_pos + 30]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.055766269846849466;
    gx = (inp[local_pos + 46] - inp[local_pos + 18]) / 2.0;
    gy = (inp[local_pos + 33] - inp[local_pos + 31]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04921356040854137;
    gx = (inp[local_pos + 47] - inp[local_pos + 19]) / 2.0;
    gy = (inp[local_pos + 34] - inp[local_pos + 32]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 57] - inp[local_pos + 29]) / 2.0;
    gy = (inp[local_pos + 44] - inp[local_pos + 42]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.038327559383903906;
    gx = (inp[local_pos + 58] - inp[local_pos + 30]) / 2.0;
    gy = (inp[local_pos + 45] - inp[local_pos + 43]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.055766269846849466;
    gx = (inp[local_pos + 59] - inp[local_pos + 31]) / 2.0;
    gy = (inp[local_pos + 46] - inp[local_pos + 44]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.06319146241026467;
    gx = (inp[local_pos + 60] - inp[local_pos + 32]) / 2.0;
    gy = (inp[local_pos + 47] - inp[local_pos + 45]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.055766269846849466;
    gx = (inp[local_pos + 61] - inp[local_pos + 33]) / 2.0;
    gy = (inp[local_pos + 48] - inp[local_pos + 46]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.038327559383903906;
    gx = (inp[local_pos + 71] - inp[local_pos + 43]) / 2.0;
    gy = (inp[local_pos + 58] - inp[local_pos + 56]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 72] - inp[local_pos + 44]) / 2.0;
    gy = (inp[local_pos + 59] - inp[local_pos + 57]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04921356040854137;
    gx = (inp[local_pos + 73] - inp[local_pos + 45]) / 2.0;
    gy = (inp[local_pos + 60] - inp[local_pos + 58]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.055766269846849466;
    gx = (inp[local_pos + 74] - inp[local_pos + 46]) / 2.0;
    gy = (inp[local_pos + 61] - inp[local_pos + 59]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.04921356040854137;
    gx = (inp[local_pos + 75] - inp[local_pos + 47]) / 2.0;
    gy = (inp[local_pos + 62] - inp[local_pos + 60]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 85] - inp[local_pos + 57]) / 2.0;
    gy = (inp[local_pos + 72] - inp[local_pos + 70]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.02324683987829437;
    gx = (inp[local_pos + 86] - inp[local_pos + 58]) / 2.0;
    gy = (inp[local_pos + 73] - inp[local_pos + 71]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 87] - inp[local_pos + 59]) / 2.0;
    gy = (inp[local_pos + 74] - inp[local_pos + 72]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.038327559383903906;
    gx = (inp[local_pos + 88] - inp[local_pos + 60]) / 2.0;
    gy = (inp[local_pos + 75] - inp[local_pos + 73]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.033823952439922346;
    gx = (inp[local_pos + 89] - inp[local_pos + 61]) / 2.0;
    gy = (inp[local_pos + 76] - inp[local_pos + 74]) / 2.0;
    abd += vec3(gx * gx, gx * gy, gy * gy) * 0.02324683987829437;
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
    float coord_y = ((angle * 4.0 + strength) * 3.0 + coherence + 0.5) / 288.0;
    vec4 res = vec4(0.0, 0.0, 0.0, 0.0), w;
    vec4 lo = vec4(0.0, 0.0, 0.0, 0.0), hi = vec4(0.0, 0.0, 0.0, 0.0), lo2 = vec4(0.0, 0.0, 0.0, 0.0),
         hi2 = vec4(0.0, 0.0, 0.0, 0.0), wg, cg4, cg4_1;
    w = texture(ravu_lite_lut4, vec2(0.02, coord_y));
    res += inp[local_pos + 0] * w + inp[local_pos + 90] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.06, coord_y));
    res += inp[local_pos + 1] * w + inp[local_pos + 89] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.1, coord_y));
    res += inp[local_pos + 2] * w + inp[local_pos + 88] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.14, coord_y));
    res += inp[local_pos + 3] * w + inp[local_pos + 87] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.18, coord_y));
    res += inp[local_pos + 4] * w + inp[local_pos + 86] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.22, coord_y));
    res += inp[local_pos + 5] * w + inp[local_pos + 85] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.26, coord_y));
    res += inp[local_pos + 6] * w + inp[local_pos + 84] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.3, coord_y));
    res += inp[local_pos + 14] * w + inp[local_pos + 76] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.34, coord_y));
    res += inp[local_pos + 15] * w + inp[local_pos + 75] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.38, coord_y));
    res += inp[local_pos + 16] * w + inp[local_pos + 74] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.42, coord_y));
    wg = max(vec4(0.0, 0.0, 0.0, 0.0), w);
    res += inp[local_pos + 17] * w + inp[local_pos + 73] * w.wzyx;
    cg4 = vec4(0.1 + inp[local_pos + 17], 1.1 - inp[local_pos + 17], 0.1 + inp[local_pos + 73],
               1.1 - inp[local_pos + 73]);
    cg4_1 = cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    hi += cg4.x * wg + cg4.z * wg.wzyx;
    lo += cg4.y * wg + cg4.w * wg.wzyx;
    cg4 *= cg4_1;
    hi2 += cg4.x * wg + cg4.z * wg.wzyx;
    lo2 += cg4.y * wg + cg4.w * wg.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.46, coord_y));
    res += inp[local_pos + 18] * w + inp[local_pos + 72] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.5, coord_y));
    res += inp[local_pos + 19] * w + inp[local_pos + 71] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.54, coord_y));
    res += inp[local_pos + 20] * w + inp[local_pos + 70] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.58, coord_y));
    res += inp[local_pos + 28] * w + inp[local_pos + 62] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.62, coord_y));
    res += inp[local_pos + 29] * w + inp[local_pos + 61] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.66, coord_y));
    wg = max(vec4(0.0, 0.0, 0.0, 0.0), w);
    res += inp[local_pos + 30] * w + inp[local_pos + 60] * w.wzyx;
    cg4 = vec4(0.1 + inp[local_pos + 30], 1.1 - inp[local_pos + 30], 0.1 + inp[local_pos + 60],
               1.1 - inp[local_pos + 60]);
    cg4_1 = cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    hi += cg4.x * wg + cg4.z * wg.wzyx;
    lo += cg4.y * wg + cg4.w * wg.wzyx;
    cg4 *= cg4_1;
    hi2 += cg4.x * wg + cg4.z * wg.wzyx;
    lo2 += cg4.y * wg + cg4.w * wg.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.7, coord_y));
    wg = max(vec4(0.0, 0.0, 0.0, 0.0), w);
    res += inp[local_pos + 31] * w + inp[local_pos + 59] * w.wzyx;
    cg4 = vec4(0.1 + inp[local_pos + 31], 1.1 - inp[local_pos + 31], 0.1 + inp[local_pos + 59],
               1.1 - inp[local_pos + 59]);
    cg4_1 = cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    hi += cg4.x * wg + cg4.z * wg.wzyx;
    lo += cg4.y * wg + cg4.w * wg.wzyx;
    cg4 *= cg4_1;
    hi2 += cg4.x * wg + cg4.z * wg.wzyx;
    lo2 += cg4.y * wg + cg4.w * wg.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.74, coord_y));
    wg = max(vec4(0.0, 0.0, 0.0, 0.0), w);
    res += inp[local_pos + 32] * w + inp[local_pos + 58] * w.wzyx;
    cg4 = vec4(0.1 + inp[local_pos + 32], 1.1 - inp[local_pos + 32], 0.1 + inp[local_pos + 58],
               1.1 - inp[local_pos + 58]);
    cg4_1 = cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    hi += cg4.x * wg + cg4.z * wg.wzyx;
    lo += cg4.y * wg + cg4.w * wg.wzyx;
    cg4 *= cg4_1;
    hi2 += cg4.x * wg + cg4.z * wg.wzyx;
    lo2 += cg4.y * wg + cg4.w * wg.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.78, coord_y));
    res += inp[local_pos + 33] * w + inp[local_pos + 57] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.82, coord_y));
    res += inp[local_pos + 34] * w + inp[local_pos + 56] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.86, coord_y));
    res += inp[local_pos + 42] * w + inp[local_pos + 48] * w.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.9, coord_y));
    wg = max(vec4(0.0, 0.0, 0.0, 0.0), w);
    res += inp[local_pos + 43] * w + inp[local_pos + 47] * w.wzyx;
    cg4 = vec4(0.1 + inp[local_pos + 43], 1.1 - inp[local_pos + 43], 0.1 + inp[local_pos + 47],
               1.1 - inp[local_pos + 47]);
    cg4_1 = cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    hi += cg4.x * wg + cg4.z * wg.wzyx;
    lo += cg4.y * wg + cg4.w * wg.wzyx;
    cg4 *= cg4_1;
    hi2 += cg4.x * wg + cg4.z * wg.wzyx;
    lo2 += cg4.y * wg + cg4.w * wg.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.94, coord_y));
    wg = max(vec4(0.0, 0.0, 0.0, 0.0), w);
    res += inp[local_pos + 44] * w + inp[local_pos + 46] * w.wzyx;
    cg4 = vec4(0.1 + inp[local_pos + 44], 1.1 - inp[local_pos + 44], 0.1 + inp[local_pos + 46],
               1.1 - inp[local_pos + 46]);
    cg4_1 = cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    cg4 *= cg4;
    hi += cg4.x * wg + cg4.z * wg.wzyx;
    lo += cg4.y * wg + cg4.w * wg.wzyx;
    cg4 *= cg4_1;
    hi2 += cg4.x * wg + cg4.z * wg.wzyx;
    lo2 += cg4.y * wg + cg4.w * wg.wzyx;
    w = texture(ravu_lite_lut4, vec2(0.98, coord_y));
    wg = max(vec4(0.0, 0.0, 0.0, 0.0), w);
    res += inp[local_pos + 45] * w;
    vec2 cg2 = vec2(0.1 + inp[local_pos + 45], 1.1 - inp[local_pos + 45]);
    vec2 cg2_1 = cg2;
    cg2 *= cg2;
    cg2 *= cg2;
    cg2 *= cg2;
    cg2 *= cg2;
    cg2 *= cg2;
    hi += cg2.x * wg;
    lo += cg2.y * wg;
    cg2 *= cg2_1;
    hi2 += cg2.x * wg;
    lo2 += cg2.y * wg;
    lo = 1.1 - lo2 / lo;
    hi = hi2 / hi - 0.1;
    res = mix(res, clamp(res, lo, hi), 0.800000);
    imageStore(out_image, ivec2(gl_GlobalInvocationID) * 2 + ivec2(0, 0), vec4(res[0], 0.0, 0.0, 0.0));
    imageStore(out_image, ivec2(gl_GlobalInvocationID) * 2 + ivec2(0, 1), vec4(res[1], 0.0, 0.0, 0.0));
    imageStore(out_image, ivec2(gl_GlobalInvocationID) * 2 + ivec2(1, 0), vec4(res[2], 0.0, 0.0, 0.0));
    imageStore(out_image, ivec2(gl_GlobalInvocationID) * 2 + ivec2(1, 1), vec4(res[3], 0.0, 0.0, 0.0));
}
