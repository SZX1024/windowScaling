// spike_inputpath.cpp — 决定性探测：在这台 KWin/Wayland 上，哪条通道能送出"游戏真正接受的鼠标事件"。
//
// Q1  XWarpPointer 是否搬动了"合成器层"的指针（而不只是 Xwayland 内部记账）
// Q2  XTest(XTestFakeMotionEvent/XTestFakeButtonEvent) 在 Xwayland 上能否产生事件
// Q3  EIS/libei：直连 $XDG_RUNTIME_DIR/kwin-xwayland-eis-socket*（若存在）
// Q3B EIS/libei：走 xdg-desktop-portal RemoteDesktop.ConnectToEIS 拿到的 EIS fd（若有）
//
// 编译（不进 CMake）：
//   g++ -O1 -std=c++17 -o build/tools/spike_inputpath tools/spike_inputpath.cpp \
//       -lX11 -lXtst -ldl -lsystemd   (注意：此行末尾的反斜杠只是文档换行)
// 运行：
//   DISPLAY=:0 XAUTHORITY=$(ls -t /run/user/1000/xauth_* | head -1) ./build/tools/spike_inputpath --all
//
// 判据：测试窗 W 是我们自己的 X 客户端。若 W 收到 EnterNotify/MotionNotify/ButtonPress，
// 说明事件已经过合成器（KWin）真实投递，而不是 XSendEvent 那种"X 服务器替我们塞进去"的事件。

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/shape.h>

#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------- 基础工具

static int g_pass = 0, g_fail = 0, g_unknown = 0;
static void PASS(const char *q, const std::string &msg) { std::printf("[%s] PASS    %s\n", q, msg.c_str()); ++g_pass; }
static void FAIL(const char *q, const std::string &msg) { std::printf("[%s] FAIL    %s\n", q, msg.c_str()); ++g_fail; }
static void UNKN(const char *q, const std::string &msg) { std::printf("[%s] UNKNOWN %s\n", q, msg.c_str()); ++g_unknown; }
static void INFO(const char *q, const std::string &msg) { std::printf("[%s] info    %s\n", q, msg.c_str()); }

static long long now_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

static double dist(double ax, double ay, double bx, double by)
{
    const double dx = ax - bx, dy = ay - by;
    return std::sqrt(dx * dx + dy * dy);
}

// ---------------------------------------------------------------- X 测试窗

struct EvLog {
    std::vector<std::pair<int, int>> motions;
    int motion = 0, enter = 0, leave = 0, press = 0, release = 0;
    int firstx = -1, firsty = -1;
};

struct Sample {
    long long t;
    int x, y;
};

static void handleEvent(Display *, Window win, EvLog &log, XEvent &ev)
{
    if (ev.xany.window != win) return;
    switch (ev.type) {
    case MotionNotify: {
        ++log.motion;
        if (log.firstx < 0) { log.firstx = ev.xmotion.x; log.firsty = ev.xmotion.y; }
        if (log.motions.size() < 4000) log.motions.emplace_back(ev.xmotion.x, ev.xmotion.y);
        break;
    }
    case EnterNotify: ++log.enter; break;
    case LeaveNotify: ++log.leave; break;
    case ButtonPress: ++log.press; break;
    case ButtonRelease: ++log.release; break;
    default: break;
    }
}

// 收集窗口事件 ms 毫秒；sampleMs>0 时每 sampleMs 采一次 XQueryPointer 位置。
static void pumpX(Display *dpy, Window win, EvLog &log, int ms, int sampleMs = 0,
                  std::vector<Sample> *samples = nullptr)
{
    const int fd = ConnectionNumber(dpy);
    const long long t0 = now_ms();
    long long nextSample = t0;
    while (now_ms() - t0 < ms) {
        struct pollfd pfd { fd, POLLIN, 0 };
        const int pr = poll(&pfd, 1, 20);
        if (pr > 0) {
            while (XEventsQueued(dpy, QueuedAlready) > 0) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                handleEvent(dpy, win, log, ev);
            }
        }
        if (sampleMs > 0 && now_ms() >= nextSample) {
            nextSample += sampleMs;
            Window r = None, c = None;
            int rx = 0, ry = 0, wx = 0, wy = 0;
            unsigned m = 0;
            if (XQueryPointer(dpy, win, &r, &c, &rx, &ry, &wx, &wy, &m) && samples)
                samples->push_back(Sample{now_ms() - t0, rx, ry});
        }
    }
}

static Window makeTestWin(Display *dpy, const char *name, int w, int h, int *ox, int *oy)
{
    const int scr = DefaultScreen(dpy);
    const Window root = RootWindow(dpy, scr);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    const int x = (sw - w) / 2, y = (sh - h) / 2;

    XSetWindowAttributes a;
    std::memset(&a, 0, sizeof a);
    a.background_pixel = 0x20C040;
    a.override_redirect = True; // 不让 WM 加装饰/挪位置，几何确定
    a.event_mask = EnterWindowMask | LeaveWindowMask | PointerMotionMask |
                   ButtonPressMask | ButtonReleaseMask | StructureNotifyMask | ExposureMask;
    const Window win = XCreateWindow(dpy, root, x, y, w, h, 0, CopyFromParent, InputOutput,
                                     CopyFromParent, CWBackPixel | CWEventMask | CWOverrideRedirect, &a);
    XStoreName(dpy, win, name);
    XMapRaised(dpy, win);
    XFlush(dpy);

    // 等 MapNotify（最多 2s）
    const long long t0 = now_ms();
    bool mapped = false;
    while (now_ms() - t0 < 2000 && !mapped) {
        while (XEventsQueued(dpy, QueuedAlready) > 0) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == MapNotify && ev.xmap.window == win) mapped = true;
        }
        usleep(10 * 1000);
    }
    XRaiseWindow(dpy, win);
    XSync(dpy, False);
    *ox = x;
    *oy = y;
    return win;
}

static void queryPointerAbs(Display *dpy, int *rx, int *ry, unsigned *mask = nullptr)
{
    const int scr = DefaultScreen(dpy);
    const Window root = RootWindow(dpy, scr);
    Window r = None, c = None;
    int wx = 0, wy = 0;
    unsigned m = 0;
    if (!XQueryPointer(dpy, root, &r, &c, rx, ry, &wx, &wy, &m)) { *rx = *ry = -9999; }
    if (mask) *mask = m;
}

// ---------------------------------------------------------------- Q1

