#pragma once

//! DEBT-001 异常退出状态保护。
//! 进入放大时把「目标窗口 id + BELOW 是否已置位 + 已抓取的热键」写入
//! $XDG_RUNTIME_DIR/windowScaling/active-scale.json（无 XDG_RUNTIME_DIR 时落配置目录），
//! 正常退出删除；进程被 SIGKILL 时会残留。下次启动调用 cleanStaleActiveScaleState()：
//! 直接对残留目标窗发 _NET_WM_STATE remove below 的 ClientMessage（等价
//! `wmctrl -b remove,below`），删文件，并返回一条给用户看的提示。

#include <QString>
#include <QStringList>

namespace ws {

//! 放大期间的残留状态快照。
struct ActiveScaleState {
    unsigned long windowId = 0;
    bool belowSet = false;
    QStringList keys; //!< 已抓取的热键（"name=combo"）
    qint64 pid = 0;
    QString startedAt; //!< ISO8601 本地时间，仅用于人工排查

    bool valid() const { return windowId != 0; }
};

//! 残留状态文件路径（必要时创建目录由 writeActiveScaleState 负责）。
QString activeScaleStatePath();

//! 致命信号日志路径（崩溃处理器只往这里追加一行，见 host_app.cpp handleFatalSignal）。
QString fatalCrashLogPath();

bool writeActiveScaleState(const ActiveScaleState& state, QString* error = nullptr);
bool clearActiveScaleState();

//! 启动时调用一次：发现残留 -> 清理 -> 返回提示；无残留返回空串。
QString cleanStaleActiveScaleState();

//! 上一次 cleanStaleActiveScaleState() 的提示（GUI 用来向用户提示一次）。
QString staleStateNotice();

} // namespace ws
