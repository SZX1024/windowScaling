#include "ui_smoke.h"

#include "main_window.h"

#include <QCoreApplication>
#include <QDir>
#include <QGridLayout>
#include <QLayout>
#include <QPixmap>

#include <cstdio>

namespace ws::ui {

int runUiSmoke(const QString& directory)
{
    const QString root = QDir(directory).absolutePath();
    if (!QDir().mkpath(root)) {
        std::fprintf(stderr, "[ui-smoke] 无法创建目录 %s\n", root.toUtf8().constData());
        return 1;
    }

    MainWindow window;
    window.resize(980, 690);
    window.show();
    QCoreApplication::processEvents();

    if (!window.loadWarning().isEmpty()) {
        std::printf("[ui-smoke] 配置告警: %s\n", window.loadWarning().toUtf8().constData());
    }

    const char* names[] = {"home", "modes", "profile", "settings", "about"};
    const int expected = int(sizeof(names) / sizeof(names[0]));
    if (window.pageCount() != expected) {
        std::fprintf(stderr, "[ui-smoke] 页面数 %d，期望 %d\n", window.pageCount(), expected);
        return 1;
    }

    for (int i = 0; i < expected; ++i) {
        window.selectPage(i);
        QCoreApplication::processEvents();
        if (QLayout* layout = window.layout()) {
            layout->activate();
        }
        QCoreApplication::processEvents();

        const QPixmap pixmap = window.grab();
        const QString path =
            QDir(root).absoluteFilePath(QStringLiteral("%1.png").arg(QLatin1String(names[i])));
        if (pixmap.isNull() || !pixmap.save(path)) {
            std::fprintf(stderr, "[ui-smoke] 保存失败 %s\n", path.toUtf8().constData());
            return 1;
        }
        std::printf("[ui-smoke] %-8s -> %s  %dx%d\n", names[i], path.toUtf8().constData(),
                    pixmap.width(), pixmap.height());
    }

    std::fflush(stdout);
    return 0;
}

} // namespace ws::ui