static void q1_warp(Display *dpy)
{
    const char *Q = "Q1";
    std::printf("\n=== Q1: XWarpPointer 是否搬动合成器层指针 ===\n");
    const int scr = DefaultScreen(dpy);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    // 大窗口，覆盖屏幕大部分，降低"物理指针恰好在窗外"的概率
    const int w = sw * 7 / 10, h = sh * 7 / 10;
    int wx = 0, wy = 0;
    const Window win = makeTestWin(dpy, "spike-inputpath-W-q1", w, h, &wx, &wy);
    const int cx = wx + w / 2, cy = wy + h / 2;
    INFO(Q, "screen=" + std::to_string(sw) + "x" + std::to_string(sh) +
                " W=(" + std::to_string(wx) + "," + std::to_string(wy) + ") " +
                std::to_string(w) + "x" + std::to_string(h) +
                " warp_target=(" + std::to_string(cx) + "," + std::to_string(cy) + ")");

    EvLog sink;
    pumpX(dpy, win, sink, 100);

    int px0 = 0, py0 = 0;
    queryPointerAbs(dpy, &px0, &py0);
    INFO(Q, "XQueryPointer before warp = (" + std::to_string(px0) + "," + std::to_string(py0) + ")");

    XWarpPointer(dpy, None, win, 0, 0, 0, 0, w / 2, h / 2);
    XSync(dpy, False);
    int px1 = 0, py1 = 0;
    queryPointerAbs(dpy, &px1, &py1);
    INFO(Q, "XQueryPointer after  warp = (" + std::to_string(px1) + "," + std::to_string(py1) + ")"
            "  (expect " + std::to_string(cx) + "," + std::to_string(cy) + ")");

    EvLog idle;
    pumpX(dpy, win, idle, 800);
    INFO(Q, "idle 800ms after warp: motion=" + std::to_string(idle.motion) +
                " enter=" + std::to_string(idle.enter) + " (warp 本身不应产生事件)");

    std::printf("\n>>> 需要你（人类）操作 <<<\n");
    std::printf(">>> 现在请把【物理鼠标】向任意方向轻移 1~2 厘米，然后停住。\n");
    std::printf(">>> 屏幕中央有一块绿色大窗 W。如果没有任何反应，就把物理鼠标移进绿窗里再小幅晃动。\n");
    std::printf(">>> 8 秒倒计时开始：\n");
    std::fflush(stdout);

    EvLog log;
    std::vector<Sample> samples;
    const int total = 8000;
    for (int i = 1; i <= 8; ++i) {
        std::printf("    ... %d\n", 9 - i);
        std::fflush(stdout);
        pumpX(dpy, win, log, total / 8, 100, &samples);
    }

    // 结论
    INFO(Q, "human phase: motion=" + std::to_string(log.motion) +
                " enter=" + std::to_string(log.enter) + " press=" + std::to_string(log.press));
    if (log.firstx >= 0)
        INFO(Q, "first MotionNotify window-coords=(" + std::to_string(log.firstx) + "," +
                    std::to_string(log.firsty) + ") -> screen=(" +
                    std::to_string(wx + log.firstx) + "," + std::to_string(wy + log.firsty) + ")");
    const int show = static_cast<int>(log.motions.size()) < 12 ? static_cast<int>(log.motions.size()) : 12;
    for (int i = 0; i < show; ++i)
        INFO(Q, "  motion[" + std::to_string(i) + "] win=(" + std::to_string(log.motions[i].first) + "," +
                    std::to_string(log.motions[i].second) + ")");
    for (size_t i = 0; i < samples.size(); i += 8)
        INFO(Q, "  sample t=" + std::to_string(samples[i].t) + "ms X=(" + std::to_string(samples[i].x) +
                    "," + std::to_string(samples[i].y) + ")");

    if (log.motion == 0) {
        UNKN(Q, "8s 内 W 未收到任何 MotionNotify，X 侧指针也未见跳变 —— 无法区分"
                "「warp 无效且用户未在 X 表面内移动」与「warp 有效但用户没动」。"
                " 建议重跑并确保物理鼠标在绿窗区域内移动。");
    } else {
        const double dFirst = dist(wx + log.firstx, wy + log.firsty, cx, cy);
        double dMax = 0;
        for (auto &m : log.motions) {
            const double d = dist(wx + m.first, wy + m.second, cx, cy);
            if (d > dMax) dMax = d;
        }
        double sampleJump = 0;
        for (auto &s : samples) sampleJump = std::fmax(sampleJump, dist(s.x, s.y, cx, cy));
        INFO(Q, "d(first motion, warp point)=" + std::to_string(static_cast<int>(dFirst)) +
                    "px  max motion dist=" + std::to_string(static_cast<int>(dMax)) +
                    "px  max XQueryPointer jump=" + std::to_string(static_cast<int>(sampleJump)) + "px");
        if (dFirst <= 120 && sampleJump <= 200) {
            PASS(Q, "warp 确实搬动了合成器层指针：物理鼠标一动，事件坐标就在 warp 点附近"
                    "（首帧偏差 " + std::to_string(static_cast<int>(dFirst)) + "px）");
        } else {
            FAIL(Q, "warp 只改动 Xwayland 内部指针：物理鼠标一动就跳到真实位置"
                    "（首帧偏差 " + std::to_string(static_cast<int>(dFirst)) +
                    "px，XQueryPointer 最大跳变 " + std::to_string(static_cast<int>(sampleJump)) + "px）");
        }
    }
    XDestroyWindow(dpy, win);
    XSync(dpy, False);
}

// ---------------------------------------------------------------- Q2

static void q2_xtest(Display *dpy)
{
    const char *Q = "Q2";
    std::printf("\n=== Q2: XTest 在 Xwayland 上是否产生事件 ===\n");
    int ev = 0, err = 0, maj = 0, min = 0;
    const bool have = XTestQueryExtension(dpy, &ev, &err, &maj, &min) != 0;
    INFO(Q, "XTestQueryExtension=" + std::string(have ? "yes" : "no") + " version=" +
                std::to_string(maj) + "." + std::to_string(min));
    if (!have) { UNKN(Q, "X 服务器没有 XTEST 扩展，无法测试"); return; }

    const int scr = DefaultScreen(dpy);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    int wx = 0, wy = 0;
    const Window win = makeTestWin(dpy, "spike-inputpath-W-q2", sw / 3, sh / 3, &wx, &wy);
    const int cx = wx + sw / 6, cy = wy + sh / 6;
    INFO(Q, "W=(" + std::to_string(wx) + "," + std::to_string(wy) + ") target=(" +
                std::to_string(cx) + "," + std::to_string(cy) + ")");

    EvLog sink;
    pumpX(dpy, win, sink, 100);
    int px = 0, py = 0;
    queryPointerAbs(dpy, &px, &py);
    INFO(Q, "XQueryPointer before XTest = (" + std::to_string(px) + "," + std::to_string(py) + ")");

    XTestFakeMotionEvent(dpy, scr, cx, cy, 0);
    XSync(dpy, False);
    int px2 = 0, py2 = 0;
    queryPointerAbs(dpy, &px2, &py2);
    INFO(Q, "XQueryPointer after  FakeMotion = (" + std::to_string(px2) + "," + std::to_string(py2) +
                ")  moved=" + std::string((px2 != px || py2 != py) ? "yes" : "no"));

    EvLog mlog;
    pumpX(dpy, win, mlog, 500);
    INFO(Q, "after FakeMotion: motion=" + std::to_string(mlog.motion) +
                " enter=" + std::to_string(mlog.enter));

    XTestFakeButtonEvent(dpy, 1, True, 0);
    XSync(dpy, False);
    EvLog blog;
    pumpX(dpy, win, blog, 300);
    XTestFakeButtonEvent(dpy, 1, False, 0);
    XSync(dpy, False);
    EvLog blog2;
    pumpX(dpy, win, blog2, 300);
    INFO(Q, "after FakeButton: press=" + std::to_string(blog.press) +
                " release=" + std::to_string(blog2.release));

    if (mlog.motion > 0 && blog.press > 0)
        PASS(Q, "XTest 在 X 服务器层产生了真实派发事件：motion=" + std::to_string(mlog.motion) +
                    " first=(" + std::to_string(wx + mlog.firstx) + "," + std::to_string(wy + mlog.firsty) +
                    ") press=" + std::to_string(blog.press));
    else if (mlog.motion == 0 && blog.press == 0)
        FAIL(Q, "XTest 完全无效果：X 侧指针" + std::string((px2 != px || py2 != py) ? "移动了但" : "未移动且") +
                    " W 收不到任何 motion/press");
    else
        UNKN(Q, "XTest 部分生效：motion=" + std::to_string(mlog.motion) +
                    " press=" + std::to_string(blog.press));

    XDestroyWindow(dpy, win);
    XSync(dpy, False);
}

// ---------------------------------------------------------------- libei（dlopen，无头文件）

typedef struct ei ei_t;
typedef struct ei_seat ei_seat_t;
typedef struct ei_device ei_device_t;
typedef struct ei_event ei_event_t;
typedef struct ei_region ei_region_t;
typedef struct ei_log_context ei_log_context_t;

