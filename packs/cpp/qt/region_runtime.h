#pragma once

#include "graphics_raster.h"
#include "window_runtime.h"

#include <QDataStream>
#include <QFile>
#include <QFontMetrics>
#include <QPainterPath>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTransform>
#include <climits>
#include <cmath>
#include <memory>
#include <optional>
#include <type_traits>

namespace HiasmRegions {
using ArrayEntry = std::shared_ptr<const QRegion>;
}

Q_DECLARE_METATYPE(HiasmRegions::ArrayEntry)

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
template<class T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
QRegion region(T value) { return region(qint64(value)); }

inline QRegion region(const QVariant &value) {
    if (value.metaType() == QMetaType::fromType<QRegion>()) return value.value<QRegion>();
    if (const auto entry = value.value<ArrayEntry>()) return *entry;
    return region(value.toLongLong());
}

inline QRegion outline(const QImage &bitmap, QColor key) {
    if (bitmap.isNull()) return {};
    const auto source = bitmap.convertToFormat(QImage::Format_ARGB32);
    QList<QRect> runs;
    for (int y = 0; y < source.height(); ++y) {
        const auto *pixels = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        int left = -1;
        for (int x = 0; x < source.width(); ++x) {
            const auto pixel = pixels[x];
            const bool inside = qAlpha(pixel) && (pixel | 0xff000000u) != key.rgb();
            if (inside && left < 0) left = x;
            if (!inside && left >= 0) {
                runs.append(QRect(left, y, x - left, 1));
                left = -1;
            }
        }
        if (left >= 0) runs.append(QRect(left, y, source.width() - left, 1));
    }
    QRegion result;
    result.setRects(QSpan<const QRect>(runs.constData(), runs.size()));
    return result;
}

struct PictureRegion : QObject {
    using QObject::QObject;
    QImage bitmap;
    QColor transparent = Qt::white;
};

inline QFont regionFont(const QVariant &value, const QString &fallback) {
    if (value.metaType() == QMetaType::fromType<QFont>()) return value.value<QFont>();
    return HiasmGraphics::font(value.isValid() ? value.toString() : fallback);
}

inline QRegion text(const QString &value, const QFont &font, QPoint origin, bool stencil) {
    if (value.isEmpty()) return {};
    const QFontMetrics metrics(font);
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    path.addText(origin + QPoint(0, metrics.ascent()), font, value);
    QRegion glyphs(path.toFillPolygon().toPolygon(), path.fillRule());
    if (!stencil) return glyphs;
    return QRegion(QRect(origin, QSize(metrics.horizontalAdvance(value), metrics.height()))).subtracted(glyphs);
}

inline QRegion script(const QString &source) {
    static const QRegularExpression command(QStringLiteral(R"(^\s*(rect|ellipse|round|poly)\s*\(([^()]*)\)\s*$)"),
                                              QRegularExpression::CaseInsensitiveOption);
    QRegion result;
    for (const auto &line : QStringView(source).split(u'\n')) {
        const auto match = command.matchView(line);
        if (!match.hasMatch()) continue;
        const auto name = match.capturedView(1);
        const auto arguments = match.capturedView(2).split(u',');
        const auto is = [&](QLatin1StringView type) { return name.compare(type, Qt::CaseInsensitive) == 0; };
        if (is(QLatin1StringView("poly")) ? arguments.size() < 6 || arguments.size() % 2
            : arguments.size() != (is(QLatin1StringView("round")) ? 6 : 4)) continue;
        QPolygon points;
        for (qsizetype i = 0; i < arguments.size(); i += 2) {
            bool xOk = false, yOk = false;
            const int x = arguments[i].trimmed().toInt(&xOk), y = arguments[i + 1].trimmed().toInt(&yOk);
            constexpr int limit = 1 << 20;
            if (!xOk || !yOk || x < -limit || x > limit || y < -limit || y > limit) break;
            points.append({x, y});
        }
        if (points.size() * 2 != arguments.size()) continue;
        if (is(QLatin1StringView("poly"))) result += QRegion(points, Qt::WindingFill);
        else {
            const auto bounds = coordinates(points[0], points[1]);
            if (is(QLatin1StringView("round"))) result += rounded(bounds, points[2].x(), points[2].y());
            else result += QRegion(bounds, is(QLatin1StringView("ellipse")) ? QRegion::Ellipse : QRegion::Rectangle);
        }
    }
    return result;
}

inline QRegion controls(QWidget *widget, bool onlyVisible, bool applyNow) {
    if (!widget) return {};
    QRegion result;
    for (const auto *child : widget->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
        if (child->isWindow() || child->property("hiasmRegionOverlay").toBool() ||
            (onlyVisible && !child->isVisibleTo(widget))) continue;
        const auto mask = child->mask();
        result += mask.isEmpty() ? QRegion(child->geometry()) : mask.translated(child->pos());
    }
    if (applyNow)
        widget->setMask(result.isEmpty() ? QRegion(-1, -1, 1, 1) : result);
    return result;
}

struct RegionArray : QObject {
    using QObject::QObject;
    QList<ArrayEntry> entries;

    void append(const QRegion &shape) { entries.append(std::make_shared<const QRegion>(shape)); }

    bool load(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > maxFileSize) return false;
        QDataStream reader(&file);
        reader.setByteOrder(QDataStream::LittleEndian);
        QList<ArrayEntry> loaded;
        while (!reader.atEnd()) {
            quint32 size = 0;
            reader >> size;
            if (size < headerSize || size > file.size() - file.pos()) return false;
            const auto item = decode(file.read(size));
            if (!item) return false;
            loaded.append(std::make_shared<const QRegion>(*item));
        }
        entries.swap(loaded);
        return true;
    }

    bool save(const QString &path) const {
        if (entries.isEmpty()) return false;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return false;
        QDataStream writer(&file);
        writer.setByteOrder(QDataStream::LittleEndian);
        for (const auto &item : entries) {
            const auto data = encode(*item);
            if (data.isEmpty() || file.pos() + 4 + data.size() > maxFileSize) return false;
            writer << quint32(data.size());
            if (writer.writeRawData(data.constData(), data.size()) != data.size()) return false;
        }
        return writer.status() == QDataStream::Ok && file.commit();
    }
};

template<class View> View arrayView(RegionArray *array) {
    const QPointer<RegionArray> target(array);
    return {
        [target] { return target ? target->entries.size() : qsizetype(0); },
        [target](int index) {
            return target ? QVariant::fromValue(target->entries.value(index)) : QVariant();
        },
        [target](int index, const QVariantList &args) {
            if (target && index >= 0 && index < target->entries.size() && !args.isEmpty())
                target->entries[index] = std::make_shared<const QRegion>(region(args.first()));
        },
        [target](const QVariantList &args) {
            if (target && !args.isEmpty()) target->append(region(args.first()));
        }
    };
}

struct Collision : QObject {
    using QObject::QObject;
    QRegion intersection;
    int count = 0;

    template<class Array> QVariantList match(const QRegion &shape, const QVariant &skip,
                                             const Array &array, bool first) {
        QVariantList indexes;
        intersection = {};
        const auto exclude = skip.value<ArrayEntry>();
        for (qsizetype index = 0; index < array.size(); ++index) {
            const QVariant item = QVariant::fromValue(array[index]);
            if (exclude && item.value<ArrayEntry>() == exclude) continue;
            const auto overlap = shape.intersected(region(item));
            if (overlap.isEmpty()) continue;
            intersection = overlap;
            indexes.append(int(index));
            if (first) break;
        }
        count = indexes.size();
        return indexes;
    }
};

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
