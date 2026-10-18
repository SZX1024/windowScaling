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
    "Anime4K/Anime4K_Upscale_S",
    "Anime4K/Anime4K_Upscale_L",
    "Anime4K/Anime4K_Upscale_UL",
    "Anime4K/Anime4K_Upscale_VL",
    "Anime4K/Anime4K_Upscale_Denoise_S",
    "Anime4K/Anime4K_Upscale_Denoise_L",
    "Anime4K/Anime4K_Upscale_Denoise_UL",
    "Anime4K/Anime4K_Upscale_Denoise_VL",
    "CuNNy2/CuNNy-veryfast-NVL",
    "CuNNy2/CuNNy-faster-NVL",
    "CuNNy2/CuNNy-fast-NVL",
    "CuNNy2/CuNNy-3x12-NVL",
    "CuNNy2/CuNNy-4x12-NVL",
    "CuNNy2/CuNNy-4x16-NVL",
    "CuNNy2/CuNNy-4x24-NVL",
    "CuNNy2/CuNNy-4x32-NVL",
    "CuNNy2/CuNNy-8x32-NVL",
    # Lanczos 手工维护：原版用 float3x3(...) 矩阵构造器，转换器不支持该形式，
    # 见 effects/Lanczos.glsl（已改写为显式分量加权）。
    "FSR/FSR_EASU",
    "FSR/FSR_RCAS",
]

# ---------------------------------------------------------------- 前言（HLSL 兼容层）

PRELUDE_HEAD = """\
// ---- HLSL 兼容层（tools/hlsl2glsl.py 注入，对应 docs/MAGPIEFX-GLSL.md §7）----
#define MF float
"""

PRELUDE_STORE = """\
// 纹理写入：越界写丢弃（等价 D3D 对 RWTexture2D 越界写的处理）
void mpStore(image2D dst, ivec2 p, vec4 v)
{
    if (all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, ivec2(imageSize(dst))))) {
        imageStore(dst, p, v);
    }
}
"""

PRELUDE_GATHER = """\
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
"""

