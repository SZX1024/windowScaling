#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""tools/hlsl2glsl.py — MagpieFX-HLSL(v4) -> MagpieFX-GLSL(v1) 机械转换器。

输入：reference/Magpie/src/Effects 下的 HLSL 效果（受限子集）。
输出：effects/<族>/<名>.glsl，符合 docs/MAGPIEFX-GLSL.md（尤其 §7）。

用法：
  python3 tools/hlsl2glsl.py                # 转换 EFFECTS 里列出的全部效果
  python3 tools/hlsl2glsl.py --stats        # 转换并打印统计
  python3 tools/hlsl2glsl.py --verify       # 扫描输出是否残留 HLSL 构造

无第三方依赖。

## 转换约定（与 docs/MAGPIEFX-GLSL.md §7 对应）

* 类型：MF4/MF3/MF2/MF1/MF 由引擎前言（MF1..MF4）与本地前言（MF）覆盖；
  矩阵 MFRxC -> matCxR，且字面量参数需转置（HLSL 行主序 + mul(v,M) 语义
  与 GLSL 列主序 + v*M 语义的等价映射，见 transpose_args 的推导注释）。
* 采样：T.SampleLevel(s, uv, 0) -> textureLod(T, uv, 0.0)；
  T.Load(int3(p,0)) -> 带 clamp 的 texelFetch；
  T.GatherRed/Green/Blue/Alpha(s, uv) -> 4 次 texelFetch 模拟的 mpGather*。
* 写纹理：T[p] = v -> mpStore(T, ivec2(p), v)（越界写丢弃，等价 D3D RWTexture 语义）。
* 内置：lerp->mix、saturate->clamp(...,0,1)、rcp->1/x、mad->a*b+c、
  frac->fract、atan2->atan、mul(a,b)->a*b。
* #include：StubDefs.hlsli 丢弃（引擎已注入同等符号），其余递归内联。
* #ifdef MP_FP16 分支丢弃（本引擎只有 float32 路径），保留 #else 分支。
* //!SAMPLER 按本方言拆分为「一采样器一纹理」，//!TEXTURE 由
  T.SampleLevel(s, ...) / T.Gather*(s, ...) 的实参推断。
"""

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC_ROOT = os.path.join(ROOT, "reference", "Magpie", "src", "Effects")
DST_ROOT = os.path.join(ROOT, "effects")

# 被本工具覆盖的效果（相对 SRC_ROOT 的路径，去掉 .hlsl）
EFFECTS = [
    "ACNet",
    "Ani4Kv2_ArtCNN_C4F32_i2",
    "Anime4K/Anime4K_3D_AA_Upscale_US",
    "Anime4K/Anime4K_3D_Upscale_US",
    "Anime4K/Anime4K_Denoise_Bilateral_Mean",
    "Anime4K/Anime4K_Denoise_Bilateral_Median",
    "Anime4K/Anime4K_Denoise_Bilateral_Mode",
    "Anime4K/Anime4K_Restore_S",
    "Anime4K/Anime4K_Restore_M",
    "Anime4K/Anime4K_Restore_L",
    "Anime4K/Anime4K_Restore_UL",
    "Anime4K/Anime4K_Restore_VL",
    "Anime4K/Anime4K_Restore_Soft_S",
    "Anime4K/Anime4K_Restore_Soft_M",
    "Anime4K/Anime4K_Restore_Soft_L",
    "Anime4K/Anime4K_Restore_Soft_UL",
    "Anime4K/Anime4K_Restore_Soft_VL",
    "Anime4K/Anime4K_Thin_HQ",
    "Anime4K/Anime4K_Upscale_S",
    "Anime4K/Anime4K_Upscale_L",
    "Anime4K/Anime4K_Upscale_UL",
    "Anime4K/Anime4K_Upscale_VL",
    "Anime4K/Anime4K_Upscale_Denoise_S",
    "Anime4K/Anime4K_Upscale_Denoise_L",
    "Anime4K/Anime4K_Upscale_Denoise_UL",
    "Anime4K/Anime4K_Upscale_Denoise_VL",
    "Anime4K/Anime4K_Upscale_GAN_x2_M",
    "Anime4K/Anime4K_Upscale_GAN_x2_S",
    "Anime4K/Anime4K_Upscale_GAN_x3_L",
    "CAS/CAS_Scaling",
    "CRT/CRT_Easymode",
    "CRT/CRT_Geom",
    "CRT/CRT_Hyllian",
    "CRT/CRT_Lottes",
    "CRT/GTU_v050",
    "CuNNy2/CuNNy-veryfast-NVL",
    "CuNNy2/CuNNy-faster-NVL",
    "CuNNy2/CuNNy-fast-NVL",
    "CuNNy2/CuNNy-3x12-NVL",
    "CuNNy2/CuNNy-4x12-NVL",
    "CuNNy2/CuNNy-4x16-NVL",
    "CuNNy2/CuNNy-4x24-NVL",
    "CuNNy2/CuNNy-4x32-NVL",
    "CuNNy2/CuNNy-8x32-NVL",
    "FSR/FSR_EASU",
    "FSR/FSR_RCAS",
    "FSRCNNX/FSRCNNX",
    "FSRCNNX/FSRCNNX_LineArt",
    "FXAA/FXAA_Medium",
    "FXAA/FXAA_High",
    "FXAA/FXAA_Ultra",
    "ImageAdjustment",
    "Jinc",
    "NIS/NIS",
    "NIS/NVSharpen",
    "NNEDI3/NNEDI3_nns16_win8x4",
    "NNEDI3/NNEDI3_nns16_win8x6",
    "NNEDI3/NNEDI3_nns32_win8x4",
    "NNEDI3/NNEDI3_nns32_win8x6",
    "NNEDI3/NNEDI3_nns64_win8x4",
    "NNEDI3/NNEDI3_nns64_win8x6",
    "NNEDI3/NNEDI3_nns128_win8x4",
    "NNEDI3/NNEDI3_nns128_win8x6",
    "NNEDI3/NNEDI3_nns256_win8x4",
    "NNEDI3/NNEDI3_nns256_win8x6",
    "Nearest",
    "Pixel Art/MMPX",
    "Pixel Art/Pixellate",
    "Pixel Art/SharpBilinear",
    "RAVU/RAVU_Lite_R2",
    "RAVU/RAVU_Lite_R3",
    "RAVU/RAVU_Lite_R4",
    "RAVU/RAVU_Lite_AR_R2",
    "RAVU/RAVU_Lite_AR_R3",
    "RAVU/RAVU_Lite_AR_R4",
    "RAVU/RAVU_R2",
    "RAVU/RAVU_R3",
    "RAVU/RAVU_R4",
    "RAVU/RAVU_R2_RGB",
    "RAVU/RAVU_R3_RGB",
    "RAVU/RAVU_R4_RGB",
    "RAVU/RAVU_3x_R2",
    "RAVU/RAVU_3x_R3",
    "RAVU/RAVU_3x_R4",
    "RAVU/RAVU_3x_R2_RGB",
    "RAVU/RAVU_3x_R3_RGB",
    "RAVU/RAVU_3x_R4_RGB",
    "RAVU/RAVU_Zoom_R2",
    "RAVU/RAVU_Zoom_R3",
    "RAVU/RAVU_Zoom_R2_RGB",
    "RAVU/RAVU_Zoom_R3_RGB",
    "RAVU/RAVU_Zoom_AR_R2",
    "RAVU/RAVU_Zoom_AR_R3",
    "RAVU/RAVU_Zoom_AR_R2_RGB",
    "RAVU/RAVU_Zoom_AR_R3_RGB",
    "SGSR",
    "SSimDownscaler",
    "Sharpen/AdaptiveSharpen",
    "Sharpen/FineSharp",
    "Sharpen/LCAS",
    "Sharpen/LumaSharpen",
    "SMAA/SMAA_Low",
    "SMAA/SMAA_Medium",
    "SMAA/SMAA_High",
    "SMAA/SMAA_Ultra",
    "k7_modernAnime_FHD_x2",
    "xBRZ/xBRZ_2x",
    "xBRZ/xBRZ_3x",
    "xBRZ/xBRZ_4x",
    "xBRZ/xBRZ_5x",
    "xBRZ/xBRZ_6x",
    "xBRZ/xBRZ_Freescale",
]

# ---------------------------------------------------------------- 前言（HLSL 兼容层）

PRELUDE_HEAD = """\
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
"""

PRELUDE_STORE = """\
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
"""

PRELUDE_POW = """\
// HLSL pow 标量指数广播兼容
float mpPow(float a, float b) { return pow(a, b); }
vec2  mpPow(vec2 a, vec2 b)   { return pow(a, b); }
vec2  mpPow(vec2 a, float b)  { return pow(a, vec2(b)); }
vec3  mpPow(vec3 a, vec3 b)   { return pow(a, b); }
vec3  mpPow(vec3 a, float b)  { return pow(a, vec3(b)); }
vec4  mpPow(vec4 a, vec4 b)   { return pow(a, b); }
vec4  mpPow(vec4 a, float b)  { return pow(a, vec4(b)); }
"""

PRELUDE_DOT = """\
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
"""

PRELUDE_MIX = """\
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
"""

PRELUDE_GATHER = """\
// HLSL Gather4 映射为 OpenGL 4.0+ 硬件 textureGather()（组件顺序 (x,y,z,w) 与 D3D 一致：左下/右下/右上/左上）。
vec4 mpGatherRed(sampler2D t, vec2 uv)   { return textureGather(t, uv, 0); }
vec4 mpGatherGreen(sampler2D t, vec2 uv) { return textureGather(t, uv, 1); }
vec4 mpGatherBlue(sampler2D t, vec2 uv)  { return textureGather(t, uv, 2); }
vec4 mpGatherAlpha(sampler2D t, vec2 uv) { return textureGather(t, uv, 3); }
"""

# HLSL MulAdd(x, M, a) = mul(x, M) + a；矩阵类型已按 MFRxC -> matCxR 映射
PRELUDE_MULADD = """\
// MulAdd(x, M, a) = x * M + a（矩阵类型按 MFRxC -> matCxR / f16matCxR 映射）
MF2 MulAdd(MF2 x, MP_MAT2x2 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF2 x, MP_MAT3x2 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF2 x, MP_MAT4x2 y, MF4 a) { return x * y + a; }
MF2 MulAdd(MF3 x, MP_MAT2x3 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF3 x, MP_MAT3x3 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF3 x, MP_MAT4x3 y, MF4 a) { return x * y + a; }
MF2 MulAdd(MF4 x, MP_MAT2x4 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF4 x, MP_MAT3x4 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF4 x, MP_MAT4x4 y, MF4 a) { return x * y + a; }
// HLSL 允许标量累加器（标量到向量广播），例如 MulAdd(x, M, 0.0)
MF2 MulAdd(MF2 x, MP_MAT2x2 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF2 x, MP_MAT3x2 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF2 x, MP_MAT4x2 y, MF a) { return x * y + MF4(a); }
MF2 MulAdd(MF3 x, MP_MAT2x3 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF3 x, MP_MAT3x3 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF3 x, MP_MAT4x3 y, MF a) { return x * y + MF4(a); }
MF2 MulAdd(MF4 x, MP_MAT2x4 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF4 x, MP_MAT3x4 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF4 x, MP_MAT4x4 y, MF a) { return x * y + MF4(a); }
"""

# ---------------------------------------------------------------- 手工修订（逐效果）

# 每条 = (正则, 替换, 说明)。在机械转换之后应用，命中次数计入统计。
FIXUPS = {}

# ---------------------------------------------------------------- 小工具

TYPES = {
    "float", "int", "uint", "bool", "half", "double",
    "float1", "float2", "float3", "float4",
    "int1", "int2", "int3", "int4",
    "uint1", "uint2", "uint3", "uint4",
    "bool1", "bool2", "bool3", "bool4",
    "MF", "MF1", "MF2", "MF3", "MF4",
}
for _r in (1, 2, 3, 4):
    for _c in (1, 2, 3, 4):
        TYPES.add("MF%dx%d" % (_r, _c))
        TYPES.add("float%dx%d" % (_r, _c))

QUALIFIERS = {"const", "static", "uniform", "in", "out", "inout", "lowp", "mediump", "highp"}

METHOD_RE = re.compile(
    r"([A-Za-z_]\w*)\s*\.\s*(SampleLevel|GatherRed|GatherGreen|GatherBlue|GatherAlpha|Gather|Load|Sample)\s*\("
)
MATRIX_RE = re.compile(r"\b(?:MF|float)(\d)x(\d)\b")


def in_comment(text, pos):
    """pos 是否落在 // 行注释里（注释里出现的 HLSL 函数名不参与改写）。"""
    line_start = text.rfind("\n", 0, pos) + 1
    return "//" in text[line_start:pos]


