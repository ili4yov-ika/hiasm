#pragma once

#include <QPainter>
#include <QWidget>

class HiasmVisualShape final : public QWidget {
public:
  explicit HiasmVisualShape(QWidget *parent) : QWidget(parent), background(palette().color(QPalette::Button)) {}
  QColor background;
  bool transparent = false;
protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    if (!transparent) painter.fillRect(rect(), background);
    painter.setRenderHint(QPainter::Antialiasing);
    constexpr Qt::PenStyle styles[] = {Qt::SolidLine, Qt::DashLine, Qt::DotLine, Qt::DashDotLine, Qt::DashDotDotLine};
    const int style = property("shapePenStyle").toInt();
    const int penWidth = qMax(0, property("shapePenWidth").toInt());
    QPen pen(property("shapePen").value<QColor>(), penWidth,
             style >= 0 && style < 5 ? styles[style] : Qt::SolidLine, Qt::FlatCap);
    painter.setPen(pen);
    painter.setBrush(property("shapeFill").value<QColor>());
    const int w = width(), h = height(), x = w / 2, y = h / 2;
    const int pt = penWidth / 2;
    const qreal inset = qMax(1, penWidth) / 2.0;
    const QRectF bounds = QRectF(rect()).adjusted(inset, inset, -inset, -inset);
    const auto triangle = [&](QPoint a, QPoint b, QPoint c) {
      const QPoint points[] = {a, b, c};
      painter.drawPolygon(points, 3);
    };
    const auto arrow = [&](QPoint tail, QPoint tip, QPoint wing1, QPoint wing2) {
      const QPoint head[] = {wing1, tip, wing2};
      painter.drawLine(tail, tip);
      painter.drawPolyline(head, 3);
    };
    switch (property("shapeType").toInt()) {
      case 0: arrow({0, y}, {w - qMax(1, pt), y}, {w - 1 - y, h - 1}, {w - 1 - y, 0}); break;
      case 1: arrow({w - 1, y}, {pt, y}, {y, h - 1}, {y, 0}); break;
      case 2: arrow({x, h - 1}, {x, pt}, {0, x}, {w - 1, x}); break;
      case 3: arrow({x, 0}, {x, h - qMax(1, pt)}, {0, h - 1 - x}, {w - 1, h - 1 - x}); break;
      case 4: if (!bounds.isEmpty()) painter.drawEllipse(bounds); break;
      case 5: painter.drawLine(0, y, w - 1, y); break;
      case 6: painter.drawLine(x, 0, x, h - 1); break;
      case 7: if (!bounds.isEmpty()) painter.drawRect(bounds); break;
      case 8: if (!bounds.isEmpty()) painter.drawRoundedRect(bounds, (w / 4) / 2.0, (h / 4) / 2.0); break;
      case 9: triangle({x, 0}, {w - 1, h - 1}, {0, h - 1}); break;
      case 10: triangle({0, 0}, {w - 1, 0}, {x, h - 1}); break;
      case 11: triangle({0, y}, {w - 1, 0}, {w - 1, h - 1}); break;
      case 12: triangle({0, 0}, {w - 1, y}, {0, h - 1}); break;
    }
  }
};
