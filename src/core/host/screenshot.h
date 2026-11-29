#pragma once

//! GAP-008 截图：Magpie 语义的文件名模板 + 目录回落 + 重名去重 + PNG 落盘。
//! 模板语义与 reference/Magpie/src/Magpie.Core/ScreenshotFilenameTemplateHelper.cpp 一致：
//!   %WT% / %WT:n%   窗口标题（n = 限制的**码点**数）
//!   %PN% / %PN:n%   进程名
//!   %Y% 四位年  %y% 两位年  %m% 月  %D% 日  %H% 时(24h)  %M% 分  %S% 秒  %MS% 毫秒(3 位)
//!   \%              字面量 %
//! 未识别的 %x% 原样保留；窗口标题为空 -> [Empty]，进程名为空 -> [Unknown]（与 Magpie 一致）。
//! 与 Magpie 的唯一差异：文件名非法字符替换为 '_'（Magpie 用 '#'，本仓需求指定 '_'）。

#include <QDateTime>
#include <QImage>
#include <QString>

namespace ws {

struct ScreenshotResult {
    QString path;      //!< 成功时的完整路径
    QString error;     //!< 失败原因（空 = 成功）
    QString directory; //!< 实际写入的目录
    QString note;      //!< 目录回落等需要告知用户的说明
    bool usedFallbackDir = false;
    bool ok() const { return error.isEmpty() && !path.isEmpty(); }
};

class Screenshot {
public:
    //! 缺省模板（配置里为空时使用）。
    static QString defaultTemplate();

    //! 展开模板。now 无效时取当前本地时间（为了可测，允许外部指定）。
    static QString expandTemplate(const QString& tmpl, const QString& windowTitle,
                                  const QString& processName, const QDateTime& now);

    //! 文件名合法化：<>:"/\|?* 与控制字符 -> '_'，并去掉首尾空白。
    static QString sanitize(const QString& name);

    //! 缺省目录 ~/Pictures/windowScaling。
    static QString defaultDirectory();
    //! 回落目录 ~/.config/windowScaling（与 settings.cpp 的 configDirectory() 同名同址）。
    //! 环境变量 WSCALING_SCREENSHOT_FALLBACK_DIR 可覆盖（自检 / 沙箱 CI 用）。
    static QString fallbackDirectory();

    //! 重名时追加 -1 / -2 …，返回不含扩展名的完整 PNG 路径。
    static QString uniquePath(const QString& directory, const QString& baseName);

    //! 保存最终帧为 PNG。dir 为空 -> defaultDirectory()；任一目录不可写 -> 回落 fallbackDirectory()
    //! 并在 note / usedFallbackDir 里说明。
    static ScreenshotResult save(const QImage& finalFrame, const QString& dir,
                                 const QString& filenameTemplate, const QString& windowTitle,
                                 const QString& processName);

    //! 将 QImage 写为无压缩 32 位 RGBA8 DDS 文件（用于中间 pass 导出）。
    static bool saveDds(const QImage& image, const QString& path);

    //! 离线自检（WSCALING_SCREENSHOT_SELFTEST=<dir> 或 --screenshot-selftest <dir>）：
    //! 模板展开各组合、非法字符、码点截断、去重、缺省目录与回落、真实 PNG 落盘与尺寸。
    //! 返回失败项数（0 = 全通过）。
    static int selfTest(const QString& outputDir);
};

} // namespace ws
