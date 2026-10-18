#include "pages.h"

#include "capture.h"
#include "ui_strings.h"
#include "widgets.h"

#include <QComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace ws::ui {
namespace {

const int kFrameRates[] = {0, 5, 10, 15, 20, 30, 60};

} // namespace

HomePage::HomePage(ws::settings::AppSettings* settings, QWidget* parent)
    : QWidget(parent)
    , m_settings(settings)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* frame = new PageFrame(text("home.title"), this);
    root->addWidget(frame);

    // ---- 缩放 ----
    auto* scaleGroup = new SettingsGroup(text("home.group.scale"), frame);

    m_windowCombo = makeCombo(QStringList(), 0);
    m_windowCombo->setMinimumWidth(360);
    auto* refresh = new QPushButton(text("refresh"), frame);
    connect(refresh, &QPushButton::clicked, this, &HomePage::refreshWindows);
    scaleGroup->addCard(text("home.targetWindow"), QString(), rowOf({m_windowCombo, refresh}));

    auto* scaleNow = new QPushButton(text("home.scaleNow"), frame);
    scaleNow->setMinimumWidth(120);
    auto* stop = new QPushButton(text("home.stop"), frame);
    connect(scaleNow, &QPushButton::clicked, this, [this] {
        emit scaleRequested(selectedWindow());
    });
    connect(stop, &QPushButton::clicked, this, &HomePage::stopRequested);
    scaleGroup->addCard(text("home.scaleNow"), text("home.scale.desc"), rowOf({scaleNow, stop}));
    frame->addWidget(scaleGroup);

    // ---- 激活 ----
    auto* activation = new SettingsGroup(text("home.group.activation"), frame);

    auto* fullscreen = new ShortcutControl(frame);
    fullscreen->setShortcut(m_settings->shortcuts.scaleFullscreen);
    connect(fullscreen, &ShortcutControl::shortcutChanged, this, [this](const QString& value) {
        m_settings->shortcuts.scaleFullscreen = value;
        emit settingsChanged();
    });
    activation->addCard(text("home.fullscreenShortcut"), text("home.activation.desc"), fullscreen);

    auto* windowed = new ShortcutControl(frame);
    windowed->setShortcut(m_settings->shortcuts.scaleWindowed);
    connect(windowed, &ShortcutControl::shortcutChanged, this, [this](const QString& value) {
        m_settings->shortcuts.scaleWindowed = value;
        emit settingsChanged();
    });
    activation->addCard(text("home.windowedShortcut"), QString(), windowed);

    m_timerSpin = new QSpinBox(frame);
    m_timerSpin->setRange(1, 5);
    m_timerSpin->setSuffix(QStringLiteral(" s"));
    m_timerSpin->setValue(qBound(1, m_settings->countdownSeconds, 5));
    m_timerButton = new QPushButton(text("home.timer.start"), frame);
    m_timerLabel = secondaryLabel(text("home.timer.ready"), frame);
    activation->addCard(text("home.timer"), text("home.timer.delay"),
                        rowOf({m_timerSpin, m_timerButton, m_timerLabel}));
    frame->addWidget(activation);

    m_countdown = new QTimer(this);
    m_countdown->setInterval(1000);
    connect(m_countdown, &QTimer::timeout, this, &HomePage::tickCountdown);
    connect(m_timerButton, &QPushButton::clicked, this, &HomePage::startCountdown);
    connect(m_timerSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int value) {
        m_settings->countdownSeconds = value;
        emit settingsChanged();
    });

    // ---- 工具栏 ----
    auto* toolbar = new SettingsGroup(text("home.group.toolbar"), frame);

    auto* toolbarToggle = new ShortcutControl(frame);
    toolbarToggle->setShortcut(m_settings->shortcuts.toggleToolbar);
    connect(toolbarToggle, &ShortcutControl::shortcutChanged, this, [this](const QString& value) {
        m_settings->shortcuts.toggleToolbar = value;
        emit settingsChanged();
    });
    toolbar->addCard(text("home.toolbarToggle"), text("home.toolbar.desc"), toolbarToggle);

    auto* screenshot = new ShortcutControl(frame);
    screenshot->setShortcut(m_settings->shortcuts.screenshot);
    connect(screenshot, &ShortcutControl::shortcutChanged, this, [this](const QString& value) {
        m_settings->shortcuts.screenshot = value;
        emit settingsChanged();
    });
    toolbar->addCard(text("home.screenshot"), QString(), screenshot);

    auto* shotDir = new QLineEdit(m_settings->screenshotDirectory, frame);
    shotDir->setMinimumWidth(260);
    shotDir->setPlaceholderText(text("home.screenshotDir.ph"));
    connect(shotDir, &QLineEdit::textEdited, this, [this](const QString& value) {
        m_settings->screenshotDirectory = value;
        emit settingsChanged();
    });
    toolbar->addCard(text("home.screenshotDir"), QString(), shotDir);

    auto* shotTemplate = new QLineEdit(m_settings->screenshotTemplate, frame);
    shotTemplate->setMinimumWidth(260);
    shotTemplate->setPlaceholderText(text("home.screenshotTemplate.ph"));
    connect(shotTemplate, &QLineEdit::textEdited, this, [this](const QString& value) {
        m_settings->screenshotTemplate = value;
        emit settingsChanged();
    });
    toolbar->addCard(text("home.screenshotTemplate"), text("home.screenshot.desc"), shotTemplate);
    frame->addWidget(toolbar);

    // ---- 高级 ----
    auto* advanced = new SettingsGroup(text("home.group.advanced"), frame);

    advanced->addCard(text("home.allowMaximized"), text("home.allowMaximized.desc"),
                      makeSwitch(m_settings->allowScaleMaximized, [this](bool on) {
                          m_settings->allowScaleMaximized = on;
                          emit settingsChanged();
                      }));
    advanced->addCard(text("home.keepScreenOn"), QString(),
                      makeSwitch(m_settings->keepScreenOn, [this](bool on) {
                          m_settings->keepScreenOn = on;
                          emit settingsChanged();
                      }));
    advanced->addCard(text("home.inlineParams"), text("home.inlineParams.desc"),
                      makeSwitch(m_settings->inlineEffectParams, [this](bool on) {
                          m_settings->inlineEffectParams = on;
                          emit settingsChanged();
                      }));
    // GAP-007：配置里的 touchEnabled 在这里有对应开关（缺省 false）。
    advanced->addCard(text("home.touch"), text("home.touch.desc"),
                      makeSwitch(m_settings->touchEnabled, [this](bool on) {
                          m_settings->touchEnabled = on;
                          emit settingsChanged();
                      }));

    QStringList rates;
    int current = 0;
    for (int i = 0; i < int(sizeof(kFrameRates) / sizeof(kFrameRates[0])); ++i) {
        rates.append(QString::number(kFrameRates[i]));
        if (kFrameRates[i] == m_settings->minFrameRate) {
            current = i;
        }
    }
    auto* rateCombo = makeCombo(rates, current);
    connect(rateCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, rateCombo](int index) {
                m_settings->minFrameRate = rateCombo->itemText(index).toInt();
                emit settingsChanged();
            });
    advanced->addCard(text("home.minFrameRate"), text("home.minFrameRate.desc"), rateCombo);
    frame->addWidget(advanced);

    refreshWindows();
}

