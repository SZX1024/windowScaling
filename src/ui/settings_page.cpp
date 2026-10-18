#include "pages.h"

#include "ui_strings.h"
#include "widgets.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace ws::ui {

SettingsPage::SettingsPage(ws::settings::AppSettings* settings, QWidget* parent)
    : QWidget(parent)
    , m_settings(settings)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* frame = new PageFrame(text("settings.title"), this);
    root->addWidget(frame);

    auto* group = new SettingsGroup(text("settings.group.general"), frame);

    auto* language = makeCombo({QStringLiteral("中文"), QStringLiteral("English")},
                               m_settings->language == QLatin1String("en") ? 1 : 0);
    connect(language, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int row) {
        m_settings->language = row == 1 ? QStringLiteral("en") : QStringLiteral("zh-hans");
        emit settingsChanged();
        emit languageChanged();
    });
    group->addCard(text("settings.language"), text("settings.language.desc"), language);

    auto* theme = makeCombo({text("settings.theme.system"), text("settings.theme.light"),
                             text("settings.theme.dark")},
                            m_settings->theme == QLatin1String("light")
                                ? 1
                                : (m_settings->theme == QLatin1String("dark") ? 2 : 0));
    connect(theme, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int row) {
        m_settings->theme = row == 1 ? QStringLiteral("light")
                                     : (row == 2 ? QStringLiteral("dark")
                                                 : QStringLiteral("system"));
        emit settingsChanged();
        emit themeChanged();
    });
    group->addCard(text("settings.theme"), QString(), theme);

    group->addCard(text("settings.showTray"), text("settings.showTray.desc"),
                   makeSwitch(m_settings->showTray, [this](bool on) {
                       m_settings->showTray = on;
                       emit settingsChanged();
                   }));

    auto* open = new QPushButton(text("settings.openConfigDir"));
    connect(open, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(ws::settings::configDirectory()));
    });
    group->addCard(text("settings.configDir"), ws::settings::settingsFilePath(), open);

    frame->addWidget(group);
}

} // namespace ws::ui
