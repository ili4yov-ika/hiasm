#pragma once

#include "file_streams.h"
#include <QLockFile>
#include <QMap>
#include <QTemporaryDir>
#include <functional>

#ifdef Q_OS_WIN
#include "file_shell.h"
#endif

namespace HiasmFiles {

struct StorageEntry {
    bool folder;
    QByteArray bytes;
};
using StorageEntries = QMap<QString, StorageEntry>;

inline std::optional<QString> storagePath(QString path) {
    path.replace(u'\\', u'/');
    const auto parts = path.split(u'/', Qt::SkipEmptyParts);
    for (const auto &part : parts) {
        if (part == QStringLiteral(".") || part == QStringLiteral("..") || part.contains(QChar(0)))
            return std::nullopt;
    }
    return parts.join(u'/');
}

inline QString storageParent(const QString &path) {
    return path.left(qMax(qsizetype(0), path.lastIndexOf(u'/')));
}

inline QString storageName(const QString &path) {
    return path.mid(path.lastIndexOf(u'/') + 1);
}

inline bool storageFolder(const StorageEntries &entries, const QString &path) {
    if (path.isEmpty()) return true;
    const auto record = entries.constFind(path);
    return record != entries.cend() && record->folder;
}

inline bool storageChild(const QString &path, const QString &folder) {
    return folder.isEmpty() ? !path.isEmpty() : path.startsWith(folder + u'/');
}

inline QString storageWirePath(QString path, bool folder) {
    path.replace(u'/', u'\\');
    if (folder) path += u'\\';
    return path;
}

inline constexpr QByteArrayView storageMagic("HIASMSTG\x01", 9);
inline constexpr QByteArrayView compoundMagic("\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8);

#ifdef Q_OS_WIN
inline bool readCompound(IStorage &folder, const QString &parent, StorageEntries &entries, int depth = 0) {
    if (depth > 256) return false;
    IEnumSTATSTG *raw = nullptr;
    if (FAILED(folder.EnumElements(0, nullptr, 0, &raw))) return false;
    ComPtr<IEnumSTATSTG> listing(raw);
    for (;;) {
        STATSTG stat{};
        const auto next = listing->Next(1, &stat, nullptr);
        if (next != S_OK) return next == S_FALSE;
        const QString name = QString::fromWCharArray(stat.pwcsName);
        CoTaskMemFree(stat.pwcsName);
        const auto path = parent.isEmpty() ? name : parent + u'/' + name;
        if (stat.type == STGTY_STORAGE) {
            IStorage *childRaw = nullptr;
            if (FAILED(folder.OpenStorage(wide(name), nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, nullptr, 0, &childRaw)))
                return false;
            ComPtr<IStorage> child(childRaw);
            entries.insert(path, {true, {}});
            if (!readCompound(*child, path, entries, depth + 1)) return false;
        } else if (stat.type == STGTY_STREAM) {
            if (stat.cbSize.QuadPart > INT_MAX) return false;
            IStream *streamRaw = nullptr;
            if (FAILED(folder.OpenStream(wide(name), nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &streamRaw))) return false;
            ComPtr<IStream> stream(streamRaw);
            QByteArray bytes(qsizetype(stat.cbSize.QuadPart), Qt::Uninitialized);
            ULONG size = 0;
            if (!bytes.isEmpty() && (FAILED(stream->Read(bytes.data(), ULONG(bytes.size()), &size)) || size != bytes.size()))
                return false;
            entries.insert(path, {false, bytes});
        }
    }
}

inline bool writeCompound(IStorage &storage, const QString &path, const StorageEntries &entries, int depth = 0) {
    if (depth > 256) return false;
    for (auto item = entries.cbegin(); item != entries.cend(); ++item) {
        if (storageParent(item.key()) != path) continue;
        const auto name = storageName(item.key());
        constexpr auto flags = STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
        if (item->folder) {
            IStorage *raw = nullptr;
            if (FAILED(storage.CreateStorage(wide(name), flags, 0, 0, &raw))) return false;
            ComPtr<IStorage> folder(raw);
            if (!writeCompound(*folder, item.key(), entries, depth + 1)) return false;
        } else {
            if (item->bytes.size() > INT_MAX) return false;
            IStream *raw = nullptr;
            if (FAILED(storage.CreateStream(wide(name), flags, 0, 0, &raw))) return false;
            ComPtr<IStream> stream(raw);
            ULONG written = 0;
            if (!item->bytes.isEmpty() &&
                (FAILED(stream->Write(item->bytes.constData(), ULONG(item->bytes.size()), &written)) ||
                 written != item->bytes.size())) return false;
        }
    }
    return SUCCEEDED(storage.Commit(STGC_DEFAULT));
}
#endif

inline bool readStorage(const QString &path, StorageEntries &entries, bool &compound) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    if (file.peek(compoundMagic.size()) == compoundMagic) {
#ifdef Q_OS_WIN
        file.close();
        ComApartment apartment;
        IStorage *raw = nullptr;
        if (FAILED(StgOpenStorage(wide(QDir::toNativeSeparators(path)), nullptr, STGM_READ | STGM_SHARE_DENY_WRITE,
                                  nullptr, 0, &raw))) return false;
        ComPtr<IStorage> storage(raw);
        compound = true;
        return readCompound(*storage, {}, entries);
#else
        return false;
#endif
    }
    if (file.read(storageMagic.size()) != storageMagic) return false;
    QDataStream input(&file);
    input.setByteOrder(QDataStream::LittleEndian);
    quint32 count = 0;
    input >> count;
    if (count > 1000000) return false;
    for (quint32 i = 0; i < count; ++i) {
        quint8 folder = 0;
        quint32 pathSize = 0, dataSize = 0;
        input >> folder >> pathSize >> dataSize;
        if (folder > 1 || !pathSize || pathSize > 65536 || (folder && dataSize)
            || quint64(pathSize) + dataSize > quint64(file.size() - file.pos())) return false;
        const auto key = QString::fromUtf8(file.read(pathSize));
        const auto normalized = storagePath(key);
        if (!normalized || *normalized != key || entries.contains(key) || !storageFolder(entries, storageParent(key)))
            return false;
        const auto bytes = file.read(dataSize);
        if (bytes.size() != dataSize) return false;
        entries.insert(key, {bool(folder), bytes});
    }
    compound = false;
    return input.status() == QDataStream::Ok && file.atEnd();
}

inline bool writeStorage(const QString &path, const StorageEntries &entries, bool compound) {
    if (compound) {
#ifdef Q_OS_WIN
        QTemporaryDir workspace(QFileInfo(path).absolutePath() + QStringLiteral("/hiasm-storage-XXXXXX"));
        if (!workspace.isValid()) return false;
        const auto temporary = workspace.filePath(QStringLiteral("contents.stg"));
        {
            ComApartment apartment;
            IStorage *raw = nullptr;
            if (FAILED(StgCreateDocfile(wide(QDir::toNativeSeparators(temporary)),
                STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &raw))) return false;
            ComPtr<IStorage> storage(raw);
            if (!writeCompound(*storage, {}, entries)) return false;
        }
        QFile input(temporary);
        QSaveFile output(path);
        if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) return false;
        while (!input.atEnd()) {
            const auto part = input.read(65536);
            if (part.isEmpty() || output.write(part) != part.size()) return false;
        }
        return output.commit();
#else
        return false;
#endif
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(storageMagic.data(), storageMagic.size()) != storageMagic.size())
        return false;
    QDataStream output(&file);
    output.setByteOrder(QDataStream::LittleEndian);
    output << quint32(entries.size());
    for (auto item = entries.cbegin(); item != entries.cend(); ++item) {
        const auto key = item.key().toUtf8();
        if (key.size() > 65536 || item->bytes.size() > INT_MAX) return false;
        output << quint8(item->folder) << quint32(key.size()) << quint32(item->bytes.size());
        if (file.write(key) != key.size() || file.write(item->bytes) != item->bytes.size()) return false;
    }
    return output.status() == QDataStream::Ok && file.commit();
}