struct EiApi {
    void *h = nullptr;
    ei_t *(*new_sender)(void *user_data) = nullptr;
    int (*setup_backend_socket)(ei_t *, const char *path) = nullptr;
    int (*setup_backend_fd)(ei_t *, int fd) = nullptr;
    int (*get_fd)(ei_t *) = nullptr;
    int (*dispatch)(ei_t *, unsigned long long timeout) = nullptr;
    ei_event_t *(*get_event)(ei_t *) = nullptr;
    const char *(*event_type_to_string)(int type) = nullptr;
    int (*event_get_type)(ei_event_t *) = nullptr;
    ei_seat_t *(*event_get_seat)(ei_event_t *) = nullptr;
    ei_device_t *(*event_get_device)(ei_event_t *) = nullptr;
    int (*seat_has_capability)(ei_seat_t *, int cap) = nullptr;
    int (*seat_bind_capabilities)(ei_seat_t *, ...) = nullptr;
    const char *(*seat_get_name)(ei_seat_t *) = nullptr;
    const char *(*device_get_name)(ei_device_t *) = nullptr;
    int (*device_has_capability)(ei_device_t *, int cap) = nullptr;
    ei_region_t *(*device_get_region)(ei_device_t *) = nullptr;
    int (*region_get_width)(ei_region_t *) = nullptr;
    int (*region_get_height)(ei_region_t *) = nullptr;
    int (*region_get_x)(ei_region_t *) = nullptr;
    int (*region_get_y)(ei_region_t *) = nullptr;
    int (*device_start_emulating)(ei_device_t *, unsigned int sequence) = nullptr;
    int (*device_stop_emulating)(ei_device_t *) = nullptr;
    int (*device_pointer_motion_absolute)(ei_device_t *, double x, double y) = nullptr;
    int (*device_pointer_motion)(ei_device_t *, double dx, double dy) = nullptr;
    int (*device_button_button)(ei_device_t *, unsigned int button, int is_press) = nullptr;
    int (*device_scroll_discrete)(ei_device_t *, int dx, int dy) = nullptr;
    void (*device_frame)(ei_device_t *, unsigned long long time) = nullptr;
    unsigned long long (*now)(ei_t *) = nullptr;
    void (*log_set_handler)(ei_t *, void (*)(ei_t *, int, const char *, ei_log_context_t *)) = nullptr;
    void (*log_set_priority)(ei_t *, int prio) = nullptr;
    ei_t *(*ref)(ei_t *) = nullptr;
    void (*unref)(ei_t *) = nullptr;
    void (*disconnect)(ei_t *) = nullptr;
    void (*event_unref)(ei_event_t *) = nullptr;
};

static void eiLogCb(ei_t *, int prio, const char *msg, ei_log_context_t *)
{
    std::printf("         [libei/%d] %s", prio, msg);
    if (msg && msg[0] && msg[std::strlen(msg) - 1] != '\n') std::printf("\n");
    std::fflush(stdout);
}

#define EI_LOAD(field, sym)                                                       \
    do {                                                                          \
        api->field = reinterpret_cast<decltype(api->field)>(dlsym(api->h, sym));   \
        if (!api->field) { missing += std::string(" ") + sym; }                    \
    } while (0)

static bool eiLoad(EiApi *api, std::string &err)
{
    const char *cands[] = {"libei.so.1", "/lib64/libei.so.1", "/usr/lib64/libei.so.1", nullptr};
    for (int i = 0; cands[i]; ++i) {
        api->h = dlopen(cands[i], RTLD_NOW);
        if (api->h) { err = std::string("dlopen ") + cands[i]; break; }
    }
    if (!api->h) { err = std::string("dlopen libei.so.1 failed: ") + dlerror(); return false; }

    std::string missing;
    EI_LOAD(new_sender, "ei_new_sender");
    EI_LOAD(setup_backend_socket, "ei_setup_backend_socket");
    EI_LOAD(setup_backend_fd, "ei_setup_backend_fd");
    EI_LOAD(get_fd, "ei_get_fd");
    EI_LOAD(dispatch, "ei_dispatch");
    EI_LOAD(get_event, "ei_get_event");
    EI_LOAD(event_type_to_string, "ei_event_type_to_string");
    EI_LOAD(event_get_type, "ei_event_get_type");
    EI_LOAD(event_get_seat, "ei_event_get_seat");
    EI_LOAD(event_get_device, "ei_event_get_device");
    EI_LOAD(seat_has_capability, "ei_seat_has_capability");
    EI_LOAD(seat_bind_capabilities, "ei_seat_bind_capabilities");
    EI_LOAD(seat_get_name, "ei_seat_get_name");
    EI_LOAD(device_get_name, "ei_device_get_name");
    EI_LOAD(device_has_capability, "ei_device_has_capability");
    EI_LOAD(device_get_region, "ei_device_get_region");
    EI_LOAD(region_get_width, "ei_region_get_width");
    EI_LOAD(region_get_height, "ei_region_get_height");
    EI_LOAD(region_get_x, "ei_region_get_x");
    EI_LOAD(region_get_y, "ei_region_get_y");
    EI_LOAD(device_start_emulating, "ei_device_start_emulating");
    EI_LOAD(device_stop_emulating, "ei_device_stop_emulating");
    EI_LOAD(device_pointer_motion_absolute, "ei_device_pointer_motion_absolute");
    EI_LOAD(device_pointer_motion, "ei_device_pointer_motion");
    EI_LOAD(device_button_button, "ei_device_button_button");
    // 可选符号：不存在不算错误
    api->device_scroll_discrete =
        reinterpret_cast<decltype(api->device_scroll_discrete)>(dlsym(api->h, "ei_device_scroll_discrete"));
    EI_LOAD(device_frame, "ei_device_frame");
    EI_LOAD(now, "ei_now");
    EI_LOAD(log_set_handler, "ei_log_set_handler");
    EI_LOAD(log_set_priority, "ei_log_set_priority");
    EI_LOAD(unref, "ei_unref");
    EI_LOAD(disconnect, "ei_disconnect");
    EI_LOAD(event_unref, "ei_event_unref");
    if (!missing.empty()) { err = "dlsym missing:" + missing; return false; }
    return true;
}

