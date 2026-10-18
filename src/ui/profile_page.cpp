#include "pages.h"

#include "core/settings/profile_matcher.h"
#include "ui_strings.h"
#include "widgets.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace ws::ui {
namespace {

const char* kAutoScaleValues[] = {"disabled", "fullscreen", "windowed"};
const char* kAutoScaleLabels[] = {"profiles.autoScale.disabled", "profiles.autoScale.fullscreen",
                                  "profiles.autoScale.windowed"};

const char* kAlignmentValues[] = {"topLeft",  "topCenter",  "topRight",   "left",  "center",
                                  "right",    "bottomLeft", "bottomCenter", "bottomRight"};
const char* kAlignmentLabels[] = {"profiles.align.topLeft",  "profiles.align.topCenter",
                                  "profiles.align.topRight", "profiles.align.left",
                                  "profiles.align.center",   "profiles.align.right",
                                  "profiles.align.bottomLeft", "profiles.align.bottomCenter",
                                  "profiles.align.bottomRight"};

const char* kInitialScaleValues[] = {"auto", "1.25", "1.5", "2", "custom"};

int indexOf(const char* const* values, int count, const QString& value)
{
    for (int i = 0; i < count; ++i) {
        if (value.compare(QLatin1String(values[i]), Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

const int kAutoScaleCount = 3;
const int kAlignmentCount = 9;
const int kInitialScaleCount = 5;

} // namespace

ProfilePage::ProfilePage(ws::settings::AppSettings* settings, QWidget* parent)
    : QWidget(parent)
    , m_settings(settings)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* frame = new PageFrame(text("profiles.title"), this);
    root->addWidget(frame);

    m_profiles = new QComboBox(frame);
    m_profiles->setMinimumWidth(220);
    auto* createButton = new QPushButton(text("create"), frame);
    auto* deleteButton = new QPushButton(text("delete"), frame);
    frame->addWidget(rowOf({m_profiles, createButton, deleteButton}));

    m_fieldHost = new QWidget(frame);
    m_fieldLayout = new QVBoxLayout(m_fieldHost);
    m_fieldLayout->setContentsMargins(0, 0, 0, 0);
    m_fieldLayout->setSpacing(18);
    frame->addWidget(m_fieldHost);

    connect(m_profiles, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { rebuildFields(); });
    connect(createButton, &QPushButton::clicked, this, &ProfilePage::createProfile);
    connect(deleteButton, &QPushButton::clicked, this, &ProfilePage::deleteProfile);

    reloadProfiles(0);
}

void ProfilePage::reload()
{
    reloadProfiles(m_profiles->currentIndex());
}

void ProfilePage::reloadProfiles(int keepRow)
{
    m_profiles->blockSignals(true);
    m_profiles->clear();
    for (const ws::settings::Profile& profile : m_settings->profiles) {
        m_profiles->addItem(profile.name);
    }
    m_profiles->blockSignals(false);
    const int row = qBound(0, keepRow, qMax(0, m_profiles->count() - 1));
    if (m_profiles->count() > 0) {
        m_profiles->setCurrentIndex(row);
    }
    rebuildFields();
}

void ProfilePage::rebuildFields()
{
    while (QLayoutItem* item = m_fieldLayout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    const int index = m_profiles->currentIndex();
    if (index < 0 || index >= m_settings->profiles.size()) {
        return;
    }
    ws::settings::Profile* profile = &m_settings->profiles[index];
    const int profileIndex = index;

    auto touch = [this] { emit settingsChanged(); };

    // ---- 常规 ----
    auto* general = new SettingsGroup(text("profiles.group.general"), m_fieldHost);

    const QStringList modeNames = ws::settings::scalingModeNames(*m_settings);
    auto* modeCombo = makeCombo(modeNames, qMax(0, modeNames.indexOf(profile->scalingMode)));
    connect(modeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, profileIndex, modeCombo, touch](int row) {
                if (row >= 0 && row < m_settings->scalingModes.size()) {
                    m_settings->profiles[profileIndex].scalingMode =
                        m_settings->scalingModes.at(row).name;
                    touch();
                }
            });
    general->addCard(text("profiles.scalingMode"), QString(), modeCombo);

    QStringList autoLabels;
    for (int i = 0; i < kAutoScaleCount; ++i) {
        autoLabels.append(text(kAutoScaleLabels[i]));
    }
    auto* autoCombo = makeCombo(autoLabels,
                                qMax(0, indexOf(kAutoScaleValues, kAutoScaleCount,
                                                profile->autoScale)));
    connect(autoCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, profileIndex, touch](int row) {
                const int clamped = qBound(0, row, kAutoScaleCount - 1);
                m_settings->profiles[profileIndex].autoScale =
                    QString::fromLatin1(kAutoScaleValues[clamped]);
                touch();
            });
    general->addCard(text("profiles.autoScale"), QString(), autoCombo);

    QStringList initialLabels;
    for (int i = 0; i < kInitialScaleCount; ++i) {
        const QString value = QString::fromLatin1(kInitialScaleValues[i]);
        if (i == 0) {
            initialLabels.append(text("profiles.initialScale.auto"));
        } else if (i == kInitialScaleCount - 1) {
            initialLabels.append(text("custom"));
        } else {
            initialLabels.append(value);
        }
    }
    auto* initialCombo = makeCombo(
        initialLabels,
        qMax(0, indexOf(kInitialScaleValues, kInitialScaleCount, profile->initialWindowedScale)));
    auto* customScale = new QDoubleSpinBox();
    customScale->setRange(0.25, 8.0);
    customScale->setSingleStep(0.05);
    customScale->setDecimals(2);
    customScale->setValue(profile->customWindowedScale);
    customScale->setVisible(profile->initialWindowedScale == QLatin1String("custom"));
    connect(customScale, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, profileIndex, touch](double value) {
                m_settings->profiles[profileIndex].customWindowedScale = value;
                touch();
            });
    connect(initialCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, profileIndex, customScale, touch](int row) {
                const int clamped = qBound(0, row, kInitialScaleCount - 1);
                m_settings->profiles[profileIndex].initialWindowedScale =
                    QString::fromLatin1(kInitialScaleValues[clamped]);
                customScale->setVisible(clamped == kInitialScaleCount - 1);
                touch();
            });
    general->addCard(text("profiles.initialScale"), QString(),
                     rowOf({initialCombo, customScale}));

