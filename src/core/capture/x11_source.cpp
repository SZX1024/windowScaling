#include "x11_source.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFileInfoList>
#include <QSize>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/XShm.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include <sys/ipc.h>
#include <sys/shm.h>

#ifdef WS_HAVE_XDAMAGE
#include <X11/extensions/Xdamage.h>
#else
#include <dlfcn.h>
#endif

void ensureXAuthority()
{
    if (!qEnvironmentVariableIsEmpty("XAUTHORITY")) {
        return;
    }
    const QDir dir(QStringLiteral("/run/user/%1").arg(::getuid()));
    if (!dir.exists()) {
        return;
    }
    const QFileInfoList entries =
        dir.entryInfoList({QStringLiteral("xauth_*")}, QDir::Files, QDir::Time);
    if (entries.isEmpty()) {
        return;
    }
    const QByteArray path = entries.first().absoluteFilePath().toLocal8Bit();
    ::setenv("XAUTHORITY", path.constData(), 1);
}

namespace {

int g_xError = 0;

int trapHandler(Display*, XErrorEvent* event)
{
    g_xError = event->error_code;
    return 0;
}

//! 只在一次调用期间接管 X 错误处理器，析构时还原（保留 Injector 自己的处理器）。
class ErrorTrap {
public:
    ErrorTrap()
        : m_prev(XSetErrorHandler(trapHandler))
    {
        g_xError = 0;
    }
    ~ErrorTrap() { XSetErrorHandler(m_prev); }

    int sync(Display* dpy)
    {
        XSync(dpy, False);
        const int err = g_xError;
        g_xError = 0;
        return err;
    }

private:
    XErrorHandler m_prev;
};

using DamageId = unsigned long;

#ifdef WS_HAVE_XDAMAGE

constexpr int kDamageNotify = XDamageNotify;

Bool dmgQuery(Display* dpy, int* eventBase, int* errorBase)
{
    return XDamageQueryExtension(dpy, eventBase, errorBase);
}

DamageId dmgCreate(Display* dpy, Window win)
{
    return static_cast<DamageId>(XDamageCreate(dpy, win, XDamageReportNonEmpty));
}

void dmgDestroy(Display* dpy, DamageId id)
{
    if (id != 0) {
        XDamageDestroy(dpy, static_cast<Damage>(id));
    }
}

void dmgSubtract(Display* dpy, DamageId id)
{
    if (id != 0) {
        XDamageSubtract(dpy, static_cast<Damage>(id), None, None);
    }
}

#else // 未链接 libXdamage：运行时探测，失败则回退定时抓取

constexpr int kDamageNotify = 0;

struct DynDamage {
    Bool (*query)(Display*, int*, int*) = nullptr;
    unsigned long (*create)(Display*, Window, int) = nullptr;
    void (*destroy)(Display*, unsigned long) = nullptr;
    void (*subtract)(Display*, unsigned long, unsigned long, unsigned long) = nullptr;

    bool ok() const { return query && create && destroy && subtract; }
};

const DynDamage& dynDamage()
{
    static const DynDamage api = [] {
        DynDamage loaded;
        void* handle = nullptr;
        for (const char* name : {"libXdamage.so.1", "libXdamage.so"}) {
            handle = ::dlopen(name, RTLD_LAZY | RTLD_LOCAL);
            if (handle) {
                break;
            }
        }
        if (!handle) {
            return loaded;
        }
        loaded.query = reinterpret_cast<decltype(loaded.query)>(
            ::dlsym(handle, "XDamageQueryExtension"));
        loaded.create = reinterpret_cast<decltype(loaded.create)>(
            ::dlsym(handle, "XDamageCreate"));
        loaded.destroy = reinterpret_cast<decltype(loaded.destroy)>(
            ::dlsym(handle, "XDamageDestroy"));
        loaded.subtract = reinterpret_cast<decltype(loaded.subtract)>(
            ::dlsym(handle, "XDamageSubtract"));
        return loaded;
    }();
    return api;
}

Bool dmgQuery(Display* dpy, int* eventBase, int* errorBase)
{
    return dynDamage().ok() ? dynDamage().query(dpy, eventBase, errorBase) : False;
}

DamageId dmgCreate(Display* dpy, Window win)
{
    return dynDamage().ok() ? dynDamage().create(dpy, win, 1 /* XDamageReportNonEmpty */) : 0;
}

void dmgDestroy(Display* dpy, DamageId id)
{
    if (id != 0 && dynDamage().ok()) {
        dynDamage().destroy(dpy, id);
    }
}

void dmgSubtract(Display* dpy, DamageId id)
{
    if (id != 0 && dynDamage().ok()) {
        dynDamage().subtract(dpy, id, 0, 0);
    }
}

#endif

} // namespace

