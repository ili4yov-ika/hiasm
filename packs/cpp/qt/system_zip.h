#pragma once

#include <QCoreApplication>
#include <QDateTime>
#include <QDirIterator>
#include <QEventLoop>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtEndian>
#include <functional>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace HiasmSystem {

inline QString archiveTool() {
    const auto override = qEnvironmentVariable("HIASM_7ZIP");
    if (!override.isEmpty()) return QFileInfo(override).isExecutable() ? QFileInfo(override).absoluteFilePath() : QString();
    QStringList names{QStringLiteral("7zz"), QStringLiteral("7z")};
#ifdef Q_OS_WIN
    for (auto &name : names) name += QStringLiteral(".exe");
#endif
    const auto application = QDir(QCoreApplication::applicationDirPath());
    for (const auto &name : names) {
        const auto local = application.filePath(name);
        if (QFileInfo(local).isExecutable()) return local;
        const auto system = QStandardPaths::findExecutable(name);
        if (!system.isEmpty()) return system;
    }
#ifdef Q_OS_WIN
    for (const auto &variable : {"ProgramW6432", "ProgramFiles"}) {
        const auto root = qEnvironmentVariable(variable);
        if (root.isEmpty()) continue;
        const auto installed = QDir(root).filePath(QStringLiteral("7-Zip/7z.exe"));
        if (QFileInfo(installed).isExecutable()) return installed;
    }
#endif
    return {};
}

inline bool archiveEntryName(const QString &name) {
    if (QDir::isAbsolutePath(name) || name.contains(u'\\') || name.contains(u':')) return false;
    static const QRegularExpression reserved(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(\\.|$)"),
                                             QRegularExpression::CaseInsensitiveOption);
    for (const auto &part : name.split(u'/')) {
        if (part.isEmpty() || part.endsWith(u'.') || part.endsWith(u' ') || reserved.match(part).hasMatch()) return false;
        for (const auto c : part)
            if (c.unicode() < 32 || QStringView(u"<>\"|?*").contains(c)) return false;
    }
    return true;
}

class Zip final : public QObject {
public:
    using QObject::QObject;
    QString path, password, comment, lastError;
    QStringList names;
    int method = 0, update = 0, span = -1;
    bool bytes = false, test = false, folders = true, overwrite = true, skipOlder = true;
    bool resetAttr = false, checkAttr = false;
    std::function<void(qint64)> progress;

    bool start(const QString &file) {
        if (busy_) return false;
        close();
        if (file.isEmpty()) { fail(QStringLiteral("No archive selected")); return false; }
        path = QFileInfo(file).absoluteFilePath();
        return true;
    }

    void close() {
        if (busy_) { cancel(); return; }
        path.clear();
        names.clear();
        ordered_.clear();
    }

    void cancel() {
        if (!busy_) return;
        cancelled_ = true;
        if (running_) running_->kill();
    }

    bool order(const QString &file, const QString &base = {}) {
        if (busy_) return false;
        const QFileInfo item(file);
        if (path.isEmpty() || !item.isFile() || item.isSymLink() || item.absoluteFilePath() == path) return false;
        const QDir root(base.isEmpty() ? QFileInfo(path).absolutePath() : base);
        auto name = QDir::fromNativeSeparators(root.relativeFilePath(item.absoluteFilePath()));
        if (name.startsWith(QStringLiteral("../")) || QDir::isAbsolutePath(name)) name = item.fileName();
        if (!archiveEntryName(name)) return false;
        ordered_.insert(name, item.absoluteFilePath());
        return true;
    }

