#include "main_window.h"

#include "core/host/dbus_service.h"
#include "core/host/shortcuts.h"
#include "core/host/state_guard.h"
#include "core/settings/profile_matcher.h"
#include "pages.h"
#include "scaling_controller.h"
#include "theme.h"
#include "ui_strings.h"
#include "widgets.h"

#include <QApplication>
#include <QCloseEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMenu>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QVBoxLayout>

#include <cstdio>

namespace ws::ui {
namespace {

const int kPageCount = 5;

QString navStyleSheet()
{
    return QStringLiteral(R"(
QListWidget {
    border: none;
    background: transparent;
    outline: none;
}
QListWidget::item {
    padding: 9px 10px;
    border-radius: 4px;
    margin: 2px 8px;
}
QListWidget::item:selected {
    background: palette(highlight);
    color: palette(highlighted-text);
}
QListWidget::item:hover:!selected {
    background: palette(alternate-base);
}
)");
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    m_catalog.rescan();

    QString error;
    ws::settings::LoadReport report;
    const bool loaded = ws::settings::loadSettings(&m_settings, &error, &report);
    if (!error.isEmpty()) {
        m_loadWarning = error;
        std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
    }
    if (!loaded) {
        m_settings = ws::settings::defaultSettings();
    }

    installAppFont();
    setLanguage(m_settings.language);
    applyTheme(qApp, m_settings.theme);
    // QApplication::setPalette 的 ApplicationPaletteChange 只在事件循环里分发，
    // --ui-smoke 不进事件循环，因此在建页面前把调色板直接按到主窗口上。
    setPalette(QApplication::palette());
    QCoreApplication::processEvents();

    setWindowTitle(QStringLiteral("windowScaling"));
    resize(980, 690);
    setMinimumSize(760, 520);

    m_controller = new ScalingController(this);
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(500);
    connect(m_saveTimer, &QTimer::timeout, this, &MainWindow::saveNow);

    connect(m_controller, &ScalingController::started, this, &MainWindow::onScaleStarted);
    connect(m_controller, &ScalingController::stopped, this, &MainWindow::onScaleStopped);
    connect(m_controller, &ScalingController::shortcutFailed, this,
            [this](const QString& name, const QString& combo, const QString& reason) {
                reportShortcutFailure(name, combo, reason);
            });
    connect(m_controller, &ScalingController::screenshotSaved, this, [this](const QString& path) {
        if (m_dbus) {
            m_dbus->notifyScreenshotSaved(path);
        }
        notify(QStringLiteral("截图已保存：%1").arg(path), false);
    });
    connect(m_controller, &ScalingController::screenshotFailed, this,
            [this](const QString& error) { notify(QStringLiteral("截图失败：%1").arg(error), true); });

    buildUi();
    createTray();

    // GAP-006：非放大期间也要有全局热键（Ctrl+Alt+M 开始全屏放大 / Ctrl+Alt+W 窗口化放大）。
    m_idleShortcuts = new ws::Shortcuts(this);
    connect(m_idleShortcuts, &ws::Shortcuts::registrationFailed, this,
            &MainWindow::reportShortcutFailure);
    connect(m_idleShortcuts, &ws::Shortcuts::scaleFullscreen, this,
            [this] { startScaling(0, QString(), 0); });
    connect(m_idleShortcuts, &ws::Shortcuts::scaleWindowed, this,
            [this] { startScaling(0, QString(), 1); });
    applyIdleShortcuts();

    // 预设迁移：旧配置已备份并换成内置社区预设（loadSettings 内完成）。
    if (!report.backupPath.isEmpty()) {
        notify(QStringLiteral("缩放模式已按内置社区预设替换为 %1 条；原配置备份为 %2")
                   .arg(report.modeNames.size())
                   .arg(QFileInfo(report.backupPath).fileName()),
               false);
    }

    // DEBT-001：上次异常退出的残留状态提示（main.cpp 已同时写到 stderr）。
    const QString staleNotice = ws::staleStateNotice();
    if (!staleNotice.isEmpty()) {
        notify(staleNotice, true);
    }

    updateAutoScaleTimer();

    m_dbus = new ws::DBusService(this);
    ws::DBusService::Handlers handlers;
    handlers.status = [this]() { return statusJson(); };
    handlers.scaleWindow = [this](qulonglong windowId, const QString& mode, bool windowed) {
        startScaling(static_cast<unsigned long>(windowId), mode, windowed ? 1 : 0);
        return m_controller && m_controller->running();
    };
    handlers.stop = [this]() { return stopScaling(); };
    handlers.toggleWindowed = [this]() { return toggleWindowed(); };
    handlers.takeScreenshot = [this]() { return takeScreenshotNow(); };
    handlers.takePassScreenshots = [this]() { return takePassScreenshotsNow(); };
    handlers.showMainWindow = [this]() { showMainWindow(); };
    handlers.listModes = [this]() { return modeNames(); };
    handlers.setScalingMode = [this](const QString& modeName) {
        return setScalingModeByName(modeName);
    };
    m_dbus->setHandlers(std::move(handlers));
    m_dbus->registerService();
}

MainWindow::~MainWindow()
{
    if (m_controller) {
        m_controller->stop();
    }
}

void MainWindow::buildUi()
{
    auto* central = new QWidget(this);
    auto* layout = new QHBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_nav = new QListWidget(central);
    m_nav->setFixedWidth(196);
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setStyleSheet(navStyleSheet());
    m_nav->setIconSize(QSize(16, 16));
    layout->addWidget(m_nav);

    auto* separator = new QFrame(central);
    separator->setFrameShape(QFrame::VLine);
    separator->setFrameShadow(QFrame::Plain);
    layout->addWidget(separator);

    m_stack = new QStackedWidget(central);
    layout->addWidget(m_stack, 1);

    setCentralWidget(central);
    statusBar()->setSizeGripEnabled(false);

    rebuildPages();

    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= m_stack->count()) {
            return;
        }
        m_stack->setCurrentIndex(row);
        if (row == 0 && m_home) {
            m_home->refreshWindows();
            m_home->reloadModes();
        }
    });
}

