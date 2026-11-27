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
| `effects_probe` | `bin/effects-probe` | `src/tools/effects_probe.cpp` | Headless 效果检查、跑链与计时工具 |
| `p0_scaling` | `bin/p0-scaling` | `src/p0/*`、`src/capture.*` | 早期最小验证原型 |
| `test_magpiefx` | 测试可执行文件 | `tests/test_magpiefx.cpp` | MagpieFX-GLSL 引擎单元/集成测试 |

> 注意：`legacy/v03/` 已完全移出 `CMakeLists.txt`，仅作历史归档保留。

---

## 2. 模块清单

### 2.1 启动入口与调度（`src/ws/main.cpp`、`src/core/host/host_app.*`）
- **GL 上下文要求**：`src/ws/main.cpp` 在构造 `QApplication` 之前全局设置 `QSurfaceFormat` 为 **OpenGL 4.3 Core Profile**（`swapInterval=1`）。
- **环境修复**：调用 `ensureXAuthority()` 在 KWin/Wayland 会话下自动补全 `/run/user/<uid>/xauth_*`。
- **崩溃状态恢复**：`ws::installSignalHandlers()` 安装信号处理器；`ws::cleanStaleActiveScaleState()` 在启动早期清理异常退出遗留的 `_NET_WM_STATE_BELOW`。
- **模式分发**：
  - 无参数 / `--tray`：启动 `ws::ui::MainWindow`（读取 `src/core/settings` 管理的 `config.json`）。
  - `--scale` / `--windowed` / `--window` / `--chain` 等 CLI 选项：走 `ws::runScaling()`。
  - 诊断与测试入口：`--list`、`--dump-config`、`--ui-smoke`、`--selftest`、`--p1-selftest`、`--shortcut-selftest`、`--touch-selftest`、`--screenshot-selftest`、`--crash-selftest`。

### 2.2 捕获层（`src/capture.*`、`src/core/capture/x11_source.*`）
- **`X11CaptureEngine`**（`src/capture.h`）：底层 X11 枚举、窗口属性（标题 / `WM_CLASS` / 几何 / 活动窗口）与 `XCompositeNameWindowPixmap` + `XShmGetImage` 封装。
- **`X11Source`**（`src/core/capture/x11_source.h`）：
  - 在 `X11CaptureEngine` 之上引入 `XDamage` 脏区事件门控（有 DAMAGE 扩展且开启时，仅在目标窗实际产生 damage 时抓取新帧；否则自动退回定时抓取）。
  - **裁剪实现（GAP-003）**：`setCropMargins()` 仍在底层按整窗尺寸抓 SHM（避免 X11 sub-rect `BadMatch`），随后拷贝目标子矩形到输出 `QImage`，同时将裁剪边距传给 `RenderGLWidget` 用于坐标反向映射。

### 2.3 MagpieFX-GLSL 效果引擎（`src/core/magpiefx/`）
完整实现参见 [MAGPIEFX-GLSL.md](MAGPIEFX-GLSL.md)：
- **`effect_desc.h`**：描述结构 `EffectDesc`、`EffectParameter`、`EffectTexture`、`EffectSampler`、`EffectPass`、`EffectOption`、`ScalingType`。
- **`expr.{h,cpp}`**：纹理尺寸表达式求值器（支持 `+ - * / ( )` 与 `INPUT_WIDTH` / `INPUT_HEIGHT` / `OUTPUT_*`）。
- **`parser.{h,cpp}`**：
  - `parseHeaderOnly()`：只解析到首个 `//!PASS` 之前，供 UI 列表秒开。
  - `parseEffectText()`：完整校验头、参数区间、纹理格式/读写规则、通道连续性。
  - `scanDefaultDirectories()`：依次扫描内置 `effects/` 与用户 `~/.local/share/windowScaling/effects/`（后者覆盖同名内置效果）。
