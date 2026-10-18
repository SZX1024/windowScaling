#include "shortcuts.h"

#include <QCoreApplication>
#include <QPair>
#include <QSocketNotifier>

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>

#include <cstdio>
#include <cstdlib>

namespace {

using Display = _XDisplay;

//! 只在 grab/unGrab 期间接管；X 错误是异步的，所以每次都要 XSync 才读得到。
int g_grabError = 0;

int grabErrorHandler(Display*, XErrorEvent* event)
{
    g_grabError = event->error_code;
    return 0;
}

const KeySym kAltSyms[] = {XK_Alt_L, XK_Alt_R};
const KeySym kSuperSyms[] = {XK_Super_L, XK_Super_R, XK_Meta_L, XK_Meta_R};
const KeySym kLockSyms[] = {XK_Caps_Lock, XK_Num_Lock, XK_Scroll_Lock};

//! 修饰键映射里第一个包含给定 keysym 的修饰位（实现不依赖 Mod1=Alt / Mod4=Super 的假设）。
unsigned int modifierMaskFor(Display* dpy, const KeySym* syms, int count, unsigned int fallback)
{
    if (!dpy) {
        return fallback;
    }
    XModifierKeymap* map = XGetModifierMapping(dpy);
    if (!map) {
        return fallback;
    }
    unsigned int result = fallback;
    bool found = false;
    for (int mod = 0; mod < 8 && !found; ++mod) {
        for (int k = 0; k < map->max_keypermod && !found; ++k) {
            const KeyCode kc = map->modifiermap[mod * map->max_keypermod + k];
            if (kc == 0) {
                continue;
            }
            const KeySym sym = XkbKeycodeToKeysym(dpy, kc, 0, 0);
            for (int i = 0; i < count; ++i) {
                if (sym == syms[i]) {
                    result = 1u << mod;
                    found = true;
                    break;
                }
            }
        }
    }
    XFreeModifiermap(map);
    return result;
}

//! 全部锁修饰位（CapsLock / NumLock / ScrollLock）的并集，用于生成抓取变体。
unsigned int lockMasksFor(Display* dpy)
{
    unsigned int masks = 0;
    for (const KeySym sym : kLockSyms) {
        const unsigned int mask = modifierMaskFor(dpy, &sym, 1, 0);
        masks |= mask;
    }
    return masks;
}

//! 枚举 mask 的所有子集（含 0），用于 NumLock/CapsLock 的 2^n 种组合。
QVector<unsigned int> submaskVariants(unsigned int masks)
{
    QVector<unsigned int> variants;
    unsigned int current = masks;
    while (true) {
        variants.append(current);
        if (current == 0) {
            break;
        }
        current = (current - 1) & masks;
    }
    return variants;
}

const QHash<QString, KeySym>& keyAliases()
{
    static const QHash<QString, KeySym> aliases = {
        {QStringLiteral("printscreen"), XK_Print}, {QStringLiteral("print"), XK_Print},
        {QStringLiteral("prtsc"), XK_Print},       {QStringLiteral("esc"), XK_Escape},
        {QStringLiteral("escape"), XK_Escape},     {QStringLiteral("enter"), XK_Return},
        {QStringLiteral("return"), XK_Return},     {QStringLiteral("space"), XK_space},
        {QStringLiteral("tab"), XK_Tab},           {QStringLiteral("backspace"), XK_BackSpace},
        {QStringLiteral("delete"), XK_Delete},     {QStringLiteral("del"), XK_Delete},
        {QStringLiteral("insert"), XK_Insert},     {QStringLiteral("home"), XK_Home},
        {QStringLiteral("end"), XK_End},           {QStringLiteral("pageup"), XK_Prior},
        {QStringLiteral("pagedown"), XK_Next},     {QStringLiteral("up"), XK_Up},
        {QStringLiteral("down"), XK_Down},         {QStringLiteral("left"), XK_Left},
        {QStringLiteral("right"), XK_Right},       {QStringLiteral("pause"), XK_Pause},
        {QStringLiteral("menu"), XK_Menu},
    };
    return aliases;
}

bool isModifierName(const QString& token)
{
    const QString lower = token.trimmed().toLower();
    return lower == QLatin1String("ctrl") || lower == QLatin1String("control")
        || lower == QLatin1String("alt") || lower == QLatin1String("mod1")
        || lower == QLatin1String("shift") || lower == QLatin1String("super")
        || lower == QLatin1String("meta") || lower == QLatin1String("win")
        || lower == QLatin1String("cmd") || lower == QLatin1String("mod4");
}

KeySym keysymForName(const QString& token)
{
    const QString trimmed = token.trimmed();
    if (trimmed.isEmpty()) {
        return NoSymbol;
    }
    const auto alias = keyAliases().constFind(trimmed.toLower());
    if (alias != keyAliases().constEnd()) {
        return alias.value();
    }
    const QByteArray asIs = trimmed.toUtf8();
    KeySym sym = XStringToKeysym(asIs.constData());
    if (sym != NoSymbol) {
        return sym;
    }
    const QByteArray upper = trimmed.toUpper().toUtf8();
    return XStringToKeysym(upper.constData());
}

int g_selftestFails = 0;

void check(bool ok, const char* what, const QString& detail)
{
    std::printf("%s  %-56s %s\n", ok ? "PASS" : "FAIL", what, detail.toUtf8().constData());
    std::fflush(stdout);
    if (!ok) {
        ++g_selftestFails;
    }
}

void info(const char* what, const QString& detail)
{
    std::printf("INFO  %-56s %s\n", what, detail.toUtf8().constData());
    std::fflush(stdout);
}

QString describe(const ws::ShortcutRegistration& reg)
{
    return QStringLiteral("mods=0x%1 keycode=%2 %3")
        .arg(reg.modifiers, 0, 16)
        .arg(reg.keycode)
        .arg(reg.ok() ? QStringLiteral("ok") : reg.error);
}

//! 从注册结果里挑名字对应的那一条。
const ws::ShortcutRegistration* findReg(const QVector<ws::ShortcutRegistration>& regs,
                                        const QString& name)
{
    for (const ws::ShortcutRegistration& reg : regs) {
        if (reg.name == name) {
            return &reg;
        }
    }
    return nullptr;
}

} // namespace

