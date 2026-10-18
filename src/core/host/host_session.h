#pragma once

#include "config.h"
#include "effect_desc.h"
#include "pipeline.h"
#include "settings.h"
#include "toolbar_state.h"

#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

class X11Source;
class Injector;
class Hotkeys;
class RenderView;
class RenderGLWidget;

namespace ws {
class Shortcuts;
}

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

        // ---- GAP-004/005/006/007/008/009：由调用方（GUI 配置档 / CLI 设置）填入 ----
        ws::settings::Shortcuts shortcuts;
        bool touchEnabled = false;
        QString screenshotDirectory; //!< 空 = Screenshot::defaultDirectory()
        QString screenshotTemplate;  //!< 空 = Screenshot::defaultTemplate()
        QString screenshotTitle;     //!< %WT% 用的窗口标题
        QString screenshotProcess;   //!< %PN% 用的进程名
        magpiefx::OutputAlignment alignment = magpiefx::OutputAlignment::Center;
        bool frameRateLimitEnabled = false;
        int maxFrameRate = 60;
        ToolbarState toolbarState = ToolbarState::AutoHide;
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
    bool touchEnabled() const { return m_touchEnabled; }
    //! 上次 applyShortcuts() 的失败项数（0 = 四个热键全部注册成功）。
    int shortcutFailures() const { return m_shortcutFailures; }
    //! 已注册热键的可读清单（"scaleFullscreen=Ctrl+Alt+M [ok]"）。
    QStringList shortcutReport() const { return m_shortcutReport; }

public slots:
    void cycleMode();
    void toggleScale();
    void toggleHud();
    //! GAP-009：Off -> Always -> AutoHide -> Off。
    void cycleToolbar();
    //! GAP-008：从最终渲染纹理取帧 -> Screenshot::save。
    void takeScreenshot();
    //! GAP-006：重新注册（放大中修改热键后调用）。
    void applyShortcuts(const ws::settings::Shortcuts& shortcuts);
    //! GAP-007：运行时开关触控映射。
    void setTouchEnabled(bool on);

signals:
    void chainChanged(const QString& modeName, const QString& chainName);
    void scaleModeChanged(const QString& scaleMode);
    void targetLost();
    //! quitOnEscape == false 时，Esc / 目标消失改发此信号（GUI 收起来并回到主窗口）。
    void stopRequested();
    //! 热键注册失败（BadAccess 等）：GUI 必须可见地提示一次。
    void shortcutFailed(const QString& name, const QString& combo, const QString& reason);
    void screenshotSaved(const QString& path);
    void screenshotFailed(const QString& error);
    void toolbarStateChanged(const QString& state);

private slots:
    void checkTarget();

private:
    void applyChain(const QVector<ws::ChainEntry>& chain, const QString& modeName);
    void stopFromShortcut(const QString& what);
    void writeActiveState();
    void clearActiveState();

    std::unique_ptr<X11Source> m_source;
    std::unique_ptr<Injector> m_injector;
    std::unique_ptr<Hotkeys> m_hotkeys;
    std::unique_ptr<ws::Shortcuts> m_shortcuts;
    RenderView* m_view = nullptr;
    QObject* m_injectorNotifier = nullptr;
    QObject* m_watchdog = nullptr;
    QObject* m_hotkeyNotifier = nullptr;

    QVector<ws::Mode> m_modes;
    QVector<ws::ChainEntry> m_chain;
    QString m_chainName;
    QString m_modeName;
    int m_activeMode = -1;

    QString m_screenshotDirectory;
    QString m_screenshotTemplate;
    QString m_screenshotTitle;
    QString m_screenshotProcess;
    QStringList m_shortcutReport;
    int m_shortcutFailures = 0;

    unsigned long m_overlayId = 0;
    unsigned long m_targetId = 0;
    bool m_running = false;
    bool m_stopped = false;
    bool m_quitOnEscape = true;
    bool m_keysGrabbed = false;
    bool m_touchEnabled = false;
    bool m_stateWritten = false;
    int m_grabError = 0;
    int m_hotkeyError = 0;
};
