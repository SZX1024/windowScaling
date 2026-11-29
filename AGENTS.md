# AGENTS.md — windowScaling 工程协作指南

> 当前版本：v0.4.0 ｜ 主构建目标：`bin/ws`  
> 先读本文件，再改代码。任何功能声称与现状核对，均以源码与测试为准。

---

## 1. 项目定位与当前状态

**windowScaling** 是运行在 Linux（重点针对 **KDE Plasma 6 / Wayland + XWayland**）下的独立窗口超分辨率放大工具，语义对标 Windows 原版 `Blinue/Magpie`，面向 Galgame / 视觉小说 / 二次元游戏窗口。

- **当前主实现**：`bin/ws`（`src/ws/main.cpp` + `src/core/*` + `src/ui/*` + `src/p0/injector.*` + `src/capture.*`）。
- **已归档旧代码**：`legacy/v03/`（v0.3 覆盖层旧实现，已移出 `CMakeLists.txt`，**不要修改也不要重新接入构建**）。
- **参考源码**：`reference/Magpie/`（Windows 原版 v0.13.0，仅作只读对照参考，已被 `.gitignore` 忽略）。
- **当前真实状态**：核心链路与全部 12 条 Magpie 预设、117 个内置效果、多显示器、磁盘缓存及 SPIR-V FP16 优化已可用；剩余已知边界为 `XSendEvent` 在极少数框架下的偶发双击需求以及部分硬件入口待人工实机复核，详情见：
  - 功能对照：[docs/FEATURE-MATRIX.md](docs/FEATURE-MATRIX.md)
  - 缺陷台账：[docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md)
  - 模块架构：[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)

---

## 2. 必须遵守的架构事实与不变量（实测结论，勿重复踩坑）

### 2.1 输入与 Wayland / XWayland 约束
1. **`XWarpPointer` 与 `XTestFake*` 在本机 KWin/Wayland + XWayland 下无效**：前者只改 X 内部记账不产生事件，后者被合成器完全丢弃（详见 [docs/INPUT-CHANNEL-PROBE.md](docs/INPUT-CHANNEL-PROBE.md)）。**不要再尝试基于这两者的方案。**
2. **当前输入通道为 `XSendEvent`（`propagate=False`）**：通过 `src/p0/injector.{h,cpp}` 向目标游戏窗口或其子窗口直投，按下前剥离对应按钮掩码并用服务器时间戳基准替代 `CurrentTime(0)`。
3. **Portal `RemoteDesktop.ConnectToEIS` + `libei` 曾实现并验证通过，但已按用户决定撤回**（commit `f858516`），原因是每次启动需人类点系统授权弹窗。除非用户明确要求重启该路线，否则不要重新引入。
4. **不要在 `RenderGLWidget` 中调用 `grabMouse()` / `releaseMouse()`**（`BUG-003` 已修，全屏窗依赖隐式抓取即可）。

### 2.2 焦点、窗口层级与多模式切换
1. **全屏模式**：`Qt::Window | Qt::BypassWindowManagerHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus`，配合目标窗 `_NET_WM_STATE_BELOW`、`XRestackWindows` 和按需 `XSetInputFocus` 保持游戏前台焦点不挂起。
2. **窗口化模式**：带边框可缩放窗口（`PAspect` written to `WM_NORMAL_HINTS` + `resizeEvent` 兜底）；仅在指针进入画面内容区时将焦点交还游戏，离开时保留给本窗口以便拖拽或操作工具栏。
3. **运行中切换全屏 <-> 窗口化**：`setWindowFlags()` 会重建原生窗口与 OpenGL 上下文，`RenderGLWidget::initializeGL()` 必须清理并重建所有 GL 资源及标记 `m_chainDirty = true`，但**不能重启 `X11Source` 捕获源**。

