#pragma once

#include "widget_theme_colors.h"

#include <QCheckBox>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QStyleOption>
#include <QStringList>
#include <QVariant>
#include <functional>
#include <type_traits>

// The scheme runtime and the form designer use the same widget painting.
template<class Widget> class HiasmClickable : public Widget {
public:
    using Widget::Widget;
    std::function<void()> clicked;
protected:
    void mousePressEvent(QMouseEvent *event) override {
        Widget::mousePressEvent(event);
        if (event->button() == Qt::LeftButton && clicked) clicked();
    }
};

inline QColor qt_led_color(QString color, const QColor &fallback) {
    if (color.startsWith(QStringLiteral("cl"), Qt::CaseInsensitive)) color.remove(0, 2);
    const auto named = QColor::fromString(color.toLower());
    if (named.isValid()) return named;
    bool ok = false;
    const auto value = color.toUInt(&ok);
    return ok ? QColor(value & 255, (value >> 8) & 255, (value >> 16) & 255) : fallback;
}

class HiasmLedLadder : public HiasmClickable<QWidget> {
public:
    using HiasmClickable<QWidget>::HiasmClickable;
    QColor background = Qt::black;
    QColor active[3] = {Qt::green, Qt::yellow, Qt::red};
    QColor inactive[3] = {Qt::darkGreen, Qt::darkYellow, Qt::darkRed};
    int count = 20, spacing = 2, maximum = 100, position = 0, minMid = 70, midMax = 95;
    bool vertical = false, gradient = true;
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), background);
        if (width() <= 2 || height() <= 2) return;
        const int total = qBound(2, count, 4096);
        const int max = qMax(1, maximum);
        const int lit = qRound(double(qBound(0, position, max)) * total / max);
        const int low = int(qint64(qBound(0, minMid, max)) * total / max);
        const int high = int(qint64(qBound(0, midMax, max)) * total / max);
        const double pitch = double((vertical ? height() : width()) - 2) / total;
        const double length = qMax(0.0, pitch - qMax(0, spacing));
        for (int i = 0; i < total; ++i) {
            const int band = i < low ? 0 : i < high ? 1 : 2;
            const auto &color = i < lit ? active[band] : inactive[band];
            const QRectF area = vertical ? QRectF(1, height() - 1 - i * pitch - length, width() - 2, length)
                                         : QRectF(1 + i * pitch, 1, length, height() - 2);
            if (gradient) {
                QLinearGradient fill(area.topLeft(), vertical ? area.topRight() : area.bottomLeft());
                fill.setColorAt(0, color);
                fill.setColorAt(1, color.darker(170));
                painter.fillRect(area, fill);
            } else painter.fillRect(area, color);
        }
    }
};

class HiasmLedNumber : public HiasmClickable<QWidget> {
public:
    using HiasmClickable<QWidget>::HiasmClickable;
    QString text;
    int alignment = 1;
    bool showLines = false, colorHover = false;
    QColor background = Qt::black, foreground = Qt::green, inactive = Qt::darkGreen;
    QColor hoverBackground = Qt::black, hoverForeground = Qt::red, hoverInactive = Qt::darkRed;
protected:
    void enterEvent(QEnterEvent *event) override { QWidget::enterEvent(event); update(); }
    void leaveEvent(QEvent *event) override { QWidget::leaveEvent(event); update(); }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        const bool hover = colorHover && underMouse();
        painter.fillRect(rect(), hover ? hoverBackground : background);
        if (text.isEmpty() || width() < 3 || height() < 3) return;
        const auto active = hover ? hoverForeground : foreground;
        const auto off = hover ? hoverInactive : inactive;
        const double scale = qMin((height() - 2) / 20.0, (width() - 2) / (12.0 * text.size()));
        const double gap = width() - 12 * text.size() * scale;
        painter.translate(alignment == 0 ? 1 : alignment == 2 ? gap / 2 : gap - 1, (height() - 20 * scale) / 2);
        painter.scale(scale, scale);
        static const QRectF segments[] = {{2,0,7,2},{9,2,2,7},{9,11,2,7},
                {2,18,7,2},{0,11,2,7},{0,2,2,7},{2,9,7,2}};
        static const unsigned digits[] = {63,6,91,79,102,109,125,7,127,111};
        for (const auto character : text) {
            const int digit = character.digitValue();
            const unsigned mask = digit >= 0 ? digits[digit] : character == QChar(45) ? 64 : character == QChar(95) ? 8 : 0;
            if (character == QChar(46) || character == QChar(58)) {
                painter.fillRect(QRectF(4, 14, 2, 2), active);
                if (character == QChar(58)) painter.fillRect(QRectF(4, 5, 2, 2), active);
            } else if (mask) {
                for (unsigned i = 0; i < 7; ++i) {
                    const bool lit = mask & (1u << i);
                    if (lit || showLines) painter.fillRect(segments[i], lit ? active : off);
                }
            }
            painter.translate(12, 0);
        }
    }
};

