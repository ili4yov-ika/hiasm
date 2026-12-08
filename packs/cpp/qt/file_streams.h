#pragma once

#include "package_utilities.h"
#include "package_assets.h"
#include "string_encoding.h"
#include <QDataStream>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSharedMemory>
#include <QTemporaryFile>
#include <optional>
#include <cstring>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <unistd.h>
#endif

namespace HiasmFiles {

using HiasmPackage::Stream;

inline Stream stream(const QVariant &value) { return value.value<Stream>(); }

inline Stream buffer(const QByteArray &bytes) {
    auto output = std::make_shared<QBuffer>();
    output->setData(bytes);
    output->open(QIODevice::ReadWrite);
    return output;
}

inline QByteArray allBytes(const QVariant &value) {
    const auto device = stream(value);
    if (!device || device->isSequential()) return HiasmPackage::bytes(value);
    const auto saved = device->pos();
    if (!device->isReadable() || !device->seek(0)) return {};
    const auto bytes = device->readAll();
    device->seek(saved);
    return bytes;
}

inline qint64 copy(const Stream &target, const QVariant &value, qint64 count) {
    if (!target || !target->isWritable()) return 0;
    const auto source = stream(value);
    if (!source) return HiasmPackage::copyStream(target, HiasmPackage::bytes(value), count);
    if (source == target || !source->isReadable()) return 0;
    qint64 written = 0;
    while (count <= 0 || written < count) {
        const auto limit = count <= 0 ? 65536 : qMin(qint64(65536), count - written);
        const auto bytes = source->read(limit);
        if (bytes.isEmpty()) break;
        const auto amount = target->write(bytes);
        if (amount < 0) break;
        written += amount;
        if (amount != bytes.size()) {
            if (!source->isSequential()) source->seek(source->pos() - bytes.size() + amount);
            break;
        }
    }
    return written;
}

struct TempStream : QObject {
    using QObject::QObject;
    std::unique_ptr<QTemporaryFile> file;
    QString path() const { return file ? file->fileName() : QString(); }

    bool create(const QVariant &input, const QString &prefix, const QString &extension) {
        const auto clean = [](QString component) {
            component.remove(u'/').remove(u'\\');
            return component;
        };
        auto suffix = clean(extension);
        if (!suffix.isEmpty() && !suffix.startsWith(u'.')) suffix.prepend(u'.');
        const auto pattern = QDir(QDir::tempPath()).filePath(clean(prefix) + QStringLiteral("XXXXXX") + suffix);
        auto next = std::make_unique<QTemporaryFile>(pattern);
        const auto bytes = allBytes(input);
        if (!next->open() || next->write(bytes) != bytes.size() || !next->flush()) return false;
        next->close();
        file = std::move(next);
        return true;
    }
};

inline qint64 allocationGranularity() {
#ifdef Q_OS_WIN
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwAllocationGranularity;
#else
    const auto size = sysconf(_SC_PAGE_SIZE);
    return size > 0 ? size : 4096;
#endif
}

class MappedDevice final : public QIODevice {
public:
    ~MappedDevice() override {
        if (file.isOpen() && data) file.unmap(reinterpret_cast<uchar *>(data));
    }
    QFile file;
    QSharedMemory shared;
    QByteArray privateMemory;
    char *data = nullptr;
    qint64 length = 0;

    qint64 size() const override { return length; }
    bool seek(qint64 position) override { return position >= 0 && position <= length && QIODevice::seek(position); }

protected:
    qint64 readData(char *target, qint64 count) override { return transfer(target, count, false); }
    qint64 writeData(const char *source, qint64 count) override { return transfer(const_cast<char *>(source), count, true); }

private:
    qint64 transfer(char *bytes, qint64 count, bool write) {
        count = qMin(count, length - pos());
        if (count <= 0) return 0;
        const bool sharedMemory = shared.isAttached();
        if (sharedMemory && !shared.lock()) return -1;
        if (write) std::memcpy(data + pos(), bytes, size_t(count));
        else std::memcpy(bytes, data + pos(), size_t(count));
        if (sharedMemory) shared.unlock();
        return count;
    }
};

struct Mapping : QObject {
    using QObject::QObject;
    std::shared_ptr<MappedDevice> device;
    QString filename;
    qint64 pages = 1, fileSize = 0, offset = 0;
    bool append = false;