### 2.3 信号安全与崩溃恢复
1. **致命信号处理器禁止调用 Xlib / Qt / `malloc`**（`DEBT-002`）：`src/core/host/host_app.cpp` 中的 `handleFatalSignal()` 只允许执行异步信号安全的 `::write` 和 `::_exit(128 + sig)`。
2. **`_NET_WM_STATE_BELOW` 残留清理**：放大期间写 `$XDG_RUNTIME_DIR/windowScaling/active-scale.json`；若被强杀或崩溃，下次启动 `main()` 会立即调用 `ws::cleanStaleActiveScaleState()` 自动清理。

### 2.4 OpenGL 与 MagpieFX-GLSL 引擎
1. **强制 OpenGL 4.3 Core Profile**：`src/ws/main.cpp` 在构造 `QApplication` 前设置了全局 `QSurfaceFormat(4.3, CoreProfile)`；引擎使用 GLSL 4.30 Compute Shader，无 3.3 回退。
2. **效果格式规范**：所有内置/用户效果严格遵守 [docs/MAGPIEFX-GLSL.md](docs/MAGPIEFX-GLSL.md)（`//!MAGPIE EFFECT` + `//!VERSION 1`）。修改或移植效果请使用 `tools/hlsl2glsl.py` 与 `bin/effects-probe` 验证，不要把效果逻辑硬编码回 C++。
3. **计时行为**：真实 GPU 使用双缓冲异步 `GL_TIME_ELAPSED`；软件渲染器（`llvmpipe`/`softpipe`/`swrast`）下自动降级为逐 pass `glFinish` 同步测量（可用 `WSCALING_SYNC_TIMING=0/1` 覆盖）。
4. **OpenGL SPIR-V FP16 路径**：具备 `GL_ARB_gl_spirv` 与 `glslangValidator` 时，带 `//!CAPABILITY FP16` 的效果编译为 `GL_EXT_shader_explicit_arithmetic_types_float16` SPIR-V 字节码并缓存为 `.spv`（可用 `WSCALING_DISABLE_FP16=1` 关闭，失败自动回退 FP32 GLSL 4.30）。**不变量**：Mesa 26.2.7 对 `GL_ARB_gl_spirv` 链接出的程序调用 `glGetProgramiv(..., GL_PROGRAM_BINARY_LENGTH)` 会发生空指针段错误，因此 SPIR-V 程序**严禁**走 `glProgramBinary`（`.bin`），必须走 `.spv` 字节码缓存。
5. **Mesa Iris / DG2 寄存器零溢出不变量**：`tools/hlsl2glsl.py` 在转换阶段执行 2-tap 活跃区间拆分与 uniform 基本块围栏（禁止回退给大核 `Anime4K` 注入 `//!CAPABILITY FP16`），以维持 `SIMD16` 与 `0:0 spills`。修改转换器后需跑 `python3 tools/hlsl2glsl.py --verify`。

---

## 3. 代码库目录导航

