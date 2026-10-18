#pragma once

//! 真实输入层的自检实现（声明在 host_app.h）：
//!  --input-selftest：离线（不需要 DISPLAY 的数学部分 + 真 D-Bus 的失败回退），可进 CTest；
//!  --eis-selftest  ：端到端，portal 会弹系统授权框，必须由人点【允许】。
//! 两者都由 ws::main 直接调用，不参与运行时路径。
