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

    struct Stats {
        int motion = 0;
        int press = 0;
        int release = 0;
        int wheel = 0;
        int dropped = 0;   // XSendEvent 返回 0：没有客户端在该窗口上选择对应事件掩码
        int redirected = 0; // 顶层不可达，改投到更深的子窗口后成功
    };
    Stats stats() const { return m_stats; }
    void resetStats() { m_stats = Stats{}; }

signals:
    void escPressed();
    void hudToggleRequested();

private:
    void sendState(long action);
    static unsigned int maskOf(int button);

    Stats m_stats;

    _XDisplay *m_dpy = nullptr;
    unsigned long m_root = 0;
    unsigned long m_target = 0;
    QRect m_gameRect;
    unsigned long m_netWmState = 0;
    unsigned long m_belowAtom = 0;
    bool m_belowActive = false;
    unsigned char m_escKey = 0;
    unsigned char m_f1Key = 0;
    QElapsedTimer m_keyGuard;
};
