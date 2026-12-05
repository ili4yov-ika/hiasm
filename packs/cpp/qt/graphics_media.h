#pragma once

#include "graphics_raster.h"
#include <QColorDialog>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QFontDialog>
#include <QTemporaryFile>
#include <QTimer>
#include <QtEndian>
#include <algorithm>
#include <memory>
#include <vector>

namespace HiasmGraphics {

template<class T, class Initialize> T *initial(QWidget &form, const QString &name, Initialize initialize) {
    if (auto *existing = form.findChild<QObject *>(name, Qt::FindDirectChildrenOnly))
        return static_cast<T *>(existing);
    auto *created = new T(&form);
    created->setObjectName(name);
    initialize(*created);
    return created;
}

inline QByteArray fileBytes(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024 * 1024) return {};
    return file.readAll();
}

inline QByteArray embedded(QString text) {
    if (!text.startsWith("[ZIP") || !text.endsWith(u']')) return {};
    auto encoded = QByteArray::fromHex(text.mid(4, text.size() - 5).toLatin1());
    if (encoded.size() < 5) return {};
    const auto size = qFromLittleEndian<quint32>(encoded.constData());
    if (size > 64 * 1024 * 1024) return {};
    qToBigEndian(size, encoded.data());
    return qUncompress(encoded);
}

inline QColor shade(QColor color, int depth, bool light) {
    const auto component = [depth, light](int n) {
        return light ? n + (255 - n) * depth / 255 : n - n * depth / 255;
    };
    return {component(color.red()), component(color.green()), component(color.blue())};
}

inline QStringList imageNames(const QString &source) {
    static const QRegularExpression names(QStringLiteral("'([^']*)'\\s*=\\s*\\["));
    QStringList result;
    auto matches = names.globalMatch(source);
    while (matches.hasNext()) result.append(matches.next().captured(1));
    return result;
}

class ImageArray final : public QObject {
public:
    using QObject::QObject;
    QList<QImage> images;
    QStringList names;

    void clear() { images.clear(); names.clear(); }
    bool save(const QString &path, bool text, bool useNames) const {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return false;
        if (text) {
            for (qsizetype i = 0; i < images.size(); ++i) {
                const auto line = (useNames ? names.value(i, QString::number(i)) : QString::number(i)).toUtf8().toBase64()
                    + ':' + encode(images.at(i), "png").toBase64() + '\n';
                if (file.write(line) != line.size()) return false;
            }
        } else {
            QDataStream out(&file);
            out.setVersion(QDataStream::Qt_6_0);
            out << quint32(0x48424131) << quint32(images.size());
            for (qsizetype i = 0; i < images.size(); ++i)
                out << (useNames ? names.value(i) : QString()) << encode(images.at(i), "png");
            if (out.status() != QDataStream::Ok) return false;
        }
        return file.commit();
    }

    bool open(const QString &path, bool text) {
        const auto data = fileBytes(path);
        if (data.isEmpty() && (!text || !QFileInfo::exists(path))) return false;
        QList<QImage> next;
        QStringList labels;
        if (text) {
            for (const auto &line : data.split('\n')) {
                if (line.trimmed().isEmpty()) continue;
                const auto colon = line.indexOf(':');
                if (colon < 0 || next.size() >= 4096) return false;
                labels.append(QString::fromUtf8(QByteArray::fromBase64(line.first(colon))));
                next.append(decode(QByteArray::fromBase64(line.sliced(colon + 1).trimmed())));
            }
        } else {
            QDataStream in(data);
            in.setVersion(QDataStream::Qt_6_0);
            quint32 magic, count;
            in >> magic >> count;
            if (in.status() != QDataStream::Ok || magic != 0x48424131 || count > 4096) return false;
            for (quint32 i = 0; i < count; ++i) {
                QString name;
                QByteArray encoded;
                in >> name >> encoded;
                if (in.status() != QDataStream::Ok) return false;
                labels.append(name);
                next.append(decode(encoded));
            }
        }
        images = std::move(next);
        names = std::move(labels);
        return true;
    }
};