void MainWindow::rebuildPages()
{
    const int current = m_nav->currentRow();

    m_nav->blockSignals(true);
    m_nav->clear();

    while (m_stack->count() > 0) {
        QWidget* page = m_stack->widget(0);
        m_stack->removeWidget(page);
        page->hide();
        page->deleteLater();
    }
    m_home = nullptr;
    m_modes = nullptr;
    m_profiles = nullptr;
    m_settingsPage = nullptr;
    m_about = nullptr;

    m_home = new HomePage(&m_settings, m_stack);
    m_modes = new ScalingModesPage(&m_settings, &m_catalog, m_stack);
    m_profiles = new ProfilePage(&m_settings, m_stack);
    m_settingsPage = new SettingsPage(&m_settings, m_stack);
    m_about = new AboutPage(&m_catalog, m_stack);

    QWidget* pages[kPageCount] = {m_home, m_modes, m_profiles, m_settingsPage, m_about};
    for (QWidget* page : pages) {
        m_stack->addWidget(page);
    }

    const QStyle* style = this->style();
    m_nav->addItem(new QListWidgetItem(style->standardIcon(QStyle::SP_DesktopIcon),
                                       text("nav.home")));
    m_nav->addItem(new QListWidgetItem(style->standardIcon(QStyle::SP_FileDialogDetailedView),
                                       text("nav.modes")));
    m_nav->addItem(
        new QListWidgetItem(style->standardIcon(QStyle::SP_DirIcon), text("nav.profiles")));
    m_nav->addItem(new QListWidgetItem(style->standardIcon(QStyle::SP_FileDialogListView),
                                       text("nav.settings")));
    m_nav->addItem(new QListWidgetItem(style->standardIcon(QStyle::SP_MessageBoxInformation),
                                       text("nav.about")));
    m_nav->blockSignals(false);

    connect(m_home, &HomePage::settingsChanged, this, [this] {
        // GAP-006：放大中改热键要真正重新注册；空闲时刷新空闲态抓取。
        if (m_controller->running()) {
            m_controller->applyShortcuts(m_settings.shortcuts);
            m_controller->setTouchEnabled(m_settings.touchEnabled);
        } else {
            applyIdleShortcuts();
        }
        scheduleSave();
    });
    connect(m_home, &HomePage::scaleRequested, this,
            [this](unsigned long windowId, const QString& modeName) {
                startScaling(windowId, modeName);
            });
    connect(m_home, &HomePage::modeSelected, this, [this](const QString&) {
        if (m_profiles) {
            m_profiles->reload();
        }
        if (m_modes) {
            m_modes->reload();
        }
    });
    connect(m_home, &HomePage::autoScaleChanged, this, [this](bool) { updateAutoScaleTimer(); });
    connect(m_home, &HomePage::stopRequested, m_controller, &ScalingController::stop);
    connect(m_modes, &ScalingModesPage::settingsChanged, this, [this] {
        if (m_profiles) {
            m_profiles->reload();
        }
        if (m_home) {
            m_home->reloadModes();
        }
        scheduleSave();
    });
    connect(m_profiles, &ProfilePage::settingsChanged, this, [this] {
        if (m_home) {
            m_home->reloadModes();
        }
        if (m_modes) {
            m_modes->reload();
        }
        scheduleSave();
    });
    connect(m_settingsPage, &SettingsPage::settingsChanged, this, [this] {
        updateTrayVisibility();
        scheduleSave();
    });
    connect(m_settingsPage, &SettingsPage::languageChanged, this, [this] {
        setLanguage(m_settings.language);
        QTimer::singleShot(0, this, &MainWindow::rebuildPages);
    });
    connect(m_settingsPage, &SettingsPage::themeChanged, this, [this] {
        applyTheme(qApp, m_settings.theme);
        setPalette(QApplication::palette());
        QTimer::singleShot(0, this, &MainWindow::rebuildPages);
    });

    const int row = qBound(0, current, m_nav->count() - 1);
    m_nav->blockSignals(true);
    m_nav->setCurrentRow(row);
    m_nav->blockSignals(false);
    m_stack->setCurrentIndex(row);
    if (row == 0 && m_home) {
        m_home->refreshWindows();
    }
}

