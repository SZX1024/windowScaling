#pragma once

#include "config.h"

#include <QString>
#include <QStringList>

class X11Source;
class X11CaptureEngine;

namespace ws {

struct Options {
    bool list = false;
    bool selftest = false;
    bool dumpConfig = false;
    bool noDamage = false;
    bool hud = true;
    bool windowed = false;   //!< --windowed（GAP-002：以窗口化模式启动；缺省全屏）
    bool p1Selftest = false;  //!< --p1-selftest（GAP-002/003 自动化验收）
    bool eisSelftest = false;   //!< --eis-selftest（portal EIS 端到端探测，需人点【允许】）
    bool inputSelftest = false; //!< --input-selftest（虚拟光标累积/映射/回退/压力，离线）
    bool inputTrace = false;   //!< --input-trace（每 30 次搬指针打一行「期望/实测/残差」）
    bool crashSelftest = false; //!< --crash-selftest（故意 SIGSEGV，验证处理器不碰 Xlib）
    QString input;            //!< --input=auto|portal|synthetic

    QString window;      //!< --window <id|标题片段>
    QString chain;       //!< --chain "A,B"
    QStringList sets;    //!< --set "效果.参数=数值"
    int seconds = 0;     //!< --seconds N（自检忽略）
};

//! 供 UI 复用：活动窗口优先，否则挑面积最大的可用窗口（0 = 没有可缩放窗口）。
unsigned long pickTargetWindow(X11CaptureEngine& capture);

int runList();
int runScaling(const Options& options, const Config& config);
int runSelftest(const Options& options, const Config& config);
//! GAP-002/GAP-003 的自动化验收（ctest: windowed_crop）：
//! 自建带彩色边框的测试窗，验证窗口化初始几何/拖拽缩放保持宽高比/切换模式不重开捕获，
//! 以及裁剪后抓帧尺寸与像素、gameLocal 映射偏移。
int runP1Selftest(const Options& options, const Config& config);

//! 真实输入层的两个自检（实现在 input_selftest.cpp）。
//! --input-selftest：离线，验证虚拟光标累积/热区/坐标映射/auto 回退决策（可进 CTest）。
int runInputSelftest(const Options& options);
//! --eis-selftest：端到端，portal 会弹系统授权框，必须由人点【允许】；未获批准如实报未验证。
int runEisSelftest();

//! --crash-selftest：故意触发 SIGSEGV，验证崩溃处理器只写标记 + _exit(128+sig)（不碰 Xlib）。
int runCrashSelftest();

//! SIGINT/SIGTERM/SIGHUP/SIGQUIT -> 优雅退出；SIGSEGV/SIGABRT/SIGBUS/SIGFPE -> 崩溃兜底清理。
void installSignalHandlers();
bool quitRequested();
void setEmergencySource(X11Source* source);

} // namespace ws