namespace ws {

Shortcuts::Shortcuts(QObject* parent)
    : QObject(parent)
{
}

Shortcuts::~Shortcuts()
{
    close();
}

int Shortcuts::fd() const
{
    return m_dpy ? ConnectionNumber(m_dpy) : -1;
}

bool Shortcuts::open()
{
    if (m_dpy) {
        return true;
    }
    m_dpy = XOpenDisplay(nullptr);
    if (!m_dpy) {
        return false;
    }
    m_root = DefaultRootWindow(m_dpy);
    m_lockMask = lockMasksFor(m_dpy);
    m_notifier = new QSocketNotifier(ConnectionNumber(m_dpy), QSocketNotifier::Read, this);
    //! 这是旧实现唯一缺的一环：把 X 连接的可读事件真正读出来。
    connect(m_notifier, &QSocketNotifier::activated, this, [this] { readEvents(); });
    return true;
}

void Shortcuts::close()
{
    // notifier 先摘（哪怕 Display 已经关掉）：顺序反了就会在已关闭的 fd 上继续派发（DEBT-002）。
    if (m_notifier) {
        m_notifier->setEnabled(false);
        delete m_notifier;
        m_notifier = nullptr;
    }
    if (!m_dpy) {
        return;
    }
    ungrabAll();
    XSync(m_dpy, False);
    XCloseDisplay(m_dpy);
    m_dpy = nullptr;
    m_root = 0;
    m_regs.clear();
    m_repeatGuard.clear();
}

void Shortcuts::ungrabAll()
{
    if (!m_dpy) {
        return;
    }
    const QVector<unsigned int> variants = submaskVariants(m_lockMask);
    for (const ShortcutRegistration& reg : m_regs) {
        if (!reg.ok()) {
            continue;
        }
        for (const unsigned int extra : variants) {
            XUngrabKey(m_dpy, reg.keycode, reg.modifiers | extra, m_root);
        }
    }
    m_regs.clear();
    m_repeatGuard.clear();
    XSync(m_dpy, False);
}

bool Shortcuts::apply(const settings::Shortcuts& shortcuts, QStringList* warnings)
{
    const bool opened = open();
    QStringList localWarnings;
    auto fail = [&](ShortcutRegistration& reg, const QString& reason) {
        reg.error = reason;
        localWarnings.append(QStringLiteral("%1 (%2): %3").arg(reg.name, reg.combo, reason));
        emit registrationFailed(reg.name, reg.combo, reason);
    };

    if (opened) {
        ungrabAll();
    }
    m_regs.clear();
    m_repeatGuard.clear();

    const QVector<QPair<QString, QString>> entries = {
        {QStringLiteral("scaleFullscreen"), shortcuts.scaleFullscreen},
        {QStringLiteral("scaleWindowed"), shortcuts.scaleWindowed},
        {QStringLiteral("toggleToolbar"), shortcuts.toggleToolbar},
        {QStringLiteral("screenshot"), shortcuts.screenshot},
    };

    XErrorHandler previous = nullptr;
    bool handlerInstalled = false;
    if (opened) {
        previous = XSetErrorHandler(grabErrorHandler);
        handlerInstalled = true;
        g_grabError = 0;
    }

    bool allOk = true;
    for (const auto& entry : entries) {
        ShortcutRegistration reg;
        reg.name = entry.first;
        reg.combo = entry.second.trimmed();
        if (reg.combo.isEmpty()) {
            continue; // 未设置 = 停用该热键，不算失败
        }
        if (!opened) {
            fail(reg, QStringLiteral("无法打开 X 连接"));
            m_regs.append(reg);
            allOk = false;
            continue;
        }
        const ComboParseResult parsed = parse(reg.combo, m_dpy);
        if (!parsed.ok()) {
            fail(reg, parsed.error);
            m_regs.append(reg);
            allOk = false;
            continue;
        }
        reg.modifiers = parsed.combo.modifiers;
        reg.keycode = parsed.combo.keycode;

        bool duplicate = false;
        for (const ShortcutRegistration& other : m_regs) {
            if (other.ok() && other.keycode == reg.keycode && other.modifiers == reg.modifiers) {
                fail(reg, QStringLiteral("与 %1 的组合键重复（该热键已被占用）").arg(other.name));
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            m_regs.append(reg);
            allOk = false;
            continue;
        }

        const QVector<unsigned int> variants = submaskVariants(m_lockMask);
        g_grabError = 0;
        for (const unsigned int extra : variants) {
            XGrabKey(m_dpy, reg.keycode, reg.modifiers | extra, m_root, False, GrabModeAsync,
                     GrabModeAsync);
        }
        XSync(m_dpy, False);
        if (g_grabError != 0) {
            const int errorCode = g_grabError;
            for (const unsigned int extra : variants) {
                XUngrabKey(m_dpy, reg.keycode, reg.modifiers | extra, m_root);
            }
            XSync(m_dpy, False);
            g_grabError = 0;
            fail(reg, QStringLiteral("该热键已被占用（X %1: %2）")
                          .arg(errorCode)
                          .arg(errorCode == BadAccess ? QStringLiteral("BadAccess")
                                                      : QStringLiteral("X 错误")));
            m_regs.append(reg);
            allOk = false;
            continue;
        }
        m_regs.append(reg);
    }

    if (handlerInstalled) {
        XSync(m_dpy, False);
        XSetErrorHandler(previous);
    }
    if (warnings) {
        *warnings = localWarnings;
    }
    return allOk && !m_regs.isEmpty();
}

QStringList Shortcuts::conflicts() const
{
    QStringList list;
    for (const ShortcutRegistration& reg : m_regs) {
        if (!reg.ok()) {
            list.append(QStringLiteral("%1 (%2): %3").arg(reg.name, reg.combo, reg.error));
        }
    }
    return list;
}

void Shortcuts::fire(const QString& name)
{
    if (name == QLatin1String("scaleFullscreen")) {
        emit scaleFullscreen();
    } else if (name == QLatin1String("scaleWindowed")) {
        emit scaleWindowed();
    } else if (name == QLatin1String("toggleToolbar")) {
        emit toggleToolbar();
    } else if (name == QLatin1String("screenshot")) {
        emit takeScreenshot();
    }
}

void Shortcuts::readEvents()
{
    if (!m_dpy) {
        return;
    }
    while (XPending(m_dpy) > 0) {
        XEvent event{};
        XNextEvent(m_dpy, &event);
        if (event.type != KeyPress) {
            continue;
        }
        handleKeyPress(event.xkey.keycode, event.xkey.state);
    }
}

void Shortcuts::handleKeyPressForTest(unsigned char keycode, unsigned int state)
{
    handleKeyPress(keycode, state);
}

void Shortcuts::handleKeyPress(unsigned char keycode, unsigned int state)
{
    // 剔除 CapsLock/NumLock/ScrollLock：否则开着 NumLock 时热键失效。
    const unsigned int bare = state & ~m_lockMask;
    for (const ShortcutRegistration& reg : m_regs) {
        if (!reg.ok() || reg.keycode != keycode || reg.modifiers != bare) {
            continue;
        }
        QElapsedTimer& guard = m_repeatGuard[reg.name];
        if (guard.isValid() && guard.elapsed() < 200) {
            continue; // 按住不放产生的自动重复
        }
        guard.start();
        fire(reg.name);
    }
}

ComboParseResult Shortcuts::parse(const QString& text, _XDisplay* dpy)
{
    ComboParseResult result;
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        result.error = QStringLiteral("组合键为空");
        return result;
    }

    Display* owned = nullptr;
    Display* display = dpy;
    if (!display) {
        owned = XOpenDisplay(nullptr);
        display = owned;
        if (!display) {
            result.error = QStringLiteral("无法打开 X 连接");
            return result;
        }
    }

    const unsigned int altMask = modifierMaskFor(display, kAltSyms, 2, Mod1Mask);
    const unsigned int superMask = modifierMaskFor(display, kSuperSyms, 4, Mod4Mask);

    const QStringList parts = trimmed.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    unsigned int modifiers = 0;
    QString error;
    if (parts.isEmpty()) {
        error = QStringLiteral("组合键为空");
    }
    for (int i = 0; error.isEmpty() && i + 1 < parts.size(); ++i) {
        const QString token = parts.at(i).trimmed().toLower();
        if (token == QLatin1String("ctrl") || token == QLatin1String("control")) {
            modifiers |= ControlMask;
        } else if (token == QLatin1String("alt") || token == QLatin1String("mod1")) {
            modifiers |= altMask;
        } else if (token == QLatin1String("shift")) {
            modifiers |= ShiftMask;
        } else if (token == QLatin1String("super") || token == QLatin1String("meta")
                   || token == QLatin1String("win") || token == QLatin1String("cmd")
                   || token == QLatin1String("mod4")) {
            modifiers |= superMask;
        } else {
            error = QStringLiteral("无法识别的修饰键「%1」").arg(parts.at(i));
        }
    }

    if (error.isEmpty()) {
        const QString keyName = parts.last().trimmed();
        if (isModifierName(keyName)) {
            error = QStringLiteral("缺少按键（只有修饰键「%1」）").arg(keyName);
        } else {
            const KeySym sym = keysymForName(keyName);
            if (sym == NoSymbol) {
                error = QStringLiteral("无法识别的按键「%1」").arg(keyName);
            } else {
                const KeyCode keycode = XKeysymToKeycode(display, sym);
                if (keycode == 0) {
                    error = QStringLiteral("按键「%1」不在当前键盘映射中").arg(keyName);
                } else {
                    result.combo.modifiers = modifiers;
                    result.combo.keycode = keycode;
                }
            }
        }
    }
    if (owned) {
        XCloseDisplay(owned);
    }
    result.error = error;
    return result;
}

int Shortcuts::selfTest()
{
    g_selftestFails = 0;
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        std::printf("FAIL  XOpenDisplay（需要 DISPLAY）\n");
        return 1;
    }
    const unsigned int altMask = modifierMaskFor(dpy, kAltSyms, 2, Mod1Mask);
    const unsigned int superMask = modifierMaskFor(dpy, kSuperSyms, 4, Mod4Mask);
    const unsigned int lockBits = lockMasksFor(dpy);
    info("修饰位解析", QStringLiteral("Alt=0x%1 Super=0x%2 锁键=0x%3（变体 %4 种）")
                          .arg(altMask, 0, 16)
                          .arg(superMask, 0, 16)
                          .arg(lockBits, 0, 16)
                          .arg(submaskVariants(lockBits).size()));

