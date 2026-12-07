#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QDir>
#include <QSet>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLibrary>
#include <QObject>
#include <QWindow>
#include <array>
#include <functional>
#include <optional>
#include <memory>
#include <cerrno>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <mmsystem.h>
#elif defined(Q_OS_LINUX)
#include <fcntl.h>
#include <linux/joystick.h>
#include <unistd.h>
#if (defined(__i386__) || defined(__x86_64__)) && __has_include(<sys/io.h>)
#include <sys/io.h>
#define HIASM_X86_PORT_IO
#endif
#endif

namespace HiasmSpecial {

class KeyHook final : public QObject {
public:
    using QObject::QObject;
    std::function<void(int, int)> changed;

    ~KeyHook() override {
#ifdef Q_OS_WIN
        hooks().removeAll(this);
        if (hooks().isEmpty() && handle()) {
            UnhookWindowsHookEx(handle());
            handle() = nullptr;
        }
#endif
    }

    bool start(bool global) {
#ifdef Q_OS_WIN
        if (global) {
            if (!handle()) handle() = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard, GetModuleHandleW(nullptr), 0);
            if (!handle()) return false;
            if (!hooks().contains(this)) hooks().append(this);
            return true;
        }
#else
        if (global) return false;
#endif
        qApp->installEventFilter(this);
        return true;
    }

    void consume() { if (handling_) consumed_ = true; }

    static quintptr window() {
#ifdef Q_OS_WIN
        return reinterpret_cast<quintptr>(GetForegroundWindow());
#else
        const auto *focus = QGuiApplication::focusWindow();
        return focus ? const_cast<QWindow *>(focus)->winId() : 0;
#endif
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease) return false;
        const auto *key = static_cast<QKeyEvent *>(event);
        const int type = key->isAutoRepeat() ? 2 : event->type() == QEvent::KeyRelease ? 1 : 0;
        // Qt sends both a release and a press for a repeated key.
        if (type == 2 && event->type() == QEvent::KeyRelease) return false;
#ifdef Q_OS_WIN
        if (key->nativeVirtualKey()) return notify(type, int(key->nativeVirtualKey()));
#endif
        return notify(type, key->key());
    }

private:
    bool notify(int type, int key) {
        if (handling_ || !changed) return false;
        handling_ = true;
        consumed_ = false;
        changed(type, key);
        handling_ = false;
        return consumed_;
    }

#ifdef Q_OS_WIN
    static HHOOK &handle() { static HHOOK hook = nullptr; return hook; }
    static QList<KeyHook *> &hooks() { static QList<KeyHook *> instances; return instances; }

    static LRESULT CALLBACK keyboard(int code, WPARAM message, LPARAM info) {
        if (code != HC_ACTION) return CallNextHookEx(handle(), code, message, info);
        static QSet<DWORD> pressed;
        const auto key = reinterpret_cast<const KBDLLHOOKSTRUCT *>(info)->vkCode;
        const bool released = message == WM_KEYUP || message == WM_SYSKEYUP;
        const int type = released ? 1 : pressed.contains(key) ? 2 : 0;
        if (released) pressed.remove(key);
        else pressed.insert(key);
        bool consumed = false;
        const auto listeners = hooks();
        for (auto *listener : listeners)
            if (hooks().contains(listener)) consumed |= listener->notify(type, int(key));
        return consumed ? 1 : CallNextHookEx(handle(), code, message, info);
    }
#endif
    bool handling_ = false;
    bool consumed_ = false;
};

class IoBus {
public:
    void setDevice(QString path) { file_.setFileName(path); }

    std::optional<quint32> read(qint64 port, int bytes) {
        if (!access(port, bytes)) return {};
        if (file_.isOpen()) {
            const auto buffer = file_.read(bytes);
            if (buffer.size() != bytes) return {};
            quint32 value = 0;
            for (int i = 0; i < bytes; ++i) value |= quint32(quint8(buffer[i])) << (8 * i);
            return value;
        }
#ifdef Q_OS_WIN
        switch (bytes) {
        case 1: return win_->readByte(short(port)) & 0xFF;
        case 2: return win_->readWord(ushort(port)) & 0xFFFF;
        case 4: return quint32(win_->readDWord(ulong(port)));
        }
#elif defined(HIASM_X86_PORT_IO)
        quint32 value = 0;
        switch (bytes) {
        case 1: value = inb(port); break;
        case 2: value = inw(port); break;
        case 4: value = inl(port); break;
        }
        ioperm(port, bytes, 0);
        return value;
#endif
        return {};
    }