// 运行时发现事件类型 id（不猜 enum 数值）
static int discoverEventType(const EiApi &api, const char *needleA, const char *needleB, const char *Q)
{
    for (int t = 0; t <= 64; ++t) {
        const char *s = api.event_type_to_string(t);
        if (!s) continue;
        std::string low(s);
        for (auto &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (low.find("unknown") != std::string::npos) continue;
        if (low.find(needleA) != std::string::npos && low.find(needleB) != std::string::npos) {
            INFO(Q, std::string("event type id ") + std::to_string(t) + " = \"" + s + "\"");
            return t;
        }
    }
    return -1;
}

struct EiInjectResult {
    bool device = false;
    bool emulating = false;
    int regionW = 0, regionH = 0;
    int motionEvents = 0, buttonPress = 0, enter = 0;
    int firstX = -1, firstY = -1;
};

// 用一个已连好的 ei 上下文向 (tx_screen,ty_screen) 注入绝对移动 + 左键点击，并观察 W。
static bool eiInject(const EiApi &api, ei_t *ei, Display *dpy, Window win, int wx, int wy,
                     int w, int h, const char *Q, EiInjectResult &res, int devTimeoutMs = 4000)
{
    const int typeSeatAdded = discoverEventType(api, "seat", "add", Q);
    const int typeDeviceAdded = discoverEventType(api, "device", "add", Q);
    const int typeError = discoverEventType(api, "error", "", Q);
    const int typeDisconnect = discoverEventType(api, "disconnect", "", Q);
    INFO(Q, "event ids: seat_added=" + std::to_string(typeSeatAdded) +
                " device_added=" + std::to_string(typeDeviceAdded) +
                " error=" + std::to_string(typeError) + " disconnect=" + std::to_string(typeDisconnect));

    ei_seat_t *seat = nullptr;
    ei_device_t *dev = nullptr;
    const int eiFd = api.get_fd(ei);
    INFO(Q, "ei_get_fd=" + std::to_string(eiFd));

    const long long deadline = now_ms() + devTimeoutMs;
    while (now_ms() < deadline && !dev) {
        struct pollfd pf[2];
        int n = 0;
        pf[n].fd = eiFd; pf[n].events = POLLIN; pf[n].revents = 0; ++n;
        pf[n].fd = ConnectionNumber(dpy); pf[n].events = POLLIN; pf[n].revents = 0; ++n;
        poll(pf, n, 50);
        const int rc = api.dispatch(ei, 0);
        if (rc < 0) { INFO(Q, "ei_dispatch returned " + std::to_string(rc) + " (errno=" + std::strerror(errno) + ")"); break; }
        while (true) {
            ei_event_t *ev = api.get_event(ei);
            if (!ev) break;
            const int t = api.event_get_type(ev);
            const char *tn = api.event_type_to_string(t);
            INFO(Q, std::string("event id=") + std::to_string(t) + " type=\"" + (tn ? tn : "?") + "\"");
            if (t == typeError) {
                FAIL(Q, "EIS 服务器回报 EI_EVENT_ERROR（握手被拒绝/协议错误），见上方 libei 日志");
                api.event_unref(ev);
                return false;
            }
            if (t == typeDisconnect) {
                FAIL(Q, "EIS 连接被服务器断开 (EI_EVENT_DISCONNECT)");
                api.event_unref(ev);
                return false;
            }
            if (t == typeSeatAdded) {
                seat = api.event_get_seat(ev);
                INFO(Q, std::string("seat name=\"") + (api.seat_get_name(seat) ? api.seat_get_name(seat) : "?") + "\"");
                std::string caps;
                for (int cap : {1, 2, 4, 8, 16, 32, 64}) {
                    const bool has = api.seat_has_capability(seat, cap) != 0;
                    caps += std::to_string(cap) + (has ? ":yes " : ":no ");
                }
                INFO(Q, "seat capabilities probe (1=ptr 2=ptr_abs 4=kbd 8=touch 16=scroll 32=button 64=text): " + caps);
                int bound = 0;
                if (api.seat_has_capability(seat, 2)) bound = api.seat_bind_capabilities(seat, 2, 0);
                else if (api.seat_has_capability(seat, 1)) bound = api.seat_bind_capabilities(seat, 1, 0);
                INFO(Q, "ei_seat_bind_capabilities -> " + std::to_string(bound));
                if (bound < 0) { FAIL(Q, "bind_capabilities 失败，无法创建设备"); api.event_unref(ev); return false; }
            }
            if (t == typeDeviceAdded) {
                dev = api.event_get_device(ev);
                INFO(Q, std::string("device name=\"") + (api.device_get_name(dev) ? api.device_get_name(dev) : "?") + "\"");
                std::string dc;
                for (int cap : {1, 2, 4, 8, 16, 32, 64})
                    dc += std::to_string(cap) + (api.device_has_capability(dev, cap) ? ":yes " : ":no ");
                INFO(Q, "device capabilities: " + dc);
                ei_region_t *reg = api.device_get_region(dev);
                if (reg) {
                    res.regionW = api.region_get_width(reg);
                    res.regionH = api.region_get_height(reg);
                    INFO(Q, "device region = (" + std::to_string(api.region_get_x(reg)) + "," +
                                std::to_string(api.region_get_y(reg)) + ") " +
                                std::to_string(res.regionW) + "x" + std::to_string(res.regionH));
                }
            }
            api.event_unref(ev);
        }
    }
    if (!dev) { FAIL(Q, "等不到 EI_EVENT_DEVICE_ADDED（seat/设备未成功创建）"); return false; }
    res.device = true;

    // 同时抽 ei 消息与 X 事件的统一泵；drain 期间把服务器事件类型打印出来
    auto pumpBoth = [&](EvLog &log, int ms) {
        const long long t0 = now_ms();
        while (now_ms() - t0 < ms) {
            api.dispatch(ei, 0);
            ei_event_t *ev;
            while ((ev = api.get_event(ei))) {
                const int t = api.event_get_type(ev);
                const char *tn = api.event_type_to_string(t);
                INFO(Q, std::string("async event: ") + (tn ? tn : "?"));
                api.event_unref(ev);
            }
            pumpX(dpy, win, log, 20);
        }
    };

    // 关键顺序：必须先把服务器发来的 DEVICE_RESUMED（"你可以开始模拟了"）派发掉，
    // 再调 start_emulating；否则 libei 内部状态会被随后到达的 resumed 消息打回
    // EI_DEVICE_STATE_RESUMED，后续 motion 全部被 libei 自己拒绝（"device is not emulating"）。
    EvLog warm;
    pumpBoth(warm, 250);
    const int rseq = api.device_start_emulating(dev, 1);
    INFO(Q, "ei_device_start_emulating(seq=1) -> " + std::to_string(rseq) +
                " (libei 返回值不是 errno；<0 才是失败)");
    if (rseq < 0) { FAIL(Q, "start_emulating 被拒绝（errno=" + std::string(std::strerror(errno)) + "）"); return false; }
    res.emulating = true;
    pumpBoth(warm, 150);
    ei_region_t *reg = api.device_get_region(dev);
    if (reg) {
        res.regionW = api.region_get_width(reg);
        res.regionH = api.region_get_height(reg);
        INFO(Q, "device region (late) = (" + std::to_string(api.region_get_x(reg)) + "," +
                    std::to_string(api.region_get_y(reg)) + ") " +
                    std::to_string(res.regionW) + "x" + std::to_string(res.regionH));
    } else {
        INFO(Q, "device region = NULL（无 region 映射，按屏幕像素直接给坐标）");
    }

    const int scr = DefaultScreen(dpy);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);

    // 自标定：EIS 绝对设备的坐标系不一定是 Xwayland 的物理像素（可能是合成器逻辑像素）。
    // 用三个已知设备坐标扫描，读 X 指针落点，做两点线性拟合 screen = s*dev + o。
    // 注意：合成器只在「指针真的越过 Xwayland 表面」时才更新 Xwayland 内部指针，
    // 所以只采信"这一步确实产生了 W motion"的样本，否则读数会陈旧。
    struct Pt { double dx, dy; int sx, sy; bool fresh; };
    Pt pts[3] = {{200.0, 200.0, 0, 0, false}, {900.0, 700.0, 0, 0, false}, {1600.0, 1200.0, 0, 0, false}};
    double rxSum = 0, rySum = 0;
    int rxN = 0;
    for (int i = 0; i < 3; ++i) {
        EvLog sweep;
        api.device_pointer_motion_absolute(dev, pts[i].dx, pts[i].dy);
        api.device_frame(dev, api.now ? api.now(ei) : 0);
        pumpBoth(sweep, 500);
        queryPointerAbs(dpy, &pts[i].sx, &pts[i].sy);
        pts[i].fresh = sweep.motion > 0 || sweep.enter > 0;
        INFO(Q, "sweep dev(" + std::to_string(static_cast<int>(pts[i].dx)) + "," +
                    std::to_string(static_cast<int>(pts[i].dy)) + ") -> X(" + std::to_string(pts[i].sx) +
                    "," + std::to_string(pts[i].sy) + ")  W motion=" + std::to_string(sweep.motion) +
                    std::string(pts[i].fresh ? " [fresh]" : " [stale, 忽略]"));
        if (pts[i].fresh && pts[i].dx > 1 && pts[i].dy > 1) {
            rxSum += pts[i].sx / pts[i].dx;
            rySum += pts[i].sy / pts[i].dy;
            ++rxN;
        }
    }
    double sx = rxN ? rxSum / rxN : 1.0;
    double sy = rxN ? rySum / rxN : 1.0;
    if (sx <= 0.05 || sx > 20) sx = 1.0;
    if (sy <= 0.05 || sy > 20) sy = 1.0;
    INFO(Q, "scale: screen = " + std::to_string(sx) + " * dev (逻辑像素 " +
                std::to_string(static_cast<int>(sw / sx)) + "x" + std::to_string(static_cast<int>(sh / sy)) +
                " -> 物理 " + std::to_string(sw) + "x" + std::to_string(sh) + ")");

    const int targetX = wx + w / 2, targetY = wy + h / 2;   // 窗口中心
    const double tx = targetX / sx;
    const double ty = targetY / sy;

    int x0 = 0, y0 = 0;
    queryPointerAbs(dpy, &x0, &y0);
    INFO(Q, "XQueryPointer before inject = (" + std::to_string(x0) + "," + std::to_string(y0) + ")");

    EvLog log;
    const int rcAbs = api.device_pointer_motion_absolute(dev, tx, ty);
    api.device_frame(dev, api.now ? api.now(ei) : 0);
    INFO(Q, "ei_device_pointer_motion_absolute(" + std::to_string(static_cast<int>(tx)) + "," +
                std::to_string(static_cast<int>(ty)) + ") -> " + std::to_string(rcAbs) +
                "  (X 目标 " + std::to_string(targetX) + "," + std::to_string(targetY) + ")");
    pumpBoth(log, 500);
    int x1 = 0, y1 = 0;
    queryPointerAbs(dpy, &x1, &y1);
    INFO(Q, "after abs motion: XQueryPointer=(" + std::to_string(x1) + "," + std::to_string(y1) +
                ")  moved=" + std::string((x1 != x0 || y1 != y0) ? "yes" : "no") +
                "  W motion=" + std::to_string(log.motion) + " enter=" + std::to_string(log.enter));
    if (log.firstx >= 0)
        INFO(Q, "W first MotionNotify screen=(" + std::to_string(wx + log.firstx) + "," +
                    std::to_string(wy + log.firsty) + ")");

    // 有些实现只认相对移动；仅当设备具备相对 pointer 能力时才试，避免 libei 报 "not a pointer"
    EvLog rlog;
    if (api.device_has_capability(dev, 1)) {
        const int rcRel = api.device_pointer_motion(dev, 16.0, 16.0);
        api.device_frame(dev, api.now ? api.now(ei) : 0);
        INFO(Q, "ei_device_pointer_motion(+16,+16) -> " + std::to_string(rcRel));
        pumpBoth(rlog, 300);
        int x2 = 0, y2 = 0;
        queryPointerAbs(dpy, &x2, &y2);
        INFO(Q, "after rel motion: XQueryPointer=(" + std::to_string(x2) + "," + std::to_string(y2) +
                    ")  W motion=" + std::to_string(rlog.motion));
    } else {
        INFO(Q, "设备无相对 pointer 能力（cap 1），跳过 ei_device_pointer_motion");
    }

    // 按键（绝对设备带 button 能力）。按住不放，同时读 X 侧按键掩码：
    // 若掩码出现 Button1Mask，说明合成器真的把 press 传给了 Xwayland。
    EvLog blog;
    for (int attempt = 1; attempt <= 3; ++attempt) {
        int bx = 0, by = 0;
        unsigned maskBefore = 0, maskHeld = 0;
        queryPointerAbs(dpy, &bx, &by, &maskBefore);
        const int rcb = api.device_button_button(dev, 0x110 /*BTN_LEFT*/, 1);
        api.device_frame(dev, api.now ? api.now(ei) : 0);
        const int before = blog.press;
        for (int k = 0; k < 10; ++k) {           // 按住 1s，边等边看掩码
            pumpBoth(blog, 100);
            queryPointerAbs(dpy, &bx, &by, &maskHeld);
            if (maskHeld & Button1Mask) break;
        }
        INFO(Q, "attempt " + std::to_string(attempt) + ": button(press)->" + std::to_string(rcb) +
                    "  X mask before=0x" + std::to_string(maskBefore) + " held=0x" + std::to_string(maskHeld) +
                    "  Button1Mask=" + std::string((maskHeld & Button1Mask) ? "SET" : "clear") +
                    "  W press+" + std::to_string(blog.press - before));
        api.device_button_button(dev, 0x110, 0);
        api.device_frame(dev, api.now ? api.now(ei) : 0);
        pumpBoth(blog, 300);
        INFO(Q, "attempt " + std::to_string(attempt) + " released: W press=" + std::to_string(blog.press) +
                    " release=" + std::to_string(blog.release));
        if (blog.press > 0) break;
    }

    // 对照：滚轮（若连 scroll 都送不到，说明问题在"按键类事件"整体）
    if (blog.press == 0) {
        INFO(Q, "control: 试着发一次滚轮，确认是否只有按键被丢弃");
        EvLog slog;
        const int rcs = api.device_scroll_discrete ? api.device_scroll_discrete(dev, 0, -1) : -999;
        api.device_frame(dev, api.now ? api.now(ei) : 0);
        pumpBoth(slog, 400);
        INFO(Q, "ei_device_scroll_discrete(0,-1) -> " + std::to_string(rcs) +
                    "  W press=" + std::to_string(slog.press));
    }

    res.motionEvents = log.motion + rlog.motion + blog.motion;
    res.enter = log.enter + rlog.enter + blog.enter;
    res.firstX = log.firstx;
    res.firstY = log.firsty;
    if (blog.firstx >= 0) { res.firstX = blog.firstx; res.firstY = blog.firsty; }
    res.buttonPress = blog.press;

    api.device_button_button(dev, 0x110, 0);
    api.device_frame(dev, api.now ? api.now(ei) : 0);
    const long long t2 = now_ms();
    while (now_ms() - t2 < 200) {
        api.dispatch(ei, 0);
        ei_event_t *ev;
        while ((ev = api.get_event(ei))) api.event_unref(ev);
        pumpX(dpy, win, blog, 30);
    }
    return true;
}