def match_delim(text, i, open_ch, close_ch):
    """text[i] 是 open_ch，返回匹配的 close_ch 下标。"""
    depth = 0
    while i < len(text):
        ch = text[i]
        if ch == open_ch:
            depth += 1
        elif ch == close_ch:
            depth -= 1
            if depth == 0:
                return i
        i += 1
    raise ValueError("括号不匹配")


def split_args(text):
    """按顶层逗号切分实参。"""
    args, depth, cur = [], 0, ""
    for ch in text:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            args.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        args.append(cur.strip())
    return args


def transpose_args(args, rows, cols):
    """HLSL 行主序字面量 -> GLSL 列主序字面量（保持矩阵语义不变）。

    HLSL mul(v, M) 的 result[i] = sum_j v[j] * M[row j][col i]。
    GLSL v * M（M 为 matCxR）的 result[k] = sum_r v[r] * M[col k][row r]。
    两者等价 <=> GLSL M[col i][row j] == HLSL M[row j][col i]，
    即 GLSL 的第 i 列 = HLSL 的第 i 列（rows 个元素）。
    GLSL 按列填充，因此填充顺序是：HLSL 列 0（rows 个）、列 1 ...
    而 HLSL 字面量是行主序（L[j*cols + i] = M[row j][col i]）。
    """
    if len(args) != rows * cols:
        return args
    return [args[j * cols + i] for i in range(cols) for j in range(rows)]


def find_type_token(decl):
    """从一段声明文本里取类型 token（跳过注释与 const/static 等限定符）。"""
    decl = re.sub(r"//[^\n]*", " ", decl)
    decl = re.sub(r"/\*.*?\*/", " ", decl, flags=re.S)
    tokens = [t for t in re.findall(r"[A-Za-z_]\w*", decl) if t not in QUALIFIERS]
    for tok in tokens:
        if tok in TYPES:
            return tok
    return tokens[0] if tokens else None


# ---------------------------------------------------------------- HLSL -> GLSL 代码转换


class Context(object):
    def __init__(self, path):
        self.path = path
        self.textures = []          # 纹理名（含 INPUT / OUTPUT）
        self.samplers = []          # [(name, filter, address)]
        self.claims = {}            # texture -> [sampler, filter, address]（本方言一纹理一采样状态）
        self.claim_order = []       # 纹理首次被声明时的顺序
        self.macro_claims = []      # [(sampler, texture)]，由宏调用点推断，转换后再结算
        self.aliases = {}           # #define NAME MFxxx 形式
        self.sampler_aliases = {}   # #define SMAA_LINEAR_SAMPLER LinearSampler 形式
        self.int_params = []        # int 类型的 //!PARAMETER 名称
        self.all_params = set()     # 全部 //!PARAMETER 名称（uniform）
        self.promoted_consts = set() # 已从全局 const 转为 #define 的标识符
        self.stats = {}

    def hit(self, key, n=1):
        self.stats[key] = self.stats.get(key, 0) + n

    def resolve_sampler(self, sampler):
        return self.sampler_aliases.get(sampler, sampler)

    def sampler_state(self, sampler):
        sampler = self.resolve_sampler(sampler)
        for name, filt, address in self.samplers:
            if name == sampler:
                return filt, address
        return "LINEAR", "CLAMP"

    def claim(self, sampler, texture):
        """给纹理绑定采样状态。

        本方言的采样状态按纹理绑定（不能按调用点选择），因此同一纹理被多个
        HLSL 采样器引用时必须择一：优先 LINEAR——在纹素中心处双线性取样等价于
        最近点取样，而反过来不成立，故 LINEAR 是更保守的选择。
        """
        if texture not in self.textures:
            return
        sampler = self.resolve_sampler(sampler)
        filt, address = self.sampler_state(sampler)
        old = self.claims.get(texture)
        if old is None:
            self.claims[texture] = [sampler, filt, address]
            self.claim_order.append(texture)
        elif old[1] == "POINT" and filt == "LINEAR":
            old[0], old[1], old[2] = sampler, filt, address

    def note_sampler(self, sampler, texture):
        self.claim(sampler, texture)


def strip_fp16(text):
    """丢掉 #ifdef MP_FP16 分支，保留 #else 分支（本引擎只有 float32 路径）。"""
    lines = text.split("\n")
    out = []
    stack = []  # 每层：[是否处于被丢弃的分支, 是否由本工具接管]
    for line in lines:
        stripped = line.strip()
        if re.match(r"#\s*if", stripped):
            cond = re.sub(r"\s+", " ", stripped)
            in_dropped = bool(stack) and stack[-1][0]
            if "MP_FP16" in cond:
                stack.append([True, True])
                continue
            stack.append([in_dropped, False])
            if not in_dropped:
                out.append(line)
            continue
        if re.match(r"#\s*elif\b", stripped):
            in_dropped_parent = len(stack) >= 2 and stack[-2][0]
            if not in_dropped_parent:
                out.append(line)
            continue
        if re.match(r"#\s*else\b", stripped):
            if stack and stack[-1][1]:
                stack[-1][0] = not stack[-1][0]
                continue
            if stack and stack[-1][0]:
                continue
            out.append(line)
            continue
        if re.match(r"#\s*endif\b", stripped):
            if stack:
                managed = stack[-1][1]
                stack.pop()
                in_dropped_parent = any(level[0] for level in stack)
                if managed or in_dropped_parent:
                    continue
            out.append(line)
            continue
        if any(level[0] for level in stack):
            continue
        out.append(line)
    return "\n".join(out)


def expand_aliases(text, ctx):
    """展开形如 #define M4 MF4x4 的纯类型别名。

    必须在矩阵字面量转置之前展开（M4(...) 需要按 MF4x4 的字面量规则处理）。
    """
    def repl(m):
        name, value = m.group(1), m.group(2).strip()
        if re.fullmatch(r"MF\d?(?:x\d)?", value):
            ctx.aliases[name] = value
            ctx.hit("alias")
            return ""
        return m.group(0)

    text = re.sub(r"(?m)^#define\s+([A-Za-z_]\w*)\s+(MF\d?(?:x\d)?)\s*$", repl, text)
    for name, value in ctx.aliases.items():
        text = re.sub(r"\b%s\b" % re.escape(name), value, text)
    return text


