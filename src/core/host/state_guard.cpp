#include "state_guard.h"

#include "settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>

#include <X11/Xlib.h>

#include <cerrno>
#include <csignal>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>

namespace ws {
namespace {

QString g_notice;

//! 与 host_app.cpp 的 ScopedXError 同思路：把 X 错误吞掉，靠 XSync 取回错误码。
int g_xError = 0;

int trapHandler(Display*, XErrorEvent* event)
{
    g_xError = event->error_code;
    return 0;
}

class ScopedXError {
public:
    ScopedXError()
        : m_prev(XSetErrorHandler(trapHandler))
    {
        g_xError = 0;
    }
    ~ScopedXError() { XSetErrorHandler(m_prev); }
    int sync(Display* dpy)
    {
        XSync(dpy, False);
        const int err = g_xError;
        g_xError = 0;
        return err;
    }

private:
    XErrorHandler m_prev;
};

bool windowAlive(Display* dpy, unsigned long id)
{
    ScopedXError trap;
    XWindowAttributes attributes{};
    const Status ok = XGetWindowAttributes(dpy, static_cast<Window>(id), &attributes);
    const int err = trap.sync(dpy);
    return ok != 0 && err == 0;
}

//! 直接发 EWMH ClientMessage：_NET_WM_STATE remove _NET_WM_STATE_BELOW。
bool removeBelow(Display* dpy, unsigned long id, QString* error)
{
    const Window root = DefaultRootWindow(dpy);
    const Atom wmState = XInternAtom(dpy, "_NET_WM_STATE", False);
    const Atom below = XInternAtom(dpy, "_NET_WM_STATE_BELOW", False);
    if (wmState == None || below == None) {
        if (error) {
            *error = QStringLiteral("无法解析 _NET_WM_STATE 原子");
        }
        return false;
    }

    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = static_cast<Window>(id);
    event.xclient.message_type = wmState;
    event.xclient.format = 32;
    event.xclient.data.l[0] = 0; // _NET_WM_STATE_REMOVE
    event.xclient.data.l[1] = static_cast<long>(below);
    event.xclient.data.l[2] = 0;
    event.xclient.data.l[3] = 1; // 来源：普通应用

    ScopedXError trap;
    const Status sent = XSendEvent(dpy, root, False,
                                   SubstructureRedirectMask | SubstructureNotifyMask, &event);
    const int err = trap.sync(dpy);
    if (sent == 0 || err != 0) {
        if (error) {
            *error = QStringLiteral("XSendEvent(_NET_WM_STATE remove below) 失败（X 错误码 %1）")
                         .arg(err);
        }
        return false;
    }
    return true;
}

QString runtimeDirectory()
{
    const QString base = qEnvironmentVariable("XDG_RUNTIME_DIR").trimmed();
    if (!base.isEmpty()) {
        return QDir(base).absoluteFilePath(QStringLiteral("windowScaling"));
    }
    return settings::configDirectory();
}

} // namespace

QString activeScaleStatePath()
{
    return QDir(runtimeDirectory()).absoluteFilePath(QStringLiteral("active-scale.json"));
}

QString fatalCrashLogPath()
{
    return QDir(runtimeDirectory()).absoluteFilePath(QStringLiteral("fatal-crash.log"));
}

bool writeActiveScaleState(const ActiveScaleState& state, QString* error)
{
    const QString path = activeScaleStatePath();
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error) {
            *error = QStringLiteral("无法创建目录 %1").arg(info.absolutePath());
        }
        return false;
    }

    QJsonObject root;
    root.insert(QStringLiteral("windowId"), static_cast<double>(state.windowId));
    root.insert(QStringLiteral("window"), QStringLiteral("0x%1").arg(state.windowId, 0, 16));
    root.insert(QStringLiteral("belowSet"), state.belowSet);
    QJsonArray keys;
    for (const QString& key : state.keys) {
        keys.append(key);
    }
    root.insert(QStringLiteral("keys"), keys);
    root.insert(QStringLiteral("pid"), static_cast<double>(state.pid));
    root.insert(QStringLiteral("startedAt"), state.startedAt);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QStringLiteral("无法写入 %1").arg(path);
        }
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) {
            *error = QStringLiteral("提交 %1 失败").arg(path);
        }
        return false;
    }
    return true;
}

bool clearActiveScaleState()
{
    const QString path = activeScaleStatePath();
    if (!QFileInfo::exists(path)) {
        return true;
    }
    return QFile::remove(path);
}

