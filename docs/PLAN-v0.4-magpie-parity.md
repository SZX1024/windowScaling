# 方案：把 windowScaling 改造为 Magpie 同构（v0.4）

> 状态（2026-10-18 更新）：**已定案并已实现 M1/M2/M5/M6**，产物为 `bin/ws`（分支 `v0.4-magpie`）。
> 用户实测结论：可用但不稳定；**当前缺陷台账见 `docs/KNOWN-ISSUES.md`**。
> 依据：2026-10-18 对 `reference/Magpie`（v0.13.0）与本仓的四份只读调研，证据均带 `文件:行号`。

## 1. 三条前提纠正

1. **原版不是覆盖层**：捕获源窗口后渲染到自建的独立顶层窗口（`Magpie.Core/ScalingWindow.cpp:213-226,273-286`），源窗口在下方继续运行。
2. **原版不注入鼠标事件**：缩放窗口设 `WS_EX_TRANSPARENT` 让点击穿透，同时把真实光标物理移动到源窗口对应坐标（`CursorManager.cpp:301-330,1112-1173`）；键盘因焦点从未离开源窗口而天然正确；触控由 `TouchHelper.exe` 用 `MagSetInputTransform` 做系统级坐标变换。全仓 `SendInput` 仅 1 处。
3. **原版的效果就是插件格式**：manifest 是 `.hlsl` 内以 `//!` 开头的指令块（`//!VERSION 4` 为唯一必需项，`EffectCompiler.cpp:17-19`），效果名=相对路径去扩展名，运行时编译计算着色器并落盘缓存（`DirectXHelper.cpp:37-38`、`EffectCacheManager.cpp:78-96`）。117 个内置效果、7 个出厂配方。每个效果自带输出尺寸，链上尺寸逐级变化，末级与渲染区不等时自动补一个 Bicubic 收尾（`EffectDrawer.cpp:300-375`、`Renderer.cpp:614-667`）。

其他必须照搬的语义：

- 参数模型仅 `float`/`int` + `//!LABEL / DEFAULT / MIN / MAX / STEP`；布尔 = `int{0,1,step1}`，UI 自动变开关（`EffectParametersViewModel.cpp:94-101`）。无 enum、无纹理/采样器参数、无 texelSize 宏（用 `GetInputPt()`）。
- `ScalingType{Normal, Fit, Absolute, Fill}` 属于**配方层**（`ScalingOptions.h:58-75`），仅在效果 OUTPUT 未声明尺寸时使用。
- 配置是单个 `config.json`；`scalingModes[]` 是命名的效果链；`profiles[0]` 为默认档，其余按**窗口类名 + 可执行文件路径**双匹配（`ProfileService.cpp:200-252`）。
- 主页**没有窗口列表**：缩放目标恒为前台窗口，由热键触发（`ScalingService.cpp:101-111`）。

## 2. 现状体检摘要（AGENTS.md 的 [已实现] 多不成立）

| 声称 | 实测 |
|---|---|
| 全屏内快捷键 1/2/3/4/Esc/F12/P | 死代码：`WindowDoesNotAcceptFocus` 使 `keyPressEvent` 永不触发（`overlay_window.cpp:44,645-691`） |
| 全局热键 Ctrl+Alt+M/W | 永不响应：`XGrabKey` 抓在另开的 Display，无人 `XNextEvent`，且组合键被独占（`main.cpp:36-43,159-163`） |
| 预设循环 | 4 个预设字符串全部匹配失败，一律回落 CuNNy+CAS（`overlay_window.cpp:668-683` vs `shader_pipeline.cpp:711-775`） |
| 参数滑杆 | `uCRTScanline` 未在着色器声明、`uAnimeStrength` 对 CuNNy 无效（`shader_pipeline.cpp:906-913,427-450,506-564`） |
| 零拷贝 | 每帧 X server 全帧 memcpy + 全帧 CPU→GPU 上传，125Hz 无脏区，1080p ≈ 1GB/s（`capture.cpp:372`、`overlay_window.cpp:251`） |
| 效果插件 | 不存在：15 个硬编码 GLSL + 5 个全局 uniform，加效果需改 C++ |
| 算法真实性 | 手写近似：FSR_EASU 方向场未用、CuNNy 非 CNN、FXAA 5 tap |
| 悬停/拖拽/触控 | 悬停不转发、拖拽 `state=0`、触摸只取首点且未 `WA_AcceptTouchEvents` |
| GPU 耗时 | 实为 `glDrawArrays` 前后 CPU 墙钟，无 GL timer query |

