#include "portal_input.h"

#include "input_mapping.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QRandomGenerator>
#include <QTimer>

#include <dlfcn.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>

// libei 没有头文件（本机只有 libei.so.1 运行库），因此自声明不完整类型 + dlsym。
struct ei;
struct ei_event;
struct ei_seat;
struct ei_device;

namespace {

//! EI_DEVICE_CAP_*（libei 1.x 枚举值，与探测文档 §4.2 的探针输出一致）。
enum : int {
    kCapPointer = 1,
    kCapPointerAbsolute = 2,
    kCapKeyboard = 4,
    kCapTouch = 8,
    kCapScroll = 16,
    kCapButton = 32,
    kCapText = 64,
};

constexpr int kPortalResponseSuccess = 0;
constexpr int kPortalResponseCancelled = 1;
constexpr int kPortalResponseOther = 2;

const char kPortalService[] = "org.freedesktop.portal.Desktop";
const char kPortalPath[] = "/org/freedesktop/portal/desktop";
const char kPortalRemoteDesktop[] = "org.freedesktop.portal.RemoteDesktop";
const char kPortalRequest[] = "org.freedesktop.portal.Request";

//! libei 符号表：缺必需符号时给出可读错误，而不是崩溃。
struct EiApi {
    void *lib = nullptr;
    ei *(*new_sender)(void *) = nullptr;
    int (*setup_backend_fd)(ei *, int) = nullptr;
    int (*dispatch)(ei *, unsigned long long) = nullptr;
    ei_event *(*get_event)(ei *) = nullptr;
    int (*event_get_type)(ei_event *) = nullptr;
    const char *(*event_type_to_string)(int) = nullptr;
    ei_seat *(*event_get_seat)(ei_event *) = nullptr;
    ei_device *(*event_get_device)(ei_event *) = nullptr;
    void (*event_unref)(ei_event *) = nullptr;
    int (*seat_bind_capabilities)(ei_seat *, ...) = nullptr;
    int (*device_start_emulating)(ei_device *, unsigned int) = nullptr;
    int (*device_stop_emulating)(ei_device *) = nullptr;
    int (*device_pointer_motion_absolute)(ei_device *, double, double) = nullptr;
    int (*device_button_button)(ei_device *, unsigned int, int) = nullptr;
    int (*device_scroll_discrete)(ei_device *, int, int) = nullptr;
    void (*device_frame)(ei_device *, unsigned long long) = nullptr;
    unsigned long long (*now)(ei *) = nullptr;
    void (*ei_unref)(ei *) = nullptr;
    int (*seat_has_capability)(ei_seat *, int) = nullptr;
    int (*device_has_capability)(ei_device *, int) = nullptr;
    bool loaded = false;

