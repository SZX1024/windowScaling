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
//!CAPABILITY FP16      // 可选，本实现忽略（GL 侧一律 float32）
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
- PS 风格入口：`MF4 Pass1(float2 pos)`；引擎按 16×16 块、每块 256 线程包装成 compute。
- 通道号必须从 1 连续；最后一个通道必须且只能 `OUT OUTPUT`；OUTPUT 不能作输入；INPUT 与文件纹理不能作输出。
- `//!STYLE PS` 的通道不能用 MULTI-OUT（v1 不支持 MRT）。

### 2.6 公共代码
```
//!COMMON
#define PI 3.14159265359
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
```
所有通道可见，位于引擎前言之后、通道代码之前。

## 3. 引擎注入（正文里可直接用）

```glsl
// 类型别名
#define MF1 float
#define MF2 vec2
#define MF3 vec3
#define MF4 vec4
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
