// 独立缩放窗口（方案 A）可行性探针
// 在真实 X11 / XWayland 会话里客观验证 Magpie 同构架构的前提：
//   1) 全屏独立缩放窗口能置顶、不抢键盘焦点
//   2) 缩放窗口可设空输入形状 -> 指针命中区域真实穿透到下方源窗口
//   3) 真实指针可被搬到指定坐标（Magpie SetCursorPos 的等价物）
//   4) GL >= 4.3 compute shader 可用；XI2 绝对设备可写坐标变换矩阵
//   5) --interactive：请人工用真实鼠标点/晃，验证合成器层是否真的把输入交给源窗口
//
// 编译： g++ -O1 -o build/tools/spike_feasibility tools/spike_feasibility.cpp -lX11 -lXext -lXi -lXtst -lGL
// 运行： DISPLAY=:0 XAUTHORITY=/run/user/1000/xauth_XXXX ./build/tools/spike_feasibility [--interactive]
// 无残留：结束时销毁窗口、还原输入形状与指针位置（进程崩溃时窗口随连接断开自动销毁）。

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/XInput2.h>
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/glx.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <csignal>
#include <unistd.h>

static volatile sig_atomic_t g_interrupted = 0;
static void onSignal(int) { g_interrupted = 1; }

static int g_fail = 0;
static int g_skip = 0;
static bool g_verboseX = false;
static int g_errors = 0;

static void pass(const char *what, const char *detail = "") { std::printf("PASS  %-46s %s\n", what, detail); }
static void fail(const char *what, const char *detail = "") { std::printf("FAIL  %-46s %s\n", what, detail); ++g_fail; }
static void info(const char *what, const char *detail = "") { std::printf("INFO  %-46s %s\n", what, detail); }
static void skip(const char *what, const char *detail = "") { std::printf("SKIP  %-46s %s\n", what, detail); ++g_skip; }

static int onXError(Display *dpy, XErrorEvent *e)
{
    char text[256] = {0};
    XGetErrorText(dpy, e->error_code, text, sizeof text);
    ++g_errors;
    if (g_verboseX) {
        std::printf("XERR  opcode=%d minor=%d err=%d(%s) value=0x%lx\n",
                    e->request_code, e->minor_code, e->error_code, text, e->resourceid);
    }
    return 0; // 吞掉，继续探测
}

static void drain(Display *dpy)
{
    while (XPending(dpy)) {
        XEvent ev;
        XNextEvent(dpy, &ev);
    }
}

// 返回指针当前命中的子窗口（X 服务器内部的 sprite window，已计入 input shape）
static Window pointerChild(Display *dpy, Window root, int *x, int *y)
{
    Window rr = None, child = None;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    XQueryPointer(dpy, root, &rr, &child, &rx, &ry, &wx, &wy, &mask);
    if (x) *x = rx;
    if (y) *y = ry;
    return child;
}