    bool load(QString *error);
};

bool g_eiLoaded = false;
EiApi g_ei;

EiApi &api()
{
    if (!g_eiLoaded) {
        QString ignored;
        g_ei.load(&ignored);
        g_eiLoaded = true;
    }
    return g_ei;
}

template <typename T> void bindSymbol(void *lib, const char *name, T *slot, QStringList *missing)
{
    *slot = reinterpret_cast<T>(dlsym(lib, name));
    if (!*slot) {
        missing->append(QString::fromLatin1(name));
    }
}

bool EiApi::load(QString *error)
{
    if (loaded) {
        return true;
    }
    lib = dlopen("libei.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        lib = dlopen("libei.so", RTLD_NOW | RTLD_LOCAL);
    }
    if (!lib) {
        if (error) {
            const char *dl = dlerror();
            *error = QStringLiteral("无法 dlopen libei.so.1：%1")
                         .arg(QString::fromLocal8Bit(dl ? dl : "未知错误"));
        }
        return false;
    }
    QStringList missing;
    bindSymbol(lib, "ei_new_sender", &new_sender, &missing);
    bindSymbol(lib, "ei_setup_backend_fd", &setup_backend_fd, &missing);
    bindSymbol(lib, "ei_dispatch", &dispatch, &missing);
    bindSymbol(lib, "ei_get_event", &get_event, &missing);
    bindSymbol(lib, "ei_event_get_type", &event_get_type, &missing);
    bindSymbol(lib, "ei_event_get_seat", &event_get_seat, &missing);
    bindSymbol(lib, "ei_event_get_device", &event_get_device, &missing);
    bindSymbol(lib, "ei_event_unref", &event_unref, &missing);
    bindSymbol(lib, "ei_seat_bind_capabilities", &seat_bind_capabilities, &missing);
    bindSymbol(lib, "ei_device_start_emulating", &device_start_emulating, &missing);
    bindSymbol(lib, "ei_device_pointer_motion_absolute", &device_pointer_motion_absolute, &missing);
    bindSymbol(lib, "ei_device_frame", &device_frame, &missing);
    bindSymbol(lib, "ei_now", &now, &missing);
    // ei_unref 是宏（ei_unref(x) -> ei_unref_fn）；运行库导出的名字就是 ei_unref。
    bindSymbol(lib, "ei_unref", &ei_unref, &missing);

    // 可选符号：缺了降级，不失败。
    event_type_to_string = reinterpret_cast<decltype(event_type_to_string)>(
        dlsym(lib, "ei_event_type_to_string"));
    device_stop_emulating = reinterpret_cast<decltype(device_stop_emulating)>(
        dlsym(lib, "ei_device_stop_emulating"));
    device_button_button = reinterpret_cast<decltype(device_button_button)>(
        dlsym(lib, "ei_device_button_button"));
    device_scroll_discrete = reinterpret_cast<decltype(device_scroll_discrete)>(
        dlsym(lib, "ei_device_scroll_discrete"));
    seat_has_capability = reinterpret_cast<decltype(seat_has_capability)>(
        dlsym(lib, "ei_seat_has_capability"));
    device_has_capability = reinterpret_cast<decltype(device_has_capability)>(
        dlsym(lib, "ei_device_has_capability"));

    if (!missing.isEmpty()) {
        if (error) {
            *error = QStringLiteral("libei 缺少符号：%1（运行库版本过旧或不是 libei）")
                         .arg(missing.join(QStringLiteral(", ")));
        }
        dlclose(lib);
        lib = nullptr;
        return false;
    }
    loaded = true;
    return true;
}

QString makeToken(const char *prefix)
{
    return QStringLiteral("%1_%2")
        .arg(QString::fromLatin1(prefix))
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
}

//! Request 路径是「总线唯一名去掉冒号、点换下划线 + handle_token」，
//! 必须在方法返回之前就订阅，否则可能漏掉 Response 信号。
QString predictRequestPath(const QString &handleToken)
{
    QString sender = QDBusConnection::sessionBus().baseService();
    if (sender.startsWith(QLatin1Char(':'))) {
        sender.remove(0, 1);
    }
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    return QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, handleToken);
}

QString responseReason(uint response)
{
    switch (int(response)) {
    case kPortalResponseSuccess:
        return QStringLiteral("成功");
    case kPortalResponseCancelled:
        return QStringLiteral("用户取消或授权框被关闭");
    case kPortalResponseOther:
        return QStringLiteral("portal 内部错误");
    default:
        return QStringLiteral("未知响应码");
    }
}

QString eventName(int type)
{
    EiApi &lib = api();
    if (lib.event_type_to_string) {
        const char *name = lib.event_type_to_string(type);
        if (name) {
            return QString::fromLatin1(name);
        }
    }
    // ei_event_type_to_string 缺失时的数值回退（本机测得值，见探测文档 §4.2）。
    switch (type) {
    case 1:
        return QStringLiteral("EI_EVENT_CONNECT");
    case 3:
        return QStringLiteral("EI_EVENT_SEAT_ADDED");
    case 5:
        return QStringLiteral("EI_EVENT_DEVICE_ADDED");
    case 8:
        return QStringLiteral("EI_EVENT_DEVICE_RESUMED");
    case 9:
        return QStringLiteral("EI_EVENT_DEVICE_PAUSED");
    default:
        return QStringLiteral("TYPE_%1").arg(type);
    }
}

} // namespace

