# KNOWN-ISSUES —— v0.4 缺陷台账

> 建立：2026-10-18；最后更新：2026-11-28（v0.4 特性补齐与 Mesa/GLSL GPU 性能优化之后）
> 适用：分支 `master`，主程序 `bin/ws`（v0.4.0）
> 图例：✅ 已修并验证 ／ ⚠️ 部分完成（写清边界）／ ⏳ 未做 ／ 🧪 仅代码链路，需人工验证
> **原版 Magpie 功能逐项对照（含效果库差距与未实现清单）见 `docs/FEATURE-MATRIX.md`。**

---

## 一、P0 输入层（"不稳定"的根因，仍未根治）

### BUG-001 点击偶发无效，部分按钮需要"双击" ⚠️
**现象**：放大后单击游戏内按钮无反应，快速点两次才生效。

**已排除**（有日志证据）：事件确实送达（`ok=1 dropped=0`）、渲染不是瓶颈（62–65 fps / 0.5 ms）、
投递窗口没搞错（`XSendEvent` 返回 1）。

**已修**：焦点抖动（每 500ms 无条件 `XSetInputFocus` → 仅按需）、按键前补发 MotionNotify、
顶层失败下探子窗口重投、`ButtonRelease` 的 `state` 按协议置位。

**新增关键证据（2026-10-18 第二轮）**：用 `XSendEvent` 直投一个 **Tk 测试窗口**（对方确实选择了
`ButtonPressMask`、`XSendEvent` 返回成功），**Tk 依然不触发绑定**。这与候选根因 2 一致 ——
接收方对 `send_event=True` 的合成事件处理不完整，不是我们发错。

**已定位并修复的确定性成因（2026-10-18 第三轮，用户反馈"非常稳定地需要双击"）**：
`button()` 为了同步落点先发一条 `MotionNotify`，但直接把 Qt 的 `buttons()` 透传出去 ——
**按下事件里 `buttons()` 已经包含该键**，于是先发出了一条 `state=Button1Mask` 的移动事件。
接收方据此认为"拖动已开始"，把随后的 `ButtonPress` 当成重复按下丢弃，必须再点一次才生效。
修复：按下前的 Motion 与按下事件都用 `state & ~按钮位`，松开前保持置位；同时把事件的
`time` 从恒定的 `CurrentTime(0)` 改成真实服务器时间（启动时用 `PropertyNotify.time` 取基准）。
验证：自建接收窗逐条打印 `Motion(0x0) → Press(0x0) → Motion(0x100) → Release(0x100)`，
time 非 0。**是否彻底解决仍需用户真机确认**。

**结论**：合成事件路线是**兼容性赌博**，不可能靠调试做到 100%。根治方案见下。

### 真实输入层：已实现并验证，最终**按用户决定移除**（2026-10-18）
- 探测结论：本机只有 **portal `RemoteDesktop.ConnectToEIS` + libei** 能产生游戏会接受的真实事件；
  `XWarpPointer`、`XTestFake*`、直连 KWin 的 EIS socket 全部无效（详见 `docs/INPUT-CHANNEL-PROBE.md`）。
- 已实现并真机验证：EIS 注入后测试窗在精确坐标收到真实 `MotionNotify`/带 `Button1Mask` 的 `ButtonPress`；
  程序里 30 秒搬移指针 3398 次。
- **移除原因**：每次启动需要人点一次系统授权框；且当前合成事件方案"能用，偶发点多一次可接受"。
- 保留：该路线需要的崩溃修复（见 DEBT-001 相关）、研究记录 `docs/INPUT-CHANNEL-PROBE.md`。
- 若以后重启这条路：直接照 `INPUT-CHANNEL-PROBE.md` §7 的方案做，注意三个坑（fd 需 dup、
  先 DEVICE_RESUMED 再 start_emulating、EIS 坐标是逻辑像素且 DPR 会变）。

### BUG-002 鼠标移动"不灵敏" ⏳
27 秒仅注入约 400 条 motion（≈15Hz）。真实输入层（读 XI2 原始位移、独立于 Qt 事件合并）可一并解决。

### BUG-003 `grabMouse` 失败刷日志 ✅
已从 `render_view` 删除 `grabMouse/releaseMouse`（`src/p0/scaling_view.cpp` 旧代码保留，p0 为参考实现）。

---

## 二、P1 功能缺口（本轮结果）

