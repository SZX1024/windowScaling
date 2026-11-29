# windowScaling v0.4 架构与模块说明

> 本文档描述当前活跃构建产物 `bin/ws`（`CMakeLists.txt` v0.4.0）的实际代码结构、数据流与关键运行时不变量。  
> 设计决策与历史背景见 [PLAN-v0.4-magpie-parity.md](PLAN-v0.4-magpie-parity.md) 与 [INPUT-CHANNEL-PROBE.md](INPUT-CHANNEL-PROBE.md)。

---

## 1. 总体架构与数据流

```text
+-----------------------------------------------------------------------------+
|  入口与桌面集成                                                             |
|  src/ws/main.cpp -> ws::ui::MainWindow (5页UI/托盘/空闲热键)                |
|                  -> ws::runScaling()   (CLI 无主窗直启)                     |
+--------------------------------------+--------------------------------------+
                                       | 启动 HostSession (ws::ui::ScalingController)
                                       v
+-----------------------------------------------------------------------------+
|  HostSession (src/core/host/host_session.{h,cpp})                           |
|                                                                             |
|  [捕获] X11Source (XComposite + MIT-SHM + XDamage 门控 + 裁剪)              |
|     │ QImage (RGB32)                                                        |
|     v                                                                       |
|  [呈现] RenderView / RenderGLWidget (OpenGL 4.3 Core)                       |
|     │ glTexSubImage2D -> magpiefx::Pipeline (GLSL 4.30 Compute 多 pass)     |
|     │ -> 九宫格对齐呈现 + HUD(GL_TIME_ELAPSED) + 顶部三态工具栏             |
|     │                                                                       |
|     ├─ 鼠标/滚轮/单点触控 -> mapToGame() -> Injector (XSendEvent 直投目标)  |
|     ├─ 全局热键           -> ws::Shortcuts (自有 Display + XGrabKey)        |
|     ├─ 截图               -> glGetTexImage -> ws::Screenshot (PNG 模板)     |
|     └─ 状态保护           -> active-scale.json + _NET_WM_STATE_BELOW        |
+-----------------------------------------------------------------------------+
```

### CMake 构建目标（`CMakeLists.txt`）

| 目标名 | 产物 | 源码范围 | 说明 |
|---|---|---|---|
| `magpiefx` | 静态库 | `src/core/magpiefx/*.{h,cpp}` | MagpieFX-GLSL 解析、编译与多 pass 管线 |
| `ws` | `bin/ws` | `src/ws/main.cpp`、`src/core/{capture,host,settings}/*`、`src/ui/*`、`src/p0/injector.*`、`src/capture.*` | 主程序（GUI + CLI 放大宿主） |
| `effects_probe` | `bin/effects-probe` | `src/tools/effects_probe.cpp` | Headless 效果检查（含 `--check-all`/`--jobs`）、跑链与 pass PNG/DDS 导出工具 |
| `p0_scaling` | `bin/p0-scaling` | `src/p0/*`、`src/capture.*` | 早期最小验证原型 |
| `test_magpiefx` | 测试可执行文件 | `tests/test_magpiefx.cpp` | MagpieFX-GLSL 引擎单元/集成测试（117 效果解析、ShaderCache、内联参数、PS MRT、DDS、pass 采集） |
| `test_features` | 测试可执行文件 | `tests/test_features.cpp` | 离线特性测试（导出导入、便携/自启、Logger 轮转、SingleInstance IPC、D-Bus、CursorOverlay、多屏、4 语言） |

> 注意：`legacy/v03/` 已完全移出 `CMakeLists.txt`，仅作历史归档保留。

---

## 2. 模块清单

### 2.1 启动入口与调度（`src/ws/main.cpp`、`src/core/host/host_app.*`）
- **GL 上下文要求**：`src/ws/main.cpp` 在构造 `QApplication` 之前全局设置 `QSurfaceFormat` 为 **OpenGL 4.3 Core Profile**（`swapInterval=1`）。
- **环境修复**：调用 `ensureXAuthority()` 自动补全 `XAUTHORITY`，并在 `QT_QPA_PLATFORM` 未显式指定且 `DISPLAY` 非空时默认设为 `xcb`，确保 Qt `winId()` 为真实 X11 窗口 ID。
- **崩溃状态恢复**：`ws::installSignalHandlers()` 安装信号处理器；`ws::cleanStaleActiveScaleState()` 在启动早期清理异常退出遗留的 `_NET_WM_STATE_BELOW`。
- **模式分发**：
  - 无参数 / `--tray`：经 `ws::SingleInstance` 去重（支持 `--allow-multiple`）后启动 `ws::ui::MainWindow` 与 `ws::DBusService`。
  - `--ipc <CMD>`：向运行中 GUI 实例发送本地 socket 控制命令；`--portable` 开启便携模式。
  - `--scale` / `--windowed` / `--window` / `--chain` / `--scale-mode` / `--multi-monitor` / `--3d-game` 等 CLI 选项：走 `ws::runScaling()`。
  - 诊断与测试入口：`--list`、`--dump-config`、`--ui-smoke`、`--selftest`、`--p1-selftest`、`--shortcut-selftest`、`--touch-selftest`、`--screenshot-selftest`、`--crash-selftest`。

