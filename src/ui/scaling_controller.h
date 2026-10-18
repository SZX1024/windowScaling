#pragma once

#include "core/settings/settings.h"

#include <QObject>
#include <QString>

#include <memory>

class HostSession;
class QTimer;

namespace ws::ui {

//! 一次放大会话：按当前配置档的效果链驱动 HostSession，Esc 只结束会话、不退出进程。
class ScalingController : public QObject {
    Q_OBJECT
public:
    explicit ScalingController(QObject* parent = nullptr);
    ~ScalingController() override;

    //! windowId == 0 时自动挑前台/最大可用窗口。
    bool start(const ws::settings::AppSettings& settings, unsigned long windowId, QString* error);
    void stop();
    bool running() const { return m_session != nullptr; }
    unsigned long target() const { return m_target; }
    QString rendererName() const { return m_renderer; }

signals:
    void started();
    void stopped();

private:
    void tick();

    std::unique_ptr<HostSession> m_session;
    QTimer* m_frameTimer = nullptr;
    unsigned long m_target = 0;
    QString m_renderer;
};

} // namespace ws::ui
