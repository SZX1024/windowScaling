# 输入通道决定性探测（KWin/Wayland + Xwayland）

> 工具：`tools/spike_inputpath.cpp`（唯一可执行，g++ 直接编译，不进 CMake）
> 目的：回答"哪条通道能送出**游戏真正接受的**鼠标事件"，而不是 `XSendEvent` 那种被接收方忽略的合成事件。

---

## 0. 环境事实（先测后结论）

| 事实 | 证据 |
|---|---|
| 显示服务器是 **Xwayland** | `xdpyinfo` 扩展列表含 `XWAYLAND  (opcode: 152)`；`DISPLAY=:0` |
| 合成器 **KWin 6.7.5**（Plasma 6 / Wayland 会话） | `kwin --version` → kwin 6.7.5；`_NET_SUPPORTING_WM_CHECK` 存在 |
| X 服务器 24.1.14；屏幕 **2560x1440 物理**，**2048x1152 逻辑**（DPR=1.25） | `xdpyinfo: dimensions: 2560x1440`；EIS 绝对坐标自标定得 scale=1.25（§4） |
| `libei.so.1` / `libeis.so.1` = 1.6.0 运行库在，**无头文件** | `ldconfig -p | grep libei`；/usr/include 下无 ei.h → 全部走 `dlopen`+`dlsym` |
| 无 `$XDG_RUNTIME_DIR/kwin-xwayland-eis-socket<pid>` 可连文件，只有残留 `.lock` | `ls -la /run/user/1000` → 仅 `kwin-xwayland-eis-socket.22774.lock`（§3） |
| portal 支持 **`RemoteDesktop.ConnectToEIS`**（RemoteDesktop version=2） | `busctl --user introspect ... org.freedesktop.portal.RemoteDesktop` → `.ConnectToEIS method oa{sv} h` |

编译与运行：

```bash
g++ -O1 -std=c++17 -o build/tools/spike_inputpath tools/spike_inputpath.cpp \
    -lX11 -lXtst -ldl -lsystemd

export DISPLAY=:0
export XAUTHORITY=$(ls -t /run/user/1000/xauth_* | head -1)
./build/tools/spike_inputpath --q1       # 需人动一下物理鼠标（8 秒倒计时）
./build/tools/spike_inputpath --q2       # 全自动
./build/tools/spike_inputpath --q3       # 全自动（直连 kwin EIS socket）
./build/tools/spike_inputpath --q3b      # 需点一次 KDE 授权框
./build/tools/spike_inputpath --q3-self  # 全自动：自带 libeis 服务器验证 socket 语义
./build/tools/spike_inputpath --all      # q1+q2+q3+q3b
```

所有 libei 符号用 `dlsym` 判空，缺符号时打印 `dlsym missing: ...` 而不是崩溃；
事件类型 id 是运行时用 `ei_event_type_to_string()` 反查出来的，没有硬编码 enum 数值。

---

## 1. Q1 — XWarpPointer 有没有搬动**合成器层**的指针？→ **没有**

方法：创建 70% 屏幕大小的测试窗 W（`EnterWindowMask|PointerMotionMask|ButtonPressMask`），
`XWarpPointer` 到 W 中心，打印 `XQueryPointer`，然后提示用户把**物理鼠标**轻移 1~2 厘米（8 秒倒计时），
统计 W 收到的 MotionNotify 坐标并与 warp 点比较，同时每 100ms 采一次 `XQueryPointer`。

原始输出（节选；用户确实动了鼠标，收到 183 个 MotionNotify）：

```
[Q1] info    screen=2560x1440 W=(384,216) 1792x1008 warp_target=(1280,720)
[Q1] info    XQueryPointer before warp = (860,793)
[Q1] info    XQueryPointer after  warp = (1280,720)  (expect 1280,720)
[Q1] info    idle 800ms after warp: motion=0 enter=0 (warp 本身不应产生事件)
>>> 现在请把【物理鼠标】向任意方向轻移 1~2 厘米，然后停住。
    ... 8 ... 1
[Q1] info    human phase: motion=183 enter=5 press=0
[Q1] info    first MotionNotify window-coords=(1207,954) -> screen=(1591,1170)
[Q1] info      sample t=20ms  X=(1280,720)
[Q1] info      sample t=804ms X=(1280,720)
[Q1] info      sample t=500ms X=(409,1085)
[Q1] info      sample t=200ms X=(966,1222)
[Q1] info      sample t=700ms X=(1756,303)
[Q1] info    d(first motion, warp point)=547px  max motion dist=980px  max XQueryPointer jump=944px
[Q1] FAIL    warp 只改动 Xwayland 内部指针：物理鼠标一动就跳到真实位置（首帧偏差 547px，XQueryPointer 最大跳变 944px）
```

