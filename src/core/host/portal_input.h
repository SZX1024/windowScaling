#pragma once

//! 真实输入通道：xdg-desktop-portal RemoteDesktop.ConnectToEIS + libei 绝对指针。
//!
//! 这是本机（KWin 6 / Wayland / Xwayland）唯一能让游戏收到「真实事件」的通道：
//! XWarpPointer 不产生事件、XTest 在 Xwayland 上 0 效果、XSendEvent 被接收方忽略
//! （见 docs/INPUT-CHANNEL-PROBE.md §1/§2/§5）。
//!
//! 约束（全部来自探测结论，勿改）：
//!  1. Start 会弹出系统授权框，必须由人点「允许」；本类**不阻塞**，结果走信号。
//!  2. ConnectToEIS 返回的 fd 会随 D-Bus message 一起关闭 -> 必须 dup() 后再用。
//!  3. ei_device_start_emulating 必须在 EI_EVENT_DEVICE_RESUMED 被派发之后调用。
//!  4. EIS 绝对坐标是**逻辑像素**（本机 2048x1152 vs X 侧 2560x1440，缩放 1.25）。
//!  5. libei 无头文件：全部 dlopen("libei.so.1") + dlsym 自声明原型，缺符号报可读错误。

#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVariantMap>

class QTimer;

namespace ws::input {

//! 输入后端。
enum class Backend {
    Synthetic, //!< 旧路径：XSendEvent 合成事件（Injector），兼容性赌博。
    Portal,    //!< portal EIS 绝对指针：真实事件。
};

QString backendName(Backend backend);

//! --input / config 的取值规范化：auto | portal | synthetic。非法值返回 false。
bool parseBackendPreference(const QString &text, QString *normalized);

//! 后端选型 + 可读日志（HostSession 与 --input-selftest 共用同一实现，保证测的就是跑的）。
struct Resolution {
    Backend backend = Backend::Synthetic;
    QString log; //!< 直接打到 stderr 的一行（含回退原因）。
};

Resolution resolveBackend(const QString &preference, bool portalOk, const QString &portalError);

} // namespace ws::input

class PortalInput : public QObject {
    Q_OBJECT
public:
    explicit PortalInput(QObject *parent = nullptr);
    ~PortalInput() override;

    //! 非阻塞：CreateSession -> SelectDevices -> Start -> ConnectToEIS 全链路异步。
    //! restoreToken 非空时随 Start 请求带上，争取免弹窗（该路径本轮仍未端到端验证）。
    void start(const QString &restoreToken);
    //! 幂等：重复调用安全；析构路径也走它，且不发射任何信号。
    void stop();
    //! 手动排空一次 libei 事件（标定/自检用：不依赖 Qt 定时器，避免嵌套事件循环）。
    void pumpOnce();

    bool isActive() const { return m_state == State::Active; }
    bool busy() const { return m_state == State::Busy; }
    //! "portal(EIS 绝对指针)" / "portal(启动中)" / "portal(不可用)"
    QString backendName() const;
    QString lastError() const { return m_error; }
    QString restoreToken() const { return m_restoreToken; }
    QStringList capabilities() const { return m_capabilities; }
    QString sessionHandle() const { return m_sessionHandle; }
    //! EIS 逻辑像素 / X 物理像素 的比例（本机 1.25）。默认 1.0，标定后由调用方 set。
    double logicalScale() const { return m_scale; }
    void setLogicalScale(double scale) { m_scale = scale > 0.0 ? scale : 1.0; }

    //! 逻辑像素坐标（EIS 空间）。非 Active 时返回 false，不伪造成功。
    bool moveTo(double logicalX, double logicalY);
    //! 物理像素坐标（内部按 logicalScale 换算）。
    bool moveToPhysical(double physicalX, double physicalY);
    //! 仅自检/兜底用：主链路**不允许**用 EIS 注入按键（物理点击本就落在游戏窗上）。
    bool button(int linuxButton, bool pressed);
    bool scrollDiscrete(int dx, int dy);

    //! 静态探测（不建会话）：总线上有 RemoteDesktop 且存在 ConnectToEIS 方法。
    static bool portalAvailable(QString *detail);

signals:
    void started();
    void failed(const QString &reason);
    void acquiredRestoreToken(const QString &token);
    void log(const QString &line);

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    enum class State { Idle, Busy, Active, Failed };
    enum class Step { None, CreateSession, SelectDevices, Start, ConnectToEis };

    void fail(const QString &reason);
    void setState(State state);
    void emitLog(const QString &line);
    bool listenResponse(const QString &requestPath);
    void stopTimeout();

    void requestCreateSession();
    void requestSelectDevices();
    void requestStart();
    void requestConnectToEis();

    bool openLibei(int fd);
    void pumpLibei();
    void releaseLibei();

    State m_state = State::Idle;
    Step m_step = Step::None;
    QString m_error;
    QString m_restoreToken;
    QString m_sessionHandle;
    QString m_listenPath;
    QStringList m_capabilities;
    QStringList m_deviceCaps;
    QTimer *m_handshakeTimer = nullptr;
    QTimer *m_dispatchTimer = nullptr;
    QTimer *m_timeoutTimer = nullptr;
    double m_scale = 1.0;

    void *m_ei = nullptr;
    void *m_device = nullptr;
    bool m_emulating = false;
    bool m_resumedSeen = false;
    bool m_stopping = false;   //!< stop() 重入守卫
    bool m_inPump = false;     //!< pumpLibei 重入守卫（标定里手动 pumpOnce 会重入）
    bool m_shuttingDown = false; //!< 析构中：禁止 emit failed（避免重入 HostSession::stop）
    unsigned int m_seq = 0;
    int m_resumedTicks = 0;
};
