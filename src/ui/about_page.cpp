#include "pages.h"

#include "ui_strings.h"
#include "widgets.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSurfaceFormat>
#include <QVBoxLayout>

#ifndef WSCALING_VERSION
#define WSCALING_VERSION "0.4.0"
#endif

namespace ws::ui {

QString queryGlRenderer()
{
    QOffscreenSurface surface;
    const QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    surface.setFormat(format);
    surface.create();
    if (!surface.isValid()) {
        return QString();
    }
    QOpenGLContext context;
    context.setFormat(format);
    if (!context.create() || !context.makeCurrent(&surface)) {
        return QString();
    }
    const GLubyte* renderer = context.functions()->glGetString(GL_RENDERER);
    const QString result =
        renderer ? QString::fromLatin1(reinterpret_cast<const char*>(renderer)) : QString();
    context.doneCurrent();
    return result;
}

AboutPage::AboutPage(const EffectCatalog* catalog, QWidget* parent)
    : QWidget(parent)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* frame = new PageFrame(text("about.title"), this);
    root->addWidget(frame);

    auto* group = new SettingsGroup(text("about.title"), frame);

    group->addCard(text("about.version"), QString(),
                   secondaryLabel(QStringLiteral(WSCALING_VERSION)));

    m_renderer = secondaryLabel(text("about.unknown"));
    const QString renderer = queryGlRenderer();
    if (!renderer.isEmpty()) {
        m_renderer->setText(renderer);
    }
    group->addCard(text("about.glRenderer"), QString(), m_renderer);

    group->addCard(text("about.captureMethod"), QString(),
                   secondaryLabel(text("about.captureMethodValue")));

    group->addCard(text("about.effectCount"), QString(),
                   secondaryLabel(QString::number(catalog ? catalog->entries().size() : 0)));

    if (catalog) {
        group->addCard(text("about.effectDir"), catalog->roots().join(QStringLiteral("\n")));

        group->addCard(text("about.scanTime"), QString(),
                       secondaryLabel(QStringLiteral("%1 ms").arg(catalog->scanMilliseconds())));
    }

    frame->addWidget(group);
}

void AboutPage::setRenderer(const QString& renderer)
{
    if (m_renderer && !renderer.isEmpty()) {
        m_renderer->setText(renderer);
    }
}

} // namespace ws::ui
