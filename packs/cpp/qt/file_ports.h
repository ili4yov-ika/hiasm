#pragma once

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTimeZone>
#include <QVariant>
#include <cmath>
#include <filesystem>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#endif

namespace HiasmFiles {

inline QString directory(int kind) {
    using Paths = QStandardPaths;
    switch (kind) {
    case 0: return QDir::currentPath();
    case 1: return Paths::writableLocation(Paths::DesktopLocation);
    case 2: return QDir::tempPath();
    case 8: return Paths::writableLocation(Paths::FontsLocation);
    case 10: return Paths::writableLocation(Paths::DocumentsLocation);
    }
#ifdef Q_OS_WIN
    switch (kind) {
    case 4: return qEnvironmentVariable("WINDIR");
    case 3: case 5: case 6: case 7: case 9: case 11: {
        const int folders[]{CSIDL_STARTUP, CSIDL_PROGRAMS, CSIDL_STARTMENU,
                            CSIDL_FAVORITES, CSIDL_HISTORY, CSIDL_SENDTO};
        const int index = kind == 3 ? 0 : kind < 8 ? kind - 4 : kind == 9 ? 4 : 5;
        wchar_t path[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, folders[index], nullptr, SHGFP_TYPE_CURRENT, path)))
            return QString::fromWCharArray(path);
        break;
    }
    }
#else
    if (kind == 3) return Paths::writableLocation(Paths::GenericConfigLocation) + QStringLiteral("/autostart");
    if (kind == 5 || kind == 6) return Paths::writableLocation(Paths::ApplicationsLocation);
#endif
    return {};
}

inline QString shortPath(const QString &path) {
#ifdef Q_OS_WIN
    const auto *name = reinterpret_cast<const wchar_t *>(path.utf16());
    const auto size = GetShortPathNameW(name, nullptr, 0);
    if (size) {
        QString result(size, Qt::Uninitialized);
        const auto written = GetShortPathNameW(name, reinterpret_cast<wchar_t *>(result.data()), size);
        if (written && written < size) {
            result.truncate(written);
            return result;
        }
    }
#endif
    return path;
}

inline QString filePart(const QString &path, int mode) {
    if (mode == 5) return shortPath(path);
    const auto slash = qMax(path.lastIndexOf(u'/'), path.lastIndexOf(u'\\'));
    if (mode == 0) return path.left(slash + 1);
    const auto name = path.mid(slash + 1);
    const auto dot = name.lastIndexOf(u'.');
    if (mode == 1) return name;
    if (mode == 2) return dot > 0 ? name.left(dot) : name;
    return dot > 0 ? name.mid(dot + (mode == 4)) : QString();
}

inline std::filesystem::path nativePath(const QString &path) {
#ifdef Q_OS_WIN
    return std::filesystem::path(path.toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(path).constData());
#endif
}

inline QStringList fileList(QString path, bool filesOnly) {
    QStringList result;
    path.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    for (const auto &item : path.split(u'\n', Qt::SkipEmptyParts)) {
        const auto name = QFileInfo(item).fileName();
        if (!name.contains(u'*') && !name.contains(u'?')) {
            result.append(item);
            continue;
        }
        auto mask = name == QStringLiteral("*.*") ? QStringLiteral("*") : name;
        const QDir folder(QFileInfo(item).path());
        for (const auto &entry : folder.entryList({mask}, (filesOnly ? QDir::Files : QDir::AllEntries)
                                                 | QDir::NoDotAndDotDot | QDir::Hidden))
            result.append(folder.filePath(entry));
    }
    return result;
}

