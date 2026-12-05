#pragma once

#include "window_runtime.h"

#include <QDataStream>
#include <QFile>
#include <QPainterPath>
#include <QSaveFile>
#include <QTransform>
#include <climits>
#include <cmath>
#include <optional>

namespace HiasmRegions {

inline constexpr quint32 headerSize = 32;
inline constexpr quint32 rectSize = 16;
inline constexpr quint32 maxFileSize = 32 * 1024 * 1024;

inline int option(const QWidget &form, const char *name, int fallback) {
    const auto value = form.property(name);
    return value.isValid() ? value.toInt() : fallback;
}

inline QByteArray bytes(const QByteArray &value) { return value; }
template<class T> QByteArray bytes(const T &) { return {}; }

inline QPoint unpack(qint64 packed) {
    const auto bits = quint32(packed);
    return {qint16(bits & 65535u), qint16(bits >> 16)};
}

inline QRect coordinates(QPoint first, QPoint second, bool offset = false) {
    if (offset) second += first;
    return {qMin(first.x(), second.x()), qMin(first.y(), second.y()),
            qAbs(second.x() - first.x()), qAbs(second.y() - first.y())};
}

inline QRegion rounded(const QRect &rect, int width, int height) {
    if (rect.isEmpty() || width <= 0 || height <= 0) return QRegion(rect);
    QPainterPath path;
    path.addRoundedRect(QRectF(rect), width / 2.0, height / 2.0);
    return QRegion(path.toFillPolygon().toPolygon());
}

inline QRegion combine(const QRegion &first, const QRegion &second, int mode) {
    switch (mode) {
    case 0: return first.intersected(second);
    case 1: return first.united(second);
    case 2: return first.xored(second);
    case 3: return first.subtracted(second);
    case 4: return first;
    }
    return {};
}

inline int resultIndex(const QRegion &region) {
    return region.isEmpty() ? 1 : region.rectCount() == 1 ? 2 : 3;
}

inline QPoint anchor(const QRegion &region, int mode) {
    const auto bounds = region.boundingRect();
    int x = bounds.x(), y = bounds.y();
    if (mode == 0) return {x + bounds.width() / 2, y + bounds.height() / 2};
    if (mode == 2 || mode == 3) x += bounds.width();
    if (mode == 3 || mode == 4) y += bounds.height();
    return {x, y};
}

inline QRegion transform(const QRegion &region, const QTransform &matrix, int mode) {
    if (!std::isfinite(matrix.m11()) || !std::isfinite(matrix.m12()) || !std::isfinite(matrix.m21()) ||
        !std::isfinite(matrix.m22()) || !std::isfinite(matrix.dx()) || !std::isfinite(matrix.dy())) return {};
    const auto origin = anchor(region, mode);
    const auto result = matrix.mapRect(QRectF(region.boundingRect().translated(-origin)));
    constexpr int bound = 1 << 20;
    if (result.left() < -bound || result.top() < -bound || result.right() > bound || result.bottom() > bound)
        return {};
    return matrix.map(region.translated(-origin)).translated(origin);
}

inline QRegion transform(const QRegion &region, int type, qreal x, qreal y, int mode) {
    if (type >= 2 && type <= 4) {
        return transform(region, QTransform::fromScale(type == 3 ? 1 : -1, type == 2 ? 1 : -1), 0);
    }
    if (type == 1) return transform(region, QTransform(x, 1, 1, y, 0, 0), mode);
    return transform(region, QTransform::fromScale(x, y), mode);
}

// Binary format shared with GetRegionData and the Delphi region file elements.
inline QByteArray encode(const QRegion &region) {
    if (region.rectCount() > (maxFileSize - headerSize) / rectSize) return {};
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    const auto writeRect = [&](const QRect &rect) {
        out << qint32(rect.x()) << qint32(rect.y()) << qint32(rect.x() + rect.width()) << qint32(rect.y() + rect.height());
    };
    const auto count = quint32(region.rectCount());
    out << headerSize << quint32(1) << count << count * rectSize;
    writeRect(region.boundingRect());
    for (const auto &rect : region) writeRect(rect);
    return bytes;
}

inline std::optional<QRegion> decode(const QByteArray &bytes) {
    if (bytes.size() < headerSize || bytes.size() > maxFileSize) return std::nullopt;
    QDataStream in(bytes);
    in.setByteOrder(QDataStream::LittleEndian);
    quint32 header, type, count, size;
    in >> header >> type >> count >> size;
    if (header != headerSize || type != 1 || count > (maxFileSize - headerSize) / rectSize ||
        (size && size != count * rectSize) || bytes.size() != header + count * rectSize) return std::nullopt;
    in.skipRawData(rectSize);
    QList<QRect> rects;
    rects.reserve(count);
    for (quint32 i = 0; i < count; ++i) {
        qint32 left, top, right, bottom;
        in >> left >> top >> right >> bottom;
        const qint64 width = qint64(right) - left, height = qint64(bottom) - top;
        if (width <= 0 || height <= 0 || width > INT_MAX || height > INT_MAX) return std::nullopt;
        const QRect rect(left, top, int(width), int(height));
        if (!rects.isEmpty()) {
            const auto &last = rects.constLast();
            if (rect.top() < last.top() || (rect.top() == last.top() &&
                (rect.bottom() != last.bottom() || rect.left() <= last.right())) ||
                (rect.top() > last.top() && rect.top() <= last.bottom())) return std::nullopt;
        }
        rects.append(rect);
    }
    QRegion result;
    result.setRects(rects.constData(), rects.size());
    return result;
}

inline std::optional<QRegion> load(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxFileSize) return std::nullopt;
    return decode(file.readAll());
}

