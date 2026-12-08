#pragma once

#include "system_info.h"
#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QShortcut>
#include <QWidget>
#include <array>
#include <functional>
#include <memory>

namespace HiasmSystem {

inline QScreen *screen() { return QGuiApplication::primaryScreen(); }
inline QRect screenArea(bool available = false) {
    if (const auto *display = screen()) return available ? display->availableGeometry() : display->geometry();
    return {};
}

inline int screenValue(int field) {
    const auto *display = screen();
    if (!display) return 0;
    switch (field) {
    case 0: return display->depth();
    case 1: return qRound(display->refreshRate());
    case 2: return qRound(display->logicalDotsPerInchX());
    default: return qRound(display->logicalDotsPerInchY());
    }
}

inline void changeScreen(int width, int height, int frequency, int depth, bool persist) {
#ifdef Q_OS_WIN
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode)) return;
    mode.dmFields = 0;
    if (width > 0) { mode.dmPelsWidth = DWORD(width); mode.dmFields |= DM_PELSWIDTH; }
    if (height > 0) { mode.dmPelsHeight = DWORD(height); mode.dmFields |= DM_PELSHEIGHT; }
    if (frequency > 0) { mode.dmDisplayFrequency = DWORD(frequency); mode.dmFields |= DM_DISPLAYFREQUENCY; }
    if (depth > 0) { mode.dmBitsPerPel = DWORD(depth); mode.dmFields |= DM_BITSPERPEL; }
    if (mode.dmFields && ChangeDisplaySettingsW(&mode, CDS_TEST) == DISP_CHANGE_SUCCESSFUL)
        ChangeDisplaySettingsW(&mode, persist ? CDS_UPDATEREGISTRY : 0);
#else
    Q_UNUSED(width); Q_UNUSED(height); Q_UNUSED(frequency); Q_UNUSED(depth); Q_UNUSED(persist);
#endif
}

inline QStringList screenModes(const QString &mask) {
    QStringList modes;
    const auto format = [&mask](int w, int h, int b, int f) {
        return QString(mask).replace(QStringLiteral("%h"), QString::number(h))
            .replace(QStringLiteral("%v"), QString::number(w)).replace(QStringLiteral("%bpp"), QString::number(b))
            .replace(QStringLiteral("%f"), QString::number(f));
    };
#ifdef Q_OS_WIN
    for (DWORD i = 0;; ++i) {
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (!EnumDisplaySettingsW(nullptr, i, &mode)) break;
        modes.append(format(int(mode.dmPelsWidth), int(mode.dmPelsHeight),
                            int(mode.dmBitsPerPel), int(mode.dmDisplayFrequency)));
    }
#else
    for (const auto *display : QGuiApplication::screens())
        modes.append(format(display->size().width(), display->size().height(), display->depth(), qRound(display->refreshRate())));
#endif
    return modes;
}

inline Qt::Key qtKey(int code) {
    switch (code) {
    case 0x08: return Qt::Key_Backspace;
    case 0x09: return Qt::Key_Tab;
    case 0x0d: return Qt::Key_Return;
    case 0x10: return Qt::Key_Shift;
    case 0x11: return Qt::Key_Control;
    case 0x12: return Qt::Key_Alt;
    case 0x1b: return Qt::Key_Escape;
    case 0x21: return Qt::Key_PageUp;
    case 0x22: return Qt::Key_PageDown;
    case 0x23: return Qt::Key_End;
    case 0x24: return Qt::Key_Home;
    case 0x25: return Qt::Key_Left;
    case 0x26: return Qt::Key_Up;
    case 0x27: return Qt::Key_Right;
    case 0x28: return Qt::Key_Down;
    case 0x2d: return Qt::Key_Insert;
    case 0x2e: return Qt::Key_Delete;
    default: return code >= 0x70 && code <= 0x87 ? Qt::Key(Qt::Key_F1 + code - 0x70) : Qt::Key(code);
    }
}

inline bool keyPressed(int code) {
    if (code < 0 || code > 255) return false;
#ifdef Q_OS_WIN
    return GetKeyState(code) < 0;
#else
    auto key = qtKey(code);
    if (code == 0xa0 || code == 0xa1) key = Qt::Key_Shift;
    if (code == 0xa2 || code == 0xa3) key = Qt::Key_Control;
    if (code == 0xa4 || code == 0xa5) key = Qt::Key_Alt;
    const auto modifiers = QGuiApplication::keyboardModifiers();
    if (key == Qt::Key_Shift) return modifiers.testFlag(Qt::ShiftModifier);
    if (key == Qt::Key_Control) return modifiers.testFlag(Qt::ControlModifier);
    if (key == Qt::Key_Alt) return modifiers.testFlag(Qt::AltModifier);
    if (code == 0x5b || code == 0x5c) return modifiers.testFlag(Qt::MetaModifier);
    return false;
#endif
}