确定性缺陷：无 `QSurfaceFormat` 请求（core profile 直接全黑）、硬编码 `/run/user/1000` 与 `DISPLAY=:0`、仅主屏、5 个 UI 死控件、文档与代码脱节。

## 3. 目标架构

```
core/   FrameSource(XComposite+SHM/XDamage 门控；可选 DRI3-GLX 直取)
        SrcTracker(几何/裁剪/焦点/存活/多屏)
        EffectCompiler(MagpieFX 指令 → GLSL compute → 编译 → 磁盘缓存)
        EffectDrawer(每效果 INPUT/OUTPUT/中间纹理 + 多 pass dispatch + GPU 计时)
        Renderer(链装配、逐级尺寸、自动 Bicubic、截图/中间结果导出)
        ScalingWindow(全屏/窗口化、九宫格对齐、多屏、动态输入形状)
        CursorManager(真指针映射 + 自绘光标 + 速度补偿)
        OverlayDrawer(工具栏 + 性能看板)
        ScalingRuntime(缩放线程 + Idle/Scaling/Waiting)
host/   Settings、ProfileService(WM_CLASS + _NET_WM_PID→/proc/pid/exe)
        ShortcutService(修好的 XGrabKey + 录制冲突检测)、NotifyService、ToastService(2s)
        ui/ 主页 · 缩放模式 · 配置档 · 设置 · 关于 + SettingsCard / ShortcutControl
effects/ MagpieFX 兼容 .glsl 库（用户目录可覆盖，放文件即扩展）
```

Linux 等价物映射：

| Magpie (Windows) | 本方案 (Linux/X11+XWayland) |
|---|---|
| `WS_EX_TRANSPARENT` 点击穿透 | 缩放窗口输入形状置空（XShape/XFixes），指针靠近顶部工具栏时动态恢复输入区 |
| `SetCursorPos` 真光标映射 | `XWarpPointer` 把真指针映射到源窗口坐标；退出时反向还原 |
| `ClipCursor` 1×1 + 8ms 消除异步抖动 | 同名手法（可选，先用轮询对齐验证） |
| `SPI_SETMOUSESPEED` | 可选：指针速度补偿改用自绘光标位置，不动系统设置 |
| `MagSetInputTransform` | XInput2 绝对设备 `Coordinate Transformation Matrix` |
| `RegisterHotKey` + `WH_KEYBOARD_LL` | `XGrabKey` + 同一 Display 的事件泵（修当前 bug）+ 录制期冲突检测 |
| `D3DCompile` cs_5_0 | `glCompileShader`（GLSL 4.30 compute），产物文本缓存 |
| `TIMESTAMP_DISJOINT` 每 pass 计时 | `GL_TIME_ELAPSED` query per pass |
| `WS_EX_NOACTIVATE` 源窗口保焦点 | 缩放窗口 `WindowDoesNotAcceptFocus` + 输入穿透（保留现有正确做法） |

## 4. 待拍板的四处（未定则不进入实现）

- **Q1 架构落点**：(A) 独立缩放窗口 + 真指针映射（推荐）／(B) KWin 合成器效果／(C) 保留现有覆盖层 + XSendEvent。
- **Q2 效果格式**：(A) MagpieFX 兼容 GLSL compute（推荐）／(B) 仅补每效果参数系统／(C) Vulkan compute + SPIR-V。
- **Q3 本轮范围**：(A) M0–M4 先打通引擎与真机核心（推荐）／(B) 一次做全 M0–M7／(C) 只交文档与任务书。
- **Q4 运行环境**：(A) XWayland/X11 优先（推荐）／(B) 必须原生支持纯 Wayland／(C) 只做 X11。