struct StructuredStorage : QObject {
    using QObject::QObject;
    QString filename;
    StorageEntries entries;
    bool compound = false;
    std::function<void(int)> error;

    bool fail(int code) { if (error) error(code); return false; }
    bool open(const QString &file) {
        if (file.isEmpty()) return fail(3);
        const auto path = QFileInfo(file).absoluteFilePath();
        QLockFile lock(path + QStringLiteral(".lock"));
        if (!lock.tryLock(0)) return fail(3);
        StorageEntries next;
        bool ole = false;
        const bool ok = QFileInfo::exists(path) ? readStorage(path, next, ole) : writeStorage(path, next, false);
        lock.unlock();
        if (!ok) return fail(3);
        entries = std::move(next);
        filename = path;
        compound = ole;
        return true;
    }

    void close() { filename.clear(); entries.clear(); compound = false; }

    bool modify(int code, const std::function<bool(StorageEntries &)> &operation) {
        if (filename.isEmpty()) return fail(1);
        QLockFile lock(filename + QStringLiteral(".lock"));
        if (!lock.tryLock(0)) return fail(code);
        StorageEntries replacement;
        bool ole = false;
        const bool success = readStorage(filename, replacement, ole) && operation(replacement)
            && writeStorage(filename, replacement, ole);
        lock.unlock();
        if (!success) return fail(code);
        entries = std::move(replacement);
        compound = ole;
        return true;
    }

    bool mkdir(const QString &where) {
        const auto path = storagePath(where);
        if (!path || path->isEmpty()) return fail(6);
        return modify(6, [&](StorageEntries &items) {
            if (!storageFolder(items, storageParent(*path))) return false;
            if (items.contains(*path)) return storageFolder(items, *path);
            items.insert(*path, {true, {}});
            return true;
        });
    }

