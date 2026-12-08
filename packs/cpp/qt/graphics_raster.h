#pragma once

#include "graphics_path.h"

#include "widget_theme_colors.h"
#include <QBuffer>
#include <QFileInfo>
#include <QFontMetrics>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTransform>
#include <QVariant>
#include <cmath>
#include <functional>
#include <limits>
#include <string>

namespace HiasmGraphics {

inline QVariant value(const char *text) { return QString::fromUtf8(text); }
inline QVariant value(const std::string &text) { return QString::fromStdString(text); }
inline QVariant value(const QVariant &item) { return item; }
template<class T> QVariant value(const T &data) { return QVariant::fromValue(data); }
inline bool flag(const QVariant &item) { return item.toBool(); }

template<class T, class F> QVariant argument(const T &data, int index, const F &fallback) {
    const auto item = value(data);
    const auto result = item.metaType() == QMetaType::fromType<QVariantList>() ? item.toList().value(index)
                                                                              : index == 0 ? item : QVariant{};
    if (!result.isValid() || result.isNull() || result.metaType().id() == QMetaType::QImage ||
        result.metaType().id() == QMetaType::QPixmap || result.metaType() == QMetaType::fromType<PathTarget>())
        return value(fallback);
    return result;
}

inline QColor color(const QVariant &item, QColor fallback = Qt::black) {
    const auto result = HiasmColors::resolve(item.toString(), QApplication::palette());
    return result.isValid() ? result : fallback;
}

inline int bgr(QColor color) { return color.red() | (color.green() << 8) | (color.blue() << 16); }
inline QRgb pixel(QColor color) { return color.rgba(); }

inline QPoint unpack(const QVariant &item) {
    if (item.metaType() == QMetaType::fromType<QPoint>()) return item.toPoint();
    const auto number = quint32(item.toLongLong());
    return {qint16(number & 65535u), qint16(number >> 16)};
}

inline QRect coordinates(QPoint a, QPoint b, bool extent) {
    return extent ? QRect(a, QSize(qMax(0, b.x()), qMax(0, b.y()))) : QRect(a, b).normalized();
}

constexpr int imageLimit = 8192;
inline bool imageSize(QSize size) {
    return !size.isEmpty() && size.width() <= imageLimit && size.height() <= imageLimit &&
        qint64(size.width()) * size.height() <= 32 * 1024 * 1024;
}

inline QImage blank(int width, int height, QColor fill = Qt::transparent) {
    if (!imageSize({width, height})) return {};
    QImage result(width, height, QImage::Format_ARGB32);
    result.fill(fill.rgba());
    return result;
}

inline QImage read(QImageReader &reader) {
    reader.setAutoTransform(true);
    return imageSize(reader.size()) ? reader.read().convertToFormat(QImage::Format_ARGB32) : QImage();
}

inline QImage load(const QString &path) {
    if (path.isEmpty()) return {};
    QImageReader reader(path);
    return read(reader);
}

inline QImage decode(const QByteArray &bytes) {
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    return read(reader);
}

inline QByteArray encode(const QImage &image, const QByteArray &format, int quality = -1) {
    if (image.isNull()) return {};
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(quality);
    return writer.write(image) ? bytes : QByteArray();
}

inline bool write(const QImage &image, const QString &path, QByteArray format = {}, int quality = -1) {
    if (image.isNull() || path.isEmpty()) return false;
    if (format.isEmpty()) format = QFileInfo(path).suffix().toLatin1().toLower();
    if (format.isEmpty()) format = "bmp";
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    QImageWriter writer(&file, format);
    writer.setQuality(quality);
    return writer.write(image) && file.commit();
}

inline QImage picture(const QVariant &item) {
    if (item.metaType() == QMetaType::fromType<QImage>()) return item.value<QImage>();
    if (item.metaType() == QMetaType::fromType<QByteArray>()) return decode(item.toByteArray());
    if (item.metaType() == QMetaType::fromType<QVariantList>()) return picture(item.toList().value(0));
    if (item.metaType() == QMetaType::fromType<QPixmap>()) return item.value<QPixmap>().toImage();
    return load(item.toString());
}

template<class T> QImage picture(const T &data) { return picture(value(data)); }
inline QImage picture(const QImage &image) { return image; }
inline QImage *canvas(QImage &image) {
    const auto format = image.format();
    if (!image.isNull() && format != QImage::Format_RGB32 && format != QImage::Format_ARGB32 &&
        format != QImage::Format_ARGB32_Premultiplied)
        image.convertTo(QImage::Format_ARGB32);
    return &image;
}
inline QImage *canvas(QImage *image) { return image ? canvas(*image) : nullptr; }
template<class T> QImage *canvas(const T &) { return nullptr; }

inline QByteArray bytes(const QVariant &stream) {
    if (stream.metaType() == QMetaType::fromType<QVariantList>()) return bytes(stream.toList().value(0));
    return stream.toByteArray();
}

inline void storeStream(QByteArray &destination, const QByteArray &data) { destination = data; }
inline void storeStream(QIODevice *destination, const QByteArray &data) {
    if (destination && destination->isWritable()) destination->write(data);
}
template<class T> void storeStream(const T &, const QByteArray &) {}

inline QImage keyed(QImage image, const QColor &key) {
    if (image.isNull()) return image;
    image = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if ((line[x] & 0x00ffffff) == (key.rgb() & 0x00ffffff)) line[x] = 0;
    }
    return image;
}