namespace ws::input {

QString backendName(Backend backend)
{
    return backend == Backend::Portal ? QStringLiteral("portal(EIS 绝对指针)")
                                      : QStringLiteral("synthetic(XSendEvent 合成事件)");
}

bool parseBackendPreference(const QString &text, QString *normalized)
{
    const QString lower = text.trimmed().toLower();
    if (lower.isEmpty() || lower == QLatin1String("auto")) {
        *normalized = QStringLiteral("auto");
        return true;
    }
    if (lower == QLatin1String("portal") || lower == QLatin1String("eis")) {
        *normalized = QStringLiteral("portal");
        return true;
    }
    if (lower == QLatin1String("synthetic") || lower == QLatin1String("inject")) {
        *normalized = QStringLiteral("synthetic");
        return true;
    }
    return false;
}

Resolution resolveBackend(const QString &preference, bool portalOk, const QString &portalError)
{
    Resolution resolution;
    QString normalized;
    if (!parseBackendPreference(preference, &normalized)) {
        normalized = QStringLiteral("auto");
    }
    if (normalized == QLatin1String("synthetic")) {
        resolution.backend = Backend::Synthetic;
        resolution.log = QStringLiteral("[input] 后端=synthetic(XSendEvent 合成事件) 原因=--input=synthetic（用户显式指定，不尝试 portal）");
        return resolution;
    }
    if (portalOk) {
        resolution.backend = Backend::Portal;
        resolution.log = QStringLiteral("[input] 后端=portal(EIS 绝对指针)：真实事件通道已建立（--input=%1）")
                             .arg(normalized);
        return resolution;
    }
    resolution.backend = Backend::Synthetic;
    resolution.log = QStringLiteral("[input] portal 不可用：%1\n"
                                    "[input] 已回退 synthetic(XSendEvent 合成事件)（--input=%2）；"
                                    "该路径仍可能偶发「点击要好几下」")
                         .arg(portalError.isEmpty() ? QStringLiteral("未知原因") : portalError,
                              normalized);
    return resolution;
}

} // namespace ws::input

using namespace ws::input;

PortalInput::PortalInput(QObject *parent)
    : QObject(parent)
{
    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);
    connect(m_timeoutTimer, &QTimer::timeout, this, [this] {
        fail(QStringLiteral("portal 超时（Start 授权框未在限定时间内点【允许】，或 EIS 握手未完成）"));
    });

    m_handshakeTimer = new QTimer(this);
    m_handshakeTimer->setInterval(10);
    connect(m_handshakeTimer, &QTimer::timeout, this, &PortalInput::pumpLibei);

    m_dispatchTimer = new QTimer(this);
    m_dispatchTimer->setInterval(250);
    connect(m_dispatchTimer, &QTimer::timeout, this, &PortalInput::pumpLibei);
}

PortalInput::~PortalInput()
{
    m_shuttingDown = true; // 析构里不允许再 emit failed（会重入宿主拆解）
    stop();
}

QString PortalInput::backendName() const
{
    switch (m_state) {
    case State::Active:
        return QStringLiteral("portal(EIS 绝对指针)");
    case State::Busy:
        return QStringLiteral("portal(启动中/等待授权)");
    case State::Failed:
        return QStringLiteral("portal(不可用)");
    case State::Idle:
        break;
    }
    return QStringLiteral("portal(未启动)");
}

void PortalInput::setState(State state)
{
    m_state = state;
}

void PortalInput::emitLog(const QString &line)
{
    std::fprintf(stderr, "%s\n", line.toUtf8().constData());
    std::fflush(stderr);
    emit log(line);
}

void PortalInput::stopTimeout()
{
    if (m_timeoutTimer) {
        m_timeoutTimer->stop();
    }
}

void PortalInput::fail(const QString &reason)
{
    if (m_state == State::Failed || m_shuttingDown) {
        return;
    }
    stopTimeout();
    m_error = reason;
    setState(State::Failed);
    emitLog(QStringLiteral("[input] portal 失败：%1").arg(reason));
    releaseLibei();
    emit failed(reason);
}

bool PortalInput::listenResponse(const QString &requestPath)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!m_listenPath.isEmpty() && m_listenPath != requestPath) {
        bus.disconnect(QString::fromLatin1(kPortalService), m_listenPath,
                       QString::fromLatin1(kPortalRequest), QStringLiteral("Response"), this,
                       SLOT(onPortalResponse(uint, QVariantMap)));
    }
    m_listenPath = requestPath;
    return bus.connect(QString::fromLatin1(kPortalService), requestPath,
                       QString::fromLatin1(kPortalRequest), QStringLiteral("Response"), this,
                       SLOT(onPortalResponse(uint, QVariantMap)));
}