struct X11Source::Impl {
    Display* dpy = nullptr;
    Window root = None;
    Window target = None;   //!< 调用方指定的目标窗
    Window captured = None; //!< 实际抓取的窗口（目标窗或其子窗）
    Pixmap pixmap = None;
    XShmSegmentInfo shm{};
    XImage* image = nullptr;
    bool shmAttached = false;

    DamageId damage = 0;
    bool damageExt = false;
    int damageEventBase = 0;
    bool damageWanted = true;

    unsigned long redMask = 0;
    unsigned long greenMask = 0;
    unsigned long blueMask = 0;

    bool dead = false;
    bool needFull = true;
    QRect geometry;
    QMargins crop; //!< GAP-003：源窗口子矩形（左/上/右/下像素）
    bool captureTitleBar = false;
    QPoint clientOffset;
    X11Source::DuplicateFrameMode duplicateMode = X11Source::DuplicateFrameMode::Dynamic;
    QImage prevFrame;
    quint64 sequence = 0;
    QElapsedTimer captureClock;
    QElapsedTimer guardClock;
    int fallbackMs = 16;

    X11Source::Stats stats;
    QString lastError;

    ~Impl() { }

    void destroyDamage()
    {
        if (dpy && damage != 0) {
            dmgDestroy(dpy, damage);
            damage = 0;
        }
    }

    void cleanupShm()
    {
        if (dpy && shmAttached) {
            XShmDetach(dpy, &shm);
            shmAttached = false;
        }
        if (image) {
            image->f.destroy_image(image);
            image = nullptr;
        }
        if (shm.shmaddr) {
            ::shmdt(shm.shmaddr);
            shm.shmaddr = nullptr;
        }
        if (shm.shmid > 0) {
            ::shmctl(shm.shmid, IPC_RMID, nullptr);
            shm.shmid = -1;
        }
    }

    void dropPixmap()
    {
        if (dpy && pixmap != None) {
            ErrorTrap trap;
            XFreePixmap(dpy, pixmap);
            trap.sync(dpy);
            pixmap = None;
        }
    }

    //! 裁剪矩形（相对窗口客户区），始终保证至少 1x1 且落在窗口内。
    QRect cropRect(int width, int height) const
    {
        if (width <= 0 || height <= 0) {
            return QRect();
        }
        const int left = qBound(0, crop.left(), width - 1);
        const int top = qBound(0, crop.top(), height - 1);
        const int right = qBound(0, crop.right(), width - 1 - left);
        const int bottom = qBound(0, crop.bottom(), height - 1 - top);
        return QRect(left, top, width - left - right, height - top - bottom);
    }

    bool readAttributes(XWindowAttributes* attrs)
    {
        ErrorTrap trap;
        const Status ok = XGetWindowAttributes(dpy, captured, attrs);
        const int err = trap.sync(dpy);
        return ok != 0 && err == 0;
    }