class HiasmGradientProgress : public HiasmClickable<QWidget> {
public:
    using HiasmClickable<QWidget>::HiasmClickable;
    QColor light = Qt::cyan, dark = Qt::blue;
    int maximum = 100, position = 0;
    bool vertical = false, invertGradient = false;
    void setPosition(int value) { position = qBound(0, value, maximum); update(); }
    void setMaximum(int value) { maximum = qMax(0, value); setPosition(position); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette().window());
        if (!maximum || !position) return;
        const double fraction = double(position) / maximum;
        QRectF filled(rect());
        if (vertical) filled.setTop(height() * (1 - fraction));
        else filled.setWidth(width() * fraction);
        const bool horizontalGradient = vertical != invertGradient;
        QLinearGradient gradient(filled.topLeft(), horizontalGradient ? filled.topRight() : filled.bottomLeft());
        gradient.setColorAt(0, !vertical && invertGradient ? dark : light);
        gradient.setColorAt(1, !vertical && invertGradient ? light : dark);
        painter.fillRect(filled, gradient);
    }
};

inline QColor qt_rush_theme_color(const QVariant &entry) {
    const auto text = entry.toString().trimmed();
    if (text.isEmpty() || text == QStringLiteral("-1")) return {};
    return HiasmColors::resolve(text, QApplication::palette());
}

struct HiasmRushSkin {
    QColor from, to, text, border, shadow;
    int gradient, stroke, offset;
    void setTheme(const QVariantList &values, int offset) {
        const QList<QColor *> fields{&from, &to, &text, &border, &shadow};
        for (int i = 0; i < fields.size(); ++i)
            if (const auto color = qt_rush_theme_color(values.value(offset + i)); color.isValid()) *fields[i] = color;
    }
};