inline QVariantMap exif(const QByteArray &jpeg) {
    const QByteArrayView data(jpeg);
    if (!data.startsWith(QByteArrayView("\xff\xd8", 2))) return {};
    QByteArrayView tiff;
    for (qsizetype pos = 2; pos + 4 <= data.size() && uchar(data[pos]) == 255;) {
        const auto marker = uchar(data[pos + 1]);
        if (marker == 0xda || marker == 0xd9) break;
        const auto length = qFromBigEndian<quint16>(data.data() + pos + 2);
        if (length < 2 || pos + 2 + length > data.size()) break;
        if (marker == 0xe1 && length >= 16 && data.sliced(pos + 4, 6) == QByteArrayView("Exif\0\0", 6)) {
            tiff = data.sliced(pos + 10, length - 8);
            break;
        }
        pos += length + 2;
    }
    const bool little = tiff.startsWith("II");
    if (tiff.size() < 8 || (!little && !tiff.startsWith("MM"))) return {};
    const auto get16 = [&](qsizetype offset) {
        return little ? qFromLittleEndian<quint16>(tiff.data() + offset) : qFromBigEndian<quint16>(tiff.data() + offset);
    };
    const auto get32 = [&](qsizetype offset) {
        return little ? qFromLittleEndian<quint32>(tiff.data() + offset) : qFromBigEndian<quint32>(tiff.data() + offset);
    };
    if (get16(2) != 42) return {};
    const QHash<int, QString> names{
        {0x010e,"Description"}, {0x010f,"Make"}, {0x0110,"Model"}, {0x0112,"Orientation"},
        {0x0132,"DateTime"}, {0x8298,"Copyright"}, {0x9286,"UserComments"},
        {0x829a,"ExposureTime"}, {0x920a,"FocalLength"}};
    QVariantMap fields;
    qsizetype directory = get32(4), subdirectory = 0;
    for (int level = 0; level < 2; ++level) {
        if (directory < 8 || directory + 2 > tiff.size()) break;
        const auto count = get16(directory);
        for (int i = 0; i < count; ++i) {
            const auto entry = directory + 2 + i * 12;
            if (entry + 12 > tiff.size()) break;
            const int tag = get16(entry), type = get16(entry + 2);
            if (tag == 0x8769 && level == 0) subdirectory = get32(entry + 8);
            if (!names.contains(tag)) continue;
            const qsizetype components = get32(entry + 4);
            const auto name = names.value(tag);
            if (type == 3 && components == 1) fields.insert(name, get16(entry + 8));
            else if ((type == 2 || type == 7) && components > 0) {
                const qsizetype address = components <= 4 ? entry + 8 : get32(entry + 8);
                if (address + components > tiff.size()) continue;
                auto text = QByteArray(tiff.sliced(address, components).data(), components);
                if (text.startsWith(QByteArray("ASCII\0\0\0", 8))) text.remove(0, 8);
                fields.insert(name, QString::fromUtf8(text.constData()));
            } else if (type == 5 && components == 1) {
                const qsizetype address = get32(entry + 8);
                if (address + 8 <= tiff.size() && get32(address + 4))
                    fields.insert(name, double(get32(address)) / get32(address + 4));
            }
        }
        directory = subdirectory;
    }
    return fields;
}

class Codec final : public QObject {
public:
    using QObject::QObject;
    QImage image, alpha;
    QByteArray original, stream;
    QVariantMap tags;
    QColor transparency;
    bool keyedOutput = false;

    bool decodeImage(const QByteArray &bytes) {
        auto next = decode(bytes);
        if (next.isNull()) return false;
        original = bytes;
        setImage(std::move(next));
        return true;
    }

    void setImage(QImage next) {
        alpha = keyedOutput && transparency.isValid() ? keyed(next, transparency) : next;
        image = std::move(next);
        tags.clear();
    }
};

class Animation final : public QObject {
public:
    explicit Animation(QObject *parent) : QObject(parent) {
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] {
            next();
            if (playing) schedule();
        });
    }

    QImage *surface = nullptr;
    QPoint position;
    QColor fill;
    int interval = 83;
    bool automatic = false;
    std::function<void()> loaded;
    std::function<void(QImage &)> drawn;

    void open(const QByteArray &bytes) {
        QBuffer buffer;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "gif");
        QList<QImage> nextFrames;
        QList<int> nextDelays;
        qint64 pixels = 0;
        while (reader.canRead() && nextFrames.size() < 2048) {
            if (!imageSize(reader.size())) break;
            pixels += qint64(reader.size().width()) * reader.size().height();
            if (pixels > 48 * 1024 * 1024) break;
            auto image = read(reader);
            if (image.isNull()) break;
            nextFrames.append(std::move(image));
            nextDelays.append(reader.nextImageDelay());
            if (!reader.supportsAnimation()) break;
        }
        if (nextFrames.isEmpty()) return;
        stop();
        frames = std::move(nextFrames);
        delays = std::move(nextDelays);
        current = 0;
        if (loaded) loaded();
        if (automatic) play();
    }

    void setFrame(int frame) {
        if (frame < 0 || frame >= frames.size()) return;
        current = frame;
        draw();
    }
    void next() { if (!frames.isEmpty()) setFrame((current + 1) % frames.size()); }
    void play() {
        if (frames.isEmpty()) return;
        playing = true;
        draw();
        if (playing) schedule();
    }
    void stop() { playing = false; timer.stop(); }
    int index() const { return current; }
    int count() const { return int(frames.size()); }
    QSize size() const { return frames.value(0).size(); }

