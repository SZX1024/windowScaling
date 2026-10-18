#pragma once

#include "config.h"
#include "effect_desc.h"
#include "pipeline.h"
#include "portal_input.h"
#include "settings.h"
#include "toolbar_state.h"

#include <QMargins>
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
class PointerTracker;
class OverlayShape;
class QTimer;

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
        //! GAP-002：启动时是否直接进入窗口化（CLI --windowed / 配置档 autoScale=windowed）。
        bool windowed = false;
        //! 窗口化初始倍率；0 = auto（工作区 3/4 与源尺寸 4/3 取较大者，再夹进工作区）。
        double windowedScale = 0.0;
        //! 窗口标题前缀（窗口化标题 = "<源窗口标题> - windowScaling"）。
        QString targetTitle;
        //! GAP-003：捕获裁剪（左/上/右/下 px，源窗口客户区坐标）。
        QMargins cropMargins;
        //! 真实输入层后端：synthetic（缺省）| portal | auto。默认合成事件，避免正常启动弹授权框。
        QString inputBackend = QStringLiteral("synthetic");
        //! 上次保存的 portal restore_token（带上以争取免弹窗）。
        QString portalRestoreToken;
        //! --input-trace：每 30 次搬指针打一行「期望/实测/残差」（用户验收"点得准不准"的依据）。
        bool inputTrace = false;
    };

    //! GAP-002：全屏（无边框覆盖）与窗口化（普通带边框可缩放窗口）两种呈现模式。
    enum class DisplayMode { Fullscreen, Windowed };

    explicit HostSession(QObject* parent = nullptr);
    ~HostSession() override;

    bool start(const Setup& setup, QString* error);
    void stop();

    //! Esc / 目标窗口消失时是否直接退出进程。CLI 缺省 true；GUI 置 false 后改为发 stopRequested。
    void setQuitOnEscape(bool on) { m_quitOnEscape = on; }
    //! 关闭并销毁放大窗口（自检里用来验证"无残留窗口"）。
    void closeOverlay();

    bool running() const { return m_running; }
    DisplayMode displayMode() const { return m_windowed ? DisplayMode::Windowed : DisplayMode::Fullscreen; }
    bool windowed() const { return m_windowed; }
    //! 窗口化初始内容区尺寸（源画面（含裁剪）x 倍率；auto = 工作区 3/4 与源*4/3 取大者后夹进工作区）。
    QSize windowedContentSize() const;
    //! 最后一次应用于窗口的几何（自检/日志证据）。
    QRect windowGeometry() const;
    //! GAP-002 焦点策略：是否应当把键盘焦点交给游戏。
    //! 全屏 -> 永远交给游戏（本窗不接受焦点）；窗口化 -> 只有指针在画面区域内才交给游戏，
    //! 指针在标题栏/工具栏/边框上时把焦点留给本窗口（用户要拖窗口、点按钮）。
    bool gameFocusWanted() const { return !m_windowed || m_pointerInContent; }
    bool pointerInContent() const { return m_pointerInContent; }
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
    //! 真实输入层：命中 portal(EIS 绝对指针) 时为 true；回退 synthetic 时为 false。
    bool portalInputActive() const { return m_backend == ws::input::Backend::Portal; }
    //! 当前后端的可读名（HUD/stderr/状态栏用）。
    QString inputBackendName() const { return m_inputBackendName; }
    //! 已应用到 EIS 的「逻辑 -> 物理」缩放（本机 1.25；标定失败时为 1.0）。
    double eisLogicalScale() const { return m_eisScale; }
    //! 自绘光标累计搬移次数（诊断：0 说明虚拟光标没被驱动）。
    int virtualCursorUpdates() const { return m_virtualMoves; }
    //! 上次 applyShortcuts() 的失败项数（0 = 四个热键全部注册成功）。
    int shortcutFailures() const { return m_shortcutFailures; }
    //! 已注册热键的可读清单（"scaleFullscreen=Ctrl+Alt+M [ok]"）。
    QStringList shortcutReport() const { return m_shortcutReport; }

public slots:
    void cycleMode();
    void toggleScale();
    //! GAP-002：运行中切换全屏 <-> 窗口化（同一个捕获会话与效果链，不重开捕获）。
    void toggleDisplayMode();
    void setWindowed(bool on);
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
    //! GAP-002：呈现模式变化（工具栏按钮 / 热键 / --windowed）。
    void displayModeChanged(bool windowed);
    //! 输入后端确定下来（或回退）后发出一次，供状态栏/HUD 显示。
    void inputBackendChanged(const QString& name);
    //! portal 返回了新的 restore_token：调用方负责存盘（settings::storePortalRestoreToken）。
    void portalRestoreTokenAcquired(const QString& token);

private slots:
    void checkTarget();

private:
    void applyChain(const QVector<ws::ChainEntry>& chain, const QString& modeName);
    //! 把窗口切换到指定模式（会重建原生窗口句柄，但**不动捕获源**）。
    void applyDisplayMode(bool windowed);
    //! 源画面尺寸（含裁剪）；还没有帧时用目标窗口矩形 - 裁剪估算。
    QSize contentSourceSize() const;
    void stopFromShortcut(const QString& what);
    //! 排到事件循环下一轮再 quit：quit() 会同步走 aboutToQuit -> stop() 拆掉 Injector，
    //! 在 Injector::drain()/QSocketNotifier::activated 的发射里直接调用会造成 use-after-free。
    void requestQuit();

    // ---- 真实输入层（portal EIS + XI2 原始位移 + 自绘光标）----
    //! 按 Setup::inputBackend 建立输入层：portal 异步启动，失败自动回退 synthetic。
    void startInputLayer();
    void onPortalStarted();
    void onPortalFailed(const QString& reason);
    //! 120Hz：把 raw delta 累积成虚拟坐标 -> overlay 输入区域 -> EIS 目标点 -> 自绘光标。
    void updateVirtualCursor();
    void stopInputLayer();
    //! overlay 客户区在屏幕上的物理像素矩形（窗口化时原点会变）。
    QRect overlayScreenRect() const;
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
    QRect m_fullscreenGeometry;
    QString m_targetTitle;
    double m_windowedScale = 0.0;
    bool m_windowed = false;
    bool m_pointerInContent = false;
    QMargins m_cropMargins;
    QSize m_targetSize;
    bool m_running = false;
    bool m_stopped = false;
    bool m_quitOnEscape = true;
    bool m_keysGrabbed = false;
    bool m_touchEnabled = false;
    bool m_stateWritten = false;
    int m_grabError = 0;
    int m_hotkeyError = 0;

    // ---- 真实输入层 ----
    std::unique_ptr<PortalInput> m_portal;
    std::unique_ptr<PointerTracker> m_tracker;
    std::unique_ptr<OverlayShape> m_shape;
    QObject* m_trackerNotifier = nullptr;
    QTimer* m_inputTimer = nullptr;
    ws::input::Backend m_backend = ws::input::Backend::Synthetic;
    QString m_inputBackendName;
    QString m_inputPreference = QStringLiteral("auto");
    QString m_portalRestoreToken;
    QRect m_gameRect;
    double m_eisScale = 1.0;
    bool m_eisCalibrated = true; //!< false = 标定失败（HUD 标注"坐标可能偏移"）
    bool m_inputTrace = false;
    double m_renderDpr = 1.0;
    bool m_portalPending = false;
    int m_virtualMoves = 0;
};
