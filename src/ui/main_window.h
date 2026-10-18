#pragma once

#include "core/settings/settings.h"
#include "effect_catalog.h"

#include <QMainWindow>
#include <QString>

class QCloseEvent;
class QListWidget;
class QMenu;
class QStackedWidget;
class QSystemTrayIcon;
class QTimer;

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

    void startScaling(unsigned long windowId);
    //! --tray：即使配置关闭托盘也强制驻留。
    void setTrayForced(bool forced);
    void showMainWindow();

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
    QTimer* m_saveTimer = nullptr;
    QTimer* m_foregroundPoll = nullptr;

    bool m_trayForced = false;
    bool m_quitting = false;
    bool m_restoreAfterScale = false;
    unsigned long m_lastForeground = 0;
};

} // namespace ws::ui
