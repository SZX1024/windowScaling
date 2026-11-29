# MagpieFX-GLSL 规格（v1）

> 目的：把 Magpie 的"效果即文件"插件体系搬到 Linux/OpenGL。指令语法、参数模型、pass 语义照搬 MagpieFX；
> 着色器正文语言从 HLSL 换成 **GLSL 4.30 compute**（不是二进制兼容，是同一套设计）。

## 1. 文件与命名

- 一个效果 = 一个 `.glsl` 文件；**效果名 = 相对 `effects/` 的路径去扩展名**，子目录即命名空间（`CAS/CAS`）。
- 目录：`effects/`（内置）、`~/.local/share/windowScaling/effects/`（用户，覆盖同名内置）。
- 唯一必需内容是 `//!MAGPIE EFFECT` + `//!VERSION 1`。

## 2. 指令（全部是行首 `//!` 注释块）

### 2.1 头
```
//!MAGPIE EFFECT
//!VERSION 1            // 必需，必须等于 1（HLSL 版 MagpieFX 是 4，语言不同故不复用版本号）
//!SORT_NAME CuNNy 4x12 // 可选，仅用于 UI 排序
//!CAPABILITY FP16      // 可选：启用时优先走 GLSL 450 + float16_t 的 OpenGL SPIR-V 路径（失败或设 WSCALING_DISABLE_FP16=1 时回退到 FP32 GLSL 4.30）
```

### 2.2 参数
```
//!PARAMETER
//!LABEL Sharpness      // 可选，缺省用变量名
//!DEFAULT 0.4          // 必需
//!MIN 0                // 必需
//!MAX 1                // 必需
//!STEP 0.01            // 必需
float sharpness;        // 只允许 float / int
```
- 布尔 = `int` + `MIN 0 / MAX 1 / STEP 1`，UI 自动渲染成开关。
- 默认值必须落在 [MIN, MAX]，违规 = 编译期报错。
- 参数在着色器里是 `uniform`，名字与变量名一致。

### 2.3 纹理
```
//!TEXTURE
Texture2D INPUT;                       // 输入，不可带任何指令

//!TEXTURE
//!WIDTH INPUT_WIDTH * 2               // 可选；缺省 = 由配方 scalingType 决定
//!HEIGHT INPUT_HEIGHT * 2
Texture2D OUTPUT;                      // 输出；只有最后一个 pass 能写 OUTPUT

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT            // 中间纹理必需
//!SOURCE noise.png                     // 可选：从文件加载（不可作为 pass 输出）
Texture2D tmp;
```
- 尺寸表达式可用 `+ - * / ( )`、数字、`INPUT_WIDTH`、`INPUT_HEIGHT`（`OUTPUT_*` 仅在对 INPUT 求值时不可用于自身）。
- 支持的 FORMAT：`R8_UNORM R8G8_UNORM R8G8B8A8_UNORM R16_FLOAT R16G16_FLOAT R16G16B16A16_FLOAT R32_FLOAT R32G32_FLOAT`（其余报错）。

### 2.4 采样器
```
//!SAMPLER
//!FILTER LINEAR        // 必需：LINEAR | POINT
//!ADDRESS CLAMP        // 可选：CLAMP | WRAP，默认 CLAMP
//!TEXTURE INPUT        // 本方言必需：这个采样状态作用于哪张纹理
SamplerState sam1;
```
- 声明行会被解析但不生成 GLSL 变量；采样直接写 `textureLod(INPUT, uv, 0.0)`。

### 2.5 通道
```
//!PASS 1
//!DESC First Pass       // 可选
//!STYLE CS              // CS（默认）| PS
//!IN INPUT              // 必需，逗号分隔
//!OUT tmp               // 必需；非末通道可多个
//!BLOCK_SIZE 16, 16     // CS 必需（单值表示同宽高）
//!NUM_THREADS 64, 1, 1  // CS 必需（缺省维 = 1）
void Pass1(uint2 blockStart, uint3 threadId) { ... }   // CS 入口
```
- PS 风格入口：`MF4 Pass1(float2 pos)`，`pos` 为归一化输出坐标 `(pixel + 0.5) * GetOutputPt()`（范围 `[0, 1]`）；引擎按 16×16 块、每块 256 线程包装成 compute。
- 通道号必须从 1 连续；最后一个通道必须且只能 `OUT OUTPUT`；OUTPUT 不能作输入；INPUT 与文件纹理不能作输出。
- `//!STYLE PS` 的通道支持通过 `out vec4` 参数写出多输出（MRT）。

### 2.6 公共代码
```
//!COMMON
#define PI 3.14159265359
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
```
所有通道可见，位于引擎前言之后、通道代码之前。