void MainWindow::selectPage(int index)
{
    if (!m_nav || !m_stack || m_nav->count() == 0) {
        return;
    }
    const int row = qBound(0, index, m_nav->count() - 1);
    m_nav->blockSignals(true);
    m_nav->setCurrentRow(row);
    m_nav->blockSignals(false);
    m_stack->setCurrentIndex(row);
    if (row == 0 && m_home) {
        m_home->refreshWindows();
    }
}

int MainWindow::pageCount() const
{
    return m_stack ? m_stack->count() : 0;
}

void MainWindow::createTray()
{
    if (m_tray) {
        return;
    }
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        std::fprintf(stderr, "ws: 系统托盘不可用，仅保留主窗口\n");
    }
    m_tray = new QSystemTrayIcon(style()->standardIcon(QStyle::SP_ComputerIcon), this);
    m_tray->setToolTip(text("tray.hint"));

    m_trayMenu = new QMenu(this);
    m_trayMenu->addAction(text("tray.window"), this, [this] { showMainWindow(); });
    m_trayMenu->addAction(text("tray.scaleNow"), this, [this] { startScaling(0); });
    m_trayMenu->addAction(text("tray.stop"), this, [this] {
        if (m_controller) {
            m_controller->stop();
        }
    });
    m_trayMenu->addAction(text("home.screenshot"), this, [this] {
        if (m_controller && m_controller->running()) {
            m_controller->takeScreenshot();
        }
    });
    m_trayMenu->addSeparator();
    m_trayMenu->addAction(text("tray.quit"), this, [this] {
        m_quitting = true;
        if (m_controller) {
            m_controller->stop();
        }
        saveNow();
        qApp->quit();
    });
    m_tray->setContextMenu(m_trayMenu);

    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            showMainWindow();
        }
    });

    updateTrayVisibility();
}

void MainWindow::updateTrayVisibility()
{
    if (!m_tray) {
        return;
    }
    const bool visible = m_settings.showTray || m_trayForced;
    if (visible) {
        m_tray->show();
    } else {
        m_tray->hide();
    }
}