    bool orderAll(const QString &base, const QString &mask, bool deep) {
        if (busy_ || base.isEmpty() || !QFileInfo(base).isDir() || mask.isEmpty()) return false;
        QDirIterator entries(base, mask.split(u';', Qt::SkipEmptyParts), QDir::Files | QDir::NoSymLinks,
                             deep ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (entries.hasNext()) {
            const auto file = entries.next();
#ifdef Q_OS_WIN
            if (checkAttr && !(attributes(file) & FILE_ATTRIBUTE_ARCHIVE)) continue;
#endif
            if (QFileInfo(file).absoluteFilePath() != path && !order(file, base)) return false;
        }
        return true;
    }

    int run(const QString &action, const QString &base = {}, int index = 0) {
        if (busy_) return fail(QStringLiteral("Archive operation already running"));
        lastError.clear();
        if (path.isEmpty()) return fail(QStringLiteral("No archive selected"));
        const auto tool = archiveTool();
        if (tool.isEmpty()) return fail(QStringLiteral("7-Zip executable not found"), 2);
        busy_ = true;
        cancelled_ = false;
        activePassword_ = password;
        const auto release = qScopeGuard([&] { activePassword_.clear(); busy_ = false; });
        const auto input = inputPath();
        QList<Entry> entries;
        if (action == "create" || action == "compress" || action == "delete") {
            if (action != "create" && QFileInfo::exists(input) && !readEntries(tool, input, entries)) return 1;
            return write(tool, action, input, entries, index);
        }
        if (!readEntries(tool, input, entries)) return 1;
        saveNames(entries);
        if (action == "list") return 0;
        if (action == "test" || test) return invoke(tool, {"t", "-y"}, input) ? 0 : 1;
        if (action == "one") {
            if (index < 0 || index >= entries.size()) return fail(QStringLiteral("Invalid archive entry index"));
            entries = {entries.at(index)};
        }
        return extract(tool, input, entries, base);
    }

private:
    struct Entry {
        QString name;
        qint64 size = -1;
        QDateTime modified;
        bool directory = false;
        bool link = false;
        bool encrypted = false;
    };

    bool busy_ = false, cancelled_ = false;
    QProcess *running_ = nullptr;
    QMap<QString, QString> ordered_;
    QString activePassword_;

    int fail(const QString &message, int code = 1) {
        lastError = message;
        return code;
    }

    QString inputPath() const {
        const auto firstPart = path + QStringLiteral(".001");
        return !QFileInfo::exists(path) && QFileInfo::exists(firstPart) ? firstPart : path;
    }

    bool invoke(const QString &tool, QStringList args, const QString &archive, const QString &working = {},
                QByteArray *output = nullptr, QIODevice *stream = nullptr) {
        if (cancelled_) { fail(QStringLiteral("Archive operation cancelled")); return false; }
        args << QStringLiteral("-sccUTF-8") << QStringLiteral("-bd");
        if (!activePassword_.isEmpty()) args << (QStringLiteral("-p") + activePassword_);
        args << QStringLiteral("--") << archive;
        QProcess process;
        QEventLoop loop;
        bool written = true;
        const auto collect = [&] {
            auto data = process.readAllStandardOutput();
            if (output) output->append(data);
            if (stream && !data.isEmpty() && stream->write(data) != data.size()) {
                written = false;
                process.kill();
            }
        };
        connect(&process, &QProcess::readyReadStandardOutput, &loop, collect);
        connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
        process.setWorkingDirectory(working);
        process.setStandardInputFile(QProcess::nullDevice());
        running_ = &process;
        const auto clear = qScopeGuard([&] { running_ = nullptr; });
        process.start(tool, args);
        if (!process.waitForStarted(5000)) { fail(process.errorString()); return false; }
        if (process.state() != QProcess::NotRunning) loop.exec();
        collect();
        if (written && !cancelled_ && process.exitStatus() == QProcess::NormalExit && !process.exitCode()) return true;
        auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        if (!activePassword_.isEmpty()) error.replace(activePassword_, QStringLiteral("***"));
        if (cancelled_) error = QStringLiteral("Archive operation cancelled");
        else if (!written) error = QStringLiteral("Unable to write the extracted file");
        if (error.isEmpty()) error = QStringLiteral("7-Zip exited with code %1").arg(process.exitCode());
        fail(error);
        return false;
    }

    bool readEntries(const QString &tool, const QString &archive, QList<Entry> &entries) {
        QByteArray output;
        if (!invoke(tool, {"l", "-ba", "-slt"}, archive, {}, &output)) return false;
        Entry entry;
        const auto append = [&] {
            if (!entry.name.isEmpty()) entries.append(entry);
            entry = {};
        };
        for (auto line : QString::fromUtf8(output).split(u'\n')) {
            if (line.endsWith(u'\r')) line.chop(1);
            if (line.isEmpty()) { append(); continue; }
            const auto split = line.indexOf(QStringLiteral(" = "));
            if (split < 0) continue;
            const auto key = line.left(split);
            const auto value = line.mid(split + 3);
            if (key == "Path") entry.name = value;
            else if (key == "Size") {
                bool ok = false;
                const auto size = value.toLongLong(&ok);
                if (ok) entry.size = size;
            } else if (key == "Folder" && value == "+") entry.directory = true;
            else if (key == "Encrypted") entry.encrypted = value == "+";
            else if (key == "Attributes") {
                entry.directory |= value.startsWith(u'D');
                entry.link |= value.startsWith(u'l') || value.contains(QStringLiteral(" lr"));
            } else if (key == "Symbolic Link" || key == "Hard Link") entry.link |= !value.isEmpty();
            else if (key == "Modified") {
                auto iso = value;
                if (iso.size() > 10) iso[10] = u'T';
                entry.modified = QDateTime::fromString(iso, Qt::ISODate);
            }
        }
        append();
        return true;
    }

    void saveNames(const QList<Entry> &entries) {
        names.clear();
        for (const auto &entry : entries) names.append(QDir::fromNativeSeparators(entry.name));
    }

    static bool copyBytes(QFile &source, QIODevice &target, qint64 limit = -1) {
        while (!source.atEnd() && limit != 0) {
            const auto content = source.read(limit < 0 ? 1048576 : qMin(qint64(1048576), limit));
            if (content.isEmpty() || target.write(content) != content.size()) return false;
            if (limit >= 0) limit -= content.size();
        }
        return source.error() == QFile::NoError;
    }

    bool publish(const QString &archive) {
        QFile source(archive);
        QSaveFile target(path);
        return source.open(QIODevice::ReadOnly) && target.open(QIODevice::WriteOnly) &&
               copyBytes(source, target) && target.commit();
    }

    static bool setZipComment(const QString &archive, const QString &comment) {
        const auto text = comment.toUtf8();
        if (text.size() > 65535) return false;
        QFile file(archive);
        if (!file.open(QIODevice::ReadWrite)) return false;
        const auto tailStart = qMax(qint64(0), file.size() - 65557);
        if (!file.seek(tailStart)) return false;
        const auto tail = file.readAll();
        const auto signature = QByteArrayLiteral("PK\x05\x06");
        auto offset = tail.lastIndexOf(signature);
        while (offset >= 0) {
            if (offset + 22 <= tail.size() && offset + 22 + qFromLittleEndian<quint16>(tail.constData() + offset + 20) == tail.size()) {
                char length[2];
                qToLittleEndian(quint16(text.size()), length);
                return file.seek(tailStart + offset + 20) && file.write(length, 2) == 2 &&
                       file.write(text) == text.size() && file.resize(tailStart + offset + 22 + text.size()) && file.flush();
            }
            if (offset == 0) break;
            offset = tail.lastIndexOf(signature, offset - 1);
        }
        return false;
    }

    int publishParts(const QString &archive, const QDir &staging) {
        QFile source(archive);
        if (!source.open(QIODevice::ReadOnly)) return fail(source.errorString());
        if ((source.size() - 1) / span >= 9999) return fail(QStringLiteral("Archive volume size would create too many parts"));
        QStringList partNames;
        for (int part = 1; !source.atEnd(); ++part) {
            const auto extension = QStringLiteral(".%1").arg(part, 3, 10, QLatin1Char('0'));
            if (QFileInfo::exists(path + extension)) return fail(QStringLiteral("A target archive volume already exists"));
            QFile output(staging.filePath(QStringLiteral("part") + extension));
            if (!output.open(QIODevice::WriteOnly) || !copyBytes(source, output, span) || !output.flush())
                return fail(QStringLiteral("Unable to write archive volume"));
            partNames.append(extension);
        }
        QStringList published;
        const auto rollback = qScopeGuard([&] { for (const auto &name : published) QFile::remove(name); });
        for (const auto &part : partNames) {
            if (!QFile::rename(staging.filePath(QStringLiteral("part") + part), path + part))
                return fail(QStringLiteral("Unable to publish archive volume"));
            published.append(path + part);
        }
        if (QFileInfo::exists(path) && !QFile::remove(path)) return fail(QStringLiteral("Unable to replace the original archive"));
        published.clear();
        return 0;
    }

    int write(const QString &tool, const QString &action, const QString &input, const QList<Entry> &old, int index) {
        if (path.endsWith(QStringLiteral(".001")) || QFileInfo::exists(path + QStringLiteral(".001")))
            return fail(QStringLiteral("Split archives can be listed, tested and extracted. Use a new archive to repack them"));
        if (span == 0) return fail(QStringLiteral("Enter an explicit archive volume size"));
        if (action == "delete" && (index < 0 || index >= old.size())) return fail(QStringLiteral("Invalid archive entry index"));
        if (action == "compress" && ordered_.isEmpty()) return 0;
        for (const auto &entry : old) {
            if (!entry.encrypted) continue;
            if (activePassword_.isEmpty()) return fail(QStringLiteral("Enter the password to update the encrypted archive"));
            if (!invoke(tool, {"t", "-y"}, input)) return 1;
            break;
        }
        const auto parent = QFileInfo(path).absoluteDir();
        const QTemporaryDir stage(parent.filePath(QStringLiteral(".hiasm-archive-XXXXXX")));
        if (!stage.isValid() || !QDir(stage.path()).mkdir(QStringLiteral("files")))
            return fail(QStringLiteral("Unable to create archive staging directory"));
        const QDir working(stage.filePath(QStringLiteral("files")));
        const bool seven = path.endsWith(QStringLiteral(".7z"), Qt::CaseInsensitive);
        const auto pending = stage.filePath(seven ? QStringLiteral("data.7z") : QStringLiteral("data.zip"));
        if (action != "create" && QFileInfo::exists(input) && !QFile::copy(input, pending))
            return fail(QStringLiteral("Unable to stage the existing archive"));
        QList<QString> packed;
        if (action == "delete") {
            if (!invoke(tool, {"d", "-spd", QStringLiteral("-i!") + old.at(index).name}, pending)) return 1;
        } else {
            QStringList args{"a", "-y", "-spd", "-sse", "-scsUTF-8", seven ? "-t7z" : "-tzip",
                             QStringLiteral("-mx%1").arg(QList<int>{0, 1, 5, 9}.value(method))};
            if (!seven) args << QStringLiteral("-mcu=on");
            if (!activePassword_.isEmpty()) args << (seven ? "-mhe=on" : "-mem=AES256");
            if (action == "compress") {
                QHash<QString, QDateTime> existing;
                for (const auto &entry : old) existing.insert(QDir::fromNativeSeparators(entry.name), entry.modified);
                QByteArray list;
                qint64 amount = 0;
                for (auto item = ordered_.cbegin(); item != ordered_.cend(); ++item) {
                    const QFileInfo original(item.value());
                    const auto previous = existing.constFind(item.key());
                    if (update && (previous == existing.cend() ? update == 1
                                                                : previous.value().isValid() && original.lastModified() <= previous.value()))
                        continue;
                    const auto destination = working.filePath(item.key());
                    if (!QDir().mkpath(QFileInfo(destination).absolutePath()) || !QFile::copy(original.absoluteFilePath(), destination))
                        return fail(QStringLiteral("Unable to stage input file"));
                    QFile file(destination);
                    if (file.open(QIODevice::ReadOnly)) file.setFileTime(original.lastModified(), QFileDevice::FileModificationTime);
                    list += item.key().toUtf8() + '\n';
                    packed.append(original.absoluteFilePath());
                    amount += original.size();
                    if (progress) progress(bytes ? amount : packed.size());
                    if (cancelled_) return fail(QStringLiteral("Archive operation cancelled"));
                }
                if (list.isEmpty()) { ordered_.clear(); return 0; }
                QFile file(stage.filePath(QStringLiteral("files.txt")));
                if (!file.open(QIODevice::WriteOnly) || file.write(list) != list.size() || !file.flush())
                    return fail(QStringLiteral("Unable to write archive input list"));
                file.close();
                args << (QStringLiteral("-i@") + file.fileName());
            }
            if (!invoke(tool, args, pending, working.absolutePath())) return 1;
        }
        if (!seven && !comment.isEmpty() && !setZipComment(pending, comment))
            return fail(QStringLiteral("Unable to write ZIP comment"));
        QList<Entry> result;
        if (!readEntries(tool, pending, result)) return 1;
        if (span > 0 && action == "compress") {
            const auto status = publishParts(pending, QDir(stage.path()));
            if (status) return status;
        } else if (!publish(pending)) {
            return fail(QStringLiteral("Unable to replace the archive"));
        }
#ifdef Q_OS_WIN
        if (resetAttr) {
            for (const auto &file : packed) {
                const auto flags = attributes(file);
                if (flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_ARCHIVE))
                    SetFileAttributesW(reinterpret_cast<LPCWSTR>(file.utf16()), flags & ~FILE_ATTRIBUTE_ARCHIVE);
            }
        }
#endif
        if (action == "compress") ordered_.clear();
        saveNames(result);
        return 0;
    }