| 编号 | 项 | 状态 | 证据 / 边界 |
|---|---|---|---|
| GAP-001 | 每效果缩放类型/倍率 | ✅ | 界面设「倍数 2x」后日志 `Bilinear 800x450->1600x900(Normal)`；自带尺寸的效果忽略配方；未知值回退 Fit 并告警 |
| GAP-002 | 窗口化放大 | ✅ | 普通带边框可缩放窗口、初始尺寸=源×倍率、宽高比实际 1.4000/1.3994/1.4002；切模式复用同一捕获与效果链；`Ctrl+Alt+W` 与 `--windowed`、工具栏第 5 个按钮 |
| GAP-003 | 自定义裁剪 | ✅ | `setCropMargins` 抓全帧+拷子矩形；700x500→600x400；裁剪后 9 点采样全为内部灰；`gameLocal=偏移+归一化×裁剪后尺寸` 四点全对 |
| GAP-004 | 帧率限制 | ✅ | 相对绝对时间累积；夹取 10~1000；30fps→23 presents/s |
| GAP-005 | 输出九宫格对齐 | ✅ | 离屏 FBO 包围盒：topLeft `bbox=(0,0)`、center 左右边距 180/180 |
| GAP-006 | 全局热键 | ✅ | 4/4 真实 `XGrabKey`（keycode 58/25/40/39）；BadAccess 冲突在 stderr+状态栏+托盘气泡；放大中改键可 re-apply。**物理按键触发 🧪 待人工**（本环境无法合成真实按键） |
| GAP-007 | 触控映射 | ⚠️ | 单点 + 多点手势：单指拖拽 + 双指右键/滚轮/捏合窗口缩放全链路通；**真实触屏入口 🧪 待人工** |
| GAP-008 | 截图 | ✅ | 从最终渲染纹理 `glGetTexImage` 取帧 + `takePassScreenshots` 导出各 pass PNG/DDS；Magpie 模板、非法字符替换、去重、目录回落 |
| GAP-009 | 工具栏三态 | ✅ | Off/Always/AutoHide（指针 y≤8 显示、离开 2 秒隐藏）；按钮：停止/等比·整数/HUD/截图/全屏·窗口化；条内事件不注入游戏 |

---

## 三、P1 未验证项（需要人手工确认，不能算完成）

| 编号 | 项 | 状态 |
|---|---|---|
| UNV-001 | 放大中按 Esc 返回主窗口 | 🧪 代码链路已接 |
| UNV-002 | 托盘菜单各项点击 | 🧪 |
| UNV-003 | 关窗隐藏到托盘再唤出 | 🧪 |
| UNV-004 | 全局热键物理按键 | 🧪 注册与匹配逻辑已自检，真机按键未按 |
| UNV-005 | 真实 GPU 下异步 `GL_TIME_ELAPSED` | ✅ 已在 Intel Arc A770 (Mesa 26.2.7) 实机验证真实计时查询 |
| UNV-006 | 多显示器 | ✅ 已实现 `closest`/`intersected`/`all` 策略并有 `test_features` 离线单测（真实多屏接入 🧪 待人工） |
| UNV-007 | 第三方效果放进用户效果目录 | ⚠️ 单测用临时目录验证过 |

---

## 四、P2 工程债（本轮结果）