## 3. 引擎注入（正文里可直接用）

```glsl
// 类型别名（FP32 模式）
#define MF1 float
#define MF2 vec2
#define MF3 vec3
#define MF4 vec4
// SPIR-V FP16 模式（当 //!CAPABILITY FP16 且环境支持 GL_ARB_gl_spirv + glslangValidator）
// #version 450 core + GL_EXT_shader_explicit_arithmetic_types_float16
// #define MP_FP16 1
// #define MF float16_t / MF1..MF4 / MP_MAT2x2..4x4 = f16vec* / f16mat*
// built-in uniform 使用 layout(location = 0..4)，参数为 layout(location = 5 + idx)，输入 sampler 为 layout(binding = unit)
```
- 采样：`textureLod(INPUT, uv, 0.0)`、`texelFetch(INPUT, ivec2(p), 0)`、`mpGatherRed/Green/Blue/Alpha`（映射到硬件 `textureGather`）。
// 尺寸与缩放
uniform uvec2 uInputSize; uniform uvec2 uOutputSize;
uniform vec2  uInputPt;   uniform vec2  uOutputPt; uniform vec2 uScale;
uvec2 GetInputSize(); uvec2 GetOutputSize();
vec2  GetInputPt();   vec2  GetOutputPt();   vec2 GetScale();
// 缓存友好 swizzle
uvec2 Rmp8x8(uint id);
// 每通道编译期常量
MP_BLOCK_WIDTH, MP_BLOCK_HEIGHT, MP_NUM_THREADS_X/Y/Z, MP_PS_STYLE
```
- 采样：`textureLod(INPUT, uv, 0.0)`、`texelFetch(INPUT, ivec2(p), 0)`。
- 输出：CS 风格写 `imageStore(OUTPUT, ivec2(p), value);`，PS 风格 `return value;`。
- 多输出通道写 `imageStore(tmp, ivec2(p), v);`。

## 4. 配方层（不属于效果文件）

- `EffectOption { name, parameters, scalingType, scale{x,y} }`，`scalingType ∈ {Normal, Fit, Absolute, Fill}`。
- 仅当效果 **OUTPUT 未声明尺寸** 时生效：Normal = `round(input*scale)`；Absolute = `round(scale)`（当作像素）；
  Fit = `round(input * min(rw/iw, rh/ih) * scale)`（渲染区等比适配）；Fill = 渲染区尺寸。
- 链末输出与渲染区不等时，自动追加内置 `Bicubic(B=0, C=0.5)`（全屏用 Fit、窗口模式用 Fill）。

## 5. 最小示例（完整可跑）

```glsl
//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME Bilinear

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!TEXTURE INPUT
SamplerState sam;

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16, 16
//!NUM_THREADS 8, 8, 1
void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 p = blockStart + threadId.xy;
    if (any(greaterThanEqual(p, GetOutputSize()))) return;
    vec2 uv = (vec2(p) + 0.5) / vec2(GetOutputSize());
    imageStore(OUTPUT, ivec2(p), textureLod(INPUT, uv, 0.0));
}
```

## 6. 错误必须可读

所有校验失败都要给出 `文件:行号` + 具体原因（缺 VERSION、参数缺 MIN、OUTPUT 不在末通道、中间纹理缺 FORMAT、
尺寸表达式引用了未定义的标识符、通道号不连续、BLOCK_SIZE 缺失……），并且**绝不静默降级**。


---

## 7. 实现补充与强制约定（v1.1，与 §1–§6 同等效力）

以下条目由引擎实现过程中确定，**按本规格写效果时必须遵守**。

### 7.1 向量类型别名（引擎注入，缺了任何按本规格写的效果都编译不过）
```glsl
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define int2 ivec2
#define int3 ivec3
#define int4 ivec4
#define uint2 uvec2
#define uint3 uvec3
#define uint4 uvec4
```

### 7.2 通道 body 的契约（重要）
- 一次 body 调用**只负责一个像素**：`p = blockStart + threadId.xy`。
- `BLOCK_SIZE` 是本通道的 tile 尺寸，`NUM_THREADS` 是每个 workgroup 的线程数；
  引擎包装入口会按 stride 循环多次调用 body，把整个 tile 覆盖满：
  ```glsl
  for (uint oy = 0; oy < MP_BLOCK_HEIGHT; oy += MP_NUM_THREADS_Y)
    for (uint ox = 0; ox < MP_BLOCK_WIDTH; ox += MP_NUM_THREADS_X)
      PassN(tileOrigin + uvec2(ox, oy), gl_LocalInvocationID);
  ```
- 因此 `BLOCK_SIZE 16,16` + `NUM_THREADS 8,8` 的 body 里**只需处理一个像素**，不要去遍历 tile。
- threads 不整除 block 时边界像素可能被重复写入（值相同，无害）。
- body 必须自行做越界判断：`if (any(greaterThanEqual(p, GetOutputSize()))) return;`

### 7.3 `uInputSize / uOutputSize / uScale` 是 **per-pass** 语义
- `uInputSize` = 该通道 **第一个 IN 纹理** 的尺寸；`uOutputSize` = 该通道 **第一个 OUT 纹理** 的尺寸；
  `uInputPt = 1/uInputSize`、`uOutputPt = 1/uOutputSize`、`uScale = uOutputSize/uInputSize`。
- 结论：跨效果时尺寸会变，**不要在 `//!COMMON` 里缓存尺寸**，一律在 body 内调用 `GetInputSize()` 等函数。

