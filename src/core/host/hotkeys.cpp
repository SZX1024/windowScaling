#include "hotkeys.h"

#include <X11/Xlib.h>
#include <X11/keysym.h>

static int g_lastError = 0;

static int ignoreXError(Display*, XErrorEvent* event)
{
    g_lastError = event->error_code;
    return 0;
}

Hotkeys::Hotkeys(QObject* parent)
    : QObject(parent)
{
}

Hotkeys::~Hotkeys()
{
    close();
}

int Hotkeys::fd() const
{
    return m_dpy ? ConnectionNumber(m_dpy) : -1;
}

bool Hotkeys::open()
{
    if (m_dpy) {
        return m_grabbed;
    }
    m_dpy = XOpenDisplay(nullptr);
    if (!m_dpy) {
        m_error = -1;
        return false;
    }
    m_root = DefaultRootWindow(m_dpy);
    m_f2 = XKeysymToKeycode(m_dpy, XK_F2);
    m_f3 = XKeysymToKeycode(m_dpy, XK_F3);

    XErrorHandler previous = XSetErrorHandler(ignoreXError);
    g_lastError = 0;
    for (unsigned char keycode : {m_f2, m_f3}) {
        if (keycode) {
            XGrabKey(m_dpy, keycode, AnyModifier, m_root, False, GrabModeAsync, GrabModeAsync);
        }
    }
    XSync(m_dpy, False);
    XSetErrorHandler(previous);
    m_error = g_lastError;
    m_grabbed = m_error == 0 && m_f2 != 0 && m_f3 != 0;
    m_guard.start();
    return m_grabbed;
}

void Hotkeys::close()
{
    if (!m_dpy) {
        return;
    }
    XErrorHandler previous = XSetErrorHandler(ignoreXError);
    for (unsigned char keycode : {m_f2, m_f3}) {
        if (keycode) {
            XUngrabKey(m_dpy, keycode, AnyModifier, m_root);
        }
    }
    XSync(m_dpy, False);
    XSetErrorHandler(previous);
    XCloseDisplay(m_dpy);
    m_dpy = nullptr;
    m_root = 0;
    m_f2 = 0;
    m_f3 = 0;
    m_grabbed = false;
}

void Hotkeys::drain()
{
    if (!m_dpy) {
        return;
    }
    while (XPending(m_dpy) > 0) {
        XEvent event{};
        XNextEvent(m_dpy, &event);
        if (event.type != KeyPress) {
            continue;
        }
        if (m_guard.elapsed() < 200) {
            continue; // 过滤按住不放产生的重复 KeyPress
        }
        if (event.xkey.keycode == m_f2) {
            m_guard.restart();
            emit modeCycled();
        } else if (event.xkey.keycode == m_f3) {
            m_guard.restart();
            emit scalingToggled();
        }
    }
}
