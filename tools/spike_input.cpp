// 输入坐标映射探针：目标窗固定在屏幕上，缩放窗全屏且输入穿透。
// 回答一个问题：把指针“搬进”游戏窗（XWarpPointer）或直接合成事件（XTest），
// 游戏窗能否收到带正确坐标的真实事件？——这是 Magpie 输入模型在 X11 上的关键一环。
//
// 编译： g++ -O1 -o build/tools/spike_input tools/spike_input.cpp -lX11 -lXext -lXtst -lXi
// 运行： ./build/tools/spike_input

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/XTest.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <unistd.h>

static int g_fail = 0;
static void pass(const char *w, const char *d = "") { std::printf("PASS  %-44s %s\n", w, d); }
static void fail(const char *w, const char *d = "") { std::printf("FAIL  %-44s %s\n", w, d); ++g_fail; }
static void info(const char *w, const char *d = "") { std::printf("INFO  %-44s %s\n", w, d); }

struct Counters { int motion = 0; int enter = 0; int button = 0; int leave = 0; };

static void collect(Display *dpy, Window win, Counters &c, int ms)
{
    c = Counters{};
    for (int waited = 0; waited < ms; waited += 10) {
        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.xany.window != win) continue;
            if (ev.type == MotionNotify) ++c.motion;
            else if (ev.type == EnterNotify) ++c.enter;
            else if (ev.type == LeaveNotify) ++c.leave;
            else if (ev.type == ButtonPress) ++c.button;
        }
        usleep(10 * 1000);
    }
}

