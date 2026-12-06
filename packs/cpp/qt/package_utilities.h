#pragma once

#include "legacy_formula.h"

#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QPointer>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStorageInfo>
#include <QSysInfo>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QtEndian>
#include <algorithm>
#include <limits>
#include <memory>
#include <numeric>
#include <type_traits>

namespace HiasmPackage {

struct Position : QObject {
    using QObject::QObject;
    QString source, needle;
    qsizetype next = 0, found = 0;
    void reset() { source.clear(); needle.clear(); next = found = 0; }
    qsizetype search(const QString &text, const QString &target, qsizetype start, bool iterate) {
        if (!iterate || source != text || needle != target || next == 0) next = start <= 1 ? 0 : start - 1;
        source = text;
        needle = target;
        const auto index = target.isEmpty() ? -1 : source.indexOf(target, next);
        found = index + 1;
        next = found;
        return found;
    }
};

struct Regex : QObject {
    using QObject::QObject;
    QRegularExpression expression;
    QRegularExpressionMatchIterator iterator;
    QRegularExpressionMatch match;

    void open(const QString &source, const QString &pattern, QRegularExpression::PatternOptions options) {
        expression = QRegularExpression(pattern, options);
        iterator = expression.globalMatch(source);
        match = {};
    }
    bool next() {
        if (!iterator.hasNext()) { match = {}; return false; }
        match = iterator.next();
        return true;
    }
    QVariantList captures(int index) const {
        return {match.captured(index), qMax(qsizetype(0), match.capturedStart(index) + 1), match.capturedLength(index)};
    }
    template<class Array> Array array() {
        QPointer<Regex> self(this);
        return {
            [self] { return self && self->match.hasMatch() ? qsizetype(self->match.lastCapturedIndex()) : qsizetype(0); },
            [self](int index) -> QVariant { return self ? QVariant(self->captures(index + 1)) : QVariant(); },
            {}, {}
        };
    }
};

inline QString regexReplace(const QString &source, const QString &pattern, const QString &replacement) {
    const QRegularExpression expression(pattern, QRegularExpression::UseUnicodePropertiesOption);
    if (!expression.isValid()) return source;
    static const QRegularExpression reference(QStringLiteral(R"(\$(\d+|\$))"));
    QString result;
    qsizetype last = 0;
    auto matches = expression.globalMatch(source);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += QStringView(source).mid(last, match.capturedStart() - last);
        qsizetype at = 0;
        auto refs = reference.globalMatch(replacement);
        while (refs.hasNext()) {
            const auto part = refs.next();
            result += QStringView(replacement).mid(at, part.capturedStart() - at);
            const auto index = part.captured(1);
            result += index == QStringLiteral("$") ? index : match.captured(index.toInt());
            at = part.capturedEnd();
        }
        result += QStringView(replacement).mid(at);
        last = match.capturedEnd();
    }
    return result + QStringView(source).mid(last);
}

inline QList<QVariantList> findBlocks(const QString &text, QString tags) {
    QList<QVariantList> output;
    static const QRegularExpression comments(QStringLiteral(R"(\{\*\*c.*?c\*\*\})"),
                                             QRegularExpression::DotMatchesEverythingOption);
    tags.remove(comments);
    tags.remove(u'\r').remove(u'\n').remove(QStringLiteral("{**s}"));
    const auto trim = [](QString tag) {
        if (tag.startsWith(u'\\')) tag.removeFirst();
        else while (!tag.isEmpty() && tag.front().isSpace()) tag.removeFirst();
        if (tag.endsWith(u'\\')) tag.chop(1);
        else while (!tag.isEmpty() && tag.back().isSpace()) tag.chop(1);
        return tag;
    };
    for (const auto &block : tags.split(QStringLiteral("{**e}"), Qt::SkipEmptyParts)) {
        QList<QStringView> scopes{QStringView(text)};
        for (const auto &part : block.split(QStringLiteral("{**n}"))) {
            const auto exclude = part.indexOf(QStringLiteral("{**x}"));
            const auto split = exclude >= 0 ? exclude : part.indexOf(QStringLiteral("{**i}"));
            const auto start = split < 0 ? QString() : trim(part.left(split));
            const auto end = split < 0 ? QString() : trim(part.mid(split + 5));
            QList<QStringView> found;
            if (!start.isEmpty() && !end.isEmpty()) {
                for (const auto &source : scopes) {
                    for (qsizetype offset = 0;;) {
                        const auto left = source.indexOf(start, offset);
                        if (left < 0) break;
                        const auto right = source.indexOf(end, left + start.size());
                        if (right < 0) break;
                        offset = right + end.size();
                        const auto begin = exclude >= 0 ? left + start.size() : left;
                        const auto finish = exclude >= 0 ? right : offset;
                        found.append(source.mid(begin, finish - begin));
                    }
                }
            }
            scopes = std::move(found);
            if (scopes.isEmpty()) break;
        }
        QVariantList matches;
        matches.reserve(scopes.size());
        for (const auto &scope : scopes) matches.append(scope.toString());
        output.append(std::move(matches));
    }
    return output;
}