template<class Base> class HiasmRushControl : public Base {
public:
    using Base::Base;
    using Base::rect; using Base::isEnabled; using Base::isDown; using Base::underMouse;
    using Base::text; using Base::hasFocus; using Base::style;
    HiasmRushSkin skins[4]{};
    bool useHoverAndPressSkins = true;
    void setTheme(const QVariantList &values) {
        if (const auto color = qt_rush_theme_color(values.value(0)); color.isValid())
            HiasmColors::applyBackground(this, color.name());
        skins[0].setTheme(values, 1); skins[3].setTheme(values, 6);
        if (useHoverAndPressSkins) { skins[1].setTheme(values, 11); skins[2].setTheme(values, 16); }
        this->update();
    }
    void setSkin(int state, const QStringList &fields) {
        auto &skin = skins[state];
        skin = {qt_led_color(fields[0], Qt::white), qt_led_color(fields[1], Qt::blue),
            qt_led_color(fields[2], Qt::black), qt_led_color(fields[3], Qt::gray),
            qt_led_color(fields[4], Qt::white), fields[5].toInt(), fields[6].toInt(), fields[7].toInt()};
    }
    QList<QImage> glyphs;
    int roundWidth = 0, roundHeight = 0, spacing = 5, opacity = 255;
    int glyphX = 0, glyphY = 1, textX = 1, textY = 1;
    int dots = 0;
    bool glyphAlpha = false, singleGlyph = false, verticalDots = false;
    bool transparent = false;
    int checkMetric = 15;
    QColor checkColor = Qt::blue;
protected:
    bool hitButton(const QPoint &point) const override { return rect().contains(point); }
    void enterEvent(QEnterEvent *event) override { Base::enterEvent(event); this->update(); }
    void leaveEvent(QEvent *event) override { Base::leaveEvent(event); this->update(); }
    void paintEvent(QPaintEvent *) override {
        const int state = !isEnabled() ? 3 : useHoverAndPressSkins ? (isDown() ? 2 : underMouse() ? 1 : 0) : 0;
        const auto &skin = skins[state];
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal inset = qMax(0, skin.stroke) / 2.0;
        const QRectF area = QRectF(rect()).adjusted(inset, inset, -inset, -inset);
        if (area.isEmpty()) return;
        QPainterPath outline;
        outline.addRoundedRect(area, qMax(0, roundWidth) / 2.0, qMax(0, roundHeight) / 2.0);
        if (!transparent && !skin.gradient) painter.fillPath(outline, skin.from);
        else if (!transparent) {
            const bool doubled = skin.gradient == 3 || skin.gradient == 4;
            const bool across = skin.gradient == 2 || skin.gradient == 4;
            const auto start = skin.gradient == 6 ? area.topRight() : area.topLeft();
            const auto end = skin.gradient == 6 ? area.bottomLeft() : skin.gradient == 5 ? area.bottomRight() : across ? area.topRight() : area.bottomLeft();
            QLinearGradient gradient(start, end);
            gradient.setColorAt(0, skin.from);
            if (doubled) gradient.setColorAt(0.5, skin.to);
            gradient.setColorAt(1, doubled ? skin.from : skin.to);
            painter.fillPath(outline, gradient);
        }
        if (skin.stroke > 0) { painter.setPen(QPen(skin.border, skin.stroke)); painter.drawPath(outline); }
        QRect textArea = rect().adjusted(4, 2, -4, -2);
        if constexpr (!std::is_same_v<Base, QPushButton>) {
            const int side = qBound(0, checkMetric, qMax(0, textArea.height()));
            const QRectF mark(textArea.left(), (rect().height() - side) / 2.0, side, side);
            painter.setPen(skin.border);
            painter.setBrush(skin.from);
            if constexpr (std::is_same_v<Base, QRadioButton>) painter.drawEllipse(mark); else painter.drawRect(mark);
            if (this->isChecked()) {
                painter.setPen(QPen(checkColor, 2));
                if constexpr (std::is_same_v<Base, QRadioButton>) { painter.setBrush(checkColor); painter.drawEllipse(mark.adjusted(4, 4, -4, -4)); }
                else painter.drawPolyline(QPolygonF{mark.topLeft() + QPointF(side * .2, side * .5), mark.topLeft() + QPointF(side * .4, side * .75), mark.topLeft() + QPointF(side * .8, side * .25)});
            }
            textArea.setLeft(textArea.left() + side + 5);
        }
        const auto glyph = glyphs.value(singleGlyph ? 0 : state, glyphs.value(0));
        if (!glyph.isNull()) {
            const int x = glyphX == 0 ? textArea.left() : glyphX == 2 ? textArea.right() + 1 - glyph.width() : textArea.center().x() - glyph.width() / 2;
            const int y = glyphY == 0 ? textArea.top() : glyphY == 2 ? textArea.bottom() + 1 - glyph.height() : textArea.center().y() - glyph.height() / 2;
            painter.save();
            if (glyphAlpha) painter.setOpacity(qBound(0, opacity, 255) / 255.0);
            painter.drawImage(QPoint(x, y), glyphAlpha ? glyph : glyph.convertToFormat(QImage::Format_RGB32));
            painter.restore();
            if (glyphX == 0) textArea.setLeft(x + glyph.width() + spacing);
            else if (glyphX == 2) textArea.setRight(x - spacing);
            else if (glyphY == 0) textArea.setTop(y + glyph.height() + spacing);
            else if (glyphY == 2) textArea.setBottom(y - spacing);
        }
        const Qt::Alignment horizontal[] = {Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight};
        const Qt::Alignment vertical[] = {Qt::AlignTop, Qt::AlignVCenter, Qt::AlignBottom};
        const int alignment = horizontal[qBound(0, textX, 2)] | vertical[qBound(0, textY, 2)];
        if (skin.offset) { painter.setPen(skin.shadow); painter.drawText(textArea.translated(skin.offset, skin.offset), alignment, text()); }
        painter.setPen(skin.text);
        painter.drawText(textArea, alignment, text());
        const int count = qBound(0, dots, 32);
        for (int i = 0; i < count; ++i) {
            const qreal offset = 3.0 * (i - (count - 1) / 2.0);
            const auto center = verticalDots ? QPointF(area.left() + 4, area.center().y() + offset) : QPointF(area.center().x() + offset, area.bottom() - 4);
            painter.drawEllipse(center, 0.75, 0.75);
        }
        if (hasFocus()) { QStyleOptionFocusRect focus; focus.initFrom(this); focus.rect = rect().adjusted(3, 3, -3, -3); style()->drawPrimitive(QStyle::PE_FrameFocusRect, &focus, &painter, this); }
    }
};
using HiasmRushButton = HiasmRushControl<QPushButton>;
using HiasmRushCheckBox = HiasmRushControl<QCheckBox>;
using HiasmRushRadio = HiasmRushControl<QRadioButton>;

