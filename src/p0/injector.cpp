#include "injector.h"

#include <QCoreApplication>
#include <QPointer>
#include <QStringList>

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using Display = _XDisplay;

static int g_lastError = 0;

static int ignoreXError(Display *, XErrorEvent *e)
{
    g_lastError = e->error_code;
    return 0;
}

Injector::Injector(QObject *parent)
    : QObject(parent)
{
}

Injector::~Injector()
{
    close();
}

int Injector::fd() const
{
    return m_dpy ? ConnectionNumber(m_dpy) : -1;
}

bool Injector::open()
{
    if (m_dpy) {
        return true;
    }
    m_dpy = XOpenDisplay(nullptr);
    if (!m_dpy) {
        return false;
    }
    XSetErrorHandler(ignoreXError);
    m_root = DefaultRootWindow(m_dpy);
    m_netWmState = XInternAtom(m_dpy, "_NET_WM_STATE", False);
    m_belowAtom = XInternAtom(m_dpy, "_NET_WM_STATE_BELOW", False);
    m_keyGuard.start();

    // 取一次服务器时间基准（PropertyNotify.time）。事件 time 恒为 0 时，部分 UI 框架
    // 会把连续点击判为"同一时刻"，表现为第一次点击不生效。
    const Window probe = XCreateSimpleWindow(m_dpy, m_root, -10, -10, 1, 1, 0, 0, 0);
    if (probe) {
        XSelectInput(m_dpy, probe, PropertyChangeMask);
        const Atom atom = XInternAtom(m_dpy, "WS_TIME_PROBE", False);
        XChangeProperty(m_dpy, probe, atom, XA_STRING, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char *>("x"), 1);
        // 服务器是异步的：先 XSync 把请求送出去，再最多等 50ms 取回 PropertyNotify
        for (int round = 0; round < 50 && !m_timeBase; ++round) {
            XSync(m_dpy, False);
            while (XPending(m_dpy)) {
                XEvent ev;
                XNextEvent(m_dpy, &ev);
                if (ev.type == PropertyNotify && ev.xproperty.atom == atom) {
                    m_timeBase = ev.xproperty.time;
                    m_timeBaseNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                       std::chrono::steady_clock::now().time_since_epoch())
                                       .count();
                    break;
                }
            }
            if (!m_timeBase) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        XDestroyWindow(m_dpy, probe);
        XSync(m_dpy, False);
    }
    return true;
}

unsigned long Injector::nowMs() const
{
    if (!m_timeBase) {
        return CurrentTime;
    }
    const qint64 ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch())
                          .count();
    return m_timeBase + static_cast<unsigned long>((ns - m_timeBaseNs) / 1000000);
}

void Injector::close()
{
    if (!m_dpy) {
        return;
    }
    // 撤 BELOW 必须在 Display 还有效时做（releaseBelow 只用成员）。
    releaseBelow();

    // 先把成员置空再 XCloseDisplay：任何在关闭过程中被派发进来的回调
    // （notifier / 定时器 / 嵌套 quit）看到的都是「已关闭」，不会对悬空 Display 调 XPending。
    Display *const dpy = m_dpy;
    m_dpy = nullptr;
    const unsigned long root = m_root;
    const unsigned char escKey = m_escKey;
    const unsigned char f1Key = m_f1Key;

    if (escKey) {
        XUngrabKey(dpy, escKey, AnyModifier, root);
    }
    if (f1Key) {
        XUngrabKey(dpy, f1Key, AnyModifier, root);
    }
    XUngrabPointer(dpy, CurrentTime);
    XSync(dpy, False);
    XCloseDisplay(dpy);

    m_root = 0;
    m_target = 0;
    m_cachedChild = 0;
    m_cachedChildRect = QRect();
    m_escKey = 0;
    m_f1Key = 0;
    m_touchActive = false;
    m_touchState = 0;
}

bool Injector::grabKeys()
{
    if (!m_dpy) {
        return false;
    }
    m_escKey = XKeysymToKeycode(m_dpy, XK_Escape);
    m_f1Key = XKeysymToKeycode(m_dpy, XK_F1);
    for (unsigned char kc : {m_escKey, m_f1Key}) {
        if (kc) {
            XGrabKey(m_dpy, kc, AnyModifier, m_root, False, GrabModeAsync, GrabModeAsync);
        }
    }
    XSync(m_dpy, False);
    return m_escKey != 0;
}