    // ---- 1. 组合键解析 ----
    {
        const ComboParseResult r = Shortcuts::parse(QStringLiteral("Ctrl+Alt+M"), dpy);
        const KeyCode want = XKeysymToKeycode(dpy, XK_m);
        check(r.ok() && r.combo.modifiers == (ControlMask | altMask) && r.combo.keycode == want,
              "parse(\"Ctrl+Alt+M\")", QStringLiteral("ok=%1 mods=0x%2 keycode=%3(期望 %4) err=%5")
                                          .arg(r.ok() ? 1 : 0)
                                          .arg(r.combo.modifiers, 0, 16)
                                          .arg(r.combo.keycode)
                                          .arg(want)
                                          .arg(r.error));
    }
    {
        const ComboParseResult r = Shortcuts::parse(QStringLiteral("Ctrl+Shift+F1"), dpy);
        const KeyCode want = XKeysymToKeycode(dpy, XK_F1);
        check(r.ok() && r.combo.modifiers == (ControlMask | ShiftMask) && r.combo.keycode == want,
              "parse(\"Ctrl+Shift+F1\")",
              QStringLiteral("ok=%1 mods=0x%2 keycode=%3(期望 %4)")
                  .arg(r.ok() ? 1 : 0)
                  .arg(r.combo.modifiers, 0, 16)
                  .arg(r.combo.keycode)
                  .arg(want));
    }
    {
        const ComboParseResult r = Shortcuts::parse(QStringLiteral("Super+Q"), dpy);
        const KeyCode want = XKeysymToKeycode(dpy, XK_q);
        check(r.ok() && r.combo.modifiers == superMask && r.combo.keycode == want,
              "parse(\"Super+Q\")", QStringLiteral("ok=%1 mods=0x%2 keycode=%3(期望 %4)")
                                       .arg(r.ok() ? 1 : 0)
                                       .arg(r.combo.modifiers, 0, 16)
                                       .arg(r.combo.keycode)
                                       .arg(want));
    }
    {
        const ComboParseResult lower = Shortcuts::parse(QStringLiteral("ctrl+alt+m"), dpy);
        const ComboParseResult upper = Shortcuts::parse(QStringLiteral("Ctrl+Alt+M"), dpy);
        check(lower.ok() && upper.ok() && lower.combo.modifiers == upper.combo.modifiers
                  && lower.combo.keycode == upper.combo.keycode,
              "parse 大小写不敏感（\"ctrl+alt+m\" == \"Ctrl+Alt+M\"）",
              QStringLiteral("keycode %1 / %2").arg(lower.combo.keycode).arg(upper.combo.keycode));
    }
    {
        const ComboParseResult r = Shortcuts::parse(QStringLiteral("Ctrl+Nonsense"), dpy);
        check(!r.ok() && !r.error.isEmpty(), "parse(\"Ctrl+Nonsense\") 报错",
              QStringLiteral("err=%1").arg(r.error));
    }
    {
        const ComboParseResult r = Shortcuts::parse(QStringLiteral("Ctrl+Alt"), dpy);
        check(!r.ok() && !r.error.isEmpty(), "parse(\"Ctrl+Alt\") 缺按键时报错",
              QStringLiteral("err=%1").arg(r.error));
    }
    {
        const ComboParseResult r = Shortcuts::parse(QStringLiteral("   "), dpy);
        check(!r.ok(), "parse(\"\") 报错", QStringLiteral("err=%1").arg(r.error));
    }

