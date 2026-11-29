#include "ui_strings.h"

#include <QVector>

#include <cstring>

namespace ws::ui {
namespace {

struct Entry {
    const char* key;
    QString zhHans;
    QString zhHant;
    QString en;
    QString ja;
};

const QVector<Entry>& table()
{
    static const QVector<Entry> entries = {
        {"ok", QStringLiteral("确定"), QStringLiteral("確定"), QStringLiteral("OK"), QStringLiteral("OK")},
        {"cancel", QStringLiteral("取消"), QStringLiteral("取消"), QStringLiteral("Cancel"), QStringLiteral("キャンセル")},
        {"delete", QStringLiteral("删除"), QStringLiteral("刪除"), QStringLiteral("Delete"), QStringLiteral("削除")},
        {"rename", QStringLiteral("重命名"), QStringLiteral("重新命名"), QStringLiteral("Rename"), QStringLiteral("名前を変更")},
        {"create", QStringLiteral("新建"), QStringLiteral("新增"), QStringLiteral("New"), QStringLiteral("新規")},
        {"close", QStringLiteral("关闭"), QStringLiteral("關閉"), QStringLiteral("Close"), QStringLiteral("閉じる")},
        {"none", QStringLiteral("无"), QStringLiteral("無"), QStringLiteral("None"), QStringLiteral("なし")},
        {"custom", QStringLiteral("自定义"), QStringLiteral("自訂"), QStringLiteral("Custom"), QStringLiteral("カスタム")},
        {"refresh", QStringLiteral("刷新"), QStringLiteral("重新整理"), QStringLiteral("Refresh"), QStringLiteral("更新")},
        {"unknownEffect", QStringLiteral("未知效果"), QStringLiteral("未知效果"), QStringLiteral("Unknown effect"), QStringLiteral("不明なエフェクト")},
        {"appName", QStringLiteral("windowScaling"), QStringLiteral("windowScaling"), QStringLiteral("windowScaling"), QStringLiteral("windowScaling")},

        {"nav.home", QStringLiteral("主页"), QStringLiteral("首頁"), QStringLiteral("Home"), QStringLiteral("ホーム")},
        {"nav.modes", QStringLiteral("缩放模式"), QStringLiteral("縮放模式"), QStringLiteral("Scaling modes"), QStringLiteral("スケーリングモード")},
        {"nav.profiles", QStringLiteral("配置档"), QStringLiteral("設定檔"), QStringLiteral("Profiles"), QStringLiteral("プロファイル")},
        {"nav.settings", QStringLiteral("设置"), QStringLiteral("設定"), QStringLiteral("Settings"), QStringLiteral("設定")},
        {"nav.about", QStringLiteral("关于"), QStringLiteral("關於"), QStringLiteral("About"), QStringLiteral("情報")},

        {"home.title", QStringLiteral("主页"), QStringLiteral("首頁"), QStringLiteral("Home"), QStringLiteral("ホーム")},
        {"home.onboarding.title", QStringLiteral("快速开始"), QStringLiteral("快速開始"), QStringLiteral("Quick start"), QStringLiteral("クイックスタート")},
        {"home.onboarding.heading", QStringLiteral("首次使用提示"), QStringLiteral("首次使用提示"), QStringLiteral("Welcome to windowScaling"), QStringLiteral("windowScaling へようこそ")},
        {"home.onboarding.desc",
         QStringLiteral("选择游戏窗口或按快捷键（默认 Ctrl+Alt+M）即可放大；可在「配置档」和「缩放模式」按游戏调整效果链。"),
         QStringLiteral("選擇遊戲視窗或按快捷鍵（預設 Ctrl+Alt+M）即可縮放；可在「設定檔」與「縮放模式」依遊戲調整效果鏈。"),
         QStringLiteral("Pick a window or press the shortcut (default Ctrl+Alt+M) to scale; customize chains per game in Profiles and Scaling modes."),
         QStringLiteral("ウィンドウを選択するかショートカット（既定 Ctrl+Alt+M）で拡大できます。プロファイルとモードでゲーム別に設定可能です。")},
        {"home.onboarding.dismiss", QStringLiteral("知道了"), QStringLiteral("知道了"), QStringLiteral("Got it"), QStringLiteral("了解")},
        {"home.group.scale", QStringLiteral("缩放"), QStringLiteral("縮放"), QStringLiteral("Scaling"), QStringLiteral("スケーリング")},
        {"home.targetWindow", QStringLiteral("目标窗口"), QStringLiteral("目標視窗"), QStringLiteral("Target window"), QStringLiteral("対象ウィンドウ")},
        {"home.scalingMode", QStringLiteral("缩放模式"), QStringLiteral("縮放模式"), QStringLiteral("Scaling mode"), QStringLiteral("スケーリングモード")},
        {"home.scalingMode.desc",
         QStringLiteral("选择当前窗口使用的超分效果链（同步更新对应配置档的缩放模式）"),
         QStringLiteral("選擇目前視窗使用的超解析效果鏈（同步更新對應設定檔的縮放模式）"),
         QStringLiteral("Effect chain used for scaling (updates the matched profile's scaling mode)"),
         QStringLiteral("使用する超解像チェーンを選択（一致するプロファイルの設定に反映）")},
        {"home.foreground", QStringLiteral("前台窗口"), QStringLiteral("前景視窗"), QStringLiteral("Foreground window"), QStringLiteral("フォアグラウンド")},
        {"home.scaleNow", QStringLiteral("立即放大"), QStringLiteral("立即縮放"), QStringLiteral("Scale now"), QStringLiteral("今すぐ拡大")},
        {"home.stop", QStringLiteral("停止"), QStringLiteral("停止"), QStringLiteral("Stop"), QStringLiteral("停止")},
        {"home.scale.desc",
         QStringLiteral("选择目标窗口后立即按当前配置档的效果链放大；缩放期间按 Esc 返回这里。"),
         QStringLiteral("選擇目標視窗後立即依目前設定檔的效果鏈縮放；縮放期間按 Esc 返回。"),
         QStringLiteral("Scale the selected window with the current profile's effect chain. Press Esc while scaling to come back here."),
         QStringLiteral("選択したウィンドウを現在のプロファイルの効果チェーンで拡大します。Esc で戻ります。")},
        {"home.group.activation", QStringLiteral("激活"), QStringLiteral("啟動"), QStringLiteral("Activation"), QStringLiteral("アクティベーション")},
        {"home.activation.desc",
         QStringLiteral("按下快捷键可缩放前台窗口或停止缩放。"),
         QStringLiteral("按下快捷鍵可縮放前景視窗或停止縮放。"),
         QStringLiteral("Press the shortcut to scale or stop scaling the foreground window."),
         QStringLiteral("ショートカットでフォアグラウンドウィンドウの拡大・停止を行います。")},
        {"home.fullscreenShortcut", QStringLiteral("全屏模式缩放快捷键"), QStringLiteral("全螢幕模式縮放快捷鍵"), QStringLiteral("Fullscreen scaling shortcut"), QStringLiteral("フルスクリーン拡大ショートカット")},
        {"home.windowedShortcut", QStringLiteral("窗口模式缩放快捷键"), QStringLiteral("視窗模式縮放快捷鍵"), QStringLiteral("Windowed scaling shortcut"), QStringLiteral("ウィンドウ拡大ショートカット")},
        {"home.autoScale", QStringLiteral("位于前台时自动缩放"), QStringLiteral("位於前景時自動縮放"), QStringLiteral("Auto-scale foreground windows"), QStringLiteral("フォアグラウンド時に自動拡大")},
        {"home.autoScale.desc",
         QStringLiteral("开启后轮询前台窗口并按匹配配置档自动触发缩放"),
         QStringLiteral("開啟後輪詢前景視窗並依符合的設定檔自動觸發縮放"),
         QStringLiteral("Automatically scales matching foreground windows according to their profile"),
         QStringLiteral("一致するプロファイルがフォアグラウンドになると自動で拡大を開始します")},
        {"home.timer", QStringLiteral("定时器"), QStringLiteral("計時器"), QStringLiteral("Timer"), QStringLiteral("タイマー")},
        {"home.timer.delay", QStringLiteral("倒计时时长（秒）"), QStringLiteral("倒數秒數"), QStringLiteral("Countdown (seconds)"), QStringLiteral("カウントダウン（秒）")},
        {"home.timer.start", QStringLiteral("开始"), QStringLiteral("開始"), QStringLiteral("Start"), QStringLiteral("開始")},
        {"home.timer.ready",
         QStringLiteral("就绪：设定秒数后点「开始」倒计时缩放。"),
         QStringLiteral("就緒：設定秒數後點「開始」倒數縮放。"),
         QStringLiteral("Ready: pick a delay and press Start."),
         QStringLiteral("準備完了：秒数を指定して「開始」を押してください。")},
        {"home.timer.running",
         QStringLiteral("%1 秒后缩放前台窗口"),
         QStringLiteral("%1 秒後縮放前景視窗"),
         QStringLiteral("Scaling the foreground window in %1 s"),
         QStringLiteral("%1 秒後にフォアグラウンドを拡大します")},
        {"home.group.toolbar", QStringLiteral("工具栏"), QStringLiteral("工具列"), QStringLiteral("Toolbar"), QStringLiteral("ツールバー")},
        {"home.toolbar.desc",
         QStringLiteral("工具栏位于缩放窗口顶部，提供帧率显示、截图等功能。"),
         QStringLiteral("工具列位於縮放視窗頂部，提供幀率顯示與截圖等功能。"),
         QStringLiteral("The toolbar sits atop the scaled window and offers FPS and screenshots."),
         QStringLiteral("拡大ウィンドウ上部のツールバーで FPS 表示やスクリーンショット操作ができます。")},
        {"home.toolbarToggle", QStringLiteral("工具栏状态切换快捷键"), QStringLiteral("工具列切換快捷鍵"), QStringLiteral("Toolbar toggle shortcut"), QStringLiteral("ツールバー切替ショートカット")},
        {"home.screenshot", QStringLiteral("截图快捷键"), QStringLiteral("截圖快捷鍵"), QStringLiteral("Screenshot shortcut"), QStringLiteral("スクリーンショットショートカット")},
        {"home.screenshotDir", QStringLiteral("截图目录"), QStringLiteral("截圖目錄"), QStringLiteral("Screenshot directory"), QStringLiteral("スクリーンショット保存先")},
        {"home.screenshotDir.ph", QStringLiteral("留空 = ~/Pictures/windowScaling"), QStringLiteral("留空 = ~/Pictures/windowScaling"), QStringLiteral("Empty = ~/Pictures/windowScaling"), QStringLiteral("空欄 = ~/Pictures/windowScaling")},
        {"home.screenshotTemplate", QStringLiteral("文件名模板"), QStringLiteral("檔名範本"), QStringLiteral("Filename template"), QStringLiteral("ファイル名テンプレート")},
        {"home.screenshotTemplate.ph", QStringLiteral("留空 = %PN:20%_%Y%%m%%D%_%H%%M%%S%"), QStringLiteral("留空 = %PN:20%_%Y%%m%%D%_%H%%M%%S%"), QStringLiteral("Empty = %PN:20%_%Y%%m%%D%_%H%%M%%S%"), QStringLiteral("空欄 = %PN:20%_%Y%%m%%D%_%H%%M%%S%")},
        {"home.screenshot.desc", QStringLiteral("支持 %WT% %PN% %Y% %m% %D% %H% %M% %S% %MS%"), QStringLiteral("支援 %WT% %PN% %Y% %m% %D% %H% %M% %S% %MS%"), QStringLiteral("Supports %WT% %PN% %Y% %m% %D% %H% %M% %S% %MS%"), QStringLiteral("%WT% %PN% %Y% %m% %D% %H% %M% %S% %MS% を使用できます")},
        {"home.touch", QStringLiteral("启用触控屏映射"), QStringLiteral("啟用觸控螢幕映射"), QStringLiteral("Enable touchscreen mapping"), QStringLiteral("タッチスクリーンマッピングを有効化")},
        {"home.touch.desc",
         QStringLiteral("支持单指点击/拖拽及双指右键、滚轮与窗口捏合缩放"),
         QStringLiteral("支援單指點擊/拖曳與雙指右鍵、滾輪及視窗捏合縮放"),
         QStringLiteral("Maps single-finger drag and two-finger right-click, scroll, and pinch-zoom"),
         QStringLiteral("1本指ドラッグ、2本指右クリック・スクロール・ピンチ拡大に対応")},
        {"home.group.advanced", QStringLiteral("高级"), QStringLiteral("進階"), QStringLiteral("Advanced"), QStringLiteral("詳細")},
        {"home.allowMaximized", QStringLiteral("允许缩放最大化或全屏的窗口"), QStringLiteral("允許縮放最大化或全螢幕視窗"), QStringLiteral("Allow scaling maximized windows"), QStringLiteral("最大化ウィンドウの拡大を許可")},
        {"home.allowMaximized.desc", QStringLiteral("仅适用于全屏模式缩放"), QStringLiteral("僅適用於全螢幕模式縮放"), QStringLiteral("Fullscreen scaling only"), QStringLiteral("フルスクリーン拡大時のみ有効")},
        {"home.keepScreenOn", QStringLiteral("缩放期间保持屏幕常亮"), QStringLiteral("縮放期間保持螢幕恆亮"), QStringLiteral("Keep the screen on while scaling"), QStringLiteral("拡大中は画面をスリープさせない")},
        {"home.inlineParams", QStringLiteral("内联效果参数"), QStringLiteral("內嵌效果參數"), QStringLiteral("Inline effect parameters"), QStringLiteral("エフェクトパラメータをインライン化")},
        {"home.inlineParams.desc",
         QStringLiteral("稍微提高性能，但每次修改效果的参数都需重新编译该效果"),
         QStringLiteral("略微提升效能，但每次修改效果參數都需重新編譯"),
         QStringLiteral("Slightly faster, but every parameter change recompiles the effect"),
         QStringLiteral("わずかに高速化しますが、パラメータ変更ごとに再コンパイルします")},
        {"home.minFrameRate", QStringLiteral("最小帧率"), QStringLiteral("最小幀率"), QStringLiteral("Minimum frame rate"), QStringLiteral("最小フレームレート")},
        {"home.minFrameRate.desc",
         QStringLiteral("稳定 GPU 频率以减少卡顿，但会导致功耗增加"),
         QStringLiteral("穩定 GPU 時脈以減少卡頓，但會增加耗電"),
         QStringLiteral("Stabilizes GPU clocks at the cost of higher power draw"),
         QStringLiteral("GPU クロックを安定させますが消費電力が増加します")},

        {"modes.title", QStringLiteral("缩放模式"), QStringLiteral("縮放模式"), QStringLiteral("Scaling modes"), QStringLiteral("スケーリングモード")},
        {"modes.new", QStringLiteral("新建缩放模式"), QStringLiteral("新增縮放模式"), QStringLiteral("New scaling mode"), QStringLiteral("新しいスケーリングモード")},
        {"modes.name", QStringLiteral("名称"), QStringLiteral("名稱"), QStringLiteral("Name"), QStringLiteral("名前")},
        {"modes.copyFrom", QStringLiteral("复制自"), QStringLiteral("複製自"), QStringLiteral("Copy from"), QStringLiteral("コピー元")},
        {"modes.deleteTitle", QStringLiteral("确定删除这个缩放模式？"), QStringLiteral("確定刪除此縮放模式？"), QStringLiteral("Delete this scaling mode?"), QStringLiteral("このスケーリングモードを削除しますか？")},
        {"modes.deleteLinked", QStringLiteral("以下配置档正在使用这个缩放模式："), QStringLiteral("以下設定檔正在使用此縮放模式："), QStringLiteral("These profiles use this mode:"), QStringLiteral("次のプロファイルが使用中です：")},
        {"modes.addEffect", QStringLiteral("添加效果"), QStringLiteral("新增效果"), QStringLiteral("Add effect"), QStringLiteral("エフェクトを追加")},
        {"modes.scale", QStringLiteral("缩放"), QStringLiteral("縮放"), QStringLiteral("Scale"), QStringLiteral("スケール")},
        {"modes.params", QStringLiteral("参数"), QStringLiteral("參數"), QStringLiteral("Parameters"), QStringLiteral("パラメータ")},
        {"modes.empty", QStringLiteral("该模式还没有效果，点「添加效果」开始。"), QStringLiteral("此模式尚無效果，請按「新增效果」開始。"), QStringLiteral("No effects yet. Press Add effect to start."), QStringLiteral("エフェクトがありません。「エフェクトを追加」を押してください。")},
        {"modes.scale.type", QStringLiteral("类型"), QStringLiteral("類型"), QStringLiteral("Type"), QStringLiteral("種類")},
        {"modes.fit", QStringLiteral("适应"), QStringLiteral("適應"), QStringLiteral("Fit"), QStringLiteral("フィット")},
        {"modes.fill", QStringLiteral("填充"), QStringLiteral("填滿"), QStringLiteral("Fill"), QStringLiteral("フィル")},
        {"modes.factor", QStringLiteral("倍数"), QStringLiteral("倍率"), QStringLiteral("Factor"), QStringLiteral("倍率")},
        {"modes.absolute", QStringLiteral("绝对像素"), QStringLiteral("絕對像素"), QStringLiteral("Absolute"), QStringLiteral("絶対ピクセル")},
        {"modes.fit.desc", QStringLiteral("指定等比缩放到充满屏幕后的缩放倍数"), QStringLiteral("指定等比縮放到充滿螢幕後的縮放倍率"), QStringLiteral("Fraction of the largest fit"), QStringLiteral("画面に収まる最大サイズに対する倍率")},
        {"modes.fill.desc", QStringLiteral("充满屏幕，画面可能被拉伸"), QStringLiteral("填滿螢幕，畫面可能拉伸"), QStringLiteral("Fills the screen, may stretch"), QStringLiteral("画面いっぱいに拡大（アスペクト比変更あり）")},
        {"modes.factor.desc", QStringLiteral("指定相对于输入图像的缩放倍数"), QStringLiteral("指定相對於輸入影像的縮放倍率"), QStringLiteral("Scale factor relative to the input"), QStringLiteral("入力画像に対する拡大倍率")},
        {"modes.absolute.desc", QStringLiteral("指定缩放后的尺寸"), QStringLiteral("指定縮放後的尺寸"), QStringLiteral("Target size in pixels"), QStringLiteral("出力サイズをピクセル指定")},
        {"modes.widthFactor", QStringLiteral("宽（缩放倍数）"), QStringLiteral("寬（縮放倍率）"), QStringLiteral("Width (factor)"), QStringLiteral("幅（倍率）")},
        {"modes.heightFactor", QStringLiteral("高（缩放倍数）"), QStringLiteral("高（縮放倍率）"), QStringLiteral("Height (factor)"), QStringLiteral("高さ（倍率）")},
        {"modes.widthPixels", QStringLiteral("宽（像素）"), QStringLiteral("寬（像素）"), QStringLiteral("Width (px)"), QStringLiteral("幅（px）")},
        {"modes.heightPixels", QStringLiteral("高（像素）"), QStringLiteral("高（像素）"), QStringLiteral("Height (px)"), QStringLiteral("高さ（px）")},
        {"modes.noParams", QStringLiteral("该效果没有可调参数。"), QStringLiteral("此效果沒有可調參數。"), QStringLiteral("This effect has no parameters."), QStringLiteral("調整可能なパラメータはありません。")},
        {"modes.effectMissing", QStringLiteral("未找到效果文件"), QStringLiteral("找不到效果檔案"), QStringLiteral("Effect file not found"), QStringLiteral("エフェクトファイルが見つかりません")},
        {"modes.effectCount", QStringLiteral("%1 个效果"), QStringLiteral("%1 個效果"), QStringLiteral("%1 effects"), QStringLiteral("%1 個のエフェクト")},
        {"modes.groupOther", QStringLiteral("其它"), QStringLiteral("其他"), QStringLiteral("Other"), QStringLiteral("その他")},
        {"modes.description", QStringLiteral("描述"), QStringLiteral("描述"), QStringLiteral("Description"), QStringLiteral("説明")},
        {"modes.description.ph",
         QStringLiteral("可选：适用场景说明（显示在模式列表第二行）"),
         QStringLiteral("選填：適用情境說明（顯示於模式列表第二行）"),
         QStringLiteral("Optional: when to use this mode (shown as the second line)"),
         QStringLiteral("任意：用途の説明（リストの2行目に表示）")},
        {"modes.restoreBuiltin", QStringLiteral("恢复内置预设"), QStringLiteral("還原內建預設"), QStringLiteral("Restore built-in presets"), QStringLiteral("既定プリセットを復元")},
        {"modes.restoreConfirm",
         QStringLiteral("用内置社区预设替换当前缩放模式列表？\n\n"
                        "当前列表里的自定义模式会被移除；配置档与其它设置不受影响"),
         QStringLiteral("確定以內建社群預設取代目前縮放模式列表？\n\n"
                        "目前的自訂模式將會移除；設定檔與其他設定不受影響"),
         QStringLiteral("Replace the current scaling modes with the built-in community "
                        "presets?\n\nCustom modes in the list are removed; profiles and other "
                        "settings are untouched"),
         QStringLiteral("現在のスケーリングモードを内蔵プリセットで置き換えますか？\n\n"
                        "カスタムモードは削除されますが、プロファイルや他設定は保持されます。")},
        {"modes.restoreDone", QStringLiteral("已恢复内置预设：共 %1 条"), QStringLiteral("已還原內建預設：共 %1 項"), QStringLiteral("Built-in presets restored: %1 modes"), QStringLiteral("既定プリセットを復元しました（%1 件）")},
        {"modes.export", QStringLiteral("导出"), QStringLiteral("匯出"), QStringLiteral("Export"), QStringLiteral("エクスポート")},
        {"modes.import", QStringLiteral("导入"), QStringLiteral("匯入"), QStringLiteral("Import"), QStringLiteral("インポート")},
        {"modes.importDone", QStringLiteral("已导入并合并 %1 个缩放模式"), QStringLiteral("已匯入並合併 %1 個縮放模式"), QStringLiteral("Imported and merged %1 scaling modes"), QStringLiteral("%1 件のスケーリングモードを取り込みました")},
        {"modes.setDefault", QStringLiteral("设为默认模式"), QStringLiteral("設為預設模式"), QStringLiteral("Set as default"), QStringLiteral("デフォルトに設定")},
        {"modes.defaultBadge", QStringLiteral("[默认]"), QStringLiteral("[預設]"), QStringLiteral("[Default]"), QStringLiteral("[既定]")},

        {"profiles.title", QStringLiteral("配置档"), QStringLiteral("設定檔"), QStringLiteral("Profiles"), QStringLiteral("プロファイル")},
        {"profiles.new", QStringLiteral("新建配置"), QStringLiteral("新增設定"), QStringLiteral("New profile"), QStringLiteral("新しいプロファイル")},
        {"profiles.deleteTitle", QStringLiteral("确定删除此配置档？"), QStringLiteral("確定刪除此設定檔？"), QStringLiteral("Delete this profile?"), QStringLiteral("このプロファイルを削除しますか？")},
        {"profiles.name", QStringLiteral("名称"), QStringLiteral("名稱"), QStringLiteral("Name"), QStringLiteral("名前")},
        {"profiles.group.general", QStringLiteral("常规"), QStringLiteral("一般"), QStringLiteral("General"), QStringLiteral("全般")},
        {"profiles.scalingMode", QStringLiteral("缩放模式"), QStringLiteral("縮放模式"), QStringLiteral("Scaling mode"), QStringLiteral("スケーリングモード")},
        {"profiles.autoScale", QStringLiteral("位于前台时自动缩放"), QStringLiteral("位於前景時自動縮放"), QStringLiteral("Scale automatically when foreground"), QStringLiteral("フォアグラウンド時の自動拡大")},
        {"profiles.autoScale.disabled", QStringLiteral("禁用"), QStringLiteral("停用"), QStringLiteral("Disabled"), QStringLiteral("無効")},
        {"profiles.autoScale.fullscreen", QStringLiteral("全屏模式缩放"), QStringLiteral("全螢幕模式縮放"), QStringLiteral("Fullscreen scaling"), QStringLiteral("フルスクリーン拡大")},
        {"profiles.autoScale.windowed", QStringLiteral("窗口模式缩放"), QStringLiteral("視窗模式縮放"), QStringLiteral("Windowed scaling"), QStringLiteral("ウィンドウ拡大")},
        {"profiles.initialScale", QStringLiteral("初始窗口化倍率"), QStringLiteral("初始視窗化倍率"), QStringLiteral("Initial windowed scale"), QStringLiteral("ウィンドウ初期倍率")},
        {"profiles.initialScale.auto", QStringLiteral("自动"), QStringLiteral("自動"), QStringLiteral("Auto"), QStringLiteral("自動")},
        {"profiles.outputAlignment", QStringLiteral("输出画面位置"), QStringLiteral("輸出畫面位置"), QStringLiteral("Output alignment"), QStringLiteral("出力画面の配置")},
        {"profiles.align.topLeft", QStringLiteral("左上角"), QStringLiteral("左上角"), QStringLiteral("Top left"), QStringLiteral("左上")},
        {"profiles.align.topCenter", QStringLiteral("顶部居中"), QStringLiteral("上方置中"), QStringLiteral("Top center"), QStringLiteral("上中央")},
        {"profiles.align.topRight", QStringLiteral("右上角"), QStringLiteral("右上角"), QStringLiteral("Top right"), QStringLiteral("右上")},
        {"profiles.align.left", QStringLiteral("左对齐"), QStringLiteral("靠左"), QStringLiteral("Left"), QStringLiteral("左")},
        {"profiles.align.center", QStringLiteral("居中"), QStringLiteral("置中"), QStringLiteral("Center"), QStringLiteral("中央")},
        {"profiles.align.right", QStringLiteral("右对齐"), QStringLiteral("靠右"), QStringLiteral("Right"), QStringLiteral("右")},
        {"profiles.align.bottomLeft", QStringLiteral("左下角"), QStringLiteral("左下角"), QStringLiteral("Bottom left"), QStringLiteral("左下")},
        {"profiles.align.bottomCenter", QStringLiteral("底部居中"), QStringLiteral("底部置中"), QStringLiteral("Bottom center"), QStringLiteral("下中央")},
        {"profiles.align.bottomRight", QStringLiteral("右下角"), QStringLiteral("右下角"), QStringLiteral("Bottom right"), QStringLiteral("右下")},
        {"profiles.scaleMode", QStringLiteral("显示缩放方式"), QStringLiteral("顯示縮放方式"), QStringLiteral("Display stretch mode"), QStringLiteral("表示スケーリング方式")},
        {"profiles.scaleMode.fit", QStringLiteral("等比适应（黑边）"), QStringLiteral("等比適應（留黑邊）"), QStringLiteral("Fit (letterbox)"), QStringLiteral("アスペクト比維持")},
        {"profiles.scaleMode.integer", QStringLiteral("整数倍像素对齐"), QStringLiteral("整數倍像素對齊"), QStringLiteral("Integer scaling"), QStringLiteral("整数倍スケーリング")},
        {"profiles.scaleMode.stretch", QStringLiteral("拉伸填满屏幕"), QStringLiteral("拉伸填滿螢幕"), QStringLiteral("Stretch to fill"), QStringLiteral("画面いっぱいに引き伸ばす")},
        {"profiles.multiMonitor", QStringLiteral("多显示器范围"), QStringLiteral("多顯示器範圍"), QStringLiteral("Multi-monitor span"), QStringLiteral("マルチモニター範囲")},
        {"profiles.multiMonitor.closest", QStringLiteral("目标窗口所在屏幕"), QStringLiteral("目標視窗所在螢幕"), QStringLiteral("Monitor containing target window"), QStringLiteral("対象ウィンドウのあるモニター")},
        {"profiles.multiMonitor.intersected", QStringLiteral("横跨所有相交屏幕"), QStringLiteral("橫跨所有相交螢幕"), QStringLiteral("All intersected monitors"), QStringLiteral("交差するすべてのモニター")},
        {"profiles.multiMonitor.all", QStringLiteral("跨越全部显示器"), QStringLiteral("跨越全部顯示器"), QStringLiteral("All monitors"), QStringLiteral("すべてのモニター")},
        {"profiles.3dGameMode", QStringLiteral("3D 游戏鼠标限制模式"), QStringLiteral("3D 遊戲滑鼠限制模式"), QStringLiteral("3D game cursor confinement"), QStringLiteral("3D ゲームカーソル制限モード")},
        {"profiles.3dGameMode.desc", QStringLiteral("将光标活动范围约束在源窗口内"), QStringLiteral("將游標活動範圍限制於來源視窗內"), QStringLiteral("Confines the pointer inside the source window area"), QStringLiteral("ポインタの移動範囲を元ウィンドウ領域内に制限します")},
        {"profiles.group.source", QStringLiteral("源窗口"), QStringLiteral("來源視窗"), QStringLiteral("Source window"), QStringLiteral("ソースウィンドウ")},
        {"profiles.cropping", QStringLiteral("自定义裁剪"), QStringLiteral("自訂裁切"), QStringLiteral("Custom cropping"), QStringLiteral("カスタムクロップ")},
        {"profiles.cropping.desc", QStringLiteral("单位为像素，裁剪结果精确参与等比计算"), QStringLiteral("單位為像素，裁切結果精確參與等比計算"), QStringLiteral("In pixels; the crop feeds the fit computation"), QStringLiteral("ピクセル単位。クロップ領域に基づき拡大計算を行います")},
        {"profiles.left", QStringLiteral("左"), QStringLiteral("左"), QStringLiteral("Left"), QStringLiteral("左")},
        {"profiles.top", QStringLiteral("上"), QStringLiteral("上"), QStringLiteral("Top"), QStringLiteral("上")},
        {"profiles.right", QStringLiteral("右"), QStringLiteral("右"), QStringLiteral("Right"), QStringLiteral("右")},
        {"profiles.bottom", QStringLiteral("下"), QStringLiteral("下"), QStringLiteral("Bottom"), QStringLiteral("下")},
        {"profiles.pixels", QStringLiteral("像素"), QStringLiteral("像素"), QStringLiteral("px"), QStringLiteral("px")},
        {"profiles.captureTitleBar", QStringLiteral("捕获标题栏"), QStringLiteral("擷取標題列"), QStringLiteral("Capture title bar"), QStringLiteral("タイトルバーを含める")},
        {"profiles.dupMode", QStringLiteral("重复帧检测"), QStringLiteral("重複幀偵測"), QStringLiteral("Duplicate frame detection"), QStringLiteral("重複フレーム検出")},
        {"profiles.dupMode.dynamic", QStringLiteral("动态检测（推荐）"), QStringLiteral("動態偵測（推薦）"), QStringLiteral("Dynamic (recommended)"), QStringLiteral("動的（推奨）")},
        {"profiles.dupMode.always", QStringLiteral("总是跳过重复帧"), QStringLiteral("總是略過重複幀"), QStringLiteral("Always check"), QStringLiteral("常にチェック")},
        {"profiles.dupMode.never", QStringLiteral("从不跳过"), QStringLiteral("從不略過"), QStringLiteral("Never check"), QStringLiteral("チェックしない")},
        {"profiles.group.cursor", QStringLiteral("光标"), QStringLiteral("游標"), QStringLiteral("Cursor"), QStringLiteral("カーソル")},
        {"profiles.drawCursor", QStringLiteral("自绘高清光标叠加"), QStringLiteral("自繪高解析游標疊加"), QStringLiteral("Draw scaled cursor overlay"), QStringLiteral("カーソルを拡大オーバーレイ描画")},
        {"profiles.cursorScale", QStringLiteral("光标缩放倍率"), QStringLiteral("游標縮放倍率"), QStringLiteral("Cursor scale"), QStringLiteral("カーソル倍率")},
        {"profiles.cursorScale.auto", QStringLiteral("自动（跟随画面）"), QStringLiteral("自動（跟隨畫面）"), QStringLiteral("Auto (match content)"), QStringLiteral("自動（画面に合わせる）")},
        {"profiles.cursorInterp", QStringLiteral("光标插值方式"), QStringLiteral("游標內插方式"), QStringLiteral("Cursor interpolation"), QStringLiteral("カーソル補間方式")},
        {"profiles.cursorInterp.nearest", QStringLiteral("邻近点（锐利）"), QStringLiteral("鄰近點（銳利）"), QStringLiteral("Nearest"), QStringLiteral("ニアレストネイバー")},
        {"profiles.cursorInterp.bilinear", QStringLiteral("双线性（平滑）"), QStringLiteral("雙線性（平滑）"), QStringLiteral("Bilinear"), QStringLiteral("バイリニア")},
        {"profiles.adjustCursorSpeed", QStringLiteral("按缩放比例调整光标速度"), QStringLiteral("依縮放比例調整游標速度"), QStringLiteral("Adjust cursor speed while scaled"), QStringLiteral("拡大率に合わせてカーソル速度を調整")},
        {"profiles.autoHideCursor", QStringLiteral("静止自动隐藏光标"), QStringLiteral("靜止自動隱藏游標"), QStringLiteral("Auto-hide idle cursor"), QStringLiteral("無操作時にカーソルを自動非表示")},
        {"profiles.group.performance", QStringLiteral("性能"), QStringLiteral("效能"), QStringLiteral("Performance"), QStringLiteral("パフォーマンス")},
        {"profiles.frameRateLimit", QStringLiteral("帧率限制"), QStringLiteral("幀率限制"), QStringLiteral("Frame rate limit"), QStringLiteral("フレームレート制限")},
        {"profiles.maxFrameRate", QStringLiteral("最大帧率"), QStringLiteral("最大幀率"), QStringLiteral("Max frame rate"), QStringLiteral("最大フレームレート")},
        {"profiles.group.match", QStringLiteral("匹配规则"), QStringLiteral("比對規則"), QStringLiteral("Matching rules"), QStringLiteral("一致ルール")},
        {"profiles.classRule", QStringLiteral("窗口类名（WM_CLASS）"), QStringLiteral("視窗類別名稱（WM_CLASS）"), QStringLiteral("Window class (WM_CLASS)"), QStringLiteral("ウィンドウクラス（WM_CLASS）")},
        {"profiles.pathRule", QStringLiteral("进程名"), QStringLiteral("處理程序名稱"), QStringLiteral("Process name"), QStringLiteral("プロセス名")},
        {"profiles.match.desc", QStringLiteral("两项都匹配才命中，支持 * 通配；未命中时使用第一个配置档"), QStringLiteral("兩項都符合才套用，支援 * 萬用字元；未命中時使用第一個設定檔"), QStringLiteral("Both rules must match; * wildcards allowed. Falls back to the first profile"), QStringLiteral("両方に一致すると適用（* ワイルドカード可）。一致しない場合は先頭を使用")},
        {"profiles.defaultMatchHint", QStringLiteral("默认配置档对所有未单独匹配的游戏/窗口生效（请新建配置档以设置按窗口规则）"), QStringLiteral("預設設定檔對所有未單獨比對的遊戲/視窗生效（請新增設定檔以設定依視窗規則）"), QStringLiteral("Default profile applies to all unmatched windows (create a new profile for per-game rules)"), QStringLiteral("既定プロファイルは個別に一致しないすべてのウィンドウに適用されます")},
        {"profiles.fillFromForeground", QStringLiteral("从当前前台窗口填入"), QStringLiteral("從目前前景視窗填入"), QStringLiteral("Fill from foreground window"), QStringLiteral("フォアグラウンドウィンドウから取得")},
        {"profiles.matched", QStringLiteral("当前前台窗口命中的配置档：%1"), QStringLiteral("目前前景視窗符合的設定檔：%1"), QStringLiteral("Profile matched by the foreground window: %1"), QStringLiteral("現在のフォアグラウンドに一致するプロファイル：%1")},

        {"settings.title", QStringLiteral("设置"), QStringLiteral("設定"), QStringLiteral("Settings"), QStringLiteral("設定")},
        {"settings.group.general", QStringLiteral("常规"), QStringLiteral("一般"), QStringLiteral("General"), QStringLiteral("全般")},
        {"settings.language", QStringLiteral("语言"), QStringLiteral("語言"), QStringLiteral("Language"), QStringLiteral("言語")},
        {"settings.language.desc", QStringLiteral("只影响界面文案，配置档与效果不受影响"), QStringLiteral("只影響介面文字，設定檔與效果不受影響"), QStringLiteral("Affects UI text only"), QStringLiteral("UI 表示のみ変更され、設定や効果には影響しません")},
        {"settings.theme", QStringLiteral("主题"), QStringLiteral("佈景主題"), QStringLiteral("Theme"), QStringLiteral("テーマ")},
        {"settings.theme.system", QStringLiteral("跟随系统"), QStringLiteral("跟隨系統"), QStringLiteral("Follow system"), QStringLiteral("システムに従う")},
        {"settings.theme.light", QStringLiteral("浅色"), QStringLiteral("淺色"), QStringLiteral("Light"), QStringLiteral("ライト")},
        {"settings.theme.dark", QStringLiteral("深色"), QStringLiteral("深色"), QStringLiteral("Dark"), QStringLiteral("ダーク")},
        {"settings.showTray", QStringLiteral("在系统托盘上显示应用程序"), QStringLiteral("在系統匣顯示應用程式"), QStringLiteral("Show the application in the system tray"), QStringLiteral("システムトレイにアイコンを表示")},
        {"settings.showTray.desc", QStringLiteral("主窗口被关闭后将在后台继续运行"), QStringLiteral("主視窗關閉後將在背景繼續執行"), QStringLiteral("Keeps running in the background after the window is closed"), QStringLiteral("ウィンドウを閉じた後もバックグラウンドで動作します")},
        {"settings.launchAtStartup", QStringLiteral("开机自动启动"), QStringLiteral("開機自動啟動"), QStringLiteral("Launch at startup"), QStringLiteral("ログイン時に自動起動")},
        {"settings.launchAtStartup.desc", QStringLiteral("写入 XDG autostart 桌面启动项（--tray）"), QStringLiteral("寫入 XDG autostart 桌面啟動項目（--tray）"), QStringLiteral("Writes an XDG autostart .desktop entry (--tray)"), QStringLiteral("XDG autostart エントリ（--tray）を登録します")},
        {"settings.configDir", QStringLiteral("配置文件位置"), QStringLiteral("設定檔位置"), QStringLiteral("Configuration location"), QStringLiteral("設定ファイルの場所")},
        {"settings.openConfigDir", QStringLiteral("打开配置目录"), QStringLiteral("開啟設定目錄"), QStringLiteral("Open config directory"), QStringLiteral("設定フォルダを開く")},
        {"settings.logDir", QStringLiteral("日志目录"), QStringLiteral("紀錄檔目錄"), QStringLiteral("Log directory"), QStringLiteral("ログフォルダ")},
        {"settings.openLogDir", QStringLiteral("打开日志目录"), QStringLiteral("開啟紀錄目錄"), QStringLiteral("Open log directory"), QStringLiteral("ログフォルダを開く")},
        {"settings.portable", QStringLiteral("便携模式"), QStringLiteral("可攜模式"), QStringLiteral("Portable mode"), QStringLiteral("ポータブルモード")},
        {"settings.portable.desc", QStringLiteral("将配置、日志与着色器缓存放在程序旁 portable 目录"), QStringLiteral("將設定、紀錄與著色器快取存於程式旁 portable 目錄"), QStringLiteral("Stores config, logs, and shader cache in ./portable next to the binary"), QStringLiteral("設定・ログ・シェーダーキャッシュを実行ファイル横の portable に保存")},
        {"settings.shaderCache", QStringLiteral("着色器磁盘缓存"), QStringLiteral("著色器磁碟快取"), QStringLiteral("Shader disk cache"), QStringLiteral("シェーダーディスクキャッシュ")},
        {"settings.shaderCache.summary", QStringLiteral("%1 项（%2 KiB）"), QStringLiteral("%1 項（%2 KiB）"), QStringLiteral("%1 entries (%2 KiB)"), QStringLiteral("%1 件（%2 KiB）")},
        {"settings.clearShaderCache", QStringLiteral("清空缓存"), QStringLiteral("清除快取"), QStringLiteral("Clear cache"), QStringLiteral("キャッシュを削除")},

        {"about.title", QStringLiteral("关于"), QStringLiteral("關於"), QStringLiteral("About"), QStringLiteral("情報")},
        {"about.version", QStringLiteral("版本"), QStringLiteral("版本"), QStringLiteral("Version"), QStringLiteral("バージョン")},
        {"about.glRenderer", QStringLiteral("GL 渲染器"), QStringLiteral("GL 算繪器"), QStringLiteral("GL renderer"), QStringLiteral("GL レンダラー")},
        {"about.captureMethod", QStringLiteral("捕获方式"), QStringLiteral("擷取方式"), QStringLiteral("Capture method"), QStringLiteral("キャプチャ方式")},
        {"about.captureMethodValue", QStringLiteral("XComposite + MIT-SHM（XDamage 门控）"), QStringLiteral("XComposite + MIT-SHM（XDamage 門控）"), QStringLiteral("XComposite + MIT-SHM (XDamage gated)"), QStringLiteral("XComposite + MIT-SHM (XDamage gated)")},
        {"about.effectCount", QStringLiteral("效果数量"), QStringLiteral("效果數量"), QStringLiteral("Effects"), QStringLiteral("エフェクト数")},
        {"about.effectDir", QStringLiteral("效果目录"), QStringLiteral("效果目錄"), QStringLiteral("Effects directory"), QStringLiteral("エフェクトフォルダ")},
        {"about.unknown", QStringLiteral("未检测"), QStringLiteral("未偵測"), QStringLiteral("Not detected"), QStringLiteral("未検出")},
        {"about.scanTime", QStringLiteral("扫描耗时"), QStringLiteral("掃描耗時"), QStringLiteral("Scan time"), QStringLiteral("スキャン時間")},

        {"tray.window", QStringLiteral("主窗口"), QStringLiteral("主視窗"), QStringLiteral("Main window"), QStringLiteral("メインウィンドウ")},
        {"tray.scaleNow", QStringLiteral("立即放大"), QStringLiteral("立即縮放"), QStringLiteral("Scale now"), QStringLiteral("今すぐ拡大")},
        {"tray.stop", QStringLiteral("停止"), QStringLiteral("停止"), QStringLiteral("Stop"), QStringLiteral("停止")},
        {"tray.quit", QStringLiteral("退出"), QStringLiteral("結束"), QStringLiteral("Quit"), QStringLiteral("終了")},
        {"tray.hint", QStringLiteral("windowScaling"), QStringLiteral("windowScaling"), QStringLiteral("windowScaling"), QStringLiteral("windowScaling")},

        {"msg.noWindow", QStringLiteral("没有可缩放的窗口"), QStringLiteral("沒有可縮放的視窗"), QStringLiteral("No scalable window found"), QStringLiteral("拡大可能なウィンドウが見つかりません")},
        {"msg.scaleFailed", QStringLiteral("放大失败：%1"), QStringLiteral("縮放失敗：%1"), QStringLiteral("Scaling failed: %1"), QStringLiteral("拡大に失敗：%1")},
        {"msg.configError", QStringLiteral("配置读取失败：%1"), QStringLiteral("設定讀取失敗：%1"), QStringLiteral("Failed to read config: %1"), QStringLiteral("設定の読み込みに失敗：%1")},
        {"msg.nameTaken", QStringLiteral("名称已存在"), QStringLiteral("名稱已存在"), QStringLiteral("Name already in use"), QStringLiteral("その名前は既に使われています")},
        {"msg.needName", QStringLiteral("名称不能为空"), QStringLiteral("名稱不可為空"), QStringLiteral("Name must not be empty"), QStringLiteral("名前を入力してください")},
        {"msg.pressKeys", QStringLiteral("请按下快捷键…"), QStringLiteral("請按下快捷鍵…"), QStringLiteral("Press a shortcut…"), QStringLiteral("ショートカットを入力…")},
        {"msg.shortcutHint", QStringLiteral("支持 Ctrl / Alt / Shift / Meta 组合；Backspace 清除，Esc 取消"), QStringLiteral("支援 Ctrl / Alt / Shift / Meta 組合；Backspace 清除，Esc 取消"), QStringLiteral("Ctrl / Alt / Shift / Meta supported; Backspace clears, Esc cancels"), QStringLiteral("Ctrl / Alt / Shift / Meta に対応（Backspace で消去、Esc でキャンセル）")},
        {"msg.lastProfile", QStringLiteral("不能删除唯一的配置档"), QStringLiteral("無法刪除唯一的設定檔"), QStringLiteral("Cannot delete the only profile"), QStringLiteral("唯一のプロファイルは削除できません")},
        {"msg.lastMode", QStringLiteral("不能删除唯一的缩放模式"), QStringLiteral("無法刪除唯一的縮放模式"), QStringLiteral("Cannot delete the only scaling mode"), QStringLiteral("唯一のモードは削除できません")},
    };
    return entries;
}

QString g_language = QStringLiteral("zh-hans");

} // namespace

void setLanguage(const QString& language)
{
    const QString lower = language.trimmed().toLower();
    if (lower == QLatin1String("en") || lower == QLatin1String("zh-hant")
        || lower == QLatin1String("ja")) {
        g_language = lower;
    } else {
        g_language = QStringLiteral("zh-hans");
    }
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
    for (const Entry& entry : table()) {
        if (std::strcmp(entry.key, key) == 0) {
            if (g_language == QLatin1String("en")) {
                return entry.en;
            }
            if (g_language == QLatin1String("zh-hant")) {
                return entry.zhHant;
            }
            if (g_language == QLatin1String("ja")) {
                return entry.ja;
            }
            return entry.zhHans;
        }
    }
    return QString::fromUtf8(key);
}

} // namespace ws::ui