def convert_method(ctx, texture, method, args):
    if method in ("SampleLevel", "Sample"):
        sampler = args[0]
        uv = args[1]
        ctx.note_sampler(sampler, texture)
        ctx.hit("sample")
        if method == "Sample":
            return "textureLod(%s, %s, 0.0)" % (texture, uv)
        lod = args[2] if len(args) > 2 else "0"
        if len(args) >= 4:
            offset = args[3].strip()
            lod_expr = "0.0" if lod.strip() in ("0", "0.0", "0.0f", "0.0F") else ("float(%s)" % lod)
            return "textureLodOffset(%s, %s, %s, ivec2(%s))" % (texture, uv, lod_expr, offset)
        if lod.strip() in ("0", "0.0", "0.0f", "0.0F"):
            return "textureLod(%s, %s, 0.0)" % (texture, uv)
        return "textureLod(%s, %s, float(%s))" % (texture, uv, lod)
    if method == "Load":
        coord = args[0]
        ctx.hit("load")
        m = re.match(r"^\s*(?:int|uint|float)([234])\s*\(", coord)
        if m:
            open_idx = coord.index("(", m.start())
            close_idx = match_delim(coord, open_idx, "(", ")")
            comps = split_args(coord[open_idx + 1:close_idx])
            if len(comps) >= 3:
                xy = "ivec2(%s, %s)" % (comps[0], comps[1])
            elif len(comps) == 2 and m.group(1) == "2":
                xy = "ivec2(%s, %s)" % (comps[0], comps[1])
            else:
                xy = "ivec2(%s)" % comps[0]
        else:
            xy = "ivec2(%s)" % coord
        return "texelFetch(%s, clamp(%s, ivec2(0), textureSize(%s, 0) - 1), 0)" % (
            texture, xy, texture)
    ctx.note_sampler(args[0], texture)
    ctx.hit("gather")
    suffix = {
        "GatherRed": "Red",
        "GatherGreen": "Green",
        "GatherBlue": "Blue",
        "GatherAlpha": "Alpha",
        "Gather": "",
    }[method]
    return "mpGather%s(%s, %s)" % (suffix, texture, args[1])


def rewrite_methods(text, ctx):
    out, pos = [], 0
    while True:
        m = METHOD_RE.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if in_comment(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        texture, method = m.group(1), m.group(2)
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "(", ")")
        args = split_args(text[open_idx + 1:close_idx])
        out.append(text[pos:m.start()])
        out.append(convert_method(ctx, texture, method, args))
        pos = close_idx + 1
    return "".join(out)


SCALAR_EXPR_RE = re.compile(r"^[-+\d\s.\*/\(\)eE]+$")
DECL_LINE_RE = re.compile(r"^(\s*)((?:(?:const|static|highp|lowp)\s+)*)([A-Za-z_]\w*)(\s+)(.+)$")


def convert_scalar_inits(text, ctx):
    """HLSL 允许标量初始化向量/矩阵（广播），GLSL 不允许：vec4 x = 0.0 -> vec4 x = vec4(0.0)。"""
    lines = []
    vec_or_mat_re = re.compile(
        r"^(?:MF[234](?:x[234])?|float[234]|int[234]|uint[234]|[iu]?vec[234]|mat[234](?:x[234])?)$"
    )
    for line in text.split("\n"):
        m = DECL_LINE_RE.match(line)
        if not m:
            lines.append(line)
            continue
        indent, quals, type_tok, space, rest = m.groups()
        if not vec_or_mat_re.match(type_tok):
            lines.append(line)
            continue
        declarators = split_args(rest.rstrip(";"))
        changed = False
        out = []
        for decl in declarators:
            mm = re.match(r"^(\w+)(\s*=\s*)(.+)$", decl.strip())
            if mm:
                init = mm.group(3).strip()
                if SCALAR_EXPR_RE.match(init) and init and not init.isidentifier():
                    decl = "%s%s%s(%s)" % (mm.group(1), mm.group(2), type_tok, init)
                    changed = True
            out.append(decl)
        if changed:
            ctx.hit("scalar_init")
            lines.append("%s%s%s%s%s;" % (indent, quals, type_tok, space, ", ".join(out)))
        else:
            lines.append(line)
    return "\n".join(lines)


def _format_uint_elems(args, type_tok):
    if type_tok != "uint":
        return ", ".join(args)
    out = []
    for a in args:
        s = a.strip()
        if re.fullmatch(r"\d+", s):
            out.append(s + "u")
        else:
            out.append(s)
    return ", ".join(out)


def convert_brace_inits(text, ctx):
    """T x = { a, b }; -> T x = T(a, b); 支持 1D 与 2D 数组构造器。"""
    out, pos = [], 0
    pattern = re.compile(r"=\s*\{")
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if in_comment(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        stmt_start = max(text.rfind(";", 0, m.start()),
                         text.rfind("{", 0, m.start()),
                         text.rfind("}", 0, m.start()))
        decl = text[stmt_start + 1:m.start()]
        decl_clean = re.sub(r"//[^\n]*", "", decl)
        decl_clean = re.sub(r"/\*.*?\*/", "", decl_clean, flags=re.S)
        type_tok = find_type_token(decl_clean)
        arr_dims = re.findall(r"\[\s*([^\]]*)\s*\]", decl_clean)
        if type_tok not in TYPES:
            line_start = text.rfind("\n", 0, m.start()) + 1
            alt_decl = re.sub(r"//[^\n]*", "", text[line_start:m.start()])
            alt = find_type_token(alt_decl)
            type_tok = alt if alt in TYPES else type_tok
        close_idx = match_delim(text, m.end() - 1, "{", "}")
        args = split_args(text[m.end():close_idx])
        out.append(text[pos:m.start()])
        if len(arr_dims) >= 2:
            d0 = arr_dims[0].strip() or str(len(args))
            d1 = arr_dims[1].strip()
            inner_ctors = []
            for item in args:
                s = item.strip()
                if s.startswith("{") and s.endswith("}"):
                    sub = split_args(s[1:-1])
                    dim_sub = d1 or str(len(sub))
                    inner_ctors.append("%s[%s](%s)" % (type_tok, dim_sub, _format_uint_elems(sub, type_tok)))
                else:
                    inner_ctors.append(s)
            out.append("= %s[%s][%s](%s)" % (type_tok, d0, d1 or "0", ", ".join(inner_ctors)))
        elif len(arr_dims) == 1:
            dim = arr_dims[0].strip() or str(len(args))
            out.append("= %s[%s](%s)" % (type_tok, dim, _format_uint_elems(args, type_tok)))
        else:
            out.append("= %s(%s)" % (type_tok, _format_uint_elems(args, type_tok)))
        ctx.hit("brace_init")
        pos = close_idx + 1
    return "".join(out)


def rewrite_matrix_ctors(text, ctx, preserve_fp16=False):
    """MFRxC(literals) / floatRxC(literals) -> matCxR / MP_MATCxR(转置后的字面量)。"""
    out, pos = [], 0
    pattern = re.compile(r"\b(MF|float)(\d)x(\d)\s*\(")
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if in_comment(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        prefix, rows, cols = m.group(1), int(m.group(2)), int(m.group(3))
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "(", ")")
        args = split_args(text[open_idx + 1:close_idx])
        args = transpose_args(args, rows, cols)
        out.append(text[pos:m.start()])
        mat_name = ("MP_MAT%dx%d" if (preserve_fp16 and prefix == "MF") else "mat%dx%d") % (cols, rows)
        out.append("%s(%s)" % (mat_name, ", ".join(args)))
        ctx.hit("matrix")
        pos = close_idx + 1
    return "".join(out)


def rewrite_named_call(text, name, handler, ctx, stat):
    """把 name(args) 交给 handler(args) 重写。"""
    out, pos = [], 0
    pattern = re.compile(r"\b%s\s*\(" % name)
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "(", ")")
        args = split_args(text[open_idx + 1:close_idx])
        if in_comment(text, m.start()) or not args:
            out.append(text[pos:close_idx + 1])
            pos = close_idx + 1
            continue
        out.append(text[pos:m.start()])
        out.append(handler(args))
        ctx.hit(stat)
        pos = close_idx + 1
    return "".join(out)


CAST_RE = re.compile(
    r"\(\s*(float|int|uint|bool|float[234]|int[234]|uint[234]|vec[234]|ivec[234]|uvec[234])\s*\)\s*"
)


def parse_operand(text, i):
    """从 i 开始吃一个 C 风格一元/初等表达式，返回其结束位置。"""
    while i < len(text) and text[i] in "+-!":
        if text[i] == "-" and i + 1 < len(text) and text[i + 1] == "-":
            return i + 1
        i += 1
    if i >= len(text):
        return i
    if text[i] == "(":
        return match_delim(text, i, "(", ")") + 1
    if text[i].isdigit() or text[i] == ".":
        m = re.match(r"[0-9][0-9.eE+-]*|\.[0-9][0-9eE+-]*", text[i:])
        return i + (m.end() if m else 1)
    m = re.match(r"[A-Za-z_]\w*", text[i:])
    if not m:
        return i + 1
    i += m.end()
    while i < len(text):
        if text[i] == "." and re.match(r"\.[A-Za-z_]", text[i:]):
            i += 1
            m = re.match(r"[A-Za-z_]\w*", text[i:])
            i += m.end()
        elif text[i] in "([":
            i = match_delim(text, i, text[i], ")" if text[i] == "(" else "]") + 1
        else:
            break
    return i


def convert_casts(text, ctx):
    """(float)x -> float(x)：C 风格强制转换，需连被转换的操作数一起括起来。"""
    out, pos = [], 0
    while True:
        m = CAST_RE.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if in_comment(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        end = parse_operand(text, m.end())
        operand = text[m.end():end]
        out.append(text[pos:m.start()])
        out.append("%s(%s)" % (m.group(1), operand))
        ctx.hit("cast")
        pos = end
    return "".join(out)


def convert_texture_writes(text, ctx):
    """TEX[expr] = value; -> mpStore(TEX, ivec2(expr), value);（支持行内花括号后语句）。"""
    out, pos = [], 0
    pattern = re.compile(r"(?:^|[;{])[ \t]*([A-Za-z_]\w*)\s*\[", re.M)
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        tex_start = m.start(1)
        if m.group(1) not in ctx.textures or in_comment(text, tex_start):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "[", "]")
        index = text[open_idx + 1:close_idx]
        rest = text[close_idx + 1:]
        m2 = re.match(r"\s*=\s*(?!=)", rest)
        if not m2:
            out.append(text[pos:close_idx + 1])
            pos = close_idx + 1
            continue
        value_start = close_idx + 1 + m2.end()
        semi = text.find(";", value_start)
        if semi < 0:
            raise ValueError("纹理写入缺少分号: %r" % text[tex_start:tex_start + 80])
        value = text[value_start:semi]
        out.append(text[pos:tex_start])
        out.append("mpStore(%s, ivec2(%s), %s);" % (m.group(1), index, value))
        ctx.hit("store")
        pos = semi + 1
    return "".join(out)