namespace {

bool isProcessAlive(qint64 pid)
{
    if (pid <= 0) {
        return false;
    }
    if (::kill(static_cast<pid_t>(pid), 0) == -1 && errno == ESRCH) {
        return false;
    }
    QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
    if (statFile.open(QIODevice::ReadOnly)) {
        const QByteArray statRaw = statFile.readAll();
        const int rparen = statRaw.lastIndexOf(')');
        if (rparen >= 0 && rparen + 2 < statRaw.size()) {
            const char state = statRaw.at(rparen + 2);
            if (state == 'Z' || state == 'X') {
                return false;
            }
        }
    }
    return true;
}

} // namespace

QString cleanStaleActiveScaleState()
{
    g_notice.clear();
    const QString path = activeScaleStatePath();
    QFile file(path);
    if (!file.exists()) {
        return QString();
    }
    if (!file.open(QIODevice::ReadOnly)) {
        g_notice = QStringLiteral("发现残留状态文件 %1 但无法读取，已跳过清理").arg(path);
        return g_notice;
    }
    const QByteArray raw = file.readAll();
    file.close();

    const QJsonDocument document = QJsonDocument::fromJson(raw);
    unsigned long windowId = 0;
    bool belowSet = false;
    QStringList keys;
    qint64 pid = 0;
    if (document.isObject()) {
        const QJsonObject root = document.object();
        windowId = static_cast<unsigned long>(root.value(QStringLiteral("windowId")).toDouble(0.0));
        if (windowId == 0) {
            const QString hex = root.value(QStringLiteral("window")).toString().trimmed();
            if (hex.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
                windowId = hex.mid(2).toULong(nullptr, 16);
            }
        }
        belowSet = root.value(QStringLiteral("belowSet")).toBool(false);
        pid = static_cast<qint64>(root.value(QStringLiteral("pid")).toDouble(0.0));
        for (const QJsonValue& key : root.value(QStringLiteral("keys")).toArray()) {
            keys.append(key.toString());
        }
    }

    const auto finish = [&path](const QString& notice) {
        clearActiveScaleState();
        g_notice = notice;
        return g_notice;
    };

    if (windowId == 0) {
        return finish(QStringLiteral("发现无法解析的残留状态文件 %1，已删除").arg(path));
    }
    if (pid == static_cast<qint64>(::getpid()) || isProcessAlive(pid)) {
        // 同一进程或仍在运行中的另一个 ws 实例正在持有，绝不能误删状态或剥离目标窗 BELOW。
        g_notice.clear();
        return QString();
    }
    if (!belowSet) {
        return finish(QStringLiteral("上次放大异常退出（pid %1）；BELOW 未置位，已清除残留状态文件 %2")
                          .arg(pid)
                          .arg(path));
    }

    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        g_notice = QStringLiteral("上次放大异常退出，残留状态文件 %1 存在，但当前无法打开 X display，"
                                  "未能清理（可手动：wmctrl -i -r 0x%2 -b remove,below）")
                       .arg(path)
                       .arg(windowId, 0, 16);
        return g_notice;
    }

    const bool alive = windowAlive(dpy, windowId);
    QString error;
    const bool cleaned = alive && belowSet && removeBelow(dpy, windowId, &error);
    XCloseDisplay(dpy);

    if (!alive) {
        return finish(QStringLiteral("上次放大异常退出（pid %1，热键 %2）；残留目标窗 0x%3 已不存在，"
                                     "无需恢复，已清除残留状态文件")
                          .arg(pid)
                          .arg(keys.join(QStringLiteral(",")))
                          .arg(windowId, 0, 16));
    }
    if (!belowSet) {
        return finish(QStringLiteral("上次放大异常退出（pid %1）；BELOW 未置位，已清除残留状态文件 %2")
                          .arg(pid)
                          .arg(path));
    }
    if (!cleaned) {
        return finish(QStringLiteral("上次放大异常退出；清理残留目标窗 0x%1 的 BELOW 失败：%2"
                                     "（可手动：wmctrl -i -r 0x%1 -b remove,below）")
                          .arg(windowId, 0, 16)
                          .arg(error));
    }
    return finish(QStringLiteral("上次放大异常退出（pid %1），已自动清除目标窗 0x%2 的 "
                                 "_NET_WM_STATE_BELOW 并删除残留状态文件（热键 %3）")
                      .arg(pid)
                      .arg(windowId, 0, 16)
                      .arg(keys.join(QStringLiteral(","))));
}

QString staleStateNotice()
{
    return g_notice;
}

} // namespace ws