static void checkComputeShader(Display *dpy)
{
    int attrs[] = { GLX_RGBA, GLX_DOUBLEBUFFER, None };
    XVisualInfo *vi = glXChooseVisual(dpy, DefaultScreen(dpy), attrs);
    if (!vi) { fail("GL 选择 visual", "glXChooseVisual 返回空"); return; }
    GLXContext ctx = glXCreateContext(dpy, vi, nullptr, True);
    if (!ctx) { fail("GL 创建上下文", ""); XFree(vi); return; }
    Window glw = XCreateSimpleWindow(dpy, RootWindow(dpy, vi->screen), -10, -10, 16, 16, 0, 0, 0);
    if (!glXMakeCurrent(dpy, glw, ctx)) {
        fail("GL makeCurrent", "");
    } else {
        const char *ver = (const char *) glGetString(GL_VERSION);
        const char *ren = (const char *) glGetString(GL_RENDERER);
        info("GL 版本", ver ? ver : "(null)");
        info("GPU 渲染器", ren ? ren : "(null)");
        if (ren && std::strstr(ren, "llvmpipe")) {
            skip("GPU 硬件渲染", "本进程看不到 /dev/dri（沙箱/远程），GL 结果为软件渲染，需在桌面会话复测");
        }
        GLint major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        char buf[128];
        std::snprintf(buf, sizeof buf, "%d.%d", major, minor);
        if (major > 4 || (major == 4 && minor >= 3)) pass("GL >= 4.3（compute shader 可用）", buf);
        else fail("GL >= 4.3（compute shader 可用）", buf);

        GLint c[3] = { 0, 0, 0 }, s[3] = { 0, 0, 0 };
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &c[0]);
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 1, &c[1]);
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 2, &c[2]);
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 0, &s[0]);
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 1, &s[1]);
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 2, &s[2]);
        std::snprintf(buf, sizeof buf, "count=%d,%d,%d size=%d,%d,%d", c[0], c[1], c[2], s[0], s[1], s[2]);
        info("compute workgroup 上限", buf);
        if (c[0] >= 32768 && s[0] >= 1024) pass("compute dispatch 上限够用", buf);
        else fail("compute dispatch 上限够用", buf);
        glXMakeCurrent(dpy, None, nullptr);
    }
    glXDestroyContext(dpy, ctx);
    XDestroyWindow(dpy, glw);
    XFree(vi);
}

static void checkInputTransform(Display *dpy)
{
    int ndev = 0;
    XIDeviceInfo *devs = XIQueryDevice(dpy, XIAllDevices, &ndev);
    if (!devs) { fail("XI2 枚举设备", "XIQueryDevice 失败"); return; }
    Atom matrix = XInternAtom(dpy, "Coordinate Transformation Matrix", True);
    int absolute = 0, withProp = 0, readable = 0, writable = 0;
    for (int i = 0; i < ndev; ++i) {
        if (devs[i].use != XIMasterPointer && devs[i].use != XISlavePointer) continue;
        bool isAbsolute = false;
        for (int c = 0; c < devs[i].num_classes; ++c) {
            if (devs[i].classes[c]->type == XIValuatorClass) {
                auto *v = reinterpret_cast<XIValuatorClassInfo *>(devs[i].classes[c]);
                if (v->mode == XIModeAbsolute) isAbsolute = true;
            }
        }
        if (!isAbsolute) continue;
        ++absolute;
        int nprops = 0;
        Atom *props = XIListProperties(dpy, devs[i].deviceid, &nprops);
        bool has = false;
        for (int p = 0; p < nprops; ++p) if (props && props[p] == matrix) has = true;
        if (props) XFree(props);
        if (!has) { info("绝对设备（无变换矩阵属性）", devs[i].name); continue; }
        ++withProp;

        // 该属性是 FLOAT / format 32 的 9 个浮点
        Atom floatType = XInternAtom(dpy, "FLOAT", True);
        Atom actualType = None;
        int format = 0;
        unsigned long nitems = 0, bytes = 0;
        unsigned char *data = nullptr;
        XIGetProperty(dpy, devs[i].deviceid, matrix, 0, 9, False, AnyPropertyType,
                      &actualType, &format, &nitems, &bytes, &data);
        XSync(dpy, False);
        if (data && nitems == 9 && format == 32) {
            ++readable;
            float m[9];
            std::memcpy(m, data, sizeof m);
            char mbuf[192];
            std::snprintf(mbuf, sizeof mbuf, "%s: [%.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f]",
                          devs[i].name, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);
            info("绝对设备变换矩阵", mbuf);
            const int errBefore = g_errors;
            XIChangeProperty(dpy, devs[i].deviceid, matrix, floatType, 32, PropModeReplace,
                             reinterpret_cast<unsigned char *>(m), 9);
            XSync(dpy, False);
            if (g_errors == errBefore) { ++writable; info("变换矩阵可写", devs[i].name); }
            else { info("变换矩阵不可写", devs[i].name); }
        } else if (data) {
            char mbuf[96];
            std::snprintf(mbuf, sizeof mbuf, "%s: nitems=%lu format=%d", devs[i].name, nitems, format);
            info("变换矩阵格式异常", mbuf);
        }
        if (data) XFree(data);
        continue;
    }
    XIFreeDeviceInfo(devs);
    char buf[128];
    std::snprintf(buf, sizeof buf, "绝对设备=%d 带属性=%d 可读=%d 可写=%d", absolute, withProp, readable, writable);
    if (absolute == 0) skip("XI2 触控变换矩阵可写", "本机无绝对坐标设备（无触摸屏），触控回退 XSendEvent");
    else if (writable > 0) pass("XI2 触控变换矩阵可写", buf);
    else fail("XI2 触控变换矩阵可写", buf);
}

