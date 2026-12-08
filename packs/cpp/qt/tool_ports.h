#pragma once

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLineF>
#include <QObject>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace HiasmTools {

inline QVariant take(QVariantList &values, const QVariant &fallback = {}) {
    if (values.isEmpty()) return fallback;
    const auto value = values.takeFirst();
    return value.isValid() ? value : fallback;
}

inline bool isInteger(const QVariant &value) {
    switch (value.metaType().id()) {
    case QMetaType::Bool: case QMetaType::Int: case QMetaType::UInt:
    case QMetaType::Long: case QMetaType::ULong: case QMetaType::LongLong: case QMetaType::ULongLong:
    case QMetaType::Short: case QMetaType::UShort: case QMetaType::Char: case QMetaType::UChar:
        return true;
    default:
        return false;
    }
}

inline qint32 signedBits(quint32 value) {
    const auto max = quint32(std::numeric_limits<qint32>::max());
    return value <= max ? qint32(value) : qint32(qint64(value) - (qint64(1) << 32));
}

inline qint32 integer(const QVariant &value) {
    if (value.metaType().id() == QMetaType::Double || value.metaType().id() == QMetaType::Float) {
        const double rounded = std::nearbyint(value.toDouble());
        return rounded >= -0x1p63 && rounded < 0x1p63 ? signedBits(quint32(qint64(rounded))) : 0;
    }
    return signedBits(quint32(value.toLongLong()));
}

inline bool sameSample(const QVariant &a, const QVariant &b) {
    if (isInteger(a) && isInteger(b)) return a.toLongLong() == b.toLongLong();
    return a.metaType() == b.metaType() && a == b;
}

inline QVariant delta(const QVariant &previous, const QVariant &current) {
    if (isInteger(previous)) return signedBits(quint32(integer(current)) - quint32(integer(previous)));
    if (previous.metaType().id() == QMetaType::Double || previous.metaType().id() == QMetaType::Float)
        return current.toDouble() - previous.toDouble();
    return {};
}

struct Queue : QObject {
    using QObject::QObject;
    QVariantList values;
    qsizetype next = 0;

    void reset(qsizetype count, const QVariant &initial) {
        values.fill(initial, qBound(qsizetype(0), count, qsizetype(65536)));
        next = 0;
    }

    QVariant push(const QVariant &sample) {
        if (values.isEmpty()) return {};
        const auto oldest = values[next];
        values[next] = sample;
        next = (next + 1) % values.size();
        return oldest;
    }

    QVariant at(qsizetype index) const {
        return index >= 0 && index < values.size() ? values[(next + values.size() - 1 - index) % values.size()] : QVariant();
    }
};

struct Timer : QObject {
    using QObject::QObject;
    QElapsedTimer clock;
    qint64 elapsed(bool microseconds) const {
        return clock.isValid() ? clock.nsecsElapsed() / (microseconds ? 1000 : 1000000) : 0;
    }
};

inline bool keyMask(int input, int key, int shift, int ctrl, int alt) {
#ifdef Q_OS_WIN
    const auto pressed = [](Qt::KeyboardModifier, int code) { return GetKeyState(code) < 0; };
#else
    const auto modifiers = QGuiApplication::queryKeyboardModifiers();
    const auto pressed = [modifiers](Qt::KeyboardModifier modifier, int) { return modifiers.testFlag(modifier); };
#endif
    const auto matches = [](int mode, bool down) { return mode == 0 || down == (mode == 1); };
    return quint8(input) == quint8(key) &&
        matches(shift, pressed(Qt::ShiftModifier, 0x10)) && matches(ctrl, pressed(Qt::ControlModifier, 0x11)) &&
        matches(alt, pressed(Qt::AltModifier, 0x12));
}

inline qint32 packedPoint(int x, int y) {
    return signedBits((quint32(quint16(y)) << 16) | quint16(x));
}

inline QPoint unpackPoint(const QVariant &value) {
    if (value.metaType() == QMetaType::fromType<QPoint>()) return value.toPoint();
    const auto bits = quint32(value.toLongLong());
    return {qint16(bits & 65535), qint16(bits >> 16)};
}

inline bool pointInRect(QPoint point, QPoint first, QPoint last, bool offset) {
    const qint64 right = last.x() + (offset ? qint64(first.x()) : 0);
    const qint64 bottom = last.y() + (offset ? qint64(first.y()) : 0);
    return point.x() >= first.x() && point.x() <= right && point.y() >= first.y() && point.y() <= bottom;
}

inline QStringList lines(QString text) {
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    return text.split(u'\n');
}

inline int rectangleIndex(QPoint point, const QString &parameters, const QString &delimiter, bool offset) {
    if (delimiter.isEmpty()) return -1;
    const auto rows = lines(parameters);
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto parts = rows[i].split(delimiter.front());
        if (parts.size() != 4) continue;
        int numbers[4]{};
        bool valid = true;
        for (int j = 0; j < 4; ++j) {
            bool ok = false;
            numbers[j] = parts[j].trimmed().toInt(&ok);
            valid &= ok;
        }
        if (valid && pointInRect(point, {numbers[0], numbers[1]}, {numbers[2], numbers[3]}, offset)) return int(i);
    }
    return -1;
}

inline std::optional<QPointF> intersect(QLineF a, QLineF b) {
    QPointF result;
    if (a.intersects(b, &result) == QLineF::BoundedIntersection) return result;
    const auto touches = [](QPointF p, QLineF line) {
        const auto q = p - line.p1(), d = line.p2() - line.p1();
        return qFuzzyIsNull(q.x() * d.y() - q.y() * d.x()) &&
            p.x() >= qMin(line.x1(), line.x2()) && p.x() <= qMax(line.x1(), line.x2()) &&
            p.y() >= qMin(line.y1(), line.y2()) && p.y() <= qMax(line.y1(), line.y2());
    };
    for (const auto p : {a.p1(), a.p2()}) if (touches(p, b)) return p;
    for (const auto p : {b.p1(), b.p2()}) if (touches(p, a)) return p;
    return std::nullopt;
}

inline QStringList parameters(const QString &row, const QString &delimiter) {
    if (!delimiter.isEmpty()) return row.split(delimiter.front());
    QStringList result;
    for (const char32_t letter : row.toUcs4()) result.append(QString::fromUcs4(&letter, 1));
    return result;
}

}