判定依据（可判定，不靠感觉）：

1. warp 后 `XQueryPointer=(1280,720)` —— **X 侧记账**确实搬到了窗口中心；
2. 静止 800ms，W 一个事件都没收到 —— warp 不产生任何输入事件；
3. 物理鼠标一动，`XQueryPointer` 立刻从 (1280,720) 跳到真实位置（最大跳变 944px），
   首个 MotionNotify 落在屏幕 (1591,1170)，离 warp 点 547px。

→ **结论：`XWarpPointer` 只改 Xwayland 内部指针状态，合成器（KWin）的指针完全不知道。
因此"先 warp 到目标点再发事件"这条路在 KWin 下不可能成立。**

---

## 2. Q2 — XTest 在 Xwayland 上能否产生事件？→ **不能，连 X 侧指针都不动**

```
=== Q2: XTest 在 Xwayland 上是否产生事件 ===
[Q2] info    XTestQueryExtension=yes version=2.2
[Q2] info    W=(853,480) target=(1279,720)
[Q2] info    XQueryPointer before XTest = (860,793)
[Q2] info    XQueryPointer after  FakeMotion = (860,793)  moved=no
[Q2] info    after FakeMotion: motion=0 enter=0
[Q2] info    after FakeButton: press=0 release=0
[Q2] FAIL    XTest 完全无效果：X 侧指针未移动且 W 收不到任何 motion/press
```

→ **结论：XTEST 扩展存在（v2.2）但假输入在 Xwayland 上被完全丢弃**：
`XTestFakeMotionEvent` 连 `XQueryPointer` 都改不动，`XTestFakeButtonEvent` 也不产生 ButtonPress。
比"偶发丢失"更彻底——0 效果，没有调参空间。

---

## 3. Q3 — 直连 `$XDG_RUNTIME_DIR/kwin-xwayland-eis-socket*` → **UNKNOWN（本机无可连端点）**

```
$ ls -la /run/user/1000 | grep eis
-rw-------. 1 SZX10246 SZX10246 0 Oct 17 20:59 kwin-xwayland-eis-socket.22774.lock
$ find /run/user/1000 -maxdepth 2 -name '*eis*'
/run/user/1000/kwin-xwayland-eis-socket.22774.lock
```

工具输出：

```
=== Q3: 直连 KWin EIS socket (libei, dlopen) ===
[Q3] info    dlopen libei.so.1
[Q3] info    candidate: /run/user/1000/kwin-xwayland-eis-socket.22774.lock  (stale lock, NOT a socket)
[Q3] UNKNOWN 本机没有可连接的 kwin EIS socket 文件（只有 .lock 残留）...
```

为排除"libei 用法有问题"，用**自建 libeis 服务器**做对照实验（`--q3-self`）：

```
=== Q3-SELF: libeis 自建 socket 服务器的客户端语义 ===
[Q3SELF] info    eis_setup_backend_socket("/tmp/spike-eis-selftest-14.sock") -> 0
[Q3SELF] info    socket 文件存在=yes
[Q3SELF] info    client#1 ei_setup_backend_socket -> 0
[Q3SELF] info    server event: EIS_EVENT_SYNC
[Q3SELF] info    server event: EIS_EVENT_CLIENT_CONNECT
[Q3SELF] info    首个客户端连上后 socket 文件仍存在=yes
[Q3SELF] info    client#2 ei_setup_backend_socket -> 0
[Q3SELF] PASS    libei 客户端可经 unix socket 连上 EIS 服务器
```

→ **结论：**
- 我们的 libei socket 客户端代码路径**可用**（连自建 libeis 成功、服务器收到 CLIENT_CONNECT）；
- 但本机 KWin 侧**没有可连的 socket 文件**，只剩 `.lock` 残骸（pid 22774）。直连通道在探测时刻**无法建立**，属 UNKNOWN 而非"被拒绝"；
- 附带否证一个常见猜测：libeis 的 socket 后端**不会**在首客户端连上后 unlink socket，也**不拒绝**第二个客户端。
  所以"文件不见了"不是单客户端语义导致，是真的没有端点。

---

## 4. Q3B — `xdg-desktop-portal RemoteDesktop.ConnectToEIS` → **PASS（唯一可用通道）**

### 4.1 调用链

