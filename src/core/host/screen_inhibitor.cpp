#include "screen_inhibitor.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>

namespace ws {

ScreenInhibitor::~ScreenInhibitor()
{
    release();
}

bool ScreenInhibitor::acquire(const QString& reason)
{
    if (m_active) {
        return true;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return false;
    }
    QDBusInterface iface(QStringLiteral("org.freedesktop.ScreenSaver"),
                         QStringLiteral("/org/freedesktop/ScreenSaver"),
                         QStringLiteral("org.freedesktop.ScreenSaver"), bus);
    if (!iface.isValid()) {
        return false;
    }
    QDBusReply<unsigned int> reply =
        iface.call(QStringLiteral("Inhibit"), QStringLiteral("windowScaling"), reason);
    if (!reply.isValid()) {
        return false;
    }
    m_cookie = reply.value();
    m_active = true;
    return true;
}

void ScreenInhibitor::release()
{
    if (!m_active) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        QDBusInterface iface(QStringLiteral("org.freedesktop.ScreenSaver"),
                             QStringLiteral("/org/freedesktop/ScreenSaver"),
                             QStringLiteral("org.freedesktop.ScreenSaver"), bus);
        if (iface.isValid()) {
            iface.call(QStringLiteral("UnInhibit"), m_cookie);
        }
    }
    m_active = false;
    m_cookie = 0;
}

} // namespace ws
