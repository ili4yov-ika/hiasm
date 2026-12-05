#pragma once

#include "graphics_media.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>

namespace HiasmGraphics {

struct DocumentItem {
    QString kind, name;
    QRect area;
    QJsonObject props;
    QImage image;
    QStringList headers;
    QList<int> columnWidths;
    QList<QStringList> rows;
    QHash<QPair<int, int>, QJsonObject> cells;

    QString text(const char *key) const { return props.value(QLatin1String(key)).toString(); }
    int number(const char *key) const { return text(key).toInt(); }
};

inline DocumentItem documentItem(const QJsonObject &item) {
    DocumentItem result;
    result.kind = item.value("kind").toString();
    result.props = item.value("props").toObject();
    result.name = result.text("Name");
    const bool region = result.kind == "AS_Control";
    result.area = QRect(region ? item.value("x").toInt() : result.number("X"),
                        region ? item.value("y").toInt() : result.number("Y"),
                        result.number("Width"), result.number("Height"));
    if (result.kind == "Print_Image") {
        result.image = decode(embedded(result.text("Picture")));
    } else if (result.kind == "Print_Table") {
        for (const auto &column : result.text("Columns").split(u'\n', Qt::SkipEmptyParts)) {
            const auto fields = column.split(u'|');
            result.headers.append(fields.value(0));
            const auto width = fields.value(1).toInt();
            result.columnWidths.append(width > 0 ? width : 80);
        }
        for (const auto &row : result.text("Cells").split(u'\n', Qt::SkipEmptyParts))
            result.rows.append(row.split(u'|'));
    }
    return result;
}

class Document final : public QObject {
public:
    using QObject::QObject;

    void setItems(const QByteArray &json) {
        entries.clear();
        for (const auto &object : QJsonDocument::fromJson(json).array())
            entries.append(documentItem(object.toObject()));
    }

    DocumentItem *find(const QVariant &key) {
        if (key.metaType().id() == QMetaType::Int) {
            const int index = key.toInt();
            return index >= 0 && index < entries.size() ? &entries[index] : nullptr;
        }
        const auto name = key.toString();
        for (auto &entry : entries)
            if (entry.name.compare(name, Qt::CaseInsensitive) == 0) return &entry;
        return nullptr;
    }

    void parameters(const QString &spec) {
        const auto fields = spec.split(QRegularExpression(QStringLiteral("[;\\r\\n]+")), Qt::SkipEmptyParts);
        for (const auto &line : fields) {
            const auto equal = line.indexOf(u'=');
            if (equal > 0) replacements.insert(line.first(equal).trimmed(), line.sliced(equal + 1));
        }
    }
    QMap<QString, QString> replacements;

    void render(QImage &image, QPoint offset) const {
        QPainter painter(&image);
        painter.translate(offset);
        for (const auto &item : entries) {
            const auto area = item.area;
            if (area.isEmpty()) continue;
            painter.save();
            painter.setClipRect(area, Qt::IntersectClip);
            if (item.kind == "Print_Table") table(painter, item);
            else {
                painter.setPen(pen(color(item.text("FrameColor")), item.number("FrameSize"), item.number("FrameStyle")));
                painter.setBrush(item.number("BackStyle") ? QBrush(color(item.text("BackColor"), Qt::white)) : Qt::NoBrush);
                if (item.kind == "Print_Shape") shape(painter, item);
                else if (item.kind == "Print_GradientRect") {
                    painter.setBrush(gradient(area, color(item.text("Grad1Color"), Qt::white),
                        color(item.text("Grad2Color")), item.number("Orientation") == 0 ? 1 : 0, false));
                    painter.drawRect(area);
                } else {
                    painter.drawRect(area);
                    if (item.kind == "Print_Text") text(painter, item);
                    else if (item.kind == "Print_Image") picture(painter, item);
                }
            }
            painter.restore();
        }
    }

    static Document *named(QWidget &form, const QString &name) {
        if (name.isEmpty()) return nullptr;
        return dynamic_cast<Document *>(form.findChild<QObject *>(name));
    }

private:
    void text(QPainter &painter, const DocumentItem &item) const {
        QColor ink(Qt::black);
        const auto type = font(item.text("Font"), &ink);
        painter.setFont(type);
        painter.setPen(ink);
        const int horizontal[]{Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight};
        const int vertical[]{Qt::AlignTop, Qt::AlignVCenter, Qt::AlignBottom};
        auto value = item.text("Text");
        for (auto iterator = replacements.cbegin(); iterator != replacements.cend(); ++iterator)
            value.replace(u'%' + iterator.key() + u'%', iterator.value());
        painter.drawText(item.area.adjusted(item.number("Left"), item.number("Top"), -item.number("Right"), -item.number("Bottom")),
            horizontal[qBound(0, item.number("Horizontal"), 2)] | vertical[qBound(0, item.number("Vertical"), 2)] |
                Qt::TextWordWrap, value);
    }

    static void shape(QPainter &painter, const DocumentItem &item) {
        const auto area = item.area;
        const int kind = item.number("Type");
        if (item.number("Shadow") == 0 && kind < 4)
            painter.fillRect(area.translated(2, 2), QColor(0, 0, 0, 72));
        switch (kind) {
        case 1: painter.drawEllipse(area); break;
        case 2: painter.drawRoundedRect(area, 6, 6); break;
        case 3: painter.drawPolygon(QPolygon({{area.center().x(), area.top()}, {area.right(), area.center().y()},
            {area.center().x(), area.bottom()}, {area.left(), area.center().y()}})); break;
        case 4: painter.drawLine(area.left(), area.top(), area.right(), area.top()); break;
        case 5: painter.drawLine(area.left(), area.top(), area.left(), area.bottom()); break;
        default: painter.drawRect(area);
        }
    }

