#pragma once

#include "string_encoding.h"
#include <QDataStream>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <type_traits>

namespace HiasmArrays {

enum class Type { String, Integer, Real };

inline qint32 signedInteger(quint32 value) {
    constexpr auto top = std::numeric_limits<qint32>::max();
    return value <= quint32(top) ? qint32(value) : qint32(qint64(value) - (qint64(1) << 32));
}

inline qint32 integer(const QVariant &value) {
    if (value.metaType().id() == QMetaType::Double || value.metaType().id() == QMetaType::Float) {
        const auto rounded = std::nearbyint(value.toDouble());
        return rounded >= -0x1p63 && rounded < 0x1p63 ? signedInteger(quint32(qint64(rounded))) : 0;
    }
    return signedInteger(quint32(value.toLongLong()));
}

inline std::optional<QVariant> parseNumber(QString text, Type type) {
    bool ok;
    if (type == Type::Integer) {
        const auto result = text.toInt(&ok);
        if (ok) return QVariant(result);
    } else {
        if (!text.contains(u'.')) text.replace(u',', u'.');
        const auto result = text.toDouble(&ok);
        if (ok) return QVariant(result);
    }
    return std::nullopt;
}

inline QVariant convert(const QVariant &value, Type type) {
    switch (type) {
    case Type::Integer: return integer(value);
    case Type::Real: return value.toDouble();
    default: return value.toString();
    }
}

class NumericArray : public QObject {
public:
    using QObject::QObject;

    void initialize(const QString &seed, Type kind, bool named) {
        type = kind;
        useName = named;
        for (const auto &row : QJsonDocument::fromJson(seed.toUtf8()).array()) {
            const auto entry = row.toArray();
            items.append({entry.at(0).toString(), parseNumber(entry.at(1).toString(), type).value_or(convert({}, type))});
        }
    }

    qsizetype size() const { return items.size(); }
    void clear() { items.clear(); }

    void sort() {
        QList<QVariant> values;
        values.reserve(items.size());
        for (const auto &entry : items) values.append(entry.value);
        std::stable_sort(values.begin(), values.end(), [](const QVariant &left, const QVariant &right) {
            const double a = left.toDouble(), b = right.toDouble();
            return std::isnan(b) ? !std::isnan(a) : a < b;
        });
        // The labels address slots, so sorting changes the values at those slots.
        for (qsizetype i = 0; i < items.size(); ++i) items[i].value = std::move(values[i]);
    }

    void load(const QString &path, bool textFormat) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return;
        const auto bytes = file.readAll();
        if (file.error() != QFileDevice::NoError) return;

        QList<Entry> loaded;
        if (textFormat) {
            for (auto line : HiasmStrings::readText(bytes).split(u'\n')) {
                if (line.endsWith(u'\r')) line.chop(1);
                if (line.trimmed().isEmpty()) continue;
                const auto separator = line.lastIndexOf(u'=');
                auto name = separator < 0 ? QString() : line.left(separator);
                const auto value = parseNumber(line.mid(separator + 1), type);
                if (!value) return;
                loaded.append({std::move(name), *value});
            }
        } else {
            const auto width = type == Type::Integer ? sizeof(qint32) : sizeof(double);
            if (size_t(bytes.size()) % width) return;
            loaded.reserve(bytes.size() / qsizetype(width));
            QDataStream stream(bytes);
            stream.setByteOrder(QDataStream::LittleEndian);
            stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
            while (!stream.atEnd()) {
                if (type == Type::Integer) {
                    qint32 value = 0;
                    stream >> value;
                    loaded.append({{}, value});
                } else {
                    double value = 0;
                    stream >> value;
                    loaded.append({{}, value});
                }
            }
            if (stream.status() != QDataStream::Ok) return;
        }
        items = std::move(loaded);
    }

    void save(const QString &path, bool textFormat) const {
        if (items.isEmpty()) return;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return;
        if (textFormat) {
            for (const auto &entry : items) {
                const auto number = type == Type::Integer ? QString::number(entry.value.toInt())
                    : QString::number(entry.value.toDouble(), 'g', std::numeric_limits<double>::max_digits10);
                const auto line = (entry.name + u'=' + number + QStringLiteral("\r\n")).toUtf8();
                if (file.write(line) != line.size()) return;
            }
        } else {
            QDataStream stream(&file);
            stream.setByteOrder(QDataStream::LittleEndian);
            stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
            for (const auto &entry : items) {
                if (type == Type::Integer) stream << entry.value.toInt();
                else stream << entry.value.toDouble();
            }
            if (stream.status() != QDataStream::Ok) return;
        }
        file.commit();
    }

    template<class View> View view() {
        const QPointer<NumericArray> self(this);
        View result{
            [self] { return self ? self->size() : qsizetype(0); },
            [self](int index) -> QVariant {
                return self && index >= 0 && index < self->size() ? self->items[index].value : QVariant();
            },
            [self](int index, const QVariantList &args) {
                if (self && index >= 0 && index < self->size() && !args.isEmpty())
                    self->items[index].value = convert(args.first(), self->type);
            },
            [self](const QVariantList &args) {
                if (self && !args.isEmpty()) self->items.append({{}, convert(args.first(), self->type)});
            },
        };
        if (useName) {
            result.find = [self](const QString &name) {
                if (!self || name.isEmpty()) return -1;
                const auto it = std::find_if(self->items.cbegin(), self->items.cend(),
                                             [&](const auto &entry) { return entry.name == name; });
                return it == self->items.cend() ? -1 : int(it - self->items.cbegin());
            };
        }
        return result;
    }

private:
    struct Entry { QString name; QVariant value; };
    QList<Entry> items;
    Type type = Type::Integer;
    bool useName = false;
};