def promote_nonconst_globals(text, ctx):
    """GLSL 4.30 不允许全局 const 由 uniform/函数调用初始化，将其提升为 #define 宏。"""
    lines = text.split("\n")
    out = []
    depth = 0
    global_const_re = re.compile(
        r"^(\s*)const\s+(?:float|int|uint|bool|MF|[iu]?vec[234]|float[234]|int[234]|uint[234]|mat[234](?:x[234])?)\s+([A-Za-z_]\w*)\s*=\s*(.+?)\s*;\s*$"
    )
    dynamic_re = re.compile(r"\b(?:GetInputSize|GetInputPt|GetOutputSize|GetOutputPt|GetScale)\s*\(")
    for line in lines:
        code_part = line.split("//", 1)[0]
        if depth == 0 and not line.lstrip().startswith("#"):
            m = global_const_re.match(code_part)
            if m:
                indent, name, expr = m.groups()
                refs_dynamic = bool(dynamic_re.search(expr))
                refs_param = any(re.search(r"\b%s\b" % re.escape(p), expr) for p in ctx.all_params)
                refs_promoted = any(re.search(r"\b%s\b" % re.escape(c), expr) for c in ctx.promoted_consts)
                if refs_dynamic or refs_param or refs_promoted:
                    # 若前文存在同名函数式 #define name(...)，重命名为 _mp_name(...) 避免 GLSL 报重定义
                    fn_macro_re = re.compile(r"^(\s*#\s*define\s+)%s(\s*\()" % re.escape(name))
                    for prev_idx in range(len(out)):
                        if fn_macro_re.match(out[prev_idx]):
                            out[prev_idx] = fn_macro_re.sub(r"\1_mp_%s\2" % name, out[prev_idx], count=1)
                            expr = re.sub(r"\b%s\s*\(" % re.escape(name), "_mp_%s(" % name, expr)
                    ctx.promoted_consts.add(name)
                    ctx.hit("const_macro")
                    out.append("%s#define %s (%s)" % (indent, name, expr))
                    continue
        depth += code_part.count("{") - code_part.count("}")
        out.append(line)
    return "\n".join(out)


def _split_top_cmp(expr, op):
    """在括号深度 0 处查找比较运算符 op（== 或 !=）；若顶层含 && / || 则放弃。"""
    depth = 0
    found = -1
    i = 0
    while i < len(expr):
        ch = expr[i]
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        elif depth == 0:
            if expr.startswith("&&", i) or expr.startswith("||", i):
                return None
            if expr.startswith(op, i):
                if found >= 0:
                    return None
                found = i
                i += len(op)
                continue
        i += 1
    if found < 0:
        return None
    return expr[:found].strip(), expr[found + len(op):].strip()


def rewrite_vec_cmp_bool(text):
    """HLSL 向量 == / != 返回 boolN（配合 all/any），GLSL 向量 == / != 直接返回标量 bool。"""
    out, pos = [], 0
    pattern = re.compile(r"\b(all|any)\s*\(")
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if in_comment(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "(", ")")
        inner = text[open_idx + 1:close_idx].strip()
        fn = m.group(1)
        replacement = None
        if fn == "all":
            pair = _split_top_cmp(inner, "==")
            if pair:
                replacement = "((%s) == (%s))" % pair
        else:
            stripped = inner
            if stripped.startswith("!"):
                rest = stripped[1:].strip()
                if rest.startswith("(") and match_delim(rest, 0, "(", ")") == len(rest) - 1:
                    pair = _split_top_cmp(rest[1:-1].strip(), "==")
                    if pair:
                        replacement = "((%s) != (%s))" % pair
            if replacement is None:
                pair = _split_top_cmp(inner, "!=")
                if pair:
                    replacement = "((%s) != (%s))" % pair
        if replacement is not None:
            out.append(text[pos:m.start()])
            out.append(replacement)
        else:
            out.append(text[pos:close_idx + 1])
        pos = close_idx + 1
    return "".join(out)


def is_fp16_nn_effect(name, info):
    """仅对在 Mesa Iris 下实测更快且通过验证的神经网络效果启用 //!CAPABILITY FP16（Anime4K CReLU 通道保留 FP32 SIMD16 以免 16-bit 降格溢出）。"""
    if not info.get("fp16"):
        return False
    return (
        name.startswith("CuNNy2/")
        or name.startswith("FSRCNNX/")
        or name in ("ACNet", "Ani4Kv2_ArtCNN_C4F32_i2", "k7_modernAnime_FHD_x2")
    )


def apply_fp16_glsl_compatibility(text):
    """确保 MF* 代码在 glslangValidator (GL_EXT_shader_explicit_arithmetic_types_float16) 下严格合法。"""
    # 1. float32 纹理采样/gather 直接赋给 MF3/MF4 时显式转 MF3(...)/MF4(...)；顺手把残留 (MF4)expr 转 MF4(expr)
    cast_pat = re.compile(r"\(\s*(MF[1234]?)\s*\)\s*((?:mpGather\w*|textureLod)\s*\()")
    while True:
        m = cast_pat.search(text)
        if not m:
            break
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "(", ")")
        inner_call = text[m.start(2):close_idx + 1]
        text = text[:m.start()] + "%s(%s)" % (m.group(1), inner_call) + text[close_idx + 1:]

    text = re.sub(
        r"(?m)^(\s*(?:const\s+)?)(MF[34])\s+([A-Za-z_]\w*)\s*=\s*(?!\2\s*\()((?:textureLod|mpGather\w*|shPixels\w*|O)\b[^;]*);\s*$",
        lambda m: "%s%s %s = %s(%s);" % (m.group(1), m.group(2), m.group(3), m.group(2), m.group(4)),
        text,
    )
    text = re.sub(
        r"(?m)^(\s*)([A-Za-z_]\w*(?:\s*\[[^\]]+\])+)\s*=\s*(?!MF[34]\s*\()((?:textureLod|mpGather\w*|O)\b[^;]*);\s*$",
        lambda m: "%s%s = MF4(%s);" % (m.group(1), m.group(2), m.group(3)),
        text,
    )
    # 2. CuNNy 常见的 #define L0(x, y) O(INPUT, x, y).rgb / vec4(O(T0, x, y)) -> MF3(...)/MF4(...)
    text = re.sub(
        r"(?m)^(#\s*define\s+L\d+\s*\([^)]*\)\s+)vec([34])(\(.+\))\s*$",
        r"\1MF\2\3",
        text,
    )
    text = re.sub(
        r"(?m)^(#\s*define\s+L\d+\s*\([^)]*\)\s+)(O\([^)]+\)\.rgb)\s*$",
        r"\1MF3(\2)",
        text,
    )
    text = re.sub(
        r"(?m)^(#\s*define\s+L\d+\s*\([^)]*\)\s+)(O\([^)]+\))\s*$",
        r"\1MF4(\2)",
        text,
    )
    # 3. result += textureLod(...).rgb; -> MF3(...); target += textureLod(...); -> MF4(...)
    text = re.sub(
        r"(\+=)\s*(textureLod\([^;]+?\.rgb)\s*;",
        r"\1 MF3(\2);",
        text,
    )
    text = re.sub(
        r"(\+=)\s*(textureLod\([^;]+?\))\s*;",
        r"\1 MF4(\2);",
        text,
    )
    # 3b. (rgb2uv|RY) * (textureLod(...).rgb) -> wrap MF3(...); float3(clamp(...), originUV) -> MF3(...)
    text = re.sub(
        r"(\((?:rgb2uv|RY)\s*\)\s*\*\s*\()((?!MF3\()textureLod\([^;]+?\.rgb)\)",
        r"\1MF3(\2))",
        text,
    )
    text = re.sub(
        r"\bfloat3\((clamp\([^;]+?\)),\s*(originUV)\)",
        r"MF3(\1, \2)",
        text,
    )
    # 4. max(x, 0) / min(x, 0) 与 0/0.0 字面量适配 float16_t（跳过整数下标/坐标表达式）
    def repl_zero_minmax(m):
        fn, arg, zero = m.group(1), m.group(2).strip(), m.group(3)
        base_arg = re.sub(r"\[[^\]]*\]", "", arg)
        if re.search(r"\b(?:int|uint|ivec|uvec|gxy|destPos|pos|idx)\b", base_arg):
            return m.group(0)
        return "%s(%s, MF(0.0))" % (fn, arg)

    text = re.sub(r"\b(max|min)\s*\(\s*([^,()]+(?:\([^()]*\)[^,()]*)?)\s*,\s*(0(?:\.0)?)\s*\)", repl_zero_minmax, text)
    # 4b. MulAdd(..., 0.0) 标量累加器 0.0 -> MF(0.0)
    text = re.sub(r"(\bMulAdd\([^;]+?),\s*0(?:\.0)?(\s*\)\s*;)", r"\1, MF(0.0)\2", text)
    # 4c. MF[...] 数组构造器内的数值字面量包一层 MF(...)
    def repl_mf_array(m):
        items = re.sub(
            r"(?<![A-Za-z0-9_.eE+-])(-?(?:\d+\.\d*|\.\d+|\d+)(?:[eE][+-]?\d+)?)(?![A-Za-z0-9_])",
            r"MF(\1)",
            m.group(2),
        )
        return "MF[%s](%s)" % (m.group(1), items)

    text = re.sub(r"\bMF\[([^\]]+)\]\(([^()]+)\)", repl_mf_array, text)
    # 5. mpStore(..., vec4/MF4(<expr>, 1)) -> MF4(<expr>, MF(1.0))
    text = re.sub(
        r"\bmpStore\s*\(([^,]+),\s*(ivec2\([^)]+\)),\s*(?:vec4|MF4)\(\s*(result|target\d+)\s*,\s*1(?:\.0)?\s*\)\)",
        r"mpStore(\1, \2, MF4(\3, MF(1.0)))",
        text,
    )
    text = re.sub(
        r"(\bmpStore\s*\([^;]+?,\s*MF4\s*\([^;]+?),\s*1(?:\.0)?(\s*\)\s*\)\s*;)",
        r"\1, MF(1.0)\2",
        text,
    )
    # 6. clamp(x, 0.0, 1.0) on MF*
    text = re.sub(
        r"\bclamp\s*\(\s*((?:result\d*|target\d+|r\d+)(?:\.[xyzw]+)?)\s*,\s*0(?:\.0)?\s*,\s*1(?:\.0)?\s*\)",
        r"clamp(\1, MF(0.0), MF(1.0))",
        text,
    )
    text = re.sub(
        r"(MF\s+\w+\s*=\s*clamp\s*\([^;]+?),\s*0(?:\.0)?\s*,\s*1(?:\.0)?(\s*\)\s*;)",
        r"\1, MF(0.0), MF(1.0)\2",
        text,
    )
    text = re.sub(
        r"\bclamp\s*\(\s*(yuv\.r\s*\+\s*r\d+\.[xyzw]+)\s*,\s*0(?:\.0)?\s*,\s*1(?:\.0)?\s*\)",
        r"clamp(\1, MF(0.0), MF(1.0))",
        text,
    )
    return text