int Injector::takeError()
{
    if (m_dpy) {
        XSync(m_dpy, False);
    }
    const int err = g_lastError;
    g_lastError = 0;
    return err;
}

void Injector::drain()
{
    if (!m_dpy || m_inDrain) {
        return;
    }
    // 缓存句柄：emit 出去的槽可能在同一次调用里把本对象 close() 甚至析构
    // （历史崩溃 PID 292007：emit escPressed -> quit -> aboutToQuit -> stop() -> close()，
    //  回到这里再 XPending(this->m_dpy) 就打在已释放的 Display 上）。
    Display *const dpy = m_dpy;
    QPointer<Injector> self(this); // 槽里若把本对象析构了，这里立刻变 null
    m_inDrain = true;
    while (!self.isNull() && m_dpy == dpy && XPending(dpy) > 0) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type != KeyPress) {
            continue;
        }
        if (ev.xkey.keycode == m_escKey) {
            emit escPressed();
        } else if (ev.xkey.keycode == m_f1Key && m_keyGuard.elapsed() > 250) {
            m_keyGuard.restart();
            emit hudToggleRequested();
        }
    }
    if (!self.isNull()) {
        m_inDrain = false;
    }
}

void Injector::setTarget(unsigned long winId, const QRect &gameRect)
{
    m_target = winId;
    m_gameRect = gameRect;
    m_cachedChild = 0;
    m_cachedChildRect = QRect();
}

