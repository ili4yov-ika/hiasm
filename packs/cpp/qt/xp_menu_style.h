#pragma once

#include <QPainter>
#include <QProxyStyle>
#include <QStyleOptionMenuItem>

struct HiasmXpMenuAppearance {
    int iconSize = 16;
    int extraWidth = 0;
    bool gutter = true;
    bool longSeparator = false;
    bool selectionFrame = true;
    bool flatSelect = true;
    bool reverseGutter = false;
    bool bumpText = false;
    QColor menuBackground, selectionLight, selectionDark, gutterLight, gutterDark;
    QColor selectionText, checkColor, selectedCheckColor;
};

class HiasmXpMenuStyle final : public QProxyStyle {
public:
    HiasmXpMenuStyle(const HiasmXpMenuAppearance &appearance, QObject *owner, const QImage *image = nullptr)
        : appearance(appearance), image(image) {
        setParent(owner);
    }

    int pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const override {
        if (metric == PM_MenuHMargin) return image ? image->width() : 0;
        if (metric == PM_MenuVMargin) return 0;
        if (metric == PM_MenuPanelWidth) return 1;
        return QProxyStyle::pixelMetric(metric, option, widget);
    }

    QSize sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size,
                           const QWidget *widget) const override {
        const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (type != CT_MenuItem || !item) return QProxyStyle::sizeFromContents(type, option, size, widget);
        if (item->menuItemType == QStyleOptionMenuItem::Separator) return {10, 5};
        const int height = qMax(appearance.iconSize + 4, item->fontMetrics.height() + 4);
        const int width = size.width() + gutterWidth(*item) + 22 + qBound(0, appearance.extraWidth, 1024);
        return {width, height};
    }

    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget) const override {
        if (element == PE_PanelMenu) {
            painter->fillRect(option->rect, color(appearance.menuBackground, option->palette.window()));
            const auto pen = painter->pen();
            painter->setPen(option->palette.dark().color());
            painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
            painter->setPen(pen);
            return;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }

    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget) const override {
        const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (!item || (element != CE_MenuItem && element != CE_MenuBarItem)) {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }
        const auto &palette = item->palette;
        const QRect bounds = item->rect;
        const bool bar = element == CE_MenuBarItem;
        const bool enabled = item->state.testFlag(State_Enabled);
        const bool selected = enabled && (item->state.testFlag(State_Selected) || item->state.testFlag(State_Sunken));
        const auto dark = color(appearance.selectionDark, palette.highlight());
        const auto light = color(appearance.selectionLight, palette.highlight());
        const auto gutterDark = color(appearance.gutterDark, palette.midlight());
        const auto gutterLight = color(appearance.gutterLight, palette.button());
        const int gutter = bar ? 0 : gutterWidth(*item);
        painter->save();
        painter->setClipRect(bounds, Qt::IntersectClip);
        if (selected) {
            fill(painter, bounds, dark, light, bar || !appearance.flatSelect, false);
            if (appearance.selectionFrame) frame(painter, bounds, dark.darker(150));
        } else {
            painter->fillRect(bounds, bar ? palette.button().color() : color(appearance.menuBackground, palette.window()));
            if (gutter) fill(painter, QRect(bounds.topLeft(), QSize(gutter, bounds.height())),
                             gutterDark, gutterLight, true, !appearance.reverseGutter);
        }

        if (item->menuItemType == QStyleOptionMenuItem::Separator) {
            const int offset = appearance.longSeparator ? 2 : gutter + 5;
            painter->setPen(gutterDark.darker(140));
            painter->drawLine(bounds.left() + offset, bounds.center().y(), bounds.right() - 2, bounds.center().y());
        } else {
            if (gutter) drawImage(*item, painter, selected, enabled, gutter, dark);
            drawCaption(*item, painter, bar, selected, enabled, gutter, dark, light);
        }
        painter->restore();
    }