    // ---- 2. 默认四键注册（桌面可能已占用，故只做信息输出）----
    {
        Shortcuts shortcuts;
        settings::Shortcuts cfg;
        QStringList warnings;
        const bool ok = shortcuts.apply(cfg, &warnings);
        QString detail;
        for (const ShortcutRegistration& reg : shortcuts.registrations()) {
            detail += QStringLiteral("[%1 %2] ").arg(reg.name, reg.ok() ? QStringLiteral("OK")
                                                                        : QStringLiteral("CONFLICT"));
        }
        info(QStringLiteral("默认四键注册（Ctrl+Alt+M/W/D/S） ok=%1").arg(ok ? 1 : 0).toUtf8().constData(),
             detail.trimmed());
        if (!warnings.isEmpty()) {
            info("默认四键警告", warnings.join(QStringLiteral(" | ")));
        }
    }

    // ---- 3. 注册成功 + 重复注册会释放上一批 ----
    settings::Shortcuts testCfg;
    testCfg.scaleFullscreen = QStringLiteral("Ctrl+Alt+Shift+F9");
    testCfg.scaleWindowed = QStringLiteral("Ctrl+Alt+Shift+F10");
    testCfg.toggleToolbar = QStringLiteral("Ctrl+Alt+Shift+F11");
    testCfg.screenshot = QStringLiteral("Ctrl+Alt+Shift+F12");
    {
        Shortcuts shortcuts;
        QStringList warnings;
        const bool ok = shortcuts.apply(testCfg, &warnings);
        QString detail;
        for (const ShortcutRegistration& reg : shortcuts.registrations()) {
            detail += QStringLiteral("%1{%2} ").arg(reg.name, reg.ok() ? QStringLiteral("ok") : reg.error);
        }
        check(ok && shortcuts.registrations().size() == 4, "apply(测试四键) 全部注册成功",
              detail.trimmed());
        const QStringList conflicts = shortcuts.conflicts();
        check(conflicts.isEmpty(), "conflicts() 为空", conflicts.join(QStringLiteral(" | ")));

        // 重新 apply 同一批：先 XUngrabKey 再抓，必须仍然成功（旧抓取已释放，不会自相冲突）
        QStringList again;
        const bool ok2 = shortcuts.apply(testCfg, &again);
        check(ok2, "重复 apply 同一批热键仍然成功（旧抓取已 XUngrabKey）",
              again.isEmpty() ? QStringLiteral("无警告") : again.join(QStringLiteral(" | ")));
    }

