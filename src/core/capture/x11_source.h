#pragma once

#include <QImage>
#include <QRect>
#include <QSize>
#include <QString>

#include <memory>

//! 若 XAUTHORITY 未设置且在 /run/user/<uid> 下存在 xauth_* 文件，则写入环境。
//! （KWin/Wayland 会话常见：DISPLAY 可用但 Xauthority 路径不在环境里。）
void ensureXAuthority();

//! XDamage 门控的 X11 捕获源（XComposite + MIT-SHM）。
//!
//! 语义：只有目标窗产生 damage 时才 XShmGetImage；其余时刻 pollFrame() 返回 false，
//! 宿主复用上一帧纹理。XDamage 扩展缺失（或未链接 libXdamage）时自动回退为定时抓取，
//! 行为等价于 P0（每 fallbackIntervalMs 抓一帧）。
class X11Source {
public:
    struct Stats {
        quint64 polls = 0;        //!< pollFrame 调用次数
        quint64 captures = 0;     //!< 实际 XShmGetImage 成功次数
        quint64 damageEvents = 0; //!< 收到的 DamageNotify 数
        int rebuilds = 0;         //!< pixmap/SHM 重建次数（首次 + 尺寸变化）
        bool damage = false;      //!< 是否处于 damage 门控模式
        QString mode;             //!< "damage" / "timer"
    };

    X11Source();
    ~X11Source();

    X11Source(const X11Source&) = delete;
    X11Source& operator=(const X11Source&) = delete;

    //! 打开 display 并探测扩展；displayName 为空时用 $DISPLAY。
    bool open(const char* displayName = nullptr);
    void close();

    //! 设置目标窗：Composite 重定向 + NameWindowPixmap + SHM + DamageCreate。
    bool setTarget(unsigned long windowId);
    void releaseTarget();
    unsigned long targetId() const;

    //! Display* 的裸句柄（崩溃兜底路径使用）。
    unsigned long displayHandle() const;

    void setDamageEnabled(bool on);
    void setFallbackIntervalMs(int ms);

    //! 有新帧时写入 out（QImage::Format_RGB32）并返回 true；无新帧返回 false。
    bool pollFrame(QImage* out);

    bool isTargetAlive();
    QRect targetRect() const;
    QSize sourceSize() const;

    Stats stats() const;
    QString lastError() const;
    QString modeName() const;

    //! 崩溃路径 best-effort：撤 _NET_WM_STATE_BELOW、销毁 damage、detach SHM、关闭连接。
    void emergencyRestore();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