    bool ensureShm()
    {
        cleanupShm();

        XWindowAttributes attrs{};
        if (!readAttributes(&attrs) || attrs.width <= 0 || attrs.height <= 0) {
            lastError = QStringLiteral("目标窗口不可读取或尺寸无效");
            return false;
        }

        if (attrs.visual) {
            redMask = attrs.visual->red_mask;
            greenMask = attrs.visual->green_mask;
            blueMask = attrs.visual->blue_mask;
        } else {
            redMask = greenMask = blueMask = 0;
        }

        image = XShmCreateImage(dpy, attrs.visual, attrs.depth, ZPixmap, nullptr, &shm,
                                attrs.width, attrs.height);
        if (!image) {
            lastError = QStringLiteral("XShmCreateImage 失败");
            return false;
        }

        shm.shmid = ::shmget(IPC_PRIVATE,
                             static_cast<size_t>(image->bytes_per_line) * static_cast<size_t>(image->height),
                             IPC_CREAT | 0666);
        if (shm.shmid < 0) {
            image->f.destroy_image(image);
            image = nullptr;
            lastError = QStringLiteral("shmget 失败（MIT-SHM 段无法创建）");
            return false;
        }

        shm.shmaddr = image->data = static_cast<char*>(::shmat(shm.shmid, nullptr, 0));
        if (shm.shmaddr == reinterpret_cast<char*>(-1)) {
            shm.shmaddr = nullptr;
            image->f.destroy_image(image);
            image = nullptr;
            ::shmctl(shm.shmid, IPC_RMID, nullptr);
            shm.shmid = -1;
            lastError = QStringLiteral("shmat 失败");
            return false;
        }
        shm.readOnly = False;

        ErrorTrap trap;
        const Status attached = XShmAttach(dpy, &shm);
        const int err = trap.sync(dpy);
        if (attached == 0 || err != 0) {
            lastError = QStringLiteral("XShmAttach 失败（err=%1）").arg(err);
            image->f.destroy_image(image);
            image = nullptr;
            ::shmdt(shm.shmaddr);
            shm.shmaddr = nullptr;
            ::shmctl(shm.shmid, IPC_RMID, nullptr);
            shm.shmid = -1;
            return false;
        }
        shmAttached = true;
        return true;
    }

    bool namePixmap()
    {
        dropPixmap();
        ErrorTrap trap;
        pixmap = XCompositeNameWindowPixmap(dpy, captured);
        int err = trap.sync(dpy);
        if (err == 0 && pixmap != None) {
            return true;
        }
        pixmap = None;
        if (err != 0 && err != BadMatch && err != BadWindow) {
            lastError = QStringLiteral("XCompositeNameWindowPixmap 失败（err=%1）").arg(err);
            return false;
        }
        return false;
    }

    //! 目标窗自身没有 pixmap 时（Wine/Proton 常见），退到第一个可命名的可见子窗。
    bool nameChildPixmap()
    {
        Window rootRet = None;
        Window parentRet = None;
        Window* children = nullptr;
        unsigned int count = 0;
        ErrorTrap trap;
        const Status ok = XQueryTree(dpy, captured, &rootRet, &parentRet, &children, &count);
        const int err = trap.sync(dpy);
        if (!ok || err != 0 || !children) {
            return false;
        }
        bool found = false;
        for (unsigned int i = 0; i < count && !found; ++i) {
            XWindowAttributes attrs{};
            ErrorTrap childTrap;
            if (!XGetWindowAttributes(dpy, children[i], &attrs)
                || childTrap.sync(dpy) != 0 || attrs.map_state != IsViewable
                || attrs.width <= 0 || attrs.height <= 0) {
                continue;
            }
            XCompositeRedirectWindow(dpy, children[i], CompositeRedirectAutomatic);
            XSync(dpy, False);
            Pixmap candidate = XCompositeNameWindowPixmap(dpy, children[i]);
            const int childErr = childTrap.sync(dpy);
            if (childErr == 0 && candidate != None) {
                captured = children[i];
                pixmap = candidate;
                found = true;
            }
        }
        XFree(children);
        return found;
    }

    bool rebuild()
    {
        if (!namePixmap()) {
            if (!nameChildPixmap()) {
                if (lastError.isEmpty()) {
                    lastError = QStringLiteral("XCompositeNameWindowPixmap 失败（窗口无后备 pixmap）");
                }
                return false;
            }
        }
        if (!ensureShm()) {
            return false;
        }
        prevFrame = QImage();
        ++stats.rebuilds;
        needFull = true;
        return true;
    }

    void updateGeometry()
    {
        if (!dpy || captured == None || root == None) {
            return;
        }
        XWindowAttributes attrs{};
        if (!readAttributes(&attrs)) {
            return;
        }
        int x = attrs.x;
        int y = attrs.y;
        Window child = None;
        ErrorTrap trap;
        if (XTranslateCoordinates(dpy, captured, root, 0, 0, &x, &y, &child) == 0) {
            x = attrs.x;
            y = attrs.y;
        }
        trap.sync(dpy);
        geometry = QRect(x, y, attrs.width, attrs.height);
    }
};

X11Source::X11Source()
    : d(std::make_unique<Impl>())
{
}

X11Source::~X11Source()
{
    close();
}

