#pragma once

//! GAP-006 全局热键：真正的 XGrabKey 注册 + 冲突检测 + 事件消费。
//! 旧实现的致命问题（docs/KNOWN-ISSUES.md GAP-006）：抓在另一个 Display 连接上却无人
//! XNextEvent，事件永远读不出来。本类在**自己的 Display 连接**上抓根窗口，并用
//! QSocketNotifier(ConnectionNumber(dpy)) + XNextEvent 真正消费事件队列。

#include "settings.h" //!< ws::settings::Shortcuts（四个组合键字符串）

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class QSocketNotifier;
struct _XDisplay;

namespace ws {

//! 解析后的组合键（modifiers 只含基础修饰位，锁键变体在注册时展开）。
struct KeyCombo {
    unsigned int modifiers = 0;
    unsigned char keycode = 0;
    bool valid() const { return keycode != 0; }
};

struct ComboParseResult {
    KeyCombo combo;
    QString error; //!< 空 = 解析成功
    bool ok() const { return error.isEmpty(); }
};

//! 一条注册结果（ok() == false 时 error 说明原因，如「该热键已被占用」）。
struct ShortcutRegistration {
    QString name;  //!< scaleFullscreen | scaleWindowed | toggleToolbar | screenshot
    QString combo; //!< 归一化后的组合键文本
    unsigned int modifiers = 0;
    unsigned char keycode = 0;
    QString error;
    bool ok() const { return error.isEmpty(); }
};

class Shortcuts : public QObject {
    Q_OBJECT
public:
    explicit Shortcuts(QObject* parent = nullptr);
    ~Shortcuts() override;

    //! 打开自己的 X 连接并装好 QSocketNotifier。apply() 会自动调用。
    bool open();
    void close();
    bool isOpen() const { return m_dpy != nullptr; }
    int fd() const;

    //! 重新注册全部热键（先全部 XUngrabKey 再抓）。返回 false 表示至少一条失败。
    //! 失败原因同时写入 warnings，并通过 registrationFailed 逐个发出。
    bool apply(const settings::Shortcuts& shortcuts, QStringList* warnings = nullptr);

    QVector<ShortcutRegistration> registrations() const { return m_regs; }
    //! 仅失败项的可读描述。
    QStringList conflicts() const;

    //! 组合键解析：支持 Ctrl/Control、Alt、Shift、Super/Meta/Win、Mod4，大小写不敏感；
    //! 键名走 XStringToKeysym（F1..F12、Print、Space…）。dpy 为 null 时临时开一条连接。
    static ComboParseResult parse(const QString& text, _XDisplay* dpy = nullptr);

    //! 离线自检（WSCALING_SHORTCUT_SELFTEST=1 或 --shortcut-selftest）：解析、
    //! 注册成功、外部客户端抢占后的 BadAccess 冲突检测、重复组合键、重新注册释放。
    //! 返回失败项数（0 = 全通过）。需要 DISPLAY。
    static int selfTest();

    //! 自检接缝：按「从事件队列读到一条 KeyPress」的路径分发一次（不改 X 状态）。
    //! 用途：KWin/Wayland 会丢弃 XTest 合成按键，无法端到端验证时用它证明
    //! 「keycode + 修饰位（已剔除 NumLock/CapsLock）+ 自动重复过滤」的匹配逻辑。
    void handleKeyPressForTest(unsigned char keycode, unsigned int state);

signals:
    void scaleFullscreen();
    void scaleWindowed();
    void toggleToolbar();
    void takeScreenshot();
    void registrationFailed(const QString& name, const QString& combo, const QString& reason);

private slots:
    void readEvents();

private:
    void ungrabAll();
    void fire(const QString& name);
    void handleKeyPress(unsigned char keycode, unsigned int state);

    _XDisplay* m_dpy = nullptr;
    unsigned long m_root = 0;
    unsigned int m_lockMask = 0;
    QSocketNotifier* m_notifier = nullptr;
    QVector<ShortcutRegistration> m_regs;
    QHash<QString, QElapsedTimer> m_repeatGuard;
};

} // namespace ws
