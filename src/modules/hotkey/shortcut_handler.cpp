#include "shortcut_handler.h"
#include <QGuiApplication>

#ifdef Q_OS_LINUX
#include "portal_shortcut.h"
#include <QSocketNotifier>
#include <X11/XKBlib.h>
#include <X11/keysym.h>

struct GlobalHotKeyHandler::Binding {
    Display* display = XOpenDisplay(nullptr);
    std::unique_ptr<QSocketNotifier> notifier;
    bool pressed = false;

    ~Binding() {
        notifier.reset();
        if (display)
            XCloseDisplay(display); // Releases all grabs on this connection.
    }

    bool start(int key, int modifiers, GlobalHotKeyHandler* owner) {
        if (!display)
            return false;
        const auto symbol = key >= Qt::Key_F1 ? XK_F1 + key - Qt::Key_F1 : key;
        const auto code = XKeysymToKeycode(display, symbol);
        if (!code)
            return false;
        unsigned mask = 0;
        if (modifiers & Qt::CTRL) mask |= ControlMask;
        if (modifiers & Qt::SHIFT) mask |= ShiftMask;
        if (modifiers & Qt::ALT) mask |= Mod1Mask;
        if (modifiers & Qt::META) mask |= Mod4Mask;
        XkbSetDetectableAutoRepeat(display, True, nullptr);
        // XGrabKey reports conflicts asynchronously. Limit the error trap to these requests.
        static bool conflict;
        conflict = false;
        auto previous = XSetErrorHandler([](Display*, XErrorEvent*) {
            conflict = true;
            return 0;
        });
        for (unsigned locks : {0, LockMask, Mod2Mask, LockMask | Mod2Mask})
            XGrabKey(display, code, mask | locks, DefaultRootWindow(display), False, GrabModeAsync, GrabModeAsync);
        XSync(display, False);
        XSetErrorHandler(previous);
        if (conflict)
            return false;
        notifier = std::make_unique<QSocketNotifier>(ConnectionNumber(display), QSocketNotifier::Read);
        QObject::connect(notifier.get(), &QSocketNotifier::activated, owner, [this, owner] {
            while (XPending(display)) {
                XEvent event;
                XNextEvent(display, &event);
                if (event.type == KeyPress && !pressed) {
                    pressed = true;
                    emit owner->hotKeyActivate();
                } else if (event.type == KeyRelease) {
                    pressed = false;
                }
            }
        });
        return true;
    }
};
#elif defined(Q_OS_WIN)
#include <QAbstractNativeEventFilter>
#include <windows.h>

struct GlobalHotKeyHandler::Binding : QAbstractNativeEventFilter {
    GlobalHotKeyHandler* handler = nullptr;
    static constexpr int id = 0x4c32;

    ~Binding() override {
        if (handler) {
            qApp->removeNativeEventFilter(this);
            UnregisterHotKey(nullptr, id);
        }
    }

    bool start(int key, int modifiers, GlobalHotKeyHandler* owner) {
        UINT mask = MOD_NOREPEAT;
        if (modifiers & Qt::CTRL) mask |= MOD_CONTROL;
        if (modifiers & Qt::SHIFT) mask |= MOD_SHIFT;
        if (modifiers & Qt::ALT) mask |= MOD_ALT;
        if (modifiers & Qt::META) mask |= MOD_WIN;
        const UINT vk = key >= Qt::Key_F1 ? VK_F1 + key - Qt::Key_F1 : key;
        if (!RegisterHotKey(nullptr, id, mask, vk))
            return false;
        handler = owner;
        qApp->installNativeEventFilter(this);
        return true;
    }

    bool nativeEventFilter(const QByteArray&, void* message, long*) override {
        const auto* event = static_cast<MSG*>(message);
        if (event->message != WM_HOTKEY || event->wParam != id)
            return false;
        emit handler->hotKeyActivate();
        return true;
    }
};
#endif

GlobalHotKeyHandler::GlobalHotKeyHandler(QObject* parent) : QObject(parent) {}
GlobalHotKeyHandler::~GlobalHotKeyHandler() = default;

bool GlobalHotKeyHandler::usesPortal() {
#ifdef Q_OS_LINUX
    const auto platform = QGuiApplication::platformName();
    return platform.startsWith("wayland") || (platform == "xcb" &&
           (qgetenv("XDG_SESSION_TYPE") == "wayland" || !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")));
#else
    return false;
#endif
}

bool GlobalHotKeyHandler::portalActive() const {
#ifdef Q_OS_LINUX
    return portal && portal->active();
#else
    return false;
#endif
}

bool GlobalHotKeyHandler::available() {
#ifdef Q_OS_LINUX
    return usesPortal() ? QDBusConnection::sessionBus().isConnected() : QGuiApplication::platformName() == "xcb";
#elif defined(Q_OS_WIN)
    USEROBJECTFLAGS flags{};
    return GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), nullptr) &&
           (flags.dwFlags & WSF_VISIBLE);
#endif
}

bool GlobalHotKeyHandler::supported(const QKeySequence& sequence) {
    if (sequence.count() != 1)
        return sequence.isEmpty();
    const int key = sequence[0] & ~Qt::KeyboardModifierMask;
    if (sequence[0] & (Qt::KeypadModifier | Qt::GroupSwitchModifier))
        return false;
    return (key >= Qt::Key_F1 && key <= Qt::Key_F12) ||
           ((sequence[0] & (Qt::CTRL | Qt::ALT | Qt::META)) &&
            ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)));
}

bool GlobalHotKeyHandler::bind(const QKeySequence& sequence) {
    binding.reset();
#ifdef Q_OS_LINUX
    portal.reset();
#endif
    if (sequence.isEmpty())
        return true;
    if (!available() || !supported(sequence))
        return false;
#ifdef Q_OS_LINUX
    if (usesPortal()) {
        portal = std::make_unique<PortalShortcut>(sequence);
        connect(portal.get(), &PortalShortcut::activated, this, &GlobalHotKeyHandler::hotKeyActivate);
        connect(portal.get(), &PortalShortcut::failed, this, &GlobalHotKeyHandler::registrationFailed);
        return true;
    }
#endif
    auto next = std::make_unique<Binding>();
    if (!next->start(sequence[0] & ~Qt::KeyboardModifierMask, sequence[0] & Qt::KeyboardModifierMask, this))
        return false;
    binding = std::move(next);
    return true;
}