    bool open(const QString &path, const QString &key, qint64 start, qint64 requested, qint64 pageCount, bool write) {
        const auto granularity = allocationGranularity();
        const auto pageNumber = qBound(qint64(1), pageCount, qint64(INT_MAX) / granularity);
        auto candidate = std::make_shared<MappedDevice>();
        qint64 total = 0;
        if (path.isEmpty()) {
            candidate->length = pageNumber * granularity;
            start = 0;
            if (key.isEmpty()) {
                candidate->privateMemory = QByteArray(candidate->length, '\0');
                candidate->data = candidate->privateMemory.data();
            } else {
                candidate->shared.setKey(key);
                if (!candidate->shared.create(candidate->length) && !candidate->shared.attach()) return false;
                candidate->length = candidate->shared.size();
                candidate->data = static_cast<char *>(candidate->shared.data());
            }
        } else {
            candidate->file.setFileName(path);
            if (!candidate->file.open(QIODevice::ReadWrite | (write ? QIODevice::OpenMode{} : QIODevice::ExistingOnly)))
                return false;
            total = candidate->file.size();
            if (write) {
                if (requested <= 0 || total > std::numeric_limits<qint64>::max() - requested
                    || !candidate->file.resize(total + requested)) return false;
                start = total;
                candidate->length = requested;
            } else {
                if (!total) return false;
                start = qBound(qint64(0), start, total - 1) / granularity * granularity;
                candidate->length = qMin(pageNumber * granularity, total - start);
            }
            candidate->data = reinterpret_cast<char *>(candidate->file.map(start, candidate->length));
            if (!candidate->data) {
                if (write) candidate->file.resize(total);
                return false;
            }
            total = candidate->file.size();
        }
        candidate->open(QIODevice::ReadWrite | QIODevice::Unbuffered);
        device = std::move(candidate);
        filename = path;
        fileSize = total;
        pages = pageNumber;
        offset = start;
        append = write;
        return true;
    }