```
CreateSession(a{sv})                        -> o   request → Response(0) + session_handle
SelectDevices(o session, a{sv}{types=2})    -> o   request → Response(0)        // 2 = pointer
Start(o session, "", a{sv}{persist_mode=2}) -> o   request → Response(0)        // 这里弹 KDE 授权框，必须由人点【允许】
ConnectToEIS(o session, a{sv})              -> h   ！！直接返回 EIS fd（不是 request）
```

拿到 fd 后：`ei_new_sender` → `ei_setup_backend_fd(fd)` → 等 `EI_EVENT_SEAT_ADDED`
→ `ei_seat_bind_capabilities(seat, EI_DEVICE_CAP_POINTER_ABSOLUTE, 0)` → 等 `EI_EVENT_DEVICE_ADDED`
→ **先派发 `EI_EVENT_DEVICE_RESUMED`，再 `ei_device_start_emulating(dev, 1)`**
→ `ei_device_pointer_motion_absolute` + `ei_device_button_button` + `ei_device_frame`。

### 4.2 原始输出（决定性一次）

```
[Q3B] info    CreateSession Response=0 session=/org/freedesktop/portal/desktop/session/1_954/wsprobe14sess
[Q3B] info    SelectDevices Response=0
####  需要你（人类）点一下：KDE 会弹出「远程桌面/共享屏幕」授权对话框，请点【允许 / Share】
[Q3B] info    Start Response=0 session=/org/freedesktop/portal/desktop/session/1_954/wsprobe14sess
[Q3B] info    ConnectToEIS -> EIS fd=6 (dup=7)
[Q3B] info    fd diag: fstat=0 isSocket=yes SO_TYPE=1 getpeername=0
[Q3B] info    fd diag: MSG_PEEK recv=20 bytes=[00 00 00 00 00 00 00 00 14 00 00 00 00 00 00 00 ]
[Q3B] info    ei_setup_backend_fd -> 0
[Q3B] info    event id=1 type="EI_EVENT_CONNECT"
[Q3B] info    event id=3 type="EI_EVENT_SEAT_ADDED"
[Q3B] info    seat capabilities probe (1=ptr 2=ptr_abs 4=kbd 8=touch 16=scroll 32=button 64=text):
                1:yes 2:yes 4:yes 8:yes 16:yes 32:yes 64:yes
[Q3B] info    ei_seat_bind_capabilities -> 0
[Q3B] info    event id=5 type="EI_EVENT_DEVICE_ADDED"
[Q3B] info    device name=" eis absolute device"
[Q3B] info    device capabilities: 1:no 2:yes 4:no 8:no 16:yes 32:yes 64:no
[Q3B] info    event id=8 type="EI_EVENT_DEVICE_RESUMED"
[Q3B] info    ei_device_start_emulating(seq=1) -> 0
[Q3B] info    device region = NULL（无 region 映射，按屏幕像素直接给坐标）
[Q3B] info    sweep dev(200,200) -> X(250,250)  W motion=9 [fresh]
[Q3B] info    sweep dev(900,700) -> X(1125,875)  W motion=1 [fresh]
[Q3B] info    sweep dev(1600,1200) -> X(1125,875)  W motion=0 [stale, 忽略]
[Q3B] info    scale: screen = 1.250000 * dev (逻辑像素 2048x1152 -> 物理 2560x1440)
[Q3B] info    XQueryPointer before inject = (1125,875)
[Q3B] info    ei_device_pointer_motion_absolute(1024,576) -> 0  (X 目标 1280,720)
[Q3B] info    after abs motion: XQueryPointer=(1280,720)  moved=yes  W motion=1 enter=0
[Q3B] info    attempt 1: button(press)->0  X mask before=0x0 held=0x256  Button1Mask=SET  W press+0
[Q3B] info    attempt 1 released: W press=1 release=0
[Q3B] PASS    portal EIS 注入被合成器真实派发：W 收到 motion=2 enter=0 press=1 first=(1280,720)
```

### 4.3 这组数字说明了什么

- `X 目标 1280,720`（全屏测试窗 W 的几何中心）→ `XQueryPointer=(1280,720)`，**误差 0 像素**；
- W 的**首个 MotionNotify 就落在 (1280,720)**（`first=(1280,720)`）；
- `X mask held=0x256`（`Button1Mask=0x100` 置位）→ 按键真的进了合成器；
- W 收到 `ButtonPress`（`press=1`）。