    // ---- 4. 冲突检测：外部客户端先抢同一个键，第二次必须报冲突 ----
    {
        Display* other = XOpenDisplay(nullptr);
        const ComboParseResult parsed = Shortcuts::parse(testCfg.scaleFullscreen, dpy);
        int externalError = -1;
        if (other && parsed.ok()) {
            XErrorHandler prev = XSetErrorHandler(grabErrorHandler);
            g_grabError = 0;
            XGrabKey(other, parsed.combo.keycode, parsed.combo.modifiers, DefaultRootWindow(other),
                     False, GrabModeAsync, GrabModeAsync);
            XSync(other, False);
            externalError = g_grabError;
            XSetErrorHandler(prev);
        }

        Shortcuts shortcuts;
        settings::Shortcuts conflictCfg = testCfg;
        QStringList warnings;
        const bool ok = shortcuts.apply(conflictCfg, &warnings);
        const ShortcutRegistration* reg = findReg(shortcuts.registrations(),
                                                 QStringLiteral("scaleFullscreen"));
        check(!ok && reg && !reg->ok(),
              "外部客户端抢占后，第二次注册同一键必须报冲突",
              QStringLiteral("外部 grab 错误码=%1 注册结果=%2 警告=%3")
                  .arg(externalError)
                  .arg(reg ? describe(*reg) : QStringLiteral("缺失"))
                  .arg(warnings.join(QStringLiteral(" | "))));
        info("冲突项文本", reg ? reg->error : QStringLiteral("缺失"));

        // 释放外部抓取 -> 再注册必须成功（证明冲突不是永久性状态）
        if (other) {
            if (parsed.ok()) {
                XUngrabKey(other, parsed.combo.keycode, parsed.combo.modifiers,
                           DefaultRootWindow(other));
                XSync(other, False);
            }
            XCloseDisplay(other);
        }
        QStringList after;
        const bool okAfter = shortcuts.apply(conflictCfg, &after);
        check(okAfter, "外部抓取释放后重新注册成功", after.isEmpty()
                                                       ? QStringLiteral("无警告")
                                                       : after.join(QStringLiteral(" | ")));
    }