void MainWindow::setTrayForced(bool forced)
{
    m_trayForced = forced;
    updateTrayVisibility();
}

void MainWindow::showMainWindow()
{
    show();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
    if (m_home) {
        m_home->refreshWindows();
    }
}

void MainWindow::startScaling(unsigned long windowId, const QString& modeOverride,
                              int windowedOverride)
{
    if (!m_controller || m_controller->running()) {
        return;
    }
    // HostSession::start() 会通过 XGrabKey 独占抓取热键；必须先释放空闲态热键避免自冲突 BadAccess。
    releaseIdleShortcuts();
    QString error;
    if (!m_controller->start(m_settings, windowId, &error, modeOverride, windowedOverride)) {
        applyIdleShortcuts();
        std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
        statusBar()->showMessage(error, 6000);
    }
}

bool MainWindow::stopScaling()
{
    if (!m_controller || !m_controller->running()) {
        return false;
    }
    m_controller->stop();
    return true;
}

bool MainWindow::toggleWindowed()
{
    return m_controller && m_controller->toggleWindowed();
}

bool MainWindow::takeScreenshotNow()
{
    if (!m_controller || !m_controller->running()) {
        return false;
    }
    m_controller->takeScreenshot();
    return true;
}

QStringList MainWindow::takePassScreenshotsNow(const QString& outputDir)
{
    return m_controller ? m_controller->takePassScreenshots(outputDir) : QStringList();
}

bool MainWindow::setScalingModeByName(const QString& modeName)
{
    const QString trimmed = modeName.trimmed();
    if (!modeNames().contains(trimmed)) {
        return false;
    }
    if (!m_settings.profiles.isEmpty()) {
        m_settings.profiles[0].scalingMode = trimmed;
    }
    if (m_profiles) {
        m_profiles->reload();
    }
    scheduleSave();
    return true;
}