# HLSL MulAdd(x, M, a) = mul(x, M) + a；矩阵类型已按 MFRxC -> matCxR 映射
PRELUDE_MULADD = """\
// MulAdd(x, M, a) = x * M + a（矩阵类型按 MFRxC -> matCxR 映射）
vec2 MulAdd(vec2 x, mat2x2 y, vec2 a) { return x * y + a; }
vec3 MulAdd(vec2 x, mat3x2 y, vec3 a) { return x * y + a; }
vec4 MulAdd(vec2 x, mat4x2 y, vec4 a) { return x * y + a; }
vec2 MulAdd(vec3 x, mat2x3 y, vec2 a) { return x * y + a; }
vec3 MulAdd(vec3 x, mat3x3 y, vec3 a) { return x * y + a; }
vec4 MulAdd(vec3 x, mat4x3 y, vec4 a) { return x * y + a; }
vec2 MulAdd(vec4 x, mat2x4 y, vec2 a) { return x * y + a; }
vec3 MulAdd(vec4 x, mat3x4 y, vec3 a) { return x * y + a; }
vec4 MulAdd(vec4 x, mat4x4 y, vec4 a) { return x * y + a; }
// HLSL 允许标量累加器（标量到向量广播），例如 MulAdd(x, M, 0.0)
vec2 MulAdd(vec2 x, mat2x2 y, float a) { return x * y + vec2(a); }
vec3 MulAdd(vec2 x, mat3x2 y, float a) { return x * y + vec3(a); }
vec4 MulAdd(vec2 x, mat4x2 y, float a) { return x * y + vec4(a); }
vec2 MulAdd(vec3 x, mat2x3 y, float a) { return x * y + vec2(a); }
vec3 MulAdd(vec3 x, mat3x3 y, float a) { return x * y + vec3(a); }
vec4 MulAdd(vec3 x, mat4x3 y, float a) { return x * y + vec4(a); }
vec2 MulAdd(vec4 x, mat2x4 y, float a) { return x * y + vec2(a); }
vec3 MulAdd(vec4 x, mat3x4 y, float a) { return x * y + vec3(a); }
vec4 MulAdd(vec4 x, mat4x4 y, float a) { return x * y + vec4(a); }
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
    "MF", "MF1", "MF2", "MF3", "MF4",
}
for _r in (1, 2, 3, 4):
    for _c in (1, 2, 3, 4):
        TYPES.add("MF%dx%d" % (_r, _c))

QUALIFIERS = {"const", "static", "uniform", "in", "out", "inout", "lowp", "mediump", "highp"}

METHOD_RE = re.compile(
    r"([A-Za-z_]\w*)\s*\.\s*(SampleLevel|GatherRed|GatherGreen|GatherBlue|GatherAlpha|Gather|Load)\s*\("
)
MATRIX_RE = re.compile(r"\bMF(\d)x(\d)\b")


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
        self.stats = {}

    def hit(self, key, n=1):
        self.stats[key] = self.stats.get(key, 0) + n

    def sampler_state(self, sampler):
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
        if re.match(r"#\s*else", stripped):
            if stack and stack[-1][1]:
                stack[-1][0] = not stack[-1][0]
                continue
            if stack and stack[-1][0]:
                continue
            out.append(line)
            continue
        if re.match(r"#\s*endif", stripped):
            if stack:
                managed = stack[-1][1]
                stack.pop()
                if managed:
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
            return "texture(%s, %s)" % (texture, uv)
        lod = args[2] if len(args) > 2 else "0"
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
            if len(comps) >= 2:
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
    for line in text.split("\n"):
        m = DECL_LINE_RE.match(line)
        if not m:
            lines.append(line)
            continue
        indent, quals, type_tok, space, rest = m.groups()
        if type_tok not in TYPES or not re.fullmatch(r"MF[234](?:x[234])?|float[234]|int[234]|uint[234]",
                                                     type_tok):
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


def convert_brace_inits(text, ctx):
    """T x = { a, b }; -> T x = T(a, b);（GLSL 无花括号初始化）。"""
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
        type_tok = find_type_token(decl)
        if type_tok not in TYPES:
            # 复合声明符（T a = {...}, b = {...};）的第二个花括号前面没有类型名，
            # 回退到整行前缀里找（同一行内必然出现过类型）
            line_start = text.rfind("\n", 0, m.start()) + 1
            alt = find_type_token(text[line_start:m.start()])
            type_tok = alt if alt in TYPES else type_tok
        close_idx = match_delim(text, m.end() - 1, "{", "}")
        args = split_args(text[m.end():close_idx])
        out.append(text[pos:m.start()])
        out.append("= %s(%s)" % (type_tok, ", ".join(args)))
        ctx.hit("brace_init")
        pos = close_idx + 1
    return "".join(out)


def rewrite_matrix_ctors(text, ctx):
    """MFRxC(literals) -> matCxR(转置后的字面量)。"""
    out, pos = [], 0
    pattern = re.compile(r"\bMF(\d)x(\d)\s*\(")
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if in_comment(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        rows, cols = int(m.group(1)), int(m.group(2))
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "(", ")")
        args = split_args(text[open_idx + 1:close_idx])
        args = transpose_args(args, rows, cols)
        out.append(text[pos:m.start()])
        out.append("mat%dx%d(%s)" % (cols, rows, ", ".join(args)))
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


CAST_RE = re.compile(r"\(\s*(float|int|uint|bool|float2|float3|float4)\s*\)\s*")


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
    """TEX[expr] = value; -> mpStore(TEX, ivec2(expr), value);"""
    out, pos = [], 0
    pattern = re.compile(r"(?m)^([ \t]*)([A-Za-z_]\w*)\s*\[")
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if m.group(2) not in ctx.textures or in_comment(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        open_idx = m.end() - 1
        close_idx = match_delim(text, open_idx, "[", "]")
        index = text[open_idx + 1:close_idx]
        rest = text[close_idx + 1:]
        m2 = re.match(r"\s*=\s*", rest)
        if not m2:
            out.append(text[pos:close_idx + 1])
            pos = close_idx + 1
            continue
        value_start = close_idx + 1 + m2.end()
        semi = text.find(";", value_start)
        if semi < 0:
            raise ValueError("纹理写入缺少分号: %r" % text[m.start():m.start() + 80])
        value = text[value_start:semi]
        out.append(text[pos:m.start()])
        out.append("%smpStore(%s, ivec2(%s), %s);" % (m.group(1), m.group(2), index, value))
        ctx.hit("store")
        pos = semi + 1
    return "".join(out)


def convert_code(text, ctx):
    text = strip_fp16(text)
    text = re.sub(r"\[(unroll|loop|branch|fastopt)\]", "", text)
    text = re.sub(r"\bstatic\s+(?=const\b)", "", text)
    text = re.sub(r"\bstatic\s+", "", text)
    text = expand_aliases(text, ctx)
    for _ in range(4):
        new = rewrite_methods(text, ctx)
        if new == text:
            break
        text = new
    text = convert_scalar_inits(text, ctx)
    text = convert_brace_inits(text, ctx)
    text = rewrite_matrix_ctors(text, ctx)
    # 残余矩阵类型（非字面量构造，例如函数参数类型）
    text = MATRIX_RE.sub(lambda m: "mat%sx%s" % (m.group(2), m.group(1)), text)
    text = re.sub(r"\bMF1\b", "float", text)
    text = re.sub(r"\bMF([234])\b", lambda m: "vec" + m.group(1), text)
    text = re.sub(r"\bMF\b", "float", text)
    text = re.sub(r"(\d(?:\.\d*)?(?:[eE][+-]?\d+)?)[fF]\b", r"\1", text)
    text = re.sub(r"\bhalf\b", "float", text)
    text = rewrite_named_call(text, "saturate",
                              lambda a: "clamp(%s, 0.0, 1.0)" % a[0], ctx, "saturate")
    text = rewrite_named_call(text, "rcp",
                              lambda a: "(1.0 / (%s))" % a[0], ctx, "rcp")
    text = rewrite_named_call(text, "mad",
                              lambda a: "((%s) * (%s) + (%s))" % (a[0], a[1], a[2]), ctx, "mad")
    text = rewrite_named_call(text, "mul",
                              lambda a: "((%s) * (%s))" % (a[0], a[1]), ctx, "mul")
    text = rewrite_named_call(text, "lerp",
                              lambda a: "mix(%s, %s, %s)" % (a[0], a[1], a[2]), ctx, "lerp")
    text = re.sub(r"\bfrac\b", "fract", text)
    text = re.sub(r"\batan2\b", "atan", text)
    # GLSL 无 rsqrt（逆平方根），对应 inversesqrt
    text = re.sub(r"\brsqrt\b", "inversesqrt", text)
    text = convert_texture_writes(text, ctx)

    text = convert_casts(text, ctx)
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
        return resolve_includes(target, depth + 1)

    return INCLUDE_RE.sub(repl, text)


def parse_effect(path):
    """返回 dict：sort_name / params / textures / samplers / common / passes。"""
    blocks = sectionize(resolve_includes(path))
    info = {
        "sort_name": "",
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
    collect_macro_claims(ctx, raw_common, raw_passes)

    # 先转换 COMMON 与全部 PASS 正文（同时收集采样器<->纹理使用关系）
    common_text = convert_code("\n".join(t for t, _ in info["common"]), ctx)
    pass_texts = []
    for index, (directives, lines) in enumerate(info["passes"], start=1):
        body = convert_code("\n".join(t for t, _ in lines), ctx)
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
    if info["sort_name"]:
        out.append("//!SORT_NAME %s" % info["sort_name"])
    out.append("")

    for directives, lines in info["params"]:
        out.append("//!PARAMETER")
        for key, value, _ in directives:
            out.append("//!%s %s" % (key, value))
        for line, _ in lines:
            if line.strip():
                out.append(line)
        out.append("")

    for directives, lines in info["textures"]:
        out.append("//!TEXTURE")
        for key, value, _ in directives:
            if key in ("WIDTH", "HEIGHT", "FORMAT", "SOURCE"):
                out.append("//!%s %s" % (key, value))
        for line, _ in lines:
            if line.strip():
                out.append(line)
        out.append("")

    for claim in ctx.macro_claims:
        ctx.claim(claim[0], claim[1])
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
            free = [t for t in ctx.textures if t not in ctx.claims]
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
    if "mpGather" in common_text or any("mpGather" in body for _, body in pass_texts):
        prelude.append(PRELUDE_GATHER)
    if "MulAdd(" in common_text or any("MulAdd(" in body for _, body in pass_texts):
        prelude.append(PRELUDE_MULADD)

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
    (r"(?<![\w#])MF\d", "HLSL MF 类型"),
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
