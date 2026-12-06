#pragma once

#include <QDateTime>
#include <QDirIterator>
#include <QFileSystemWatcher>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <functional>
#include <utility>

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
        update_.stop();
        root_.clear();
        entries_.clear();
        const auto paths = watcher_.directories() + watcher_.files();
        if (!paths.isEmpty()) watcher_.removePaths(paths);
    }

private:
    using Entries = QHash<QString, QFileInfo>;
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
            entries.insert(path, info);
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
        QList<QPair<QString, int>> changes;
        for (auto item = old.cbegin(); item != old.cend(); ++item)
            if (!next.contains(item.key()) && (flags_ & (item->isDir() ? 2 : 1))) changes.append({item.key(), 2});
        for (auto item = next.cbegin(); item != next.cend(); ++item) {
            const auto before = old.constFind(item.key());
            if (before == old.cend() && (flags_ & (item->isDir() ? 2 : 1))) changes.append({item.key(), 1});
            else if (before != old.cend() && modified(*before, *item)) changes.append({item.key(), 3});
        }
        const auto root = root_;
        for (const auto &[path, operation] : changes) {
            if (root != root_) break;
            previousPath = operation == 2 ? path : QString();
            currentPath = path;
            changed(operation);
        }
    }

    QFileSystemWatcher watcher_;
    QTimer update_;
    Entries entries_;
    QString root_;
    uint flags_ = 0;
    bool recursive_ = false;
};

}