    int extract(const QString &tool, const QString &archive, const QList<Entry> &entries, const QString &base) {
        const auto destination = QDir(base.isEmpty() ? QDir::currentPath() : base).absolutePath();
        if (!QDir().mkpath(destination)) return fail(QStringLiteral("Unable to create extraction directory"));
        const auto root = QFileInfo(destination).canonicalFilePath();
        if (root.isEmpty()) return fail(QStringLiteral("Unable to resolve extraction directory"));
        QSet<QString> seen;
        qint64 count = 0, size = 0;
        for (const auto &entry : entries) {
            auto name = QDir::fromNativeSeparators(entry.name);
            if (entry.link || !archiveEntryName(name) || (!entry.directory && entry.size < 0))
                return fail(QStringLiteral("Unsafe archive entry"));
            if (entry.directory && !folders) continue;
            if (!folders) name = QFileInfo(name).fileName();
            if (seen.contains(name.toCaseFolded())) return fail(QStringLiteral("Archive entries share the same destination"));
            seen.insert(name.toCaseFolded());
            const auto fileName = QDir(root).filePath(name);
            const auto parts = name.split(u'/');
            QString parent = root;
            for (qsizetype i = 0; i < parts.size() - (entry.directory ? 0 : 1); ++i) {
                parent = QDir(parent).filePath(parts.at(i));
                if (QFileInfo(parent).isSymLink() || !QDir().mkpath(parent))
                    return fail(QStringLiteral("Unable to create safe extraction directory"));
                const auto canonical = QFileInfo(parent).canonicalFilePath();
                if (canonical.isEmpty() || QDir(root).relativeFilePath(canonical).startsWith(QStringLiteral("../")))
                    return fail(QStringLiteral("Extraction directory escapes its destination"));
            }
            if (entry.directory) continue;
            const QFileInfo info(fileName);
            if (info.isSymLink()) return fail(QStringLiteral("Extraction target is a symbolic link"));
            if (!info.exists() || (overwrite && (!skipOlder || !entry.modified.isValid() || info.lastModified() <= entry.modified))) {
                QSaveFile output(fileName);
                if (!output.open(QIODevice::WriteOnly)) return fail(output.errorString());
                if (!invoke(tool, {"x", "-so", "-y", "-spd", QStringLiteral("-i!") + entry.name},
                            archive, {}, nullptr, &output)) return 1;
                if (output.pos() != entry.size || !output.commit()) return fail(QStringLiteral("Unable to save a complete extracted file"));
            }
            ++count;
            size += entry.size;
            if (progress) progress(bytes ? size : count);
            if (cancelled_) return fail(QStringLiteral("Archive operation cancelled"));
        }
        return 0;
    }

#ifdef Q_OS_WIN
    static DWORD attributes(const QString &file) {
        return GetFileAttributesW(reinterpret_cast<LPCWSTR>(file.utf16()));
    }
#endif
};

}