enum { rgVertical, rgHorizontal, rgDoubleVert, rgDoubleHorz, rgFromTopLeft, rgFromTopRight };
inline void qt_rush_slider_rule(QString &style, const char *part, const QString &axis, const char *state,
        const QString &light, const QString &dark, const QString &edge, int gradient, int stroke, int radius) {
    const auto from = qt_led_color(light, Qt::white).name();
    const auto to = qt_led_color(dark, Qt::gray).name();
    const auto border = qt_led_color(edge, Qt::gray).name();
    const bool doubled = gradient == rgDoubleVert || gradient == rgDoubleHorz;
    const bool across = gradient == rgHorizontal || gradient == rgDoubleHorz;
    const int x1 = gradient == rgFromTopRight ? 1 : 0;
    const int x2 = gradient == rgFromTopRight ? 0 : int(across || gradient == rgFromTopLeft);
    const auto stops = doubled ? QStringLiteral("stop:0 %1, stop:0.5 %2, stop:1 %1").arg(from, to)
                               : QStringLiteral("stop:0 %1, stop:1 %2").arg(from, to);
    style += QStringLiteral("QSlider::%1:%2%3 { background: qlineargradient(x1:%4,y1:0,x2:%5,y2:%6,%7);")
            .arg(QString::fromLatin1(part), axis, QString::fromLatin1(state)).arg(x1).arg(x2).arg(!across).arg(stops);
    style += QStringLiteral(" border: %1px solid %2; border-radius: %3px; }")
            .arg(qBound(0, stroke, 64)).arg(border).arg(qBound(0, radius / 2, 256));
}

class HiasmRushSlider : public QSlider {
public:
    using QSlider::QSlider;
    QStringList colors;
    int slideGradient = 0, thumbGradient = 0, hoverGradient = 0, pressGradient = 0;
    int disabledSlideGradient = 0, disabledThumbGradient = 0;
    int border = 1, hoverBorder = 1, pressBorder = 1, disabledBorder = 1;
    int slideRound = 3, thumbRound = 3, thumbLength = 20, thumbWidth = 10, tickWidth = 1;
    bool activeSlide = false;
    void setTheme(const QVariantList &values) {
        if (const auto color = qt_rush_theme_color(values.value(0)); color.isValid())
            HiasmColors::applyBackground(this, color.name());
        for (int i = 0; i < colors.size(); ++i) {
            if (const auto color = qt_rush_theme_color(values.value(i + 1)); color.isValid()) {
                colors[i] = color.name();
                if (i == 2 || i == 3) activeSlide = true;
            }
        }
        applyTheme();
    }
    void applyTheme() {
        QString css;
        const bool horizontal = orientation() == Qt::Horizontal;
        const auto axis = horizontal ? QStringLiteral("horizontal") : QStringLiteral("vertical");
        const auto rule = [&](const char *part, const char *state, int from, int edge, int gradient, int width, int radius) {
            qt_rush_slider_rule(css, part, axis, state, colors.value(from), colors.value(from + 1),
                                colors.value(edge), gradient, width, radius);
        };
        rule("groove", "", 0, 7, slideGradient, border, slideRound);
        if (activeSlide) rule(horizontal ? "sub-page" : "add-page", ":enabled", 2, 7, slideGradient, border, slideRound);
        rule("handle", "", 4, 7, thumbGradient, border, thumbRound);
        rule("groove", ":disabled", 8, 13, disabledSlideGradient, disabledBorder, slideRound);
        rule("handle", ":disabled", 10, 13, disabledThumbGradient, disabledBorder, thumbRound);
        rule("handle", ":hover:enabled", 14, 7, hoverGradient, hoverBorder, thumbRound);
        rule("handle", ":pressed:enabled", 16, 7, pressGradient, pressBorder, thumbRound);
        css += QStringLiteral("QSlider::handle:%1 { %2: %3px; } QSlider::groove:%1 { %4: %5px; }")
                .arg(axis, horizontal ? QStringLiteral("width") : QStringLiteral("height")).arg(qMax(1, thumbLength))
                .arg(horizontal ? QStringLiteral("height") : QStringLiteral("width")).arg(qMax(1, thumbWidth));
        setStyleSheet(css); update();
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QStyleOptionSlider option;
        initStyleOption(&option);
        option.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
        QPainter painter(this);
        style()->drawComplexControl(QStyle::CC_Slider, &option, &painter, this);
        if (tickPosition() == NoTicks || tickWidth <= 0) return;
        option.sliderPosition = minimum();
        const auto first = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
        option.sliderPosition = maximum();
        const auto last = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
        if (first.isEmpty() || last.isEmpty()) return;
        const auto color = qt_led_color(colors.value(isEnabled() ? 6 : 12), palette().color(QPalette::Text));
        painter.setPen(QPen(color, qBound(1, tickWidth, 64)));
        const bool horizontal = orientation() == Qt::Horizontal;
        const int start = horizontal ? first.center().x() : first.center().y();
        const int end = horizontal ? last.center().x() : last.center().y();
        const auto drawTicks = [&](int pos) {
            if (horizontal) {
                if (tickPosition() & TicksAbove) painter.drawLine(pos, 1, pos, 3);
                if (tickPosition() & TicksBelow) painter.drawLine(pos, height() - 4, pos, height() - 2);
            } else {
                if (tickPosition() & TicksLeft) painter.drawLine(1, pos, 3, pos);
                if (tickPosition() & TicksRight) painter.drawLine(width() - 4, pos, width() - 2, pos);
            }
        };
        const qint64 range = qint64(maximum()) - minimum();
        const qint64 interval = qMax(1, tickInterval());
        const qint64 pixels = qMax(1, qAbs(end - start));
        const qint64 step = interval * qMax<qint64>(1, (range + interval * pixels - 1) / (interval * pixels));
        for (qint64 value = 0; value < range; value += step)
            drawTicks(start + qRound(double(end - start) * value / range));
        drawTicks(end);
    }
};

