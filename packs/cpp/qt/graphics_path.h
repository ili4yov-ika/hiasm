#pragma once

#include <QPaintEngine>
#include <QPainterPath>
#include <QRegion>
#include <QVariant>
#include <memory>

namespace HiasmGraphics {

class PathDevice final : public QPaintDevice {
    class Engine final : public QPaintEngine {
    public:
        Engine() : QPaintEngine(PrimitiveTransform | PainterPaths) { path.setFillRule(Qt::WindingFill); }

        bool begin(QPaintDevice *device) override {
            setPaintDevice(device);
            return true;
        }
        bool end() override { return true; }
        Type type() const override { return User; }
        void updateState(const QPaintEngineState &state) override {
            if (state.state().testFlag(DirtyTransform)) matrix = state.transform();
        }
        void drawPath(const QPainterPath &shape) override { path.addPath(matrix.map(shape)); }
        void drawPixmap(const QRectF &, const QPixmap &, const QRectF &) override {}
        void drawTextItem(const QPointF &position, const QTextItem &text) override {
            QPainterPath shape;
            shape.addText(position, text.font(), text.text());
            drawPath(shape);
        }
        void drawPolygon(const QPointF *points, int count, PolygonDrawMode mode) override {
            if (count < 2) return;
            QPainterPath shape(points[0]);
            for (int i = 1; i < count; ++i) shape.lineTo(points[i]);
            if (mode != PolylineMode) shape.closeSubpath();
            shape.setFillRule(mode == WindingMode ? Qt::WindingFill : Qt::OddEvenFill);
            drawPath(shape);
        }
        void drawLines(const QLineF *lines, int count) override {
            for (int i = 0; i < count; ++i) {
                const auto start = matrix.map(lines[i].p1()), end = matrix.map(lines[i].p2());
                if (path.isEmpty() || path.currentPosition() != start) path.moveTo(start);
                path.lineTo(end);
            }
        }

        QPainterPath path;
    private:
        QTransform matrix;
    };

public:
    QPaintEngine *paintEngine() const override { return &engine_; }
    QSize size() const { return {65536, 65536}; }
    QRegion finish() {
        open_ = false;
        return QRegion(engine_.path.toFillPolygon().toPolygon(), engine_.path.fillRule());
    }
    bool isNull() const { return !open_; }

protected:
    int metric(PaintDeviceMetric kind) const override {
        switch (kind) {
        case PdmWidth: return size().width();
        case PdmHeight: return size().height();
        case PdmWidthMM: case PdmHeightMM: return 17339;
        case PdmNumColors: return 0;
        case PdmDepth: return 32;
        case PdmDpiX: case PdmDpiY: case PdmPhysicalDpiX: case PdmPhysicalDpiY: return 96;
        case PdmDevicePixelRatio: return 1;
        case PdmDevicePixelRatioScaled: return int(devicePixelRatioFScale());
        case PdmDevicePixelRatioF_EncodedA: case PdmDevicePixelRatioF_EncodedB:
            return encodeMetricF(kind, 1.0);
        }
        return 0;
    }

private:
    mutable Engine engine_;
    bool open_ = true;
};

using PathTarget = std::shared_ptr<PathDevice>;

}

Q_DECLARE_METATYPE(HiasmGraphics::PathTarget)

namespace HiasmGraphics {

inline PathTarget pathTarget(const PathTarget &target) { return target; }
inline PathTarget pathTarget(const QVariant &target) { return target.value<PathTarget>(); }
template<class T> PathTarget pathTarget(const T &) { return {}; }

inline QPaintDevice *paintDevice(const PathTarget &target) { return target.get(); }
inline QPaintDevice *paintDevice(QPaintDevice *target) { return target; }

}