### 2.2 捕获层（`src/capture.*`、`src/core/capture/x11_source.*`）
- **`X11CaptureEngine`**（`src/capture.h`）：底层 X11 枚举、窗口属性（标题 / `WM_CLASS` / 几何 / 活动窗口）与 `XCompositeNameWindowPixmap` + `XShmGetImage` 封装。
- **`X11Source`**（`src/core/capture/x11_source.h`）：
  - 在 `X11CaptureEngine` 之上引入 `XDamage` 脏区事件门控与 `DuplicateFrameMode`（`Dynamic` / `AlwaysCheck` / `Never`）重复帧内容检测；支持 `setCaptureTitleBar()` 连同 WM 边框捕获并提供 `clientOffset()`。
  - **裁剪实现（GAP-003）**：`setCropMargins()` 仍在底层按整窗尺寸抓 SHM（避免 X11 sub-rect `BadMatch`），随后拷贝目标子矩形到输出 `QImage`，同时将裁剪边距传给 `RenderGLWidget` 用于坐标反向映射。

### 2.3 MagpieFX-GLSL 效果引擎（`src/core/magpiefx/`）
完整实现参见 [MAGPIEFX-GLSL.md](MAGPIEFX-GLSL.md)：
- **`effect_desc.h` / `expr.{h,cpp}` / `parser.{h,cpp}`**：完整解析与校验（含 `//!CAPABILITY FP16`、PS 多 `//!OUT` MRT、`//!SOURCE ...dds` 贴图加载，内置 `effects/` 117 个效果（其中 112 个经 `tools/hlsl2glsl.py` 移植自原版 Magpie，附带 17 个 `.dds` 查表贴图）+ 用户覆盖目录 `~/.local/share/windowScaling/effects/`）。
- **`compiler.{h,cpp}` / `shader_cache.{h,cpp}`**：默认包装为 GLSL 4.30 Compute Shader，对带 `//!CAPABILITY FP16` 的效果优先经 `glslangValidator -G --target-env opengl` 编译为 GLSL 450 + `GL_EXT_shader_explicit_arithmetic_types_float16` 的 OpenGL SPIR-V（`glShaderBinary` / `glSpecializeShader`，显式 uniform location 与 sampler binding；可通过 `WSCALING_DISABLE_FP16=1` 关闭，失败自动回退到 FP32 GLSL 4.30），支持并行编译、参数常量折叠以及磁盘缓存（FP32 `glProgramBinary` `.bin` + SPIR-V 字节码 `.spv`）。
- **`effect_drawer.{h,cpp}` / `pipeline.{h,cpp}`**：管理纹理（含 `.dds` 贴图加载）、采样器、多 pass `glDispatchCompute`、就地 `resize()`（`DEBT-005`）、SPIR-V 显式 location 绑定与 `EffectStage::fp16` 状态记录、`capturePassOutputs()` 与双缓冲 `GL_TIME_ELAPSED` 计时。

### 2.4 宿主会话、呈现与系统服务（`src/core/host/`）
- **`HostSession`**（`host_session.{h,cpp}`）：编排 `X11Source`、`Injector`、`RenderView`、`ws::Shortcuts`、`ws::ScreenInhibitor`（D-Bus 防息屏）及目标窗存活看门狗。
- **`RenderView` & `RenderGLWidget`**（`render_view.{h,cpp}`）：
  - 支持 `Fit` / `Integer` / `Stretch` 呈现模式、9 宫格输出对齐、`monitor_helper.{h,cpp}` 多显示器范围策略、`is3DGameMode` 指针限制、`minFrameRate` 低频 GPU 保活、双缓冲 PBO 异步纹理上传（`GL_PIXEL_UNPACK_BUFFER`）、顶部三态工具栏、HUD 离屏 `QImage` 缓存与 `ws::CursorOverlay` 自绘高清光标（`libXfixes` + 回退箭头）。
  - 计算链路输出到屏幕呈现使用精确 `GL_TEXTURE_FETCH_BARRIER_BIT` 内存屏障，结合静态画面优化（`DEBT-002`）跳过无新帧时的整条效果链，仅支持鼠标移动时纯叠加层快路径。