private:
    void schedule() { timer.start(qMax(10, delays.value(current) > 0 ? delays.at(current) : interval)); }
    void draw() {
        if (auto *destination = surface) {
            QPainter painter(destination);
            const auto area = QRect(position, frames.at(current).size());
            if (fill.isValid()) painter.fillRect(area, fill);
            painter.drawImage(position, frames.at(current));
            painter.end();
            if (drawn) drawn(*destination);
        } else {
            output = frames.at(current);
            if (drawn) drawn(output);
        }
    }

    QTimer timer;
    QList<QImage> frames;
    QList<int> delays;
    QImage output;
    int current = -1;
    bool playing = false;
};

struct FontState : QObject {
    using QObject::QObject;
    QFont font;
    QColor ink = Qt::black;
    int charset = 1;
    int inkNumber() const { return bgr(ink); }
    int style() const { return (font.bold() ? 1 : 0) | (font.italic() ? 2 : 0) |
        (font.underline() ? 4 : 0) | (font.strikeOut() ? 8 : 0); }
    QString description() const {
        return QStringLiteral("[%1,%2,%3,%4,%5]").arg(font.family()).arg(font.pointSize()).arg(style()).arg(bgr(ink)).arg(charset);
    }
    QString styles() const {
        QStringList result;
        if (font.bold()) result.append("Bold");
        if (font.italic()) result.append("Italic");
        if (font.underline()) result.append("Underline");
        if (font.strikeOut()) result.append("StrikeOut");
        return result.join(u',');
    }
};

struct FontList : QObject { using QObject::QObject; QStringList families; };

inline QStringList families(const QString &filter, int charset, const QString &delimiter) {
    const auto terms = filter.split(delimiter.isEmpty() ? QStringLiteral(";") : delimiter, Qt::SkipEmptyParts);
    const QHash<int, QFontDatabase::WritingSystem> systems{
        {0,QFontDatabase::Latin}, {2,QFontDatabase::Symbol}, {128,QFontDatabase::Japanese}, {129,QFontDatabase::Korean},
        {134,QFontDatabase::SimplifiedChinese}, {136,QFontDatabase::TraditionalChinese}, {161,QFontDatabase::Greek},
        {163,QFontDatabase::Vietnamese}, {177,QFontDatabase::Hebrew}, {178,QFontDatabase::Arabic},
        {204,QFontDatabase::Cyrillic}, {222,QFontDatabase::Thai}};
    auto all = QFontDatabase::families(systems.value(charset, QFontDatabase::Any));
    if (terms.isEmpty()) return all;
    all.removeIf([&](const QString &family) {
        return std::none_of(terms.cbegin(), terms.cend(), [&](const QString &term) {
            const auto pattern = QRegularExpression(QRegularExpression::wildcardToRegularExpression(term.trimmed(),
                QRegularExpression::UnanchoredWildcardConversion), QRegularExpression::CaseInsensitiveOption);
            return pattern.match(family).hasMatch();
        });
    });
    return all;
}

class FontRegistry final : public QObject {
public:
    using QObject::QObject;
    ~FontRegistry() override { clear(); }

    bool install(const QString &path, const QByteArray &bytes, const QString &prefix) {
        if (path.isEmpty() && bytes.isEmpty()) return false;
        std::unique_ptr<QTemporaryFile> file;
        QString effective = path;
        if (!bytes.isEmpty()) {
            auto name = QFileInfo(prefix).fileName();
            if (name.isEmpty()) name = QStringLiteral("font");
            file = std::make_unique<QTemporaryFile>(QDir::temp().filePath(name + "-XXXXXX.ttf"));
            if (!file->open() || file->write(bytes) != bytes.size() || !file->flush()) return false;
            effective = file->fileName();
            file->close();
        }
        const int id = QFontDatabase::addApplicationFont(effective);
        if (id < 0) return false;
        entries.push_back({id, QFontDatabase::applicationFontFamilies(id).value(0), effective, std::move(file)});
        return true;
    }
    void remove(int index) {
        if (index < 0 || size_t(index) >= entries.size()) return;
        QFontDatabase::removeApplicationFont(entries[size_t(index)].id);
        entries.erase(entries.begin() + index);
    }
    void remove(const QString &path) {
        for (int i = count() - 1; i >= 0; --i) if (filename(i) == path) remove(i);
    }
    void clear() { while (!entries.empty()) remove(count() - 1); }
    int count() const { return int(entries.size()); }
    QString family(int index) const { return valid(index) ? entries[size_t(index)].family : QString(); }
    QString filename(int index) const { return valid(index) ? entries[size_t(index)].path : QString(); }

private:
    struct Entry { int id; QString family, path; std::unique_ptr<QTemporaryFile> file; };
    bool valid(int i) const { return i >= 0 && size_t(i) < entries.size(); }
    std::vector<Entry> entries;
};

} // namespace HiasmGraphics
