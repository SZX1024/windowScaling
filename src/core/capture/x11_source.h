#pragma once

#include <QImage>
#include <QMargins>
#include <QPoint>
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
    enum class DuplicateFrameMode { Dynamic, AlwaysCheck, Never };

    static QString duplicateFrameModeName(DuplicateFrameMode mode);
    static DuplicateFrameMode duplicateFrameModeFromName(const QString& name);

    struct Stats {
        quint64 polls = 0;             //!< pollFrame 调用次数
        quint64 captures = 0;          //!< 实际 XShmGetImage 成功次数
        quint64 damageEvents = 0;      //!< 收到的 DamageNotify 数
        quint64 duplicatesSkipped = 0; //!< AlwaysCheck 模式下跳过的重复帧次数
        int rebuilds = 0;              //!< pixmap/SHM 重建次数（首次 + 尺寸变化）
        bool damage = false;           //!< 是否处于 damage 门控模式
        QString mode;                  //!< "damage" / "timer"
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
    void setDuplicateFrameMode(DuplicateFrameMode mode);
    DuplicateFrameMode duplicateFrameMode() const;
    //! 是否尝试捕获带 WM 标题栏的外框窗口（必须在 setTarget 前设置；CSD/XWayland 无父框时退回目标窗）。
    void setCaptureTitleBar(bool on);
    bool captureTitleBar() const;
    //! 当捕获外框窗口时，源客户区左上角相对捕获帧左上角的偏移；未偏移时为 (0,0)。
    QPoint clientOffset() const;

    //! GAP-003：源窗口子矩形抓取（左/上/右/下，单位像素，窗口客户区坐标）。
    //! 裁剪后帧尺寸 = 窗口尺寸 - 四边；四边之和超过窗口时自动夹到至少 1px。
    //! 实现方式：仍然 XShmGetImage 抓整帧，再把子矩形拷进 out。理由见 .cpp 里的注释
    //! （pixmap/SHM 始终是整窗尺寸，窗口尺寸变化与裁剪变化互不干扰，不会出现 BadMatch）。
    //! 改变裁剪会走一次既有重建路径（重命名 pixmap + 重建 SHM），并计入 stats.rebuilds。
    void setCropMargins(const QMargins& margins);
    QMargins cropMargins() const;
    //! 裁剪后的帧尺寸；还没有帧时返回空。
    QSize croppedSize() const;
    //! 窗口（未裁剪）尺寸；还没有帧时返回空。
    QSize windowSize() const;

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
