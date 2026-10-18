# KNOWN-ISSUES —— v0.4 已知缺陷台账

> 建立时间：2026-10-18
> 适用版本：分支 `v0.4-magpie`（`bin/ws`，commit a62411d 及之后）
> 用户结论：**"现在能用了，但是不稳定，暂且先这个样子"** → 本文件把当前所有已知缺陷逐条定性，
> 供下一轮修复按优先级取用。凡是"未验证"的条目一律标明，不写成已实现。

分级：**P0** 影响基本可用性 / **P1** 功能缺失但可绕过 / **P2** 体验与工程债。

---

## 一、P0 —— 输入层（用户实测"不稳定"的主因）

### BUG-001 点击偶发无效，部分按钮需要"双击"才生效
- **现象**：放大后单击游戏内按钮无反应，快速点两次才生效；不同按钮表现不一致。
- **已排除**（有日志证据）：
  - 不是事件没送达：`WS_INPUT_DEBUG=1` 全程 `ok=1 dropped=0 redirected=0`；
  - 不是渲染卡顿：`render=62~65 fps`、`frame=0.49~1.01 ms`；
  - 不是投递窗口搞错：`XSendEvent` 返回 1 表示目标窗口确实有客户端选择了该掩码。
- **已修但未彻底解决**：
  - 每 500ms 无条件 `XSetInputFocus` → 改为"仅当焦点不在游戏窗口时才设置"（会让 Wine 侧反复收到
    焦点变化，典型表现就是"第一次点击只用来激活窗口"）。
  - 按键事件前补发 `MotionNotify`；`XSendEvent` 失败时下探最深子窗口重投；`ButtonRelease` 的
    `state` 按 X 协议置位自身按钮。
- **仍存的候选根因**（按可能性排序，均**未证伪**）：
  1. **游戏读的是真实指针位置而不是事件坐标**（`XQueryPointer`/`GetCursorPos`）。我们注入的
     事件坐标正确，但真实指针还停在缩放窗上，于是"落点判定"用的是旧位置。
  2. **Wine/游戏侧对 `send_event=True` 的合成事件处理不完整**（部分路径丢弃或只走 hover）。
  3. **游戏用 XInput2 raw input** 取指针，核心事件只够驱动 UI 高亮。
  4. Steam 覆盖层（本例 `WM_CLASS=steam_app_2899760`）拦截了首次点击。
- **计划修复（下一条主线）**：改走"真实输入"路线 —— 缩放窗输入穿透 + XInput2 原始位移维护虚拟光标
  + 每帧把真实指针搬进游戏窗口对应坐标 + 自绘光标。**可行性已实测**：在目标窗位于指针下时，
  真实鼠标 187 次移动 + 3 次点击 100% 落到目标窗口，覆盖层 0 次。

### BUG-002 鼠标移动"不灵敏"
- **现象**：光标跟手性差、移动有滞后感。
- **证据**：日志里 27 秒内只注入了约 400 条 motion（≈15 Hz），远低于显示刷新率。
- **原因（未证伪）**：注入只发生在 Qt 的 `mouseMoveEvent` 上，Qt 会把高频移动事件合并；
  叠加每次移动都要走一遍 X 往返。
- **计划**：改为固定 120 Hz 的独立运动泵（保存最近一次虚拟坐标，定时泵送），或随"真实输入"
  路线一起改为读 XInput2 原始位移。

### BUG-003 每次按下都打印 `This plugin supports grabbing the mouse only for popup windows`
- **原因**：`RenderGLWidget::mousePressEvent` 调用了 `grabMouse()`，xcb 插件不允许非 popup 顶层窗
  显式抓取；全屏窗本身已覆盖整屏，无需显式抓取。
- **影响**：无功能影响，但污染日志、掩盖真正的错误。
- **修复**：删掉 `grabMouse()/releaseMouse()`，依赖 X 的隐式抓取。

---

## 二、P1 —— 功能缺口（界面/配置里"能存能编辑"，但渲染层未消费）

| 编号 | 缺口 | 现状 | 说明 |
|---|---|---|---|
| GAP-001 | 每个效果的缩放类型/倍率（适应/填充/倍数/绝对像素） | 可编辑、可保存，**不影响画面** | `magpiefx::Pipeline` 只对链末自动追加的 Bicubic 用 Fit/Fill |
| GAP-002 | 窗口化放大（含初始倍率、拖拽、边框） | 未实现 | 宿主只有全屏 Fit / Integer |
| GAP-003 | 自定义裁剪（左/上/右/下 px） | 可编辑保存，未参与捕获与映射 | 需同时改捕获矩形与鼠标/触控映射 |
| GAP-004 | 帧率限制 / 最大帧率 | 可编辑保存，未生效 | 渲染循环固定 60Hz 定时器 |
| GAP-005 | 输出画面位置（九宫格对齐） | 可编辑保存，未生效 | 目前固定居中 |
| GAP-006 | 全局热键（4 个） | 只有界面录制与保存，**未注册** | 放大中仍是 Esc/F1/F2/F3；旧实现在 `main.cpp` 的 XGrabKey 是坏的（已在 AGENTS.md 记录） |
| GAP-007 | 触控屏映射 | 未实现 | 候选方案：XInput2 `Coordinate Transformation Matrix`（本机 `xwayland-touch` 属性可读写，已实测） |
| GAP-008 | 截图（快捷键 / 目录 / 文件名模板） | 未实现 | 旧实现有截图但无视设置 |
| GAP-009 | 性能看板做成可开关的悬浮窗 | 目前恒显在 HUD 左上角 | 需 F1 之外的"工具栏"概念 |

