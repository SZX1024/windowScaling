# windowScaling

![windowScaling](docs/windowScaling-cover.svg)

面向 Linux（KDE Plasma 6 / Wayland + XWayland）的独立窗口超分辨率放大工具，灵感与语义对标 Windows 原版 [Blinue/Magpie](https://github.com/Blinue/Magpie)，重点面向 **Galgame / 视觉小说 / 二次元窗口**（Wine / Proton / XWayland 或原生 X11 窗口）。

> 当前主程序：`bin/ws`（v0.4.0）。  
> 旧版 v0.3 代码已归档至 `legacy/v03/` 并移出构建；P0 最小原型保留为 `bin/p0-scaling`。

---

## 核心特性

### 1. MagpieFX-GLSL 插件化超分引擎（OpenGL 4.30 Compute）
- **效果即文件插件**：每个效果为单个 `.glsl` 文件（`//!MAGPIE EFFECT` + `//!VERSION 1`），支持内置目录 `effects/` 与用户覆盖目录 `~/.local/share/windowScaling/effects/`。
- **34 个内置效果**：
  - 基础插值与后处理：`Bilinear`、`Bicubic`、`Lanczos`、`CAS/CAS`、`Deband`
  - 移植自原版 Magpie 的 29 个效果（通过 `tools/hlsl2glsl.py` 转换）：`Anime4K`（18 个：`Restore` / `Restore_Soft` / `Upscale` / `Upscale_Denoise`）、`CuNNy2`（9 个：`veryfast` / `faster` / `fast` / `3x12` / `4x12` / `4x16` / `4x24` / `4x32` / `8x32`）、`FSR`（2 个：`FSR_EASU` / `FSR_RCAS`）
- **12 条内置缩放模式预设**：`默认` + 11 条社区预设（带场景描述），支持逐效果配置 `Fit` / `Fill` / `Normal`（倍数）/ `Absolute`（绝对像素）以及自动生成参数面板（`float` / `int` / 布尔开关）；链末尺寸与渲染区不等时自动补 `Bicubic`。

### 2. 呈现、捕获与系统集成
- **全屏与窗口化双模式**：支持无边框置顶全屏，以及普通带边框可拖拽/等比缩放的窗口化模式（支持运行时热切换，复用同一捕获源与效果链）。
- **画面裁剪与九宫格对齐**：支持源窗口四边像素裁剪（`Left/Top/Right/Bottom`）及九宫格输出位置对齐（`topLeft` ~ `bottomRight`），帧率限制可设 `10–1000 FPS`。
- **XDamage 门控捕获**：通过 `XComposite + MIT-SHM + XDamage` 捕获目标客户区，静态画面不重复跑整条效果链（无 DAMAGE 扩展时自动回退定时抓取）。
- **顶部悬浮工具栏与性能看板（HUD）**：工具栏支持 `Off / Always / AutoHide` 三态（鼠标靠近屏幕顶部自动显示，离开 2 秒隐藏），提供停止、等比/整数倍切换、HUD 开关、截图、全屏/窗口化切换 5 个按钮；HUD 使用 `GL_TIME_ELAPSED` 展示逐 pass GPU 耗时与实时 FPS（软渲染下自动降级为同步测量并标注）。
- **无损超分截图**：直接从最终渲染纹理读回帧并写入 PNG，支持 Magpie 语义模板（`%WT%`、`%PN%`、`%Y%`、`%m%`、`%D%` 等）、重名去重与默认/回落目录。
- **配置档与托盘**：基于 `WM_CLASS` 与进程可执行文件名的双规则匹配，支持 Qt6 原生主题/深浅色、中英双语、系统托盘常驻、全局热键（`XGrabKey` + 冲突检测）以及崩溃后 `_NET_WM_STATE_BELOW` 残留自动清理（`active-scale.json`）。

---

## 已知边界与状态说明

详细功能对照与缺陷状态请以以下两份文档为准：
- 功能对照表：[docs/FEATURE-MATRIX.md](docs/FEATURE-MATRIX.md)
- 缺陷台账与未人工验证项：[docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md)

使用前需了解的关键边界：
- **输入注入（BUG-001 / BUG-002）**：在 KWin/Wayland + XWayland 下，`XWarpPointer` 与 `XTestFake*` 均不产生任何事件，当前采用 `XSendEvent` 直投（支持悬停、左/中/右键、拖拽、滚轮及单点触控）。多数窗口可用，但少数框架/Wine 环境可能偶发需要多点一次；Portal `RemoteDesktop.ConnectToEIS` 方案曾实现并验证通过，但因每次启动需人工点选系统授权框，已按用户决定撤回（研究记录见 [docs/INPUT-CHANNEL-PROBE.md](docs/INPUT-CHANNEL-PROBE.md)）。
- **显卡要求**：效果引擎依赖 **OpenGL 4.3 Core（Compute Shader）**，低于 4.3 的上下文会失败（当前无 3.3 渲染回退）。
- **显示器范围**：当前默认使用主屏幕（`primaryScreen()`），暂不支持多显示器自适应选择。
- **其它待完善项**：效果编译磁盘缓存、最终呈现 `Stretch` 模式、多点触控与自绘光标等尚未实现，详见 [docs/FEATURE-MATRIX.md](docs/FEATURE-MATRIX.md)。

---

## 环境依赖与构建

### 依赖项
- CMake >= 3.20，支持 C++20 的编译器（GCC / Clang）
- **Qt6**：`Core`、`Gui`、`Widgets`、`OpenGL`、`OpenGLWidgets`、`DBus`
- **X11 开发库（pkg-config）**：`x11`、`xcomposite`、`xext`、`xtst`、`gl`，以及可选的 `xdamage`（未检测到时运行时 `dlopen` 探测并回退定时抓取）
- 运行时需 **OpenGL 4.3 Core** 驱动及 **X11 / XWayland** 显示会话

### 编译

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
```

编译产物位于 `bin/`：
- `bin/ws` — 主程序（GUI / 托盘 / CLI 放大宿主）
- `bin/effects-probe` — MagpieFX-GLSL 效果离线探测、校验与基准工具
- `bin/p0-scaling` — P0 最小原型（仅用于验证基础捕获/输入链路）

---

## 快速上手

### 1. 启动图形界面或系统托盘

推荐使用根目录脚本 [`windowScaling.sh`](windowScaling.sh)（会自动探测 `XAUTHORITY`、`DISPLAY=:0` 并默认设置 `QT_QPA_PLATFORM=xcb`）：

```bash
./windowScaling.sh          # 启动主窗口
./windowScaling.sh --tray   # 启动后直接常驻系统托盘
```

也可直接调用 `bin/ws`：

```bash
./bin/ws
./bin/ws --tray
```

如需加入桌面应用菜单，可将 [`windowScaling.desktop`](windowScaling.desktop) 复制到 `~/.local/share/applications/`（安装前请确认其中的 `Exec=` 路径与本机仓库路径一致）。

### 2. 命令行直接放大

```bash
./bin/ws --list                                          # 列出可捕获窗口及 ID
./bin/ws --scale --window 0x4e00007                      # 按窗口 ID 全屏放大
./bin/ws --windowed --window "游戏标题片段"               # 按标题片段窗口化放大
./bin/ws --scale --chain "CuNNy2/CuNNy-4x12-NVL,CAS/CAS" \
         --set "CAS/CAS.sharpness=0.8" --hud on          # 自定义效果链与参数
./bin/ws --dump-config                                   # 打印当前生效配置并退出
```

全部可用参数可通过 `./bin/ws --help` 查看：

| 参数 | 说明 |
|---|---|
| `--tray` | 直接驻留系统托盘 |
| `--scale` | 直接全屏放大（配合 `--window`；缺省自动挑选活动/面积最大窗口） |
| `--windowed` | 直接以窗口化模式放大 |
| `--window <id\|标题片段>` | 指定目标窗口 |
| `--chain "A,B"` | 临时覆盖默认效果链 |
| `--set "效果.参数=值"` | 临时覆盖效果参数（可重复传入） |
| `--hud on\|off` | 初始 HUD 开关（默认 `on`） |
| `--no-damage` | 禁用 `XDamage` 门控，回退定时抓取 |
| `--seconds N` | 运行 N 秒后自动退出 |
| `--list` | 列出当前可捕获窗口 |
| `--dump-config` | 打印 `config.json` 解析/迁移后的配置 |

---

## 快捷键与工具栏

### 全局热键（可在主界面修改，支持冲突检测）

| 动作 | 默认快捷键 | 说明 |
|---|---|---|
| 全屏放大 / 停止 | `Ctrl+Alt+M` | 空闲时启动全屏放大，放大中再次按下退出 |
| 窗口化放大 / 停止 | `Ctrl+Alt+W` | 启动窗口化放大或退出 |
| 切换工具栏状态 | `Ctrl+Alt+D` | 在 `Off -> Always -> AutoHide` 之间循环 |
| 截屏 | `Ctrl+Alt+S` | 对最终超分输出帧截图并保存 PNG |

### 放大期间内置热键与悬浮工具栏

- **内置热键**：`Esc` 退出放大、`F1` 显隐 HUD、`F2` 循环内置缩放模式、`F3` 切换 Fit / 整数倍缩放。
- **顶部工具栏 5 按钮**：`停止`、`等比 / 整数`、`HUD`、`截图`、`全屏 / 窗口化`。

---

## 配置、预设与自定义效果

- **配置文件**：`$XDG_CONFIG_HOME/windowScaling/config.json`（默认 `~/.config/windowScaling/config.json`）。首次启动自动生成；若旧配置 `presetVersion < 2`，会自动备份为 `config.json.bak-v1` 并更新 12 条内置预设。
- **内置效果目录**：[`effects/`](effects/)
- **用户效果目录**：`~/.local/share/windowScaling/effects/`（同名效果会覆盖内置效果）
- **效果编写规格**：见 [docs/MAGPIEFX-GLSL.md](docs/MAGPIEFX-GLSL.md)
- **从原版 HLSL 效果移植**：参考 [`tools/hlsl2glsl.py`](tools/hlsl2glsl.py)
- **截图默认目录**：`~/Pictures/windowScaling`（不可写时回落至 `~/.config/windowScaling`）

---

## 测试、探测与排障

### 离线效果探测（`effects-probe`）

```bash
./bin/effects-probe --list
./bin/effects-probe --check CAS/CAS
./bin/effects-probe --run "Bilinear,CAS/CAS" --size 1920x1080 --out /tmp/out.png
./bin/effects-probe --run "CAS/CAS" --params CAS/CAS --set sharpness=0.8 --out /tmp/cas.png
```

### 测试与自检

```bash
# 运行 CTest 套件（magpiefx / fatal_handler 无需真实交互；其余项需要有效 DISPLAY）
ctest --test-dir build --output-on-failure

# 无显示环境下仅跑离线测试
ctest --test-dir build --output-on-failure -R "magpiefx|fatal_handler"

# 单项自检与界面截图验收
./bin/ws --selftest
./bin/ws --p1-selftest
./bin/ws --shortcut-selftest
./bin/ws --touch-selftest
./bin/ws --screenshot-selftest /tmp/ws-shot-test
./bin/ws --ui-smoke /tmp/ws-ui-smoke
```

### 常用诊断环境变量

| 变量 | 作用 |
|---|---|
| `WS_INPUT_DEBUG=1` | 向 `stderr` 输出鼠标/触控坐标映射与注入明细 |
| `WS_AUTO_SCALE=1` | 启用主窗口后台轮询前台窗口自动放大 |
| `WSCALING_SYNC_TIMING=0\|1` | 强制关闭或开启逐 pass `glFinish` 同步计时 |
| `WSCALING_MAX_FPS=N` | 覆盖渲染帧率上限（诊断用） |
| `WSCALING_DUMP_SHADERS=1` | 运行 `effects-probe --check` 时将生成的 GLSL 源码导出到 `/tmp/wsfx/` |
| `WSCALING_ALIGN_TEST=1` | 配合 `--selftest` 运行渲染层九宫格对齐/配方缩放自检 |

### 强杀恢复

若进程被 `SIGKILL` 强制结束，下次启动 `bin/ws` 会读取 `$XDG_RUNTIME_DIR/windowScaling/active-scale.json` 并自动撤销目标窗口的 `_NET_WM_STATE_BELOW`。也可手动恢复：

```bash
wmctrl -i -r 0x<窗口ID> -b remove,below
```

---

## 目录结构与文档索引

```text
windowScaling/
├── effects/                  # 34 个内置 MagpieFX-GLSL 效果（Anime4K / CuNNy2 / FSR / 基础效果）
├── src/
│   ├── ws/main.cpp           # bin/ws 主入口
│   ├── core/capture/         # XComposite + MIT-SHM + XDamage 捕获源（X11Source）
│   ├── core/magpiefx/        # MagpieFX-GLSL 解析、表达式求值、GLSL430 编译与多 pass 管线
│   ├── core/host/            # 放大会话、GL 呈现、工具栏/HUD、全局热键、截图、崩溃状态守卫
│   ├── core/settings/        # config.json 读写、12 条预设、WM_CLASS + 进程路径匹配
│   ├── ui/                   # Qt6 原生 5 页主界面、系统托盘与缩放控制器
│   ├── p0/                   # XSendEvent 输入注入器（被 ws 复用）与 P0 最小原型
│   ├── tools/                # effects-probe 命令行工具
│   └── capture.{h,cpp}       # 底层 X11 窗口枚举与 XComposite/SHM 封装
├── tests/                    # CTest 单元/集成测试（test_magpiefx.cpp）
├── tools/                    # hlsl2glsl.py 效果转换脚本与 X11/Wayland 输入探针
├── legacy/v03/               # 已废弃的 v0.3 旧实现（不参与构建）
├── reference/Magpie/         # 原版 Magpie 参考源码（gitignored）
├── docs/                     # 技术文档、规格与实验记录
├── windowScaling.sh          # 推荐启动脚本（自动设置 XAUTHORITY/DISPLAY/xcb）
└── windowScaling.desktop     # 桌面快捷方式模板
```

| 文档 | 内容 |
|---|---|
| [AGENTS.md](AGENTS.md) | 面向开发/AI 协作的架构事实、开发约束与构建测试规范 |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | v0.4 代码模块架构、数据流与核心机制详解 |
| [docs/FEATURE-MATRIX.md](docs/FEATURE-MATRIX.md) | 原版 Magpie 功能逐项对照与差距清单 |
| [docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md) | v0.4 缺陷台账、未验证项与诊断手册 |
| [docs/MAGPIEFX-GLSL.md](docs/MAGPIEFX-GLSL.md) | MagpieFX-GLSL v1 效果文件语法与引擎注入规范 |
| [docs/INPUT-CHANNEL-PROBE.md](docs/INPUT-CHANNEL-PROBE.md) | KWin/Wayland + XWayland 各输入通道实测结论 |
| [docs/PLAN-v0.4-magpie-parity.md](docs/PLAN-v0.4-magpie-parity.md) | v0.4 重构方案、里程碑与前期调研依据 |
| [docs/P0.md](docs/P0.md) | `bin/p0-scaling` 最小验证原型说明 |
| [docs/FINDINGS.md](docs/FINDINGS.md) | 早期 KWin 插件与覆盖层实验记录（历史归档） |