## 5. 里程碑与验收

| 里程碑 | 内容 | 验收证据 |
|---|---|---|
| M0 基线 | 删死代码与不实声明、`QSurfaceFormat` 4.3 core + VAO、日志与错误可见化、异常/信号退出时状态回滚、`ctest` 骨架 | `ctest` 全绿；`kill -9` 后游戏不残留 BELOW、光标不被困 |
| M1 MagpieFX 引擎 | 指令解析与校验、GLSL compute 编译、逐级尺寸、配方 scalingType、自动 Bicubic、磁盘缓存、参数自动生成 | 放一个新 `.glsl` → UI 自动列出并生成滑杆；3 效果链尺寸与手算一致；编译失败在 UI 报错 |
| M2 呈现/窗口 | 全屏+窗口化、多屏、九宫格对齐、帧率限制、GPU timer 看板、截图模板与中间结果导出 | 双屏正确；窗口化不变形；看板耗时与外部工具量级一致；截图命名符合模板 |
| M3 捕获 | FrameSource 抽象 + XDamage 门控 + 几何/格式健壮性；DRI3 快路径可选 | 静止画面 CPU≈0；移动/缩放不花屏；24/32bpp 与分数缩放正确 |
| M4 输入 | 穿透 + 真指针映射 + 光标自绘/速度 + XI2 触控 + 热键修复 + 冲突检测 | 悬停菜单/瞄准可用；拖拽滑块正常；触控与裁剪后画面 1:1；录制显示"已占用" |
| M5 配置/Profile | config.json schema、双匹配、前台自动缩放、倒计时、托盘、Toast、单实例 | 换游戏自动切档；`kill -9` 后配置不损坏 |
| M6 UI 复刻 | 导航=主页/缩放模式/配置档(默认+新建)/关于/设置；SettingsCard + ShortcutControl；效果级 flyout | 逐控件对照原版文案表；主页无窗口下拉 |
| M7 效果移植 | 首批 ≥12 个 galgame 关键效果 | 同名同参数对比；GPU 耗时公开 |

本轮不做：117 个效果全量移植、纯 Wayland 原生捕获、自动更新、多语言、模拟独占全屏。

## 6. 风险

- DRI3/GLX `texture_from_pixmap` 在 XWayland 上未必可用 → 保留 SHM 路径为默认，快路径列为可测项。
- `XWarpPointer` 对已 `XGrabPointer` 的游戏（拖拽中）需要与 Magpie 同样的"只限制不退出"处理。
- XI2 变换矩阵在部分驱动/设备上不可写 → 保留 XSendEvent 合成路径作为触控回退。
- 效果移植是体力活（117 个），必须允许分批且不改引擎。

## 7. 可行性实测（2026-10-18，真实会话 :0 = KWin 6.7.5 Wayland + Xwayland 24.1.14）

探针：`tools/spike_feasibility.cpp`（无副作用，运行约 2s）。

| 验证项 | 结果 | 证据 |
|---|---|---|
| 全屏缩放窗口可置顶（override-redirect） | **PASS** | 顶层窗 #62 / 目标 #6，overlay 在目标之上 |
| 映射缩放窗口不夺取键盘焦点 | **PASS** | 映射前后 `XGetInputFocus` 均为 0x4e00005（源窗口） |
| 可设空输入形状（穿透基础） | **PASS** | `XShapeGetRectangles(ShapeInput)` 返回 0 个矩形 |
| 空形状后指针命中区域落到下层窗口 | **PASS** | 命中子窗 0x4e00005 / 0x3a00010 / 0x200001，均非 overlay |
| 真实指针可被搬到指定坐标 | **PASS（有噪声）** | 单次精确命中 (360,280)；连续采样会被真实鼠标移动污染 |
| XI2 `Coordinate Transformation Matrix` 可读写 | **PASS** | `xwayland-pointer:11`、`xwayland-touch:11` 均为 FLOAT/32 × 9，写回无 X 错误 |
| GL >= 4.3 + compute 上限 | **PASS（需真机复测）** | 4.6，count=65535³ size=1024³；但沙箱内为 llvmpipe（看不到 /dev/dri），须在桌面会话复测 |
| XTEST 合成点击送达 | **FAIL（预期）** | 合成器丢弃合成输入 → **现有 XSendEvent/XTest 路线不可靠**，即方案 C 的基础不成立 |
| 真实物理输入是否被合成器交给下层窗口 | **待人工确认** | 需跑 `./build/tools/spike_feasibility --interactive`（8 秒动手验证） |