### 7.4 OUTPUT 的格式与尺寸
- OUTPUT 未写 `//!FORMAT` 时默认 `R8G8B8A8_UNORM`；显式写 FORMAT 允许。
- OUTPUT 写了 `//!WIDTH/HEIGHT` ⇒ `canScale = false`，配方层的 `scalingType/scale` 被忽略。

### 7.5 中间纹理
- `//!FORMAT` 必需；未写 `WIDTH/HEIGHT` 时取该效果的输出尺寸。
- 中间纹理必须被某个通道写过，否则解析报错（多半是笔误）。
- **同一通道的 IN 与 OUT 不能同名**（就地读写同一张纹理在 GL 下是未定义行为，解析期报错）。

### 7.6 `//!SOURCE` 文件纹理
- 写了 `WIDTH/HEIGHT` 就按该尺寸缩放图片，否则用图片自身尺寸；未写 FORMAT 视为 RGBA8；不可作为通道输出。

### 7.7 `Rmp8x8`
```glsl
uvec2 Rmp8x8(uint id) { return uvec2(id & 7u, id >> 3u); }  // 8x8 块内线性 id -> 2D 偏移
```

### 7.8 PS 风格通道的包装
- 强制 `local_size 16,16,1`；`pos = vec2(gl_GlobalInvocationID.xy)`（**像素坐标，不加 0.5**）；越界直接 `return`。
- 返回值由引擎 `imageStore` 写入唯一 OUT；**v1 不支持 MRT**。
- PS 通道可省略 `BLOCK_SIZE/NUM_THREADS`（引擎强制 16/16）。

### 7.9 扫描与排序
- `scanDirectory()` 只解析到第一个 PASS 之前（供 UI 秒开），因此列出的通道数**未经校验**；执行前必须走完整解析。
- 名字 = 相对 root 的路径去扩展名；排序键 = `sortName`（空则用 name），大小写不敏感升序，同名再按 name。
- 扫描多个 root 时**后传入的覆盖先前的**（默认顺序：内置 → 用户目录）。

### 7.10 计时
- 真实 GPU：每 pass 异步 `GL_TIME_ELAPSED`（双缓冲、非阻塞轮询）。
- 检测到软件渲染器（llvmpipe/softpipe/swrast）时自动降级为逐通道 `glFinish` + 同步查询，并在输出里打印一行说明（Mesa 下连续 pass 的查询区间会整体错位，无法归属）。可用 `WSCALING_SYNC_TIMING=0/1` 强制。

### 7.11 SPIR-V FP16 与寄存器活跃期优化
- `//!CAPABILITY FP16` 效果在检测到 `GL_ARB_gl_spirv`（或 OpenGL >= 4.6）与 `glslangValidator` 时，以 GLSL 450 + `GL_EXT_shader_explicit_arithmetic_types_float16` 经 `glslangValidator -G --target-env opengl` 编译为 SPIR-V，再通过 `glShaderBinary` + `glSpecializeShader` 链接并缓存 `.spv` 字节码至 `ShaderCache`（FP32 仍缓存 `glProgramBinary` `.bin`）。设 `WSCALING_DISABLE_FP16=1` 可强制回退至 FP32 GLSL 4.30；任何 SPIR-V 编译/链接失败也会自动回退。目前对在 Mesa Iris 上实测更快的模型（如 `CuNNy2/*`、`FSRCNNX/*`、`ACNet` 等）选择性开启 `//!CAPABILITY FP16`。
- `tools/hlsl2glsl.py` 对 `Anime4K`（tap splitting + 唯一常真 uniform 基本块栅栏 `if (GetInputSize().x != ...)`）与 `CuNNy2`（tiled tap splitting）的大核卷积通道拆分为 2-tap 作用域块以降低寄存器峰值，配合 `textureGather` 硬件指令促使 Mesa NIR/Iris 编译为 `SIMD16` 且消除寄存器溢出。