void PortalInput::start(const QString &restoreToken)
{
    if (m_state == State::Busy || m_state == State::Active) {
        return;
    }
    m_restoreToken = restoreToken;
    m_error.clear();
    m_sessionHandle.clear();
    m_capabilities.clear();
    setState(State::Busy);
    // 测试钩子（--input-selftest 用）：把「用户拒绝 / 无 portal」变成可复现的失败。
    if (qEnvironmentVariableIsSet("WS_PORTAL_FORCE_FAIL")) {
        QTimer::singleShot(0, this, [this] {
            fail(QStringLiteral("WS_PORTAL_FORCE_FAIL=1（测试钩子：模拟授权被拒 / 无 portal）"));
        });
        return;
    }
    emitLog(QStringLiteral("[input] portal: 尝试 RemoteDesktop.ConnectToEIS（--input=portal/auto）"));
    if (!restoreToken.isEmpty()) {
        emitLog(QStringLiteral("[input] portal: 携带上次的 restore_token（免弹窗路径未端到端验证）"));
    }
    requestCreateSession();
}

void PortalInput::stop()
{
    if (m_stopping) {
        return; // 幂等 + 防重入：析构/宿主拆解/信号回调可能都走到这里
    }
    m_stopping = true;

    // 顺序：定时器 -> D-Bus 订阅 -> libei（device_stop_emulating -> ei_unref）-> 状态。
    // libei 拥有 setup_backend_fd 传入的 fd，ei_unref 会关掉它，因此这里**不能**再 close(fd)。
    stopTimeout();
    if (m_handshakeTimer) {
        m_handshakeTimer->stop();
    }
    if (m_dispatchTimer) {
        m_dispatchTimer->stop();
    }
    if (!m_listenPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            QString::fromLatin1(kPortalService), m_listenPath,
            QString::fromLatin1(kPortalRequest), QStringLiteral("Response"), this,
            SLOT(onPortalResponse(uint, QVariantMap)));
        m_listenPath.clear();
    }
    releaseLibei();
    m_deviceCaps.clear();
    m_resumedTicks = 0;
    m_step = Step::None;
    setState(State::Idle);
    m_stopping = false;
}

void PortalInput::pumpOnce()
{
    if (m_ei) {
        pumpLibei();
    }
}

void PortalInput::requestCreateSession()
{
    const QString handleToken = makeToken("wshandle");
    const QString sessionToken = makeToken("wssession");
    const QString requestPath = predictRequestPath(handleToken);
    listenResponse(requestPath);

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);
    options.insert(QStringLiteral("session_handle_token"), sessionToken);

    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kPortalRemoteDesktop), QStringLiteral("CreateSession"));
    call << options;

    m_step = Step::CreateSession;
    m_timeoutTimer->start(20000);

    QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(call, 20000);
    auto *watcher = new QDBusPendingCallWatcher(pending, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *self) {
                self->deleteLater();
                const QDBusMessage reply = self->reply();
                if (reply.type() == QDBusMessage::ErrorMessage) {
                    fail(QStringLiteral("CreateSession 调用失败：%1").arg(reply.errorMessage()));
                    return;
                }
                const QString handle = reply.arguments().value(0).value<QDBusObjectPath>().path();
                if (!handle.isEmpty() && handle != m_listenPath) {
                    // Portal 实现没按预测路径回：补听真实路径（多数实现会按预测值）。
                    listenResponse(handle);
                }
            });
}

void PortalInput::requestSelectDevices()
{
    const QString handleToken = makeToken("wshandle");
    listenResponse(predictRequestPath(handleToken));

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);
    // 2 = pointer（键盘故意不选：焦点仍留给游戏，避免抢输入法）。
    options.insert(QStringLiteral("types"), uint(2));

    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kPortalRemoteDesktop), QStringLiteral("SelectDevices"));
    call << QVariant::fromValue(QDBusObjectPath(m_sessionHandle)) << options;

    m_step = Step::SelectDevices;
    m_timeoutTimer->start(20000);

    QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(call, 20000);
    auto *watcher = new QDBusPendingCallWatcher(pending, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *self) {
                self->deleteLater();
                const QDBusMessage reply = self->reply();
                if (reply.type() == QDBusMessage::ErrorMessage) {
                    fail(QStringLiteral("SelectDevices 调用失败：%1").arg(reply.errorMessage()));
                }
            });
}

