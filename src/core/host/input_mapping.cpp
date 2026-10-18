#include "input_mapping.h"

#include <algorithm>
#include <cmath>

namespace ws::input {
namespace {

void appendCandidate(QVector<double> *out, double value)
{
    if (!(value > 0.5 && value <= 4.0)) {
        return;
    }
    for (const double existing : *out) {
        if (qAbs(existing - value) < 1e-6) {
            return;
        }
    }
    out->append(value);
}

} // namespace

double scaleResidual(const QVector<ScaleSample> &samples, double scale)
{
    double worst = 0.0;
    for (const ScaleSample &sample : samples) {
        const QPointF expected = logicalToPhysical(sample.logical, scale);
        const QPointF delta = sample.physical - expected;
        worst = qMax(worst, std::hypot(delta.x(), delta.y()));
    }
    return worst;
}

QVector<double> scaleCandidates(double devicePixelRatio, int physicalWidth, int logicalWidth)
{
    QVector<double> out;
    // Qt 的 devicePixelRatio 最优先：多数桌面缩放就是它。
    appendCandidate(&out, devicePixelRatio);
    appendCandidate(&out, 1.0);
    appendCandidate(&out, 1.25);
    appendCandidate(&out, 1.5);
    appendCandidate(&out, 2.0);
    if (physicalWidth > 0 && logicalWidth > 0) {
        appendCandidate(&out, double(physicalWidth) / double(logicalWidth));
    }
    // 兜底：一个候选都没有时至少试 1.0（否则调用方拿到空集合无从判断）。
    if (out.isEmpty()) {
        out.append(1.0);
    }
    return out;
}

ScaleChoice selectScale(const QVector<double> &candidates, const QVector<ScaleSample> &samples,
                        double tolerance)
{
    ScaleChoice choice;
    choice.candidates = candidates.size();
    if (samples.isEmpty()) {
        return choice;
    }
    double best = tolerance;
    for (const double candidate : candidates) {
        const double residual = scaleResidual(samples, candidate);
        if (residual < best) {
            best = residual;
            choice.scale = candidate;
            choice.residual = residual;
        }
    }
    return choice;
}

QString formatPointerTrace(const QPointF &virtualPos, bool toolbarMode, const QPoint &gameLocal,
                           const QPointF &eisLogical, const QPointF &measured, double eisScale)
{
    const QPointF expected = logicalToPhysical(eisLogical, eisScale);
    const QPointF residual = measured - expected;
    return QStringLiteral("虚拟光标=(%1,%2) 模式=%3 gameLocal=%4 EIS目标(逻辑)=(%5,%6) "
                          "实测指针=%7 残差=%8")
        .arg(qRound(virtualPos.x()))
        .arg(qRound(virtualPos.y()))
        .arg(toolbarMode ? QStringLiteral("toolbar") : QStringLiteral("game"))
        .arg(toolbarMode ? QStringLiteral("-")
                         : QStringLiteral("(%1,%2)").arg(gameLocal.x()).arg(gameLocal.y()))
        .arg(eisLogical.x(), 0, 'f', 0)
        .arg(eisLogical.y(), 0, 'f', 0)
        .arg(measured.x() < 0.0 ? QStringLiteral("(不可读)")
                                : QStringLiteral("(%1,%2)")
                                      .arg(qRound(measured.x()))
                                      .arg(qRound(measured.y())))
        .arg(measured.x() < 0.0 ? QStringLiteral("(不可读)")
                                : QStringLiteral("(%1,%2)")
                                      .arg(qRound(residual.x()))
                                      .arg(qRound(residual.y())));
}

} // namespace ws::input
