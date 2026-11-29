#include "pages.h"

#include "core/magpiefx/shader_cache.h"
#include "ui_strings.h"
#include "widgets.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace ws::ui {
namespace {

const char* kLanguageCodes[] = {"zh-hans", "zh-hant", "en", "ja"};
const int kLanguageCount = 4;

int languageIndex(const QString& code)
{
    const QString lower = code.trimmed().toLower();
    for (int i = 0; i < kLanguageCount; ++i) {
        if (lower == QLatin1String(kLanguageCodes[i])) {
            return i;
        }
    }
    return 0;
}

QString formatCacheSummary()
{
    const magpiefx::ShaderCacheStats st = magpiefx::ShaderCache::stats();
    return text("settings.shaderCache.summary")
        .arg(st.entries)
        .arg(QString::number(st.bytes / 1024.0, 'f', 1));
}

} // namespace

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

    auto* language = makeCombo(
        {QStringLiteral("简体中文"), QStringLiteral("繁體中文"),
         QStringLiteral("English"), QStringLiteral("日本語")},
        languageIndex(m_settings->language));
    connect(language, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int row) {
        const int clamped = qBound(0, row, kLanguageCount - 1);
        m_settings->language = QString::fromLatin1(kLanguageCodes[clamped]);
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

    const bool autostartOn = ws::settings::isAutostartEnabled();
    group->addCard(text("settings.launchAtStartup"), text("settings.launchAtStartup.desc"),
                   makeSwitch(autostartOn, [this](bool on) {
                       QString error;
                       if (!ws::settings::setAutostartEnabled(on, QString(), &error) && !error.isEmpty()) {
                           QMessageBox::warning(this, text("settings.launchAtStartup"), error);
                           return;
                       }
                       m_settings->launchAtStartup = on;
                       emit settingsChanged();
                   }));

    auto* configPathLabel = secondaryLabel(ws::settings::settingsFilePath(), frame);
    auto* open = new QPushButton(text("settings.openConfigDir"), frame);
    connect(open, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(ws::settings::configDirectory()));
    });
    group->addCard(text("settings.configDir"), QString(), rowOf({configPathLabel, open}));

    auto* logPathLabel = secondaryLabel(ws::settings::logDirectory(), frame);
    auto* openLog = new QPushButton(text("settings.openLogDir"), frame);
    connect(openLog, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(ws::settings::logDirectory()));
    });
    group->addCard(text("settings.logDir"), QString(), rowOf({logPathLabel, openLog}));

    group->addCard(text("settings.portable"), text("settings.portable.desc"),
                   makeSwitch(ws::settings::isPortableMode(),
                              [this, configPathLabel, logPathLabel](bool on) {
                                  QString error;
                                  if (!ws::settings::setPortableMode(on, &error) && !error.isEmpty()) {
                                      QMessageBox::warning(this, text("settings.portable"), error);
                                      return;
                                  }
                                  magpiefx::ShaderCache::setCacheDirectoryOverride(
                                      ws::settings::portableShaderCacheDirectory());
                                  configPathLabel->setText(ws::settings::settingsFilePath());
                                  logPathLabel->setText(ws::settings::logDirectory());
                                  emit settingsChanged();
                              }));

    auto* cacheLabel = secondaryLabel(formatCacheSummary(), frame);
    auto* clearCache = new QPushButton(text("settings.clearShaderCache"), frame);
    connect(clearCache, &QPushButton::clicked, this, [cacheLabel] {
        magpiefx::ShaderCache::clear();
        cacheLabel->setText(formatCacheSummary());
    });
    group->addCard(text("settings.shaderCache"), QString(), rowOf({cacheLabel, clearCache}));

    frame->addWidget(group);
}

} // namespace ws::ui
