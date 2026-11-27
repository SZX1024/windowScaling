#include "profile_matcher.h"

#include <QFileInfo>
#include <QString>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

namespace ws::settings {
namespace {

//! 整段文本匹配（不是子串）：pattern 必须覆盖 text 全部。
bool globMatch(const QChar* pattern, int patternLength, const QChar* text, int textLength)
{
    int p = 0;
    int t = 0;
    int star = -1;
    int resume = 0;
    while (t < textLength) {
        if (p < patternLength && pattern[p] == QLatin1Char('*')) {
            star = p++;
            resume = t;
            continue;
        }
        if (p < patternLength && pattern[p].toLower() == text[t].toLower()) {
            ++p;
            ++t;
            continue;
        }
        if (star >= 0) {
            p = star + 1;
            t = ++resume;
            continue;
        }
        return false;
    }
    while (p < patternLength && pattern[p] == QLatin1Char('*')) {
        ++p;
    }
    return p == patternLength;
}

QString windowClassOf(Display* display, Window window)
{
    XClassHint hint{};
    QString result;
    if (XGetClassHint(display, window, &hint)) {
        if (hint.res_class) {
            result = QString::fromUtf8(hint.res_class);
            XFree(hint.res_class);
        }
        if (hint.res_name) {
            XFree(hint.res_name);
        }
    }
    return result;
}

unsigned long windowPid(Display* display, Window window)
{
    const Atom atom = XInternAtom(display, "_NET_WM_PID", True);
    if (atom == None) {
        return 0;
    }
    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long after = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(display, window, atom, 0, 1, False, XA_CARDINAL, &type, &format,
                           &count, &after, &data)
            != Success
        || !data) {
        if (data) {
            XFree(data);
        }
        return 0;
    }
    unsigned long pid = 0;
    if (format == 32 && count >= 1) {
        pid = static_cast<unsigned long*>(static_cast<void*>(data))[0];
    }
    XFree(data);
    return pid;
}

QString windowTitle(Display* display, Window window)
{
    char* name = nullptr;
    QString result;
    if (XFetchName(display, window, &name) && name) {
        result = QString::fromUtf8(name);
        XFree(name);
    }
    return result;
}

unsigned long activeWindow(Display* display)
{
    const Atom atom = XInternAtom(display, "_NET_ACTIVE_WINDOW", True);
    if (atom == None) {
        return 0;
    }
    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long after = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(display, DefaultRootWindow(display), atom, 0, 1, False, XA_WINDOW,
                           &type, &format, &count, &after, &data)
            != Success
        || !data) {
        if (data) {
            XFree(data);
        }
        return 0;
    }
    unsigned long window = 0;
    if (format == 32 && count >= 1) {
        window = static_cast<unsigned long*>(static_cast<void*>(data))[0];
    }
    XFree(data);
    return window;
}

WindowIdentity identityOf(Display* display, Window window)
{
    WindowIdentity identity;
    identity.id = window;
    identity.winClass = windowClassOf(display, window);
    identity.processName = processNameForPid(windowPid(display, window));
    identity.title = windowTitle(display, window);
    return identity;
}

} // namespace

QString processNameForPid(unsigned long pid)
{
    if (pid == 0) {
        return QString();
    }
    const QString link = QStringLiteral("/proc/%1/exe").arg(pid);
    const QString target = QFileInfo(link).symLinkTarget();
    if (target.isEmpty()) {
        return QString();
    }
    return QFileInfo(target).fileName();
}

bool wildcardMatch(const QString& pattern, const QString& text)
{
    const QString trimmed = pattern.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    return globMatch(trimmed.constData(), trimmed.size(), text.constData(), text.size());
}

unsigned long activeWindowId()
{
    Display* display = XOpenDisplay(nullptr);
    if (!display) {
        return 0;
    }
    const unsigned long window = activeWindow(display);
    XCloseDisplay(display);
    return window;
}

WindowIdentity queryWindowIdentity(unsigned long windowId)
{
    WindowIdentity identity;
    Display* display = XOpenDisplay(nullptr);
    if (!display || windowId == 0) {
        if (display) {
            XCloseDisplay(display);
        }
        return identity;
    }
    identity = identityOf(display, static_cast<Window>(windowId));
    XCloseDisplay(display);
    return identity;
}

WindowIdentity foregroundIdentity()
{
    WindowIdentity identity;
    Display* display = XOpenDisplay(nullptr);
    if (!display) {
        return identity;
    }
    Window window = activeWindow(display);
    // 前台窗口常是游戏内部的子窗；向上找带 WM_CLASS 的祖先。
    for (int depth = 0; window != 0 && depth < 8; ++depth) {
        identity = identityOf(display, window);
        if (!identity.winClass.isEmpty()) {
            break;
        }
        Window root = 0;
        Window parent = 0;
        Window* children = nullptr;
        unsigned int count = 0;
        if (!XQueryTree(display, window, &root, &parent, &children, &count)) {
            break;
        }
        if (children) {
            XFree(children);
        }
        if (parent == root) {
            break;
        }
        window = parent;
    }
    XCloseDisplay(display);
    return identity;
}

} // namespace ws::settings
