#pragma once

#include "config.h"
#include "effect_desc.h"

#include <QObject>
#include <QRect>
#include <QString>
#include <QVector>

#include <memory>

class X11Source;
class Injector;
class Hotkeys;
class RenderView;
class RenderGLWidget;

//! 宿主会话：捕获源 + 注入器 + 热键 + Pipeline 视图 + 退出清理。
//! 生命周期由 aboutToQuit 与显式 stop() 双保险驱动。
class HostSession : public QObject {
    Q_OBJECT
public:
    struct Setup {
        unsigned long target = 0;
        QRect targetRect;
        QRect overlayGeometry;
        QString title;
        QVector<ws::ChainEntry> chain;
        QString chainName;
        QVector<ws::Mode> modes;
    };

    explicit HostSession(QObject* parent = nullptr);
    ~HostSession() override;

    bool start(const Setup& setup, QString* error);
    void stop();

    //! Esc / 目标窗口消失时是否直接退出进程。CLI 缺省 true；GUI 置 false 后改为发 stopRequested。
    void setQuitOnEscape(bool on) { m_quitOnEscape = on; }
    //! 关闭并销毁放大窗口（自检里用来验证"无残留窗口"）。
    void closeOverlay();

    bool running() const { return m_running; }
    X11Source* source() { return m_source.get(); }
    Injector* injector() { return m_injector.get(); }
    RenderView* view() { return m_view; }
    RenderGLWidget* gl() const;
    unsigned long overlayWindowId() const { return m_overlayId; }
    int grabError() const { return m_grabError; }
    int hotkeyError() const { return m_hotkeyError; }
    bool keysGrabbed() const { return m_keysGrabbed; }
    QString currentChainName() const { return m_chainName; }
    QString currentModeName() const { return m_modeName; }

public slots:
    void cycleMode();
    void toggleScale();
    void toggleHud();

signals:
    void chainChanged(const QString& modeName, const QString& chainName);
    void scaleModeChanged(const QString& scaleMode);
    void targetLost();
    //! quitOnEscape == false 时，Esc / 目标消失改发此信号（GUI 收起来并回到主窗口）。
    void stopRequested();

private slots:
    void checkTarget();

private:

private:
    void applyChain(const QVector<ws::ChainEntry>& chain, const QString& modeName);

    std::unique_ptr<X11Source> m_source;
    std::unique_ptr<Injector> m_injector;
    std::unique_ptr<Hotkeys> m_hotkeys;
    RenderView* m_view = nullptr;
    QObject* m_injectorNotifier = nullptr;
    QObject* m_watchdog = nullptr;
    QObject* m_hotkeyNotifier = nullptr;

    QVector<ws::Mode> m_modes;
    QVector<ws::ChainEntry> m_chain;
    QString m_chainName;
    QString m_modeName;
    int m_activeMode = -1;

    unsigned long m_overlayId = 0;
    bool m_running = false;
    bool m_stopped = false;
    bool m_quitOnEscape = true;
    bool m_keysGrabbed = false;
    int m_grabError = 0;
    int m_hotkeyError = 0;
};