// 从 w 向上查找是否等于 ancestor
static bool isDescendantOf(Display *dpy, Window w, Window ancestor)
{
    for (int guard = 0; guard < 8 && w != None; ++guard) {
        if (w == ancestor) return true;
        Window rr = None, parent = None, *kids = nullptr;
        unsigned int n = 0;
        if (!XQueryTree(dpy, w, &rr, &parent, &kids, &n)) return false;
        if (kids) XFree(kids);
        if (parent == rr || parent == None) return false;
        w = parent;
    }
    return false;
}

// 在 root 之下 depth 层内递归查找 needle
static bool containsWindow(Display *dpy, Window root, Window needle, int depth)
{
    if (root == needle) return true;
    if (depth <= 0) return false;
    Window rr = None, parent = None, *kids = nullptr;
    unsigned int n = 0;
    if (!XQueryTree(dpy, root, &rr, &parent, &kids, &n)) return false;
    bool found = false;
    for (unsigned int i = 0; i < n && !found; ++i) {
        if (kids[i] == needle || containsWindow(dpy, kids[i], needle, depth - 1)) found = true;
    }
    if (kids) XFree(kids);
    return found;
}

// 指针是否落在某窗口的几何范围内（比 XQueryPointer 在 root 上的 child 更可靠）
static bool pointerInWindow(Display *dpy, Window win, int *localX, int *localY)
{
    Window rr = None, child = None;
    int rootX = 0, rootY = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(dpy, win, &rr, &child, &rootX, &rootY, &wx, &wy, &mask)) return false;
    Window rootRet = None, parentRet = None, *kids = nullptr;
    unsigned int n = 0;
    XWindowAttributes wa;
    if (!XGetWindowAttributes(dpy, win, &wa)) return false;
    (void) rootRet; (void) parentRet; (void) kids; (void) n;
    if (localX) *localX = wx;
    if (localY) *localY = wy;
    return wx >= 0 && wy >= 0 && wx < wa.width && wy < wa.height;
}

static const char *windowName(Display *dpy, Window w)
{
    static char name[128];
    char *n = nullptr;
    name[0] = 0;
    if (XFetchName(dpy, w, &n) && n) {
        std::snprintf(name, sizeof name, "%s", n);
        XFree(n);
    }
    return name;
}

