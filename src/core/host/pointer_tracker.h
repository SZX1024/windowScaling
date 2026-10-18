#pragma once

//! 虚拟光标：XInput2 原始事件（XI_RawMotion）累积 + 屏幕夹取 + 工具栏热区判定。
//!
//! 为什么用 raw 事件：原始事件不经过窗口路由，缩放窗把输入区域置空（物理事件穿到游戏）
//! 之后仍然收得到，而且不受 Qt 事件合并影响（BUG-002 的 15Hz 就是合成路径的合并导致的）。
//!
//! 自己开一条 X Display 连接：与 Qt 的事件循环、Injector 的连接互不干扰。
//! 不依赖 QWidget：applyDelta/hotZone 是纯逻辑，可离线单测（--input-selftest）。

#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSize>

struct _XDisplay;

class PortalInput;

class PointerTracker : public QObject {
    Q_OBJECT
public:
    //! 虚拟光标当前所在区域：游戏区 -> 物理事件穿透给游戏；工具栏 -> 输入区域收回工具栏。
    enum class Zone { Game, Toolbar };

    explicit PointerTracker(QObject *parent = nullptr);
    ~PointerTracker() override;

    //! 打开独立 X 连接并注册 XI2 原始事件（root 上的 XIAllMasterDevices）。
    bool open(QString *error);
    void close();
    bool isOpen() const { return m_dpy != nullptr; }
    //! 供 QSocketNotifier 使用（X 连接 fd）。
    int fd() const;

    void setScreenSize(const QSize &physical);
    QSize screenSize() const { return m_screen; }

    QPointF position() const { return m_pos; }
    //! 直接把虚拟光标放到某个屏幕物理坐标（夹取 + 重新判定热区，不发 moved）。
    void setPosition(const QPointF &physical);

    //! 工具栏热区（屏幕物理坐标）。enabled=false 表示当前没有可见工具栏。
    void setHotZone(const QRectF &screenRect, bool enabled);
    bool hotZoneEnabled() const { return m_hotZoneEnabled; }
    Zone zone() const { return m_zone; }

    //! 把一段 raw delta 累积进虚拟坐标并夹在屏幕内（返回新坐标）。离线单测直接调这个。
    QPointF applyDelta(const QPointF &delta);
    //! 把 drain() 累积的 delta 应用一次（每帧/每定时器调用，合并高频事件）。
    QPointF flush();
    bool hasPending() const { return m_pending.x() != 0.0 || m_pending.y() != 0.0; }

    //! 处理 X 队列里的事件，把 raw delta 累积到 m_pending；返回处理的原始事件数。
    int drain();

    //! 当前 X 侧指针位置（物理像素）；失败返回 (-1,-1)。
    QPointF queryPointer() const;

    //! 指定 X 窗口在根窗口坐标系里的物理像素矩形（overlay 输入层坐标基准）。
    //! 直接问 X，避免 Qt 逻辑坐标 / devicePixelRatio 的二次换算误差。
    QRect windowGeometry(unsigned long winId) const;

    //! 用 EIS 注入两个已知逻辑点、读 XQueryPointer 落点，在候选集合里选残差最小者
    //! （候选集合见 ws::input::scaleCandidates：dpr / 1.0 / 1.25 / 1.5 / 2.0 / 物理宽/逻辑宽）。
    //! 返回 0 表示所有候选都超出容差（调用方必须告警 + 在 HUD 标注，不可静默当 1.0）。
    //! candidateCount 回填参与比较的候选数量。
    //! 要求 portal 已 Active 且指针当时位于 Xwayland 表面内（全屏覆盖窗）。
    double calibrateScale(PortalInput *portal, double *residual = nullptr,
                          int *candidateCount = nullptr);

signals:
    void moved(const QPointF &screenPhysical);
    void zoneChanged(Zone zone);

private:
    Zone zoneFor(const QPointF &pos) const;
    void updateZone();
    //! 注入后等指针停稳：ei_dispatch + XSync + 2~5ms 轮询，最多 timeoutMs（标定不是"读一次"）。
    bool pumpUntilPointerSettled(PortalInput *portal, int timeoutMs);

    _XDisplay *m_dpy = nullptr;
    unsigned long m_root = 0;
    int m_xiOpcode = 0;

    QSize m_screen;
    QPointF m_pos;
    QPointF m_pending;
    QRectF m_hotZone;
    bool m_hotZoneEnabled = false;
    Zone m_zone = Zone::Game;
    int m_rawEvents = 0;
};
