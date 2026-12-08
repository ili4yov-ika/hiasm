#pragma once

#include "graphics_raster.h"
#include "region_runtime.h"

namespace HiasmRegions {

struct Drawing {
    int source = 0, style = 1, offsetMode = 0;
    bool patterned = false, outline = false, transparent = false;
    QSize line{1, 1};
    QColor color = Qt::white, background = Qt::lightGray, lineColor = Qt::black;
    QImage pattern;
    QPoint fillOffset;

    QPoint origin(const QRegion &mask) const {
        return offsetMode == 1 ? mask.boundingRect().topLeft() : offsetMode == 2 ? fillOffset : QPoint();
    }
};

inline QRegion shrink(QRegion area, QPoint axis, int radius) {
    for (int applied = 0; applied < radius && !area.isEmpty();) {
        const auto step = qMin(radius - applied, applied + 1);
        const auto delta = axis * step;
        area &= area.translated(delta);
        area &= area.translated(-delta);
        applied += step;
    }
    return area;
}

inline void paintRegion(QImage &image, const QRegion &mask, const Drawing &options, bool invert) {
    if (image.isNull() || mask.isEmpty()) return;
    if (invert) {
        if (image.format() != QImage::Format_ARGB32 && image.format() != QImage::Format_RGB32)
            image = image.convertToFormat(QImage::Format_ARGB32);
        const auto visible = mask.intersected(image.rect());
        for (const auto &rect : visible) {
            for (int y = rect.top(); y <= rect.bottom(); ++y) {
                auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = rect.left(); x <= rect.right(); ++x) pixels[x] ^= 0x00ffffffu;
            }
        }
        return;
    }
    QPainter painter(&image);
    painter.setClipRegion(mask);
    painter.setBrushOrigin(options.origin(mask));
    const auto bounds = mask.boundingRect();
    if (options.patterned) {
        if (!options.pattern.isNull()) painter.fillRect(bounds, QBrush(options.pattern));
    } else if (options.style > 0) {
        if (options.style > 1 && !options.transparent) painter.fillRect(bounds, options.background);
        painter.fillRect(bounds, HiasmGraphics::brush(options.color, options.style));
    }
    if (options.outline && options.line.width() > 0 && options.line.height() > 0) {
        const auto inner = shrink(shrink(mask, {1, 0}, qMin(options.line.width(), bounds.width())),
                                  {0, 1}, qMin(options.line.height(), bounds.height()));
        painter.setClipRegion(mask.subtracted(inner));
        painter.fillRect(bounds, options.lineColor);
    }
}

class RegionOverlay final : public QWidget {
public:
    explicit RegionOverlay(QWidget *parent) : QWidget(parent) {
        setObjectName(QStringLiteral("_hiasmRegionOverlay"));
        setProperty("hiasmRegionOverlay", true);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        parent->installEventFilter(this);
        setGeometry(parent->rect());
    }

    void draw(const QRegion &mask, const Drawing &options, bool invert) {
        if (pixels_.isNull()) {
            pixels_ = QImage(size(), QImage::Format_ARGB32);
            pixels_.fill(Qt::transparent);
        }
        if (invert) {
            const auto snapshot = parentWidget()->grab();
            auto image = snapshot.toImage().scaled(size());
            image.setDevicePixelRatio(1);
            paintRegion(image, mask, options, true);
            QPainter painter(&pixels_);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.setClipRegion(mask);
            painter.drawImage(QPoint(), image);
        } else {
            paintRegion(pixels_, mask, options, false);
        }
        raise();
        show();
        update(mask);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == parentWidget() && event->type() == QEvent::Resize) setGeometry(parentWidget()->rect());
        return QWidget::eventFilter(watched, event);
    }
    void resizeEvent(QResizeEvent *) override {
        if (pixels_.isNull()) return;
        QImage resized(size(), QImage::Format_ARGB32);
        resized.fill(Qt::transparent);
        {
            QPainter painter(&resized);
            painter.drawImage(QPoint(), pixels_);
        }
        pixels_ = std::move(resized);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.drawImage(QPoint(), pixels_);
    }

private:
    QImage pixels_;
};

#ifdef Q_OS_WIN
inline bool paintNative(qint64 target, const QRegion &mask, const Drawing &options, bool invert) {
    const auto data = encode(mask);
    if (data.isEmpty()) return false;
    const auto region = ExtCreateRegion(nullptr, DWORD(data.size()), reinterpret_cast<const RGNDATA *>(data.constData()));
    if (!region) return false;
    const auto window = options.source == 1 ? HiasmWindows::native(target) : nullptr;
    const auto dc = window ? GetDC(window) : reinterpret_cast<HDC>(quintptr(target));
    const auto saved = dc ? SaveDC(dc) : 0;
    if (saved && invert) InvertRgn(dc, region);
    if (saved && !invert) {
        const auto origin = options.origin(mask);
        SetBrushOrgEx(dc, origin.x(), origin.y(), nullptr);
        HBITMAP pattern = options.patterned && !options.pattern.isNull() ? options.pattern.toHBITMAP() : nullptr;
        HBRUSH brush = nullptr;
        const auto rgb = [](QColor color) { return RGB(color.red(), color.green(), color.blue()); };
        if (pattern) brush = CreatePatternBrush(pattern);
        else if (!options.patterned && options.style == 1) brush = CreateSolidBrush(rgb(options.color));
        else if (!options.patterned && options.style >= 2 && options.style <= 7) {
            SetBkMode(dc, options.transparent ? TRANSPARENT : OPAQUE);
            SetBkColor(dc, rgb(options.background));
            brush = CreateHatchBrush(options.style - 2, rgb(options.color));
        }
        if (brush) {
            FillRgn(dc, region, brush);
            DeleteObject(brush);
        }
        if (pattern) DeleteObject(pattern);
        if (options.outline && options.line.width() > 0 && options.line.height() > 0) {
            if (const auto border = CreateSolidBrush(rgb(options.lineColor))) {
                FrameRgn(dc, region, border, options.line.width(), options.line.height());
                DeleteObject(border);
            }
        }
    }
    if (saved) RestoreDC(dc, saved);
    if (window && dc) ReleaseDC(window, dc);
    DeleteObject(region);
    return saved != 0;
}
#endif

template<class T> bool draw(T &&target, const QRegion &mask, const Drawing &options, bool invert) {
    if (options.source == 0) {
        auto *image = HiasmGraphics::canvas(target);
        if (!image || image->isNull()) return false;
        paintRegion(*image, mask, options, invert);
        return true;
    }
    const qint64 handle = HiasmGraphics::value(target).toLongLong();
    if (!handle) return false;
    if (options.source == 1) {
        if (auto *widget = HiasmWindows::widget(handle)) {
            auto *overlay = dynamic_cast<RegionOverlay *>(widget->findChild<QWidget *>(
                QStringLiteral("_hiasmRegionOverlay"), Qt::FindDirectChildrenOnly));
            if (!overlay) overlay = new RegionOverlay(widget);
            overlay->draw(mask, options, invert);
            return true;
        }
    }
#ifdef Q_OS_WIN
    return paintNative(handle, mask, options, invert);
#else
    return false;
#endif
}

}
