#include "theme.h"

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPalette>
#include <QStyle>
#include <QStringList>

namespace ws::ui {
namespace {

QPalette& storedSystemPalette()
{
    static QPalette palette;
    return palette;
}

bool& systemPaletteCaptured()
{
    static bool captured = false;
    return captured;
}

} // namespace

void captureSystemPalette()
{
    if (!systemPaletteCaptured()) {
        storedSystemPalette() = QGuiApplication::palette();
        systemPaletteCaptured() = true;
    }
}

void installAppFont()
{
    static bool installed = false;
    if (installed) {
        return;
    }
    installed = true;

    const QStringList preferred = {
        QStringLiteral("Noto Sans CJK SC"),   QStringLiteral("Source Han Sans SC"),
        QStringLiteral("Noto Sans SC"),       QStringLiteral("WenQuanYi Micro Hei"),
        QStringLiteral("Droid Sans Fallback"),
    };
    const QStringList families = QFontDatabase::families();
    QFont font = QApplication::font();
    for (const QString& family : preferred) {
        if (families.contains(family)) {
            font.setFamily(family);
            QApplication::setFont(font);
            return;
        }
    }
}

QPalette darkPalette()
{
    QPalette palette;
    const QColor window(32, 32, 34);
    const QColor base(24, 24, 26);
    const QColor alternate(40, 40, 44);
    const QColor text(233, 233, 236);
    const QColor dim(168, 168, 174);
    const QColor accent(0, 120, 212);

    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, base);
    palette.setColor(QPalette::AlternateBase, alternate);
    palette.setColor(QPalette::ToolTipBase, alternate);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, window);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::BrightText, Qt::red);
    palette.setColor(QPalette::Link, accent.lighter(130));
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::PlaceholderText, dim);
    palette.setColor(QPalette::Mid, QColor(64, 64, 70));
    palette.setColor(QPalette::Midlight, QColor(52, 52, 58));
    palette.setColor(QPalette::Dark, QColor(18, 18, 20));
    palette.setColor(QPalette::Light, QColor(72, 72, 78));
    palette.setColor(QPalette::Shadow, QColor(12, 12, 14));

    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(120, 120, 126));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(120, 120, 126));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(120, 120, 126));
    return palette;
}

void applyTheme(QApplication* app, const QString& theme)
{
    if (!app) {
        return;
    }
    captureSystemPalette();
    const QString normalized = theme.trimmed().toLower();
    if (normalized == QLatin1String("dark")) {
        app->setPalette(darkPalette());
    } else if (normalized == QLatin1String("light")) {
        app->setPalette(app->style()->standardPalette());
    } else {
        app->setPalette(storedSystemPalette());
    }
}

} // namespace ws::ui