void HomePage::refreshWindows()
{
    const unsigned long keep = selectedWindow();
    m_windowCombo->clear();
    m_windowCombo->addItem(text("home.foreground"), QVariant::fromValue<qulonglong>(0));

    X11CaptureEngine capture;
    if (!capture.open(nullptr)) {
        return;
    }
    const QSize screen = QGuiApplication::primaryScreen()->geometry().size();
    for (const XWindowItem& window : capture.listWindows()) {
        if (!window.isViewable || window.width < 320 || window.height < 200) {
            continue;
        }
        if (window.width >= screen.width() && window.height >= screen.height()) {
            continue;
        }
        QString title = window.title.trimmed();
        if (title.isEmpty()) {
            title = window.winClass;
        }
        if (title.isEmpty()) {
            continue;
        }
        if (title.size() > 40) {
            title = title.left(38) + QStringLiteral("..");
        }
        const QString label = QStringLiteral("%1  [%2]  %3x%4")
                                  .arg(title, window.winClass)
                                  .arg(window.width)
                                  .arg(window.height);
        m_windowCombo->addItem(label, QVariant::fromValue<qulonglong>(window.id));
    }
    capture.close();

    for (int i = 0; i < m_windowCombo->count(); ++i) {
        if (m_windowCombo->itemData(i).toULongLong() == keep && keep != 0) {
            m_windowCombo->setCurrentIndex(i);
            break;
        }
    }
}

unsigned long HomePage::selectedWindow() const
{
    if (!m_windowCombo) {
        return 0;
    }
    return m_windowCombo->currentData().toULongLong();
}

void HomePage::startCountdown()
{
    if (m_countdown->isActive()) {
        m_countdown->stop();
        m_timerButton->setText(text("home.timer.start"));
        m_timerLabel->setText(text("home.timer.ready"));
        return;
    }
    m_remaining = m_timerSpin->value();
    m_timerButton->setText(text("cancel"));
    m_timerLabel->setText(text("home.timer.running").arg(m_remaining));
    m_countdown->start();
}

void HomePage::tickCountdown()
{
    --m_remaining;
    if (m_remaining > 0) {
        m_timerLabel->setText(text("home.timer.running").arg(m_remaining));
        return;
    }
    m_countdown->stop();
    m_timerButton->setText(text("home.timer.start"));
    m_timerLabel->setText(text("home.timer.ready"));
    emit scaleRequested(selectedWindow());
}

} // namespace ws::ui
