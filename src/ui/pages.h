#pragma once

#include "effect_catalog.h"

#include "core/settings/settings.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace ws::ui {

class PageFrame;

//! 主页：缩放入口 + 激活快捷键 + 工具栏快捷键 + 高级。
class HomePage : public QWidget {
    Q_OBJECT
public:
    explicit HomePage(ws::settings::AppSettings* settings, QWidget* parent = nullptr);

    void refreshWindows();
    void reloadModes();
    unsigned long selectedWindow() const;
    QString selectedMode() const;

signals:
    void settingsChanged();
    void modeSelected(const QString& modeName);
    void scaleRequested(unsigned long windowId, const QString& modeName);
    void stopRequested();
    void autoScaleChanged(bool enabled);

private:
    int targetProfileIndex() const;
    void syncModeFromWindow();
    void startCountdown();
    void tickCountdown();

    ws::settings::AppSettings* m_settings = nullptr;
    QComboBox* m_windowCombo = nullptr;
    QComboBox* m_modeCombo = nullptr;
    QSpinBox* m_timerSpin = nullptr;
    QPushButton* m_timerButton = nullptr;
    QLabel* m_timerLabel = nullptr;
    QTimer* m_countdown = nullptr;
    int m_remaining = 0;
};

//! 缩放模式：左侧模式列表 + 右侧效果链。
class ScalingModesPage : public QWidget {
    Q_OBJECT
public:
    ScalingModesPage(ws::settings::AppSettings* settings, const EffectCatalog* catalog,
                     QWidget* parent = nullptr);

    void reload();

signals:
    void settingsChanged();

private:
    void reloadModes(int keepRow = -1);
    void rebuildEffects();
    void addEffectFromMenu();
    void editScale(int effectIndex);
    void editParams(int effectIndex);
    void moveEffect(int effectIndex, int delta);
    void removeEffect(int effectIndex);
    void createMode();
    void renameMode();
    void deleteMode();
    void restoreBuiltinModes();
    void setAsDefaultMode();
    void exportModes();
    void importModes();

    ws::settings::AppSettings* m_settings = nullptr;
    const EffectCatalog* m_catalog = nullptr;
    QListWidget* m_modes = nullptr;
    QWidget* m_effectHost = nullptr;
    QVBoxLayout* m_effectLayout = nullptr;
    QLabel* m_summary = nullptr;
};

//! 配置档：选择 + 常规/源窗口/性能/匹配规则。
class ProfilePage : public QWidget {
    Q_OBJECT
public:
    ProfilePage(ws::settings::AppSettings* settings, QWidget* parent = nullptr);

    void reload();

signals:
    void settingsChanged();

private:
    void rebuildFields();
    void reloadProfiles(int keepRow = -1);
    void createProfile();
    void deleteProfile();

    ws::settings::AppSettings* m_settings = nullptr;
    QComboBox* m_profiles = nullptr;
    QWidget* m_fieldHost = nullptr;
    QVBoxLayout* m_fieldLayout = nullptr;
};

//! 设置：语言 / 主题 / 托盘 / 配置目录。
class SettingsPage : public QWidget {
    Q_OBJECT
public:
    explicit SettingsPage(ws::settings::AppSettings* settings, QWidget* parent = nullptr);

signals:
    void settingsChanged();
    void languageChanged();
    void themeChanged();

private:
    ws::settings::AppSettings* m_settings = nullptr;
};

//! 关于：版本 / GL 渲染器 / 捕获方式 / 效果数量 / 效果目录。
class AboutPage : public QWidget {
    Q_OBJECT
public:
    explicit AboutPage(const EffectCatalog* catalog, QWidget* parent = nullptr);

    void setRenderer(const QString& renderer);

private:
    QLabel* m_renderer = nullptr;
};

//! 查询当前 GL 渲染器（离屏上下文；失败返回空）。
QString queryGlRenderer();

} // namespace ws::ui