inline QImage crop(const QImage &source, const QRect &requested) {
    if (source.isNull() || requested.x() < -imageLimit || requested.x() > imageLimit ||
        requested.y() < -imageLimit || requested.y() > imageLimit) return {};
    const QRect area(requested.topLeft(), QSize(requested.width() > 0 ? requested.width() : source.width() - requested.x(),
                                              requested.height() > 0 ? requested.height() : source.height() - requested.y()));
    return imageSize(area.size()) ? source.copy(area) : QImage();
}

inline QImage resize(const QImage &source, int width, int height, bool smooth) {
    if (source.isNull()) return {};
    if (width <= 0) width = source.width();
    if (height <= 0) height = source.height();
    if (!imageSize({width, height})) return {};
    return source.scaled(width, height, Qt::IgnoreAspectRatio, smooth ? Qt::SmoothTransformation : Qt::FastTransformation);
}

inline QImage composite(const QImage &source, QColor fill) {
    auto image = blank(source.width(), source.height(), fill);
    if (!image.isNull()) {
        QPainter painter(&image);
        painter.drawImage(0, 0, source);
    }
    return image;
}

inline QImage rotate(const QImage &source, qreal degrees, QColor fill = Qt::transparent) {
    if (source.isNull() || !qIsFinite(degrees)) return {};
    QTransform transform;
    transform.rotate(std::fmod(degrees, 360.));
    const auto result = source.transformed(transform, Qt::SmoothTransformation);
    return fill.alpha() ? composite(result, fill) : result;
}

inline QImage shift(const QImage &source, int direction, int pixels, QColor fill) {
    auto image = blank(source.width(), source.height(), fill);
    if (image.isNull()) return image;
    const QPoint directions[]{{1, 0}, {-1, 0}, {0, -1}, {0, 1}};
    QPainter painter(&image);
    painter.drawImage(directions[qBound(0, direction, 3)] * qBound(-imageLimit, pixels, imageLimit), source);
    return image;
}

inline QImage tween(const QImage &a, const QImage &b, double fraction, QColor fill) {
    if (a.isNull() && b.isNull()) return {};
    auto image = blank(qMax(a.width(), b.width()), qMax(a.height(), b.height()), fill);
    if (image.isNull()) return image;
    QPainter painter(&image);
    painter.drawImage(0, 0, a);
    painter.setOpacity(qBound(0., fraction, 1.));
    painter.drawImage(0, 0, b);
    return image;
}