struct Matrix : QObject {
    using QObject::QObject;
    int rows = 0, columns = 0;
    QVariant initial;
    QList<QVariant> cells;

    void resize(int cols, int count) {
        if (cols < 0 || count < 0 || qint64(cols) * count > 4 * 1024 * 1024) return;
        QList<QVariant> updated(qsizetype(cols) * count, initial);
        for (int y = 0; y < qMin(rows, count); ++y)
            for (int x = 0; x < qMin(columns, cols); ++x)
                updated[y * cols + x] = cells[y * columns + x];
        columns = cols;
        rows = count;
        cells = std::move(updated);
    }
    void clear() { std::fill(cells.begin(), cells.end(), initial); }

    template<class View> View view() {
        QPointer<Matrix> self(this);
        return {
            [self] { return self ? self->columns : 0; }, [self] { return self ? self->rows : 0; },
            [self](int x, int y) -> QVariant {
                if (!self || x < 0 || y < 0 || x >= self->columns || y >= self->rows) return {};
                return self->cells[y * self->columns + x];
            },
            [self](int x, int y, const QVariant &value) {
                if (!self || x < 0 || y < 0 || x >= self->columns || y >= self->rows) return;
                auto converted = value;
                if (converted.convert(self->initial.metaType())) self->cells[y * self->columns + x] = converted;
            },
            [self](int width, int height) { if (self) self->resize(width, height); },
            [self] { if (self) self->clear(); }
        };
    }
};

struct Random : QObject {
    using QObject::QObject;
    static inline quint32 words[]{0x12345678, 0x36243606, 0x52128862, 0x88675123};
    QVariant result;
    double min = 0, max = 100;
    bool xorshift = false;

    double uniform() const {
        if (!xorshift) {
            words[0] = words[0] * 0x08088405u + 1;
            return std::ldexp(double(words[0]), -32);
        }
        const auto first = words[0] ^ (words[0] << 11);
        const auto last = words[3] ^ (words[3] >> 19) ^ first ^ (first >> 8);
        std::rotate(words, words + 1, words + 4);
        words[3] = last;
        return std::ldexp(double(last), -32);
    }

    QVariant seed() const {
        if (!xorshift) return qint32(words[0]);
        QString text;
        for (int i = 3; i >= 0; --i) text += QStringLiteral("%1").arg(words[i], 8, 16, u'0');
        return text.toUpper();
    }

    void reseed(const QVariant &value) const {
        if (!xorshift) {
            words[0] = quint32(value.toLongLong());
            return;
        }
        const auto text = value.toString();
        quint32 parsed[4];
        if (text.size() != 32) return;
        for (int i = 0; i < 4; ++i) {
            bool valid;
            parsed[3 - i] = text.mid(i * 8, 8).toUInt(&valid, 16);
            if (!valid) return;
        }
        if (parsed[0] || parsed[1] || parsed[2] || parsed[3]) std::copy(parsed, parsed + 4, words);
    }

    QVariant next(double lower, double upper, int mode) {
        if (!std::isfinite(lower) || !std::isfinite(upper) || !std::isfinite(upper - lower)) return {};
        if (lower > upper) std::swap(lower, upper);
        if (mode == 2) {
            constexpr double pi = 3.14159265358979323846;
            const auto angle = pi * uniform();
            const auto radius = std::sqrt(-std::log1p(-uniform()) / 2);
            return result = std::cos(angle) * radius *
                (upper - lower) + (lower / 2 + upper / 2);
        }
        if (mode == 1) return result = lower + (upper - lower) * uniform();
        if (lower < std::numeric_limits<qint32>::min() || upper > std::numeric_limits<qint32>::max()) return {};
        return result = qint32(std::clamp(std::nearbyint(uniform() * (upper - lower + 1) + lower - 0.5),
                                          double(std::numeric_limits<qint32>::min()),
                                          double(std::numeric_limits<qint32>::max())));
    }