- **`ws::Shortcuts`**（`shortcuts.{h,cpp}`）：独立 `Display*` 连接上的根窗口 `XGrabKey` 监听与冲突检测。
- **`ws::Screenshot`**（`screenshot.{h,cpp}`）：PNG 截图（Magpie 语义模板/去重/回落）及 `saveDds()` 中间 pass 导出。
- **`ws::Logger` / `ws::SingleInstance` / `ws::DBusService`**：线程安全轮转日志（`ws.log`）、本地 IPC 单实例与 `org.windowscaling.Service` (`/org/windowscaling/Control`) D-Bus 接口。
- **`state_guard.{h,cpp}` & `config.{h,cpp}` / `display_options.h`**：残留状态恢复守卫（`handleFatalSignal()` 异步信号安全）与 CLI/Profile 换算。

### 2.5 输入与焦点控制（`src/p0/injector.{h,cpp}`）
`Injector` 同时服务于 `ws` 与 `p0-scaling`：
- **协议直投与子窗口缓存**：以 `XSendEvent(..., propagate=False, ...)` 向目标/子窗口直投，缓存最近命中的深度子窗口以跳过逐帧 `XQueryTree`，并在按下前剥离按钮掩码且替换服务器时间戳。
- **单点与多点触控**：`WA_AcceptTouchEvents` 处理单指点击/拖拽及双指右键、双指纵向滚轮与双指捏合窗口缩放手势。
- **层级与焦点守护**：通过 `_NET_WM_STATE_BELOW`、`XRestackWindows` 和按需 `XSetInputFocus` 让游戏窗口保持焦点不挂起，同时绝不覆盖放大窗口。

### 2.6 配置持久化与匹配（`src/core/settings/`）
- **`settings.{h,cpp}`**：读写 `$XDG_CONFIG_HOME/windowScaling/config.json`（原子写入 `QSaveFile`），管理全局设置、`shortcuts`、12 条内置 `scalingModes` 预设（含 `kPresetVersion` 自动备份迁移 `config.json.bak-v1`）及 `profiles`。
- **`profile_matcher.{h,cpp}`**：读取目标窗口 `WM_CLASS` 与 `_NET_WM_PID -> /proc/<pid>/exe` 可执行文件名，支持 `*` 通配符双匹配（未命中回落 `profiles[0]`）。

### 2.7 图形界面与控制器（`src/ui/`）
- **`MainWindow`**：左侧导航 + 5 页堆叠窗口 + 系统托盘（`QSystemTrayIcon`）+ 空闲态全局热键。
- **5 个页面**：
  - `HomePage`：目标窗口列表、立即放大/停止、倒计时延迟捕获、全局快捷键录制（`ShortcutControl`）、截图目录/模板与高级开关。
  - `ScalingModesPage`：模式增删改、效果链增删排序、逐效果缩放弹窗（`ScaleDialog`）与参数动态表单弹窗、`恢复内置预设`。
  - `ProfilePage`：按 `WM_CLASS` / 进程名配置独立缩放模式、启动行为、窗口化倍率、裁剪边距、对齐与限帧。
  - `SettingsPage`：中英语言切换、跟随系统/浅色/深色主题、托盘常驻、打开配置目录。
  - `AboutPage`：版本、离屏探测到的 `GL_RENDERER`、捕获模式、效果数量与扫描耗时。
- **`ScalingController`**：封装 `HostSession` 与 8ms 帧调度定时器，将会话生命周期与主窗口/托盘解耦。
- **`ui_smoke.{h,cpp}`**：`--ui-smoke <dir>` 自动渲染并导出 5 个页面的 PNG 截图供验收。

---

## 3. 关键设计不变量（修改代码前必读）

1. **输入通道不走 `XWarpPointer` / `XTest`**：在 KWin/Wayland + XWayland 上这两者实测不产生任何事件；详见 [INPUT-CHANNEL-PROBE.md](INPUT-CHANNEL-PROBE.md)。
2. **X11 宏污染防护**：`<X11/X.h>` 定义了 `#define Always 2` 与 `#define None 0L`，引用 Xlib 的头文件或实现文件在需要时必须 `#undef Always`（参见 `render_view.h` / `render_view.cpp`）。
3. **致命信号处理器严禁调用 Xlib / Qt / malloc**：`handleFatalSignal()` 只能做异步信号安全的 `write` + `_exit(128+sig)`；窗口层级回滚统一交给下次启动时的 `cleanStaleActiveScaleState()`。
4. **窗口化/全屏热切换重用捕获源**：`HostSession::applyDisplayMode()` 切换窗口标志会重建原生窗口和 GL 上下文，`RenderGLWidget::initializeGL()` 需重置 GL 对象并标记 `m_chainDirty = true`，但 `m_source`（`X11Source`）保持不关闭不重启。
5. **头文件与 `.gitignore` 规则**：`CMakeLists.txt` 使用 `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)` 自动收集 `src/core/*` 和 `src/ui/*`；注意 `.gitignore` 中针对 Qt UIC 生成头文件的 `ui_*.h` 规则必须保留 `!src/ui/ui_*.h` 例外，否则 `ui_smoke.h` 与 `ui_strings.h` 会被忽略。