bool X11Source::open(const char* displayName)
{
    Impl& s = *d;
    if (s.dpy) {
        return true;
    }
    ensureXAuthority();
    s.dpy = XOpenDisplay((displayName && *displayName) ? displayName : nullptr);
    if (!s.dpy) {
        s.lastError = QStringLiteral("无法打开 X display");
        return false;
    }
    s.root = DefaultRootWindow(s.dpy);

    int eventBase = 0;
    int errorBase = 0;
    if (!XCompositeQueryExtension(s.dpy, &eventBase, &errorBase)) {
        s.lastError = QStringLiteral("XComposite 扩展不可用");
        close();
        return false;
    }
    if (!XShmQueryExtension(s.dpy)) {
        s.lastError = QStringLiteral("MIT-SHM 扩展不可用");
        close();
        return false;
    }

    s.damageEventBase = 0;
    s.damageExt = dmgQuery(s.dpy, &s.damageEventBase, &errorBase) == True;
    s.stats.damage = s.damageExt && s.damageWanted;
    s.stats.mode = s.stats.damage ? QStringLiteral("damage") : QStringLiteral("timer");
    s.captureClock.start();
    s.guardClock.start();
    return true;
}

void X11Source::close()
{
    Impl& s = *d;
    if (!s.dpy) {
        return;
    }
    s.destroyDamage();
    s.cleanupShm();
    s.dropPixmap();
    if (s.captured != None) {
        ErrorTrap trap;
        XCompositeUnredirectWindow(s.dpy, s.captured, CompositeRedirectAutomatic);
        trap.sync(s.dpy);
    }
    ErrorTrap trap;
    XSync(s.dpy, False);
    trap.sync(s.dpy);
    XCloseDisplay(s.dpy);
    s.dpy = nullptr;
    s.root = None;
    s.target = None;
    s.captured = None;
    s.clientOffset = QPoint(0, 0);
    s.prevFrame = QImage();
    s.dead = false;
    s.needFull = true;
}

bool X11Source::setTarget(unsigned long windowId)
{
    Impl& s = *d;
    if (!s.dpy || windowId == 0) {
        return false;
    }
    releaseTarget();

    s.target = static_cast<Window>(windowId);
    s.captured = s.target;
    s.clientOffset = QPoint(0, 0);
    s.prevFrame = QImage();
    s.dead = false;
    s.needFull = true;
    s.lastError.clear();

    // 若开启捕获标题栏，向上查找 WM 包装父框（其父为 root 且 viewable 尺寸大于目标客户窗）
    Window wmFrame = None;
    QPoint wmOffset(0, 0);
    if (s.captureTitleBar && s.root != None) {
        XWindowAttributes targetAttrs{};
        ErrorTrap attrTrap;
        const bool targetOk = XGetWindowAttributes(s.dpy, s.target, &targetAttrs) != 0
                              && attrTrap.sync(s.dpy) == 0;
        if (targetOk) {
            Window cur = s.target;
            Window candidate = None;
            for (int depth = 0; depth < 8; ++depth) {
                Window rootRet = None;
                Window parentRet = None;
                Window* kids = nullptr;
                unsigned int nKids = 0;
                ErrorTrap treeTrap;
                const Status ok = XQueryTree(s.dpy, cur, &rootRet, &parentRet, &kids, &nKids);
                const int err = treeTrap.sync(s.dpy);
                if (kids) {
                    XFree(kids);
                }
                if (!ok || err != 0 || parentRet == None) {
                    break;
                }
                if (parentRet == s.root) {
                    if (cur != s.target) {
                        candidate = cur;
                    }
                    break;
                }
                cur = parentRet;
            }
            if (candidate != None) {
                XWindowAttributes frameAttrs{};
                ErrorTrap fTrap;
                if (XGetWindowAttributes(s.dpy, candidate, &frameAttrs) != 0
                    && fTrap.sync(s.dpy) == 0 && frameAttrs.map_state == IsViewable
                    && (frameAttrs.width > targetAttrs.width
                        || frameAttrs.height > targetAttrs.height)) {
                    int ox = 0;
                    int oy = 0;
                    Window childRet = None;
                    ErrorTrap trTrap;
                    if (XTranslateCoordinates(s.dpy, s.target, candidate, 0, 0, &ox, &oy, &childRet)
                            != 0
                        && trTrap.sync(s.dpy) == 0) {
                        wmFrame = candidate;
                        wmOffset = QPoint(qMax(0, ox), qMax(0, oy));
                    }
                }
            }
        }
    }

    auto tryBind = [&](Window win) -> bool {
        s.captured = win;
        ErrorTrap trap;
        XCompositeRedirectWindow(s.dpy, s.captured, CompositeRedirectAutomatic);
        const int err = trap.sync(s.dpy);
        if (err != 0) {
            s.lastError = QStringLiteral("XCompositeRedirectWindow 失败（err=%1）").arg(err);
            return false;
        }
        if (!s.rebuild()) {
            ErrorTrap utrap;
            XCompositeUnredirectWindow(s.dpy, s.captured, CompositeRedirectAutomatic);
            utrap.sync(s.dpy);
            return false;
        }
        return true;
    };

    bool bound = false;
    if (wmFrame != None && tryBind(wmFrame)) {
        s.clientOffset = wmOffset;
        bound = true;
    } else {
        s.clientOffset = QPoint(0, 0);
        bound = tryBind(s.target);
    }

    if (!bound) {
        const QString reason = s.lastError;
        s.captured = None;
        s.target = None;
        s.clientOffset = QPoint(0, 0);
        releaseTarget();
        s.lastError = reason;
        return false;
    }

    if (s.damageExt && s.damageWanted) {
        ErrorTrap trap;
        s.damage = dmgCreate(s.dpy, s.captured);
        const int err = trap.sync(s.dpy);
        if (err != 0 || s.damage == 0) {
            s.damage = 0;
            s.damageWanted = false;
            s.lastError = QStringLiteral("XDamageCreate 失败（err=%1），回退定时抓取").arg(err);
        }
    }
    s.stats.damage = s.damage != 0;
    s.stats.mode = s.stats.damage ? QStringLiteral("damage") : QStringLiteral("timer");

    s.updateGeometry();
    s.sequence = 0;
    s.captureClock.restart();
    s.guardClock.restart();
    return true;
}