inline QImage blur(const QImage &source, int radius, bool gaussian) {
    if (source.isNull() || radius <= 0) return source;
    radius = qBound(1, radius, 128);
    auto image = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // Three narrow box passes approximate a Gaussian without a quadratic kernel.
    const int passes = gaussian ? 3 : 1;
    const int spread = gaussian ? qMax(1, radius / 2) : radius;
    QImage output(image.size(), image.format());
    if (output.isNull()) return {};
    for (int pass = 0; pass < passes; ++pass) {
        for (const bool vertical : {false, true}) {
            const int size = vertical ? image.height() : image.width();
            const int lines = vertical ? image.width() : image.height();
            for (int line = 0; line < lines; ++line) {
                int r = 0, g = 0, b = 0, a = 0;
                const auto point = [line, vertical, size](int i) {
                    i = qBound(0, i, size - 1);
                    return vertical ? QPoint(line, i) : QPoint(i, line);
                };
                const auto add = [&](int index, int sign) {
                    const auto p = image.pixel(point(index));
                    r += sign * qRed(p); g += sign * qGreen(p); b += sign * qBlue(p); a += sign * qAlpha(p);
                };
                for (int i = -spread; i <= spread; ++i) add(i, 1);
                const int width = 2 * spread + 1;
                for (int index = 0; index < size; ++index) {
                    output.setPixel(point(index), qRgba(r / width, g / width, b / width, a / width));
                    add(index - spread, -1);
                    add(index + spread + 1, 1);
                }
            }
            image.swap(output);
        }
    }
    return image.convertToFormat(QImage::Format_ARGB32);
}

enum class Filter { Negative, Gray, Gamma, Sharpen, Bevel, Glow };
inline QImage filter(const QImage &source, Filter mode, int strength = 0, int contrast = 100, QColor fill = Qt::white) {
    if (source.isNull()) return {};
    auto result = source.convertToFormat(QImage::Format_ARGB32);
    if (mode == Filter::Glow) return composite(blur(source, qMax(1, strength), true), fill);
    const auto original = result;
    const int step = qBound(0, strength, 100);
    for (int y = 0; y < result.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < result.width(); ++x) {
            const auto p = line[x];
            int r = qRed(p), g = qGreen(p), b = qBlue(p);
            if (mode == Filter::Negative) {
                r = 255 - r; g = 255 - g; b = 255 - b;
            } else if (mode == Filter::Gray) {
                r = g = b = qGray(p);
            } else if (mode == Filter::Gamma) {
                const auto channel = [step](int c) { return qRound(std::pow(c / 255., 1. / (1. + step / 25.)) * 255); };
                r = channel(r); g = channel(g); b = channel(b);
            } else if (mode == Filter::Sharpen && x > 0 && y > 0 && x + 1 < result.width() && y + 1 < result.height()) {
                const auto l = original.pixel(x - 1, y), t = original.pixel(x, y - 1);
                const auto right = original.pixel(x + 1, y), bottom = original.pixel(x, y + 1);
                r += step * (4 * r - qRed(l) - qRed(t) - qRed(right) - qRed(bottom)) / 20;
                g += step * (4 * g - qGreen(l) - qGreen(t) - qGreen(right) - qGreen(bottom)) / 20;
                b += step * (4 * b - qBlue(l) - qBlue(t) - qBlue(right) - qBlue(bottom)) / 20;
            } else if (mode == Filter::Bevel && step > 0) {
                const int distance = qMin(qMin(x, y), qMin(result.width() - 1 - x, result.height() - 1 - y));
                const int sign = qMin(x, y) == distance ? 1 : -1;
                const int change = qMax(0, step - distance) * qBound(0, contrast, 255) * sign / step;
                r += change; g += change; b += change;
            }
            line[x] = qRgba(qBound(0, r, 255), qBound(0, g, 255), qBound(0, b, 255), qAlpha(p));
        }
    }
    return result;
}

