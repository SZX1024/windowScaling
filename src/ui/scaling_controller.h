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
    bool start(const ws::settings::AppSettings& settings, unsigned long windowId, QString* error,
               const QString& modeOverride = QString(), int windowedOverride = -1);
    void stop();
    bool running() const { return m_session != nullptr; }
    bool isWindowed() const;
    //! GAP-006：放大中修改热键 -> 重新注册（返回失败项数）。
    int applyShortcuts(const ws::settings::Shortcuts& shortcuts);
    //! GAP-007：运行时开关触控映射。
    void setTouchEnabled(bool on);
    //! GAP-008：快捷键/工具栏截图（供托盘菜单等外部入口调用）。
    void takeScreenshot();
    QStringList takePassScreenshots(const QString& outputDir = QString());
    bool toggleWindowed();
    unsigned long target() const { return m_target; }
    QString rendererName() const { return m_renderer; }
    QString currentModeName() const { return m_modeName; }

signals:
    void started();
    void stopped();
    //! 热键注册失败（BadAccess 等）：主窗口必须可见地提示。
    void shortcutFailed(const QString& name, const QString& combo, const QString& reason);
    void screenshotSaved(const QString& path);
    void screenshotFailed(const QString& error);

private:
    void tick();

    std::unique_ptr<HostSession> m_session;
    QTimer* m_frameTimer = nullptr;
    unsigned long m_target = 0;
    QString m_renderer;
    QString m_modeName;
};

} // namespace ws::ui