// ---------------------------------------------------------------- Q3：直连 kwin EIS socket

static std::vector<std::string> findEisSockets()
{
    std::vector<std::string> out;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (!rt) rt = "/run/user/1000";
    const std::string dir = rt;
    const std::string cmd = "ls -1 " + dir + "/kwin-xwayland-eis-socket* 2>/dev/null";
    FILE *fp = popen(cmd.c_str(), "r");
    if (!fp) return out;
    char buf[4096];
    while (fgets(buf, sizeof buf, fp)) {
        std::string s(buf);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (s.empty()) continue;
        if (s.size() > 5 && s.compare(s.size() - 5, 5, ".lock") == 0) { out.push_back(s + "  (stale lock, NOT a socket)"); continue; }
        out.push_back(s);
    }
    pclose(fp);
    return out;
}

static void q3_socket(Display *dpy)
{
    const char *Q = "Q3";
    std::printf("\n=== Q3: 直连 KWin EIS socket (libei, dlopen) ===\n");
    std::string err;
    EiApi api;
    if (!eiLoad(&api, err)) { UNKN(Q, err); return; }
    INFO(Q, err);

    const auto socks = findEisSockets();
    if (socks.empty()) INFO(Q, "no $XDG_RUNTIME_DIR/kwin-xwayland-eis-socket* entry at all");
    for (auto &s : socks) INFO(Q, "candidate: " + s);

    std::string path;
    for (auto &s : socks) {
        if (s.find("(stale lock") == std::string::npos) path = s;
    }
    if (path.empty()) {
        UNKN(Q, "本机没有可连接的 kwin EIS socket 文件（只有 .lock 残留）：EIS 目录项由 Xwayland 启动时创建，"
                "当前不存在 → 此通道在本环境无法建立。见 Q3B 的 portal ConnectToEIS 方案。");
        return;
    }

    int wx = 0, wy = 0;
    const int scr = DefaultScreen(dpy);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    const Window win = makeTestWin(dpy, "spike-inputpath-W-q3", sw / 3, sh / 3, &wx, &wy);
    EvLog sink;
    pumpX(dpy, win, sink, 100);

    ei_t *ei = api.new_sender(nullptr);
    if (!ei) { FAIL(Q, "ei_new_sender returned NULL"); XDestroyWindow(dpy, win); return; }
    if (api.log_set_priority) api.log_set_priority(ei, 20);
    if (api.log_set_handler) api.log_set_handler(ei, eiLogCb);

    const int rc = api.setup_backend_socket(ei, path.c_str());
    INFO(Q, "ei_setup_backend_socket(\"" + path + "\") -> " + std::to_string(rc) +
                (rc < 0 ? std::string(" errno=") + std::strerror(errno) : ""));
    if (rc < 0) {
        FAIL(Q, "连接 KWin EIS socket 失败（" + std::string(std::strerror(errno)) + "）");
        api.unref(ei);
        XDestroyWindow(dpy, win);
        return;
    }

    EiInjectResult res;
    const bool ok = eiInject(api, ei, dpy, win, wx, wy, sw / 3, sh / 3, Q, res);
    if (ok) {
        if (res.buttonPress > 0 && res.motionEvents > 0)
            PASS(Q, "EIS 注入被合成器真实派发：W 收到 motion=" + std::to_string(res.motionEvents) +
                        " enter=" + std::to_string(res.enter) + " press=" + std::to_string(res.buttonPress));
        else
            FAIL(Q, "EIS 设备已建立但 W 未收到事件：motion=" + std::to_string(res.motionEvents) +
                        " enter=" + std::to_string(res.enter) + " press=" + std::to_string(res.buttonPress));
    }
    if (api.disconnect) api.disconnect(ei);
    api.unref(ei);
    XDestroyWindow(dpy, win);
    XSync(dpy, False);
}