def _parse_muladd_stmt(line):
    """解析 'target = MulAdd(arg0, matExpr, target);'，返回 (indent, dst, arg0, full_line) 或 None。"""
    m = re.match(r"^(\s*)([A-Za-z_]\w*)\s*=\s*MulAdd\s*\(", line)
    if not m:
        return None
    open_idx = m.end() - 1
    try:
        close_idx = match_delim(line, open_idx, "(", ")")
    except ValueError:
        return None
    if line[close_idx + 1:].strip() != ";":
        return None
    args = split_args(line[open_idx + 1:close_idx])
    if len(args) != 3 or args[2].strip() != m.group(2):
        return None
    return m.group(1), m.group(2), args[0].strip(), line.strip()


def optimize_anime4k_conv_pass(body, ctx):
    """Stage 1 寄存器活跃期切分：把 Anime4K 先全量采 18~36 个纹理再逐 target 累加拆成 2-tap 作用域融合块。"""
    if "MulAdd(" not in body:
        return body
    lines = body.split("\n")
    entry_idx = -1
    for i, ln in enumerate(lines):
        if re.match(r"^\s*void\s+Pass\d+\s*\(", ln):
            entry_idx = i
            break
    if entry_idx < 0:
        return body

    # 若函数体内存在循环或除开头越界 return 以外的控制流，跳过该 pass。
    body_lines = lines[entry_idx:]
    saw_return_guard = False
    for ln in body_lines[1:]:
        s = ln.strip()
        if not s or s.startswith("//"):
            continue
        if re.search(r"\b(?:for|while|do|switch)\b", s):
            return body
        if re.search(r"\bif\b", s):
            if saw_return_guard:
                return body
            saw_return_guard = True

    load_re = re.compile(r"^(\s*)(MF4|vec4)\s+([A-Za-z_]\w*)\s*=\s*(.+?textureLod\(.+)\s*;\s*$")
    neg_re = re.compile(r"^(\s*)(MF4|vec4)\s+(n([A-Za-z_]\w*))\s*=\s*(max\(\s*-\s*([A-Za-z_]\w*)\s*,.*\))\s*;\s*$")
    pos_re = re.compile(r"^(\s*)([A-Za-z_]\w*)\s*=\s*(max\(\s*([A-Za-z_]\w*)\s*,.*\))\s*;\s*$")
    target_re = re.compile(r"^(\s*)(MF[234]|vec[234])\s+([A-Za-z_]\w*)\s*=\s*(.+?)\s*;\s*$")

    tap_order = []
    tap_loads = {}       # var -> (ty, rhs)
    tap_neg = {}         # base_var -> (neg_var, ty, expr)
    neg_to_base = {}     # neg_var -> base_var
    tap_pos = {}         # base_var -> expr
    tap_indent = "    "

    target_order = []
    target_inits = {}    # target_var -> init_line
    muladds_by_tap = {}  # base_var -> [stmt, ...]
    first_load_idx = -1
    last_consumed_idx = -1
    unmatched_mid = []
    post_lines = []

    def resolve_tap_base(arg_expr):
        if arg_expr in tap_loads:
            return arg_expr
        if arg_expr in neg_to_base:
            return neg_to_base[arg_expr]
        mm = re.match(r"^max\(\s*(-?\s*)([A-Za-z_]\w*)\s*,\s*(?:MF\(0\.0\)|0(?:\.0)?)\s*\)$", arg_expr)
        if mm and mm.group(2) in tap_loads:
            return mm.group(2)
        return None

    for i in range(entry_idx + 1, len(lines)):
        ln = lines[i]
        s = ln.strip()
        if not s or s.startswith("//"):
            continue
        m_load = load_re.match(ln)
        if m_load and m_load.group(3) not in tap_loads:
            if first_load_idx < 0:
                first_load_idx = i
                tap_indent = m_load.group(1)
            v = m_load.group(3)
            tap_order.append(v)
            tap_loads[v] = (m_load.group(2), m_load.group(4))
            muladds_by_tap[v] = []
            last_consumed_idx = i
            continue
        m_neg = neg_re.match(ln)
        if m_neg and m_neg.group(4) == m_neg.group(6) and m_neg.group(4) in tap_loads:
            base = m_neg.group(4)
            tap_neg[base] = (m_neg.group(3), m_neg.group(2), m_neg.group(5))
            neg_to_base[m_neg.group(3)] = base
            last_consumed_idx = i
            continue
        m_pos = pos_re.match(ln)
        if m_pos and m_pos.group(2) == m_pos.group(4) and m_pos.group(2) in tap_loads:
            tap_pos[m_pos.group(2)] = m_pos.group(3)
            last_consumed_idx = i
            continue
        ma = _parse_muladd_stmt(ln)
        if ma and ma[1] in target_inits:
            _ind, dst, arg0, stmt = ma
            base = resolve_tap_base(arg0)
            if base is not None:
                muladds_by_tap[base].append(stmt)
                last_consumed_idx = i
                continue
            unmatched_mid.append((i, ln))
            continue
        m_tgt = target_re.match(ln)
        if m_tgt and first_load_idx >= 0 and m_tgt.group(3) not in tap_loads and m_tgt.group(3) not in neg_to_base:
            tgt_ty, tname, tgt_rhs = m_tgt.group(2), m_tgt.group(3), m_tgt.group(4)
            known_syms = list(tap_loads) + list(neg_to_base) + target_order
            if tgt_rhs.startswith("MulAdd"):
                m_open = re.match(r"^MulAdd\s*\(", tgt_rhs)
                if m_open:
                    try:
                        c_idx = match_delim(tgt_rhs, m_open.end() - 1, "(", ")")
                        m_args = split_args(tgt_rhs[m_open.end():c_idx])
                    except ValueError:
                        c_idx = -1
                        m_args = []
                    if c_idx == len(tgt_rhs) - 1 and len(m_args) == 3:
                        a0, mat_expr, init_expr = [x.strip() for x in m_args]
                        base = resolve_tap_base(a0)
                        if base is not None and not any(re.search(r"\b%s\b" % re.escape(x), init_expr) for x in known_syms):
                            init_rhs = init_expr if init_expr.startswith(tgt_ty + "(") else "%s(%s)" % (tgt_ty, init_expr)
                            target_order.append(tname)
                            target_inits[tname] = "%s%s %s = %s;" % (tap_indent, tgt_ty, tname, init_rhs)
                            muladds_by_tap[base].append("%s = MulAdd(%s, %s, %s);" % (tname, a0, mat_expr, tname))
                            last_consumed_idx = i
                            continue
            if any(re.search(r"\b%s\b" % re.escape(x), tgt_rhs) for x in known_syms):
                return body
            target_order.append(tname)
            target_inits[tname] = tap_indent + s
            last_consumed_idx = i
            continue
        if first_load_idx >= 0:
            unmatched_mid.append((i, ln))

    if len(tap_order) < 6 or not target_order:
        return body
    if sum(len(v) for v in muladds_by_tap.values()) < 6:
        return body

    # 确保所有 unmatched_mid 语句只出现在卷积结尾（如 target3 残差 + mpStore + }），且不再引用已局限化的 tap 变量。
    all_tap_syms = set(tap_loads.keys()) | set(neg_to_base.keys())
    for idx, ln in unmatched_mid:
        code = ln.split("//", 1)[0]
        if any(re.search(r"\b%s\b" % re.escape(sym), code) for sym in all_tap_syms):
            return body
        post_lines.append(ln)

    out_lines = lines[:first_load_idx]
    for tname in target_order:
        out_lines.append(target_inits[tname])
    out_lines.append("")

    # 每批同时发射 2 个 tap 加载，并包在互斥的常真 uniform 基本块栅栏中：
    # 防止 Mesa NIR/Iris 调度器把 18 组 textureLod + CReLU 上提到块顶引发寄存器溢出（维持 SIMD16 + 0 spills）。
    block_seq = 0
    for idx in range(0, len(tap_order), 2):
        batch = tap_order[idx:idx + 2]
        out_lines.append("%sif (GetInputSize().x != %du) {" % (tap_indent, 0x7FFF0000 + block_seq))
        block_seq += 1
        inner = tap_indent + "    "
        for v in batch:
            ty, rhs = tap_loads[v]
            out_lines.append("%s%s %s = %s;" % (inner, ty, v, rhs))
        for v in batch:
            if v in tap_neg:
                nv, nty, nexpr = tap_neg[v]
                out_lines.append("%s%s %s = %s;" % (inner, nty, nv, nexpr))
            if v in tap_pos:
                out_lines.append("%s%s = %s;" % (inner, v, tap_pos[v]))
            for stmt in muladds_by_tap[v]:
                out_lines.append(inner + stmt)
        out_lines.append(tap_indent + "}")
    out_lines.extend(post_lines)
    ctx.hit("opt_a4k_taps")
    return "\n".join(out_lines)


