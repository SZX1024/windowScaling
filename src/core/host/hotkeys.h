#pragma once

#include <QElapsedTimer>
#include <QObject>

struct _XDisplay;

//! 【已废弃，宿主切到 Shortcuts 后即可删除】
//! F2/F3 的 root 级 XGrabKey（独立 Display 连接，与 Injector 的 Esc/F1 互不干扰）。
//!
//! GAP-006 起热键由 `src/core/host/shortcuts.h` 的 ws::Shortcuts 统一负责：可配置组合键、
//! 冲突检测（BadAccess）、NumLock/CapsLock 变体、QSocketNotifier 真正消费事件队列。
//! 本类保留只为 host_session.cpp 仍引用它的 open/close/lastError/drain 与 modeCycled/
//! scalingToggled 信号不被打断；功能已被 Shortcuts 覆盖，不再演进。
//! 注意：这里用 AnyModifier 抢 F2/F3，会让「F2 加任意修饰键」在 Shortcuts 里被判为已被占用，
//! 迁移时应改用 Shortcuts 注册这两个键。
class Hotkeys : public QObject {
    Q_OBJECT
public:
    explicit Hotkeys(QObject* parent = nullptr);
    ~Hotkeys() override;

    bool open();
    void close();

    int fd() const;
    bool grabbed() const { return m_grabbed; }
    int lastError() const { return m_error; }

public slots:
    void drain();

signals:
    void modeCycled();     //!< F2
    void scalingToggled(); //!< F3

private:
    _XDisplay* m_dpy = nullptr;
    unsigned long m_root = 0;
    unsigned char m_f2 = 0;
    unsigned char m_f3 = 0;
    bool m_grabbed = false;
    int m_error = 0;
    QElapsedTimer m_guard;
};