QString MainWindow::statusJson() const
{
    QJsonObject obj;
    const bool scaling = m_controller && m_controller->running();
    obj.insert(QStringLiteral("scaling"), scaling);
    obj.insert(QStringLiteral("windowId"),
               QStringLiteral("0x%1").arg(scaling ? m_controller->target() : 0, 0, 16));
    obj.insert(QStringLiteral("windowed"), scaling && m_controller->isWindowed());
    obj.insert(QStringLiteral("mode"), scaling ? m_controller->currentModeName() : QString());
    obj.insert(QStringLiteral("renderer"), m_controller ? m_controller->rendererName() : QString());
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

QStringList MainWindow::modeNames() const
{
    return ws::settings::scalingModeNames(m_settings);
}

void MainWindow::updateAutoScaleTimer()
{
    const bool enabled =
        m_settings.autoScaleEnabled || qEnvironmentVariable("WS_AUTO_SCALE") == QLatin1String("1");
    if (enabled) {
        if (!m_foregroundPoll) {
            m_foregroundPoll = new QTimer(this);
            m_foregroundPoll->setInterval(500);
            connect(m_foregroundPoll, &QTimer::timeout, this, &MainWindow::pollForeground);
        }
        if (!m_foregroundPoll->isActive()) {
            m_lastForeground = 0;
            m_foregroundPoll->start();
        }
    } else if (m_foregroundPoll && m_foregroundPoll->isActive()) {
        m_foregroundPoll->stop();
    }
}

void MainWindow::onScaleStarted()
{
    m_restoreAfterScale = isVisible();
    // 放大期间由 HostSession::Shortcuts 独占抓取，这里必须先释放，否则触发 BadAccess。
    releaseIdleShortcuts();
    saveNow();
    hide();
    if (m_about && m_controller) {
        m_about->setRenderer(m_controller->rendererName());
    }
    if (m_dbus && m_controller) {
        m_dbus->notifyScalingStateChanged(true, m_controller->target(),
                                          m_controller->currentModeName());
    }
}

void MainWindow::onScaleStopped()
{
    if (m_dbus) {
        m_dbus->notifyScalingStateChanged(false, 0, QString());
    }
    applyIdleShortcuts();
    if (m_restoreAfterScale) {
        showMainWindow();
    }
    m_restoreAfterScale = false;
}

void MainWindow::applyIdleShortcuts()
{
    if (!m_idleShortcuts || !m_controller || m_controller->running()) {
        return;
    }
    QStringList warnings;
    m_idleShortcuts->open();
    m_idleShortcuts->apply(m_settings.shortcuts, &warnings);
    for (const QString& warning : warnings) {
        std::fprintf(stderr, "ws: %s\n", warning.toUtf8().constData());
    }
    const QVector<ws::ShortcutRegistration> regs = m_idleShortcuts->registrations();
    int okCount = 0;
    for (const ws::ShortcutRegistration& reg : regs) {
        if (reg.ok()) {
            ++okCount;
        }
    }
    std::printf("[ui] 空闲态热键 %d/%d 注册成功（放大中由 HostSession 重新注册）\n", okCount,
                int(regs.size()));
    std::fflush(stdout);
}

void MainWindow::releaseIdleShortcuts()
{
    if (m_idleShortcuts) {
        m_idleShortcuts->close();
    }
}

void MainWindow::notify(const QString& text, bool warning)
{
    if (text.isEmpty()) {
        return;
    }
    std::fprintf(warning ? stderr : stdout, "ws: %s\n", text.toUtf8().constData());
    statusBar()->showMessage(text, warning ? 15000 : 6000);
    if (m_tray && m_tray->isVisible()) {
        m_tray->showMessage(QStringLiteral("windowScaling"), text,
                            warning ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, 6000);
    }
}

void MainWindow::reportShortcutFailure(const QString& name, const QString& combo,
                                       const QString& reason)
{
    // stderr 立刻打印（可复制粘贴排查），界面提示聚合成一条。
    std::fprintf(stderr, "ws: 全局热键注册失败：%s（%s）—— %s\n", name.toUtf8().constData(),
                 combo.toUtf8().constData(), reason.toUtf8().constData());
    m_pendingShortcutFailures << QStringLiteral("%1（%2）：%3").arg(name, combo, reason);
    if (m_shortcutNoticePending) {
        return;
    }
    m_shortcutNoticePending = true;
    QTimer::singleShot(200, this, [this] {
        m_shortcutNoticePending = false;
        if (m_pendingShortcutFailures.isEmpty()) {
            return;
        }
        const int count = m_pendingShortcutFailures.size();
        const QString message =
            count == 1 ? QStringLiteral("全局热键注册失败：%1").arg(m_pendingShortcutFailures.first())
                       : QStringLiteral("全局热键注册失败（%1 项）：%2")
                             .arg(count)
                             .arg(m_pendingShortcutFailures.join(QStringLiteral("；")));
        m_pendingShortcutFailures.clear();
        // notify() 同时写 stderr + 状态栏 + 托盘气泡；放大中主窗口隐藏，气泡是可见通道。
        notify(message, true);
    });
}

void MainWindow::pollForeground()
{
    if (!m_controller || m_controller->running()) {
        return;
    }
    const ws::settings::WindowIdentity identity = ws::settings::foregroundIdentity();
    if (identity.id == 0 || identity.id == m_lastForeground) {
        return;
    }
    m_lastForeground = identity.id;
    const ws::settings::Profile& profile =
        ws::settings::profileFor(m_settings, identity.winClass, identity.processName);
    if (profile.autoScale == QLatin1String("disabled")) {
        return;
    }
    startScaling(identity.id);
}

void MainWindow::scheduleSave()
{
    if (m_saveTimer) {
        m_saveTimer->start();
    }
}

void MainWindow::saveNow()
{
    if (!m_settings.profiles.isEmpty()) {
        if (const ws::settings::ScalingMode* defMode =
                ws::settings::scalingModeFor(m_settings, m_settings.profiles.at(0).scalingMode)) {
            m_settings.chain = defMode->effects;
        }
    }
    QString error;
    if (!ws::settings::saveSettings(m_settings, &error) && !error.isEmpty()) {
        std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
        statusBar()->showMessage(error, 5000);
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (!m_quitting && m_tray && m_tray->isVisible()) {
        hide();
        event->ignore();
        return;
    }
    saveNow();
    event->accept();
}

} // namespace ws::ui