inline QImage shadow(const QImage &source, QPoint offset, QColor key, int radius, int opacity) {
    if (source.isNull()) return {};
    if (key.isValid()) {
        const auto transparent = keyed(source, key);
        return shadow(transparent, offset, QColor(), radius, opacity);
    }
    auto silhouette = blank(source.width(), source.height());
    const auto input = source.convertToFormat(QImage::Format_ARGB32);
    if (silhouette.isNull()) return {};
    for (int y = 0; y < silhouette.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(silhouette.scanLine(y));
        for (int x = 0; x < silhouette.width(); ++x)
            line[x] = qRgba(0, 0, 0, qAlpha(input.pixel(x, y)) * qBound(0, opacity, 255) / 255);
    }
    auto result = blank(source.width(), source.height());
    QPainter painter(&result);
    painter.drawImage(offset, blur(silhouette, radius, true));
    painter.drawImage(0, 0, input);
    return result;
}

inline QPen pen(QColor color, int width = 1, int style = 0) {
    const Qt::PenStyle styles[]{Qt::SolidLine, Qt::DashLine, Qt::DotLine, Qt::DashDotLine,
                                Qt::DashDotDotLine, Qt::NoPen, Qt::SolidLine};
    QPen pen(color, qBound(1, width, 2048), styles[qBound(0, style, 6)]);
    if (width > 1) pen.setStyle(Qt::SolidLine);
    return pen;
}

inline QBrush brush(QColor color, int style, const QImage &tile = {}) {
    if (!tile.isNull()) return QBrush(tile);
    const Qt::BrushStyle styles[]{Qt::NoBrush, Qt::SolidPattern, Qt::HorPattern, Qt::VerPattern,
        Qt::FDiagPattern, Qt::BDiagPattern, Qt::CrossPattern, Qt::DiagCrossPattern};
    return QBrush(color, styles[qBound(0, style, 7)]);
}

inline int brushStyle(const QVariant &value) {
    const QStringList names{"bsClear", "bsSolid", "bsHorizontal", "bsVertical", "bsFDiagonal",
                            "bsBDiagonal", "bsCross", "bsDiagCross"};
    bool numeric;
    const int number = value.toInt(&numeric);
    return numeric ? number : qMax(0, int(names.indexOf(value.toString())));
}

inline int lineStyle(const QVariant &value) {
    const QStringList names{"psSolid", "psDash", "psDot", "psDashDot", "psDashDotDot", "psClear", "psInsideFrame"};
    bool numeric;
    const int number = value.toInt(&numeric);
    return numeric ? number : qMax(0, int(names.indexOf(value.toString().trimmed())));
}

inline int gradientStyle(const QVariant &value) {
    const QStringList names{"SingleVert", "SingleHoriz", "DoubleVert", "DoubleHoriz", "SingleLeft",
        "SingleRight", "DoubleLeft", "DoubleRight", "AngleLeftTop", "AngleLeftBott", "AngleRightTop",
        "AngleRightBott", "Center"};
    bool numeric;
    const int number = value.toInt(&numeric);
    return numeric ? number : qMax(0, int(names.indexOf(value.toString())));
}

inline QVariantList items(const QVariant &value) {
    if (value.metaType() == QMetaType::fromType<QList<int>>()) {
        QVariantList result;
        for (const int number : value.value<QList<int>>()) result.append(number);
        return result;
    }
    if (value.metaType() == QMetaType::fromType<QStringList>()) {
        QVariantList result;
        for (const auto &text : value.toStringList()) result.append(text);
        return result;
    }
    return value.toList();
}

inline QPolygon polygon(const QVariant &value, int offset) {
    QPolygon result;
    const auto points = items(value);
    for (qsizetype i = qBound(0, offset, int(points.size())); i < points.size(); ++i)
        result.append(unpack(points.at(i)));
    return result;
}

inline QPair<int, int> angles(QRect rect, QPoint start, QPoint end, bool clockwise) {
    const auto center = QRectF(rect).center();
    const auto angle = [center, rect](QPoint p) {
        return qRound(std::atan2((center.y() - p.y()) / qMax(1, rect.height()),
                                (p.x() - center.x()) / qMax(1, rect.width())) * 2880 / std::acos(-1.));
    };
    const int from = angle(start);
    int sweep = (angle(end) - from + 5760) % 5760;
    if (clockwise || !sweep) sweep -= 5760;
    return {from, sweep};
}