| 路径 | 职责 |
|---|---|
| `src/ws/main.cpp` | `bin/ws` 主入口（参数解析、GL Format、信号与残留清理、GUI/CLI 分发） |
| `src/core/capture/` | `X11Source`：基于 `XComposite` + `MIT-SHM` + `XDamage` 门控与裁剪抓帧 |
| `src/core/magpiefx/` | `EffectDesc`、`expr`、`parser`、`compiler`、`ShaderCache`、`EffectDrawer`、`Pipeline`（静态库 `magpiefx`） |
| `src/core/host/` | `HostSession`、`RenderView`/`RenderGLWidget`、`CursorOverlay`、`MonitorHelper`、`ScreenInhibitor`、`ws::Shortcuts`、`ws::Screenshot`、`Logger`、`SingleInstance`、`DBusService`、`state_guard`、`host_app` |
| `src/core/settings/` | `AppSettings`（`config.json` 读写/12 条内置预设/迁移）与 `profile_matcher`（`WM_CLASS` + `/proc/<pid>/exe`） |
| `src/ui/` | Qt6 5 页主窗口（主页/缩放模式/配置档/设置/关于）、系统托盘、`ScalingController`、`ui_smoke` |
| `src/p0/` | `Injector`（`ws` 复用的 X11 事件/焦点/层级控制器）与 `p0-scaling` 原型 |
| `src/capture.{h,cpp}` | `X11CaptureEngine` 底层窗口列表与 SHM 抓取 |
| `src/tools/effects_probe.cpp` | `bin/effects-probe` 离线效果探测、编译检查（含 `--check-all` / `--jobs`）与跑链工具 |
| `effects/` | 117 个内置 `.glsl` 效果与 17 个 `.dds` 查表贴图（含 112 个自原版 Magpie 移植的效果及原版基础效果） |
| `tests/` | `test_magpiefx.cpp`（效果解析/缓存/MRT/SPIR-V FP16 等）与 `test_features.cpp`（离线特性集成测试） |
| `tools/` | `hlsl2glsl.py`（HLSL->GLSL 转换与回归校验工具）及 `spike_*.cpp` 探测工具 |
| `docs/` | 架构、规格、功能矩阵、缺陷台账与实测记录 |
| `legacy/v03/` | v0.3 废弃代码归档（不参与编译） |

---

## 4. 构建、运行与测试命令

```bash
# 配置与全量编译
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8

# 运行全量 CTest（shortcut/touch/screenshot/windowed_crop 需要可用 DISPLAY）
ctest --test-dir build --output-on-failure

# 无显示环境（仅离线测试）
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure -R "magpiefx|features|fatal_handler"

# 效果库检查与基准
./bin/effects-probe --list
./bin/effects-probe --check CAS/CAS
./bin/effects-probe --run "CuNNy2/CuNNy-4x12-NVL,CAS/CAS" --size 1920x1080 --out /tmp/out.png
./bin/effects-probe --run "Anime4K/Anime4K_Restore_VL,CAS/CAS" --input-size 1920x1080 --size 3840x2160 --out /tmp/out4k.png

# 独立自检 / UI 冒烟
./bin/ws --dump-config
./bin/ws --selftest
./bin/ws --p1-selftest
./bin/ws --shortcut-selftest
./bin/ws --touch-selftest
./bin/ws --screenshot-selftest /tmp/ws-shots
./bin/ws --ui-smoke /tmp/ws-ui
```

---

## 5. 编码与工程约定

- **语言与编译选项**：C++20 + Qt6（`AUTOMOC ON`）；`ws` 目标开启 `-Wall -Wextra`，修改后需保证零新增编译告警并通过相关测试。
- **CMake 文件收集**：`src/core/magpiefx/*` 与 `src/core/{capture,host,settings}/*`、`src/ui/*` 均使用 `GLOB ... CONFIGURE_DEPENDS`，新增源码需确保不重名且不把 `src/core/magpiefx` 重复加入 `ws`。
- **X11 宏冲突处理**：同时包含 Qt 枚举与 `<X11/Xlib.h>` / `<X11/X.h>` 时，必须在 include X11 头文件之后 `#undef Always`（或避免与 `None` 冲突）。
- **`.gitignore` 注意事项**：`ui_*.h` 规则用于屏蔽 UIC 产物，必须保留 `!src/ui/ui_*.h` 例外，确保 [`src/ui/ui_smoke.h`](src/ui/ui_smoke.h) 与 [`src/ui/ui_strings.h`](src/ui/ui_strings.h) 被 Git 正常追踪。
- **调试/临时产物不要留在根目录**：临时截图、`.o`、测试可执行文件请放到 `/tmp/`，不要污染仓库根目录或 `bin/`。
- **同步更新文档**：新增 CLI 参数、配置字段、内置效果或修复 `KNOWN-ISSUES.md` 中的问题时，需同步更新 `README.md`、`docs/FEATURE-MATRIX.md`、`docs/KNOWN-ISSUES.md` 或 `docs/ARCHITECTURE.md`。