    bool write(qint64 port, int bytes, quint32 value) {
        if (!access(port, bytes)) return false;
        if (file_.isOpen()) {
            QByteArray buffer(bytes, Qt::Uninitialized);
            for (int i = 0; i < bytes; ++i) buffer[i] = char(value >> (8 * i));
            return file_.write(buffer) == bytes && file_.flush();
        }
#ifdef Q_OS_WIN
        switch (bytes) {
        case 1: win_->writeByte(short(port), short(value & 0xFF)); break;
        case 2: win_->writeWord(ushort(port), ushort(value)); break;
        case 4: win_->writeDWord(ulong(port), ulong(value)); break;
        }
        return true;
#elif defined(HIASM_X86_PORT_IO)
        switch (bytes) {
        case 1: outb(value, port); break;
        case 2: outw(value, port); break;
        case 4: outl(value, port); break;
        }
        ioperm(port, bytes, 0);
        return true;
#else
        return false;
#endif
    }

private:
    bool access(qint64 port, int bytes) {
        if (port < 0 || port > 0x10000 - bytes || (bytes != 1 && bytes != 2 && bytes != 4)) return false;
        if (!file_.fileName().isEmpty())
            return (file_.isOpen() || file_.open(QIODevice::ReadWrite | QIODevice::ExistingOnly | QIODevice::Unbuffered)) && file_.seek(port);
#ifdef Q_OS_WIN
        if (!win_) win_ = std::make_unique<WindowsIo>();
        return win_->available(bytes);
#elif defined(HIASM_X86_PORT_IO)
        return ioperm(port, bytes, 1) == 0;
#else
        return false;
#endif
    }

#ifdef Q_OS_WIN
    struct WindowsIo {
        using IsOpen = BOOL (WINAPI *)();
        QLibrary library{QDir::toNativeSeparators(QCoreApplication::applicationDirPath() +
#ifdef Q_PROCESSOR_X86_64
            QStringLiteral("/inpoutx64.dll")
#else
            QStringLiteral("/inpout32.dll")
#endif
        )};
        IsOpen isOpen = reinterpret_cast<IsOpen>(library.resolve("IsInpOutDriverOpen"));
        short (WINAPI *readByte)(short) = reinterpret_cast<decltype(readByte)>(library.resolve("Inp32"));
        void (WINAPI *writeByte)(short, short) = reinterpret_cast<decltype(writeByte)>(library.resolve("Out32"));
        ushort (WINAPI *readWord)(ushort) = reinterpret_cast<decltype(readWord)>(library.resolve("DlPortReadPortUshort"));
        void (WINAPI *writeWord)(ushort, ushort) = reinterpret_cast<decltype(writeWord)>(library.resolve("DlPortWritePortUshort"));
        ulong (WINAPI *readDWord)(ulong) = reinterpret_cast<decltype(readDWord)>(library.resolve("DlPortReadPortUlong"));
        void (WINAPI *writeDWord)(ulong, ulong) = reinterpret_cast<decltype(writeDWord)>(library.resolve("DlPortWritePortUlong"));

        bool available(int bytes) const {
            return isOpen && isOpen() && (bytes == 1 ? readByte && writeByte :
                bytes == 2 ? readWord && writeWord : readDWord && writeDWord);
        }

        ~WindowsIo() { if (library.isLoaded()) library.unload(); }
    };
    std::unique_ptr<WindowsIo> win_;
#endif
    QFile file_;
};

class PortIO final : public QObject {
public:
    using QObject::QObject;
    IoBus bus;
    qint64 base = 0;
    int count = 1;
    int width = 1;

    std::optional<quint32> read(qint64 index) {
        const auto port = address(index);
        return port ? bus.read(*port, width) : std::nullopt;
    }

