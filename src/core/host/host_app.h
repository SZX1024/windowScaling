#pragma once

#include "config.h"

#include <QString>
#include <QStringList>

class X11Source;

namespace ws {

struct Options {
    bool list = false;
    bool selftest = false;
    bool dumpConfig = false;
    bool noDamage = false;
    bool hud = true;
    QString window;      //!< --window <id|标题片段>
    QString chain;       //!< --chain "A,B"
    QStringList sets;    //!< --set "效果.参数=数值"
    int seconds = 0;     //!< --seconds N（自检忽略）
};

int runList();
int runScaling(const Options& options, const Config& config);
int runSelftest(const Options& options, const Config& config);

//! SIGINT/SIGTERM/SIGHUP/SIGQUIT -> 优雅退出；SIGSEGV/SIGABRT/SIGBUS/SIGFPE -> 崩溃兜底清理。
void installSignalHandlers();
bool quitRequested();
void setEmergencySource(X11Source* source);

} // namespace ws