void X11Source::releaseTarget()
{
    Impl& s = *d;
    if (!s.dpy) {
        return;
    }
    s.destroyDamage();
    s.cleanupShm();
    s.dropPixmap();
    if (s.captured != None) {
        ErrorTrap trap;
        XCompositeUnredirectWindow(s.dpy, s.captured, CompositeRedirectAutomatic);
        trap.sync(s.dpy);
    }
    s.target = None;
    s.captured = None;
    s.clientOffset = QPoint(0, 0);
    s.prevFrame = QImage();
    s.dead = false;
    s.needFull = true;
}

unsigned long X11Source::targetId() const
{
    return static_cast<unsigned long>(d->captured);
}

unsigned long X11Source::displayHandle() const
{
    return reinterpret_cast<unsigned long>(d->dpy);
}

QString X11Source::duplicateFrameModeName(DuplicateFrameMode mode)
{
    switch (mode) {
    case DuplicateFrameMode::Dynamic:
        return QStringLiteral("dynamic");
    case DuplicateFrameMode::AlwaysCheck:
        return QStringLiteral("always");
    case DuplicateFrameMode::Never:
        return QStringLiteral("never");
    }
    return QStringLiteral("dynamic");
}

X11Source::DuplicateFrameMode X11Source::duplicateFrameModeFromName(const QString& name)
{
    const QString lower = name.trimmed().toLower();
    if (lower == QLatin1String("never") || lower == QLatin1String("off")) {
        return DuplicateFrameMode::Never;
    }
    if (lower == QLatin1String("always") || lower == QLatin1String("always_check")
        || lower == QLatin1String("alwayscheck")) {
        return DuplicateFrameMode::AlwaysCheck;
    }
    return DuplicateFrameMode::Dynamic;
}

void X11Source::setDuplicateFrameMode(DuplicateFrameMode mode)
{
    d->duplicateMode = mode;
    d->prevFrame = QImage();
    setDamageEnabled(mode != DuplicateFrameMode::Never);
}

X11Source::DuplicateFrameMode X11Source::duplicateFrameMode() const
{
    return d->duplicateMode;
}

void X11Source::setCaptureTitleBar(bool on)
{
    d->captureTitleBar = on;
}

