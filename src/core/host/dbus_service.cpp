#include "dbus_service.h"

#include <QDBusConnection>

namespace ws {

DBusControlAdaptor::DBusControlAdaptor(DBusService* service)
    : QDBusAbstractAdaptor(service)
    , m_service(service)
{
}

QString DBusControlAdaptor::Status()
{
    if (m_service && m_service->handlers().status) {
        return m_service->handlers().status();
    }
    return QStringLiteral("{}");
}

bool DBusControlAdaptor::ScaleWindow(qulonglong windowId, const QString& mode, bool windowed)
{
    if (m_service && m_service->handlers().scaleWindow) {
        return m_service->handlers().scaleWindow(windowId, mode, windowed);
    }
    return false;
}

bool DBusControlAdaptor::Stop()
{
    if (m_service && m_service->handlers().stop) {
        return m_service->handlers().stop();
    }
    return false;
}

bool DBusControlAdaptor::ToggleWindowed()
{
    if (m_service && m_service->handlers().toggleWindowed) {
        return m_service->handlers().toggleWindowed();
    }
    return false;
}

bool DBusControlAdaptor::TakeScreenshot()
{
    if (m_service && m_service->handlers().takeScreenshot) {
        return m_service->handlers().takeScreenshot();
    }
    return false;
}

QStringList DBusControlAdaptor::TakePassScreenshots()
{
    if (m_service && m_service->handlers().takePassScreenshots) {
        return m_service->handlers().takePassScreenshots();
    }
    return {};
}

void DBusControlAdaptor::ShowMainWindow()
{
    if (m_service && m_service->handlers().showMainWindow) {
        m_service->handlers().showMainWindow();
    }
}

QStringList DBusControlAdaptor::ListModes()
{
    if (m_service && m_service->handlers().listModes) {
        return m_service->handlers().listModes();
    }
    return {};
}

bool DBusControlAdaptor::SetScalingMode(const QString& modeName)
{
    if (m_service && m_service->handlers().setScalingMode) {
        return m_service->handlers().setScalingMode(modeName);
    }
    return false;
}

DBusService::DBusService(QObject* parent)
    : QObject(parent)
    , m_adaptor(new DBusControlAdaptor(this))
{
}

DBusService::~DBusService()
{
    unregisterService();
}

void DBusService::setHandlers(Handlers handlers)
{
    m_handlers = std::move(handlers);
}

bool DBusService::registerService(const QString& serviceName, const QString& objectPath)
{
    unregisterService();
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return false;
    }
    if (!bus.registerObject(objectPath, this)) {
        return false;
    }
    if (!bus.registerService(serviceName)) {
        bus.unregisterObject(objectPath);
        return false;
    }
    m_serviceName = serviceName;
    m_objectPath = objectPath;
    m_registered = true;
    return true;
}

void DBusService::unregisterService()
{
    if (!m_registered) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        if (!m_objectPath.isEmpty()) {
            bus.unregisterObject(m_objectPath);
        }
        if (!m_serviceName.isEmpty()) {
            bus.unregisterService(m_serviceName);
        }
    }
    m_registered = false;
    m_serviceName.clear();
    m_objectPath.clear();
}

bool DBusService::isRegistered() const
{
    return m_registered;
}

void DBusService::notifyScalingStateChanged(bool scaling, qulonglong windowId, const QString& mode)
{
    if (m_adaptor) {
        emit m_adaptor->ScalingStateChanged(scaling, windowId, mode);
    }
}

void DBusService::notifyScreenshotSaved(const QString& path)
{
    if (m_adaptor) {
        emit m_adaptor->ScreenshotSaved(path);
    }
}

} // namespace ws