struct CharArray : QObject {
    using QObject::QObject;
    QStringList characters;

    void append(const QString &text) {
        for (const char32_t letter : text.toUcs4()) characters.append(QString::fromUcs4(&letter, 1));
    }

    void load(const QString &text) {
        characters.clear();
        append(text);
    }

    template<class View> View view() {
        const QPointer<CharArray> self(this);
        return {
            [self] { return self ? self->characters.size() : qsizetype(0); },
            [self](int index) -> QVariant {
                return self && index >= 0 && index < self->characters.size() ? QVariant(self->characters[index]) : QVariant();
            },
            [self](int index, const QVariantList &args) {
                if (!self || index < 0 || index >= self->characters.size() || args.isEmpty()) return;
                const auto text = args.first().toString();
                if (text.isEmpty()) self->characters[index] = QStringLiteral(" ");
                else self->characters[index] = text.left(text.front().isHighSurrogate() && text.size() > 1 ? 2 : 1);
            },
            [self](const QVariantList &args) { if (self && !args.isEmpty()) self->append(args.first().toString()); }
        };
    }
};

struct ArrayResult : QObject {
    using QObject::QObject;
    QVariantList items;

    template<class View> View view() {
        const QPointer<ArrayResult> self(this);
        return {
            [self] { return self ? self->items.size() : qsizetype(0); },
            [self](int index) -> QVariant { return self && index >= 0 ? self->items.value(index) : QVariant(); }
        };
    }
};

struct EntryCount {
    QVariant value;
    qsizetype count;
};

template<class T> QList<EntryCount> frequencies(const QVariantList &input) {
    QHash<T, qsizetype> indices;
    QList<EntryCount> result;
    for (const auto &item : input) {
        const auto value = item.value<T>();
        if constexpr (std::is_floating_point_v<T>) {
            if (std::isnan(value)) { result.append({item, 1}); continue; }
        }
        const auto existing = indices.constFind(value);
        if (existing != indices.cend()) {
            ++result[*existing].count;
        } else {
            indices.insert(value, result.size());
            result.append({item, 1});
        }
    }
    return result;
}

inline QVariantList converted(QVariantList items, Type type) {
    for (auto &item : items) item = convert(item, type);
    return items;
}

inline QList<EntryCount> frequencies(const QVariantList &input, Type type) {
    switch (type) {
    case Type::Integer: return frequencies<qint32>(input);
    case Type::Real: return frequencies<double>(input);
    default: return frequencies<QString>(input);
    }
}

inline void sort(QVariantList &values, Type type, Qt::CaseSensitivity sensitivity) {
    std::stable_sort(values.begin(), values.end(), [&](const QVariant &left, const QVariant &right) {
        if (type == Type::String) return QString::compare(left.toString(), right.toString(), sensitivity) < 0;
        const double a = left.toDouble(), b = right.toDouble();
        return std::isnan(b) ? !std::isnan(a) : a < b;
    });
}

inline bool matches(const QVariant &item, const QVariant &needle, Type type, bool partial, Qt::CaseSensitivity sensitivity) {
    if (type == Type::Integer) return integer(item) == integer(needle);
    if (type == Type::Real) return item.toDouble() == needle.toDouble();
    return partial ? item.toString().contains(needle.toString(), sensitivity)
                   : QString::compare(item.toString(), needle.toString(), sensitivity) == 0;
}

inline QVariant sum(const QVariantList &items, Type type, const QString &delimiter) {
    if (type == Type::Integer) {
        quint32 value = 0;
        for (const auto &item : items) value += quint32(item.toInt());
        return signedInteger(value);
    }
    if (type == Type::Real) {
        double value = 0;
        for (const auto &item : items) value += item.toDouble();
        return value;
    }
    QStringList pieces;
    pieces.reserve(items.size());
    for (const auto &item : items) pieces.append(item.toString());
    return pieces.join(delimiter);
}

inline QVariant statistics(const QVariantList &items, int mode, double percentile) {
    QList<double> values;
    values.reserve(items.size());
    for (const auto &item : items) {
        const auto value = item.toDouble();
        if (!std::isfinite(value)) return {};
        values.append(value);
    }
    const qsizetype count = values.size();
    if (!count) return {};
    if (mode == 6 || mode == 7) {
        const double p = mode == 6 ? 0.5 : percentile;
        if (count < 2 || !(p >= 0 && p <= 1)) return 0.0;
        std::sort(values.begin(), values.end());
        const double position = p * (count - 1);
        const auto lower = qsizetype(position);
        const auto upper = qMin(lower + 1, count - 1);
        const auto fraction = position - lower;
        return values[lower] * (1 - fraction) + values[upper] * fraction;
    }

    const long double mean = std::accumulate(values.cbegin(), values.cend(), 0.0L) / count;
    if (mode == 0) return double(mean);
    long double absolute = 0, squares = 0, residuals = 0;
    for (const auto value : values) {
        const long double delta = value - mean;
        absolute += std::abs(delta);
        squares += delta * delta;
        residuals += delta;
    }
    if (mode == 5) return double(absolute / count);
    const long double variance = count > 1 ? std::max(0.0L, (squares - residuals * residuals / count) / (count - 1)) : 0.0L;
    const auto deviation = std::sqrt(variance);
    if (mode == 1) return double(variance);
    if (mode == 4) return double(deviation);
    if (deviation == 0) return 0.0;

    long double moment = 0;
    for (const auto value : values) {
        const auto scaled = (value - mean) / deviation;
        const auto square = scaled * scaled;
        moment += mode == 2 ? square * scaled : square * square;
    }
    return double(moment / count - (mode == 3 ? 3 : 0));
}

}