// ---------------------------------------------------------------- Q3-SELF：自带 libeis 服务器验证 socket 语义
// 目的：(1) 证明"有 socket 时我们的 libei 客户端代码可用"；
//       (2) 验证 libeis 的 socket 后端在首个客户端连上后是否 unlink 掉 socket 文件、
//           以及是否只接受一个客户端 —— 这解释了为什么直连 kwin-xwayland-eis-socket 不可行。
struct EisApi {
    void *h = nullptr;
    void *(*new_server)(void *user_data) = nullptr;
    int (*setup_backend_socket)(void *, const char *path) = nullptr;
    int (*get_fd)(void *) = nullptr;
    int (*dispatch)(void *, unsigned long long timeout) = nullptr;
    void *(*get_event)(void *) = nullptr;
    int (*event_get_type)(void *) = nullptr;
    const char *(*event_type_to_string)(int) = nullptr;
    void (*unref)(void *) = nullptr;
};

static void q3_self(Display *dpy)
{
    const char *Q = "Q3SELF";
    (void)dpy;
    std::printf("\n=== Q3-SELF: libeis 自建 socket 服务器的客户端语义 ===\n");
    EisApi eis;
    eis.h = dlopen("libeis.so.1", RTLD_NOW);
    if (!eis.h) { UNKN(Q, std::string("dlopen libeis.so.1: ") + dlerror()); return; }
    eis.new_server = reinterpret_cast<decltype(eis.new_server)>(dlsym(eis.h, "eis_new"));
    if (!eis.new_server) eis.new_server = reinterpret_cast<decltype(eis.new_server)>(dlsym(eis.h, "eis_new_server"));
    eis.setup_backend_socket = reinterpret_cast<decltype(eis.setup_backend_socket)>(dlsym(eis.h, "eis_setup_backend_socket"));
    eis.get_fd = reinterpret_cast<decltype(eis.get_fd)>(dlsym(eis.h, "eis_get_fd"));
    eis.dispatch = reinterpret_cast<decltype(eis.dispatch)>(dlsym(eis.h, "eis_dispatch"));
    eis.get_event = reinterpret_cast<decltype(eis.get_event)>(dlsym(eis.h, "eis_get_event"));
    eis.event_get_type = reinterpret_cast<decltype(eis.event_get_type)>(dlsym(eis.h, "eis_event_get_type"));
    eis.event_type_to_string = reinterpret_cast<decltype(eis.event_type_to_string)>(dlsym(eis.h, "eis_event_type_to_string"));
    eis.event_type_to_string = reinterpret_cast<decltype(eis.event_type_to_string)>(dlsym(eis.h, "eis_event_type_to_string"));
    eis.unref = reinterpret_cast<decltype(eis.unref)>(dlsym(eis.h, "eis_unref"));
    if (!eis.new_server || !eis.setup_backend_socket || !eis.get_fd) {
        UNKN(Q, "libeis 缺少 eis_new_server/eis_setup_backend_socket/eis_get_fd，跳过");
        return;
    }
    std::string err;
    EiApi api;
    if (!eiLoad(&api, err)) { UNKN(Q, err); return; }

    const std::string path = "/tmp/spike-eis-selftest-" + std::to_string(getpid()) + ".sock";
    void *server = eis.new_server(nullptr);
    const int rc = eis.setup_backend_socket(server, path.c_str());
    INFO(Q, "eis_setup_backend_socket(\"" + path + "\") -> " + std::to_string(rc));
    if (rc < 0) { FAIL(Q, "无法创建测试用 EIS socket"); return; }
    struct stat st;
    INFO(Q, "socket 文件存在=" + std::string(stat(path.c_str(), &st) == 0 ? "yes" : "no"));

    ei_t *c1 = api.new_sender(nullptr);
    const int r1 = api.setup_backend_socket(c1, path.c_str());
    INFO(Q, "client#1 ei_setup_backend_socket -> " + std::to_string(r1) +
                (r1 < 0 ? std::string(" errno=") + std::strerror(errno) : ""));
    // 让服务器接受连接
    for (int i = 0; i < 20; ++i) {
        eis.dispatch(server, 0);
        void *ev;
        while ((ev = eis.get_event(server))) {
            const int t = eis.event_get_type ? eis.event_get_type(ev) : -1;
            const char *tn = eis.event_type_to_string ? eis.event_type_to_string(t) : "?";
            INFO(Q, std::string("server event: ") + (tn ? tn : "?"));
        }
        api.dispatch(c1, 0);
        ei_event_t *cev;
        while ((cev = api.get_event(c1))) api.event_unref(cev);
        usleep(20 * 1000);
    }
    INFO(Q, "首个客户端连上后 socket 文件仍存在=" +
                std::string(stat(path.c_str(), &st) == 0 ? "yes" : "NO（已 unlink）"));
    ei_t *c2 = api.new_sender(nullptr);
    const int r2 = api.setup_backend_socket(c2, path.c_str());
    INFO(Q, "client#2 ei_setup_backend_socket -> " + std::to_string(r2) +
                (r2 < 0 ? std::string(" errno=") + std::strerror(errno) : " (文件已被 unlink 时这里会 ENOENT/ECONNREFUSED)"));
    if (r1 == 0)
        PASS(Q, "libei 客户端可经 unix socket 连上 EIS 服务器（说明 Q3 代码路径本身可用；"
                "本机 KWin socket 文件已不存在，故直连通道不可用）");
    else
        FAIL(Q, "客户端连自建 socket 也失败，说明代码路径有问题");
    api.unref(c1);
    if (r2 == 0) api.unref(c2);
    if (eis.unref) eis.unref(server);
    unlink(path.c_str());
    unlink((path + ".lock").c_str());
}

// ---------------------------------------------------------------- Q3B：portal RemoteDesktop.ConnectToEIS

struct PortalCtx {
    sd_bus *bus = nullptr;
    std::string waitPath;
    int response = -1;
    std::string session;
    std::string restoreToken;
    bool got = false;
};

static int onResponse(sd_bus_message *m, void *userdata, sd_bus_error *)
{
    auto *ctx = static_cast<PortalCtx *>(userdata);
    const char *path = sd_bus_message_get_path(m);
    if (!path || ctx->waitPath != path) return 0;
    uint32_t resp = 99;
    if (sd_bus_message_read(m, "u", &resp) < 0) return 0;
    ctx->response = static_cast<int>(resp);
    if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sv}") >= 0) {
        const char *key = nullptr;
        while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
            sd_bus_message_read(m, "s", &key);
            if (key && std::strcmp(key, "session_handle") == 0) {
                const char *v = nullptr;
                if (sd_bus_message_read(m, "v", "s", &v) >= 0 && v) ctx->session = v;
            } else if (key && std::strcmp(key, "restore_token") == 0) {
                const char *v = nullptr;
                if (sd_bus_message_read(m, "v", "s", &v) >= 0 && v) ctx->restoreToken = v;
            } else {
                sd_bus_message_skip(m, "v");
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }
    ctx->got = true;
    return 0;
}

