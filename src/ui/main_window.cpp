#include "main_window.h"

#include "core/settings/profile_matcher.h"
#include "pages.h"
#include "scaling_controller.h"
#include "theme.h"
#include "ui_strings.h"
#include "widgets.h"

#include <QApplication>
#include <QCloseEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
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
    const bool loaded = ws::settings::loadSettings(&m_settings, &error);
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

    buildUi();
    createTray();

    if (qEnvironmentVariable("WS_AUTO_SCALE") == QLatin1String("1")) {
        m_foregroundPoll = new QTimer(this);
        m_foregroundPoll->setInterval(500);
        connect(m_foregroundPoll, &QTimer::timeout, this, &MainWindow::pollForeground);
        m_foregroundPoll->start();
    }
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

    connect(m_home, &HomePage::settingsChanged, this, &MainWindow::scheduleSave);
    connect(m_home, &HomePage::scaleRequested, this, &MainWindow::startScaling);
    connect(m_home, &HomePage::stopRequested, m_controller, &ScalingController::stop);
    connect(m_modes, &ScalingModesPage::settingsChanged, this, [this] {
        if (m_profiles) {
            m_profiles->reload();
        }
        scheduleSave();
    });
    connect(m_profiles, &ProfilePage::settingsChanged, this, &MainWindow::scheduleSave);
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

void MainWindow::startScaling(unsigned long windowId)
{
    if (!m_controller || m_controller->running()) {
        return;
    }
    QString error;
    if (!m_controller->start(m_settings, windowId, &error)) {
        std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
        statusBar()->showMessage(error, 6000);
    }
}

void MainWindow::onScaleStarted()
{
    m_restoreAfterScale = isVisible();
    saveNow();
    hide();
    if (m_about && m_controller) {
        m_about->setRenderer(m_controller->rendererName());
    }
}

void MainWindow::onScaleStopped()
{
    if (m_restoreAfterScale) {
        showMainWindow();
    }
    m_restoreAfterScale = false;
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