---

## 三、P1 —— 未验证项（**不能当作已实现**）

| 编号 | 项 | 状态 |
|---|---|---|
| UNV-001 | 放大中按 Esc 返回主窗口（而非退出进程） | 代码链路已接，**无人工实测**（无法合成真实按键） |
| UNV-002 | 托盘菜单各项点击 | 托盘可用，菜单项**未实测** |
| UNV-003 | 关闭主窗口隐藏到托盘、托盘再唤出 | 只有代码保证 |
| UNV-004 | 全局热键录制后的实际触发 | 未注册，无从验证 |
| UNV-005 | 真实 GPU（Intel Arc A770）下的异步 `GL_TIME_ELAPSED` 计时 | 开发环境只有 llvmpipe，走的是同步降级路径 |
| UNV-006 | 多显示器 | 只支持主屏 |
| UNV-007 | 第三方效果放进 `~/.local/share/windowScaling/effects/` | 仅在单测里用临时目录验证过 |

---

## 四、P2 —— 稳定性与工程债

| 编号 | 问题 | 影响 |
|---|---|---|
| DEBT-001 | 进程被 `SIGKILL` 时游戏可能残留在 `_NET_WM_STATE_BELOW` | 恢复命令：`wmctrl -i -r 0x<窗口ID> -b remove,below` |
| DEBT-002 | 静态画面时仍每帧重跑整条效果链 | 抓帧已被 XDamage 门控到 0，但 GPU 仍在空转（省电项） |
| DEBT-003 | 每帧一次全帧 memcpy（SHM → QImage） | 1080p 约 8MB/帧；DRI3/dmabuf 零拷贝未做 |
| DEBT-004 | 硬性要求 GL 4.3 core（compute shader） | 只有 3.3 的环境无法运行，且无软件回退路径 |
| DEBT-005 | 效果链尺寸变化时整链 rebuild | 切模式/改尺寸有一次性卡顿 |
| DEBT-006 | 旧实现（`src/capture`、`input`、`shader_pipeline`、`overlay_window`、`main_window`、`bin/windowScaling`） | 已标注 legacy，不再演进；与新代码并存会增加理解成本，后续应移除 |
| DEBT-007 | `XShmCreateImage` 返回的 `XImage` 在本 Xwayland 上 `red/green/blue_mask` 全为 0 | 色序必须读 `visual->red_mask`；按 XImage 掩码判断会得到全白画面（已踩过） |

---

## 五、复现与诊断手册（给下一轮接手的人）

```bash
# 依赖当前桌面会话
export DISPLAY=:0
export XAUTHORITY=$(ls -t /run/user/1000/xauth_* | head -1)

# 列出可缩放窗口
./bin/ws --list

# 直接放大 + 输入诊断（失败必打印，成功每 100 条一条）
WS_INPUT_DEBUG=1 ./bin/ws --scale --window 0x<ID> --chain "Bilinear,CAS/CAS"

# 全量自检（无窗口，自带测试窗；覆盖捕获门控/尺寸重建/热键槽/目标消失退出）
./bin/ws --selftest
./bin/p0-scaling --selftest

# 效果引擎单测与效果调试
ctest --test-dir build -R magpiefx --output-on-failure
./bin/effects-probe --list
./bin/effects-probe --check CAS/CAS
./bin/effects-probe --run "Bilinear,CAS/CAS" --size 1280x720 --out /tmp/out.png

# 界面截图验收
./bin/ws --ui-smoke build/ui      # 产出 home/modes/profile/settings/about.png

# 卡在底层时的恢复
wmctrl -i -r 0x<窗口ID> -b remove,below
```

关键环境事实（实测，别再重复验证）：
- KWin 6.7.5 Wayland + Xwayland 24.1.14；屏幕 2560x1440，分数缩放 1.25（Qt 逻辑 2048x1152）。
- `XWarpPointer` 与 `XTestFake*` **不产生任何 X 事件**；唯一可用的注入通道是 `XSendEvent`。
- 缩放窗"输入形状置空"后，真实物理输入可以穿透到下层窗口（已人工验证）。
- XInput2 坐标变换矩阵在 `xwayland-pointer` / `xwayland-touch` 上可读可写。

---

## 六、下一轮修复顺序（建议）

1. **BUG-001 + BUG-002 + GAP-007 合并成一条主线**：真实输入层（穿透 + 原始位移虚拟光标 + 指针搬移
   + 自绘光标 + 触控矩阵）。这是"不稳定"的唯一根治办法，且可行性已实测。
2. **GAP-001**（每效果缩放类型）—— 让界面里的缩放设置真正生效，与 Magpie 语义对齐。
3. **GAP-006**（全局热键）—— 注册与冲突检测，替换现在"只录制不生效"的状态。
4. **GAP-002/003/004/005**（窗口化、裁剪、帧率限制、对齐）。
5. **DEBT-001/002/003**（残状态保护、静态不重跑、零拷贝）。
6. **DEBT-006**（删除 legacy 目录与旧二进制）。