即：**事件是 KWin 合成器按"真实指针在 (1280,720) 且左键按下"投递的**，不是 X 服务器替我们塞进队列的。
这正是游戏（Wine/Proton）会接受的那种事件。

### 4.4 三个实测坑（不踩会白折腾）

1. **`ConnectToEIS` 返回的 fd 会被 sd-bus 在 message unref 时 close**。
   必须 `dup()` 后再 `sd_bus_message_unref()`，否则 `ei_setup_backend_fd` 返回 `-22 EINVAL`（"not a socket"）。
2. **`start_emulating` 必须在 `EI_EVENT_DEVICE_RESUMED` 被派发之后调**。
   先 start 再 dispatch，队列里那条 `resumed` 会把 libei 内部状态打回 RESUMED，
   之后所有 motion/button 都被 libei 自己拒绝，日志是
   `Bug: ei_device_pointer_motion_absolute: device is not emulating`（函数仍返回 0，极易误判为成功）。
3. **EIS 绝对坐标是"逻辑像素"**，与 Xwayland 的物理像素差一个 DPR（本机 1.25）。
   设备 region 查出来是 `NULL`，所以必须自标定：发两个已知点，读 `XQueryPointer` 反推 scale。
   直接按物理像素发会落在 `1.25x` 的位置（实测注入 (913,540) 落到 (1141,675)）。
   另外 XQueryPointer 只在指针**位于 Xwayland 表面内**时才新鲜 → 探测时把 W 做成全屏，读数才可信。

---

## 5. 结论矩阵

| 通道 | 能否把"真实"鼠标事件送到 X 客户端 | 坐标是否正确 | 按键 | 原始证据 |
|---|---|---|---|---|
| **XWarpPointer** | **不能**（warp 不产生事件，只改 X 侧记账） | — | — | §1：warp 后静止 800ms 零事件；物理一动 XQueryPointer 跳 944px |
| **XTest** (`XTestFake*`) | **不能**（0 效果，X 侧指针都不动） | — | 无 ButtonPress | §2：`moved=no` / `motion=0` / `press=0` |
| **直连 kwin-xwayland-eis-socket** | **无法建立**（本机只剩 `.lock`；代码路径已验证可用） | — | — | §3：`ls` 仅 `.lock`；`--q3-self` 证明客户端能连自建 libeis |
| **XSendEvent**（既有方案） | 送达但不被接受（接收方忽略，Tk 也不响应） | 可信但无"真输入"语义 | 不稳定 | 任务书既有实测 + docs/PLAN-v0.4-magpie-parity.md §10 |
| **portal ConnectToEIS + libei** | **能**（合成器真实投递） | **精确**：目标 (1280,720)，实到 (1280,720) | **能**：`Button1Mask SET` + `ButtonPress` | §4 全套输出 |

**一句话：在这台 KWin/Wayland 上，唯一能把"游戏真正接受的鼠标事件"送出去的通道是
xdg-desktop-portal 的 RemoteDesktop.ConnectToEIS + libei 绝对指针设备；
X 侧三条（Warp / XTest / SendEvent）全部不成立。**

---

## 6. 最小注入示例（移动 + 左键按下/抬起）

前置：已按 §4.1 拿到 `ConnectToEIS` 的 fd（本工具 `--q3b` 已实现；生产代码就是
CreateSession→SelectDevices→Start→ConnectToEIS 四步）。`x, y` 是**逻辑像素**（本机 2048x1152；物理 2560x1440 需 ÷1.25）。