    bool store(const QString &where, const QByteArray &bytes, bool replace) {
        const auto path = storagePath(where);
        if (!path || path->isEmpty()) return fail(19);
        return modify(19, [&](StorageEntries &items) {
            if (!storageFolder(items, storageParent(*path))) return false;
            if (items.contains(*path) && (items.value(*path).folder || !replace)) return false;
            items.insert(*path, {false, bytes});
            return true;
        });
    }

    bool remove(const QString &where) {
        const auto path = storagePath(where);
        if (!path || path->isEmpty()) return fail(8);
        return modify(8, [&](StorageEntries &items) {
            if (!items.remove(*path)) return false;
            for (auto record = items.lowerBound(*path + u'/'); record != items.end() && storageChild(record.key(), *path);)
                record = items.erase(record);
            return true;
        });
    }

    bool transfer(const QString &source, const QString &destination, int kind) {
        const int errorCode = kind == 0 ? 12 : kind == 1 ? 14 : 10;
        const auto from = storagePath(source);
        auto to = storagePath(destination);
        if (!from || !to || from->isEmpty() || to->isEmpty()) return fail(errorCode);
        if (kind == 2) {
            if (to->contains(u'/')) return fail(10);
            const auto parent = storageParent(*from);
            if (!parent.isEmpty()) *to = parent + u'/' + *to;
        }
        if (*from == *to || storageChild(*to, *from)) return fail(errorCode - 1);
        return modify(errorCode, [&](StorageEntries &items) {
            if (!items.contains(*from) || items.contains(*to) || !storageFolder(items, storageParent(*to))) return false;
            StorageEntries selected{{*to, items.value(*from)}};
            auto record = items.lowerBound(*from + u'/');
            while (record != items.end() && storageChild(record.key(), *from)) {
                selected.insert(*to + record.key().mid(from->size()), record.value());
                if (kind == 0) ++record;
                else record = items.erase(record);
            }
            if (kind != 0) items.remove(*from);
            for (auto copy = selected.cbegin(); copy != selected.cend(); ++copy) items.insert(copy.key(), copy.value());
            return true;
        });
    }

    int type(const QString &where) const {
        const auto path = storagePath(where);
        if (filename.isEmpty() || !path || (!path->isEmpty() && !entries.contains(*path))) return -1;
        return path->isEmpty() ? 3 : entries.value(*path).folder ? 0 : 1;
    }

    qint64 size(const QString &where, bool recursive) const {
        const int itemType = type(where);
        if (itemType < 0) return 0;
        const auto path = *storagePath(where);
        if (itemType == 1) return entries.value(path).bytes.size();
        if (!recursive) return 0;
        qint64 size = 0;
        for (auto item = entries.cbegin(); item != entries.cend(); ++item)
            if (storageChild(item.key(), path) && !item->folder) size += item->bytes.size();
        return size;
    }

    Stream extract(const QString &where) {
        if (type(where) != 1) {
            fail(17);
            return {};
        }
        return buffer(entries.value(*storagePath(where)).bytes);
    }

    bool pack(const QString &file, bool preserveOpen) {
        if (file.isEmpty()) return fail(16);
        const auto path = QFileInfo(file).absoluteFilePath();
        if (path == filename && preserveOpen) return fail(15);
        QLockFile lock(path + QStringLiteral(".lock"));
        if (!lock.tryLock(0)) return fail(16);
        StorageEntries data;
        bool ole = false;
        const bool success = readStorage(path, data, ole) && writeStorage(path, data, ole);
        lock.unlock();
        if (!success) return fail(16);
        if (path == filename) { entries = std::move(data); compound = ole; }
        return true;
    }

    bool merge(const QString &source, const QString &destination, bool preserveOpen) {
        if (source.isEmpty() || destination.isEmpty()) return fail(21);
        const auto path = QFileInfo(destination).absoluteFilePath();
        if (path == filename && preserveOpen) return fail(20);
        StorageEntries incoming;
        bool sourceOle = false;
        if (QFileInfo(source).absoluteFilePath() == path || !readStorage(source, incoming, sourceOle)) return fail(21);
        QLockFile lock(path + QStringLiteral(".lock"));
        if (!lock.tryLock(0)) return fail(21);
        StorageEntries data;
        bool ole = false;
        bool success = readStorage(path, data, ole);
        for (auto item = incoming.cbegin(); success && item != incoming.cend(); ++item) {
            const auto existing = data.constFind(item.key());
            if (existing != data.cend() && existing->folder != item->folder) success = false;
            else data.insert(item.key(), item.value());
        }
        success = success && writeStorage(path, data, ole);
        lock.unlock();
        if (!success) return fail(21);
        if (path == filename) { entries = std::move(data); compound = ole; }
        return true;
    }
};

inline StructuredStorage *storage(QObject &owner, const QString &name) {
    return name.isEmpty() ? nullptr : static_cast<StructuredStorage *>(owner.findChild<QObject *>(name));
}

}