inline qint64 directorySize(const QString &path) {
    if (!QFileInfo(path).isDir()) return QFileInfo(path).size();
    qint64 size = 0;
    QDirIterator entries(path, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (entries.hasNext()) { entries.next(); size += entries.fileInfo().size(); }
    return size;
}

inline bool fileOperation(const QString &source, const QString &dest, int operation, bool trash = false,
                          bool filesOnly = false, bool multiple = false, bool renameCollision = false,
                          bool requireParent = false, bool overwrite = false) {
    const auto sources = fileList(source, filesOnly);
    if (sources.isEmpty()) return false;
    const auto targets = multiple ? dest.split(u'\n', Qt::SkipEmptyParts) : QStringList{dest};
    if (operation != 2 && multiple && targets.size() != sources.size()) return false;
    for (qsizetype i = 0; i < sources.size(); ++i) {
        const QFileInfo original(sources.at(i));
        if (!original.exists() && !original.isSymLink()) return false;
        // An empty, relative, or absolute spelling of a volume root is never a file operation.
        if (original.isRoot()) return false;
        const auto src = nativePath(original.absoluteFilePath());
        std::error_code error;
        if (operation == 2) {
            if (trash) {
                if (!QFile::moveToTrash(original.absoluteFilePath())) return false;
            } else if (!std::filesystem::remove_all(src, error) || error) return false;
            continue;
        }
        const auto requested = targets.value(multiple ? i : 0).trimmed();
        if (requested.isEmpty()) return false;
        QString target = QFileInfo(requested).isDir() ? QDir(requested).filePath(original.fileName()) : requested;
        if (sources.size() > 1 && !multiple && !QFileInfo(requested).isDir()) {
            if (requireParent || !QDir().mkpath(requested)) return false;
            target = QDir(requested).filePath(original.fileName());
        }
        if (QFileInfo(target).exists() && renameCollision) {
            const QFileInfo collision(target);
            int copy = 1;
            do {
                target = collision.dir().filePath(QStringLiteral("Copy %1 of %2").arg(copy++).arg(collision.fileName()));
            } while (QFileInfo::exists(target));
        }
        const QFileInfo destination(target);
        auto dst = nativePath(destination.absoluteFilePath());
        if (std::filesystem::equivalent(src, dst, error)) return false;
        error.clear();
        // Copying a directory into its own tree would recursively copy the output.
        if (original.isDir() && !original.isSymLink()) {
            const auto realSource = std::filesystem::weakly_canonical(src, error);
            if (error) return false;
            const auto realTarget = std::filesystem::weakly_canonical(dst, error);
            if (error) return false;
            const auto relative = realTarget.lexically_relative(realSource);
            if (!relative.empty() && *relative.begin() != "..") return false;
        }
        if (!destination.dir().exists() && (requireParent || !QDir().mkpath(destination.absolutePath()))) return false;
        if (destination.exists() && !overwrite) return false;
        if (operation == 3) {
            if (!QDir().rename(original.absoluteFilePath(), destination.absoluteFilePath())) return false;
            continue;
        }
        if (operation == 1 && !destination.exists()) {
            std::filesystem::rename(src, dst, error);
            if (!error) continue;
        }
        error.clear();
        using Options = std::filesystem::copy_options;
        std::filesystem::copy(src, dst, Options::recursive | Options::copy_symlinks
                             | (overwrite ? Options::overwrite_existing : Options::none), error);
        if (error) return false;
        if (operation == 1) {
            std::filesystem::remove_all(src, error);
            if (error) return false;
        }
    }
    return true;
}

inline constexpr unsigned attributeBits[]{128, 32, 1, 2, 4, 16, 256, 2048, 4096};

inline unsigned nativeAttributes(const QFileInfo &file) {
#ifdef Q_OS_WIN
    const auto path = QDir::toNativeSeparators(file.absoluteFilePath());
    const auto flags = GetFileAttributesW(reinterpret_cast<const wchar_t *>(path.utf16()));
    return flags == INVALID_FILE_ATTRIBUTES ? 0 : flags;
#else
    if (!file.exists()) return 0;
    const auto flags = unsigned((file.isDir() ? 16 : 0) | (file.permission(QFileDevice::WriteOwner) ? 0 : 1)
                                | (file.isHidden() ? 2 : 0));
    return flags ? flags : 128;
#endif
}

inline int attributes(const QFileInfo &file) {
    const auto flags = nativeAttributes(file);
    int result = 0;
    for (int i = 0; i < int(std::size(attributeBits)); ++i)
        if (flags & attributeBits[i]) result |= 1 << i;
    return result;
}

inline int setAttributes(const QString &file, int mask) {
    if (file.isEmpty()) return 2;
#ifdef Q_OS_WIN
    DWORD flags = 0;
    for (int i = 0; i < int(std::size(attributeBits)); ++i)
        if (mask & (1 << i)) flags |= attributeBits[i];
    if (flags != 128) flags &= ~128u;
    if (!flags) flags = 128;
    const auto path = QDir::toNativeSeparators(file);
    return SetFileAttributesW(reinterpret_cast<const wchar_t *>(path.utf16()), flags) ? 0 : int(GetLastError());
#else
    if (mask & ~((1 << 2) | 1)) return 50;
    QFile target(file);
    auto permissions = target.permissions();
    if (mask & (1 << 2))
        permissions &= ~(QFileDevice::WriteOwner | QFileDevice::WriteUser | QFileDevice::WriteGroup | QFileDevice::WriteOther);
    else permissions |= QFileDevice::WriteOwner;
    return target.setPermissions(permissions) ? 0 : 5;
#endif
}

inline QDateTime fileTime(const QFileInfo &file, int type, bool local) {
    const auto time = type == 0 ? file.birthTime() : type == 1 ? file.lastRead() : file.lastModified();
    return local ? time.toLocalTime() : time.toUTC();
}

inline QString formatTime(const QDateTime &time, const QString &format) {
    if (!time.isValid()) return {};
    QString result;
    for (const auto token : format) {
        switch (token.unicode()) {
        case 'D': result += time.toString("dd"); break;
        case 'W': result += time.toString("ddd"); break;
        case 'M': result += time.toString("MM"); break;
        case 'Y': result += time.toString("yyyy"); break;
        case 'h': result += time.toString("hh"); break;
        case 'm': result += time.toString("mm"); break;
        case 's': result += time.toString("ss"); break;
        default: result += token; break;
        }
    }
    return result;
}

inline double dateNumber(const QDateTime &time) {
    if (!time.isValid()) return 0;
    return QDate(1899, 12, 30).daysTo(time.date()) + time.time().msecsSinceStartOfDay() / 86400000.;
}

inline int setDates(const QString &path, double created, double modified, double accessed, bool local) {
    const auto date = [local](double value) {
        if (!std::isfinite(value) || std::abs(value) > 4000000) return QDateTime();
        const auto day = std::floor(value);
        return QDateTime(QDate(1899, 12, 30).addDays(qint64(day)),
                         QTime::fromMSecsSinceStartOfDay(int((value - day) * 86400000.)),
                         local ? QTimeZone::systemTimeZone() : QTimeZone::utc());
    };
#ifdef Q_OS_WIN
    const auto native = QDir::toNativeSeparators(path);
    const auto file = CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()), FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE) return int(GetLastError());
    const auto convert = [&](double value) {
        const auto ticks = (date(value).toMSecsSinceEpoch() + 11644473600000LL) * 10000;
        return FILETIME{DWORD(ticks), DWORD(quint64(ticks) >> 32)};
    };
    const auto c = convert(created), m = convert(modified), a = convert(accessed);
    const int error = SetFileTime(file, created ? &c : nullptr, accessed ? &a : nullptr, modified ? &m : nullptr)
        ? 0 : int(GetLastError());
    CloseHandle(file);
    return error;
