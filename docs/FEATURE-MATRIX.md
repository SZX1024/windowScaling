# 功能对照表（原版 Magpie vs windowScaling v0.4）

> 生成时间：2026-10-18；依据：`reference/Magpie`（v0.13.0）源码调研 + 本仓代码逐项核对。
> 状态标记：**✅ 已实现并验证** ／ **⚠️ 部分实现** ／ **🧪 代码在但未人工验证** ／ **⛔ 未实现**
> 缺陷与复现方式见 `docs/KNOWN-ISSUES.md`；效果格式见 `docs/MAGPIEFX-GLSL.md`。

---

## A. 缩放与呈现

| 原版 Magpie | 本仓 | 状态 | 位置 / 说明 |
|---|---|---|---|
| 等比填充 Fit（保比例 + 黑边） | 同 | ✅ | `render_view` ScaleMode::Fit；离屏包围盒验证 |
| 整数倍缩放 | 同（取最大整数倍，窗口更小时回落 Fit） | ✅ | ScaleMode::Integer |
| 全屏拉伸 Stretch/Fill（无视比例铺满） | **无最终呈现的 Stretch** | ⛔ | 效果的 `Fill` 只作用于效果输出尺寸，不是最终呈现模式；加一个 ScaleMode::Stretch 即可 |
| 窗口化缩放（可拖动/缩放/保持比例） | 同（普通带边框窗口 + PAspect 约束） | ✅ | `--p1-selftest`：三次 resize 比值 1.4000/1.3994/1.4002 |
| 画面裁剪（四边 px） | 同（抓全帧 + 拷子矩形） | ✅ | 裁剪后 9 点采样全为内部灰；映射含偏移 |
| 输出画面位置（九宫格） | 同 | ✅ | 9 个方向名均可解析（修过 camelCase bug） |
| 多显示器策略（最近/相交/全部） | 只有主屏 | ⛔ | 需按目标窗所在屏选输出屏 |
| 帧率限制（10~1000） | 同 | ✅ | 绝对时间累积；30fps→23 presents/s |
| 3D 游戏模式 | 无 | ⛔ | 原版：禁窗口化/禁工具栏/关重复帧检测/恒透明 |

## B. 效果系统