    static void picture(QPainter &painter, const DocumentItem &item) {
        const auto &image = item.image;
        if (image.isNull()) return;
        const auto area = item.area;
        switch (item.number("ViewStyle")) {
        case 0: painter.drawImage(area.center() - QPoint(image.width() / 2, image.height() / 2), image); break;
        case 1: painter.drawImage(area, image); break;
        case 2:
        case 5: {
            const auto size = image.size().scaled(area.size(), item.number("ViewStyle") == 2 ? Qt::KeepAspectRatio : Qt::KeepAspectRatioByExpanding);
            painter.drawImage(QRect(area.center() - QPoint(size.width() / 2, size.height() / 2), size), image);
            break;
        }
        case 3: painter.drawTiledPixmap(area, QPixmap::fromImage(image)); break;
        default: painter.drawImage(area.topLeft(), image);
        }
    }

    static void table(QPainter &painter, const DocumentItem &item) {
        if (item.number("Visible") != 0 || item.headers.isEmpty()) return;
        const int height = qBound(1, item.number("RowHeight"), 4096);
        const int top = item.area.top() + item.number("Top");
        if (item.number("TableTrans") != 0) painter.fillRect(item.area, color(item.text("TableBackColor"), Qt::white));
        const int rowCount = qMin(int(item.rows.size()), 1 + item.area.height() / height);
        for (int row = -1; row < rowCount; ++row) {
            int x = item.area.left() + item.number("Left");
            for (int column = 0; column < item.headers.size() && x < item.area.right(); ++column) {
                const int width = qBound(1, item.columnWidths.at(column), imageLimit);
                const QRect area(x, top + (row + 1) * height, width, height);
                const bool header = row < 0;
                const auto style = item.cells.value({column, row});
                const auto fontSpec = style.value("Font").toString(item.text(header ? "HeadFont" : "CellFont"));
                const auto background = style.value("Background").toString(item.text(header ? "HeadBackColor" : "CellBackColor"));
                if (style.value("Transparent").toString(item.text(header ? "HeadTrans" : "CellTrans")).toInt())
                    painter.fillRect(area, color(background, Qt::white));
                painter.setPen(pen(color(style.value("Color").toString(item.text("CBorderColor"))),
                    style.value("Size").toString(item.text("CBorderSize")).toInt(),
                    style.value("Style").toString(item.text("CBorderStyle")).toInt()));
                painter.drawRect(area);
                QColor ink(Qt::black);
                painter.setFont(font(fontSpec, &ink));
                painter.setPen(ink);
                painter.drawText(area.adjusted(3, 0, -3, 0), Qt::AlignVCenter | Qt::AlignLeft,
                    header ? item.headers.at(column) : item.rows.at(row).value(column));
                x += width + qBound(0, item.number("Spacing"), 1024);
            }
        }
    }

    QList<DocumentItem> entries;
};

class Skin final : public QWidget {
public:
    explicit Skin(QWidget *parent) : QWidget(parent) { setMouseTracking(true); }
    QImage normal, hover, down;
    bool hand = false;
    std::function<void(const QString &)> entered, left, pressed, released;

    void setRegions(const QByteArray &json) {
        for (const auto &entry : QJsonDocument::fromJson(json).array()) {
            const auto item = documentItem(entry.toObject());
            if (item.kind != "AS_Control") continue;
            Region region{item.name, item.area, item.number("Type"), {}};
            if (region.type)
                region.image = blank(region.rect.width(), region.rect.height(),
                    item.number("Transparent") == 0 ? Qt::transparent : color(item.text("Color"), Qt::white));
            regions.append(std::move(region));
        }
    }

    struct Region { QString name; QRect rect; int type; QImage image; };
    Region *area(const QString &name) {
        for (auto &region : regions)
            if (region.name.compare(name, Qt::CaseInsensitive) == 0 && region.type) return &region;
        return nullptr;
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette().window());
        painter.drawImage(0, 0, normal);
        if (active >= 0) {
            const auto &area = regions.at(active).rect;
            const auto &image = selected == active && !down.isNull() ? down : hover;
            if (!image.isNull()) painter.drawImage(area, image, area);
        }
        for (const auto &region : regions) if (!region.image.isNull())
            painter.drawImage(region.rect.topLeft(), region.image);
    }

    void mouseMoveEvent(QMouseEvent *event) override { select(position(event)); }
    void mousePressEvent(QMouseEvent *event) override {
        select(position(event));
        selected = active;
        update();
        if (selected >= 0 && pressed) pressed(regions.at(selected).name);
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        select(position(event));
        const int index = selected;
        selected = -1;
        update();
        if (index >= 0 && index == active && released) released(regions.at(index).name);
    }
    void leaveEvent(QEvent *) override { select(-1); }

private:
    int position(const QMouseEvent *event) const {
        const auto point = event->position().toPoint();
        for (int i = int(regions.size()) - 1; i >= 0; --i)
            if (regions.at(i).type != 1 && regions.at(i).rect.contains(point)) return i;
        return -1;
    }
    void select(int index) {
        if (active == index) return;
        const int previous = active;
        active = index;
        if (hand && index >= 0) setCursor(Qt::PointingHandCursor);
        else unsetCursor();
        update();
        if (previous >= 0 && left) left(regions.at(previous).name);
        if (index >= 0 && entered) entered(regions.at(index).name);
    }

    QList<Region> regions;
    int active = -1, selected = -1;
};

struct SkinPaint : QObject {
    using QObject::QObject;
    Skin::Region *region = nullptr;
    QImage empty;
    QImage &bitmap() { return region ? region->image : empty; }
    QRect rect() const { return region ? region->rect : QRect(); }
};

} // namespace HiasmGraphics