    bool remap(qint64 start) { return device && !append && !filename.isEmpty() && open(filename, {}, start, 0, pages, false); }
    Stream stream() const { return device; }
    qint64 size() const { return device ? device->size() : 0; }
    qint64 position() const { return device ? device->pos() : 0; }
    quintptr memory() const { return device ? quintptr(device->data) : 0; }
    void close() { device.reset(); filename.clear(); offset = fileSize = 0; }
};

inline QByteArray decodeHex(QByteArrayView hex) {
    QByteArray output;
    const auto digit = [](char ch) {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    for (qsizetype i = 1; i < hex.size(); i += 2) {
        const int hi = digit(hex.at(i - 1)), lo = digit(hex.at(i));
        if (hi < 0 || lo < 0) break;
        output.append(char(hi * 16 + lo));
    }
    return output;
}

struct StreamConversion : QObject {
    using QObject::QObject;
    qint64 checksum = 0, position = 0;

    QVariant convert(const QVariant &value, int mode, const QString &substitute) {
        auto bytes = allBytes(value);
        if (mode == 1 || mode == 3) bytes = decodeHex(bytes);
        position = bytes.size();
        checksum = 0;
        for (const unsigned char byte : bytes) checksum += byte;
        if (mode == 0 || mode == 2) return QString::fromLatin1(bytes.toHex().toUpper());
        if (mode == 1 || mode == 7) return QVariant::fromValue(buffer(bytes));
        if (mode == 4 || mode == 5) {
            const auto replace = substitute.left(1).toUtf8();
            QByteArray printable;
            for (const unsigned char byte : bytes) {
                if (byte >= 32) printable.append(char(byte));
                else printable.append(replace);
            }
            return HiasmStrings::readText(printable);
        }
        return mode == 3 ? QVariant(bytes) : QVariant(HiasmStrings::readText(bytes));
    }
};

struct StreamArray : QObject {
    using QObject::QObject;
    QList<QPair<QString, QByteArray>> entries;

    void initialize(const QString &json) {
        const auto initial = QJsonDocument::fromJson(json.toUtf8()).array();
        for (const auto &row : initial) {
            const auto fields = row.toArray();
            if (fields.size() == 2)
                entries.append({fields.at(0).toString(), HiasmAssets::embedded(fields.at(1).toString())});
        }
    }

    template<class Array> Array array(bool named) {
        QPointer<StreamArray> self(this);
        return {
            [self] { return self ? self->entries.size() : qsizetype(0); },
            [self](int index) -> QVariant {
                if (!self || index < 0 || index >= self->entries.size()) return {};
                return QVariant::fromValue(buffer(self->entries.at(index).second));
            },
            [self](int index, const QVariantList &args) {
                if (self && index >= 0 && index < self->entries.size() && !args.isEmpty())
                    self->entries[index].second = allBytes(args.first());
            },
            [self](const QVariantList &args) {
                if (self && !args.isEmpty()) self->entries.append({args.value(1).toString(), allBytes(args.first())});
            },
            [self, named](const QString &name) {
                if (!self || !named || name.isEmpty()) return -1;
                for (int i = 0; i < self->entries.size(); ++i)
                    if (self->entries.at(i).first == name) return i;
                return -1;
            }
        };
    }

    void save(const QString &path, bool text) const {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return;
        for (const auto &[name, value] : entries) {
            if (text) {
                if (file.write(name.toUtf8() + '=' + value.toBase64() + '\n') < 0) return;
            } else {
                quint32 length = qToLittleEndian(quint32(value.size()));
                if (file.write(reinterpret_cast<const char *>(&length), 4) != 4
                    || file.write(value) != value.size()) return;
            }
        }
        file.commit();
    }

    void load(const QString &path, bool text) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return;
        QList<QPair<QString, QByteArray>> values;
        while (!file.atEnd()) {
            if (text) {
                auto row = file.readLine();
                const auto separator = row.indexOf('=');
                if (separator < 0) return;
                const auto data = QByteArray::fromBase64Encoding(row.mid(separator + 1).trimmed(),
                                                               QByteArray::AbortOnBase64DecodingErrors);
                if (!data) return;
                values.append({QString::fromUtf8(row.left(separator)), data.decoded});
            } else {
                const auto header = file.read(4);
                if (header.size() != 4) return;
                const auto size = qFromLittleEndian<quint32>(header.constData());
                if (size > file.size() - file.pos()) return;
                const auto value = file.read(size);
                if (value.size() != size) return;
                values.append({QString(), value});
            }
        }
        entries.swap(values);
    }
};

inline QByteArray packValues(const QVariantList &values) {
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    const auto writeBytes = [&](const QByteArray &bytes) {
        out << qint32(bytes.size());
        out.writeRawData(bytes.constData(), bytes.size());
    };
    for (const auto &value : values) {
        if (value.metaType() == QMetaType::fromType<Stream>() || value.metaType().id() == QMetaType::QByteArray) {
            out << quint8(10);
            writeBytes(allBytes(value));
            continue;
        }
        if (value.metaType().id() == QMetaType::QImage) {
            auto bmp = buffer({});
            if (!value.value<QImage>().save(bmp.get(), "BMP")) { out << quint8(0); continue; }
            out << quint8(11);
            const auto bytes = allBytes(QVariant::fromValue(bmp));
            out.writeRawData(bytes.constData(), bytes.size());
            continue;
        }
        switch (value.metaType().id()) {
        case QMetaType::Bool: case QMetaType::Int: case QMetaType::UInt: case QMetaType::LongLong: case QMetaType::ULongLong:
            out << quint8(1) << qint32(value.toLongLong());
            break;
        case QMetaType::Double: case QMetaType::Float: out << quint8(7) << value.toDouble(); break;
        case QMetaType::QString: out << quint8(2); writeBytes(value.toString().toUtf8()); break;
        default: out << quint8(0); break;
        }
    }
    return data;
}

inline std::optional<QVariantMap> unpackValues(const Stream &input, const QStringList &names) {
    if (!input || !input->isReadable()) return std::nullopt;
    QDataStream in(input.get());
    in.setByteOrder(QDataStream::LittleEndian);
    QVariantMap values;
    for (const auto &name : names) {
        quint8 type = 0;
        in >> type;
        QVariant value;
        if (type == 1) {
            qint32 number = 0;
            in >> number;
            value = number;
        } else if (type == 7) {
            double number = 0;
            in >> number;
            value = number;
        } else if (type == 2 || type == 10) {
            qint32 size = 0;
            in >> size;
            if (size < 0 || size > input->bytesAvailable()) return std::nullopt;
            const auto bytes = input->read(size);
            if (bytes.size() != size) return std::nullopt;
            value = type == 2 ? QVariant(HiasmStrings::readText(bytes)) : QVariant::fromValue(buffer(bytes));
        } else if (type == 11) {
            auto header = input->read(6);
            if (header.size() != 6 || !header.startsWith("BM")) return std::nullopt;
            const auto size = qFromLittleEndian<quint32>(header.constData() + 2);
            if (size < 6 || size - 6 > input->bytesAvailable()) return std::nullopt;
            header.append(input->read(size - 6));
            auto image = QImage::fromData(header, "BMP");
            if (image.isNull()) return std::nullopt;
            value = image;
        } else if (type != 0) return std::nullopt;
        if (in.status() != QDataStream::Ok) return std::nullopt;
        values.insert(name, value);
    }
    return values;
}

inline QStringList fieldNames(const QString &text) {
    QStringList names;
    for (const auto &line : text.split(u'\n', Qt::SkipEmptyParts)) {
        const auto name = line.section(u'=', 0, 0).trimmed();
        if (!name.isEmpty()) names.append(name);
    }
    return names;
}

}
