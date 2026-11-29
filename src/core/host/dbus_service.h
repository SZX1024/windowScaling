#pragma once

#include <QDBusAbstractAdaptor>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace ws {

class DBusService;

//! org.windowscaling.Control D-Bus 接口适配器（挂在 DBusService 上仅导出本接口方法与信号）。
class DBusControlAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.windowscaling.Control")

public:
    explicit DBusControlAdaptor(DBusService* service);

public slots:
    QString Status();
    bool ScaleWindow(qulonglong windowId, const QString& mode = QString(), bool windowed = false);
    bool Stop();
    bool ToggleWindowed();
    bool TakeScreenshot();
    QStringList TakePassScreenshots();
    void ShowMainWindow();
    QStringList ListModes();
    bool SetScalingMode(const QString& modeName);

signals:
    void ScalingStateChanged(bool scaling, qulonglong windowId, const QString& mode);
    void ScreenshotSaved(const QString& path);

private:
    DBusService* m_service = nullptr;
};

//! 会话总线控制服务：注册 org.windowscaling.Service（/org/windowscaling/Control）。
class DBusService : public QObject {
    Q_OBJECT
public:
    struct Handlers {
        std::function<QString()> status;
        std::function<bool(qulonglong windowId, const QString& mode, bool windowed)> scaleWindow;
        std::function<bool()> stop;
        std::function<bool()> toggleWindowed;
        std::function<bool()> takeScreenshot;
        std::function<QStringList()> takePassScreenshots;
        std::function<void()> showMainWindow;
        std::function<QStringList()> listModes;
        std::function<bool(const QString& modeName)> setScalingMode;
    };

    explicit DBusService(QObject* parent = nullptr);
    ~DBusService() override;

    void setHandlers(Handlers handlers);
    bool registerService(const QString& serviceName = QStringLiteral("org.windowscaling.Service"),
                         const QString& objectPath = QStringLiteral("/org/windowscaling/Control"));
    void unregisterService();
    bool isRegistered() const;

    void notifyScalingStateChanged(bool scaling, qulonglong windowId, const QString& mode);
    void notifyScreenshotSaved(const QString& path);

    const Handlers& handlers() const { return m_handlers; }

private:
    Handlers m_handlers;
    DBusControlAdaptor* m_adaptor = nullptr;
    QString m_serviceName;
    QString m_objectPath;
    bool m_registered = false;
};

} // namespace ws