    QStringList alignmentLabels;
    for (int i = 0; i < kAlignmentCount; ++i) {
        alignmentLabels.append(text(kAlignmentLabels[i]));
    }
    auto* alignCombo = makeCombo(
        alignmentLabels,
        qMax(0, indexOf(kAlignmentValues, kAlignmentCount, profile->outputAlignment)));
    connect(alignCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, profileIndex, touch](int row) {
                const int clamped = qBound(0, row, kAlignmentCount - 1);
                m_settings->profiles[profileIndex].outputAlignment =
                    QString::fromLatin1(kAlignmentValues[clamped]);
                touch();
            });
    general->addCard(text("profiles.outputAlignment"), QString(), alignCombo);
    m_fieldLayout->addWidget(general);

    // ---- 源窗口 ----
    auto* source = new SettingsGroup(text("profiles.group.source"), m_fieldHost);
    auto* croppingToggle = makeSwitch(profile->croppingEnabled, nullptr);
    auto* left = new QSpinBox();
    auto* top = new QSpinBox();
    auto* right = new QSpinBox();
    auto* bottom = new QSpinBox();
    auto setupSpin = [](QSpinBox* spin, int value) {
        spin->setRange(0, 8192);
        spin->setSuffix(QStringLiteral(" px"));
        spin->setMaximumWidth(96);
        spin->setValue(value);
    };
    setupSpin(left, profile->cropping.left);
    setupSpin(top, profile->cropping.top);
    setupSpin(right, profile->cropping.right);
    setupSpin(bottom, profile->cropping.bottom);
    const bool croppingOn = profile->croppingEnabled;
    left->setEnabled(croppingOn);
    top->setEnabled(croppingOn);
    right->setEnabled(croppingOn);
    bottom->setEnabled(croppingOn);

    connect(croppingToggle, &SwitchButton::toggled, this,
            [this, profileIndex, touch, left, top, right, bottom](bool on) {
                m_settings->profiles[profileIndex].croppingEnabled = on;
                left->setEnabled(on);
                top->setEnabled(on);
                right->setEnabled(on);
                bottom->setEnabled(on);
                touch();
            });
    connect(left, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this, profileIndex, touch](int value) {
                m_settings->profiles[profileIndex].cropping.left = value;
                touch();
            });
    connect(top, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this, profileIndex, touch](int value) {
                m_settings->profiles[profileIndex].cropping.top = value;
                touch();
            });
    connect(right, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this, profileIndex, touch](int value) {
                m_settings->profiles[profileIndex].cropping.right = value;
                touch();
            });
    connect(bottom, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this, profileIndex, touch](int value) {
                m_settings->profiles[profileIndex].cropping.bottom = value;
                touch();
            });
    source->addCard(text("profiles.cropping"), QString(),
                    rowOf({croppingToggle, secondaryLabel(text("profiles.left")), left,
                           secondaryLabel(text("profiles.top")), top,
                           secondaryLabel(text("profiles.right")), right,
                           secondaryLabel(text("profiles.bottom")), bottom}));
    m_fieldLayout->addWidget(source);

    // ---- 性能 ----
    auto* performance = new SettingsGroup(text("profiles.group.performance"), m_fieldHost);
    auto* limitToggle = makeSwitch(profile->frameRateLimitEnabled, nullptr);
    auto* maxRate = new QSpinBox();
    maxRate->setRange(10, 1000);
    maxRate->setSuffix(QStringLiteral(" FPS"));
    maxRate->setValue(profile->maxFrameRate);
    maxRate->setEnabled(profile->frameRateLimitEnabled);
    connect(limitToggle, &SwitchButton::toggled, this,
            [this, profileIndex, touch, maxRate](bool on) {
                m_settings->profiles[profileIndex].frameRateLimitEnabled = on;
                maxRate->setEnabled(on);
                touch();
            });
    connect(maxRate, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this, profileIndex, touch](int value) {
                m_settings->profiles[profileIndex].maxFrameRate = value;
                touch();
            });
    performance->addCard(text("profiles.frameRateLimit"), text("profiles.maxFrameRate"), rowOf({limitToggle, maxRate}));
    m_fieldLayout->addWidget(performance);

    // ---- 匹配规则 ----
    auto* matching = new SettingsGroup(text("profiles.group.match"), m_fieldHost);
    auto* classRule = new QLineEdit(profile->classNameRule);
    classRule->setMinimumWidth(240);
    classRule->setPlaceholderText(QStringLiteral("game.exe / steam_app_*"));
    connect(classRule, &QLineEdit::textEdited, this,
            [this, profileIndex, touch](const QString& value) {
                m_settings->profiles[profileIndex].classNameRule = value;
                touch();
            });
    matching->addCard(text("profiles.classRule"), text("profiles.match.desc"), classRule);

    auto* pathRule = new QLineEdit(profile->pathRule);
    pathRule->setMinimumWidth(240);
    pathRule->setPlaceholderText(QStringLiteral("game.exe"));
    connect(pathRule, &QLineEdit::textEdited, this,
            [this, profileIndex, touch](const QString& value) {
                m_settings->profiles[profileIndex].pathRule = value;
                touch();
            });
    matching->addCard(text("profiles.pathRule"), QString(), pathRule);

    auto* matched = secondaryLabel(QString());
    auto* fill = new QPushButton(text("profiles.fillFromForeground"));
    connect(fill, &QPushButton::clicked, this,
            [this, profileIndex, classRule, pathRule, matched, touch] {
                const ws::settings::WindowIdentity identity = ws::settings::foregroundIdentity();
                m_settings->profiles[profileIndex].classNameRule = identity.winClass;
                m_settings->profiles[profileIndex].pathRule = identity.processName;
                classRule->setText(identity.winClass);
                pathRule->setText(identity.processName);
                const ws::settings::Profile& hit = ws::settings::profileFor(
                    *m_settings, identity.winClass, identity.processName);
                matched->setText(text("profiles.matched").arg(hit.name));
                touch();
            });
    matching->addCard(text("profiles.fillFromForeground"), QString(),
                      rowOf({fill, matched}));
    m_fieldLayout->addWidget(matching);

    m_fieldLayout->addStretch(1);
}

void ProfilePage::createProfile()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, text("profiles.new"), text("profiles.name"),
                                               QLineEdit::Normal,
                                               QStringLiteral("%1 %2").arg(
                                                   text("profiles.new")).arg(
                                                   m_settings->profiles.size() + 1),
                                               &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    ws::settings::Profile profile;
    profile.name = name;
    if (!m_settings->scalingModes.isEmpty()) {
        profile.scalingMode = m_settings->scalingModes.at(0).name;
    }
    m_settings->profiles.append(profile);
    reloadProfiles(m_settings->profiles.size() - 1);
    emit settingsChanged();
}

void ProfilePage::deleteProfile()
{
    const int index = m_profiles->currentIndex();
    if (index < 0 || index >= m_settings->profiles.size()) {
        return;
    }
    if (m_settings->profiles.size() <= 1) {
        QMessageBox::warning(this, text("delete"), text("msg.lastProfile"));
        return;
    }
    if (QMessageBox::question(this, text("delete"), text("profiles.deleteTitle"))
        != QMessageBox::Yes) {
        return;
    }
    m_settings->profiles.remove(index);
    reloadProfiles(qMin(index, m_settings->profiles.size() - 1));
    emit settingsChanged();
}

} // namespace ws::ui