void PortalInput::requestStart()
{
    const QString handleToken = makeToken("wshandle");
    listenResponse(predictRequestPath(handleToken));

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);
    // persist_mode=2：返回 restore_token，下次带回来争取免弹窗。
    options.insert(QStringLiteral("persist_mode"), uint(2));
    if (!m_restoreToken.isEmpty()) {
        options.insert(QStringLiteral("restore_token"), m_restoreToken);
    }

    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kPortalRemoteDesktop), QStringLiteral("Start"));
    call << QVariant::fromValue(QDBusObjectPath(m_sessionHandle)) << QString() << options;

    m_step = Step::Start;
    emitLog(QStringLiteral("[input] portal: 已发送 Start —— 等待系统授权框（KDE：请点【允许 / Share】）"));
    m_timeoutTimer->start(180000);

    QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(call, 180000);
    auto *watcher = new QDBusPendingCallWatcher(pending, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *self) {
                self->deleteLater();
                const QDBusMessage reply = self->reply();
                if (reply.type() == QDBusMessage::ErrorMessage) {
                    fail(QStringLiteral("Start 调用失败：%1").arg(reply.errorMessage()));
                }
            });
}

void PortalInput::requestConnectToEis()
{
    m_step = Step::ConnectToEis;
    m_timeoutTimer->start(15000);

    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kPortalRemoteDesktop), QStringLiteral("ConnectToEIS"));
    call << QVariant::fromValue(QDBusObjectPath(m_sessionHandle)) << QVariantMap();

    QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(call, 15000);
    auto *watcher = new QDBusPendingCallWatcher(pending, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *self) {
                self->deleteLater();
                const QDBusMessage reply = self->reply();
                if (reply.type() == QDBusMessage::ErrorMessage) {
                    fail(QStringLiteral("ConnectToEIS 调用失败：%1").arg(reply.errorMessage()));
                    return;
                }
                const QVariant argument = reply.arguments().value(0);
                const QDBusUnixFileDescriptor descriptor =
                    argument.value<QDBusUnixFileDescriptor>();
                const int rawFd = descriptor.fileDescriptor();
                if (rawFd < 0) {
                    fail(QStringLiteral("ConnectToEIS 未返回可用的 EIS fd"));
                    return;
                }
                // 坑 #1：这个 fd 会随 reply message 一起被关闭，必须 dup 一份自己持有。
                const int fd = ::dup(rawFd);
                if (fd < 0) {
                    fail(QStringLiteral("dup(ConnectToEIS fd) 失败（errno=%1）").arg(errno));
                    return;
                }
                emitLog(QStringLiteral("[input] portal: ConnectToEIS -> EIS fd=%1（dup 后使用 %2）")
                            .arg(rawFd)
                            .arg(fd));
                stopTimeout();
                if (!openLibei(fd)) {
                    ::close(fd);
                }
            });
}

void PortalInput::onPortalResponse(uint response, const QVariantMap &results)
{
    const Step step = m_step;
    stopTimeout();
    if (step == Step::None) {
        return;
    }
    if (response != kPortalResponseSuccess) {
        fail(QStringLiteral("portal 请求被拒绝（response=%1：%2）")
                 .arg(response)
                 .arg(responseReason(response)));
        return;
    }
    switch (step) {
    case Step::CreateSession: {
        QString handle = results.value(QStringLiteral("session_handle")).toString();
        if (handle.isEmpty()) {
            handle = results.value(QStringLiteral("session_handle")).value<QDBusObjectPath>().path();
        }
        if (handle.isEmpty()) {
            fail(QStringLiteral("CreateSession 成功但未拿到 session_handle"));
            return;
        }
        m_sessionHandle = handle;
        emitLog(QStringLiteral("[input] portal: CreateSession -> %1").arg(m_sessionHandle));
        requestSelectDevices();
        break;
    }
    case Step::SelectDevices:
        emitLog(QStringLiteral("[input] portal: SelectDevices -> 指针设备已选择（types=pointer）"));
        requestStart();
        break;
    case Step::Start: {
        const QString token = results.value(QStringLiteral("restore_token")).toString();
        if (!token.isEmpty() && token != m_restoreToken) {
            m_restoreToken = token;
            emitLog(QStringLiteral("[input] portal: 已获取 restore_token（下次启动可争取免弹窗）"));
            emit acquiredRestoreToken(token);
        }
        emitLog(QStringLiteral("[input] portal: Start 已获批准 -> ConnectToEIS"));
        requestConnectToEis();
        break;
    }
    case Step::ConnectToEis:
    case Step::None:
        break;
    }
}