| 原版 Magpie | 本仓 | 状态 | 说明 |
|---|---|---|---|
| 效果=文件插件（`//!` 指令） | 同（GLSL compute 方言） | ✅ | `docs/MAGPIEFX-GLSL.md`；放文件即扩展 |
| 每效果自带输出尺寸 / 尺寸表达式 | 同 | ✅ | `//!WIDTH/HEIGHT` + 表达式求值 |
| 配方层 scalingType（Fit/Fill/Normal/Absolute） | 同 | ✅ | 界面设「倍数 2x」生效（800x450→1600x900） |
| 多 pass + 中间纹理 + 采样器状态 | 同 | ✅ | 中间纹理 FORMAT/SOURCE 均支持 |
| 链末自动补 Bicubic | 同 | ✅ | 尺寸不等时自动追加 |
| 效果参数自动生成 UI | 同（float→滑杆、bool→开关、int→滑杆） | ✅ | 按 `EffectDesc::params` 生成 |
| **内置效果数量** | **34 个**（Bilinear/Bicubic/CAS/Deband/Lanczos + 移植 Anime4K 18 + CuNNy2 9 + FSR 2） | ⚠️ | 原版 117 个；剩余主要是 RAVU 26、NNEDI3 10、xBRZ 7、CRT 5、SMAA 4、Sharpen 4 等 |
| FP16 双版本（CAPABILITY FP16） | 忽略 | ⛔ | GL 侧一律 float32 |
| MRT（一通道多输出） | PS 风格不支持 | ⛔ | 引擎解析期报错 |
| 效果编译缓存（`cache\` 目录） | 只运行期编译，无磁盘缓存 | ⛔ | 冷启动要重编（4 个效果约 0.1–0.3s） |
| 内联效果参数（编译期常量折叠） | 无 | ⛔ | 原版可把参数折进 shader 提性能 |
| 效果导入/导出（配置搬运） | 无 | ⛔ | 原版 ScalingModesPage 有 Export/Import |
| 内置缩放模式预设 | **12 条**（默认 + 11 条社区预设，带描述） | ✅ | 覆盖式写入：旧配置备份为 `config.json.bak-v1` 后替换；界面有「恢复内置预设」 |
| 截图导出中间 pass 结果 | 无 | ⛔ | 原版可从任意 pass 输出导出 DDS |

## C. 捕获

| 原版 Magpie | 本仓 | 状态 | 说明 |
|---|---|---|---|
| Windows.Graphics.Capture（GPU 纹理） | 对应物：XComposite + MIT-SHM（CPU 拷贝） | ⚠️ | 功能可用，但不是 GPU 零拷贝 |
| Desktop Duplication / GDI / DwmSharedSurface 多后端 | 只有 XComposite；无 DAMAGE 扩展时回退定时抓取 | ⚠️ | 没有 DRI3/dmabuf 快路径（DEBT-003） |
| 脏区/无变化不抓帧 | XDamage 门控 | ✅ | 静止 1s 抓帧 = 1 |
| 捕获光标 | 不捕获（系统光标可见，位置与放大画面 1:1） | ✅ | 与 Magpie「自绘光标」路线不同但等效 |
| 捕获标题栏（可开关） | 无（只抓客户区） | ⛔ | 原版可把标题栏一起捕获 |
| 重复帧检测（总是/动态/从不） | 用 XDamage 替代 | ⚠️ | 语义不同，没有同名配置项 |

## D. 输入与触控

| 原版 Magpie | 本仓 | 状态 | 说明 |
|---|---|---|---|
| 鼠标移动/点击/滚轮/拖拽 | XSendEvent 合成 | ⚠️ | **仍偶发需要多点一次**（BUG-001）；根因是接收方对合成事件的处理 |
| 键盘（焦点留源窗口） | 同 | ✅ | `XSetInputFocus` 仅在焦点不在游戏时才设 |
| 全局热键（4 个动作） | 同 | ✅ | 真实 XGrabKey；冲突可见 |
| 输入坐标映射（含裁剪/窗口化） | 同 | ✅ | 裁剪偏移 + 窗口内容区坐标 |
| 触控（单点） | 同（Button1 语义） | ⚠️ | 真实触屏入口未人工验证 |
| 触控（多点/缩放手势） | 无 | ⛔ | |
| 真实输入（portal EIS 绝对指针） | 无（曾实现并验证，按用户决定移除） | ⛔ | 仅 portal 可行且每次需人点系统授权；研究记录见 `docs/INPUT-CHANNEL-PROBE.md` |
| 光标缩放/插值/自动隐藏/速度补偿 | 无（连配置字段都没有） | ⛔ | 原版 Profile 里有 5 个相关设置 |
| 模拟独占全屏（免打扰） | 无 | ⛔ | Windows 专有，Linux 可放弃 |

## E. 界面与配置

| 原版 Magpie | 本仓 | 状态 | 说明 |
|---|---|---|---|
| 主页/缩放模式/配置档/设置/关于 | 同（5 页） | ✅ | `--ui-smoke` 5 张截图 |
| 效果链编辑器（增删/排序/缩放/参数） | 同 | ✅ | |
| 配置档按「窗口类名 + 进程路径」双匹配 | 同 | ✅ | 未命中回落默认档 |
| 前台自动缩放（切到游戏即放大） | 有实现但被 `WS_AUTO_SCALE=1` 环境变量挡住 | ⚠️ | 应改成配置开关，默认关 |
| 倒计时定时器（1–5 秒） | 同 | ✅ | 主页 |
| 托盘常驻 + 菜单 | 同 | 🧪 | 菜单点击未人工验证 |
| 关窗隐藏到托盘 | 同 | 🧪 | |
| 主题（跟随系统/浅色/深色） | 同 | ✅ | QPalette |
| 语言 | 中/英 2 种 | ⚠️ | 原版 18 种 |
| 快捷键录制 + 冲突提示 | 同（键帽 + 录入对话框） | ✅ | |
| 首个使用引导 / 关于页检查更新 | 无 | ⛔ | 更新功能 Linux 侧不做 |
| 单实例（重复启动唤出已有窗口） | 无 | ⛔ | 需要 QLocalServer/QSharedMemory |
| 开机自启 | 无 | ⛔ | 桌面环境已有 .desktop，可用 autostart |
| 便携模式（配置随程序走） | 无 | ⛔ | |

## F. 系统集成与工程能力

| 项 | 本仓 | 状态 | 说明 |
|---|---|---|---|
| 截图（最终超分纹理 → PNG，模板/去重/目录回落） | 同 | ✅ | 1728×1152 实测；模板 `%WT% %PN% %Y%…` |
| 截图目录/模板可配置 | 同（主页两个输入框） | ✅ | |
| 性能看板（GPU 名/捕获方式/FPS/帧耗时/每 pass GPU 耗时/链名） | 同 | ✅ | 真 GL timer query（软渲染降级并标注） |
| 日志文件（落盘 + 轮转） | 只有 stderr | ⛔ | 排障不便 |
| 崩溃后状态恢复（BELOW 残留） | `active-scale.json` + 下次启动清理 | ✅ | kill -9 实测 |
| 命令行接口 | `--list/--scale/--windowed/--tray/--chain/--set/--dump-config/--selftest` 等 | ✅ | |
| 对外 IPC / D-Bus 接口 | 无 | ⛔ | 原版有窗口属性 + 广播消息 |
| 单元/集成测试 | 5 个 CTest（引擎解析编译、热键、截图模板、触控、窗口化+裁剪） | ✅ | |
| 旧实现清理 | 移入 `legacy/v03/`，退出构建 | ✅ | |

---

## G. 效果库差距（最直观的"不够像 Magpie"）

原版 117 个效果，本仓已内置 **34 个**（`Bilinear` / `Bicubic` / `CAS/CAS` / `Deband` / `Lanczos` + 由 `tools/hlsl2glsl.py` 移植的 `Anime4K` 18 个、`CuNNy2` 9 个、`FSR` 2 个）。剩余未移植效果按 Galgame 收益排序：

| 优先 | 效果族 | 数量 | 状态 / 说明 |
|---|---|---|---|
| P0 | Anime4K Restore（S/M/L/UL/VL + Soft 系列） | 10 | ✅ 已移植 |
| P0 | Anime4K Upscale（S/L/UL/VL + Denoise 变体） | 8 | ✅ 已移植 |
| P0 | CuNNy2（4x12/4x16/4x24/veryfast…） | 9 | ✅ 已移植（原版「CuNNy」配方使用 `CuNNy2/CuNNy-4x12-NVL`） |
| P0 | FSR（EASU + RCAS） | 2 | ✅ 已移植 |
| P1 | Anime4K Thin_HQ / Denoise_Bilateral ×3 | 4 | ⛔ 未移植（线条细化与降噪） |
| P1 | Sharpen（LCAS/AdaptiveSharpen/FineSharp/LumaSharpen） | 4 | ⛔ 未移植 |
| P1 | FXAA（3 档）／SMAA（4 档，需 AreaTex/SearchTex） | 7 | ⛔ 未移植 |
| P2 | xBRZ（2x~6x + Freescale） | 7 | ⛔ 未移植（像素游戏） |
| P2 | CRT（Easymode/Geom/Hyllian/Lottes/GTU） | 5 | ⛔ 未移植 |
| P2 | RAVU（26）/ NNEDI3（10）/ NIS（2） | 38 | ⛔ 未移植（移植成本高、galgame 收益低） |

---

## H. 未实现清单（按建议优先级）

1. **输入层稳定性增强**（解决 BUG-001/002，并支持多点触控；portal EIS 方案已验证但因需系统弹窗授权按用户决定撤回，见 `docs/INPUT-CHANNEL-PROBE.md`）。
2. **剩余效果库移植**：P1 组（`Anime4K_Thin_HQ` / `Denoise_Bilateral` / `Sharpen` / `FXAA` / `SMAA`）与 P2 组（`xBRZ` / `CRT` 等）。
3. **前台自动缩放改为配置开关**（当前被 `WS_AUTO_SCALE=1` 环境变量挡住）。
4. **光标相关 4 项**（缩放系数/插值/自动隐藏/速度补偿）—— 需先引入自绘光标。
5. **最终呈现 Stretch 模式**（`ScaleMode::Stretch` + `destRect` 分支）。
6. **多显示器**（按目标窗所在屏输出）。
7. **效果编译缓存**（磁盘缓存，冷启动提速）。
8. **日志落盘 + 轮转**；**单实例**；**截图导出中间 pass**；**效果导入/导出**。
9. 3D 游戏模式、模拟独占全屏、捕获标题栏、便携模式、18 语言 —— 优先级最低。
