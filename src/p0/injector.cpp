#include "injector.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>

using Display = _XDisplay;

static int g_lastError = 0;

static int ignoreXError(Display *, XErrorEvent *e)
{
    g_lastError = e->error_code;
    return 0;
}

static void sendTo(Display *dpy, Window win, XEvent &ev, long mask)
{
    if (!dpy || !win) {
        return;
    }
    XSendEvent(dpy, win, False, mask, &ev);
    XFlush(dpy);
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
    XSetInputFocus(m_dpy, m_target, RevertToParent, CurrentTime);
    XFlush(m_dpy);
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
    sendTo(m_dpy, m_target, ev, PointerMotionMask);
}

void Injector::button(int btn, bool pressed, const QPoint &p, unsigned int state)
{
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
    ev.xbutton.state = state & ~maskOf(btn);
    ev.xbutton.button = static_cast<unsigned int>(btn);
    ev.xbutton.same_screen = True;
    sendTo(m_dpy, m_target, ev, pressed ? ButtonPressMask : ButtonReleaseMask);
}

void Injector::wheel(int notches, bool up, const QPoint &p, unsigned int state)
{
    for (int i = 0; i < notches; ++i) {
        button(up ? 4 : 5, true, p, state);
        button(up ? 4 : 5, false, p, state);
    }
}
