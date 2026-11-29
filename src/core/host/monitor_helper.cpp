#include "monitor_helper.h"

#include <QGuiApplication>
#include <QScreen>

#include <cmath>
#include <limits>

namespace ws {
namespace {

long long rectArea(const QRect& r)
{
    if (!r.isValid() || r.isEmpty()) {
        return 0;
    }
    return static_cast<long long>(r.width()) * static_cast<long long>(r.height());
}

double centerDistSq(const QRect& a, const QRect& b)
{
    const double dx = (a.x() + a.width() * 0.5) - (b.x() + b.width() * 0.5);
    const double dy = (a.y() + a.height() * 0.5) - (b.y() + b.height() * 0.5);
    return dx * dx + dy * dy;
}

int closestScreenIndex(const QRect& targetRect, const QVector<QRect>& screenRects)
{
    if (screenRects.isEmpty()) {
        return -1;
    }
    if (!targetRect.isValid() || targetRect.isEmpty()) {
        return 0;
    }
    int bestIndex = 0;
    long long bestOverlap = -1;
    double bestDist = std::numeric_limits<double>::max();
    for (int i = 0; i < screenRects.size(); ++i) {
        const QRect& s = screenRects.at(i);
        const long long overlap = rectArea(targetRect.intersected(s));
        const double dist = centerDistSq(targetRect, s);
        if (overlap > bestOverlap || (overlap == bestOverlap && dist < bestDist)) {
            bestOverlap = overlap;
            bestDist = dist;
            bestIndex = i;
        }
    }
    return bestIndex;
}

QRect deviceRectOfScreen(const QScreen* screen)
{
    if (!screen) {
        return QRect();
    }
    const QRect g = screen->geometry();
    const qreal dpr = qMax(1.0, screen->devicePixelRatio());
    return QRect(qRound(g.x() * dpr), qRound(g.y() * dpr),
                 qRound(g.width() * dpr), qRound(g.height() * dpr));
}

} // namespace

QString canonicalMultiMonitorMode(const QString& mode)
{
    const QString lower = mode.trimmed().toLower();
    if (lower == QLatin1String("intersected")) {
        return QStringLiteral("intersected");
    }
    if (lower == QLatin1String("all")) {
        return QStringLiteral("all");
    }
    return QStringLiteral("closest");
}

QRect resolveOverlayGeometry(const QRect& targetRect, const QVector<QRect>& screenRects,
                             const QString& mode)
{
    if (screenRects.isEmpty()) {
        return QRect(0, 0, 1920, 1080);
    }
    const QString canonical = canonicalMultiMonitorMode(mode);
    if (canonical == QLatin1String("all")) {
        QRect united = screenRects.first();
        for (int i = 1; i < screenRects.size(); ++i) {
            united = united.united(screenRects.at(i));
        }
        return united;
    }
    if (canonical == QLatin1String("intersected") && targetRect.isValid() && !targetRect.isEmpty()) {
        QRect united;
        for (const QRect& s : screenRects) {
            if (targetRect.intersects(s)) {
                united = united.isNull() ? s : united.united(s);
            }
        }
        if (!united.isNull()) {
            return united;
        }
    }
    const int idx = closestScreenIndex(targetRect, screenRects);
    return idx >= 0 ? screenRects.at(idx) : screenRects.first();
}

QScreen* screenForTarget(const QRect& targetRect)
{
    const QList<QScreen*> screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        return QGuiApplication::primaryScreen();
    }
    QVector<QRect> deviceRects;
    deviceRects.reserve(screens.size());
    for (const QScreen* s : screens) {
        deviceRects.append(deviceRectOfScreen(s));
    }
    const int idx = closestScreenIndex(targetRect, deviceRects);
    return idx >= 0 && idx < screens.size() ? screens.at(idx) : QGuiApplication::primaryScreen();
}

QRect resolveOverlayGeometryForTarget(const QRect& targetRect, const QString& mode)
{
    const QList<QScreen*> screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        return QRect(0, 0, 1920, 1080);
    }
    QVector<QRect> deviceRects;
    QVector<QRect> logicalRects;
    deviceRects.reserve(screens.size());
    logicalRects.reserve(screens.size());
    for (const QScreen* s : screens) {
        deviceRects.append(deviceRectOfScreen(s));
        logicalRects.append(s->geometry());
    }

    const QString canonical = canonicalMultiMonitorMode(mode);
    if (canonical == QLatin1String("all")) {
        QRect united = logicalRects.first();
        for (int i = 1; i < logicalRects.size(); ++i) {
            united = united.united(logicalRects.at(i));
        }
        return united;
    }
    if (canonical == QLatin1String("intersected") && targetRect.isValid() && !targetRect.isEmpty()) {
        QRect united;
        for (int i = 0; i < screens.size(); ++i) {
            if (targetRect.intersects(deviceRects.at(i))) {
                united = united.isNull() ? logicalRects.at(i) : united.united(logicalRects.at(i));
            }
        }
        if (!united.isNull()) {
            return united;
        }
    }
    const int idx = closestScreenIndex(targetRect, deviceRects);
    return idx >= 0 && idx < logicalRects.size() ? logicalRects.at(idx)
                                                 : QGuiApplication::primaryScreen()->geometry();
}

} // namespace ws