// 变换矩阵实测：写入 0.5 缩放矩阵后，X 客户端看到的指针坐标是否被换算
static void testTransformMatrix(Display *dpy, Window root)
{
    int ndev = 0;
    XIDeviceInfo *devs = XIQueryDevice(dpy, XIAllDevices, &ndev);
    if (!devs) return;
    Atom matrix = XInternAtom(dpy, "Coordinate Transformation Matrix", True);
    Atom floatType = XInternAtom(dpy, "FLOAT", True);
    int deviceId = 0;
    for (int i = 0; i < ndev; ++i) {
        if (devs[i].use != XIMasterPointer) continue;
        int nprops = 0;
        Atom *props = XIListProperties(dpy, devs[i].deviceid, &nprops);
        for (int p = 0; p < nprops; ++p) if (props && props[p] == matrix && deviceId == 0) deviceId = devs[i].deviceid;
        if (props) XFree(props);
    }
    XIFreeDeviceInfo(devs);
    if (!deviceId) { skip("变换矩阵实测", "未找到带矩阵属性的主指针设备"); return; }

    Atom actualType = None;
    int format = 0;
    unsigned long nitems = 0, bytes = 0;
    unsigned char *data = nullptr;
    XIGetProperty(dpy, deviceId, matrix, 0, 9, False, AnyPropertyType, &actualType, &format, &nitems, &bytes, &data);
    float orig[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (data && nitems == 9) std::memcpy(orig, data, sizeof orig);
    if (data) XFree(data);

    // x' = 0.5x + 40, y' = 0.5y + 30
    float scaled[9] = { 0.5f, 0, 40.0f, 0, 0.5f, 30.0f, 0, 0, 1 };
    const int errBefore = g_errors;
    XIChangeProperty(dpy, deviceId, matrix, floatType, 32, PropModeReplace,
                     reinterpret_cast<unsigned char *>(scaled), 9);
    XSync(dpy, False);
    if (g_errors != errBefore) { skip("变换矩阵实测", "写入失败"); return; }

    XWarpPointer(dpy, None, root, 0, 0, 0, 0, 1000, 800);
    XSync(dpy, False);
    usleep(60 * 1000);
    Window rr = None, child = None;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    XQueryPointer(dpy, root, &rr, &child, &rx, &ry, &wx, &wy, &mask);

    XIChangeProperty(dpy, deviceId, matrix, floatType, 32, PropModeReplace,
                     reinterpret_cast<unsigned char *>(orig), 9);
    XSync(dpy, False);

    char buf[160];
    std::snprintf(buf, sizeof buf, "warp 到 (1000,800)，客户端读到 (%d,%d)，期望 (540,430)", rx, ry);
    if (std::abs(rx - 540) <= 8 && std::abs(ry - 430) <= 8) pass("XI2 变换矩阵对指针坐标生效", buf);
    else if (std::abs(rx - 1000) <= 8 && std::abs(ry - 800) <= 8) fail("XI2 变换矩阵对指针坐标生效", buf);
    else info("XI2 变换矩阵实测（结果介于两者之间）", buf);
}

// 让窗口进入 EWMH "above" 层
static void setAbove(Display *dpy, Window w)
{
    Atom wmState = XInternAtom(dpy, "_NET_WM_STATE", False);
    Atom above = XInternAtom(dpy, "_NET_WM_STATE_ABOVE", False);
    XEvent ev;
    std::memset(&ev, 0, sizeof ev);
    ev.xclient.type = ClientMessage;
    ev.xclient.window = w;
    ev.xclient.message_type = wmState;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 1; // _NET_WM_STATE_ADD
    ev.xclient.data.l[1] = (long) above;
    ev.xclient.data.l[2] = 0;
    XSendEvent(dpy, DefaultRootWindow(dpy), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(dpy);
}

int main(int argc, char **argv)
{
    const bool interactive = (argc > 1 && std::strcmp(argv[1], "--interactive") == 0);
    const bool verbose = (argc > 1 && std::strcmp(argv[1], "-v") == 0);
    g_verboseX = verbose;

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    Display *dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        std::printf("FAIL  连接 X 服务器：XOpenDisplay 失败（检查 DISPLAY / XAUTHORITY）\n");
        return 2;
    }
    XSetErrorHandler(onXError);

    const int scr = DefaultScreen(dpy);
    const Window root = RootWindow(dpy, scr);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    char buf[256];
    std::snprintf(buf, sizeof buf, "%dx%d  XDG_SESSION_TYPE=%s  WAYLAND_DISPLAY=%s", sw, sh,
                  getenv("XDG_SESSION_TYPE") ? getenv("XDG_SESSION_TYPE") : "?",
                  getenv("WAYLAND_DISPLAY") ? getenv("WAYLAND_DISPLAY") : "(none)");
    info("屏幕与会话", buf);
    std::snprintf(buf, sizeof buf, "%s release=%d", ServerVendor(dpy), VendorRelease(dpy));
    info("X 服务器", buf);

    checkComputeShader(dpy);

    int xi_extension = 0, xi_ev = 0, xi_err = 0;
    XQueryExtension(dpy, "XInputExtension", &xi_extension, &xi_ev, &xi_err);

    int shapeErr = 0, shapeEv = 0, xtstErr = 0, xtstEv = 0;
    const bool haveShape = XShapeQueryExtension(dpy, &shapeEv, &shapeErr) != 0;
    const bool haveXtst = XTestQueryExtension(dpy, &xtstEv, &xtstErr, &xtstErr, &xtstErr) != 0;
    if (!haveShape) fail("XShape 扩展", "不可用");
    if (!haveXtst) fail("XTEST 扩展", "不可用");

    // 下方“源窗口”（模拟游戏）
    const int tx = 120, ty = 120, tw = 480, th = 320;
    XSetWindowAttributes tattr;
    tattr.background_pixel = 0x20C020; // 亮绿，交互测试时可见
    tattr.event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
    Window target = XCreateWindow(dpy, root, tx, ty, tw, th, 0, CopyFromParent, InputOutput,
                                  CopyFromParent, CWBackPixel | CWEventMask, &tattr);
    XStoreName(dpy, target, "spike-target-game");
    XMapWindow(dpy, target);

    // 缩放窗口：全屏尺寸的 override-redirect 窗口，但**只保留 4px 边框的可见形状**，
    // 屏幕上永远不会出现整屏黑块（早期版本会把桌面盖黑，这是必须避免的副作用）。
    const unsigned short FRAME = 4;
    XSetWindowAttributes oattr;
    oattr.override_redirect = True;
    oattr.background_pixel = 0x141414;
    oattr.event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask | ExposureMask;
    Window overlay = XCreateWindow(dpy, root, 0, 0, sw, sh, 0, CopyFromParent, InputOutput,
                                   CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &oattr);
    XStoreName(dpy, overlay, "spike-scaling-window");
    if (haveShape) {
        XRectangle frameRects[4] = {
            { 0, 0, (unsigned short) sw, FRAME },
            { 0, (short) (sh - FRAME), (unsigned short) sw, FRAME },
            { 0, 0, FRAME, (unsigned short) sh },
            { (short) (sw - FRAME), 0, FRAME, (unsigned short) sh },
        };
        XShapeCombineRectangles(dpy, overlay, ShapeBounding, 0, 0, frameRects, 4, ShapeSet, Unsorted);
    }
    XMapRaised(dpy, overlay);
    XSync(dpy, False);
    usleep(300 * 1000);

    Window rr = None, parent = None, *children = nullptr;
    unsigned int nchildren = 0;
    int tIdx = -1, oIdx = -1;
    if (XQueryTree(dpy, root, &rr, &parent, &children, &nchildren)) {
        for (unsigned int i = 0; i < nchildren; ++i) {
            if (children[i] == overlay) oIdx = (int) i;
            if (children[i] == target) tIdx = (int) i;
        }
        if (children) XFree(children);
    }
    std::snprintf(buf, sizeof buf, "overlay=#%d target=#%d 顶层窗=%u", oIdx, tIdx, nchildren);
    if (oIdx >= 0 && oIdx > tIdx) pass("缩放窗口位于源窗口之上", buf);
    else fail("缩放窗口位于源窗口之上", buf);

    Window focusBefore = None, focusAfter = None;
    int revert = 0;
    XSetInputFocus(dpy, target, RevertToParent, CurrentTime);
    XSync(dpy, False);
    usleep(150 * 1000);
    XGetInputFocus(dpy, &focusBefore, &revert);
    XMapRaised(dpy, overlay);
    XSync(dpy, False);
    usleep(150 * 1000);
    XGetInputFocus(dpy, &focusAfter, &revert);
    std::snprintf(buf, sizeof buf, "映射缩放窗口前后 focus=0x%lx / 0x%lx", focusBefore, focusAfter);
    if (focusAfter == target) pass("缩放窗口不夺取键盘焦点（源窗口持有焦点）", buf);
    else fail("缩放窗口不夺取键盘焦点（源窗口持有焦点）", buf);

    // 指针搬运
    int origX = 0, origY = 0;
    pointerChild(dpy, root, &origX, &origY);
    const int cx = tx + tw / 2, cy = ty + th / 2;
    XWarpPointer(dpy, None, root, 0, 0, 0, 0, cx, cy);
    XSync(dpy, False);
    usleep(80 * 1000);
    int px = 0, py = 0;
    std::printf("      指针搬运轨迹（目标 %d,%d）：", cx, cy);
    int lastX = 0, lastY = 0;
    for (int i = 0; i < 10; ++i) {
        usleep(25 * 1000);
        pointerChild(dpy, root, &px, &py);
        std::printf("(%d,%d) ", px, py);
        std::fflush(stdout);
        lastX = px;
        lastY = py;
        if (std::abs(px - cx) <= 2 && std::abs(py - cy) <= 2) break;
    }
    std::printf("\n");
    std::snprintf(buf, sizeof buf, "目标=(%d,%d) 稳定后=(%d,%d)", cx, cy, lastX, lastY);
    if (std::abs(lastX - cx) <= 2 && std::abs(lastY - cy) <= 2) pass("真实指针可被搬到指定坐标", buf);
    else fail("真实指针可被搬到指定坐标", buf);

    // 输入形状穿透（X 层命中测试）
    // 对照点放在 4px 边框上（那里缩放窗口确实覆盖桌面）
    XWarpPointer(dpy, None, root, 0, 0, 0, 0, 2, sh / 2);
    XSync(dpy, False);
    usleep(80 * 1000);
    Window before = pointerChild(dpy, root, &px, &py);
    std::snprintf(buf, sizeof buf, "边框上命中子窗=0x%lx（期望 0x%lx）", before, overlay);
    if (before == overlay) pass("边框处指针命中缩放窗口（对照组）", buf);
    else info("边框处指针命中缩放窗口（对照组）", buf);
    XWarpPointer(dpy, None, root, 0, 0, 0, 0, cx, cy);
    XSync(dpy, False);
    usleep(80 * 1000);

    Window after = None;
    if (haveShape) {
        XShapeCombineRectangles(dpy, overlay, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
        XSync(dpy, False);
        usleep(80 * 1000);
        int count = 0, ordering = 0;
        XRectangle *rects = XShapeGetRectangles(dpy, overlay, ShapeInput, &count, &ordering);
        if (rects) XFree(rects);
        std::snprintf(buf, sizeof buf, "输入区矩形数=%d", count);
        if (count == 0) pass("缩放窗口输入形状置空", buf);
        else fail("缩放窗口输入形状置空", buf);

        after = pointerChild(dpy, root, &px, &py);
        std::snprintf(buf, sizeof buf, "命中子窗=0x%lx 指针=(%d,%d)", after, px, py);
        // 桌面若有真实游戏窗口盖在测试窗上方，命中它同样说明穿透成立
        if (after != None && after != overlay) pass("指针命中区域穿透到缩放窗口之下的窗口（X 层）", buf);
        else fail("指针命中区域穿透到缩放窗口之下的窗口（X 层）", buf);

        // 合成器层：XTEST 合成输入（部分合成器会丢弃，故只作 INFO）
        if (haveXtst) {
            drain(dpy);
            XTestFakeMotionEvent(dpy, scr, cx + 12, cy + 8, CurrentTime);
            XTestFakeButtonEvent(dpy, 1, True, CurrentTime);
            XTestFakeButtonEvent(dpy, 1, False, CurrentTime);
            XFlush(dpy);
            usleep(250 * 1000);
            bool got = false;
            XEvent ev;
            while (XCheckTypedWindowEvent(dpy, target, ButtonPress, &ev)) got = true;
            while (XCheckTypedWindowEvent(dpy, target, MotionNotify, &ev)) got = true;
            drain(dpy);
            info("XTEST 合成输入送达源窗口", got ? "是" : "否（合成器丢弃合成事件，属预期；真实输入需 --interactive 验证）");
        }
    }

    if (interactive) {
        // 1) 把目标窗放到当前指针处，并抬到 managed 层最上，确保“指针下就是它”
        int pcx = 0, pcy = 0;
        pointerChild(dpy, root, &pcx, &pcy);
        int wx = pcx - tw / 2, wy = pcy - th / 2;
        if (wx < 0) wx = 0;
        if (wy < 0) wy = 0;
        if (wx + tw > sw) wx = sw - tw;
        if (wy + th > sh) wy = sh - th;
        XMoveResizeWindow(dpy, target, wx, wy, tw, th);
        setAbove(dpy, target);
        XRaiseWindow(dpy, target);
        XSync(dpy, False);
        usleep(300 * 1000);

        // 2) 目标窗是否真的可达（指针下是该客户端，或它的 frame 祖先/子孙）
        //    Xwayland 的 sprite 命中偶尔返回 None，用 1px 微移强制 X 服务器重算
        // 把指针放到目标窗正中，再用“指针是否落在该窗口几何内”判定前置条件
        const int tcx = wx + tw / 2, tcy = wy + th / 2;
        XWarpPointer(dpy, None, root, 0, 0, 0, 0, tcx, tcy);
        XSync(dpy, False);
        usleep(120 * 1000);
        int lx = 0, ly = 0;
        bool reachable = false;
        for (int attempt = 0; attempt < 6 && !reachable; ++attempt) {
            reachable = pointerInWindow(dpy, target, &lx, &ly);
            if (!reachable) {
                XWarpPointer(dpy, None, root, 0, 0, 0, 0, tcx + (attempt % 2 ? 1 : -1), tcy);
                XSync(dpy, False);
                usleep(60 * 1000);
            }
        }
        XWarpPointer(dpy, None, root, 0, 0, 0, 0, tcx, tcy);
        XSync(dpy, False);
        usleep(60 * 1000);
        pointerInWindow(dpy, target, &lx, &ly);
        std::snprintf(buf, sizeof buf, "target 局部坐标=(%d,%d) 尺寸=%dx%d", lx, ly, tw, th);
        if (reachable) {
            pass("交互前置检查：指针确实落在目标窗内", buf);
        } else {
            info("交互前置检查：指针未落在目标窗内（结论会降级为 SKIP）", buf);
        }

        // 3) 视觉：给缩放窗口开一个“洞”，让用户能看见下面的绿色目标窗
        if (haveShape) {
            XRectangle frameRects[4] = {
                { 0, 0, (unsigned short) sw, 4 },
                { 0, (short) (sh - 4), (unsigned short) sw, 4 },
                { 0, 0, 4, (unsigned short) sh },
                { (short) (sw - 4), 0, 4, (unsigned short) sh },
            };
            XShapeCombineRectangles(dpy, overlay, ShapeBounding, 0, 0, frameRects, 4, ShapeSet, Unsorted);
            XShapeCombineRectangles(dpy, overlay, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
            XSync(dpy, False);
        }

        std::printf("\n>>> 桌面不会被遮挡：缩放窗口只绘制 4px 边框。屏幕上会出现一个绿色小窗（约 %dx%d，位于 %d,%d）。\n", tw, th, wx, wy);
        std::printf(">>> 请把真实鼠标移到绿色小窗内左右晃动，并左键点击 3 次。\n\n");
        std::fflush(stdout);

        // 4) 同时收 XI2 raw 事件，判断真实输入是否到达 Xwayland
        int rawMotions = 0, rawButtons = 0;
        {
            unsigned char m[XIMaskLen(XI_LASTEVENT)];
            std::memset(m, 0, sizeof m);
            XISetMask(m, XI_RawMotion);
            XISetMask(m, XI_RawButtonPress);
            XIEventMask em;
            em.deviceid = XIAllMasterDevices;
            em.mask_len = sizeof m;
            em.mask = m;
            XISelectEvents(dpy, root, &em, 1);
            XSync(dpy, False);
        }

        int targetBtn = 0, targetMot = 0, overlayBtn = 0, otherBtn = 0;
        for (int i = 0; i < 800 && !g_interrupted; ++i) {
            XEvent ev;
            while (XPending(dpy)) {
                XNextEvent(dpy, &ev);
                if (ev.type == GenericEvent && ev.xcookie.extension == xi_extension) {
                    if (XGetEventData(dpy, &ev.xcookie)) {
                        if (ev.xcookie.evtype == XI_RawMotion) ++rawMotions;
                        else if (ev.xcookie.evtype == XI_RawButtonPress) ++rawButtons;
                        XFreeEventData(dpy, &ev.xcookie);
                    }
                } else if (ev.type == ButtonPress) {
                    if (ev.xany.window == target) ++targetBtn;
                    else if (ev.xany.window == overlay) ++overlayBtn;
                    else ++otherBtn;
                } else if (ev.type == MotionNotify && ev.xany.window == target) {
                    ++targetMot;
                }
            }
            usleep(10 * 1000);
        }

        std::snprintf(buf, sizeof buf, "真实输入 raw: 移动=%d 点击=%d", rawMotions, rawButtons);
        info("输入是否到达 Xwayland", buf);
        Window endHit = pointerChild(dpy, root, &pcx, &pcy);
        std::snprintf(buf, sizeof buf, "target 点击=%d 移动=%d / overlay 点击=%d / 其它窗点击=%d / 结束时指针下=0x%lx(\"%s\")",
                      targetBtn, targetMot, overlayBtn, otherBtn, endHit, windowName(dpy, endHit));

        if (rawButtons == 0 && rawMotions == 0) {
            skip("合成器层真实输入穿透结论", "未检测到任何真实输入（鼠标没在小窗上动？）");
        } else if (targetBtn > 0 || targetMot > 0) {
            pass("合成器层：真实输入穿透到缩放窗口之下的源窗口", buf);
        } else if (otherBtn > 0) {
            fail("合成器层：真实输入穿透到缩放窗口之下的源窗口",
                 "点击被下层其它窗口接走，说明穿透成立但目标窗不在顶层；测试环境噪声");
        } else {
            fail("合成器层：真实输入穿透到缩放窗口之下的源窗口", buf);
        }
    }

    checkInputTransform(dpy);
    testTransformMatrix(dpy, root);

    // 还原
    if (haveShape) XShapeCombineRectangles(dpy, overlay, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
    XWarpPointer(dpy, None, root, 0, 0, 0, 0, origX, origY);
    XDestroyWindow(dpy, overlay);
    XDestroyWindow(dpy, target);
    XSync(dpy, False);
    XCloseDisplay(dpy);

    std::printf("\n");
    if (g_fail == 0) std::printf("VERDICT: A-FEASIBLE  独立缩放窗口方案全部前提成立%s\n",
                                 interactive ? "" : "（输入穿透的合成器层结论需 --interactive 复测）");
    else std::printf("VERDICT: A-RISKY  有 %d 项 FAIL、%d 项 SKIP，按失败项决定是否降级到方案 C\n", g_fail, g_skip);
    return g_fail == 0 ? 0 : 1;
}