static int waitForResponse(PortalCtx &ctx, int timeoutMs)
{
    const long long deadline = now_ms() + timeoutMs;
    while (!ctx.got && now_ms() < deadline) {
        sd_bus_process(ctx.bus, nullptr);
        if (ctx.got) break;
        sd_bus_wait(ctx.bus, 50 * 1000);
    }
    return ctx.got ? ctx.response : -1;
}

// 发一个会返回 Request 对象的方法，并等 Response 信号
static bool portalRequest(PortalCtx &ctx, const char *member, const char *sessionOrNull,
                          const char *parentWindowOrNull, const char *handleToken,
                          const char *sessionToken, int timeoutMs, const char *Q,
                          uint32_t persistMode = 0)
{
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *msg = nullptr, *reply = nullptr;
    int r = sd_bus_message_new_method_call(ctx.bus, &msg, "org.freedesktop.portal.Desktop",
                                           "/org/freedesktop/portal/desktop",
                                           "org.freedesktop.portal.RemoteDesktop", member);
    if (r < 0) { FAIL(Q, std::string("new_method_call: ") + std::strerror(-r)); return false; }
    if (sessionOrNull) sd_bus_message_append(msg, "o", sessionOrNull);   // session_handle 是 object path
    if (parentWindowOrNull) sd_bus_message_append(msg, "s", parentWindowOrNull);
    r = sd_bus_message_open_container(msg, SD_BUS_TYPE_ARRAY, "{sv}");
    if (r >= 0 && handleToken) {
        sd_bus_message_open_container(msg, SD_BUS_TYPE_DICT_ENTRY, "sv");
        sd_bus_message_append(msg, "s", "handle_token");
        sd_bus_message_append(msg, "v", "s", handleToken);
        sd_bus_message_close_container(msg);
    }
    if (r >= 0 && sessionToken) {
        sd_bus_message_open_container(msg, SD_BUS_TYPE_DICT_ENTRY, "sv");
        sd_bus_message_append(msg, "s", "session_handle_token");
        sd_bus_message_append(msg, "v", "s", sessionToken);
        sd_bus_message_close_container(msg);
    }
    if (r >= 0 && persistMode != 0) {
        // persist_mode=2：允许 portal 记住授权，下次可用 restore_token 免弹窗
        sd_bus_message_open_container(msg, SD_BUS_TYPE_DICT_ENTRY, "sv");
        sd_bus_message_append(msg, "s", "persist_mode");
        sd_bus_message_append(msg, "v", "u", persistMode);
        sd_bus_message_close_container(msg);
    }
    if (r >= 0) sd_bus_message_close_container(msg);

    r = sd_bus_call(ctx.bus, msg, 10 * 1000 * 1000ULL, &error, &reply);
    sd_bus_message_unref(msg);
    if (r < 0) {
        FAIL(Q, std::string(member) + " call failed: " + (error.message ? error.message : std::strerror(-r)));
        sd_bus_error_free(&error);
        return false;
    }
    const char *reqPath = nullptr;
    if (sd_bus_message_read(reply, "o", &reqPath) < 0 || !reqPath) {
        FAIL(Q, std::string(member) + ": reply has no request object path");
        sd_bus_message_unref(reply);
        return false;
    }
    ctx.waitPath = reqPath;
    ctx.got = false;
    ctx.response = -1;
    INFO(Q, std::string(member) + " -> request " + reqPath);
    sd_bus_message_unref(reply);

    const int resp = waitForResponse(ctx, timeoutMs);
    INFO(Q, std::string(member) + " Response=" + std::to_string(resp) +
                (ctx.session.empty() ? "" : " session=" + ctx.session));
    if (resp < 0) { FAIL(Q, std::string(member) + ": 等 Response 信号超时"); return false; }
    if (resp != 0) { FAIL(Q, std::string(member) + ": 用户拒绝/取消 (Response=" + std::to_string(resp) + ")"); return false; }
    return true;
}