- **`compiler.{h,cpp}`**：将通道体包装为 GLSL 4.30 Compute Shader，注入 `MF1..MF4`、`float2..uint4`、`GetInputSize()`、`GetOutputSize()`、`Rmp8x8()` 等兼容宏/函数，并维护生成源码行号到原始 `.glsl` 行号的错误映射。
- **`effect_drawer.{h,cpp}`**：管理单个效果的 `OUTPUT`/中间纹理、`Sampler`、uniform 与多 pass `glDispatchCompute`；支持 `resize()` 就地重建纹理并复用已编译 program（`DEBT-005`）。
- **`pipeline.{h,cpp}`**：串联整条效果链、逐级计算输出尺寸、链末尺寸不匹配时自动追加内置 `Bicubic(B=0, C=0.5)`，并使用双缓冲异步 `GL_TIME_ELAPSED`（软渲染器自动切换逐通道 `glFinish` 同步计时）统计各 pass GPU 耗时。

### 2.4 宿主会话、呈现与系统服务（`src/core/host/`）
- **`HostSession`**（`host_session.{h,cpp}`）：编排 `X11Source`、`Injector`、`RenderView`、`ws::Shortcuts` 及目标窗存活看门狗（250ms 轮询 `isTargetAlive()`）。
- **`RenderView` & `RenderGLWidget`**（`render_view.{h,cpp}`）：
  - 全屏模式使用 `Qt::Window | Qt::BypassWindowManagerHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus`；窗口化模式切为 WM 管理的常规置顶窗口并写入 X11 `WM_NORMAL_HINTS` `PAspect` 约束以锁定源画面宽高比。
  - 实现 9 宫格输出对齐（`OutputAlignment`）、`Fit` / `Integer` 呈现切换、基于绝对时间累积的限帧（`10–1000 FPS`）、顶部三态悬浮工具栏（`Off` / `Always` / `AutoHide`）与 HUD 性能看板。
  - 静态画面优化（`DEBT-002`）：无新帧且无工具栏/HUD 重绘需求时跳过整条效果链，只保留必要重绘。
- **`ws::Shortcuts`**（`shortcuts.{h,cpp}`）：独立 `Display*` 连接上的根窗口 `XGrabKey` 监听，自动展开 `NumLock/CapsLock` 修饰变体、检测 `BadAccess` 冲突并通过 `QSocketNotifier` 消费 `XNextEvent`。（`hotkeys.{h,cpp}` 为早期 F2/F3 过渡封装，标注待退场。）
- **`ws::Screenshot`**（`screenshot.{h,cpp}`）：从最终渲染纹理 `glGetTexImage` 读帧保存 PNG，完整复刻 Magpie 文件名模板语法、非法字符替换为 `_`、重名自动递增及回落目录逻辑。
- **`state_guard.{h,cpp}`**：维护 `$XDG_RUNTIME_DIR/windowScaling/active-scale.json` 与崩溃日志路径；配合 `host_app.cpp` 中纯异步信号安全的 `handleFatalSignal()`（仅 `write` + `_exit`），避免崩溃处理器里调用 Xlib 引发二次崩溃。
- **`config.{h,cpp}` & `display_options.h`**：CLI 配置模型转换与 Profile -> `HostSession::Setup` 共享换算。

### 2.5 输入与焦点控制（`src/p0/injector.{h,cpp}`）
`Injector` 同时服务于 `ws` 与 `p0-scaling`：
- **协议直投**：将 `RenderGLWidget` 换算后的源窗口客户区坐标（含裁剪偏移）以 `XSendEvent(..., propagate=False, ...)` 注入目标窗口，并在顶层窗口不接收对应 mask 时自动向深层子窗口重试。
- **状态位与时间戳修正**：发送按下前补齐的 `MotionNotify` 及 `ButtonPress` 时剥离当前按住按钮位（修复部分框架误判为拖动而需要双击的问题），并使用从 `PropertyNotify` 取得的服务器时间基准替代 `CurrentTime(0)`。
- **单点触控**：`WA_AcceptTouchEvents` 捕获首根触点并映射到 `Button1` 语义（开关关闭时补发 `ButtonRelease` 防止卡键）。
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