inline int keyToggle(int code) {
#ifdef Q_OS_WIN
    return code >= 0 && code <= 255 ? GetKeyState(code) & 1 : 0;
#else
    Q_UNUSED(code);
    return 0;
#endif
}

inline void keyboardState(int index, bool value) {
#ifdef Q_OS_WIN
    BYTE keys[256]{};
    if (index >= 0 && index < 256 && GetKeyboardState(keys)) {
        keys[index] = value ? 1 : 0;
        SetKeyboardState(keys);
    }
#else
    Q_UNUSED(index); Q_UNUSED(value);
#endif
}

inline Qt::KeyboardModifiers keyModifiers(bool alt, bool control, bool shift, bool meta = false) {
    Qt::KeyboardModifiers result;
    if (alt) result |= Qt::AltModifier;
    if (control) result |= Qt::ControlModifier;
    if (shift) result |= Qt::ShiftModifier;
    if (meta) result |= Qt::MetaModifier;
    return result;
}

inline void sendKey(qint64 window, int code, int mode, bool alt, bool control, bool shift) {
    if (code < 1 || code > 255) return;
#ifdef Q_OS_WIN
    if (window && !SetForegroundWindow(reinterpret_cast<HWND>(quintptr(window)))) return;
    QList<INPUT> events;
    const auto add = [&events](int key, bool up) {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = WORD(key);
        input.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
        if ((key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE ||
            key == VK_RCONTROL || key == VK_RMENU || key == VK_LWIN || key == VK_RWIN)
            input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        events.append(input);
    };
    if (mode == 0) {
        if (alt) add(VK_MENU, false);
        if (control) add(VK_CONTROL, false);
        if (shift) add(VK_SHIFT, false);
    }
    if (mode != 2) add(code, false);
    if (mode != 1) add(code, true);
    if (mode == 0) {
        if (shift) add(VK_SHIFT, true);
        if (control) add(VK_CONTROL, true);
        if (alt) add(VK_MENU, true);
    }
    SendInput(UINT(events.size()), events.data(), sizeof(INPUT));
#else
    auto *target = window ? QWidget::find(WId(window)) : QApplication::focusWidget();
    if (!target) return;
    if (target->focusWidget()) target = target->focusWidget();
    const auto modifiers = keyModifiers(alt, control, shift);
    const auto key = qtKey(code);
    const auto text = code >= 32 && code <= 90 ? QString(QChar(ushort(code))) : QString();
    if (mode != 2) { QKeyEvent event(QEvent::KeyPress, key, modifiers, text); QApplication::sendEvent(target, &event); }
    if (mode != 1) { QKeyEvent event(QEvent::KeyRelease, key, modifiers, text); QApplication::sendEvent(target, &event); }
#endif
}

inline void sendMouse(int button, int mode, int wheel = 0) {
    if (button < 1 || button > 3) return;
#ifdef Q_OS_WIN
    constexpr DWORD down[]{MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_MIDDLEDOWN};
    constexpr DWORD up[]{MOUSEEVENTF_LEFTUP, MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_MIDDLEUP};
    INPUT input{};
    input.type = INPUT_MOUSE;
    if (wheel) {
        input.mi.dwFlags = MOUSEEVENTF_WHEEL;
        input.mi.mouseData = DWORD(wheel);
    } else {
        if (mode != 2) input.mi.dwFlags |= down[button - 1];
        if (mode != 1) input.mi.dwFlags |= up[button - 1];
    }
    SendInput(1, &input, sizeof(input));
#else
    const auto global = QCursor::pos();
    auto *widget = QApplication::widgetAt(global);
    if (!widget) return;
    const auto local = QPointF(widget->mapFromGlobal(global));
    if (wheel) {
        QWheelEvent event(local, global, {}, QPoint(0, wheel), Qt::NoButton,
                          QGuiApplication::keyboardModifiers(), Qt::NoScrollPhase, false);
        QApplication::sendEvent(widget, &event);
        return;
    }
    const Qt::MouseButton buttons[]{Qt::LeftButton, Qt::RightButton, Qt::MiddleButton};
    const auto which = buttons[button - 1];
    const auto send = [widget, local, global, which](bool release) {
        QMouseEvent event(release ? QEvent::MouseButtonRelease : QEvent::MouseButtonPress, local, global,
                          which, release ? Qt::NoButton : which, QGuiApplication::keyboardModifiers());
        QApplication::sendEvent(widget, &event);
    };
    if (mode != 2) send(false);
    if (mode != 1) send(true);
#endif
}

class HotKey final : public QObject, public QAbstractNativeEventFilter {
public:
    using QObject::QObject;
    ~HotKey() override { stop(); }
    int key = 0;
    bool alt = false, control = false, shift = false, meta = false;
    std::function<void()> activated;

    bool start(QWidget &form) {
        stop();
        if (key <= 0 || key > 255) return false;
#ifdef Q_OS_WIN
        const auto window = reinterpret_cast<HWND>(form.winId());
        static int next = 0;
        id_ = ++next;
        const auto flags = (alt ? MOD_ALT : 0) | (control ? MOD_CONTROL : 0) |
            (shift ? MOD_SHIFT : 0) | (meta ? MOD_WIN : 0);
        if (!RegisterHotKey(window, id_, UINT(flags), UINT(key))) return false;
        window_ = window;
        QCoreApplication::instance()->installNativeEventFilter(this);
#else
        shortcut_ = new QShortcut(QKeySequence(QKeyCombination(keyModifiers(alt, control, shift, meta), qtKey(key))), &form);
        shortcut_->setContext(Qt::ApplicationShortcut);
        connect(shortcut_, &QShortcut::activated, this, [this] { if (activated) activated(); });
#endif
        return true;
    }
    void stop() {
#ifdef Q_OS_WIN
        if (!window_) return;
        if (QCoreApplication::instance()) QCoreApplication::instance()->removeNativeEventFilter(this);
        UnregisterHotKey(window_, id_);
        window_ = nullptr;
#else
        delete shortcut_;
        shortcut_ = nullptr;
#endif
    }
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override {
#ifdef Q_OS_WIN
        const auto *event = static_cast<MSG *>(message);
        if (event->message == WM_HOTKEY && event->hwnd == window_ && int(event->wParam) == id_) {
            if (activated) activated();
            return true;
        }
#else
        Q_UNUSED(message);
#endif
        return false;
    }
private:
#ifdef Q_OS_WIN
    HWND window_ = nullptr;
    int id_ = 0;
#else
    QPointer<QShortcut> shortcut_;
#endif
};

class DesktopSwitch final : public QObject {
public:
    using QObject::QObject;
    ~DesktopSwitch() override { stop(); }
    bool alt = false, control = false, shift = false, meta = false;
    std::function<void(int)> changed;

    int start(QWidget &form, int initial) {
        stop();
        form_ = &form;
        current_ = qBound(1, initial, 5) - 1;
        for (int i = 0; i < 5; ++i) {
            auto key = std::make_unique<HotKey>();
            key->key = '1' + i;
            key->alt = alt; key->control = control; key->shift = shift; key->meta = meta;
            key->activated = [this, i] { select(i + 1); };
            if (!key->start(form)) {
                stop();
                return 3;
            }
            hotkeys_[i] = std::move(key);
        }
        return 0;
    }

    void stop() {
        for (auto &hotkey : hotkeys_) hotkey.reset();
        if (form_) for (auto &desktop : desktops_) {
            for (const auto &window : desktop) if (window) window->show();
            desktop.clear();
        }
        form_.clear();
    }

    void select(int desktop) {
        const auto next = desktop - 1;
        if (!form_ || next < 0 || next >= 5 || next == current_) return;
        auto &old = desktops_[current_];
        old.clear();
        for (auto *window : QApplication::topLevelWidgets()) {
            if (window == form_ || !window->isVisible() || window->windowType() == Qt::Popup ||
                window->windowType() == Qt::ToolTip) continue;
            old.append(window);
            window->hide();
        }
        current_ = next;
        for (const auto &window : desktops_[next]) if (window) window->show();
        if (changed) changed(desktop);
    }
private:
    QPointer<QWidget> form_;
    int current_ = 0;
    std::array<std::unique_ptr<HotKey>, 5> hotkeys_;
    std::array<QList<QPointer<QWidget>>, 5> desktops_;
};

inline int pointerVisible(bool visible) {
#ifdef Q_OS_WIN
    return ShowCursor(visible);
#else
    if (!visible && !QGuiApplication::overrideCursor()) QGuiApplication::setOverrideCursor(Qt::BlankCursor);
    else if (visible && QGuiApplication::overrideCursor() &&
             QGuiApplication::overrideCursor()->shape() == Qt::BlankCursor) QGuiApplication::restoreOverrideCursor();
    return visible ? 0 : -1;
#endif
}

}
