#pragma once

#include "align_geometry.h"
#include <QApplication>
#include <QEvent>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenuBar>
#include <QPointer>
#include <QScrollArea>
#include <QSet>
#include <QStatusBar>
#include <QVariant>
#include <algorithm>

class HiasmWidgetAlign final : public QObject {
public:
    struct Control {
        QPointer<QWidget> widget;
        int side;
        int order;
    };

    explicit HiasmWidgetAlign(QWidget &form, const QByteArray &json) : QObject(&form) {
        setObjectName(QStringLiteral("hiasmWidgetAlign"));
        for (const auto value : QJsonDocument::fromJson(json).array()) {
            const auto element = value.toArray();
            elements.insert(element.at(0).toString(), {element.at(1).toInt(), int(elements.size())});
        }
        arrangeTree(&form);
        qApp->installEventFilter(this);
    }

    static HiasmWidgetAlign *forForm(QWidget &form) {
        return dynamic_cast<HiasmWidgetAlign *>(
            form.findChild<QObject *>(QStringLiteral("hiasmWidgetAlign"), Qt::FindDirectChildrenOnly));
    }

    QList<Control> siblings(QWidget *owner) const {
        QList<Control> controls;
        for (auto *child : owner->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (child->isWindow()) continue;
            const auto item = elements.constFind(child->objectName());
            if (item != elements.cend()) controls.append({child, item->side, item->order});
        }
        std::stable_sort(controls.begin(), controls.end(), [](const Control &a, const Control &b) {
            return a.order < b.order;
        });
        return controls;
    }

    QRect clientRect(QWidget *owner) const {
        auto free = owner->contentsRect();
        for (auto *menu : owner->findChildren<QMenuBar *>(QString(), Qt::FindDirectChildrenOnly))
            if (!menu->isHidden()) HiasmAlign::take(free, HiasmAlign::Top, menu->height());
        for (auto *status : owner->findChildren<QStatusBar *>(QString(), Qt::FindDirectChildrenOnly))
            if (!status->isHidden()) HiasmAlign::take(free, HiasmAlign::Bottom, status->height());
        return free;
    }

    void arrange(QWidget *owner) {
        if (!owner || arranging.contains(owner)) return;
        const auto controls = siblings(owner);
        if (std::none_of(controls.cbegin(), controls.cend(), [](const Control &c) { return c.side != HiasmAlign::None; }))
            return;
        arranging.insert(owner);
        if (auto *viewport = owner->parentWidget()) {
            if (auto *scroll = qobject_cast<QScrollArea *>(viewport->parentWidget()); scroll && scroll->widget() == owner) {
                QRect fixedBounds;
                for (auto *child : owner->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
                    if (!child->isHidden() && !child->isWindow() && elements.value(child->objectName()).side == HiasmAlign::None)
                        fixedBounds = fixedBounds.united(child->geometry());
                owner->setMinimumSize(qMax(0, fixedBounds.right() + 1), qMax(0, fixedBounds.bottom() + 1));
            }
        }
        auto free = clientRect(owner);
        for (int pass = 0; pass < 3; ++pass) {
            for (const auto &control : controls) {
                auto *widget = control.widget.data();
                if (!widget || widget->isHidden() || control.side == HiasmAlign::None ||
                    HiasmAlign::pass(control.side) != pass) continue;
                const auto requested = preferredSize(widget);
                const auto geometry = HiasmAlign::take(free, control.side,
                    HiasmAlign::vertical(control.side) ? requested.height() : requested.width());
                widget->setProperty(preferredProperty, requested);
                widget->setGeometry(geometry);
                if (control.widget) widget->setProperty(appliedProperty, widget->size());
            }
        }
        arranging.remove(owner);
    }

    void resizeFromSplitter(QWidget *widget, bool height, int extent) {
        auto size = preferredSize(widget);
        if (height) size.setHeight(extent);
        else size.setWidth(extent);
        const auto side = elements.value(widget->objectName()).side;
        if (side == HiasmAlign::None) widget->resize(size);
        else widget->setProperty(preferredProperty, size);
        arrange(widget->parentWidget());
    }

    void setAlignment(QWidget *widget, int side) {
        auto item = elements.find(widget->objectName());
        if (item == elements.end()) return;
        item->side = qBound(int(HiasmAlign::None), side, int(HiasmAlign::Client));
        arrange(widget->parentWidget());
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        auto *widget = qobject_cast<QWidget *>(watched);
        if (!widget) return false;
        const auto type = event->type();
        if (type == QEvent::Resize || type == QEvent::Show || type == QEvent::ContentsRectChange) arrange(widget);
        if (type != QEvent::Resize && type != QEvent::Show && type != QEvent::Hide && type != QEvent::ParentChange) return false;
        if (elements.contains(widget->objectName()) || qobject_cast<QMenuBar *>(widget) || qobject_cast<QStatusBar *>(widget))
            arrange(widget->parentWidget());
        return false;
    }

private:
    struct Element { int side = HiasmAlign::None, order = 0; };
    static constexpr auto preferredProperty = "_hiasm_align_preferred";
    static constexpr auto appliedProperty = "_hiasm_align_applied";
    QHash<QString, Element> elements;
    QSet<QWidget *> arranging;

    static QSize preferredSize(const QWidget *widget) {
        const auto applied = widget->property(appliedProperty).toSize();
        const auto current = widget->size();
        auto preferred = widget->property(preferredProperty).toSize();
        if (!preferred.isValid()) return current;
        if (applied.isValid() && applied.width() != current.width()) preferred.setWidth(current.width());
        if (applied.isValid() && applied.height() != current.height()) preferred.setHeight(current.height());
        return preferred;
    }

    void arrangeTree(QWidget *owner) {
        arrange(owner);
        for (auto *child : owner->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) arrangeTree(child);
    }
};