static void q3b_portal(Display *dpy, bool stopBeforeStart = false)
{
    const char *Q = "Q3B";
    std::printf("\n=== Q3B: xdg-desktop-portal RemoteDesktop.ConnectToEIS -> libei ===\n");
    std::string err;
    EiApi api;
    if (!eiLoad(&api, err)) { UNKN(Q, err); return; }

    PortalCtx ctx;
    int r = sd_bus_open_user(&ctx.bus);
    if (r < 0) { UNKN(Q, "sd_bus_open_user failed: " + std::string(std::strerror(-r)) + " (DBUS_SESSION_BUS_ADDRESS?)"); return; }

    sd_bus_slot *slot = nullptr;
    r = sd_bus_add_match(ctx.bus,
                         &slot,
                         "type='signal',interface='org.freedesktop.portal.Request',member='Response',path_namespace='/org/freedesktop/portal/desktop'",
                         onResponse, &ctx);
    if (r < 0) { UNKN(Q, "add_match failed: " + std::string(std::strerror(-r))); return; }
    sd_bus_process(ctx.bus, nullptr);

    const std::string tok = "wsprobe" + std::to_string(getpid());
    if (!portalRequest(ctx, "CreateSession", nullptr, nullptr,
                       (tok + "cs").c_str(), (tok + "sess").c_str(), 10000, Q)) { return; }

    // SelectDevices: types=2 -> pointer
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *msg = nullptr, *reply = nullptr;
    r = sd_bus_message_new_method_call(ctx.bus, &msg, "org.freedesktop.portal.Desktop",
                                       "/org/freedesktop/portal/desktop",
                                       "org.freedesktop.portal.RemoteDesktop", "SelectDevices");
    sd_bus_message_append(msg, "o", ctx.session.c_str());
    sd_bus_message_open_container(msg, SD_BUS_TYPE_ARRAY, "{sv}");
    sd_bus_message_open_container(msg, SD_BUS_TYPE_DICT_ENTRY, "sv");
    sd_bus_message_append(msg, "s", "types");
    sd_bus_message_append(msg, "v", "u", static_cast<uint32_t>(2));
    sd_bus_message_close_container(msg);
    sd_bus_message_close_container(msg);
    r = sd_bus_call(ctx.bus, msg, 10 * 1000 * 1000ULL, &error, &reply);
    sd_bus_message_unref(msg);
    if (r < 0) {
        FAIL(Q, "SelectDevices failed: " + std::string(error.message ? error.message : std::strerror(-r)));
        sd_bus_error_free(&error);
        return;
    }
    const char *selPath = nullptr;
    if (sd_bus_message_read(reply, "o", &selPath) >= 0 && selPath) INFO(Q, std::string("SelectDevices -> ") + selPath);
    sd_bus_message_unref(reply);
    ctx.waitPath = selPath ? selPath : "";
    ctx.got = false;
    const int selResp = ctx.waitPath.empty() ? -1 : waitForResponse(ctx, 5000);
    INFO(Q, "SelectDevices Response=" + std::to_string(selResp) + "（超时不致命）");
    ctx.response = -1;

    if (stopBeforeStart) {
        PASS(Q, "CreateSession + SelectDevices 成功（D-Bus 通路可用），已按 --q3b-pre 停在 Start 之前");
        return;
    }

    std::printf("\n####  需要你（人类）点一下：KDE 会弹出「远程桌面/共享屏幕」授权对话框，请点【允许 / Share】\n");
    std::printf("####  正在等待授权（最多 150 秒）...\n");
    std::fflush(stdout);
    if (!portalRequest(ctx, "Start", ctx.session.c_str(), "", (tok + "st").c_str(), nullptr, 150000, Q, 2)) return;
    if (!ctx.restoreToken.empty())
        INFO(Q, "restore_token="" + ctx.restoreToken + ""（持久化后可免授权弹窗，需在 SelectDevices/Start 里回传）");

    // ConnectToEIS 直接返回 fd（h）
    r = sd_bus_message_new_method_call(ctx.bus, &msg, "org.freedesktop.portal.Desktop",
                                       "/org/freedesktop/portal/desktop",
                                       "org.freedesktop.portal.RemoteDesktop", "ConnectToEIS");
    if (r < 0) { FAIL(Q, "new_method_call ConnectToEIS failed"); return; }
    sd_bus_message_append(msg, "o", ctx.session.c_str());
    sd_bus_message_open_container(msg, SD_BUS_TYPE_ARRAY, "{sv}");
    sd_bus_message_close_container(msg);
    r = sd_bus_call(ctx.bus, msg, 10 * 1000 * 1000ULL, &error, &reply);
    sd_bus_message_unref(msg);
    if (r < 0) {
        FAIL(Q, "ConnectToEIS failed: " + std::string(error.message ? error.message : std::strerror(-r)));
        sd_bus_error_free(&error);
        return;
    }
    int rawfd = -1;
    if (sd_bus_message_read(reply, "h", &rawfd) < 0 || rawfd < 0) {
        FAIL(Q, "ConnectToEIS 返回的 fd 无法读取（portal 版本不支持 EIS?）");
        sd_bus_message_unref(reply);
        return;
    }
    // sd-bus 在 message unref 时会 close 掉它持有的 fd，必须先 dup。
    const int eisfd = dup(rawfd);
    INFO(Q, "ConnectToEIS -> EIS fd=" + std::to_string(rawfd) + " (dup=" + std::to_string(eisfd) + ")");
    sd_bus_message_unref(reply);
    {
        struct stat st;
        const int fr = fstat(eisfd, &st);
        int soType = -1;
        socklen_t sl = sizeof soType;
        const int gr = getsockopt(eisfd, SOL_SOCKET, SO_TYPE, &soType, &sl);
        struct sockaddr_un sa;
        socklen_t sal = sizeof sa;
        std::memset(&sa, 0, sizeof sa);
        const int pn = getpeername(eisfd, reinterpret_cast<struct sockaddr *>(&sa), &sal);
        INFO(Q, "fd diag: fstat=" + std::to_string(fr) + " isSocket=" +
                    std::string(fr == 0 && S_ISSOCK(st.st_mode) ? "yes" : "no") +
                    " SO_TYPE=" + std::to_string(gr == 0 ? soType : -1) +
                    " getpeername=" + std::to_string(pn));
        // EIS 服务器握手应立刻可读；peek 一下确认 fd 是活的
        const int fl = fcntl(eisfd, F_GETFL);
        fcntl(eisfd, F_SETFL, fl | O_NONBLOCK);
        unsigned char peek[64];
        const ssize_t n = recv(eisfd, peek, sizeof peek, MSG_PEEK);
        fcntl(eisfd, F_SETFL, fl);
        std::string hex;
        for (ssize_t i = 0; i < n && i < 16; ++i) {
            char b[8];
            std::snprintf(b, sizeof b, "%02x ", peek[i]);
            hex += b;
        }
        INFO(Q, "fd diag: MSG_PEEK recv=" + std::to_string(n) +
                    (n > 0 ? " bytes=[" + hex + "]" : std::string(" errno=") + std::strerror(errno)));

        // 对照实验：libei 是否接受一个自建 socketpair（证明 dlopen/函数指针本身没问题）
        int sv[2] = {-1, -1};
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0) {
            ei_t *ctrl = api.new_sender(nullptr);
            const int crc = ctrl ? api.setup_backend_fd(ctrl, sv[0]) : -999;
            INFO(Q, "control: ei_setup_backend_fd(own socketpair) -> " + std::to_string(crc));
            if (crc >= 0) close(sv[0]); // libei 接管所有权
            if (ctrl) api.unref(ctrl);
            if (sv[1] >= 0) close(sv[1]);
        }
    }

    const int scr = DefaultScreen(dpy);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    int wx = 0, wy = 0;
    // 全屏 W：合成器指针无论落到屏幕哪里都在 W 内，Xwayland 因此总会更新内部指针，
    // XQueryPointer 才是可信的合成器指针读数（否则指针一离开 X 表面读数就变陈旧）。
    const Window win = makeTestWin(dpy, "spike-inputpath-W-q3b", sw, sh, &wx, &wy);
    EvLog sink;
    pumpX(dpy, win, sink, 100);
    INFO(Q, "test window W=fullscreen (" + std::to_string(wx) + "," + std::to_string(wy) + ") " +
                std::to_string(sw) + "x" + std::to_string(sh));

    ei_t *ei = api.new_sender(nullptr);
    if (!ei) { FAIL(Q, "ei_new_sender NULL"); return; }
    if (api.log_set_priority) api.log_set_priority(ei, 20);
    if (api.log_set_handler) api.log_set_handler(ei, eiLogCb);
    const int src = api.setup_backend_fd(ei, eisfd);
    INFO(Q, "ei_setup_backend_fd -> " + std::to_string(src) + (src < 0 ? std::string(" errno=") + std::strerror(errno) : ""));
    if (src < 0) { FAIL(Q, "libei 拒绝 portal 给出的 EIS fd"); api.unref(ei); return; }

    EiInjectResult res;
    const bool ok = eiInject(api, ei, dpy, win, wx, wy, sw, sh, Q, res);
    if (ok) {
        if (res.buttonPress > 0 && res.motionEvents > 0)
            PASS(Q, "portal EIS 注入被合成器真实派发：W 收到 motion=" + std::to_string(res.motionEvents) +
                        " enter=" + std::to_string(res.enter) + " press=" + std::to_string(res.buttonPress) +
                        " first=(" + std::to_string(wx + res.firstX) + "," + std::to_string(wy + res.firstY) + ")");
        else
            FAIL(Q, "EIS 设备已建立但 W 未收到事件：motion=" + std::to_string(res.motionEvents) +
                        " enter=" + std::to_string(res.enter) + " press=" + std::to_string(res.buttonPress));
    }
    if (api.disconnect) api.disconnect(ei);
    api.unref(ei);
    XDestroyWindow(dpy, win);
    XSync(dpy, False);
}

// ---------------------------------------------------------------- main

int main(int argc, char **argv)
{
    bool q1 = false, q2 = false, q3 = false, q3b = false, q3bPre = false, q3Self = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--q1") q1 = true;
        else if (a == "--q2") q2 = true;
        else if (a == "--q3") q3 = true;
        else if (a == "--q3b") q3b = true;
        else if (a == "--q3b-pre") q3bPre = true;
        else if (a == "--q3-self") q3Self = true;
        else if (a == "--all") { q1 = q2 = q3 = q3b = true; }
        else {
            std::printf("usage: %s [--q1] [--q2] [--q3] [--q3b] [--all]\n", argv[0]);
            std::printf("  --q1  XWarpPointer vs compositor pointer (needs a human nudge)\n");
            std::printf("  --q2  XTest fake motion/button\n");
            std::printf("  --q3  direct libei -> $XDG_RUNTIME_DIR/kwin-xwayland-eis-socket*\n");
            std::printf("  --q3b libei -> xdg-desktop-portal RemoteDesktop.ConnectToEIS\n");
            return 2;
        }
    }
    if (!q1 && !q2 && !q3 && !q3b && !q3bPre && !q3Self) q1 = q2 = q3 = true;

    Display *dpy = XOpenDisplay(nullptr);
    if (!dpy) { std::printf("FATAL cannot open DISPLAY (set DISPLAY/XAUTHORITY)\n"); return 2; }
    const int scr = DefaultScreen(dpy);
    std::printf("display=%s  screen=%dx%d  server=%s\n", DisplayString(dpy), DisplayWidth(dpy, scr),
                DisplayHeight(dpy, scr), ServerVendor(dpy));
    std::fflush(stdout);

    if (q1) q1_warp(dpy);
    if (q2) q2_xtest(dpy);
    if (q3) q3_socket(dpy);
    if (q3Self) q3_self(dpy);
    if (q3b) q3b_portal(dpy, false);
    else if (q3bPre) q3b_portal(dpy, true);

    std::printf("\n==== SUMMARY: pass=%d fail=%d unknown=%d ====\n", g_pass, g_fail, g_unknown);
    XCloseDisplay(dpy);
    return g_fail == 0 ? 0 : 1;
}