### 由此确定输入方案（替代原计划的"真指针 warp"为主路径）

1. **主路径：XI2 坐标变换矩阵**。给 `xwayland-pointer` / `xwayland-touch` 写一个把"缩放画面区域 → 源窗口客户区"的仿射矩阵，真实输入事件在 Xwayland 层就被换算成源窗口坐标，**不需要 warp、不需要合成事件**，等价于 Windows 的 `MagSetInputTransform`。退出时写回单位矩阵。
2. **辅助：XWarpPointer**，仅用于"让系统光标停在被映射点"这类视觉用途；不承担坐标换算。
3. **弃用**：`XSendEvent` / `XTestFake*` 合成输入作为主通道（实测被丢弃），仅保留为触控设备不可用时的降级手段，并在 UI 明确标注不可靠。
4. **光标**：因为真实光标会被矩阵映射进源窗口的小矩形，缩放画面上必须由我们自绘光标（与 Magpie 的 `CursorDrawer` 同构）。

### 若人工验证失败（合成器不把真实输入交给下层窗口）

方案 C（覆盖层 + 事件注入）的地基已经被 "XTEST 合成输入被丢弃" 证否，**不能作为兜底**。真实兜底顺序应为：
1. KWin 合成器效果（方案 B）——窗口原地放大，输入天然正确，但不能跑多 pass 计算着色器。
2. EIS（`libei`）注入：本机 `libeis`/`libei` 运行时已装（1.6.0）、KWin 已暴露 `kwin-xwayland-eis-socket`，但缺 `libei-devel` 头文件，需先解决头文件来源。


### 8. 追加实测（用户亲自跑的 --interactive 一轮）

好消息：真实显卡确认 **Intel Arc A770 (DG2)，GL 4.6 Compatibility**，compute workgroup count=2^31-1 →
MagpieFX 的 GLSL compute 在真机上有充足余量。

但**合成器层输入穿透这一项仍然无效测量**，原因已定位：
- 该轮 `target` 窗固定建在 (120,120)，而桌面当时另有窗口盖在它上面；X 层命中返回 0x200001（不是 target）。
- 因此"target 收到 0 次点击/移动"只能说明目标窗不在指针下，不能说明穿透失败。
- 同理，早前"XTEST 合成输入被丢弃"的结论也不成立：XTest 事件只是被投到了当时指针下的**另一个**窗口。

### 9. 输入后端：从"设计假设"降级为"必须实测的门"

目前共有三种可能的输入路径，各有未证伪的疑点，**不能靠推理定案**：

| 路径 | 机制 | 已证 | 未证 / 疑点 |
|---|---|---|---|
| A1 形状穿透 + 真实输入 | 缩放窗输入形状置空，物理输入直达下层源窗口 | 形状置空成功；窗口不抢焦点 | KWin 是否把物理输入交给"输入区为空"的 Xwayland surface；Xwayland `XQueryPointer` 的 child 时好时坏（0x0） |
| A2 XI2 变换矩阵 | 给 `xwayland-pointer`/`xwayland-touch` 写仿射矩阵，把屏幕坐标换算成源窗口坐标 | 属性可读可写（FLOAT×9） | 写入 0.5 缩放矩阵后用 `XWarpPointer` 读回坐标未变化——但 warp 绕过设备 valuator，**该测法对矩阵无效**，必须用真实手部移动来测 |
| A3 合成事件注入 | XSendEvent / XTestFake*（现有实现） | XSendEvent 路径存在 | Wine/DXVK 走 XInput2 时是否接收；XTest 此前"被丢弃"的结论已被推翻，需重测 |