class HiasmRushProgress : public QWidget {
public:
    using QWidget::QWidget;
    HiasmRushSkin normal{}, disabled{};
    QColor background;
    QString caption;
    int position = 0, maximum = 100, roundWidth = 0, roundHeight = 0;
    bool vertical = false, frame = false, drawProgress = true, transparent = false;
    void setTheme(const QVariantList &values) {
        if (const auto color = qt_rush_theme_color(values.value(0)); color.isValid()) background = color;
        normal.setTheme(values, 1); disabled.setTheme(values, 6); update();
    }
    void setPosition(int value) { position = qBound(0, value, maximum); update(); }
protected:
    void paintEvent(QPaintEvent *) override {
        const auto &skin = isEnabled() ? normal : disabled;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (area.isEmpty()) return;
        QPainterPath outline;
        outline.addRoundedRect(area, qMax(0, roundWidth) / 2.0, qMax(0, roundHeight) / 2.0);
        if (!transparent) painter.fillPath(outline, background);
        const double fraction = maximum > 0 ? double(position) / maximum : 0.0;
        QRectF filled = area;
        if (vertical) filled.setTop(area.bottom() - fraction * area.height());
        else filled.setWidth(fraction * area.width());
        if (!filled.isEmpty()) {
            painter.save();
            painter.setClipPath(outline);
            if (!skin.gradient) painter.fillRect(filled, skin.from);
            else {
                const bool across = skin.gradient == 2 || skin.gradient == 4;
                const bool diagonal = skin.gradient >= 5;
                const auto start = skin.gradient == 6 ? filled.topRight() : filled.topLeft();
                const auto end = diagonal ? (skin.gradient == 6 ? filled.bottomLeft() : filled.bottomRight()) :
                        (across ? filled.topRight() : filled.bottomLeft());
                QLinearGradient gradient(start, end);
                gradient.setColorAt(0, skin.from);
                if (skin.gradient == 3 || skin.gradient == 4) gradient.setColorAt(0.5, skin.to);
                gradient.setColorAt(1, skin.gradient == 3 || skin.gradient == 4 ? skin.from : skin.to);
                painter.fillRect(filled, gradient);
            }
            painter.restore();
        }
        if (frame && skin.stroke > 0) { painter.setPen(QPen(skin.border, skin.stroke)); painter.drawPath(outline); }
        auto label = caption;
        if (drawProgress) label.replace(QChar(37), QString::number(qRound(fraction * 100)) + QChar(37));
        if (skin.offset) {
            painter.setPen(skin.shadow);
            painter.drawText(area.translated(skin.offset, skin.offset), Qt::AlignCenter, label);
        }
        painter.setPen(skin.text);
        painter.drawText(area, Qt::AlignCenter, label);
    }
};