inline void bevel(QPainter &painter, QRect area, int mode, int sides) {
    const auto palette = QApplication::palette();
    const QColor light = palette.color(QPalette::Light), dark = palette.color(QPalette::Shadow);
    if (area.isEmpty()) return;
    for (int pass = 0; pass <= ((mode >= 4) ? 0 : 1); ++pass) {
        const bool lowered = mode == 1 || mode == 5 || mode == 7 || (mode == 3 && pass == 0) || (mode == 2 && pass == 1);
        painter.setPen(lowered ? dark : light);
        if (sides & 1) painter.drawLine(area.topLeft(), area.bottomLeft());
        if (sides & 2) painter.drawLine(area.topLeft(), area.topRight());
        painter.setPen(lowered ? light : dark);
        if (sides & 4) painter.drawLine(area.topRight(), area.bottomRight());
        if (sides & 8) painter.drawLine(area.bottomLeft(), area.bottomRight());
        area.adjust(1, 1, -1, -1);
    }
}

inline void pie(QPainter &painter, QRect rect, const QVariantList &data, const QStringList &labels,
                const QVariantList &colors, QColor base, bool legend, int legendWidth) {
    if (rect.isEmpty()) return;
    double sum = 0;
    for (const auto &item : data) sum += qMax(0., item.toDouble());
    if (!qIsFinite(sum) || sum <= 0) return;
    auto chart = rect;
    const int reserved = legend ? qBound(0, legendWidth, rect.width() / 2) : 0;
    chart.adjust(0, 0, -reserved, 0);
    const int startLegend = chart.right() + 4;
    int filled = 0, index = 0;
    double total = 0;
    for (const auto &item : data) {
        const auto portion = qMax(0., item.toDouble());
        total += portion;
        if (portion > 0) {
            painter.setBrush(color(colors.value(index), QColor::fromHsv((base.hue() + 137 * index + 360) % 360, 185, 225)));
            const int next = qRound(total * 5760 / sum);
            painter.drawPie(chart, filled, next - filled);
            filled = next;
            if (reserved > 20) {
                const int y = rect.top() + index * 16;
                painter.drawRect(startLegend, y, 10, 10);
                painter.drawText(QRect(startLegend + 14, y, reserved - 16, 16), Qt::AlignVCenter,
                    labels.value(index, QString::number(portion)));
            }
        }
        ++index;
    }
}

inline QBrush gradient(QRectF rect, QColor first, QColor last, int mode, bool invert) {
    if (invert) std::swap(first, last);
    if (mode == 12) {
        QRadialGradient radial(rect.center(), qMax(rect.width(), rect.height()) / 2);
        radial.setColorAt(0, first);
        radial.setColorAt(1, last);
        return radial;
    }
    const QPointF top = rect.topLeft(), bottom = rect.bottomRight();
    const bool horizontal = mode == 1 || mode == 3;
    const bool vertical = mode == 0 || mode == 2;
    QLinearGradient linear(top, horizontal ? rect.topRight() : vertical ? rect.bottomLeft() : bottom);
    if (mode == 5 || mode == 7 || mode == 9 || mode == 10)
        linear = QLinearGradient(rect.topRight(), rect.bottomLeft());
    if (mode == 9 || mode == 11) std::swap(first, last);
    linear.setColorAt(0, first);
    if (mode == 2 || mode == 3 || mode == 6 || mode == 7) {
        linear.setColorAt(.5, last);
        linear.setColorAt(1, first);
    } else linear.setColorAt(1, last);
    return linear;
}