因此 M0 的第一项不是写引擎，而是一个 **P0 输入后端原型门**：把真实游戏画面用最小管线放上屏（单 pass 直通），三个后端各挂一个快捷键，用真机游戏实际验证"悬停/点击/拖拽/触控"四项是否 1:1 正确，**谁通过就选谁**。

P0 通过标准（全部在真实 galgame 上人工确认）：
1. 悬停：游戏内光标/高亮跟随物理鼠标，无滞后、无跳变；
2. 点击：对话框推进、选项命中；右键/中键/滚轮正常；
3. 拖拽：按住移动时游戏看到连续带键状态的移动；
4. 触控：手指点按位置与放大画面像素 1:1（无触摸屏则记 N/A）；
5. 退出后无残留：输入形状、变换矩阵、焦点、指针全部还原。


### 10. 输入模型的最终实测结论（决定架构的最后一块）

两轮真机探针（`tools/spike_feasibility.cpp`、`tools/spike_input.cpp`）结果：

| 机制 | 实测 | 含义 |
|---|---|---|
| 全屏缩放窗置顶 / 不抢键盘焦点 / 可设空输入形状 | **PASS** | 窗口模型 A 成立 |
| **真实物理输入穿过输入区为空的缩放窗，直达下层源窗口** | **PASS**（你亲手测：raw 移动 187 / 点击 3，全部落到目标窗，覆盖层 0） | 合成器层不吞输入 |
| `XWarpPointer` 搬动指针后**产生事件** | **FAIL**（enter/motion 全 0） | Xwayland 下 warp 只改内部坐标，不产生 `wl_pointer` 事件 → **Magpie 的 SetCursorPos 模型在 Wayland 下不成立** |
| `XTestFakeMotionEvent` / `XTestFakeButtonEvent` | **FAIL**（motion/click 全 0） | 合成输入被丢弃 → **A3 合成输入路线不可用** |
| `XSendEvent` 直投（现有实现的做法） | **PASS**（目标窗收到 ButtonPress） | **这是 Xwayland 下唯一可用的注入通道** |
| XI2 `Coordinate Transformation Matrix` | 属性可读可写，但 warp 绕过设备 valuator，效应仍未被证 | 触控可选增强，不作主路径 |

**因此最终输入设计（= A 的窗口模型 + C 的注入通道）：**

1. **缩放窗保持输入不透明**（默认），实时把鼠标移动/按键/滚轮换算成源窗口局部坐标后 `XSendEvent` 直投；
2. **键盘不做任何转发**：`XSetInputFocus(源窗口)` 让真实键盘直达游戏（galgame 不会因失焦暂停），功能键（Esc / 1-4 / F12 / P）用 `XGrabKey` 在根窗口抢；
3. **光标**用系统光标即可（物理位置与放大画面 1:1 对应），游戏自带软件光标随画面一起被放大，不引入第二条光标；
4. **触控**同样走 XSendEvent（换算后合成左键），XI2 矩阵作为后续可选增强；
5. 必须修掉现有实现的三个硬伤：悬停不转发、拖拽 `state=0`、未 `WA_AcceptTouchEvents`。

**残留风险（唯一）**：Wine/DXVK 是否接收 `XSendEvent` 合成事件。本探针只能证明**原生 X 客户端**接收；Wine 的 x11drv 通常处理 ButtonPress，但 DXVK 走 raw input 的游戏可能不响应 —— 这条只能对着真实 galgame 验证，故列为 **P0 门**（M0 的第一项）。若 P0 不通过，兜底顺序为：`libei`/EIS 注入（本机运行时已装，缺 devel 头）> KWin 合成器效果。

