#pragma once

#include "graphics_raster.h"
#include <QLineF>

namespace HiasmGraphics {

inline QPointF vectorField(int mode, QPointF point) {
    const auto x = point.x(), y = point.y(), radius = std::hypot(x, y);
    const auto turn = QPointF(-y, x);
    switch (mode) {
    case 0: return QPointF(10 * radius * x - 1, 20 * radius * y);
    case 1: return point + turn * (12 / std::pow(radius + .1, 2) - 32 / (radius + .1)) - QPointF(1, 0);
    case 2: return -23 * (1.1 - std::abs(std::sin(std::atan2(y, x) * 4))) * point - 2 * turn - QPointF(1, 0);
    case 3: return 18 * (-1.1 - std::cos(radius * 16.2)) * point + turn * (radius * 3);
    case 4: return 18 * (-1.1 + .5 * std::cos(radius * 100) + .6 * std::cos((radius + .345) * 113)) * point + turn * (radius * 3);
    case 5: return -16 * (.1 + radius) * point + turn * (radius * 3);
    case 6: return -36 * (.5 - radius) * point + turn * (radius * 3);
    case 7: return -36 * (radius - .3) * point + turn * (radius * 3);
    default: return {2 * std::sin(x * 26) - 1, 2 * std::sin(y * 26)};
    }
}

inline QImage vectors(int width, int height, int mode, int phase) {
    auto image = blank(width, height, Qt::black);
    if (image.isNull()) return image;
    const auto scale = double(qMax(width, height));
    const int spacing = qMax(6, qMin(width, height) / 30);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    for (int y = spacing / 2; y < height; y += spacing) {
        for (int x = spacing / 2; x < width; x += spacing) {
            const auto v = vectorField(qBound(0, mode, 8), QPointF(x - width / 2., y - height / 2.) / scale);
            QPointF velocity = v;
            const auto length = std::hypot(v.x(), v.y());
            if (length > spacing) velocity *= spacing / length;
            painter.setPen(QColor::fromHsv((x + y + phase * 7) % 360, 185, 225));
            const QPointF at(x, y);
            painter.drawLine(at, at + velocity);
            painter.drawPoint(at);
        }
    }
    painter.end();
    return image;
}

class Ripple final : public QObject {
public:
    using QObject::QObject;
    void add(QPoint center, int radius, double amount) {
        if (!qIsFinite(amount)) return;
        if (waves.isEmpty()) {
            pending.append({center, radius, amount});
            if (pending.size() > 1024) pending.removeFirst();
            return;
        }
        radius = qBound(1, radius, 128);
        if (!QRect(QPoint(), size).adjusted(-radius, -radius, radius, radius).contains(center)) return;
        const auto area = QRect(center - QPoint(radius, radius), QSize(radius * 2 + 1, radius * 2 + 1))
            .intersected(QRect(QPoint(1, 1), size - QSize(2, 2)));
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                if (const auto distance = std::hypot(x - center.x(), y - center.y()); distance < radius)
                    waves[y * size.width() + x] = float(qBound(-4096., amount, 4096.) * (1 - distance / radius));
    }

    QImage frame(const QImage &source, int viscosity, int speed, int luminosity, int depth) {
        if (source.width() < 3 || source.height() < 3 || qint64(source.width()) * source.height() > 8 * 1024 * 1024)
            return source;
        if (size != source.size()) {
            size = source.size();
            waves.fill(0, size.width() * size.height());
            previous.fill(0, waves.size());
            for (const auto &wave : std::exchange(pending, {})) add(wave.center, wave.radius, wave.amount);
        }
        const int stride = size.width();
        for (int step = 0; step < qBound(1, speed / 4, 5); ++step) {
            for (int y = 1; y < size.height() - 1; ++y) {
                for (int x = 1; x < stride - 1; ++x) {
                    const int i = y * stride + x;
                    const auto next = (waves.at(i - 1) + waves.at(i + 1) + waves.at(i - stride) + waves.at(i + stride)) / 2 - previous.at(i);
                    previous[i] = next * (1 - qBound(0, viscosity, 50) / 100.f);
                }
            }
            waves.swap(previous);
        }
        auto image = source.convertToFormat(QImage::Format_ARGB32);
        const auto input = image;
        for (int y = 1; y < size.height() - 1; ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 1; x < stride - 1; ++x) {
                const int i = y * stride + x;
                const auto dx = waves.at(i + 1) - waves.at(i - 1), dy = waves.at(i + stride) - waves.at(i - stride);
                const auto scale = qBound(1, depth, 1600) / 50.;
                const auto p = input.pixel(qBound(0, x + qRound(dx / scale), stride - 1),
                                           qBound(0, y + qRound(dy / scale), size.height() - 1));
                const auto shade = qRound(qBound(-255., dx * qBound(0, luminosity, 800) / 150., 255.));
                line[x] = qRgba(qBound(0, qRed(p) + shade, 255), qBound(0, qGreen(p) + shade, 255),
                                qBound(0, qBlue(p) + shade, 255), qAlpha(p));
            }
        }
        return image;
    }

private:
    struct Wave { QPoint center; int radius; double amount; };
    QList<Wave> pending;
    QSize size;
    QList<float> waves, previous;
};

} // namespace HiasmGraphics