    QList<qint32> permutation(double lower, double upper) const {
        if (!std::isfinite(lower) || !std::isfinite(upper) ||
            lower < std::numeric_limits<qint32>::min() || upper > std::numeric_limits<qint32>::max() || lower > upper) return {};
        const auto begin = qint64(std::nearbyint(lower));
        const auto count = qint64(std::nearbyint(upper)) - begin + 1;
        if (count > 1024 * 1024) return {};
        QList<qint32> values(count);
        std::iota(values.begin(), values.end(), begin);
        for (qsizetype i = 0; i < count; ++i) {
            const auto next = i + qsizetype(uniform() * (count - i));
            std::swap(values[i], values[next]);
        }
        return values;
    }
};

using Stream = std::shared_ptr<QIODevice>;
inline QByteArray bytes(const QByteArray &value) { return value; }
inline QByteArray bytes(const QString &value) { return value.toUtf8(); }
inline QByteArray bytes(const char *value) { return QByteArray(value); }
inline QByteArray bytes(const Stream &value) {
    if (!value || !value->isReadable()) return {};
    const auto saved = value->pos();
    const auto buffer = value->readAll();
    if (!value->isSequential()) value->seek(saved);
    return buffer;
}
inline QByteArray bytes(const QVariant &value) {
    if (value.metaType() == QMetaType::fromType<Stream>()) return bytes(value.value<Stream>());
    return value.toByteArray();
}
template<class T> QByteArray bytes(const T &value) { return QVariant::fromValue(value).toByteArray(); }

struct Storage : QObject {
    using QObject::QObject;
    Stream device;
    bool open(const QString &file, int mode) {
        device.reset();
        auto target = std::make_shared<QFile>(file);
        const QIODevice::OpenMode modes[]{QIODevice::ReadOnly, QIODevice::WriteOnly | QIODevice::Truncate, QIODevice::ReadWrite};
        if (!target->open(modes[qBound(0, mode, 2)])) return false;
        device = std::move(target);
        return true;
    }
    void assign(const QByteArray &data) {
        auto target = std::make_shared<QBuffer>();
        target->setData(data);
        target->open(QIODevice::ReadWrite);
        device = std::move(target);
    }
};

inline bool writeFile(const QString &path, const QByteArray &data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

inline qint64 copyStream(const Stream &target, const QByteArray &input, qint64 count) {
    if (!target || !target->isWritable()) return 0;
    const auto size = count > 0 ? qMin(count, qint64(input.size())) : qint64(input.size());
    return qMax(qint64(0), target->write(input.constData(), size));
}
template<class T> qint64 copyStream(const Stream &target, const T &input, qint64 count) {
    if constexpr (std::is_same_v<T, Stream>) {
        if (!input || input == target || !input->isReadable()) return 0;
        if (count > 0) return copyStream(target, input->read(count), count);
    }
    return copyStream(target, bytes(input), count);
}

template<class Array> void putClipboardItems(const Array &files, bool cut) {
    auto *mime = new QMimeData;
    QList<QUrl> urls;
    for (qsizetype i = 0; i < qsizetype(files.size()); ++i) {
        const auto name = QVariant::fromValue(files[i]).toString();
        if (!name.isEmpty()) urls.append(QUrl::fromLocalFile(QFileInfo(name).absoluteFilePath()));
    }
    mime->setUrls(urls);
    QByteArray gnome = cut ? "cut" : "copy";
    for (const auto &url : urls) gnome += '\n' + url.toEncoded();
    mime->setData("x-special/gnome-copied-files", gnome);
#ifdef Q_OS_WIN
    QByteArray action(4, '\0');
    qToLittleEndian<quint32>(cut ? 2 : 1, action.data());
    mime->setData("application/x-qt-windows-mime;value=\"Preferred DropEffect\"", action);
#endif
    QGuiApplication::clipboard()->setMimeData(mime);
}

inline int clipboardDropType() {
    const auto *mime = QGuiApplication::clipboard()->mimeData();
    if (!mime) return 0;
#ifdef Q_OS_WIN
    const auto action = mime->data("application/x-qt-windows-mime;value=\"Preferred DropEffect\"");
    if (action.size() >= 4) return (qFromLittleEndian<quint32>(action.constData()) & 2) != 0;
#endif
    return mime->data("x-special/gnome-copied-files").startsWith("cut");
}

inline QString expandEnvironment(const QString &source) {
    static const QRegularExpression names(QStringLiteral("%([^%]+)%"));
    QString result;
    qsizetype position = 0;
    auto matches = names.globalMatch(source);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += QStringView(source).mid(position, match.capturedStart() - position);
        result += qEnvironmentVariable(match.captured(1).toLocal8Bit().constData(), match.captured());
        position = match.capturedEnd();
    }
    return result + QStringView(source).mid(position);
}

}
