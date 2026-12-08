#pragma once

#include "system_info.h"
#include <QLibrary>
#include <QStandardPaths>
#include <QTimer>
#include <QImage>
#include <functional>

#ifdef Q_OS_WIN
#include <winioctl.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

namespace HiasmSystem {

enum PowerAction { Reboot, Shutdown, Suspend, LogOff, Hibernate, Lock, PowerOff };

inline void power(PowerAction action, bool quick) {
#ifdef Q_OS_WIN
    if (action == Lock) { LockWorkStation(); return; }
    if (action == Suspend || action == Hibernate) {
        QLibrary library(QStringLiteral("powrprof"));
        using SuspendFn = BOOLEAN(WINAPI *)(BOOLEAN, BOOLEAN, BOOLEAN);
        const auto suspend = reinterpret_cast<SuspendFn>(library.resolve("SetSuspendState"));
        if (suspend) suspend(action == Hibernate, quick, FALSE);
        return;
    }
    HANDLE token = nullptr;
    TOKEN_PRIVILEGES old{};
    DWORD oldSize = sizeof(old);
    bool adjusted = false;
    if (action != LogOff && OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        TOKEN_PRIVILEGES requested{};
        requested.PrivilegeCount = 1;
        if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &requested.Privileges[0].Luid)) {
            requested.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            adjusted = AdjustTokenPrivileges(token, FALSE, &requested, oldSize, &old, &oldSize);
        }
    }
    UINT flags = EWX_SHUTDOWN;
    if (action == Reboot) flags = EWX_REBOOT;
    else if (action == LogOff) flags = EWX_LOGOFF;
    else if (action == PowerOff) flags = EWX_POWEROFF;
    ExitWindowsEx(flags | (quick ? EWX_FORCEIFHUNG : 0), SHTDN_REASON_FLAG_PLANNED);
    if (adjusted) AdjustTokenPrivileges(token, FALSE, &old, 0, nullptr, nullptr);
    if (token) CloseHandle(token);
#else
    Q_UNUSED(action); Q_UNUSED(quick);
#endif
}

inline int diskType(const QString &path) {
#ifdef Q_OS_WIN
    return int(GetDriveTypeW(reinterpret_cast<LPCWSTR>(path.utf16())));
#else
    const QStorageInfo disk(path);
    return disk.isValid() && disk.isReady() ? 3 : 1;
#endif
}

inline uint serialNumber(const QString &path) {
#ifdef Q_OS_WIN
    DWORD serial = 0;
    GetVolumeInformationW(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr, 0, &serial, nullptr, nullptr, nullptr, 0);
    return serial;
#else
    Q_UNUSED(path);
    return 0;
#endif
}

inline bool diskLabel(const QString &path, const QString &name) {
#ifdef Q_OS_WIN
    return SetVolumeLabelW(reinterpret_cast<LPCWSTR>(path.utf16()), reinterpret_cast<LPCWSTR>(name.utf16()));
#else
    Q_UNUSED(path); Q_UNUSED(name);
    return false;
#endif
}