bool X11Source::captureTitleBar() const
{
    return d->captureTitleBar;
}

QPoint X11Source::clientOffset() const
{
    return d->clientOffset;
}

void X11Source::setDamageEnabled(bool on)
{
    Impl& s = *d;
    if (s.damageWanted == on) {
        return;
    }
    s.damageWanted = on;
    if (!on) {
        s.destroyDamage();
    } else if (s.dpy && s.damageExt && s.captured != None) {
        ErrorTrap trap;
        s.damage = dmgCreate(s.dpy, s.captured);
        trap.sync(s.dpy);
    }
    s.stats.damage = s.damage != 0;
    s.stats.mode = s.stats.damage ? QStringLiteral("damage") : QStringLiteral("timer");
    s.needFull = true;
}

void X11Source::setFallbackIntervalMs(int ms)
{
    d->fallbackMs = qMax(1, ms);
}

void X11Source::setCropMargins(const QMargins& margins)
{
    Impl& s = *d;
    if (s.crop == margins) {
        return;
    }
    s.crop = margins;
    s.prevFrame = QImage();
    if (!s.dpy || s.captured == None) {
        return; // 还没设定目标：下一次 setTarget/rebuild 自然带上新裁剪
    }
    // 裁剪变化走既有重建路径（重命名 pixmap + 重建 SHM），计数进 stats.rebuilds，
    // 并强制下一帧抓整帧：这样裁剪永远在一个已知完整的 SHM 图上取子矩形。
    s.needFull = true;
    if (!s.rebuild()) {
        s.dead = false; // 下一帧还会重试；不要因为一次重建失败把源标成死的
        if (!s.lastError.isEmpty()) {
            std::fprintf(stderr, "ws: 裁剪重建失败：%s\n", s.lastError.toUtf8().constData());
            std::fflush(stderr);
        }
    }
}

QMargins X11Source::cropMargins() const
{
    return d->crop;
}

QSize X11Source::croppedSize() const
{
    if (!d->image) {
        return QSize();
    }
    return d->cropRect(d->image->width, d->image->height).size();
}

QSize X11Source::windowSize() const
{
    return d->image ? QSize(d->image->width, d->image->height) : QSize();
}