def optimize_cunny_conv_pass(body, ctx):
    """Stage 1 寄存器活跃期切分：把 CuNNy2 18 个预加载 vec4/MF4 拆成 2-tap 作用域加载+累加块。"""
    if "MulAdd(" not in body:
        return body
    lines = body.split("\n")
    decl_idx = -1
    tap_type = None
    tap_vars = set()
    decl_indent = "    "
    decl_re = re.compile(r"^(\s*)(MF[34]|vec[34])\s+([A-Za-z_]\w*(?:\s*,\s*[A-Za-z_]\w*){3,})\s*;\s*$")
    for i, ln in enumerate(lines):
        m = decl_re.match(ln)
        if m:
            vars_list = [x.strip() for x in m.group(3).split(",")]
            if all(re.match(r"^s\d+_\d+_\d+$", v) for v in vars_list):
                decl_idx = i
                decl_indent = m.group(1)
                tap_type = m.group(2)
                tap_vars = set(vars_list)
                break
    if decl_idx < 0:
        return body

    # 找到前导非 tap 变量名，确认其它语句没有直接引用 tap_vars。
    load_assign_re = re.compile(r"^(\s*)([A-Za-z_]\w*)\s*=\s*(.+?)\s*;\s*$")

    # 切分每个 '=' 赋值句（CuNNy 的 preload 常是一行 3 条：s0_0_0 = L0(...); s0_0_1 = ...;）
    new_lines = lines[:decl_idx]
    pending_loads = []       # [(var, rhs)]
    pending_load_set = set()
    mul_groups = {}          # var -> [stmt]
    collecting_muls = False

    def flush_batch():
        nonlocal pending_loads, pending_load_set, mul_groups, collecting_muls
        if not pending_loads:
            return
        for k in range(0, len(pending_loads), 2):
            pair = pending_loads[k:k + 2]
            new_lines.append(decl_indent + "{")
            inner = decl_indent + "    "
            for v, rhs in pair:
                new_lines.append("%s%s %s = %s;" % (inner, tap_type, v, rhs))
            for v, _rhs in pair:
                for stmt in mul_groups.get(v, ()):
                    new_lines.append(inner + stmt)
            new_lines.append(decl_indent + "}")
        pending_loads = []
        pending_load_set = set()
        mul_groups = {}
        collecting_muls = False

    for ln in lines[decl_idx + 1:]:
        s = ln.strip()
        if not s:
            continue
        # 检查是否是多条 tap preload 写在一行
        if "MulAdd(" not in s and any(re.match(r"^%s\s*=" % re.escape(v), s) for v in tap_vars):
            stmts = [part.strip() for part in s.split(";") if part.strip()]
            parsed_all = []
            ok = True
            for part in stmts:
                mm = load_assign_re.match(part + ";")
                if mm and mm.group(2) in tap_vars:
                    parsed_all.append((mm.group(2), mm.group(3)))
                else:
                    ok = False
                    break
            if ok and parsed_all:
                if collecting_muls:
                    flush_batch()
                for v, rhs in parsed_all:
                    pending_loads.append((v, rhs))
                    pending_load_set.add(v)
                    mul_groups.setdefault(v, [])
                continue

        ma = _parse_muladd_stmt(ln)
        if ma and ma[2] in pending_load_set:
            collecting_muls = True
            mul_groups[ma[2]].append(ma[3])
            continue

        # 遇到其它语句前先冲刷积攒的 tap 组，并确保该语句不引用 tap_vars。
        flush_batch()
        code = ln.split("//", 1)[0]
        if any(re.search(r"\b%s\b" % re.escape(v), code) for v in tap_vars):
            return body
        new_lines.append(ln)

    flush_batch()
    ctx.hit("opt_cunny_taps")
    return "\n".join(new_lines)


def convert_code(text, ctx, preserve_fp16=False):
    text = strip_fp16(text)
    text = re.sub(r"#\s*pragma\s+warning[^\n]*", "", text)
    text = re.sub(r"\[\s*(unroll|loop|branch|fastopt|flatten)\s*\]", "", text)
    # NIS_Scaler.hlsli 宏适配到本方言的 sampler2D / mpStore
    text = re.sub(r"(?m)^#define\s+NVTEX_LOAD\(x,\s*pos\)\s+x\[pos\]\s*$",
                  "#define NVTEX_LOAD(x, pos) texelFetch(x, clamp(ivec2(pos), ivec2(0), textureSize(x, 0) - 1), 0)",
                  text)
    text = re.sub(r"(?m)^#define\s+NVTEX_STORE\(x,\s*pos,\s*v\)\s+x\[pos\]\s*=\s*v\s*$",
                  "#define NVTEX_STORE(x, pos, v) mpStore(x, ivec2(pos), v)",
                  text)
    text = re.sub(
        r"(?m)^\s*(?:static\s+)?(?:const\s+)?float4\s+SMAA_RT_METRICS\s*=\s*\{\s*GetInputPt\(\)\s*,\s*GetInputSize\(\)\s*\}\s*;",
        "#define SMAA_RT_METRICS vec4(GetInputPt(), vec2(GetInputSize()))",
        text,
    )
    # 去掉 RAVU_3x_R*_RGB 里的 HLSL outerProduct 手写填充（GLSL 4.30 原生提供 outerProduct(vec3, vec4) -> mat4x3）
    text = re.sub(
        r"(?m)^.*outerProduct\s*\([^)]*\)\s*\{[^\n]*mul\s*\([^\n]*\}\s*$",
        "",
        text,
    )
    text = re.sub(r"\bgroupshared\b", "shared", text)
    text = re.sub(r"\bGroupMemoryBarrierWithGroupSync\s*\(\s*\)", "barrier()", text)
    text = re.sub(r"\bAllMemoryBarrierWithGroupSync\s*\(\s*\)", "memoryBarrier(); barrier()", text)
    text = re.sub(r"\bstatic\s+(?=const\b)", "", text)
    text = re.sub(r"\bstatic\s+", "", text)
    text = re.sub(r"\bTexture2D\s*(?:<[^>]+>)?", "sampler2D", text)
    text = re.sub(r"\bSamplerState\b", "int", text)
    text = expand_aliases(text, ctx)
    for _ in range(4):
        new = rewrite_methods(text, ctx)
        if new == text:
            break
        text = new
    text = convert_brace_inits(text, ctx)
    text = rewrite_matrix_ctors(text, ctx, preserve_fp16=preserve_fp16)
    # 残余矩阵类型（非字面量构造，例如函数参数类型）
    if preserve_fp16:
        text = MATRIX_RE.sub(
            lambda m: ("MP_MAT%sx%s" if m.group(0).startswith("MF") else "mat%sx%s")
            % (m.group(2), m.group(1)),
            text,
        )
    else:
        text = MATRIX_RE.sub(lambda m: "mat%sx%s" % (m.group(2), m.group(1)), text)
    text = convert_scalar_inits(text, ctx)
    if preserve_fp16:
        text = re.sub(r"\bMF1\b", "MF", text)
    else:
        text = re.sub(r"\bMF1\b", "float", text)
        text = re.sub(r"\bMF([234])\b", lambda m: "vec" + m.group(1), text)
        text = re.sub(r"\bMF\b", "float", text)
    text = re.sub(r"\bbool([234])\b", lambda m: "bvec" + m.group(1), text)
    text = re.sub(r"(\d(?:\.\d*)?(?:[eE][+-]?\d+)?)[fF]\b", r"\1", text)
    text = re.sub(r"\bhalf\b", "MF" if preserve_fp16 else "float", text)
    text = re.sub(r"\bmin16float\b", "MF" if preserve_fp16 else "float", text)
    # filter 在 GLSL 中是保留关键字（CRT_Geom 使用作局部变量名）
    text = re.sub(r"\bfilter\b", "mp_filter", text)
    # int2 x = GetInputSize() -> int2 x = ivec2(GetInputSize())
    text = re.sub(
        r"\b((?:int2|ivec2)\s+[A-Za-z_]\w*\s*=\s*)(Get(?:Input|Output)Size\s*\(\s*\))",
        r"\1ivec2(\2)",
        text,
    )
    # SMAA Pass 2 第五个参数为 vec4 subsampleIndices，原 HLSL 传了标量 0
    text = re.sub(
        r"\bSMAABlendingWeightCalculationPS\s*\(([^,]+),([^,]+),([^,]+),([^,]+),\s*0\s*\)",
        r"SMAABlendingWeightCalculationPS(\1,\2,\3,\4, vec4(0.0))",
        text,
    )
    # int 开关参数不能直接作 GLSL if 条件
    for iparam in ctx.int_params:
        text = re.sub(r"\bif\s*\(\s*%s\s*\)" % re.escape(iparam),
                      "if (%s != 0)" % iparam, text)
        text = re.sub(r"\bif\s*\(\s*!\s*%s\s*\)" % re.escape(iparam),
                      "if (%s == 0)" % iparam, text)
    text = rewrite_vec_cmp_bool(text)
    text = rewrite_named_call(text, "saturate",
                              lambda a: "clamp(%s, 0.0, 1.0)" % a[0], ctx, "saturate")
    text = rewrite_named_call(text, "rcp",
                              lambda a: "(1.0 / (%s))" % a[0], ctx, "rcp")
    text = rewrite_named_call(text, "mad",
                              lambda a: "((%s) * (%s) + (%s))" % (a[0], a[1], a[2]), ctx, "mad")
    text = rewrite_named_call(text, "mul",
                              lambda a: "((%s) * (%s))" % (a[0], a[1]), ctx, "mul")
    text = rewrite_named_call(text, "lerp",
                              lambda a: "mpMix(%s, %s, %s)" % (a[0], a[1], a[2]), ctx, "lerp")
    text = re.sub(r"\bpow\s*\(", "mpPow(", text)
    text = re.sub(r"\bdot\s*\(", "mpDot(", text)
    text = rewrite_named_call(text, "fmod",
                              lambda a: "mod(%s, %s)" % (a[0], a[1]), ctx, "fmod")
    text = rewrite_named_call(text, "log10",
                              lambda a: "(log(%s) * 0.4342944819)" % a[0], ctx, "log10")
    text = re.sub(r"\basfloat\b", "intBitsToFloat", text)
    text = re.sub(r"\basuint\b", "floatBitsToUint", text)
    text = re.sub(r"\basint\b", "floatBitsToInt", text)
    text = re.sub(r"\bfrac\b", "fract", text)
    text = re.sub(r"\batan2\b", "atan", text)
    # GLSL 无 rsqrt（逆平方根），对应 inversesqrt
    text = re.sub(r"\brsqrt\b", "inversesqrt", text)
    text = convert_texture_writes(text, ctx)

    text = convert_casts(text, ctx)
    text = promote_nonconst_globals(text, ctx)
    if preserve_fp16:
        text = apply_fp16_glsl_compatibility(text)
    return text