int main()
{
    Display *dpy = XOpenDisplay(nullptr);
    if (!dpy) { std::printf("FAIL  XOpenDisplay\n"); return 2; }
    const int scr = DefaultScreen(dpy);
    const Window root = RootWindow(dpy, scr);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    int se = 0, sb = 0;
    const bool haveShape = XShapeQueryExtension(dpy, &se, &sb) != 0;
    int te = 0, tb = 0, tmaj = 0, tmin = 0;
    const bool haveXtst = XTestQueryExtension(dpy, &te, &tb, &tmaj, &tmin) != 0;

    // 目标窗（模拟游戏），固定在 (120,120)
    const int tx = 120, ty = 120, tw = 480, th = 320;
    XSetWindowAttributes ta;
    ta.background_pixel = 0x20C020;
    ta.event_mask = ButtonPressMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask;
    Window target = XCreateWindow(dpy, root, tx, ty, tw, th, 0, CopyFromParent, InputOutput,
                                  CopyFromParent, CWBackPixel | CWEventMask, &ta);
    XStoreName(dpy, target, "input-target-game");
    XMapRaised(dpy, target);

    // 缩放窗：全屏、只画 4px 边框、输入形状置空
    XSetWindowAttributes oa;
    oa.override_redirect = True;
    oa.background_pixel = 0x141414;
    oa.event_mask = ButtonPressMask | PointerMotionMask;
    Window overlay = XCreateWindow(dpy, root, 0, 0, sw, sh, 0, CopyFromParent, InputOutput,
                                   CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &oa);
    XStoreName(dpy, overlay, "input-scaling-window");
    XRectangle frame[4] = {
        { 0, 0, (unsigned short) sw, 4 }, { 0, (short) (sh - 4), (unsigned short) sw, 4 },
        { 0, 0, 4, (unsigned short) sh }, { (short) (sw - 4), 0, 4, (unsigned short) sh },
    };
    if (haveShape) {
        XShapeCombineRectangles(dpy, overlay, ShapeBounding, 0, 0, frame, 4, ShapeSet, Unsorted);
    }
    XMapRaised(dpy, overlay);
    XSync(dpy, False);
    usleep(300 * 1000);
    if (haveShape) {
        XShapeCombineRectangles(dpy, overlay, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
        XSync(dpy, False);
    }

    Window rr = None, ch = None;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    char buf[192];

    // 起点：目标窗之外
    XWarpPointer(dpy, None, root, 0, 0, 0, 0, sw - 40, sh - 40);
    XSync(dpy, False);
    usleep(200 * 1000);
    collect(dpy, target, *(new Counters), 50);

    // 测试 1：把指针搬进目标窗中心
    Counters c1;
    XWarpPointer(dpy, None, root, 0, 0, 0, 0, tx + tw / 2, ty + th / 2);
    XSync(dpy, False);
    collect(dpy, target, c1, 400);
    std::snprintf(buf, sizeof buf, "enter=%d motion=%d leave=%d", c1.enter, c1.motion, c1.leave);
    if (c1.enter > 0 || c1.motion > 0) pass("XWarpPointer 搬入 -> 游戏窗收到指针事件", buf);
    else fail("XWarpPointer 搬入 -> 游戏窗收到指针事件", buf);

    // 测试 2：在目标窗内小范围 warp（模拟每帧跟随）
    Counters c2;
    for (int i = 0; i < 10; ++i) {
        XWarpPointer(dpy, None, root, 0, 0, 0, 0, tx + tw / 2 + i * 3, ty + th / 2 + i * 2);
        XSync(dpy, False);
        usleep(20 * 1000);
    }
    collect(dpy, target, c2, 200);
    std::snprintf(buf, sizeof buf, "motion=%d", c2.motion);
    if (c2.motion > 0) pass("窗内连续 warp -> 游戏窗收到移动", buf);
    else fail("窗内连续 warp -> 游戏窗收到移动", buf);

    // 测试 3：XTest 合成移动
    Counters c3;
    if (haveXtst) {
        for (int i = 0; i < 10; ++i) {
            XTestFakeMotionEvent(dpy, scr, tx + 100 + i * 4, ty + 100 + i * 3, CurrentTime);
            XFlush(dpy);
            usleep(20 * 1000);
        }
        collect(dpy, target, c3, 200);
        std::snprintf(buf, sizeof buf, "motion=%d", c3.motion);
        if (c3.motion > 0) pass("XTest 合成移动 -> 游戏窗收到移动", buf);
        else fail("XTest 合成移动 -> 游戏窗收到移动", buf);
    }

    // 测试 4：XTest 合成点击（指针已在窗内）
    Counters c4;
    if (haveXtst) {
        XTestFakeButtonEvent(dpy, 1, True, CurrentTime);
        XTestFakeButtonEvent(dpy, 1, False, CurrentTime);
        XFlush(dpy);
        collect(dpy, target, c4, 400);
        std::snprintf(buf, sizeof buf, "button=%d", c4.button);
        if (c4.button > 0) pass("XTest 合成点击 -> 游戏窗收到 ButtonPress", buf);
        else fail("XTest 合成点击 -> 游戏窗收到 ButtonPress", buf);
    }

    // 测试 5：XSendEvent 直投（现有实现路线）
    Counters c5;
    {
        XEvent ev;
        std::memset(&ev, 0, sizeof ev);
        ev.xbutton.type = ButtonPress;
        ev.xbutton.display = dpy;
        ev.xbutton.window = target;
        ev.xbutton.root = root;
        ev.xbutton.subwindow = None;
        ev.xbutton.time = CurrentTime;
        ev.xbutton.x = 100;
        ev.xbutton.y = 80;
        ev.xbutton.x_root = tx + 100;
        ev.xbutton.y_root = ty + 80;
        ev.xbutton.state = 0;
        ev.xbutton.button = Button1;
        ev.xbutton.same_screen = True;
        XSendEvent(dpy, target, False, ButtonPressMask, &ev);
        XFlush(dpy);
        collect(dpy, target, c5, 300);
        std::snprintf(buf, sizeof buf, "button=%d", c5.button);
        if (c5.button > 0) pass("XSendEvent 直投 -> 游戏窗收到 ButtonPress", buf);
        else fail("XSendEvent 直投 -> 游戏窗收到 ButtonPress", buf);
    }

    // 结束时指针下是谁
    XQueryPointer(dpy, root, &rr, &ch, &rx, &ry, &wx, &wy, &mask);
    std::snprintf(buf, sizeof buf, "指针=(%d,%d) 指针下=0x%lx target=0x%lx overlay=0x%lx", rx, ry, ch, target, overlay);
    info("收尾状态", buf);

    XDestroyWindow(dpy, overlay);
    XDestroyWindow(dpy, target);
    XSync(dpy, False);
    XCloseDisplay(dpy);

    std::printf("\n");
    if (g_fail == 0) std::printf("VERDICT: 输入映射路径可用\n");
    else std::printf("VERDICT: %d 项不可用，见 FAIL 行\n", g_fail);
    return g_fail ? 1 : 0;
}