bool X11Source::pollFrame(QImage* out)
{
    Impl& s = *d;
    if (!s.dpy || s.captured == None || s.dead) {
        return false;
    }
    ++s.stats.polls;

    if (!s.image && !s.rebuild()) {
        s.dead = true;
        return false;
    }

    bool damaged = false;
    while (XPending(s.dpy) > 0) {
        XEvent event{};
        XNextEvent(s.dpy, &event);
        if (s.damage != 0 && event.type == s.damageEventBase + kDamageNotify) {
            damaged = true;
            ++s.stats.damageEvents;
        }
    }

    const bool guardDue = s.guardClock.elapsed() >= 500;
    const bool fallbackDue = s.damage == 0 && s.captureClock.elapsed() >= s.fallbackMs;

    if (guardDue) {
        s.guardClock.restart();
        XWindowAttributes attrs{};
        if (!s.readAttributes(&attrs)) {
            s.dead = true;
            s.lastError = QStringLiteral("目标窗口已消失");
            return false;
        }
        if (attrs.width != s.image->width || attrs.height != s.image->height) {
            s.needFull = true;
        }
        s.updateGeometry();
    }

    if (!damaged && !fallbackDue && !s.needFull) {
        return false;
    }

    // damage 先清空再抓：抓取过程中产生的新 damage 会再次置位，不会丢帧。
    if (damaged && s.damage != 0) {
        ErrorTrap trap;
        dmgSubtract(s.dpy, s.damage);
        trap.sync(s.dpy);
    }

    XWindowAttributes attrs{};
    if (!s.readAttributes(&attrs)) {
        s.dead = true;
        s.lastError = QStringLiteral("目标窗口已消失（BadWindow）");
        return false;
    }
    if (s.image->width != attrs.width || s.image->height != attrs.height) {
        if (!s.rebuild()) {
            s.dead = true;
            return false;
        }
        s.updateGeometry();
    }

    bool ok = false;
    int err = 0;
    {
        ErrorTrap trap;
        ok = XShmGetImage(s.dpy, s.pixmap, s.image, 0, 0, AllPlanes) != 0;
        err = trap.sync(s.dpy);
    }
    if (!ok || err != 0) {
        // pixmap 可能因窗口重建而失效：重建一次再试。
        if (!s.rebuild()) {
            s.dead = err == BadWindow || err == BadDrawable;
            s.lastError = QStringLiteral("XShmGetImage 失败（err=%1）").arg(err);
            return false;
        }
        ErrorTrap trap;
        ok = XShmGetImage(s.dpy, s.pixmap, s.image, 0, 0, AllPlanes) != 0;
        err = trap.sync(s.dpy);
        if (!ok || err != 0) {
            s.dead = true;
            s.lastError = QStringLiteral("XShmGetImage 失败（err=%1）").arg(err);
            return false;
        }
    }

    s.captureClock.restart();
    s.needFull = false;
    ++s.stats.captures;
    ++s.sequence;

    static bool debugOnce = qEnvironmentVariableIsSet("WS_DEBUG");
    if (debugOnce) {
        debugOnce = false;
        std::fprintf(stderr,
                     "x11_source: %dx%d depth=%d bpp=%d bpl=%d byteOrder=%d masks=%lx/%lx/%lx\n",
                     s.image->width, s.image->height, s.image->depth, s.image->bits_per_pixel,
                     s.image->bytes_per_line, s.image->byte_order, s.redMask, s.greenMask,
                     s.blueMask);
    }

    const int width = s.image->width;
    const int height = s.image->height;
    if (!out) {
        return true;
    }
    // GAP-003：裁剪后帧尺寸 = 窗口尺寸 - 四边。抓取仍然是整帧（XShmGetImage 抓进「整窗尺寸」
    // 的 SHM 图），只把子矩形拷进 out。选这个方案而不是「XShmGetImage 带 x/y/w/h 抓子矩形」：
    //   * SHM 图尺寸恒等于窗口尺寸 -> 现有的「窗口尺寸变化 -> rebuild」不变量完全不用改；
    //   * 裁剪矩形越界只会被 cropRect() 夹住；子矩形方案要求 SHM 图尺寸等于裁剪尺寸，
    //     窗口一变就要维护两套尺寸，且越界会直接 BadMatch；
    //   * 代价是把子矩形从整帧里再抄一遍（拷贝量按裁剪后尺寸算，比整帧小）。
    const QRect cropRect = s.cropRect(width, height);
    const int cropLeft = cropRect.x();
    const int cropTop = cropRect.y();
    const int outWidth = cropRect.width();
    const int outHeight = cropRect.height();
    if (out->width() != outWidth || out->height() != outHeight
        || out->format() != QImage::Format_RGB32) {
        *out = QImage(outWidth, outHeight, QImage::Format_RGB32);
    }

    const int srcStride = s.image->bytes_per_line;
    const int dstStride = out->bytesPerLine();
    const bool fourByte = s.image->bits_per_pixel == 32 && width > 0 && srcStride / width == 4;
    const bool standardLayout = (s.redMask == 0UL && s.greenMask == 0UL && s.blueMask == 0UL)
                                || (s.redMask == 0x00ff0000UL && s.greenMask == 0x0000ff00UL
                                    && s.blueMask == 0x000000ffUL);
    const bool direct = fourByte && standardLayout;
    if (direct) {
        const int rowBytes = outWidth * 4;
        for (int y = 0; y < outHeight; ++y) {
            const char* src = s.image->data + static_cast<size_t>(cropTop + y) * srcStride
                              + static_cast<size_t>(cropLeft) * 4;
            std::memcpy(out->scanLine(y), src, qMin(rowBytes, qMin(srcStride, dstStride)));
        }
    } else {
        const unsigned long redMask = s.redMask;
        const unsigned long greenMask = s.greenMask;
        const unsigned long blueMask = s.blueMask;
        auto shiftOf = [](unsigned long mask) {
            int shift = 0;
            while (shift < 32 && ((mask >> shift) & 1UL) == 0UL) {
                ++shift;
            }
            return shift;
        };
        auto maxOf = [](unsigned long mask) {
            const int shift = 0;
            Q_UNUSED(shift);
            int leading = 0;
            while (leading < 32 && ((mask >> leading) & 1UL) == 0UL) {
                ++leading;
            }
            int bits = 0;
            while (leading + bits < 32 && ((mask >> (leading + bits)) & 1UL) != 0UL) {
                ++bits;
            }
            return bits > 0 ? (1UL << bits) - 1UL : 0UL;
        };
        const int rShift = shiftOf(redMask);
        const int gShift = shiftOf(greenMask);
        const int bShift = shiftOf(blueMask);
        const unsigned long rMax = maxOf(redMask);
        const unsigned long gMax = maxOf(greenMask);
        const unsigned long bMax = maxOf(blueMask);
        for (int y = 0; y < outHeight; ++y) {
            auto* line = reinterpret_cast<QRgb*>(out->scanLine(y));
            for (int x = 0; x < outWidth; ++x) {
                const unsigned long pixel = XGetPixel(s.image, cropLeft + x, cropTop + y);
                const int r = int(((pixel & redMask) >> rShift) * 255UL / qMax(1UL, rMax));
                const int g = int(((pixel & greenMask) >> gShift) * 255UL / qMax(1UL, gMax));
                const int b = int(((pixel & blueMask) >> bShift) * 255UL / qMax(1UL, bMax));
                line[x] = qRgb(r, g, b);
            }
        }
    }
    if (s.duplicateMode == DuplicateFrameMode::AlwaysCheck) {
        if (s.prevFrame.size() == out->size() && s.prevFrame.format() == out->format()) {
            const size_t cmpBytes = static_cast<size_t>(
                qMin(outWidth * 4, qMin(s.prevFrame.bytesPerLine(), out->bytesPerLine())));
            bool identical = true;
            for (int y = 0; y < outHeight; ++y) {
                if (std::memcmp(s.prevFrame.constScanLine(y), out->constScanLine(y), cmpBytes) != 0) {
                    identical = false;
                    break;
                }
            }
            if (identical) {
                ++s.stats.duplicatesSkipped;
                return false;
            }
        }
        s.prevFrame = out->copy();
    }
    return true;
}

