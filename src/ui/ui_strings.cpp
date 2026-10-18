#include "ui_strings.h"

#include <QHash>
#include <QString>
#include <QVector>

#include <cstring>

namespace ws::ui {
namespace {

struct Entry {
    const char* key;
    QString zh;
    QString en;
};

const QVector<Entry>& table()
{
    static const QVector<Entry> entries = {
        {"ok", QStringLiteral("确定"), QStringLiteral("OK")},
        {"cancel", QStringLiteral("取消"), QStringLiteral("Cancel")},
        {"delete", QStringLiteral("删除"), QStringLiteral("Delete")},
        {"rename", QStringLiteral("重命名"), QStringLiteral("Rename")},
        {"create", QStringLiteral("新建"), QStringLiteral("New")},
        {"close", QStringLiteral("关闭"), QStringLiteral("Close")},
        {"none", QStringLiteral("无"), QStringLiteral("None")},
        {"custom", QStringLiteral("自定义"), QStringLiteral("Custom")},
        {"refresh", QStringLiteral("刷新"), QStringLiteral("Refresh")},
        {"unknownEffect", QStringLiteral("未知效果"), QStringLiteral("Unknown effect")},
        {"appName", QStringLiteral("windowScaling"), QStringLiteral("windowScaling")},

        {"nav.home", QStringLiteral("主页"), QStringLiteral("Home")},
        {"nav.modes", QStringLiteral("缩放模式"), QStringLiteral("Scaling modes")},
        {"nav.profiles", QStringLiteral("配置档"), QStringLiteral("Profiles")},
        {"nav.settings", QStringLiteral("设置"), QStringLiteral("Settings")},
        {"nav.about", QStringLiteral("关于"), QStringLiteral("About")},

        {"home.title", QStringLiteral("主页"), QStringLiteral("Home")},
        {"home.group.scale", QStringLiteral("缩放"), QStringLiteral("Scaling")},
        {"home.targetWindow", QStringLiteral("目标窗口"), QStringLiteral("Target window")},
        {"home.foreground", QStringLiteral("前台窗口"), QStringLiteral("Foreground window")},
        {"home.scaleNow", QStringLiteral("立即放大"), QStringLiteral("Scale now")},
        {"home.stop", QStringLiteral("停止"), QStringLiteral("Stop")},
        {"home.scale.desc", QStringLiteral("选择目标窗口后立即按当前配置档的效果链放大；缩放期间按 Esc 返回这里。"),
         QStringLiteral("Scale the selected window with the current profile's effect chain. Press Esc while scaling to come back here.")},
        {"home.group.activation", QStringLiteral("激活"), QStringLiteral("Activation")},
        {"home.activation.desc", QStringLiteral("按下快捷键可缩放前台窗口或停止缩放。"),
         QStringLiteral("Press the shortcut to scale or stop scaling the foreground window.")},
        {"home.fullscreenShortcut", QStringLiteral("全屏模式缩放快捷键"),
         QStringLiteral("Fullscreen scaling shortcut")},
        {"home.windowedShortcut", QStringLiteral("窗口模式缩放快捷键"),
         QStringLiteral("Windowed scaling shortcut")},
        {"home.timer", QStringLiteral("定时器"), QStringLiteral("Timer")},
        {"home.timer.delay", QStringLiteral("倒计时时长（秒）"), QStringLiteral("Countdown (seconds)")},
        {"home.timer.start", QStringLiteral("开始"), QStringLiteral("Start")},
        {"home.timer.ready", QStringLiteral("就绪：设定秒数后点「开始」倒计时缩放。"),
         QStringLiteral("Ready: pick a delay and press Start.")},
        {"home.timer.running", QStringLiteral("%1 秒后缩放前台窗口"),
         QStringLiteral("Scaling the foreground window in %1 s")},
        {"home.group.toolbar", QStringLiteral("工具栏"), QStringLiteral("Toolbar")},
        {"home.toolbar.desc", QStringLiteral("工具栏位于缩放窗口顶部，提供帧率显示、截图等功能。"),
         QStringLiteral("The toolbar sits atop the scaled window and offers FPS and screenshots.")},
        {"home.toolbarToggle", QStringLiteral("工具栏状态切换快捷键"),
         QStringLiteral("Toolbar toggle shortcut")},
        {"home.screenshot", QStringLiteral("截图快捷键"), QStringLiteral("Screenshot shortcut")},
        {"home.screenshotDir", QStringLiteral("截图目录"), QStringLiteral("Screenshot directory")},
        {"home.screenshotDir.ph", QStringLiteral("留空 = ~/Pictures/windowScaling"),
         QStringLiteral("Empty = ~/Pictures/windowScaling")},
        {"home.screenshotTemplate", QStringLiteral("文件名模板"), QStringLiteral("Filename template")},
        {"home.screenshotTemplate.ph", QStringLiteral("留空 = %PN:20%_%Y%%m%%D%_%H%%M%%S%"),
         QStringLiteral("Empty = %PN:20%_%Y%%m%%D%_%H%%M%%S%")},
        {"home.screenshot.desc", QStringLiteral("支持 %WT% %PN% %Y% %m% %D% %H% %M% %S% %MS%"),
         QStringLiteral("Supports %WT% %PN% %Y% %m% %D% %H% %M% %S% %MS%")},
        {"home.touch", QStringLiteral("启用触控屏映射（单点）"),
         QStringLiteral("Enable touchscreen mapping (single point)")},
        {"home.touch.desc", QStringLiteral("手指按下/滑动/抬起换算回游戏窗口坐标，不支持多点"),
         QStringLiteral("Maps finger down/move/up back into the game window; multi-touch unsupported")},
        {"home.group.advanced", QStringLiteral("高级"), QStringLiteral("Advanced")},
        {"home.allowMaximized", QStringLiteral("允许缩放最大化或全屏的窗口"),
         QStringLiteral("Allow scaling maximized windows")},
        {"home.allowMaximized.desc", QStringLiteral("仅适用于全屏模式缩放"),
         QStringLiteral("Fullscreen scaling only")},
        {"home.keepScreenOn", QStringLiteral("缩放期间保持屏幕常亮"),
         QStringLiteral("Keep the screen on while scaling")},
        {"home.inlineParams", QStringLiteral("内联效果参数"), QStringLiteral("Inline effect parameters")},
        {"home.inlineParams.desc", QStringLiteral("稍微提高性能，但每次修改效果的参数都需重新编译该效果"),
         QStringLiteral("Slightly faster, but every parameter change recompiles the effect")},
        {"home.minFrameRate", QStringLiteral("最小帧率"), QStringLiteral("Minimum frame rate")},
        {"home.minFrameRate.desc", QStringLiteral("稳定 GPU 频率以减少卡顿，但会导致功耗增加"),
         QStringLiteral("Stabilizes GPU clocks at the cost of higher power draw")},

        {"modes.title", QStringLiteral("缩放模式"), QStringLiteral("Scaling modes")},
        {"modes.new", QStringLiteral("新建缩放模式"), QStringLiteral("New scaling mode")},
        {"modes.name", QStringLiteral("名称"), QStringLiteral("Name")},
        {"modes.copyFrom", QStringLiteral("复制自"), QStringLiteral("Copy from")},
        {"modes.deleteTitle", QStringLiteral("确定删除这个缩放模式？"),
         QStringLiteral("Delete this scaling mode?")},
        {"modes.deleteLinked", QStringLiteral("以下配置档正在使用这个缩放模式："),
         QStringLiteral("These profiles use this mode:")},
        {"modes.addEffect", QStringLiteral("添加效果"), QStringLiteral("Add effect")},
        {"modes.scale", QStringLiteral("缩放"), QStringLiteral("Scale")},
        {"modes.params", QStringLiteral("参数"), QStringLiteral("Parameters")},
        {"modes.empty", QStringLiteral("该模式还没有效果，点「添加效果」开始。"),
         QStringLiteral("No effects yet. Press Add effect to start.")},
        {"modes.scale.type", QStringLiteral("类型"), QStringLiteral("Type")},
        {"modes.fit", QStringLiteral("适应"), QStringLiteral("Fit")},
        {"modes.fill", QStringLiteral("填充"), QStringLiteral("Fill")},
        {"modes.factor", QStringLiteral("倍数"), QStringLiteral("Factor")},
        {"modes.absolute", QStringLiteral("绝对像素"), QStringLiteral("Absolute")},
        {"modes.fit.desc", QStringLiteral("指定等比缩放到充满屏幕后的缩放倍数"),
         QStringLiteral("Fraction of the largest fit")},
        {"modes.fill.desc", QStringLiteral("充满屏幕，画面可能被拉伸"),
         QStringLiteral("Fills the screen, may stretch")},
        {"modes.factor.desc", QStringLiteral("指定相对于输入图像的缩放倍数"),
         QStringLiteral("Scale factor relative to the input")},
        {"modes.absolute.desc", QStringLiteral("指定缩放后的尺寸"), QStringLiteral("Target size in pixels")},
        {"modes.widthFactor", QStringLiteral("宽（缩放倍数）"), QStringLiteral("Width (factor)")},
        {"modes.heightFactor", QStringLiteral("高（缩放倍数）"), QStringLiteral("Height (factor)")},
        {"modes.widthPixels", QStringLiteral("宽（像素）"), QStringLiteral("Width (px)")},
        {"modes.heightPixels", QStringLiteral("高（像素）"), QStringLiteral("Height (px)")},
        {"modes.noParams", QStringLiteral("该效果没有可调参数。"),
         QStringLiteral("This effect has no parameters.")},
        {"modes.effectMissing", QStringLiteral("未找到效果文件"), QStringLiteral("Effect file not found")},
        {"modes.effectCount", QStringLiteral("%1 个效果"), QStringLiteral("%1 effects")},
        {"modes.groupOther", QStringLiteral("其它"), QStringLiteral("Other")},

        {"profiles.title", QStringLiteral("配置档"), QStringLiteral("Profiles")},
        {"profiles.new", QStringLiteral("新建配置"), QStringLiteral("New profile")},
        {"profiles.deleteTitle", QStringLiteral("确定删除此配置档？"), QStringLiteral("Delete this profile?")},
        {"profiles.name", QStringLiteral("名称"), QStringLiteral("Name")},
        {"profiles.group.general", QStringLiteral("常规"), QStringLiteral("General")},
        {"profiles.scalingMode", QStringLiteral("缩放模式"), QStringLiteral("Scaling mode")},
        {"profiles.autoScale", QStringLiteral("位于前台时自动缩放"),
         QStringLiteral("Scale automatically when foreground")},
        {"profiles.autoScale.disabled", QStringLiteral("禁用"), QStringLiteral("Disabled")},
        {"profiles.autoScale.fullscreen", QStringLiteral("全屏模式缩放"),
         QStringLiteral("Fullscreen scaling")},
        {"profiles.autoScale.windowed", QStringLiteral("窗口模式缩放"),
         QStringLiteral("Windowed scaling")},
        {"profiles.initialScale", QStringLiteral("初始窗口化倍率"),
         QStringLiteral("Initial windowed scale")},
        {"profiles.initialScale.auto", QStringLiteral("自动"), QStringLiteral("Auto")},
        {"profiles.outputAlignment", QStringLiteral("输出画面位置"), QStringLiteral("Output alignment")},
        {"profiles.align.topLeft", QStringLiteral("左上角"), QStringLiteral("Top left")},
        {"profiles.align.topCenter", QStringLiteral("顶部居中"), QStringLiteral("Top center")},
        {"profiles.align.topRight", QStringLiteral("右上角"), QStringLiteral("Top right")},
        {"profiles.align.left", QStringLiteral("左对齐"), QStringLiteral("Left")},
        {"profiles.align.center", QStringLiteral("居中"), QStringLiteral("Center")},
        {"profiles.align.right", QStringLiteral("右对齐"), QStringLiteral("Right")},
        {"profiles.align.bottomLeft", QStringLiteral("左下角"), QStringLiteral("Bottom left")},
        {"profiles.align.bottomCenter", QStringLiteral("底部居中"), QStringLiteral("Bottom center")},
        {"profiles.align.bottomRight", QStringLiteral("右下角"), QStringLiteral("Bottom right")},
        {"profiles.group.source", QStringLiteral("源窗口"), QStringLiteral("Source window")},
        {"profiles.cropping", QStringLiteral("自定义裁剪"), QStringLiteral("Custom cropping")},
        {"profiles.cropping.desc", QStringLiteral("单位为像素，裁剪结果精确参与等比计算"),
         QStringLiteral("In pixels; the crop feeds the fit computation")},
        {"profiles.left", QStringLiteral("左"), QStringLiteral("Left")},
        {"profiles.top", QStringLiteral("上"), QStringLiteral("Top")},
        {"profiles.right", QStringLiteral("右"), QStringLiteral("Right")},
        {"profiles.bottom", QStringLiteral("下"), QStringLiteral("Bottom")},
        {"profiles.pixels", QStringLiteral("像素"), QStringLiteral("px")},
        {"profiles.group.performance", QStringLiteral("性能"), QStringLiteral("Performance")},
        {"profiles.frameRateLimit", QStringLiteral("帧率限制"), QStringLiteral("Frame rate limit")},
        {"profiles.maxFrameRate", QStringLiteral("最大帧率"), QStringLiteral("Max frame rate")},
        {"profiles.group.match", QStringLiteral("匹配规则"), QStringLiteral("Matching rules")},
        {"profiles.classRule", QStringLiteral("窗口类名（WM_CLASS）"), QStringLiteral("Window class (WM_CLASS)")},
        {"profiles.pathRule", QStringLiteral("进程名"), QStringLiteral("Process name")},
        {"profiles.match.desc", QStringLiteral("两项都匹配才命中，支持 * 通配；未命中时使用第一个配置档"),
         QStringLiteral("Both rules must match; * wildcards allowed. Falls back to the first profile")},
        {"profiles.fillFromForeground", QStringLiteral("从当前前台窗口填入"),
         QStringLiteral("Fill from foreground window")},
        {"profiles.matched", QStringLiteral("当前前台窗口命中的配置档：%1"),
         QStringLiteral("Profile matched by the foreground window: %1")},

        {"settings.title", QStringLiteral("设置"), QStringLiteral("Settings")},
        {"settings.group.general", QStringLiteral("常规"), QStringLiteral("General")},
        {"settings.language", QStringLiteral("语言"), QStringLiteral("Language")},
        {"settings.language.desc", QStringLiteral("只影响界面文案，配置档与效果不受影响"),
         QStringLiteral("Affects UI text only")},
        {"settings.theme", QStringLiteral("主题"), QStringLiteral("Theme")},
        {"settings.theme.system", QStringLiteral("跟随系统"), QStringLiteral("Follow system")},
        {"settings.theme.light", QStringLiteral("浅色"), QStringLiteral("Light")},
        {"settings.theme.dark", QStringLiteral("深色"), QStringLiteral("Dark")},
        {"settings.showTray", QStringLiteral("在系统托盘上显示应用程序"),
         QStringLiteral("Show the application in the system tray")},
        {"settings.showTray.desc", QStringLiteral("主窗口被关闭后将在后台继续运行"),
         QStringLiteral("Keeps running in the background after the window is closed")},
        {"settings.configDir", QStringLiteral("配置文件位置"), QStringLiteral("Configuration location")},
        {"settings.openConfigDir", QStringLiteral("打开配置目录"),
         QStringLiteral("Open config directory")},

        {"about.title", QStringLiteral("关于"), QStringLiteral("About")},
        {"about.version", QStringLiteral("版本"), QStringLiteral("Version")},
        {"about.glRenderer", QStringLiteral("GL 渲染器"), QStringLiteral("GL renderer")},
        {"about.captureMethod", QStringLiteral("捕获方式"), QStringLiteral("Capture method")},
        {"about.captureMethodValue", QStringLiteral("XComposite + MIT-SHM（XDamage 门控）"),
         QStringLiteral("XComposite + MIT-SHM (XDamage gated)")},
        {"about.effectCount", QStringLiteral("效果数量"), QStringLiteral("Effects")},
        {"about.effectDir", QStringLiteral("效果目录"), QStringLiteral("Effects directory")},
        {"about.unknown", QStringLiteral("未检测"), QStringLiteral("Not detected")},
        {"about.scanTime", QStringLiteral("扫描耗时"), QStringLiteral("Scan time")},

        {"tray.window", QStringLiteral("主窗口"), QStringLiteral("Main window")},
        {"tray.scaleNow", QStringLiteral("立即放大"), QStringLiteral("Scale now")},
        {"tray.stop", QStringLiteral("停止"), QStringLiteral("Stop")},
        {"tray.quit", QStringLiteral("退出"), QStringLiteral("Quit")},
        {"tray.hint", QStringLiteral("windowScaling"), QStringLiteral("windowScaling")},

        {"msg.noWindow", QStringLiteral("没有可缩放的窗口"), QStringLiteral("No scalable window found")},
        {"msg.scaleFailed", QStringLiteral("放大失败：%1"), QStringLiteral("Scaling failed: %1")},
        {"msg.configError", QStringLiteral("配置读取失败：%1"), QStringLiteral("Failed to read config: %1")},
        {"msg.nameTaken", QStringLiteral("名称已存在"), QStringLiteral("Name already in use")},
        {"msg.needName", QStringLiteral("名称不能为空"), QStringLiteral("Name must not be empty")},
        {"msg.pressKeys", QStringLiteral("请按下快捷键…"), QStringLiteral("Press a shortcut…")},
        {"msg.shortcutHint", QStringLiteral("支持 Ctrl / Alt / Shift / Meta 组合；Backspace 清除，Esc 取消"),
         QStringLiteral("Ctrl / Alt / Shift / Meta supported; Backspace clears, Esc cancels")},
        {"msg.lastProfile", QStringLiteral("不能删除唯一的配置档"),
         QStringLiteral("Cannot delete the only profile")},
        {"msg.lastMode", QStringLiteral("不能删除唯一的缩放模式"),
         QStringLiteral("Cannot delete the only scaling mode")},

        {"modes.description", QStringLiteral("描述"), QStringLiteral("Description")},
        {"modes.description.ph", QStringLiteral("可选：适用场景说明（显示在模式列表第二行）"),
         QStringLiteral("Optional: when to use this mode (shown as the second line)")},
        {"modes.restoreBuiltin", QStringLiteral("恢复内置预设"),
         QStringLiteral("Restore built-in presets")},
        {"modes.restoreConfirm",
         QStringLiteral("用内置社区预设替换当前缩放模式列表？\n\n"
                        "当前列表里的自定义模式会被移除；配置档与其它设置不受影响"),
         QStringLiteral("Replace the current scaling modes with the built-in community "
                        "presets?\n\nCustom modes in the list are removed; profiles and other "
                        "settings are untouched")},
        {"modes.restoreDone", QStringLiteral("已恢复内置预设：共 %1 条"),
         QStringLiteral("Built-in presets restored: %1 modes")},
    };
    return entries;
}

QString g_language = QStringLiteral("zh-hans");

} // namespace

void setLanguage(const QString& language)
{
    g_language = language.trimmed().toLower() == QLatin1String("en") ? QStringLiteral("en")
                                                                     : QStringLiteral("zh-hans");
}

QString language()
{
    return g_language;
}

QString text(const char* key)
{
    if (!key) {
        return QString();
    }
    const bool english = g_language == QLatin1String("en");
    for (const Entry& entry : table()) {
        if (std::strcmp(entry.key, key) == 0) {
            return english ? entry.en : entry.zh;
        }
    }
    return QString::fromUtf8(key);
}

} // namespace ws::ui
