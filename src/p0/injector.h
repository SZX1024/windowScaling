#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QRect>

struct _XDisplay;

class Injector : public QObject {
    Q_OBJECT
public:
    explicit Injector(QObject *parent = nullptr);
    ~Injector() override;

    bool open();
    void close();
    int fd() const;
    bool grabKeys();
    int takeError();
    void drain();

    void setTarget(unsigned long winId, const QRect &gameRect);
    QRect gameRect() const { return m_gameRect; }
    void pressBelow();
    void releaseBelow();
    void focusGame();
    void restackAbove(unsigned long overlayWinId);

    void motion(const QPoint &gameLocal, unsigned int buttonState);
    void button(int button, bool pressed, const QPoint &gameLocal, unsigned int buttonState);
    void wheel(int notches, bool up, const QPoint &gameLocal, unsigned int buttonState);

    // ---- GAP-007 触控 ----
    // 单点触控：与鼠标左键共用同一个 XSendEvent 通道（Xwayland 下唯一可用的注入方式），
    // 触点按下 = Button1 按下，抬起 = Button1 抬起，滑动 = 带 Button1Mask 的 MotionNotify。
    // **限制：不支持多点**（第二根手指仍沿用第一根的状态，不做独立 id/pointer 语义）；
    // 也不模拟 XI2 TouchBegin/Update/End（Wine/galgame 走核心按钮事件即可）。
    //! 关闭时若触点仍按下，会先补发一次 ButtonRelease，避免游戏侧残留「按住左键」。
    void enableTouch(bool on);
    bool touchEnabled() const { return m_touchEnabled; }
    bool touchActive() const { return m_touchActive; }
    void touchDown(const QPoint &gameLocal);
    void touchMotion(const QPoint &gameLocal);
    void touchUp(const QPoint &gameLocal);

    struct Stats {
        int motion = 0;
        int press = 0;
        int release = 0;
        int wheel = 0;
        int dropped = 0;   // XSendEvent 返回 0：没有客户端在该窗口上选择对应事件掩码
        int redirected = 0; // 顶层不可达，改投到更深的子窗口后成功
        int touchDown = 0;
        int touchMotion = 0;
        int touchUp = 0;
        int touchSkipped = 0; // 触控关闭 / 未按下时的 motion、重复按下等被丢弃
    };
    Stats stats() const { return m_stats; }
    void resetStats() { m_stats = Stats{}; }

    //! 离线自检（WSCALING_TOUCH_SELFTEST=1 或 --touch-selftest）：自建接收窗口，
    //! 验证 touchDown/Motion/Up 生成 ButtonPress/Motion/ButtonRelease 且 state 位正确。
    //! 返回失败项数（0 = 全通过），结果打印到 stdout。需要 DISPLAY。
    static int selfTestTouch();

signals:
    void escPressed();
    void hudToggleRequested();

private:
    void sendState(long action);
    bool deliverEvent(void* xEventPtr, long mask, const QPoint& gameLocal, bool isButton);
    static unsigned int maskOf(int button);

    Stats m_stats;

    // 服务器时间基准：X 事件 time 字段恒为 0 时，部分 UI 框架会把点击判为无效/同时刻
    unsigned long m_timeBase = 0;
    qint64 m_timeBaseNs = 0;
    unsigned long nowMs() const;

    _XDisplay *m_dpy = nullptr;
    bool m_inDrain = false; //!< drain() 重入守卫：信号里可能被嵌套调进来（Esc -> quit -> stop）
    unsigned long m_root = 0;
    unsigned long m_target = 0;
    unsigned long m_cachedChild = 0;
    QRect m_cachedChildRect;
    QRect m_gameRect;
    unsigned long m_netWmState = 0;
    unsigned long m_belowAtom = 0;
    bool m_belowActive = false;
    unsigned char m_escKey = 0;
    unsigned char m_f1Key = 0;
    QElapsedTimer m_keyGuard;

    bool m_touchEnabled = true;
    bool m_touchActive = false;
    unsigned int m_touchState = 0;
    QPoint m_touchLast;
};