    // ---- 5. 同一次 apply 内两条热键用同一个组合键：第二条报「重复」 ----
    {
        Shortcuts shortcuts;
        settings::Shortcuts dupCfg = testCfg;
        dupCfg.screenshot = dupCfg.scaleFullscreen;
        QStringList warnings;
        const bool ok = shortcuts.apply(dupCfg, &warnings);
        const ShortcutRegistration* shot = findReg(shortcuts.registrations(),
                                                  QStringLiteral("screenshot"));
        check(!ok && shot && !shot->ok()
                  && shot->error.contains(QStringLiteral("重复")),
              "同一批里组合键重复 -> 第二条报冲突",
              shot ? describe(*shot) : QStringLiteral("缺失"));
    }

    // ---- 6. 析构/close 释放：外部客户端随后能抓到同一键 ----
    {
        Display* other = XOpenDisplay(nullptr);
        const ComboParseResult parsed = Shortcuts::parse(QStringLiteral("Ctrl+Alt+Shift+F9"), dpy);
        int afterError = -1;
        if (other && parsed.ok()) {
            {
                Shortcuts shortcuts;
                QStringList warnings;
                shortcuts.apply(testCfg, &warnings);
            } // ~Shortcuts -> XUngrabKey 全部
            XErrorHandler prev = XSetErrorHandler(grabErrorHandler);
            g_grabError = 0;
            XGrabKey(other, parsed.combo.keycode, parsed.combo.modifiers, DefaultRootWindow(other),
                     False, GrabModeAsync, GrabModeAsync);
            XSync(other, False);
            afterError = g_grabError;
            XSetErrorHandler(prev);
            XUngrabKey(other, parsed.combo.keycode, parsed.combo.modifiers,
                       DefaultRootWindow(other));
            XCloseDisplay(other);
        }
        check(afterError == 0, "~Shortcuts() 后外部客户端可抢占同一键（已全部 XUngrabKey）",
              QStringLiteral("外部 grab 错误码=%1（0 = 成功）").arg(afterError));
    }