bool PortalInput::openLibei(int fd)
{
    QString error;
    EiApi &lib = api();
    if (!lib.load(&error)) {
        m_error = error;
        emitLog(QStringLiteral("[input] portal 失败：%1").arg(error));
        setState(State::Failed);
        emit failed(error);
        return false;
    }
    m_ei = lib.new_sender(nullptr);
    if (!m_ei) {
        const QString reason = QStringLiteral("ei_new_sender 返回空");
        fail(reason);
        return false;
    }
    // libei 接管 fd 所有权（ei_unref 时关闭）。
    if (lib.setup_backend_fd(static_cast<ei *>(m_ei), fd) < 0) {
        const QString reason = QStringLiteral("ei_setup_backend_fd 失败（fd 不是 socket？）");
        fail(reason);
        return false;
    }
    emitLog(QStringLiteral("[input] portal: ei_setup_backend_fd 成功，等待 SEAT/DEVICE 事件"));
    m_resumedSeen = false;
    m_emulating = false;
    m_resumedTicks = 0;
    m_handshakeTimer->start();
    m_timeoutTimer->start(10000); // 握手超时
    return true;
}

void PortalInput::pumpLibei()
{
    EiApi &lib = api();
    if (!m_ei || !lib.loaded || m_inPump) {
        return; // 重入防护：标定里 pumpOnce() 会在 pumpLibei 栈内再次进来
    }
    m_inPump = true;
    struct PumpGuard {
        bool *flag;
        ~PumpGuard() { *flag = false; }
    } guard{&m_inPump};
    lib.dispatch(static_cast<ei *>(m_ei), 0);
    ei_event *event = nullptr;
    while ((event = lib.get_event(static_cast<ei *>(m_ei))) != nullptr) {
        const int type = lib.event_get_type(event);
        const QString name = eventName(type);
        if (name == QLatin1String("EI_EVENT_SEAT_ADDED")) {
            ei_seat *seat = lib.event_get_seat(event);
            QStringList caps;
            if (lib.seat_has_capability) {
                if (lib.seat_has_capability(seat, kCapPointer)) {
                    caps << QStringLiteral("pointer");
                }
                if (lib.seat_has_capability(seat, kCapPointerAbsolute)) {
                    caps << QStringLiteral("pointer_absolute");
                }
                if (lib.seat_has_capability(seat, kCapButton)) {
                    caps << QStringLiteral("button");
                }
                if (lib.seat_has_capability(seat, kCapScroll)) {
                    caps << QStringLiteral("scroll");
                }
                if (lib.seat_has_capability(seat, kCapKeyboard)) {
                    caps << QStringLiteral("keyboard");
                }
            }
            emitLog(QStringLiteral("[input] portal: SEAT_ADDED 能力=[%1]")
                        .arg(caps.join(QStringLiteral(", "))));
            m_capabilities = caps;
            // 只要绝对指针 + 按钮 + 滚轮（相对移动在 KWin 下是 cap 1=no，不可用）。
            lib.seat_bind_capabilities(seat, kCapPointerAbsolute, kCapButton, kCapScroll, 0);
        } else if (name == QLatin1String("EI_EVENT_DEVICE_ADDED")) {
            m_device = lib.event_get_device(event);
            QStringList caps;
            if (lib.device_has_capability && m_device) {
                auto *device = static_cast<ei_device *>(m_device);
                if (lib.device_has_capability(device, kCapPointerAbsolute)) {
                    caps << QStringLiteral("pointer_absolute");
                }
                if (lib.device_has_capability(device, kCapButton)) {
                    caps << QStringLiteral("button");
                }
                if (lib.device_has_capability(device, kCapScroll)) {
                    caps << QStringLiteral("scroll");
                }
            }
            emitLog(QStringLiteral("[input] portal: DEVICE_ADDED 能力=[%1]")
                        .arg(caps.join(QStringLiteral(", "))));
            if (m_device) {
                m_deviceCaps = caps;
            }
        } else if (name == QLatin1String("EI_EVENT_DEVICE_RESUMED")) {
            m_resumedSeen = true;
            m_resumedTicks = 0;
        } else if (name == QLatin1String("EI_EVENT_DEVICE_PAUSED")) {
            m_emulating = false;
            m_resumedSeen = false;
            emitLog(QStringLiteral("[input] portal: DEVICE_PAUSED（等待 RESUMED 后重新开始模拟）"));
        } else if (name == QLatin1String("EI_EVENT_DISCONNECT")) {
            fail(QStringLiteral("EIS 连接被合成器断开（EI_EVENT_DISCONNECT）"));
            lib.event_unref(event);
            return;
        }
        lib.event_unref(event);
    }

    if (m_device && m_resumedSeen && !m_emulating) {
        // 坑 #2：RESUMED 必须先被派发，再 start_emulating；这里再多给两拍保险。
        if (++m_resumedTicks >= 3) {
            const int rc = lib.device_start_emulating(static_cast<ei_device *>(m_device), ++m_seq);
            m_emulating = true;
            emitLog(QStringLiteral("[input] portal: ei_device_start_emulating(seq=%1) -> %2")
                        .arg(m_seq)
                        .arg(rc));
            m_handshakeTimer->stop();
            m_dispatchTimer->start();
            stopTimeout();
            setState(State::Active);
            emit started();
        }
    }
}