# ---------------------------------------------------------------- 文件级解析


class Block(object):
    def __init__(self, kind, lineno):
        self.kind = kind          # header / param / texture / sampler / common / pass
        self.directives = []      # [(key, value, lineno)]
        self.lines = []           # [(text, lineno)]
        self.lineno = lineno


def sectionize(text):
    blocks = [Block("header", 1)]
    for i, raw in enumerate(text.split("\n")):
        lineno = i + 1
        line = raw.replace("\t", "    ").rstrip()
        if line.strip().startswith("//!"):
            body = line.strip()[3:]
            key, _, value = body.partition(" ")
            key = key.strip().upper()
            value = value.strip()
            if key in ("PARAMETER", "SAMPLER", "COMMON", "PASS") or (
                    key == "TEXTURE" and not value):
                blocks.append(Block(key.lower(), lineno))
                if key == "PASS":
                    blocks[-1].directives.append(("PASS", value, lineno))
                continue
            blocks[-1].directives.append((key, value, lineno))
            continue
        blocks[-1].lines.append((line, lineno))
    return blocks


INCLUDE_RE = re.compile(r'(?m)^\s*#\s*include\s+"([^"]+)"\s*$')


def resolve_includes(path, depth=0):
    text = open(path, "r", encoding="utf-8-sig", errors="replace").read()
    if depth > 8:
        return text

    def repl(m):
        target = os.path.normpath(os.path.join(os.path.dirname(path), m.group(1)))
        if not os.path.exists(target):
            return m.group(0)
        if os.path.basename(target).lower() == "stubdefs.hlsli":
            # 引擎已注入同等符号（Rmp8x8/GetInputSize/MF*/MulAdd），无需内联
            return ""
        included = resolve_includes(target, depth + 1)
        if os.path.basename(target).lower() == "prescalers.hlsli":
            # 去掉 GLSL->HLSL 反向宏及与内置函数同名的 float mix(float, float, bool)
            drop_prefixes = (
                "#define ivec2", "#define vec2", "#define vec3", "#define vec4",
                "#define mat4x3", "#define matrixCompMult", "#define shared",
                "#define atan", "#define barrier", "#define fract", "#define intBitsToFloat",
                "#define inversesqrt", "#define mod", "#define MIX_LERP", "#define texture(",
                "MIX_LERP(",
                "#define gl_LocalInvocationIndex", "#define gl_LocalInvocationID",
                "#define gl_WorkGroupSize", "#define gl_WorkGroupID",
                "#define gl_GlobalInvocationID",
            )
            included = re.sub(
                r"(?s)float\s+mix\s*\(\s*float\s+a\s*,\s*float\s+b\s*,\s*bool\s+c\s*\)\s*\{[^}]*\}",
                "",
                included,
            )
            cleaned = []
            for ln in included.split("\n"):
                s = ln.strip()
                if any(s.startswith(p) for p in drop_prefixes):
                    continue
                cleaned.append(ln)
            included = "\n".join(cleaned)
        return included

    return INCLUDE_RE.sub(repl, text)


def parse_effect(path):
    """返回 dict：sort_name / params / textures / samplers / common / passes。"""
    blocks = sectionize(resolve_includes(path))
    info = {
        "sort_name": "",
        "fp16": False,
        "params": [],
        "textures": [],
        "samplers": [],
        "common": [],
        "passes": [],
    }
    for block in blocks:
        if block.kind == "header":
            for key, value, _ in block.directives:
                if key == "SORT_NAME":
                    info["sort_name"] = value
                elif key == "CAPABILITY" and "FP16" in value.upper():
                    info["fp16"] = True
        elif block.kind in ("param", "parameter"):
            info["params"].append((block.directives, block.lines))
        elif block.kind == "texture":
            info["textures"].append((block.directives, block.lines))
        elif block.kind == "sampler":
            info["samplers"].append((block.directives, block.lines))
        elif block.kind == "common":
            info["common"].extend(block.lines)
        elif block.kind == "pass":
            info["passes"].append((block.directives, block.lines))
    return info