    // ---- 7. 事件匹配：keycode + 修饰位（剔除 NumLock/CapsLock）+ 自动重复过滤 ----
    {
        Shortcuts shortcuts;
        QStringList warnings;
        shortcuts.apply(testCfg, &warnings);
        int fullscreen = 0;
        int windowed = 0;
        int toolbar = 0;
        int screenshot = 0;
        QObject::connect(&shortcuts, &Shortcuts::scaleFullscreen, &shortcuts,
                         [&fullscreen] { ++fullscreen; });
        QObject::connect(&shortcuts, &Shortcuts::scaleWindowed, &shortcuts,
                         [&windowed] { ++windowed; });
        QObject::connect(&shortcuts, &Shortcuts::toggleToolbar, &shortcuts,
                         [&toolbar] { ++toolbar; });
        QObject::connect(&shortcuts, &Shortcuts::takeScreenshot, &shortcuts,
                         [&screenshot] { ++screenshot; });

        const ComboParseResult full = Shortcuts::parse(testCfg.scaleFullscreen, dpy);
        const ComboParseResult win = Shortcuts::parse(testCfg.scaleWindowed, dpy);
        shortcuts.handleKeyPressForTest(full.combo.keycode, full.combo.modifiers | lockBits);
        check(fullscreen == 1 && windowed == 0,
              "KeyPress 命中 scaleFullscreen（state 带 NumLock+CapsLock 仍命中）",
              QStringLiteral("fullscreen=%1 windowed=%2 state=0x%3")
                  .arg(fullscreen)
                  .arg(windowed)
                  .arg(full.combo.modifiers | lockBits, 0, 16));

        shortcuts.handleKeyPressForTest(full.combo.keycode, full.combo.modifiers);
        check(fullscreen == 1, "200ms 内的自动重复被过滤",
              QStringLiteral("fullscreen=%1").arg(fullscreen));

        shortcuts.handleKeyPressForTest(full.combo.keycode, full.combo.modifiers & ~ControlMask);
        check(fullscreen == 1, "少一个修饰键（缺 Ctrl）不命中",
              QStringLiteral("fullscreen=%1").arg(fullscreen));

        shortcuts.handleKeyPressForTest(win.combo.keycode, win.combo.modifiers);
        check(windowed == 1 && fullscreen == 1, "KeyPress 命中 scaleWindowed 且不影响其他热键",
              QStringLiteral("windowed=%1 fullscreen=%2 toolbar=%3 screenshot=%4")
                  .arg(windowed)
                  .arg(fullscreen)
                  .arg(toolbar)
                  .arg(screenshot));
    }

    XCloseDisplay(dpy);
    std::printf("\n%s shortcut selftest: %d 项失败\n",
                g_selftestFails ? "VERDICT: FAIL" : "VERDICT: PASS", g_selftestFails);
    std::fflush(stdout);
    return g_selftestFails;
}

} // namespace ws

namespace {

//! WSCALING_SHORTCUT_SELFTEST=1 或 --shortcut-selftest 时，在 QCoreApplication 构造完成后
//! （main 解析参数之前）跑热键自检并退出，不需要改 CMake / 宿主即可验证。
void shortcutsSelftestHook()
{
    static bool ran = false;
    if (ran) {
        return;
    }
    ran = true;
    const QStringList args = QCoreApplication::arguments();
    bool byArg = false;
    for (const QString& arg : args) {
        if (arg == QLatin1String("--shortcut-selftest")) {
            byArg = true;
            break;
        }
    }
    if (!qEnvironmentVariableIsSet("WSCALING_SHORTCUT_SELFTEST") && !byArg) {
        return;
    }
    std::printf("shortcuts selftest\n");
    std::fflush(stdout);
    std::exit(ws::Shortcuts::selfTest() == 0 ? 0 : 1);
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(shortcutsSelftestHook)
