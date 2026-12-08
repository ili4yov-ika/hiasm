#pragma once

#include <QDateTime>
#include <QDirIterator>
#include <QFileSystemWatcher>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <functional>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <sys/stat.h>
#endif

namespace HiasmFiles {

class DirectoryWatch final : public QObject {
public:
    explicit DirectoryWatch(QObject *parent) : QObject(parent) {
        update_.setSingleShot(true);
        update_.setInterval(30);
        connect(&watcher_, &QFileSystemWatcher::directoryChanged, &update_, qOverload<>(&QTimer::start));
        connect(&watcher_, &QFileSystemWatcher::fileChanged, &update_, qOverload<>(&QTimer::start));
        connect(&update_, &QTimer::timeout, this, [this] { update(); });
    }

    QString currentPath, previousPath;
    std::function<void(int)> changed;

    QString start(const QString &path, uint flags, bool recursive) {
        stop();
        const QFileInfo target(path);
        if (path.isEmpty() || !target.isDir() || !target.isReadable()) return tr("Directory cannot be read");
        root_ = target.absoluteFilePath();
        flags_ = flags ? flags : 1 | 2 | 4 | 8 | 16 | 64 | 256;
        recursive_ = recursive;
        if (!watcher_.addPath(root_)) {
            stop();
            return tr("Directory could not be watched");
        }
        entries_ = snapshot();
        return {};
    }

    void stop() {
        ++generation_;
        update_.stop();
        root_.clear();
        entries_.clear();
        const auto paths = watcher_.directories() + watcher_.files();
        if (!paths.isEmpty()) watcher_.removePaths(paths);
    }

private:
    struct Entry {
        QFileInfo info;
        QByteArray identity;
    };
    using Entries = QHash<QString, Entry>;

    static QByteArray fileIdentity(const QString &path) {
#ifdef Q_OS_WIN
        const auto native = QDir::toNativeSeparators(path);
        const auto file = CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return {};
        BY_HANDLE_FILE_INFORMATION entry{};
        const bool ok = GetFileInformationByHandle(file, &entry);
        CloseHandle(file);
        if (!ok) return {};
        return QByteArray::number(quint64(entry.dwVolumeSerialNumber)) + ':'
            + QByteArray::number((quint64(entry.nFileIndexHigh) << 32) | entry.nFileIndexLow);
#else
        struct stat entry{};
        if (lstat(QFile::encodeName(path).constData(), &entry) != 0) return {};
        return QByteArray::number(quint64(entry.st_dev)) + ':' + QByteArray::number(quint64(entry.st_ino));
#endif
    }

    Entries snapshot() {
        Entries entries;
        QStringList paths;
        QDirIterator iterator(root_, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                              recursive_ ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        const auto directories = watcher_.directories();
        const auto files = watcher_.files();
        QSet<QString> watched(directories.begin(), directories.end());
        watched.unite(QSet<QString>(files.begin(), files.end()));
        while (iterator.hasNext()) {
            iterator.next();
            auto info = iterator.fileInfo();
            info.stat();
            const auto path = info.absoluteFilePath();
            entries.insert(path, {info, (flags_ & 3) ? fileIdentity(path) : QByteArray()});
            if (!info.isSymLink() && !watched.contains(path) &&
                ((info.isDir() && recursive_) || (info.isFile() && (flags_ & ~(1u | 2u)))))
                paths.append(path);
        }
        if (!paths.isEmpty()) watcher_.addPaths(paths);
        return entries;
    }

    bool modified(const QFileInfo &old, const QFileInfo &now) const {
        return ((flags_ & 4) && old.isHidden() != now.isHidden()) ||
            ((flags_ & 8) && old.size() != now.size()) ||
            ((flags_ & 16) && old.lastModified() != now.lastModified()) ||
            ((flags_ & 32) && old.lastRead() != now.lastRead()) ||
            ((flags_ & 64) && old.birthTime() != now.birthTime()) ||
            ((flags_ & 256) && old.permissions() != now.permissions());
    }

    void update() {
        if (root_.isEmpty() || !changed) return;
        auto next = snapshot();
        auto old = std::exchange(entries_, next);
        struct Change { QString previous, current; int action; };
        QList<Change> changes;
        QHash<QByteArray, QStringList> removed, added;
        for (auto item = old.cbegin(); item != old.cend(); ++item) {
            if (!next.contains(item.key()) && (flags_ & (item->info.isDir() ? 2 : 1)))
                removed[item->identity].append(item.key());
        }
        for (auto item = next.cbegin(); item != next.cend(); ++item) {
            const auto before = old.constFind(item.key());
            if (before == old.cend() && (flags_ & (item->info.isDir() ? 2 : 1)))
                added[item->identity].append(item.key());
            else if (before != old.cend() && modified(before->info, item->info))
                changes.append({{}, item.key(), 3});
        }
        for (auto entry = removed.cbegin(); entry != removed.cend(); ++entry) {
            const auto targets = added.constFind(entry.key());
            if (!entry.key().isEmpty() && entry->size() == 1 && targets != added.cend() && targets->size() == 1) {
                changes.append({entry->first(), targets->first(), 5});
                added.erase(targets);
            } else {
                for (const auto &path : entry.value()) changes.append({path, path, 2});
            }
        }
        for (const auto &paths : std::as_const(added))
            for (const auto &path : paths) changes.append({{}, path, 1});
        const auto generation = generation_;
        for (const auto &[previous, current, action] : changes) {
            if (generation != generation_) break;
            previousPath = previous;
            currentPath = current;
            changed(action);
        }
    }

    QFileSystemWatcher watcher_;
    QTimer update_;
    Entries entries_;
    QString root_;
    uint flags_ = 0;
    quint64 generation_ = 0;
    bool recursive_ = false;
};

}
