# 功能对照表（原版 Magpie vs windowScaling v0.4）

> 更新时间：2026-11-28；依据：`reference/Magpie`（v0.13.0）源码与本仓源码/实测核对。
> 状态标记：**✅ 已实现并验证** ／ **⚠️ 部分实现 / 有平台边界** ／ **🧪 代码在但需人工实机确认** ／ **⛔ 不实现（Windows 专有 / 架构放弃）**
> 缺陷与复现方式见 `docs/KNOWN-ISSUES.md`；效果格式见 `docs/MAGPIEFX-GLSL.md`。

---

## A. 缩放与呈现

| 原版 Magpie | 本仓 | 状态 | 位置 / 说明 |
|---|---|---|---|
| 等比填充 Fit（保比例 + 黑边） | 同 | ✅ | `render_view` `ScaleMode::Fit`；离屏包围盒与 `selftest` 验证 |
| 整数倍缩放 | 同（取最大整数倍，窗口更小时回落 Fit） | ✅ | `ScaleMode::Integer` |
| 全屏拉伸 Stretch/Fill（无视比例铺满） | 同 | ✅ | `ScaleMode::Stretch`（`profile.scaleMode="stretch"` / `--scale-mode stretch`） |
| 窗口化缩放（可拖动/缩放/保持比例） | 同（普通带边框窗口 + `PAspect` 约束） | ✅ | `--p1-selftest`：三次 resize 比值 1.4000/1.4007/1.4006 |
| 画面裁剪（四边 px） | 同（抓全帧 + 拷子矩形） | ✅ | 裁剪后 9 点采样全为内部灰；映射含偏移 |
| 输出画面位置（九宫格） | 同 | ✅ | 9 个方向名均可解析 |
| 多显示器策略（最近/相交/全部） | 同 | ✅ | `monitor_helper.{h,cpp}`（`closest`/`intersected`/`all`） |
| 帧率限制（10~1000）与最小帧率保持 | 同 | ✅ | 绝对时间累积限帧 + `minFrameRate` 与防息屏 `ScreenInhibitor`（D-Bus） |
| 3D 游戏模式 | 同 | ✅ | `profile.is3DGameMode`（禁窗口化/工具栏/捕获标题栏、关重复帧跳过） |

## B. 效果系统

| 原版 Magpie | 本仓 | 状态 | 说明 |
|---|---|---|---|
| 效果=文件插件（`//!` 指令） | 同（GLSL 4.30 Compute 方言） | ✅ | `docs/MAGPIEFX-GLSL.md`；放文件即扩展 |
| 每效果自带输出尺寸 / 尺寸表达式 | 同 | ✅ | `//!WIDTH/HEIGHT` + 表达式求值 |
| 配方层 scalingType（Fit/Fill/Normal/Absolute） | 同 | ✅ | 界面设「倍数 2x」生效 |
| 多 pass + 中间纹理 + `.dds` 查表纹理 | 同 | ✅ | 支持 `FORMAT`/`SOURCE`（含 `AreaTex.dds` / `SearchTex.dds`） |
| 链末自动补 Bicubic | 同 | ✅ | 尺寸不等时自动追加 |
| 效果参数自动生成 UI | 同（float→滑杆、bool→开关、int→滑杆） | ✅ | 按 `EffectDesc::params` 生成 |
| **内置效果数量** | **117 个**（涵盖原版全部效果族） | ✅ | `test_magpiefx` 117/117 全量解析通过；`<=360KB` 全量 110/110 + 大模型代表（如 `k7_modernAnime_FHD_x2`、`SMAA` 等）GLSL 编译通过 |
| FP16 双版本（`CAPABILITY FP16`） | 选择性 OpenGL SPIR-V FP16 + 自动回退 FP32 | ✅ | 具备 `GL_ARB_gl_spirv` 与 `glslangValidator` 时，对 14 个带 `//!CAPABILITY FP16` 的 NN 效果（`CuNNy2/*`、`FSRCNNX/*`、`ACNet`、`ArtCNN`、`k7`）启用 SPIR-V `float16_t`；`Anime4K/*` 刻意保持 FP32 `SIMD16`；`WSCALING_DISABLE_FP16=1` 可关闭 |
| MRT（一通道多输出） | 同（`//!STYLE PS` 多 `//!OUT` -> `imageStore` 展开） | ✅ | 解析 + 代码生成已在 `test_magpiefx` 断言 |
| 效果编译磁盘缓存（`ShaderCache`） | 同（GLSL 源码 + GPU 渲染器 SHA-256 缓存 `.bin` / `.spv`） | ✅ | `shader_cache.{h,cpp}` 支持 FP32 GL binary（`.bin`）与 SPIR-V（`.spv`）；`test_magpiefx` 验证命中/清空/损坏清理 |
| 内联效果参数（编译期常量折叠） | 同 | ✅ | `inlineEffectParams`（设置开关 + `--inline-params`） |
| 效果导入/导出（JSON 搬运） | 同 | ✅ | `ScalingModesPage` 导入/导出按钮 + `test_features` 断言 |
| 内置缩放模式预设 | **12 条**（默认 + 11 条社区预设，带描述） | ✅ | 旧配置备份为 `config.json.bak-v1` 后替换；支持一键恢复 |
| 截图导出中间 pass 结果（PNG + DDS） | 同 | ✅ | `HostSession::takePassScreenshots()`、`effects-probe --dump-passes --dds`、`Screenshot::saveDds()` |