void PortalInput::releaseLibei()
{
    EiApi &lib = api();
    if (m_ei && lib.loaded) {
        if (m_device && m_emulating && lib.device_stop_emulating) {
            lib.device_stop_emulating(static_cast<ei_device *>(m_device));
            m_emulating = false;
        }
        lib.ei_unref(static_cast<ei *>(m_ei));
    }
    m_ei = nullptr;
    m_device = nullptr;
    m_emulating = false;
    m_resumedSeen = false;
}

bool PortalInput::moveTo(double logicalX, double logicalY)
{
    EiApi &lib = api();
    if (m_state != State::Active || !m_ei || !m_device || !m_emulating || !lib.loaded) {
        return false;
    }
    const int rc = lib.device_pointer_motion_absolute(static_cast<ei_device *>(m_device), logicalX,
                                                     logicalY);
    lib.device_frame(static_cast<ei_device *>(m_device), lib.now(static_cast<ei *>(m_ei)));
    return rc == 0;
}

bool PortalInput::moveToPhysical(double physicalX, double physicalY)
{
    const QPointF logical = ws::input::physicalToLogical(QPointF(physicalX, physicalY), m_scale);
    return moveTo(logical.x(), logical.y());
}

bool PortalInput::button(int linuxButton, bool pressed)
{
    EiApi &lib = api();
    if (m_state != State::Active || !m_ei || !m_device || !lib.device_button_button) {
        return false;
    }
    const int rc = lib.device_button_button(static_cast<ei_device *>(m_device),
                                           unsigned(linuxButton), pressed ? 1 : 0);
    lib.device_frame(static_cast<ei_device *>(m_device), lib.now(static_cast<ei *>(m_ei)));
    return rc == 0;
}

bool PortalInput::scrollDiscrete(int dx, int dy)
{
    EiApi &lib = api();
    if (m_state != State::Active || !m_ei || !m_device || !lib.device_scroll_discrete) {
        return false;
    }
    const int rc = lib.device_scroll_discrete(static_cast<ei_device *>(m_device), dx, dy);
    lib.device_frame(static_cast<ei_device *>(m_device), lib.now(static_cast<ei *>(m_ei)));
    return rc == 0;
}

bool PortalInput::portalAvailable(QString *detail)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        if (detail) {
            *detail = QStringLiteral("无法连接 D-Bus 会话总线");
        }
        return false;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
        QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"));
    const QDBusMessage reply = bus.call(call, QDBus::Block, 5000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        if (detail) {
            *detail = QStringLiteral("org.freedesktop.portal.Desktop 不可达：%1")
                          .arg(reply.errorMessage());
        }
        return false;
    }
    const QString xml = reply.arguments().value(0).toString();
    const bool hasInterface = xml.contains(QLatin1String(kPortalRemoteDesktop));
    const bool hasEis = xml.contains(QLatin1String("ConnectToEIS"));
    if (detail) {
        *detail = QStringLiteral("RemoteDesktop 接口=%1 ConnectToEIS=%2")
                      .arg(hasInterface ? QStringLiteral("有") : QStringLiteral("无"),
                           hasEis ? QStringLiteral("有") : QStringLiteral("无（portal 版本过旧）"));
    }
    return hasInterface && hasEis;
}