void Injector::sendState(long action)
{
    if (!m_dpy || !m_target) {
        return;
    }
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = m_target;
    ev.xclient.message_type = m_netWmState;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = action;
    ev.xclient.data.l[1] = static_cast<long>(m_belowAtom);
    ev.xclient.data.l[3] = 1;
    XSendEvent(m_dpy, m_root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(m_dpy);
}

void Injector::pressBelow()
{
    sendState(1);
    m_belowActive = true;
}

void Injector::releaseBelow()
{
    if (m_dpy && m_target && m_belowActive) {
        sendState(0);
    }
    m_belowActive = false;
}

void Injector::focusGame()
{
    if (!m_dpy || !m_target) {
        return;
    }
    // 只在焦点确实不在游戏窗口时才抢焦点：周期性无条件 XSetInputFocus 会让
    // Wine 侧反复收到焦点变化，表现为“第一次点击只用来激活窗口”。
    Window current = None;
    int revert = 0;
    XGetInputFocus(m_dpy, &current, &revert);
    if (current == m_target) {
        return;
    }
    XSetInputFocus(m_dpy, m_target, RevertToParent, CurrentTime);
    XFlush(m_dpy);
    if (qEnvironmentVariableIsSet("WS_INPUT_DEBUG")) {
        std::fprintf(stderr, "[input] focus 0x%lx -> 0x%lx\n", current, m_target);
        std::fflush(stderr);
    }
}

void Injector::restackAbove(unsigned long overlayWinId)
{
    if (!m_dpy || !m_target || !overlayWinId) {
        return;
    }
    Window stack[2] = {overlayWinId, m_target};
    XRestackWindows(m_dpy, stack, 2);
    XFlush(m_dpy);
}

unsigned int Injector::maskOf(int button)
{
    return button >= 1 && button <= 5 ? 1u << (7 + button) : 0u;
}

namespace {
// 在 win 内找到包含 point 的最深可见子窗口，并回填该窗口内的局部坐标
unsigned long findWindowAtRec(Display *dpy, unsigned long win, const QPoint &point,
                              int *outX, int *outY, int depth)
{
    *outX = point.x();
    *outY = point.y();
    if (depth <= 0 || !dpy) {
        return win;
    }
    Window rootRet = None, parentRet = None, *kids = nullptr;
    unsigned int n = 0;
    if (!XQueryTree(dpy, win, &rootRet, &parentRet, &kids, &n)) {
        return win;
    }
    unsigned long best = win;
    for (unsigned int i = 0; i < n; ++i) {
        XWindowAttributes a{};
        if (!XGetWindowAttributes(dpy, kids[i], &a) || a.map_state != IsViewable
            || a.c_class == InputOnly) {
            continue;
        }
        int lx = 0, ly = 0;
        Window childRet = None;
        if (!XTranslateCoordinates(dpy, win, kids[i], point.x(), point.y(), &lx, &ly, &childRet)) {
            continue;
        }
        if (lx >= 0 && ly >= 0 && lx < a.width && ly < a.height) {
            int dx = lx, dy = ly;
            best = findWindowAtRec(dpy, kids[i], QPoint(lx, ly), &dx, &dy, depth - 1);
            *outX = dx;
            *outY = dy;
            break;
        }
    }
    if (kids) {
        XFree(kids);
    }
    return best;
}
} // namespace

static void debugLog(const char *tag, bool ok, unsigned long win, const QPoint &p,
                     const Injector::Stats &stats)
{
    static const bool enabled = qEnvironmentVariableIsSet("WS_INPUT_DEBUG");
    if (!enabled) {
        return;
    }
    const int total = stats.motion + stats.press + stats.release + stats.wheel;
    if (!ok || total % 100 == 0) {
        std::fprintf(stderr,
                     "[input] %-7s ok=%d target=0x%lx local=(%d,%d) total=%d dropped=%d redirected=%d\n",
                     tag, ok ? 1 : 0, win, p.x(), p.y(), total, stats.dropped, stats.redirected);
        std::fflush(stderr);
    }
}

bool Injector::deliverEvent(void *xEventPtr, long mask, const QPoint &gameLocal, bool isButton)
{
    if (!m_dpy || !m_target) {
        ++m_stats.dropped;
        return false;
    }
    XEvent &ev = *static_cast<XEvent *>(xEventPtr);
    if (XSendEvent(m_dpy, m_target, False, mask, &ev)) {
        return true;
    }

    auto dispatchToChild = [&](unsigned long child, int lx, int ly) -> bool {
        XEvent copy = ev;
        if (isButton) {
            copy.xbutton.window = child;
            copy.xbutton.x = lx;
            copy.xbutton.y = ly;
            copy.xbutton.x_root = m_gameRect.x() + gameLocal.x();
            copy.xbutton.y_root = m_gameRect.y() + gameLocal.y();
        } else {
            copy.xmotion.window = child;
            copy.xmotion.x = lx;
            copy.xmotion.y = ly;
            copy.xmotion.x_root = m_gameRect.x() + gameLocal.x();
            copy.xmotion.y_root = m_gameRect.y() + gameLocal.y();
        }
        return XSendEvent(m_dpy, child, False, mask, &copy) != 0;
    };

    // Fast path: 命中上次解析到的最深可见子窗口，省去高频 motion 时的 XQueryTree 往返。
    if (m_cachedChild != 0 && m_cachedChildRect.contains(gameLocal)) {
        const int lx = gameLocal.x() - m_cachedChildRect.x();
        const int ly = gameLocal.y() - m_cachedChildRect.y();
        if (dispatchToChild(m_cachedChild, lx, ly)) {
            ++m_stats.redirected;
            return true;
        }
        m_cachedChild = 0;
        m_cachedChildRect = QRect();
    }

    int lx = 0, ly = 0;
    const unsigned long deep = findWindowAtRec(m_dpy, m_target, gameLocal, &lx, &ly, 4);
    if (deep && deep != m_target) {
        if (dispatchToChild(deep, lx, ly)) {
            XWindowAttributes ca{};
            int ox = 0, oy = 0;
            Window dummy = None;
            if (XGetWindowAttributes(m_dpy, deep, &ca)
                && XTranslateCoordinates(m_dpy, deep, m_target, 0, 0, &ox, &oy, &dummy)
                && ca.width > 0 && ca.height > 0) {
                m_cachedChild = deep;
                m_cachedChildRect = QRect(ox, oy, ca.width, ca.height);
            }
            ++m_stats.redirected;
            return true;
        }
    }
    ++m_stats.dropped;
    return false;
}

void Injector::motion(const QPoint &p, unsigned int state)
{
    XEvent ev{};
    ev.xmotion.type = MotionNotify;
    ev.xmotion.display = m_dpy;
    ev.xmotion.window = m_target;
    ev.xmotion.root = m_root;
    ev.xmotion.time = nowMs();
    ev.xmotion.x = p.x();
    ev.xmotion.y = p.y();
    ev.xmotion.x_root = m_gameRect.x() + p.x();
    ev.xmotion.y_root = m_gameRect.y() + p.y();
    ev.xmotion.same_screen = True;
    ev.xmotion.state = state;
    ev.xmotion.is_hint = NotifyNormal;
    ++m_stats.motion;
    const bool ok = deliverEvent(&ev, PointerMotionMask, p, false);
    XFlush(m_dpy);
    debugLog("motion", ok, m_target, p, m_stats);
}

void Injector::button(int btn, bool pressed, const QPoint &p, unsigned int state)
{
    // 事件里的 state 必须表示"事件发生前"的按键状态：
    //  - 按下前该键还没按下 -> 剔除自身位。Qt 的 buttons() 在 press 事件里已经包含该键，
    //    之前直接透传会先发一条"左键已按下"的 MotionNotify，游戏会认为拖动已经开始，
    //    把随后的 ButtonPress 当成重复按下丢弃 —— 表现就是每次都要点两下才生效。
    //  - 松开前该键仍按下 -> 置位。
    const unsigned int stateBefore = pressed ? (state & ~maskOf(btn)) : (state | maskOf(btn));
    // 再把指针位置同步一次：部分程序用"最近一次移动"决定点击落点
    motion(p, stateBefore);

    XEvent ev{};
    ev.xbutton.type = pressed ? ButtonPress : ButtonRelease;
    ev.xbutton.display = m_dpy;
    ev.xbutton.window = m_target;
    ev.xbutton.root = m_root;
    ev.xbutton.time = nowMs();
    ev.xbutton.x = p.x();
    ev.xbutton.y = p.y();
    ev.xbutton.x_root = m_gameRect.x() + p.x();
    ev.xbutton.y_root = m_gameRect.y() + p.y();
    // X 协议：事件里的 state 是“事件发生前”的按键状态。
    // 按下前该键未按下（剔除自身位）；松开前它仍按下（置位）。
    ev.xbutton.state = stateBefore;
    ev.xbutton.button = static_cast<unsigned int>(btn);
    ev.xbutton.same_screen = True;
    if (btn >= 4 && btn <= 7) {
        ++m_stats.wheel;
    } else if (pressed) {
        ++m_stats.press;
    } else {
        ++m_stats.release;
    }
    const bool ok = deliverEvent(&ev, pressed ? ButtonPressMask : ButtonReleaseMask, p, true);
    XFlush(m_dpy);
    debugLog(pressed ? "press" : "release", ok, m_target, p, m_stats);
}

void Injector::wheel(int notches, bool up, const QPoint &p, unsigned int state)
{
    for (int i = 0; i < notches; ++i) {
        button(up ? 4 : 5, true, p, state);
        button(up ? 4 : 5, false, p, state);
    }
}

// ---- GAP-007 触控：单点，走与鼠标相同的 XSendEvent 通道 ----
// state 语义遵循 X 协议：事件里的 state 是「事件发生前」的修饰/按键状态。
//   down  : state = 按下前（自身位为 0）
//   motion: state = 已按下（含 Button1Mask）
//   up    : state = 抬起前（含 Button1Mask）
void Injector::enableTouch(bool on)
{
    if (!on && m_touchActive) {
        // 中途关闭触控：先补一次抬起，否则游戏侧会一直认为左键按着。
        touchUp(m_touchLast);
    }
    m_touchEnabled = on;
}

void Injector::touchDown(const QPoint &p)
{
    if (!m_touchEnabled) {
        ++m_stats.touchSkipped;
        return;
    }
    if (m_touchActive) {
        ++m_stats.touchSkipped; // 单点：重复按下忽略（不做多点）
        return;
    }
    ++m_stats.touchDown;
    m_touchActive = true;
    m_touchLast = p;
    button(1, true, p, m_touchState);
    m_touchState |= Button1Mask;
}

void Injector::touchMotion(const QPoint &p)
{
    if (!m_touchEnabled || !m_touchActive) {
        ++m_stats.touchSkipped;
        return;
    }
    ++m_stats.touchMotion;
    m_touchLast = p;
    motion(p, m_touchState);
}

void Injector::touchUp(const QPoint &p)
{
    if (!m_touchEnabled) {
        ++m_stats.touchSkipped;
        return;
    }
    if (!m_touchActive) {
        ++m_stats.touchSkipped;
        return;
    }
    ++m_stats.touchUp;
    m_touchLast = p;
    button(1, false, p, m_touchState);
    m_touchState = 0;
    m_touchActive = false;
}

namespace {

struct TouchProbe {
    int press = 0;
    int release = 0;
    int motion = 0;
    unsigned int pressState = 0;
    unsigned int releaseState = 0;
    unsigned int motionState = 0;
    int pressButton = 0;
    int pressX = 0;
    int pressY = 0;
};

void pumpEvents(Display *dpy, TouchProbe *probe, int milliseconds)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    do {
        XFlush(dpy);
        while (XPending(dpy) > 0) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            switch (ev.type) {
            case ButtonPress:
                ++probe->press;
                probe->pressState = ev.xbutton.state;
                probe->pressButton = static_cast<int>(ev.xbutton.button);
                probe->pressX = ev.xbutton.x;
                probe->pressY = ev.xbutton.y;
                break;
            case ButtonRelease:
                ++probe->release;
                probe->releaseState = ev.xbutton.state;
                break;
            case MotionNotify:
                ++probe->motion;
                probe->motionState = ev.xmotion.state;
                break;
            default:
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    } while (std::chrono::steady_clock::now() < deadline);
}

int g_touchFails = 0;

void check(bool ok, const char *what, const QString &detail)
{
    std::printf("%s  %-52s %s\n", ok ? "PASS" : "FAIL", what, detail.toUtf8().constData());
    std::fflush(stdout);
    if (!ok) {
        ++g_touchFails;
    }
}

} // namespace

int Injector::selfTestTouch()
{
    Display *dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        std::printf("FAIL  XOpenDisplay（需要 DISPLAY）\n");
        return 1;
    }
    g_touchFails = 0;

    const int scr = DefaultScreen(dpy);
    const Window root = RootWindow(dpy, scr);
    XSetWindowAttributes attrs{};
    attrs.background_pixel = 0x204060;
    attrs.event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
    const Window win = XCreateWindow(dpy, root, 60, 60, 320, 200, 0, CopyFromParent, InputOutput,
                                     CopyFromParent, CWBackPixel | CWEventMask, &attrs);
    XStoreName(dpy, win, "injector-touch-selftest");
    XMapRaised(dpy, win);
    XSync(dpy, False);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));

    Injector inj;
    const bool opened = inj.open();
    check(opened, "Injector::open()", opened ? QStringLiteral("display ok") : QStringLiteral("失败"));
    if (!opened) {
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        return g_touchFails;
    }
    inj.setTarget(win, QRect(60, 60, 320, 200));
    inj.enableTouch(true);

    // 1) 按下 -> ButtonPress(button=1, state 无自身位)
    TouchProbe down;
    inj.touchDown(QPoint(40, 30));
    pumpEvents(dpy, &down, 120);
    check(down.press == 1 && down.pressButton == 1 && down.pressState == 0
              && down.pressX == 40 && down.pressY == 30,
          "touchDown -> ButtonPress(button=1, state=0, 坐标 40,30)",
          QStringLiteral("press=%1 button=%2 state=0x%3 local=(%4,%5)")
              .arg(down.press)
              .arg(down.pressButton)
              .arg(down.pressState, 0, 16)
              .arg(down.pressX)
              .arg(down.pressY));

    // 2) 滑动 -> MotionNotify，state 含 Button1Mask
    TouchProbe move;
    inj.touchMotion(QPoint(41, 31));
    pumpEvents(dpy, &move, 120);
    check(move.motion >= 1 && (move.motionState & Button1Mask) != 0,
          "touchMotion -> MotionNotify(state 含 Button1Mask)",
          QStringLiteral("motion=%1 state=0x%2").arg(move.motion).arg(move.motionState, 0, 16));

    // 3) 抬起 -> ButtonRelease(state 含 Button1Mask)
    TouchProbe up;
    inj.touchUp(QPoint(42, 32));
    pumpEvents(dpy, &up, 120);
    check(up.release >= 1 && (up.releaseState & Button1Mask) != 0,
          "touchUp -> ButtonRelease(state 含 Button1Mask)",
          QStringLiteral("release=%1 state=0x%2").arg(up.release).arg(up.releaseState, 0, 16));

    // 4) 抬起后再滑动：必须被丢弃（不产生事件）
    TouchProbe ghost;
    inj.touchMotion(QPoint(50, 40));
    pumpEvents(dpy, &ghost, 100);
    check(ghost.motion == 0, "未按下时的 touchMotion 被丢弃（无 MotionNotify）",
          QStringLiteral("motion=%1 skipped=%2").arg(ghost.motion).arg(inj.stats().touchSkipped));

    // 5) enableTouch(false) 后按下：不产生事件
    inj.enableTouch(false);
    TouchProbe disabled;
    inj.touchDown(QPoint(10, 10));
    pumpEvents(dpy, &disabled, 100);
    check(disabled.press == 0, "enableTouch(false) 后 touchDown 不产生 ButtonPress",
          QStringLiteral("press=%1").arg(disabled.press));

    // 5b) 按下中途关闭触控：必须补发 ButtonRelease（否则游戏侧残留「按住左键」）
    inj.enableTouch(true);
    TouchProbe redown;
    inj.touchDown(QPoint(20, 20));
    pumpEvents(dpy, &redown, 120);
    TouchProbe forcedRelease;
    inj.enableTouch(false);
    pumpEvents(dpy, &forcedRelease, 120);
    check(redown.press == 1 && forcedRelease.release >= 1
              && (forcedRelease.releaseState & Button1Mask) != 0 && !inj.touchActive(),
          "按下中途 enableTouch(false) -> 自动补发 ButtonRelease",
          QStringLiteral("press=%1 release=%2 state=0x%3 active=%4")
              .arg(redown.press)
              .arg(forcedRelease.release)
              .arg(forcedRelease.releaseState, 0, 16)
              .arg(inj.touchActive() ? 1 : 0));

    // 6) 右键（Button3 / 双指轻触语义）与 Button3Mask
    TouchProbe rightClick;
    inj.button(3, true, QPoint(24, 24), 0);
    inj.button(3, false, QPoint(24, 24), 0);
    pumpEvents(dpy, &rightClick, 120);
    check(rightClick.press == 1 && rightClick.pressButton == 3 && rightClick.pressState == 0
              && rightClick.release == 1 && (rightClick.releaseState & Button3Mask) != 0,
          "右键 inject button=3 -> Button3Press/Release + Button3Mask",
          QStringLiteral("press=%1 btn=%2 release=%3 relState=0x%4")
              .arg(rightClick.press)
              .arg(rightClick.pressButton)
              .arg(rightClick.release)
              .arg(rightClick.releaseState, 0, 16));

    // 7) 统计
    const Injector::Stats st = inj.stats();
    check(st.touchDown == 2 && st.touchMotion == 1 && st.touchUp == 2,
          "触控统计 touchDown/Motion/Up = 2/1/2（含补发抬起）",
          QStringLiteral("%1/%2/%3 skipped=%4")
              .arg(st.touchDown)
              .arg(st.touchMotion)
              .arg(st.touchUp)
              .arg(st.touchSkipped));

    inj.close();
    XDestroyWindow(dpy, win);
    XSync(dpy, False);
    XCloseDisplay(dpy);

    std::printf("\n%s touch selftest: %d 项失败\n", g_touchFails ? "VERDICT: FAIL" : "VERDICT: PASS",
                g_touchFails);
    std::fflush(stdout);
    return g_touchFails;
}

namespace {

//! WSCALING_TOUCH_SELFTEST=1 或 --touch-selftest 时，在 QCoreApplication 构造完成后
//! （即 main 解析参数之前）跑触控自检并退出，这样不需要改 CMake/宿主即可验证。
void injectorSelftestHook()
{
    static bool ran = false;
    if (ran) {
        return;
    }
    ran = true;
    const QStringList args = QCoreApplication::arguments();
    const bool byEnv = qEnvironmentVariableIsSet("WSCALING_TOUCH_SELFTEST");
    bool byArg = false;
    for (const QString &arg : args) {
        if (arg == QLatin1String("--touch-selftest")) {
            byArg = true;
            break;
        }
    }
    if (!byEnv && !byArg) {
        return;
    }
    std::printf("injector touch selftest\n");
    std::fflush(stdout);
    std::exit(Injector::selfTestTouch() == 0 ? 0 : 1);
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(injectorSelftestHook)