#else
    QFile file(path);
    if (created != 0) return 50;
    if (!file.open(QIODevice::ReadOnly)) return 5;
    return (!accessed || file.setFileTime(date(accessed), QFileDevice::FileAccessTime))
        && (!modified || file.setFileTime(date(modified), QFileDevice::FileModificationTime)) ? 0 : 5;
#endif
}

struct Search : QObject {
    using QObject::QObject;
    QFileInfo file;
    int count = 0;
    bool stopped = false;
};

struct FileInfo : QObject {
    using QObject::QObject;
    QFileInfo file;
    QList<int> version{0, 0, 0, 0};
};

inline auto &globals() {
    static QHash<QString, QVariant> values;
    return values;
}

inline void globalVariables(QSettings &settings, const QString &names, bool load) {
    for (const auto &line : names.split(u'\n', Qt::SkipEmptyParts)) {
        const auto key = line.section(u'=', 0, 0).trimmed();
        if (key.isEmpty()) continue;
        const auto folded = key.toCaseFolded();
        if (!load) {
            settings.setValue(key, globals().value(folded));
            continue;
        }
        const auto fallback = line.section(u'=', 1).trimmed();
        auto value = settings.value(key, fallback);
        const auto previous = globals().value(folded);
        if (previous.isValid()) value.convert(previous.metaType());
        globals().insert(folded, value);
    }
}

}