| 编号 | 问题 | 状态 |
|---|---|---|
| DEBT-001 | 崩溃后游戏残留 `_NET_WM_STATE_BELOW` | ✅ 放大期间写 `active-scale.json`；`kill -9` 后下次启动自动清除并提示（xprop 前后对比验证） |
| DEBT-002 | 静态画面仍重跑整条效果链 | ✅ 无新帧且无强制事件时跳过链与上屏；静止 1s `chain_runs=1`（唯一一次是切链事件） |
| DEBT-003 | 每帧一次全帧 memcpy（SHM→QImage） | ⏳ 未做零拷贝（DRI3/dmabuf）。当前 XDamage 门控把它限制到"内容真变"时才发生 |
| DEBT-004 | 硬性要求 GL 4.3 core | ⏳ 无软件回退路径；只有 3.3 的环境会失败。**不做**：效果引擎依赖 compute shader，回落等于放弃效果链 |
| DEBT-005 | 尺寸变化整链重建 | ✅ 就地重建（program 复用），`rebuilds 0->1` 且 `builds` 不变 |
| DEBT-006 | 旧实现与新代码并存 | ✅ v0.3 源码移入 `legacy/v03/` 并移出构建；`bin/windowScaling` 等旧二进制已删除；`windowScaling.sh` 改为启动 `bin/ws` |
| DEBT-007 | `XShmCreateImage` 的 `XImage` 掩码全 0 | ✅ 已记录在文档；色序读 `visual->red_mask`（踩坑记录保留） |
| DEBT-008 | CS 包装双重循环 + `//!STYLE PS` 坐标未归一化导致 GPU Hang / 花屏 | ✅ `compiler.cpp` 已改为单次调用 `PassN(mpGroupOrigin, mpThreadId)` 与归一化 `mpPos = (mpPixel+0.5)*GetOutputPt()`，并修正 18 个 `NUM_THREADS 8,8,1` 效果的 `BLOCK_SIZE 8,8` |
| DEBT-009 | GUI 启动放大热键自冲突（`BadAccess` 4/4）与 `state_guard` 误清运行中实例 | ✅ `MainWindow::startScaling()` 先释放空闲热键再启动会话；`cleanStaleActiveScaleState()` 仅在持锁 `pid` 已退出时清理且跳过只读/IPC 命令 |
| DEBT-010 | Mesa Iris / DG2 大核寄存器溢出、SPIR-V `glGetProgramBinary` 段错误与管线同步开销 | ✅ 通过 2-tap 活跃区间拆分 + uniform 基本块围栏、硬件 `textureGather`、选择性 SPIR-V FP16（`.spv` 缓存绕过 Mesa 26.2.7 `glGetProgramBinary` 空指针崩溃）、双缓冲 PBO、HUD 缓存与 `GL_TEXTURE_FETCH_BARRIER_BIT` 优化，`Anime4K_Restore_VL + CAS`（1080p→4K）从 `128.677 ms (7.8 fps)` 降至 FP32 `20.466 ms (48.9 fps)` / 混合预设 `32.457 ms (30.8 fps)` |

---

## 五、复现与诊断手册

```bash
export DISPLAY=:0
export XAUTHORITY=$(ls -t /run/user/1000/xauth_* | head -1)

./bin/ws                      # 主窗口（Magpie 风格界面）
./bin/ws --tray               # 托盘常驻
./bin/ws --list               # 列出可缩放窗口
./bin/ws --scale --window 0x<ID> --chain "Bilinear,CAS/CAS"
./bin/ws --windowed --window 0x<ID>        # 窗口化

# 自检 / 测试
./bin/ws --selftest                        # 捕获门控、尺寸重建、热键槽、目标消失退出
./bin/ws --p1-selftest                     # 窗口化 + 裁剪
./bin/ws --shortcut-selftest               # 热键注册/冲突/生命周期
./bin/ws --screenshot-selftest <dir>       # 文件名模板/去重/目录回落
./bin/ws --touch-selftest                  # 单点触控 → ButtonPress/Release
WSCALING_ALIGN_TEST=1 ./bin/ws --selftest  # 九宫格对齐与每效果缩放
WS_INPUT_DEBUG=1 ./bin/ws --scale ...      # 输入投递诊断
ctest --test-dir build --output-on-failure # 7 项（magpiefx / features / shortcut / touch / screenshot / fatal_handler / windowed_crop）
./bin/ws --ui-smoke /tmp/ws-ui       # 5 页截图
./bin/ws --portable --ipc STATUS     # 便携模式 / 单实例 IPC 控制

# 卡在底层时手动恢复（正常路径已由 DEBT-001 自动处理）
wmctrl -i -r 0x<窗口ID> -b remove,below
```

> KWin/Wayland 会话下，若未显式设置 `QT_QPA_PLATFORM` 且存在 `DISPLAY`，`bin/ws` 会自动设为 `xcb` 以保证 X11 窗口 ID、`XComposite` 与 `XSendEvent` 有效（离线 CI 仍支持 `QT_QPA_PLATFORM=offscreen`）。

关键环境事实（实测，勿重复验证）：
- KWin 6.7.5 Wayland + Xwayland 24.1.14；屏 2560x1440，分数缩放 1.25（Qt 逻辑 2048x1152）。
- `XWarpPointer` / `XTestFake*` **不产生任何 X 事件**；`XSendEvent` 能送达但接收方可能忽略（见 BUG-001）。
- 缩放窗输入形状置空后，真实物理输入可穿透到下层窗口。
- XInput2 坐标变换矩阵在 `xwayland-pointer` / `xwayland-touch` 上可读可写。

---

## 六、下一轮建议顺序

1. **真实输入层**（BUG-001 + BUG-002 + GAP-007 多点，若决定重新引入 Portal EIS）—— 唯一能根治"不稳定"的工作。
2. 人工回归 UNV-001/002/003/004 与真实触屏 / 多显示器实机确认（需要有人在真机交互验收）。
3. DEBT-003 零拷贝捕获（DRI3/dmabuf）。