inline int eject(const QString &letter) {
#ifdef Q_OS_WIN
    const auto path = QDir::toNativeSeparators(volumePath(letter));
    if (path.size() < 3 || !path.at(0).isLetter() || path.at(1) != u':') return 1;
    if (diskType(path) != DRIVE_REMOVABLE && diskType(path) != DRIVE_CDROM) return 2;
    const QString device = QStringLiteral("\\\\.\\") + path.left(2);
    const auto volume = CreateFileW(reinterpret_cast<LPCWSTR>(device.utf16()), GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (volume == INVALID_HANDLE_VALUE) return 6;
    DWORD bytes = 0;
    const auto command = [&](DWORD code) { return DeviceIoControl(volume, code, nullptr, 0, nullptr, 0, &bytes, nullptr); };
    int status = 0;
    if (!command(FSCTL_LOCK_VOLUME)) status = 3;
    else if (!command(FSCTL_DISMOUNT_VOLUME)) status = 4;
    else if (!command(IOCTL_STORAGE_EJECT_MEDIA)) status = 7;
    CloseHandle(volume);
    return status;
#else
    Q_UNUSED(letter);
    return 2;
#endif
}

inline QVariantList diskTuple(const QStorageInfo &disk) {
    const auto path = QDir::toNativeSeparators(disk.rootPath());
    return {path, diskType(path), disk.name(), serialNumber(path), QString::fromUtf8(disk.fileSystemType())};
}

class VolumeMonitor final : public QObject {
public:
    explicit VolumeMonitor(QObject *parent) : QObject(parent), volumes_(volumes()) {
        timer_.setInterval(500);
        connect(&timer_, &QTimer::timeout, this, [this] {
            const auto next = volumes();
            const auto old = std::exchange(volumes_, next);
            for (const auto &path : next - old) if (arrived) arrived(path);
            for (const auto &path : old - next) if (removed) removed(path);
        });
        timer_.start();
    }
    std::function<void(const QString &)> arrived, removed;
private:
    static QSet<QString> volumes() {
        QSet<QString> result;
        for (const auto &disk : QStorageInfo::mountedVolumes()) {
            if (!disk.isReady()) continue;
            const auto path = QDir::toNativeSeparators(disk.rootPath());
#ifdef Q_OS_WIN
            const auto kind = diskType(path);
            if (kind == DRIVE_REMOVABLE || kind == DRIVE_CDROM) result.insert(path.left(1));
#else
            if (path.startsWith(QStringLiteral("/media/")) || path.startsWith(QStringLiteral("/run/media/")) ||
                path.startsWith(QStringLiteral("/Volumes/"))) result.insert(path);
#endif
        }
        return result;
    }
    QSet<QString> volumes_;
    QTimer timer_;
};

inline QString registryPath(int root, QString key) {
    static const QStringList roots{"HKEY_CLASSES_ROOT", "HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE",
                                   "HKEY_USERS", "HKEY_CURRENT_CONFIG"};
    return roots.value(root, roots.at(1)) + u'\\' + key.replace(u'/', u'\\');
}

#ifdef Q_OS_WIN
inline HKEY registryRoot(int root) {
    switch (root) {
    case 0: return HKEY_CLASSES_ROOT;
    case 2: return HKEY_LOCAL_MACHINE;
    case 3: return HKEY_USERS;
    case 4: return HKEY_CURRENT_CONFIG;
    default: return HKEY_CURRENT_USER;
    }
}
#endif

inline bool registryExists(int root, const QString &path) {
#ifdef Q_OS_WIN
    HKEY key = nullptr;
    const auto ok = RegOpenKeyExW(registryRoot(root), reinterpret_cast<LPCWSTR>(path.utf16()), 0, KEY_READ, &key);
    if (ok == ERROR_SUCCESS) RegCloseKey(key);
    return ok == ERROR_SUCCESS;
#else
    Q_UNUSED(root); Q_UNUSED(path);
    return false;
#endif
}

inline void registryRemoveKey(int root, const QString &path, bool recursive) {
#ifdef Q_OS_WIN
    if (path.isEmpty()) return;
    const auto name = reinterpret_cast<LPCWSTR>(path.utf16());
    if (recursive) RegDeleteTreeW(registryRoot(root), name);
    else RegDeleteKeyW(registryRoot(root), name);
#else
    Q_UNUSED(root); Q_UNUSED(path); Q_UNUSED(recursive);
#endif
}

inline QStringList registryChildren(int root, const QString &path, bool groups) {
#ifdef Q_OS_WIN
    QSettings settings(registryPath(root, path), QSettings::NativeFormat);
    return groups ? settings.childGroups() : settings.childKeys();
#else
    Q_UNUSED(root); Q_UNUSED(path); Q_UNUSED(groups);
    return {};
#endif
}

inline void registryRemoveValue(int root, const QString &path, const QString &label) {
#ifdef Q_OS_WIN
    HKEY key = nullptr;
    if (RegOpenKeyExW(registryRoot(root), reinterpret_cast<LPCWSTR>(path.utf16()), 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return;
    RegDeleteValueW(key, reinterpret_cast<LPCWSTR>(label.utf16()));
    RegCloseKey(key);
#else
    Q_UNUSED(root); Q_UNUSED(path); Q_UNUSED(label);
#endif
}

inline qint64 keyboardLayout(qint64 window = 0) {
#ifdef Q_OS_WIN
    const auto thread = window ? GetWindowThreadProcessId(reinterpret_cast<HWND>(quintptr(window)), nullptr) : 0;
    return qint64(quintptr(GetKeyboardLayout(thread)));
#else
    Q_UNUSED(window);
    return 0;
#endif
}

inline QString keyboardLayoutName() {
#ifdef Q_OS_WIN
    wchar_t text[KL_NAMELENGTH]{};
    return GetKeyboardLayoutNameW(text) ? QString::fromWCharArray(text) : QString();
#else
    return {};
#endif
}

inline void loadKeyboardLayout(const QString &name) {
#ifdef Q_OS_WIN
    LoadKeyboardLayoutW(reinterpret_cast<LPCWSTR>(name.utf16()), KLF_ACTIVATE | KLF_SETFORPROCESS);
#else
    Q_UNUSED(name);
#endif
}

class OpticalDrive final : public QObject {
public:
    using QObject::QObject;
    ~OpticalDrive() override {
#ifdef Q_OS_WIN
        if (locked_ != INVALID_HANDLE_VALUE) CloseHandle(locked_);
#endif
        close();
    }
    static QString select(QString drive) {
        if (drive != QStringLiteral("*")) return QDir::toNativeSeparators(volumePath(std::move(drive)));
#ifdef Q_OS_WIN
        for (char16_t letter = u'A'; letter <= u'Z'; ++letter) {
            const auto root = QString(QChar(letter)) + QStringLiteral(":\\");
            if (GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16())) == DRIVE_CDROM) return root;
        }
#endif
        return {};
    }
    bool command(const QString &drive, const QString &action, QString *answer = nullptr) {
#ifdef Q_OS_WIN
        if (!open(drive)) return false;
        return mci(action + u' ' + alias_, answer);
#else
        Q_UNUSED(drive); Q_UNUSED(action); Q_UNUSED(answer);
        return false;
#endif
    }
    bool request(const QString &drive, const QString &action, QString *answer = nullptr) {
#ifdef Q_OS_WIN
        if (!open(drive)) return false;
        return mci(QStringLiteral("set ") + alias_ + u' ' + action, answer);
#else
        Q_UNUSED(drive); Q_UNUSED(action); Q_UNUSED(answer);
        return false;
#endif
    }
    bool present(const QString &drive) {
#ifdef Q_OS_WIN
        QString result;
        if (!open(drive)) return false;
        return mci(QStringLiteral("status ") + alias_ + QStringLiteral(" media present"), &result) &&
            result.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0;
#else
        Q_UNUSED(drive);
        return false;
#endif
    }
    void lock(const QString &drive, bool value) {
#ifdef Q_OS_WIN
        if (!value) {
            if (locked_ == INVALID_HANDLE_VALUE) return;
            PREVENT_MEDIA_REMOVAL option{FALSE};
            DWORD result = 0;
            DeviceIoControl(locked_, IOCTL_STORAGE_MEDIA_REMOVAL, &option, sizeof(option), nullptr, 0, &result, nullptr);
            CloseHandle(std::exchange(locked_, INVALID_HANDLE_VALUE));
            return;
        }
        if (locked_ != INVALID_HANDLE_VALUE) return;
        if (drive.size() < 2 || !drive.at(0).isLetter() || drive.at(1) != u':') return;
        const auto path = QStringLiteral("\\\\.\\") + drive.left(2);
        const auto handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return;
        PREVENT_MEDIA_REMOVAL option{TRUE};
        DWORD result = 0;
        if (DeviceIoControl(handle, IOCTL_STORAGE_MEDIA_REMOVAL, &option, sizeof(option), nullptr, 0, &result, nullptr))
            locked_ = handle;
        else CloseHandle(handle);
#else
        Q_UNUSED(drive); Q_UNUSED(value);
#endif
    }
private:
    void close() {
#ifdef Q_OS_WIN
        if (!drive_.isEmpty()) mci(QStringLiteral("close ") + alias_);
        drive_.clear();
#endif
    }
#ifdef Q_OS_WIN
    bool open(const QString &drive) {
        if (drive.size() < 2 || !drive.at(0).isLetter() || drive.at(1) != u':') return false;
        if (drive_ == drive) return true;
        close();
        if (alias_.isEmpty()) alias_ = QStringLiteral("hiasmcd") + QString::number(quintptr(this));
        if (!mci(QStringLiteral("open ") + drive.left(2) + QStringLiteral(" type cdaudio alias ") + alias_)) return false;
        drive_ = drive;
        return true;
    }
    static bool mci(const QString &text, QString *answer = nullptr) {
        static QLibrary library(QStringLiteral("winmm"));
        using Command = DWORD(WINAPI *)(LPCWSTR, LPWSTR, UINT, HWND);
        static const auto send = reinterpret_cast<Command>(library.resolve("mciSendStringW"));
        if (!send) return false;
        wchar_t result[256]{};
        const auto error = send(reinterpret_cast<LPCWSTR>(text.utf16()), result, 256, nullptr);
        if (answer) *answer = QString::fromWCharArray(result);
        return error == 0;
    }
    QString alias_, drive_;
    HANDLE locked_ = INVALID_HANDLE_VALUE;
#endif
};

inline bool wallpaper(const QString &image, int style) {
#ifdef Q_OS_WIN
    if (image.isEmpty() || !QFileInfo(image).isFile()) return false;
    QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"), QSettings::NativeFormat);
    desktop.setValue(QStringLiteral("WallpaperStyle"), style == 0 ? QStringLiteral("2") : QStringLiteral("0"));
    desktop.setValue(QStringLiteral("TileWallpaper"), style == 2 ? QStringLiteral("1") : QStringLiteral("0"));
    desktop.sync();
    const auto full = QDir::toNativeSeparators(QFileInfo(image).absoluteFilePath());
    return SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, const_cast<ushort *>(full.utf16()),
                                 SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
#else
    Q_UNUSED(image); Q_UNUSED(style);
    return false;
#endif
}

inline QString imageWallpaper(const QImage &image, int style) {
    if (image.isNull()) return {};
    const auto root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (root.isEmpty() || !QDir().mkpath(root)) return {};
    const auto path = QDir(root).filePath(QStringLiteral("wallpaper.bmp"));
    if (!image.save(path, "BMP") || !wallpaper(path, style)) return {};
    return path;
}

inline QVariant saverValue(int field) {
#ifdef Q_OS_WIN
    if (field == 1) {
        QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"), QSettings::NativeFormat);
        return desktop.value(QStringLiteral("SCRNSAVE.EXE"));
    }
    UINT value = 0;
    const UINT actions[]{SPI_GETSCREENSAVETIMEOUT, 0, SPI_GETSCREENSAVEACTIVE, SPI_GETSCREENSAVESECURE};
    SystemParametersInfoW(actions[qBound(0, field, 3)], 0, &value, 0);
    return value;
#else
    Q_UNUSED(field);
    return {};
#endif
}

inline void configureSaver(int field, const QVariant &value, bool persist) {
#ifdef Q_OS_WIN
    if (field == 1) {
        if (!persist) return;
        QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"), QSettings::NativeFormat);
        desktop.setValue(QStringLiteral("SCRNSAVE.EXE"), value);
        desktop.sync();
    } else {
        const UINT actions[]{SPI_SETSCREENSAVETIMEOUT, 0, SPI_SETSCREENSAVEACTIVE, SPI_SETSCREENSAVESECURE};
        SystemParametersInfoW(actions[qBound(0, field, 3)], value.toUInt(), nullptr,
                              persist ? SPIF_UPDATEINIFILE | SPIF_SENDCHANGE : 0);
    }
#else
    Q_UNUSED(field); Q_UNUSED(value); Q_UNUSED(persist);
#endif
}

inline void startSaver(qint64 window) {
#ifdef Q_OS_WIN
    if (window) PostMessageW(reinterpret_cast<HWND>(quintptr(window)), WM_SYSCOMMAND, SC_SCREENSAVE, 0);
#else
    Q_UNUSED(window);
#endif
}

inline qint64 systemScale(int dimension) { return dimension == 2 ? 1048576 : dimension == 1 ? 1024 : 1; }

inline QVariantList memoryTuple(qint64 scale) {
    const auto stats = memory();
    const qint64 ram = stats.value("RAM").toLongLong(), free = stats.value("RAM_free").toLongLong();
    const qint64 swap = stats.value("PageFile").toLongLong(), freeSwap = stats.value("PageFile_free").toLongLong();
    const qint64 virt = stats.value("Virtual").toLongLong(), freeVirt = stats.value("Virtual_free").toLongLong();
    const auto used = ram ? qRound(100.0 - 100.0 * free / ram) : 0;
    return {used, ram / scale, free / scale, (ram - free) / scale, swap / scale, freeSwap / scale,
            (swap - freeSwap) / scale, virt / scale, freeVirt / scale, (virt - freeVirt) / scale};
}

inline void trimMemory(qint64 scale, qint64 limit) {
    const auto free = [scale] { return memory().value("RAM_free").toLongLong() / qMax(qint64(1), scale); };
    if (limit > 0 && free() >= limit) return;
#ifdef Q_OS_WIN
    SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1));
#elif defined(__GLIBC__)
    malloc_trim(0);
#endif
}

class MemoryTrim final : public QObject {
public:
    using QObject::QObject;
    qint64 scale = 1048576;
    std::function<void(int)> mode, progress;

    void start(qint64 limit) {
        if (pending_) return;
        pending_ = true;
        const auto run = ++generation_;
        if (mode) mode(0);
        if (run != generation_) return;
        if (progress) progress(0);
        QTimer::singleShot(0, this, [this, run, limit] {
            if (run != generation_) return;
            if (mode) mode(1);
            if (run != generation_) return;
            trimMemory(scale, limit);
            pending_ = false;
            if (progress) progress(100);
            if (run == generation_ && mode) mode(2);
        });
    }

    void stop() {
        if (!pending_) return;
        pending_ = false;
        ++generation_;
        if (mode) mode(3);
    }

private:
    bool pending_ = false;
    quint64 generation_ = 0;
};

}