private:
    const HiasmXpMenuAppearance &appearance;
    const QImage *image;

    static QColor color(const QColor &value, const QBrush &fallback) {
        return value.isValid() ? value : fallback.color();
    }

    int gutterWidth(const QStyleOptionMenuItem &item) const {
        return appearance.gutter ? qMax(appearance.iconSize + 5, item.fontMetrics.height() + 8) : 0;
    }

    static void fill(QPainter *painter, const QRect &bounds, const QColor &dark, const QColor &light,
                     bool gradient, bool horizontal) {
        if (!gradient) {
            painter->fillRect(bounds, light);
            return;
        }
        QLinearGradient brush(bounds.topLeft(), horizontal ? bounds.topRight() : bounds.bottomLeft());
        brush.setColorAt(0, light);
        brush.setColorAt(1, dark);
        painter->fillRect(bounds, brush);
    }

    static void frame(QPainter *painter, const QRect &bounds, const QColor &edge) {
        painter->setPen(edge);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(bounds.adjusted(0, 0, -1, -1));
    }

    void drawImage(const QStyleOptionMenuItem &item, QPainter *painter, bool selected, bool enabled,
                   int gutter, const QColor &edge) const {
        const auto bounds = item.rect;
        QRect iconArea(0, 0, appearance.iconSize, appearance.iconSize);
        iconArea.moveCenter({bounds.left() + gutter / 2, bounds.center().y()});
        if (item.checked) {
            const auto checkBackground = color(appearance.selectedCheckColor, item.palette.highlight());
            const auto box = iconArea.adjusted(-1, -1, 1, 1);
            painter->fillRect(box, selected ? checkBackground.darker(140) : checkBackground);
            frame(painter, box, edge.darker(150));
        }
        if (!item.icon.isNull()) {
            item.icon.paint(painter, iconArea, Qt::AlignCenter, enabled ? (selected ? QIcon::Active : QIcon::Normal) : QIcon::Disabled);
        } else if (item.checked) {
            const auto ink = color(appearance.checkColor, item.palette.text());
            const auto center = iconArea.center();
            painter->setPen(QPen(ink, 2));
            if (item.checkType == QStyleOptionMenuItem::Exclusive) {
                painter->setBrush(ink);
                painter->drawEllipse(center, 2, 2);
            } else {
                const QPoint points[] = {center + QPoint(-4, 0), center + QPoint(-1, 3), center + QPoint(4, -3)};
                painter->drawPolyline(points, 3);
            }
        }
    }

    void drawCaption(const QStyleOptionMenuItem &item, QPainter *painter, bool bar, bool selected,
                     bool enabled, int gutter, const QColor &dark, const QColor &light) const {
        QRect textArea = item.rect.adjusted(bar ? 2 : gutter + 5, 0, bar ? -2 : -7, 0);
        const auto parts = item.text.split(u'\t');
        if (item.menuItemType == QStyleOptionMenuItem::SubMenu) {
            QStyleOption arrow(item);
            arrow.rect = QRect(textArea.right() - 6, textArea.center().y() - 4, 8, 9);
            QProxyStyle::drawPrimitive(PE_IndicatorArrowRight, &arrow, painter);
            textArea.adjust(0, 0, -10, 0);
        }
        auto font = item.font;
        const bool defaultItem = item.menuItemType == QStyleOptionMenuItem::DefaultItem;
        if (defaultItem) font.setBold(true);
        painter->setFont(font);
        const int flags = Qt::AlignVCenter | (bar ? Qt::AlignHCenter : Qt::AlignLeft) |
            Qt::TextSingleLine | Qt::TextShowMnemonic;
        if (selected && appearance.bumpText && dark != light && !defaultItem) {
            painter->setPen(dark.lighter(190));
            painter->drawText(textArea.translated(1, 1), flags, parts.value(0));
        }
        auto ink = item.palette.color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::Text);
        if (selected) ink = color(appearance.selectionText, item.palette.highlightedText());
        painter->setPen(ink);
        painter->drawText(textArea, flags, parts.value(0));
        if (parts.size() > 1) painter->drawText(textArea, Qt::AlignVCenter | Qt::AlignRight, parts.at(1));
    }
};