    bool write(qint64 index, quint32 value) {
        const auto port = address(index);
        return port && bus.write(*port, width, value);
    }

private:
    std::optional<qint64> address(qint64 index) const {
        if (index < 0 || index >= count || index > 0xffff || base < 0 || base > 0xffff) return {};
        return base + index;
    }
};

class ParallelPort final : public QObject {
public:
    using QObject::QObject;
    IoBus bus;
    int status = 0;
    int changed = 0;

    void select(int port) {
        port_ = port >= 1 && port <= int(addresses_.size()) ? addresses_[port - 1] : -1;
        status = read(1).value_or(0);
        changed = 0;
    }

    std::optional<quint32> read(int offset) {
        if (port_ < 0) return {};
        return bus.read(port_ + offset, 1);
    }

    bool write(int offset, quint32 value) {
        return port_ >= 0 && bus.write(port_ + offset, 1, value);
    }

    bool setBit(int bit, bool set) {
        const auto value = read(0);
        if (!value) return false;
        const quint32 mask = 1u << bit;
        return write(0, set ? *value | mask : *value & ~mask);
    }

    bool check() {
        const auto value = read(1);
        if (!value) return false;
        changed = status ^ *value;
        status = int(*value);
        return true;
    }

    QString info(QString format) {
        int count = 0;
        for (int i = 0; i < int(addresses_.size()); ++i) {
            const auto value = bus.read(addresses_[i] + 1, 1);
            const bool responds = value && *value != 0xff;
            count += responds;
            format.replace(QStringLiteral("%") + QString::number(i + 1),
                           responds ? QString::number(addresses_[i], 16).toUpper() : QStringLiteral("none"));
        }
        return format.replace(QStringLiteral("%0"), QString::number(count));
    }

private:
    static constexpr std::array<int, 3> addresses_{{0x378, 0x278, 0x3bc}};
    int port_ = -1;
};

class GamePort final : public QObject {
public:
    using QObject::QObject;
    int device = 0;
    std::array<int, 4> axis{};
    quint32 buttons = 0;

    ~GamePort() override {
#ifdef Q_OS_LINUX
        if (fd_ >= 0) ::close(fd_);
#endif
    }

    bool poll() {
#ifdef Q_OS_WIN
        using Read = MMRESULT (WINAPI *)(UINT, LPJOYINFOEX);
        static const auto read = reinterpret_cast<Read>(QLibrary::resolve(QStringLiteral("winmm"), "joyGetPosEx"));
        JOYINFOEX state{};
        state.dwSize = sizeof(state);
        state.dwFlags = JOY_RETURNALL;
        if (!read || read(UINT(device), &state) != JOYERR_NOERROR) return false;
        axis = {int(state.dwXpos), int(state.dwYpos), int(state.dwZpos), int(state.dwRpos)};
        buttons = state.dwButtons;
        return true;
#elif defined(Q_OS_LINUX)
        if (fd_ < 0) {
            const auto path = QStringLiteral("/dev/input/js%1").arg(device);
            fd_ = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd_ < 0) return false;
            axis.fill(0);
            buttons = 0;
        }
        js_event event{};
        ssize_t size;
        do {
            size = ::read(fd_, &event, sizeof(event));
            if (size == sizeof(event)) {
                const int type = event.type & ~JS_EVENT_INIT;
                if (type == JS_EVENT_AXIS && event.number < axis.size())
                    axis[event.number] = int(event.value) + 32768;
                if (type == JS_EVENT_BUTTON && event.number < 32) {
                    const quint32 mask = quint32(1) << event.number;
                    buttons = event.value ? buttons | mask : buttons & ~mask;
                }
            }
        } while (size == sizeof(event));
        if (size < 0 && (errno == EAGAIN || errno == EINTR)) return true;
        ::close(fd_);
        fd_ = -1;
#endif
        return false;
    }

private:
#ifdef Q_OS_LINUX
    int fd_ = -1;
#endif
};

}

#ifdef HIASM_X86_PORT_IO
#undef HIASM_X86_PORT_IO
#endif
