#pragma once

#include "core/settings/settings.h"
#include "effect_catalog.h"

#include <QMainWindow>
#include <QString>
#include <QStringList>

class QCloseEvent;
class QListWidget;
class QMenu;
class QStackedWidget;
class QSystemTrayIcon;
class QTimer;

namespace ws {
class Shortcuts;
class DBusService;
}

namespace ws::ui {

class AboutPage;
class HomePage;
class ProfilePage;
class ScalingController;
class ScalingModesPage;
class SettingsPage;

//! 主窗口：左侧导航 + 右侧页面栈 + 托盘 + 放大会话。
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void selectPage(int index);
    int pageCount() const;
    QString loadWarning() const { return m_loadWarning; }

    void startScaling(unsigned long windowId, const QString& modeOverride = QString(),
                      int windowedOverride = -1);
    bool stopScaling();
    bool toggleWindowed();
    bool takeScreenshotNow();
    QStringList takePassScreenshotsNow(const QString& outputDir = QString());
    bool setScalingModeByName(const QString& modeName);
    QString statusJson() const;
    QStringList modeNames() const;
    //! --tray：即使配置关闭托盘也强制驻留。
    void setTrayForced(bool forced);
    void showMainWindow();
    void updateAutoScaleTimer();

    ws::settings::AppSettings& settings() { return m_settings; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildUi();
    void rebuildPages();
    void createTray();
    void updateTrayVisibility();
    void scheduleSave();
    void saveNow();
    void onScaleStarted();
    void onScaleStopped();
    void pollForeground();
    //! GAP-006：非放大期间的全局热键（Ctrl+Alt+M 开始放大等）。
    void applyIdleShortcuts();
    void releaseIdleShortcuts();
    //! 可见提示：状态栏 + 托盘气泡（放大中主窗口是隐藏的，气泡是唯一可见通道）。
    void notify(const QString& text, bool warning);
    void reportShortcutFailure(const QString& name, const QString& combo, const QString& reason);

    ws::settings::AppSettings m_settings;
    EffectCatalog m_catalog;
    QString m_loadWarning;

    QListWidget* m_nav = nullptr;
    QStackedWidget* m_stack = nullptr;
    HomePage* m_home = nullptr;
    ScalingModesPage* m_modes = nullptr;
    ProfilePage* m_profiles = nullptr;
    SettingsPage* m_settingsPage = nullptr;
    AboutPage* m_about = nullptr;

    QSystemTrayIcon* m_tray = nullptr;
    QMenu* m_trayMenu = nullptr;
    ScalingController* m_controller = nullptr;
    ws::Shortcuts* m_idleShortcuts = nullptr;
    ws::DBusService* m_dbus = nullptr;
    QTimer* m_saveTimer = nullptr;
    QTimer* m_foregroundPoll = nullptr;
    //! 同一批热键注册失败聚合成一条提示（避免一次启动弹四个托盘气泡）。
    QStringList m_pendingShortcutFailures;
    bool m_shortcutNoticePending = false;

    bool m_trayForced = false;
    bool m_quitting = false;
    bool m_restoreAfterScale = false;
    unsigned long m_lastForeground = 0;
};

} // namespace ws::ui
