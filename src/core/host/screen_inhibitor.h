#pragma once

//! 屏幕常亮抑制（通过 D-Bus org.freedesktop.ScreenSaver 抑制屏保/休眠）。

#include <QString>

namespace ws {

class ScreenInhibitor {
public:
    ScreenInhibitor() = default;
    ~ScreenInhibitor();

    ScreenInhibitor(const ScreenInhibitor&) = delete;
    ScreenInhibitor& operator=(const ScreenInhibitor&) = delete;

    bool acquire(const QString& reason = QStringLiteral("Scaling window"));
    void release();
    bool isActive() const { return m_active; }

private:
    bool m_active = false;
    unsigned int m_cookie = 0;
};

} // namespace ws