inline void flood(QImage &image, QPoint start, QBrush fill, QColor border, bool stopAtBorder) {
    if (!image.rect().contains(start) || fill.style() == Qt::NoBrush || !imageSize(image.size())) return;
    const auto rgba = image.convertToFormat(QImage::Format_ARGB32);
    const auto initial = rgba.pixel(start);
    const auto matches = [&](QPoint p) { return stopAtBorder ? rgba.pixel(p) != border.rgb() : rgba.pixel(p) == initial; };
    if (!matches(start)) return;
    QImage visited(image.size(), QImage::Format_Grayscale8);
    if (visited.isNull()) return;
    visited.fill(0);
    QList<QPoint> stack{start};
    visited.scanLine(start.y())[start.x()] = 1;
    QPainter painter(&image);
    while (!stack.isEmpty()) {
        const auto point = stack.takeLast();
        painter.fillRect(QRect(point, QSize(1, 1)), fill);
        for (auto delta : {QPoint(1, 0), QPoint(-1, 0), QPoint(0, 1), QPoint(0, -1)}) {
            const auto next = point + delta;
            if (!image.rect().contains(next) || visited.scanLine(next.y())[next.x()] || !matches(next)) continue;
            visited.scanLine(next.y())[next.x()] = 1;
            stack.append(next);
        }
    }
}

inline QFont font(QString value, QColor *ink = nullptr) {
    static const QRegularExpression format(QStringLiteral("^\\[(.*),([0-9]+),(-?[0-9]+),([^,]*),(-?[0-9]+)\\]$"));
    const auto fields = format.match(value);
    if (!fields.hasMatch()) return QApplication::font();
    QFont font(fields.captured(1), qBound(1, fields.captured(2).toInt(), 512));
    const int style = fields.captured(3).toInt();
    font.setBold(style & 1);
    font.setItalic(style & 2);
    font.setUnderline(style & 4);
    font.setStrikeOut(style & 8);
    if (ink) *ink = color(fields.captured(4));
    return font;
}

struct Transform {
    QTransform matrix;
    QTransform at(const QRect &area) const { return matrixFor ? matrixFor(area) : matrix; }
    std::function<QTransform(const QRect &)> matrixFor;
};

} // namespace HiasmGraphics

Q_DECLARE_METATYPE(HiasmGraphics::Transform)

namespace HiasmGraphics {

inline Transform transform(const QVariant &data) { return data.value<Transform>(); }
inline QTransform flip(int mode) { return QTransform::fromScale(mode == 1 ? 1 : -1, mode == 0 ? 1 : -1); }
inline Transform combine(Transform previous, int mode, QTransform local) {
    return {{}, [previous, mode, local](const QRect &area) {
        const QPointF origins[]{area.center(), area.topLeft(), area.topRight(), area.bottomRight(), area.bottomLeft()};
        const auto point = origins[qBound(0, mode, 4)];
        return QTransform::fromTranslate(-point.x(), -point.y()) * local *
            QTransform::fromTranslate(point.x(), point.y()) * previous.at(area);
    }};
}

struct SurfaceTransforms : QObject {
    using QObject::QObject;
    QHash<const QImage *, QTransform> values;
};

inline SurfaceTransforms *transforms(QWidget &form) {
    const auto name = QStringLiteral("_hiasmSurfaceTransforms");
    if (auto *existing = form.findChild<QObject *>(name, Qt::FindDirectChildrenOnly))
        return static_cast<SurfaceTransforms *>(existing);
    auto *created = new SurfaceTransforms(&form);
    created->setObjectName(name);
    return created;
}

inline void applyTransform(QPainter &painter, QWidget &form, const QImage &image, Transform specific = {}, QRect bounds = {}) {
    painter.setWorldTransform(specific.at(bounds.isValid() ? bounds : image.rect()) * transforms(form)->values.value(&image));
}

inline void applyTransform(QPainter &painter, QWidget &, const PathDevice &path, Transform specific = {}, QRect bounds = {}) {
    painter.setWorldTransform(specific.at(bounds.isValid() ? bounds : QRect(QPoint(), path.size())));
}

struct Raster : QObject {
    using QObject::QObject;
    QImage image, second, other;
    QByteArray stream;
    QSize size;
    QString text;
    int data = 0;
};

} // namespace HiasmGraphics
