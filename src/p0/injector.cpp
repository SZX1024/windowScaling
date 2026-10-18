#include "injector.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>

#include <cstdio>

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
    return true;
}

void Injector::close()
{
    if (!m_dpy) {
        return;
    }
    releaseBelow();
    XUngrabKey(m_dpy, m_escKey, AnyModifier, m_root);
    XUngrabKey(m_dpy, m_f1Key, AnyModifier, m_root);
    XUngrabPointer(m_dpy, CurrentTime);
    XSync(m_dpy, False);
    XCloseDisplay(m_dpy);
    m_dpy = nullptr;
    m_target = 0;
    m_escKey = 0;
    m_f1Key = 0;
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
    if (!m_dpy) {
        return;
    }
    while (XPending(m_dpy) > 0) {
        XEvent ev;
        XNextEvent(m_dpy, &ev);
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
}

void Injector::setTarget(unsigned long winId, const QRect &gameRect)
{
    m_target = winId;
    m_gameRect = gameRect;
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

static bool deliverEvent(Display *dpy, unsigned long target, const QRect &gameRect, XEvent &ev,
                         long mask, const QPoint &gameLocal, bool isButton, Injector::Stats &stats)
{
    if (!dpy || !target) {
        ++stats.dropped;
        return false;
    }
    if (XSendEvent(dpy, target, False, mask, &ev)) {
        return true;
    }
    int lx = 0, ly = 0;
    const unsigned long deep = findWindowAtRec(dpy, target, gameLocal, &lx, &ly, 4);
    if (deep && deep != target) {
        XEvent copy = ev;
        if (isButton) {
            copy.xbutton.window = deep;
            copy.xbutton.x = lx;
            copy.xbutton.y = ly;
            copy.xbutton.x_root = gameRect.x() + lx;
            copy.xbutton.y_root = gameRect.y() + ly;
        } else {
            copy.xmotion.window = deep;
            copy.xmotion.x = lx;
            copy.xmotion.y = ly;
            copy.xmotion.x_root = gameRect.x() + lx;
            copy.xmotion.y_root = gameRect.y() + ly;
        }
        if (XSendEvent(dpy, deep, False, mask, &copy)) {
            ++stats.redirected;
            return true;
        }
    }
    ++stats.dropped;
    return false;
}

void Injector::motion(const QPoint &p, unsigned int state)
{
    XEvent ev{};
    ev.xmotion.type = MotionNotify;
    ev.xmotion.display = m_dpy;
    ev.xmotion.window = m_target;
    ev.xmotion.root = m_root;
    ev.xmotion.time = CurrentTime;
    ev.xmotion.x = p.x();
    ev.xmotion.y = p.y();
    ev.xmotion.x_root = m_gameRect.x() + p.x();
    ev.xmotion.y_root = m_gameRect.y() + p.y();
    ev.xmotion.same_screen = True;
    ev.xmotion.state = state;
    ev.xmotion.is_hint = NotifyNormal;
    ++m_stats.motion;
    const bool ok = deliverEvent(m_dpy, m_target, m_gameRect, ev, PointerMotionMask, p, false, m_stats);
    XFlush(m_dpy);
    debugLog("motion", ok, m_target, p, m_stats);
}

void Injector::button(int btn, bool pressed, const QPoint &p, unsigned int state)
{
    // 先把指针位置同步一次：部分程序用“最近一次移动”决定点击落点
    motion(p, state);

    XEvent ev{};
    ev.xbutton.type = pressed ? ButtonPress : ButtonRelease;
    ev.xbutton.display = m_dpy;
    ev.xbutton.window = m_target;
    ev.xbutton.root = m_root;
    ev.xbutton.time = CurrentTime;
    ev.xbutton.x = p.x();
    ev.xbutton.y = p.y();
    ev.xbutton.x_root = m_gameRect.x() + p.x();
    ev.xbutton.y_root = m_gameRect.y() + p.y();
    // X 协议：事件里的 state 是“事件发生前”的按键状态。
    // 按下前该键未按下（剔除自身位）；松开前它仍按下（置位）。
    ev.xbutton.state = pressed ? (state & ~maskOf(btn)) : (state | maskOf(btn));
    ev.xbutton.button = static_cast<unsigned int>(btn);
    ev.xbutton.same_screen = True;
    if (btn >= 4 && btn <= 7) {
        ++m_stats.wheel;
    } else if (pressed) {
        ++m_stats.press;
    } else {
        ++m_stats.release;
    }
    const bool ok = deliverEvent(m_dpy, m_target, m_gameRect, ev,
                                 pressed ? ButtonPressMask : ButtonReleaseMask, p, true, m_stats);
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