bool X11Source::isTargetAlive()
{
    Impl& s = *d;
    if (!s.dpy || s.captured == None || s.dead) {
        return false;
    }
    XWindowAttributes attrs{};
    if (!s.readAttributes(&attrs)) {
        s.dead = true;
        return false;
    }
    if (attrs.map_state != IsViewable || attrs.width <= 0 || attrs.height <= 0) {
        s.dead = true;
        return false;
    }
    if (s.image && (attrs.width != s.image->width || attrs.height != s.image->height)) {
        s.needFull = true;
    }
    return true;
}

QRect X11Source::targetRect() const
{
    return d->geometry;
}

QSize X11Source::sourceSize() const
{
    return d->image ? QSize(d->image->width, d->image->height) : QSize();
}

X11Source::Stats X11Source::stats() const
{
    return d->stats;
}

QString X11Source::lastError() const
{
    return d->lastError;
}

QString X11Source::modeName() const
{
    return d->stats.mode;
}

void X11Source::emergencyRestore()
{
    Impl& s = *d;
    if (!s.dpy) {
        return;
    }
    if (s.target != None && s.root != None) {
        const Atom state = XInternAtom(s.dpy, "_NET_WM_STATE", True);
        const Atom below = XInternAtom(s.dpy, "_NET_WM_STATE_BELOW", True);
        if (state != None && below != None) {
            XEvent event{};
            event.xclient.type = ClientMessage;
            event.xclient.window = s.target;
            event.xclient.message_type = state;
            event.xclient.format = 32;
            event.xclient.data.l[0] = 0;
            event.xclient.data.l[1] = static_cast<long>(below);
            event.xclient.data.l[3] = 1;
            XSendEvent(s.dpy, s.root, False,
                       SubstructureRedirectMask | SubstructureNotifyMask, &event);
        }
    }
    s.destroyDamage();
    s.cleanupShm();
    if (s.root != None) {
        const KeyCode escape = XKeysymToKeycode(s.dpy, XK_Escape);
        const KeyCode f1 = XKeysymToKeycode(s.dpy, XK_F1);
        if (escape) {
            XUngrabKey(s.dpy, escape, AnyModifier, s.root);
        }
        if (f1) {
            XUngrabKey(s.dpy, f1, AnyModifier, s.root);
        }
    }
    XSync(s.dpy, False);
    XCloseDisplay(s.dpy);
    s.dpy = nullptr;
}