## C. 捕获

| 原版 Magpie | 本仓 | 状态 | 说明 |
|---|---|---|---|
| Windows.Graphics.Capture（GPU 纹理） | `XComposite + MIT-SHM`（CPU 拷贝） | ⚠️ | 可用，未做 DRI3/dmabuf 零拷贝（DEBT-003） |
| 脏区/无变化不抓帧 | `XDamage` 门控 + `DuplicateFrameMode`（`dynamic`/`always`/`never`） | ✅ | 支持静止门控与重复帧内容比对 |
| 捕获标题栏（可开关） | 同 | ✅ | `profile.captureTitleBar` / `--capture-title-bar` + WM 边框客户区偏移映射 |

## D. 输入、触控与光标

| 原版 Magpie | 本仓 | 状态 | 说明 |
|---|---|---|---|
| 鼠标移动/点击/滚轮/拖拽 | `XSendEvent` 直投（含子窗口缓存加速） | ⚠️ | **仍偶发需要多点一次**（BUG-001）；Portal EIS 已按用户决定撤回 |
| 键盘（焦点留源窗口） | 同 | ✅ | `XSetInputFocus` 仅在需要时切换 |
| 全局热键（4 个动作） | 同 | ✅ | 真实 `XGrabKey`；冲突可见 |
| 输入坐标映射（含裁剪/窗口化/标题栏偏移） | 同 | ✅ | `clientOffset` + 裁剪偏移 + 内容区坐标 |
| 触控（单点 + 多点手势） | 同 | 🧪 | 单点拖拽、双指轻触右键、双指纵向滚轮、双指捏合窗口缩放（真实触屏待人工确认） |
| 自绘光标叠加 / 倍率 / 插值 / 速度补偿 / 自动隐藏 | 同 | ✅ | `CursorOverlay`（`libXfixes.so.3` 采集 + 内置回退光标）；`test_features` 断言 |
| 模拟独占全屏（免打扰） | 不实现 | ⛔ | Windows 专有 |

## E. 界面、系统集成与工程能力

| 项 | 本仓 | 状态 | 说明 |
|---|---|---|---|
| 5 页 Qt6 原生界面 + `--ui-smoke` | 同 | ✅ | `--ui-smoke` 5 张 PNG 截图通过 |
| 前台自动缩放 | 同（主页/配置档开关 + `WS_AUTO_SCALE`） | ✅ | `home.autoScale` 实时启停轮询定时器 |
| 首次使用引导 | 同（主页可关闭欢迎卡片） | ✅ | `firstRunCompleted` 持久化 |
| 多语言 | **4 种**（简体中文 / 繁體中文 / English / 日本語） | ✅ | `ui_strings.cpp` + 设置页下拉框 + `test_features` |
| 单实例与本地 IPC | 同（`SingleInstance` `QLocalServer` + `--ipc`） | ✅ | 重复启动唤出主窗；`--allow-multiple` 可绕过 |
| 开机自启 | 同（XDG `~/.config/autostart/windowScaling.desktop`） | ✅ | 设置页开关 + `test_features` 断言 |
| 便携模式 | 同（`--portable` / 设置页切换 `./portable`） | ✅ | 配置、日志、`shader-cache` 随目录存放 |
| 轮转日志器 | 同（`Logger`：`ws.log` 大小轮转 + Qt 消息钩子） | ✅ | `$XDG_DATA_HOME/windowScaling/logs` + 设置页打开目录 |
| D-Bus 控制接口 | 同（`org.windowscaling.Service` `/org/windowscaling/Control`） | ✅ | 状态、启动/停止、切窗口化、截图、pass 导出、模式列表与信号 |
| 截图（PNG 模板/去重/回落 + pass 导出） | 同 | ✅ | `--screenshot-selftest` 与 `effects-probe --dump-passes` 验证 |
| 单元测试与集成测试 | **7 个 CTest**（`magpiefx`, `features`, `shortcut`, `touch`, `screenshot`, `fatal_handler`, `windowed_crop`） | ✅ | 全部 7/7 通过 |

---

## F. 已知未实现 / 平台保留边界

1. **输入层稳定性（BUG-001）**：少数 X11/Wine 窗口对 `XSendEvent(send_event=true)` 仍可能偶发需要再点一次；唯一根治路径（Portal EIS）因每次需授权弹窗已被用户决定放弃。
2. **零拷贝捕获（DEBT-003）**：仍走 `XComposite + MIT-SHM` 共享内存拷贝（由 `XDamage` + `DuplicateFrameMode` 限制频次）。
3. **Windows 专有能力**：模拟独占全屏、应用内自动更新、DXBC 着色器路径不实现（FP16 已通过 OpenGL SPIR-V 路径在 `CAPABILITY FP16` 效果上选择性支持）。