inline bool save(const QString &path, const QRegion &region) {
    const auto data = encode(region);
    QSaveFile file(path);
    return !data.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

inline QRegion region(const QRegion &value) { return value; }

inline QRegion region(qint64 value) {
#ifdef Q_OS_WIN
    const auto handle = reinterpret_cast<HRGN>(quintptr(value));
    const auto size = GetRegionData(handle, 0, nullptr);
    if (size < headerSize || size > maxFileSize) return {};
    QByteArray bytes(size, Qt::Uninitialized);
    if (GetRegionData(handle, size, reinterpret_cast<RGNDATA *>(bytes.data())) != size) return {};
    return decode(bytes).value_or(QRegion());
#else
    Q_UNUSED(value);
    return {};
#endif
}

inline QRegion region(const QString &value) { return region(value.toLongLong()); }
inline QRegion region(const char *value) { return region(QString::fromUtf8(value)); }

inline void apply(qint64 window, const QRegion &mask, bool redraw, bool reset = false) {
    if (!window) return;
    if (auto *w = HiasmWindows::widget(window)) {
        if (reset) w->clearMask();
        else w->setMask(mask.isEmpty() ? QRegion(-1, -1, 1, 1) : mask);
        if (redraw) w->update();
        return;
    }
#ifdef Q_OS_WIN
    if (reset) {
        SetWindowRgn(HiasmWindows::native(window), nullptr, redraw);
        return;
    }
    const auto data = encode(mask);
    if (data.isEmpty()) return;
    const auto region = ExtCreateRegion(nullptr, DWORD(data.size()), reinterpret_cast<const RGNDATA *>(data.constData()));
    if (region && !SetWindowRgn(HiasmWindows::native(window), region, redraw)) DeleteObject(region);
#endif
}

inline QRegion windowRegion(qint64 window) {
    const auto bounds = HiasmWindows::geometry(window);
    if (const auto *w = HiasmWindows::widget(window))
        return w->mask().isEmpty() ? QRegion(bounds) : w->mask().translated(w->mapToGlobal(QPoint()));
#ifdef Q_OS_WIN
    if (const auto nativeRegion = CreateRectRgn(0, 0, 0, 0)) {
        const auto result = GetWindowRgn(HiasmWindows::native(window), nativeRegion);
        const auto mask = region(qint64(reinterpret_cast<quintptr>(nativeRegion)));
        DeleteObject(nativeRegion);
        if (result != ERROR) return mask.translated(bounds.topLeft());
    }
#endif
    return QRegion(bounds);
}

}