```c
// gcc -O2 -o eiinj eiinj.c -lei   （无 libei 头文件时把下面用到的原型手写 extern 声明）
#include <linux/input-event-codes.h>
#include <stdlib.h>
#include <unistd.h>
extern struct ei *ei_new_sender(void *ud);
extern int   ei_setup_backend_fd(struct ei *, int fd);
extern int   ei_dispatch(struct ei *, unsigned long long t);
extern struct ei_event *ei_get_event(struct ei *);
extern int   ei_event_get_type(struct ei_event *);
extern struct ei_seat *ei_event_get_seat(struct ei_event *);
extern struct ei_device *ei_event_get_device(struct ei_event *);
extern void  ei_event_unref(struct ei_event *);
extern int   ei_seat_bind_capabilities(struct ei_seat *, ...);
extern int   ei_device_start_emulating(struct ei_device *, unsigned int seq);
extern int   ei_device_pointer_motion_absolute(struct ei_device *, double x, double y);
extern int   ei_device_button_button(struct ei_device *, unsigned int btn, int press);
extern void  ei_device_frame(struct ei_device *, unsigned long long t);
extern unsigned long long ei_now(struct ei *);
extern void  ei_unref(struct ei *);

int main(int argc, char **argv) {
    int fd = atoi(argv[1]);                        /* 来自 portal RemoteDesktop.ConnectToEIS */
    double x = atof(argv[2]), y = atof(argv[3]);   /* 逻辑像素坐标 */
    struct ei *ei = ei_new_sender(NULL);
    if (ei_setup_backend_fd(ei, fd) < 0) return 1;
    struct ei_device *dev = NULL;
    while (!dev) {                 /* 必须先派发 DEVICE_RESUMED，再 start_emulating（§4.4-2） */
        ei_dispatch(ei, 0);
        struct ei_event *e;
        while ((e = ei_get_event(ei))) {
            if (ei_event_get_type(e) == 3) ei_seat_bind_capabilities(ei_event_get_seat(e), 2, 0);
            if (ei_event_get_type(e) == 5) dev = ei_event_get_device(e);
            ei_event_unref(e);
        }
        usleep(10000);
    }
    usleep(200000); ei_dispatch(ei, 0);            /* 排空 resumed */
    ei_device_start_emulating(dev, 1);
    ei_device_pointer_motion_absolute(dev, x, y); ei_device_frame(dev, ei_now(ei));
    usleep(50000);
    ei_device_button_button(dev, BTN_LEFT, 1);    ei_device_frame(dev, ei_now(ei));
    usleep(50000);
    ei_device_button_button(dev, BTN_LEFT, 0);    ei_device_frame(dev, ei_now(ei));
    ei_unref(ei);
    return 0;
}
```

（事件类型 id 3=SEAT_ADDED、5=DEVICE_ADDED 是本机实测值，正式代码应用 `ei_event_type_to_string()` 反查，见 `tools/spike_inputpath.cpp` 的 `discoverEventType()`。）

实测对应关系：`(x,y)=(1024,576)` → 指针落到物理 (1280,720)，测试窗收到 `MotionNotify(1280,720)` + `ButtonPress`（§4.2）。

---

## 7. 工程建议（给 v0.4 输入模型）

1. **输入通道改用 portal EIS**：`RemoteDesktop.ConnectToEIS + libei 绝对指针`，这是本机唯一被合成器当真的路径。
   缩放窗继续用 `ShapeInput` 置空让物理事件穿透（既有已验证结论），而**合成/重放/坐标对齐**交给 EIS 绝对指针：
   它天然是屏幕绝对坐标，映射只需 `放大窗内的目标点 → 游戏窗口内坐标` 一次线性变换，不存在 warp 记账问题。
2. **授权体验**：`Start` 会弹一次 KDE 授权框。本工具已带 `persist_mode=2`，
   Response 的 `results.restore_token` 可持久化、下次带上以免弹窗（**该免弹窗路径本轮未验证**，标为待验证）。
   首次使用时 UI 必须明确提示"请在系统弹窗点允许"，否则用户会以为程序卡住。
3. **坐标必须按逻辑像素**：注入坐标 = 屏幕物理坐标 / 输出缩放系数（本机 1.25）。
   生产代码应直接取显示器几何（或读 kwinoutputconfig.json），不要把 1.25 写成魔数。
4. **XSendEvent 只能当兜底**，适合"点了必定有反应"的场景；缺时间戳/序列号语义仍是硬伤。
5. **相对移动不可用**：KWin 给的设备只带 `pointer_absolute + scroll + button`（cap 1=no），
   `ei_device_pointer_motion` 会被 libei 以 `device is not a pointer` 拒绝 —— 一律用绝对坐标。
6. **观感**：EIS 绝对移动会让"真实光标"跟着动。若产品要"光标不动、只把事件投给游戏"，
   需配合 `ShapeInput` 穿透 + 自绘光标，或改用 portal 的 touch 设备（本轮未验证 touch）。

---

## 8. 复现与已知边界

- Q1 需人在 8 秒内动一下物理鼠标；无人操作时输出 `UNKNOWN` 并说明无法区分两种情形（不会假报 PASS）。
- Q3B 需人在 150 秒内点一次 KDE 授权框；点不到则 `FAIL Start: 等 Response 信号超时`。
- 直连 socket 的结论仅对探测时刻成立：`.lock` 存在说明端点曾被创建过（pid 22774）。
  若将来 `ls /run/user/1000 | grep eis` 能看到不带 `.lock` 后缀的 socket，可直接 `--q3` 复测（代码路径已由 `--q3-self` 验证）。