def split_top_level(text):
    """按顶层 } 切分出顶层条目（函数定义等）。"""
    items, i, start, depth = [], 0, 0, 0
    while i < len(text):
        ch = text[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                items.append(text[start:i + 1])
                start = i + 1
        i += 1
    tail = text[start:]
    if tail.strip():
        items.append(tail)
    return items


def fix_helper_returns(body, index, ctx):
    """把通道正文里的 void 辅助函数改成 float 返回，避免抢走通道入口识别。

    引擎用正则 \\b(void|MF4)\\s+NAME\\s*\\( 扫描通道正文，取第一个匹配作为入口
    （parser.cpp entryPattern）。FSR_EASU 的辅助函数是 void 且写在入口之前，会被
    误认成入口。helpers 又不能挪进 //!COMMON——COMMON 在采样器 uniform 之前展开，
    挪过去就引用不到 INPUT/tex1。因此把它们的返回类型改成 float 并补 return 0.0;
    （调用点丢弃返回值，语义不变）；转换后的返回 vec4 的辅助函数不会命中该正则。
    """
    items = split_top_level(body)
    entry_re = re.compile(r"\bvoid\s+Pass%d\s*\(" % index)
    if not any(entry_re.search(item) for item in items):
        return body
    out = []
    for item in items:
        brace = item.find("{")
        sig = re.search(r"([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*\(([^()]*)\)\s*$",
                        item[:brace], re.S) if brace >= 0 else None
        if sig and sig.group(1) == "void" and not entry_re.search(item):
            header = item[:brace]
            header = header[:sig.start(1)] + "float" + header[sig.end(1):]
            body_text = item[brace:]
            body_text = re.sub(r"\breturn\s*;", "return 0.0;", body_text)
            close = body_text.rfind("}")
            body_text = body_text[:close] + "    return 0.0;\n" + body_text[close:]
            item = header + body_text
            ctx.hit("void_helper")
        out.append(item)
    return "\n".join(out)


def collect_macro_claims(ctx, raw_common, raw_passes):
    """把 "宏体里采样 + 调用点传纹理" 的采样关系还原成 (采样器, 纹理) 候选。"""
    macro_sampler = {}
    for m in re.finditer(r"(?m)^#define\s+([A-Za-z_]\w*)\s*\(([^)]*)\)\s*(.+)$", raw_common):
        name, _params, body = m.group(1), m.group(2), m.group(3)
        hit = re.search(r"\.\s*(?:SampleLevel|Sample|Gather\w*)\s*\(\s*([A-Za-z_]\w*)\s*,", body)
        if hit:
            macro_sampler[name] = hit.group(1)
    if not macro_sampler:
        return
    text = raw_common + "\n" + raw_passes
    for name, sampler in sorted(macro_sampler.items()):
        for m in re.finditer(r"\b%s\s*\(\s*([A-Za-z_]\w*)\s*," % re.escape(name), text):
            ctx.macro_claims.append((sampler, m.group(1)))


def build_effect(path):
    rel = os.path.relpath(path, SRC_ROOT).replace(os.sep, "/")
    name = os.path.splitext(rel)[0]
    info = parse_effect(path)
    ctx = Context(path)
    for _directives, lines in info["params"]:
        for line, _ in lines:
            pm = re.match(r"^\s*(int|float)\s+([A-Za-z_]\w*)\s*;", line)
            if pm:
                ctx.all_params.add(pm.group(2))
                if pm.group(1) == "int":
                    ctx.int_params.append(pm.group(2))
    for directives, lines in info["textures"]:
        for line, _ in lines:
            m = re.match(r"^\s*Texture2D\s+([A-Za-z_]\w*)\s*;", line)
            if m:
                ctx.textures.append(m.group(1))
    for directives, lines in info["samplers"]:
        filt = "LINEAR"
        address = "CLAMP"
        sampler_name = None
        for key, value, _ in directives:
            if key == "FILTER":
                filt = value.upper()
            elif key == "ADDRESS":
                address = value.upper()
        for line, _ in lines:
            m = re.match(r"^\s*SamplerState\s+([A-Za-z_]\w*)\s*;", line)
            if m:
                sampler_name = m.group(1)
        if sampler_name:
            ctx.samplers.append((sampler_name, filt, address))

    # 采样状态藏在宏里的情形（例如 CuNNy 的 #define O(t,x,y) t.SampleLevel(SP, ...)）：
    # 宏体里的 "t" 不是真纹理，需回到调用点（含嵌套宏体）按实参推断。
    raw_common = "\n".join(t for t, _ in info["common"])
    raw_passes = "\n".join(t for _, lines in info["passes"] for t, _ in lines)
    declared_samplers = {s[0] for s in ctx.samplers}
    for m in re.finditer(r"(?m)^#\s*define\s+([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*$", raw_common):
        if m.group(2) in declared_samplers:
            ctx.sampler_aliases[m.group(1)] = m.group(2)
    collect_macro_claims(ctx, raw_common, raw_passes)

    # 先转换 COMMON 与全部 PASS 正文（同时收集采样器<->纹理使用关系）
    preserve_fp16 = is_fp16_nn_effect(name, info)
    common_text = convert_code("\n".join(t for t, _ in info["common"]), ctx, preserve_fp16=preserve_fp16)
    pass_texts = []
    for index, (directives, lines) in enumerate(info["passes"], start=1):
        raw_body = "\n".join(t for t, _ in lines)
        is_ps = any(k == "STYLE" and v.upper() == "PS" for k, v, _ in directives)
        out_texs = [v.strip() for k, v, _ in directives if k == "OUT"]
        out_tex = out_texs[0].split(",")[0].strip() if out_texs else "OUTPUT"
        if is_ps:
            for tname in ctx.textures:
                # PS 通道若直接调用 texture(...) 采样，不需要额外改；但确保 PassN(float2 pos) 转为 CS
                pass
        body = convert_code(raw_body, ctx, preserve_fp16=preserve_fp16)
        body = optimize_anime4k_conv_pass(body, ctx)
        body = optimize_cunny_conv_pass(body, ctx)
        if is_ps:
            ps_pat = re.compile(r"\b(vec[234]|float[234]?|MF[234]?)\s+(Pass%d)\s*\(" % index)
            ps_m = ps_pat.search(body)
            if ps_m:
                ret_ty = ps_m.group(1)
                body = ps_pat.sub(r"\1 Pass%d_PS(" % index, body, count=1)
                call_expr = "Pass%d_PS(mpPos)" % index
                if ret_ty in ("vec2", "float2", "MF2"):
                    call_expr = "vec4(%s, 0.0, 1.0)" % call_expr
                elif ret_ty in ("vec3", "float3", "MF3"):
                    call_expr = "vec4(%s, 1.0)" % call_expr
                elif ret_ty in ("float", "MF", "MF1"):
                    call_expr = "vec4(%s)" % call_expr
                body += (
                    "\nvoid Pass%d(uint2 blockStart, uint3 threadId)\n"
                    "{\n"
                    "    uint2 mpP = blockStart + threadId.xy;\n"
                    "    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;\n"
                    "    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();\n"
                    "    imageStore(%s, ivec2(mpP), %s);\n"
                    "}\n" % (index, out_tex, call_expr)
                )
            directives = [
                (k, v, ln) for k, v, ln in directives
                if k not in ("STYLE", "BLOCK_SIZE", "NUM_THREADS")
            ]
            directives.append(("BLOCK_SIZE", "8, 8", 0))
            directives.append(("NUM_THREADS", "8, 8, 1", 0))
            ctx.hit("ps_to_cs")
        pass_texts.append((directives, fix_helper_returns(body, index, ctx)))

    # 引擎只接受 //! 指令块内容，裸注释必须落在 COMMON/PASS 内，故出处说明放进 COMMON
    provenance = [
        "// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/%s 机械转换，勿手改。" % rel,
        "// 手工修订：见 tools/hlsl2glsl.py 的 FIXUPS 表（本文件 %d 处）。"
        % len(FIXUPS.get(name, [])),
    ]
    out = []
    out.append("//!MAGPIE EFFECT")
    out.append("//!VERSION 1")
    if preserve_fp16:
        out.append("//!CAPABILITY FP16")
    if info["sort_name"]:
        out.append("//!SORT_NAME %s" % info["sort_name"])
    out.append("")

    for directives, lines in info["params"]:
        out.append("//!PARAMETER")
        for key, value, _ in directives:
            out.append("//!%s %s" % (key, value))
        for line, _ in lines:
            s = line.strip()
            if s and not s.startswith("//"):
                out.append(line)
        out.append("")

    for directives, lines in info["textures"]:
        out.append("//!TEXTURE")
        for key, value, _ in directives:
            if key in ("WIDTH", "HEIGHT", "FORMAT", "SOURCE"):
                out.append("//!%s %s" % (key, value))
        for line, _ in lines:
            s = line.strip()
            if s and not s.startswith("//"):
                out.append(line)
        out.append("")

    for claim in ctx.macro_claims:
        ctx.claim(claim[0], claim[1])
    # prescalers.hlsli 风格的 sam_<TEX> 采样器按名字直接绑定到 <TEX>
    for sampler_name, _, _ in ctx.samplers:
        if sampler_name.startswith("sam_"):
            tex = sampler_name[4:]
            if tex in ctx.textures:
                ctx.claim(sampler_name, tex)
    # 采样器：本方言要求一采样器一纹理（一纹理只保留一个采样状态，见 Context.claim）
    emitted = set()
    declared_names = [name for name, _, _ in ctx.samplers]
    for tex in ctx.claim_order:
        sampler_name = ctx.claims[tex][0]
        if sampler_name not in declared_names:
            raise ValueError("%s: 采样状态 %s 未声明" % (path, sampler_name))
    for sampler_name, filt, address in ctx.samplers:
        textures = [tex for tex in ctx.claim_order if ctx.claims[tex][0] == sampler_name]
        fallback = False
        if not textures:
            # 该采样状态只配合 .Load 使用（无滤波语义）；本方言要求必须绑定一张纹理
            free = [t for t in ctx.textures if t != "OUTPUT" and t not in ctx.claims]
            if not free:
                continue
            textures = [free[0]]
            ctx.claims[free[0]] = [sampler_name, filt, address]
            ctx.claim_order.append(free[0])
            fallback = True
        for i, tex in enumerate(textures):
            local = sampler_name if i == 0 else "%s_%d" % (sampler_name, i + 1)
            if local in emitted:
                continue
            emitted.add(local)
            if fallback:
                provenance.append("// 采样器 %s 在原 HLSL 里只配合 .Load（无滤波语义）；"
                                  "本方言要求绑定纹理，故挂到 %s" % (sampler_name, textures[0]))
            out.append("//!SAMPLER")
            out.append("//!FILTER %s" % filt)
            out.append("//!ADDRESS %s" % address)
            out.append("//!TEXTURE %s" % tex)
            out.append("SamplerState %s;" % local)
            out.append("")

    prelude = [PRELUDE_HEAD, PRELUDE_STORE]
    all_code = common_text + "\n" + "\n".join(body for _, body in pass_texts)
    if "mpGather" in all_code:
        prelude.append(PRELUDE_GATHER)
    if "MulAdd(" in all_code:
        prelude.append(PRELUDE_MULADD)
    if "mpPow(" in all_code:
        prelude.append(PRELUDE_POW)
    if "mpDot(" in all_code:
        prelude.append(PRELUDE_DOT)
    if "mpMix(" in all_code:
        prelude.append(PRELUDE_MIX)
    for sname, _, _ in ctx.samplers:
        if re.search(r"\b%s\b" % re.escape(sname), re.sub(r"//[^\n]*", "", all_code)):
            prelude.append("const int %s = 0;\n" % sname)

    out.append("//!COMMON")
    out.extend(provenance)
    out.append("")
    for chunk in prelude:
        out.extend(chunk.rstrip("\n").split("\n"))
        out.append("")
    if common_text.strip():
        out.extend(common_text.rstrip("\n").split("\n"))
        out.append("")

    for index, (directives, body) in enumerate(pass_texts, start=1):
        out.append("//!PASS %d" % index)
        for key, value, _ in directives:
            if key == "PASS":
                continue
            out.append("//!%s %s" % (key, value))
        out.append(body.rstrip("\n"))
        out.append("")

    text = "\n".join(out).rstrip("\n") + "\n"
    for pattern, repl, _note in FIXUPS.get(name, []):
        text, count = re.subn(pattern, repl, text)
        if count:
            ctx.hit("fixup", count)
    return text, ctx, info


# ---------------------------------------------------------------- 主流程

RESIDUE = [
    (r"\.\s*SampleLevel\s*\(", "HLSL SampleLevel"),
    (r"\.\s*Gather\w*\s*\(", "HLSL Gather"),
    (r"\.\s*Load\s*\(", "HLSL Load"),
    (r"(?<![\w#])MF\dx\d", "HLSL MF 矩阵类型"),
    (r"\[\s*unroll\s*\]", "HLSL 属性"),
    (r"\bstatic\b", "HLSL static"),
    (r"\bsaturate\s*\(", "HLSL saturate"),
    (r"\brcp\s*\(", "HLSL rcp"),
    (r"\bmad\s*\(", "HLSL mad"),
    (r"\bmul\s*\(", "HLSL mul"),
    (r"\blerp\s*\(", "HLSL lerp"),
    (r"//!VERSION 4", "旧版指令"),
]


def main(argv):
    verify_mode = "--verify" in argv
    totals = {"files": 0, "fixups": 0, "passes": 0, "lines": 0}
    for name in EFFECTS:
        src = os.path.join(SRC_ROOT, name + ".hlsl")
        if not os.path.exists(src):
            raise SystemExit("缺少源文件: %s" % src)
        text, ctx, info = build_effect(src)
        dst = os.path.join(DST_ROOT, name + ".glsl")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "w", encoding="utf-8") as f:
            f.write(text)
        totals["files"] += 1
        totals["fixups"] += ctx.stats.get("fixup", 0)
        totals["passes"] += len(info["passes"])
        totals["lines"] += text.count("\n")
        print("%-42s pass=%-2d lines=%-5d %s" % (
            name, len(info["passes"]), text.count("\n"),
            " ".join("%s=%d" % (k, v) for k, v in sorted(ctx.stats.items()))))

    print("---- 合计: %d 个效果, %d 个 pass, %d 行, FIXUPS 命中 %d 处"
          % (totals["files"], totals["passes"], totals["lines"], totals["fixups"]))

    if verify_mode:
        bad = []
        for name in EFFECTS:
            dst = os.path.join(DST_ROOT, name + ".glsl")
            body = open(dst, encoding="utf-8").read()
            # 注释里的 HLSL 函数名（算法说明）不算残留
            body = re.sub(r"//[^\n]*", "", body)
            for pattern, label in RESIDUE:
                m = re.search(pattern, body, re.MULTILINE)
                if m:
                    bad.append((name, label, m.group(0)))
        if bad:
            print("残留检查失败：")
            for name, label, sample in bad:
                print("  %-40s %s (%r)" % (name, label, sample))
        else:
            print("残留检查：通过（无 HLSL 构造残留）")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
