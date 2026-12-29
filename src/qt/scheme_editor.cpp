#include "scheme_editor.h"
#include "appearance.h"
#include "core_editor_script.h"
#include "core_ftp_dialog.h"
#include "studio_tools.h"
#include "element_config.h"
#include "form_canvas.h"
#include "legacy_build.h"
#include "package_paths.h"
#include "package_ports.h"
#include "path_property.h"
#include "project_type.h"
#include "property_image_editor.h"
#include "../../packs/cpp/qt/widget_theme_colors.h"
#include "../../packs/cpp/qt/legacy_text.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include "../RTCG/CGTShare.h"
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStyleOptionButton>
#include <QTabBar>
#include <QMenu>
#include <QPainter>
#include <array>
#include <algorithm>

#include <QCoreApplication>
#include <QApplication>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QHash>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPointer>
#include <QScrollBar>
#include <QSet>
#include <QSysInfo>
#include <QTextBlock>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QWheelEvent>
#include <limits>

namespace {
QString trEditor(const char *text) {
    return QCoreApplication::translate("SchemeEditor", text);
}

QString hintTemplate(QString format, const QString &fallback, std::initializer_list<QPair<QString, QString>> entries) {
    if (format.isEmpty()) return fallback;
    for (const auto &[token, value] : entries) format.replace(token, value);
    return format;
}

QPointF snapToStep(QPointF position, int step) {
    return {qRound64(position.x() / step) * qreal(step), qRound64(position.y() / step) * qreal(step)};
}

enum ItemRole { FrameRole = 4, MinimumFrameSizeRole, ElementIdRole, HintIndexRole, PortOwnerRole };

QString propertyText(QString value) {
    QStringList lines;
    if (decodeSchemeLines(value, lines)) return lines.join(u'\n');
    if (value.startsWith(u'"') && value.endsWith(u'"')) return value.mid(1, value.size() - 2);
    return value;
}

QString scriptValue(const QVariant &value, int type) {
    const auto text = value.toString();
    if (type == data_list) return encodeSchemeLines(text.split(u'\n'));
    if (text.contains(u'\n') || text.contains(u'\r')) return {};
    if (type == data_str || type == 0) {
        return u'"' + text + u'"';
    }
    if (type == data_data) {
        if (value.typeId() == QMetaType::QString) return QStringLiteral("String(%1)").arg(text);
        return QStringLiteral("Real(%1)").arg(value.toDouble());
    }
    return text;
}

QFileInfo linkedSchemeFile(const SchemeElement &element, const QString &projectFile) {
    const auto path = propertyText(element.value("SHA"));
    if (path.isEmpty() || (projectFile.isEmpty() && !QDir::isAbsolutePath(path))) return {};
    const QFileInfo file(QDir(QFileInfo(projectFile).absolutePath()), path);
    if (!file.isFile() || file.suffix().compare(QStringLiteral("sha"), Qt::CaseInsensitive) != 0) return {};
    return file;
}

QImage schemeThumbnail(const SchemeLayer &layer, const QString &root, const QString &pack, const QPalette &palette) {
    if (layer.elements.isEmpty()) return {};
    QImage image(QSize(400, 280), QImage::Format_ARGB32_Premultiplied);
    image.fill(palette.color(QPalette::Base));
    QHash<int, QPointF> centers;
    QRectF bounds;
    for (const auto &element : layer.elements) {
        const QRectF box(element.position, QSizeF(28, 28));
        bounds = bounds.united(box);
        centers.insert(element.id, box.center());
    }
    for (const auto &connection : layer.connections)
        for (const auto &bend : connection.bends) bounds = bounds.united(QRectF(bend, QSizeF(1, 1)));
    bounds.adjust(-12, -12, 12, 12);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto scale = qMin(image.width() / bounds.width(), image.height() / bounds.height());
    painter.translate(QPointF(image.rect().center()));
    painter.scale(scale, scale);
    painter.translate(-bounds.center());
    painter.setPen(QPen(palette.color(QPalette::Text), 0));
    for (const auto &connection : layer.connections) {
        if (!centers.contains(connection.targetId)) continue;
        QPolygonF path{centers.value(layer.elements.at(connection.source).id)};
        path.append(connection.bends);
        path.append(centers.value(connection.targetId));
        painter.drawPolyline(path);
    }
    painter.setPen(QPen(palette.color(QPalette::Mid), 0));
    painter.setBrush(palette.brush(QPalette::Button));
    for (const auto &element : layer.elements) {
        const QRectF box(element.position, QSizeF(28, 28));
        painter.drawRect(box);
        elementIcon(root, pack, element.name).paint(&painter, box.adjusted(6, 6, -6, -6).toRect());
    }
    return image;
}

class SchemeElementItem : public QGraphicsRectItem {
public:
    using QGraphicsRectItem::QGraphicsRectItem;
    bool selectionFrame = true, selectionColor = false;
    QColor highlight;

protected:
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override {
        auto base = *option;
        base.state.setFlag(QStyle::State_Selected, false);
        QGraphicsRectItem::paint(painter, &base, widget);
        paintSelection(painter);
    }

    void paintSelection(QPainter *painter) const {
        if (!isSelected()) return;
        if (selectionColor) {
            auto fill = highlight;
            fill.setAlpha(70);
            painter->fillRect(rect(), fill);
        }
        if (selectionFrame) {
            painter->setBrush(Qt::NoBrush);
            painter->setPen(QPen(highlight, 0, Qt::DashLine));
            painter->drawRect(rect());
        }
    }
};

class CoreAnnotationItem final : public SchemeElementItem {
public:
    CoreAnnotationItem(const QString &name, const ElementConfig &config,
                       const QList<QPair<QString, QString>> &values, const QRectF &rect,
                       const QPalette &colors, const QFont &font, bool legacy, QImage picture)
        : SchemeElementItem(rect), name_(name), colors_(colors), font_(font), legacy_(legacy) {
        for (const auto &property : config.properties)
            properties_.insert(property.name, QString::fromUtf8(property.initial));
        for (const auto &[name, value] : values) properties_.insert(name.toUtf8(), value);
        const auto fontValue = properties_.value("Font");
        const auto fontFields = fontValue.startsWith(u'[') && fontValue.endsWith(u']') ?
            fontValue.mid(1, fontValue.size() - 2).split(u',') : QStringList();
        if (fontFields.size() >= 3) {
            if (!fontFields.at(0).isEmpty()) font_.setFamily(fontFields.at(0));
            const int size = fontFields.at(1).toInt(), style = fontFields.at(2).toInt();
            if (size > 0) font_.setPointSize(qMin(120, size));
            font_.setBold(style & 1);
            font_.setItalic(style & 2);
            font_.setUnderline(style & 4);
            font_.setStrikeOut(style & 8);
            foreground_ = HiasmColors::resolve(fontFields.value(3), colors_);
        }
        shape_ = name_ == "Shape";
        linked_ = name_ == "LinkTip";
        if (picture.isNull()) picture = decodePropertyImage(properties_.value("Picture"));
        if (!picture.isNull() && properties_.value("Transparent") == "0") {
            const auto key = HiasmColors::resolve(properties_.value("TransparentColor"), colors_);
            if (key.isValid()) {
                picture = picture.convertToFormat(QImage::Format_ARGB32);
                for (int y = 0; y < picture.height(); ++y) {
                    auto *row = reinterpret_cast<QRgb *>(picture.scanLine(y));
                    for (int x = 0; x < picture.width(); ++x)
                        if ((row[x] | 0xff000000u) == key.rgb()) row[x] = 0;
                }
            }
        }
        image_ = QPixmap::fromImage(picture);
        if (linked_) {
            font_.setUnderline(true);
            link_ = propertyText(properties_.value("Link"));
            const auto protocol = link_.indexOf(QStringLiteral("://"));
            const auto equals = link_.indexOf(u'=');
            text_ = equals >= 0 && (protocol < 0 || equals < protocol) ? link_.left(equals) : link_;
            if (equals >= 0 && (protocol < 0 || equals < protocol)) link_ = link_.mid(equals + 1);
            setCursor(Qt::PointingHandCursor);
        } else {
            if (name_ == "VisualStrings") {
                QStringList lines;
                if (decodeSchemeLines(properties_.value("Lines"), lines)) text_ = lines.join(u'\n');
                else text_ = propertyText(properties_.value("Lines")).replace(QStringLiteral("#13#10"), QStringLiteral("\n"));
                properties_.insert("HAlign", QStringLiteral("0"));
                properties_.insert("VAlign", QStringLiteral("0"));
            } else text_ = propertyText(properties_.value(shape_ ? "Text" : "Info"));
            link_ = propertyText(properties_.value("Link"));
        }
    }

    QUrl webLink() const {
        const QUrl url(link_);
        return (url.scheme() == "https" || url.scheme() == "http") && !url.host().isEmpty() ? url : QUrl();
    }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override {
        painter->save();
        const auto area = rect().adjusted(0.5, 0.5, -0.5, -0.5);
        const int frame = properties_.value("Frame").toInt();
        if (name_ == "SDKBtn") {
            QStyleOptionButton button;
            button.rect = area.toRect();
            button.palette = colors_;
            button.text = propertyText(properties_.value("Caption"));
            button.state = QStyle::State_Enabled | (isSelected() ? QStyle::State_HasFocus : QStyle::State_None);
            QApplication::style()->drawControl(QStyle::CE_PushButton, &button, painter);
        } else if (shape_) {
            const auto penColor = HiasmColors::resolve(properties_.value("PColor"), colors_);
            const auto fill = HiasmColors::resolve(properties_.value("Color"), colors_);
            const int penStyle = qBound(0, properties_.value("PStyle").toInt(), 4);
            painter->setPen(QPen(penColor.isValid() ? penColor : colors_.color(QPalette::Text),
                                 qBound(1, properties_.value("PWidth").toInt(), 12), Qt::PenStyle(penStyle + 1)));
            if (properties_.value("Transparent").toInt() != 0 && fill.isValid()) painter->setBrush(fill);
            const QPointF center = area.center();
            switch (properties_.value("Type").toInt()) {
            case 1: painter->drawEllipse(area); break;
            case 2: painter->drawRoundedRect(area, 5, 5); break;
            case 3: painter->drawPolygon(QPolygonF{{center.x(), area.top()}, {area.right(), center.y()},
                                                  {center.x(), area.bottom()}, {area.left(), center.y()}}); break;
            default: painter->drawRect(area); break;
            }
        } else if (name_ == "InfoTip" || name_ == "PointHint") {
            const bool legacyFrame = legacy_ || name_ == "PointHint";
            if (properties_.value("Transparent").toInt() != 0)
                painter->fillRect(area, colors_.brush(QPalette::ToolTipBase));
            if (frame == 3) {
                QLinearGradient stroke(area.topLeft(), area.bottomRight());
                stroke.setColorAt(0, colors_.color(QPalette::Highlight));
                stroke.setColorAt(1, colors_.color(QPalette::Mid));
                painter->setPen(QPen(QBrush(stroke), 1));
                painter->drawRect(area);
            } else if (frame != (legacyFrame ? 1 : 0)) {
                painter->setPen(QPen(colors_.color(QPalette::Mid), 1, frame == (legacyFrame ? 0 : 2) ? Qt::DotLine : Qt::SolidLine));
                painter->drawRect(area);
            }
        } else if (!linked_ && frame == 0 && name_ != "VisualStrings") {
            painter->setPen(colors_.color(QPalette::Mid));
            painter->drawRect(area);
        }
        if (!image_.isNull()) {
            const auto size = image_.size().scaled(area.size().toSize(), Qt::KeepAspectRatio);
            painter->drawPixmap(QRect((area.center() - QPointF(size.width()/2.0, size.height()/2.0)).toPoint(), size), image_);
        }
        if (!text_.isEmpty() && name_ != "SDKBtn") {
            const Qt::Alignment horizontal[] = {Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight};
            const Qt::Alignment vertical[] = {Qt::AlignTop, Qt::AlignVCenter, Qt::AlignBottom};
            const int h = properties_.value("HAlign", QStringLiteral("1")).toInt();
            const int v = properties_.value("VAlign", QStringLiteral("1")).toInt();
            const int margin = qBound(2, properties_.value("Margin").toInt(), 24);
            const auto ink = linked_ ? colors_.color(QPalette::Link) : colors_.color(QPalette::Text);
            painter->setFont(font_);
            painter->setPen(foreground_.isValid() && !linked_ ? foreground_ : ink);
            painter->drawText(area.adjusted(margin, 1, -margin, -1), horizontal[qBound(0,h,2)] |
                              vertical[qBound(0,v,2)] | Qt::TextWordWrap, text_);
        }
        paintSelection(painter);
        painter->restore();
    }

private:
    QString name_, text_, link_;
    QHash<QByteArray, QString> properties_;
    QPalette colors_;
    QFont font_;
    QColor foreground_;
    QPixmap image_;
    bool legacy_, shape_, linked_;
};

class LevelLink final : public QToolButton {
public:
    LevelLink(const QString &name, QWidget *parent) : QToolButton(parent) {
        setText(name);
        setAutoRaise(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
    }

protected:
    void enterEvent(QEnterEvent *event) override {
        setUnderline(true);
        QToolButton::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override {
        setUnderline(false);
        QToolButton::leaveEvent(event);
    }

private:
    void setUnderline(bool enabled) {
        auto style = font();
        style.setUnderline(enabled);
        setFont(style);
    }
};

class SdkFrameItem final : public SchemeElementItem {
public:
    using SchemeElementItem::SchemeElementItem;
    QRectF boundingRect() const override { return rect().adjusted(-4,-4,4,4); }
    QPainterPath shape() const override {
        QPainterPath border;
        border.addRect(boundingRect());
        border.addRect(rect().adjusted(4,4,-4,-4));
        return border;
    }
};

int frameProperty(const SchemeElement &element, const QString &name, int fallback) {
    for (const auto &[key, text] : element.properties) {
        if (key != name && key != u'@' + name) continue;
        bool valid;
        const int value = text.toInt(&valid);
        if (valid) return qMax(0, value);
    }
    return fallback;
}

// Intersect the line from the centre toward the next waypoint with the node.
QPointF wireAnchor(const QRectF &rect, const QPointF &toward) {
    const QPointF delta = toward - rect.center();
    const auto factor = qMax(qAbs(delta.x()) / (rect.width() / 2),
                             qAbs(delta.y()) / (rect.height() / 2));
    return factor > 0 ? rect.center() + delta / factor : rect.center();
}

QPainterPath wirePath(const QPointF &start, const QPointF &end, const QList<QPointF> &bends,
                      bool data, const QRectF &source, const QRectF &target) {
    QPainterPath path(start);
    if (!bends.isEmpty()) {
        for (const auto &bend : bends) path.lineTo(bend);
    } else {
        // Project event and data wires onto their outgoing axis (right or up).
        const auto project = [data](QPointF p) { return data ? QPointF(-p.y(), p.x()) : p; };
        const auto line = [&](qreal u, qreal v) { path.lineTo(data ? QPointF(v, -u) : QPointF(u, v)); };
        const auto a = project(start), b = project(end);
        // A forward route fits between the ports even when the gap is narrow.
        if (b.x() >= a.x()) {
            if (a.y() != b.y()) {
                const auto mid = (a.x() + b.x()) / 2;
                line(mid, a.y());
                line(mid, b.y());
            }
        } else {
            constexpr int gap = 14;
            const auto s1 = project(source.topLeft()).y(), s2 = project(source.bottomRight()).y();
            const auto t1 = project(target.topLeft()).y(), t2 = project(target.bottomRight()).y();
            qreal across;
            if (s2 < t1) across = (s2 + t1) / 2;
            else if (t2 < s1) across = (t2 + s1) / 2;
            else {
                const auto low = qMin(s1,t1) - gap, high = qMax(s2,t2) + gap;
                across = a.y() + b.y() - 2 * low <= 2 * high - a.y() - b.y() ? low : high;
            }
            line(a.x() + gap, a.y());
            line(a.x() + gap, across);
            line(b.x() - gap, across);
            line(b.x() - gap, b.y());
        }
    }
    path.lineTo(end);
    return path;
}

QPainterPath wirePolyline(const QList<QPointF> &vertices) {
    QPainterPath path(vertices.first());
    for (qsizetype i = 1; i < vertices.size(); ++i) path.lineTo(vertices.at(i));
    return path;
}

QGraphicsItem *elementItem(QGraphicsItem *item) {
    while (item && item->parentItem())
        item = item->parentItem();
    return item && item->data(0).isValid() ? item : nullptr;
}

bool isSourcePort(const SchemeLayer &layer, const SchemeConnection &link, int id, const QString &name) {
    return layer.elements.at(link.source).id == id && link.sourcePoint.compare(name, Qt::CaseInsensitive) == 0;
}

bool isTargetPort(const SchemeConnection &link, int id, const QString &name) {
    return link.targetId == id && link.targetPoint.compare(name, Qt::CaseInsensitive) == 0;
}

QList<int> connectionsAtPort(const SchemeLayer &layer, int id, const QString &name) {
    QList<int> found;
    for (int i = 0; i < layer.connections.size(); ++i) {
        const auto &link = layer.connections.at(i);
        if (isSourcePort(layer, link, id, name) || isTargetPort(link, id, name)) found.append(i);
    }
    return found;
}
}

SchemeEditor::SchemeEditor(const QString &source, const QString &fileName, const SchemeFileFormat &format,
                           QWidget *parent)
    : QWidget(parent), scene_(new QGraphicsScene(this)), fileName_(fileName), format_(format) {
    ui_.setupUi(this);
    form_ = new FormCanvas;
    form_->setObjectName("formDesigner");
    ui_.formScroll->setWidget(form_);
    connect(form_, &FormCanvas::previewThemeChanged, this, [this] {
        if (isFormEditorOpen()) refreshForm();
    });
    connect(form_, &FormCanvas::closeRequested, this, [this] { setFormView(false); });
    connect(form_, &FormCanvas::elementSelected, this, [this](int index) {
        if (floatingFormOpen_) {
            if (editingSource()) ui_.editorViews->setCurrentWidget(ui_.diagramPage);
            floatingFormEditing_ = true;
        }
        scene_->clearSelection();
        if (index >= 0 && index < elementItems_.size()) elementItems_.at(index)->setSelected(true);
    });
    connect(form_, &FormCanvas::geometryEdited, this, [this](int layer, int index, const QRect &before, const QRect &after, bool form) {
        commitGeometry(index, after, form, layer, before);
    });
    connect(form_, &FormCanvas::childActivated, this, [this](int index) { enterChild(index); });
    connect(form_, &FormCanvas::controlActivated, this, [this](int index) {
        if (index >= elementItems_.size()) return;
        if (!elementItems_.at(index)->isSelected() || scene_->selectedItems().size() != 1) {
            scene_->clearSelection();
            elementItems_.at(index)->setSelected(true);
        }
        emit primaryPropertyRequested();
    });
    connect(form_, &FormCanvas::placementRequested, this, &SchemeEditor::insertFormElement);
    ui_.pathLayout->setAlignment(Qt::AlignLeft);
    auto *children = new QMenu(ui_.childLevels);
    children->addAction(trEditor("No nested schemes"))->setEnabled(false);
    ui_.childLevels->setMenu(children);
    connect(children, &QMenu::aboutToShow, this, &SchemeEditor::populateChildLevels);
    connect(ui_.pathScroll->horizontalScrollBar(), &QScrollBar::rangeChanged, this, &SchemeEditor::updatePathHeight);
    ui_.sourceEditor->setPlainText(source);
    document()->setModified(false);
    connect(ui_.sourceEditor, &QPlainTextEdit::copyAvailable, this, &SchemeEditor::selectionChanged);
    ui_.canvas->setScene(scene_);
    ui_.canvas->setRenderHint(QPainter::Antialiasing);
    ui_.canvas->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    ui_.canvas->setDragMode(QGraphicsView::RubberBandDrag);
    ui_.canvas->viewport()->setMouseTracking(true);
    connect(ui_.canvas, &QGraphicsView::rubberBandChanged, this, [this](const QRect &rect) {
        if (rect.isNull()) selectIds(selectionIds());
    });
    ui_.canvas->viewport()->installEventFilter(this);
    ui_.canvas->installEventFilter(this);
    form_->installEventFilter(this);
    connect(ui_.zoomSlider, &QSlider::valueChanged, this, [this](int percent) {
        const qreal factor = percent / (100.0 * ui_.canvas->transform().m11());
        ui_.canvas->scale(factor, factor);
        ui_.zoomValue->setText(QString::number(percent) + u'%');
        emit editorActionStateChanged();
    });
    ui_.zoomSlider->setValue(studioSettings().value("editor/initialZoom", 100).toInt());
    updateStudioPreferences();

    ui_.canvas->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui_.canvas, &QWidget::customContextMenuRequested, this, &SchemeEditor::canvasMenu);
    connect(this, &SchemeEditor::selectionChanged, this, [this] {
        const auto count = scene_->selectedItems().size();
        ui_.selectionCount->setText(count ? trEditor("Selected: %1").arg(count) : QString());
    });
    connect(scene_, &QGraphicsScene::selectionChanged, this, &SchemeEditor::selectionChangedInScene);
    connect(ui_.editorViews, &QTabWidget::currentChanged, this, [this] {
        cancelPlacement();
        cancelWireDrag();
        cancelWireRouteDrag();
        cancelDiagramTool();
        const auto *view = ui_.editorViews->currentWidget();
        if (view == ui_.sourcePage) floatingFormEditing_ = false;
        ui_.zoomValue->setVisible(view == ui_.diagramPage);
        ui_.zoomSlider->setVisible(view == ui_.diagramPage);
        ui_.selectionCount->setVisible(view != ui_.sourcePage);
        if (view != ui_.sourcePage && diagramDirty_)
            refreshDiagram(false);
        else {
            updateNavigation();
            if (view == ui_.sourcePage) revealSourceLevel();
            if (isFormEditorOpen() && !diagramDirty_) refreshForm();
            else emit selectionChanged();
        }
        updateFormPresentation();
    });
    connect(document(), &QTextDocument::contentsChanged, this, [this] {
        searchLayer_ = -1;
        diagramDirty_ = true;
        if (ui_.editorViews->currentWidget() != ui_.sourcePage)
            refreshDiagram(false);
    });
    refreshDiagram(true);
}

SchemeEditor::~SchemeEditor() {
    cancelWireDrag();
    cancelWireRouteDrag();
    // Removing selected graphics items emits selectionChanged during scene destruction.
    disconnect(scene_, nullptr, this, nullptr);
}

QTextDocument *SchemeEditor::document() const { return ui_.sourceEditor->document(); }
QString SchemeEditor::source() const { return document()->toRawText().replace(QChar::ParagraphSeparator, u'\n'); }

QString SchemeEditor::packName() const {
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        const auto line = block.text().trimmed();
        if (line.isEmpty() || line.startsWith(u'*') || line.startsWith("ver(") || line.startsWith("Pos(")) continue;
        if (line.startsWith("Make(") && line.endsWith(u')'))
            return resolveSchemePack(line.mid(5, line.size() - 6).trimmed().toLower());
        break;
    }
    return {};
}

bool SchemeEditor::insertElement(const QString &name) {
    const auto position = isFormView() ? form_->positionFor(name) : std::nullopt;
    if (isFormView() && !position) return false;
    cancelPlacement();
    cancelDiagramTool();
    return position ? insertFormElement(name, position->position, position->container) : insertElement(name, std::nullopt);
}

bool SchemeEditor::insertFormElement(const QString &name, const QPoint &position, int container) {
    if (container >= 0) {
        const auto depth = navigation_.size();
        enterChild(container);
        if (depth == navigation_.size()) return false;
    }
    return insertElement(name, position);
}

bool SchemeEditor::armPlacement(const QString &name, const QIcon &icon) {
    cancelPlacement();
    cancelDiagramTool();
    if (diagramDirty_ || diagram_.errorLine || name.isEmpty()) return false;
    if (isFormView()) {
        if (!hasEditableForm() || !form_->positionFor(name)) return false;
        form_->armPlacement(name, icon);
    } else {
        if (ui_.editorViews->currentWidget() != ui_.diagramPage) return false;
        ui_.canvas->setFocus();
        placement_ = name;
        placementCursor_ = elementPlacementCursor(icon, palette());
        ui_.canvas->viewport()->setCursor(placementCursor_);
    }
    return true;
}

void SchemeEditor::cancelPlacement() {
    if (!placement_.isEmpty()) {
        placement_.clear();
        ui_.canvas->viewport()->unsetCursor();
    }
    if (form_->placementArmed()) form_->armPlacement({});
}

static QSet<int> schemeIds(const SchemeDiagram &diagram) {
    QSet<int> ids;
    for (const auto &sdk : diagram.layers)
        for (const auto &e : sdk.elements) {
            ids.insert(e.id);
            if (const auto primary = lineBreakPrimary(e)) ids.insert(primary->first);
        }
    return ids;
}

static QString dockSdk(int frame, int content) {
    return QStringLiteral("BEGIN_SDK\n  Add(EditMulti,%1,14,14)\n  {\n  }\n"
                          "  Add(DockContent,%2,56,56)\n  {\n  }\nEND_SDK\n").arg(frame).arg(content);
}

static bool canCreateChild(const QString &pack, const SchemeElement &element) {
    return !element.linkOwner && ((pack == "cpp" && element.name == "DockWidget") ||
                                 PackagePorts::nestedPanel(pack, element.name));
}

QString initialElementSource(const QString &pack, const QString &name, const ElementConfig &config, int ownerId,
                             const QPoint &position, std::optional<QPoint> formPosition,
                             const std::function<int()> &allocateId) {
    QString entry;
    const auto placement = formPosition ? QStringLiteral(" Left=%1\n Top=%2\n")
        .arg(formPosition->x()).arg(formPosition->y()) : QString();
    const bool pageControl = pack == "cpp" && PackagePorts::pageContainer(name.toUtf8());
    const bool polymorph = (pack == "cpp" || pack == "fasm2") && name == "PolymorphMulti";
    const bool directPlacement = config.sub.isEmpty() || pageControl ||
        PackagePorts::designerWidget(pack, name.toUtf8());
    auto initial = directPlacement ? placement : QString();
    if (pageControl) initial += QStringLiteral(" Childrens=#4:Page|\n Selected=\"Page\"\n");
    if (polymorph) initial += QStringLiteral(" Childrens=#5:Class|\n Selected=\"base\"\n");
    if (name == "LineBreak") initial += QStringLiteral(" Primary=[%1,-70,0]\n").arg(allocateId());
    entry += QStringLiteral("Add(%1,%2,%3,%4)\n{\n%5}\n")
        .arg(name).arg(ownerId).arg(position.x()).arg(position.y()).arg(initial);
    if (pack == "cpp" && name == "DockWidget") {
        const int frame = allocateId();
        entry += dockSdk(frame, allocateId());
    } else if (pageControl || polymorph) {
        const auto frame = [&](int id) {
            return QStringLiteral("BEGIN_SDK\n  Add(EditPolyMulti,%1,14,14)\n  {\n   WorkCount=#5:##add|8:##select|8:##delete|7:##clear|\n   VarCount=#7:##count|7:##index|\n  }\n").arg(id);
        };
        entry += frame(allocateId()) + QStringLiteral("END_SDK\n");
        entry += frame(allocateId());
        if (pageControl)
            entry += QStringLiteral("  Add(PagePanel,%1,56,56)\n  {\n   Caption=\"Page\"\n  }\n").arg(allocateId());
        entry += QStringLiteral("END_SDK\n");
    } else if (name == "DocumentTemplate" || name == "ActionSkin" ||
               ((pack == "cpp" || pack == "_base") && (name == "ViewSHA" || name == "ImageMulti"))) {
        entry += QStringLiteral("BEGIN_SDK\nEND_SDK\n");
    } else if (config.createsSdkOnInsertion()) {
        QByteArray frame = config.editClass;
        if (frame.isEmpty()) frame = config.className == "MultiElementEx" ? "EditMultiEx" :
                                     config.className == "HCMultiElement" ? "hcEditMulti" : "EditMulti";
        entry += QStringLiteral("BEGIN_SDK\n  Add(%1,%2,14,14)\n  {\n  }\n").arg(QString::fromUtf8(frame)).arg(allocateId());
        if (!config.sub.isEmpty())
            entry += QStringLiteral("  Add(%1,%2,56,56)\n  {\n%3  }\n").arg(QString::fromUtf8(config.sub)).arg(allocateId()).arg(placement);
        entry += QStringLiteral("END_SDK\n");
    }
    return entry;
}

bool SchemeEditor::insertElement(const QString &name, std::optional<QPoint> at) {
    if (ui_.editorViews->currentWidget() == ui_.sourcePage || diagramDirty_ || diagram_.errorLine) return false;
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    auto ids = schemeIds(diagram_);
    int id = 1;
    auto allocateId = [&] {
        while (ids.contains(id)) ++id;
        ids.insert(id);
        return id++;
    };
    const int ownerId = allocateId();
    const auto pack = packName();
    const auto config = elementConfig(editorPackRoot(pack), pack, name);
    const auto settings = studioSettings();
    const int containerInset = 2 * qBound(0, settings.value("editor/containerOffset", 21).toInt(), 100);
    const auto formPosition = isFormView() ? at : std::nullopt;
    QPoint position;
    if (at && !formPosition) {
        position = *at;
    } else {
        position = ui_.canvas->mapToScene(ui_.canvas->viewport()->rect().center()).toPoint();
        for (const auto *item : elementItems_) {
            if (!item->data(FrameRole).toBool()) continue;
            const auto bounds = item->mapRectToScene(item->rect()).toRect();
            position = bounds.topLeft() + QPoint(containerInset, containerInset);
            while (elementItem(scene_->itemAt(position + QPoint(12,12), QTransform()))) {
                position.rx() += 56;
                if (position.x() + 32 >= bounds.right()) { position.setX(bounds.left() + containerInset); position.ry() += 49; }
            }
            break;
        }
        while (elementItem(scene_->itemAt(position, QTransform()))) position += QPoint(14, 28);
    }
    if (settings.value("editor/snap", false).toBool())
        position = snapToStep(position, qBound(1, settings.value("editor/snapStep", 5).toInt(), 100)).toPoint();
    QTextCursor cursor(document());
    cursor.setPosition(int(layer.insertionOffset));
    QString entry;
    if (!cursor.atBlockStart()) entry += u'\n';
    entry += initialElementSource(pack, name, config, ownerId, position, formPosition, allocateId);
    cursor.insertText(entry);
    scene_->clearSelection();
    const auto &updated = diagram_.layers.at(navigation_.last().layer).elements;
    for (int i = 0; i < updated.size(); ++i)
        if (updated.at(i).id == ownerId) { elementItems_.at(i)->setSelected(true); break; }
    return true;
}

QByteArray SchemeEditor::encodedSource() const {
    const auto unicode = source();
    auto legacy = format_.windows1251 ? encodeWindows1251(unicode) : std::nullopt;
    auto text = legacy ? std::move(*legacy) : unicode.toUtf8();
    if (format_.lineEnding != "\n")
        text.replace("\n", format_.lineEnding);
    if (format_.utf8Bom || (format_.windows1251 && !legacy))
        text.prepend("\xef\xbb\xbf", 3);
    return text;
}

const SchemeElement *SchemeEditor::inspectedElement() const {
    if (ui_.editorViews->currentWidget() == ui_.sourcePage || diagram_.errorLine)
        return nullptr;
    const auto selected = scene_->selectedItems();
    if (selected.size() != 1)
        return nullptr;
    const auto index = selected.first()->data(0).toInt();
    if (isFormView()) {
        if (!hasEditableForm()) return nullptr;
        const auto target = form_->propertyTarget(index);
        return target ? &diagram_.layers.at(target->first).elements.at(target->second) : nullptr;
    }
    return &diagram_.layers.at(navigation_.last().layer).elements.at(index);
}

QList<QPair<QString, QString>> SchemeEditor::selectedProperties() const {
    const auto *inspected = inspectedElement();
    if (!inspected) return {};
    const auto &element = *inspected;
    QList<QPair<QString, QString>> result{
        {trEditor("Element"), element.name},
        {trEditor("ID"), QString::number(element.id)},
        {QStringLiteral("X"), QString::number(element.position.x())},
        {QStringLiteral("Y"), QString::number(element.position.y())}
    };
    const auto &layer = inspectedLayer();
    const auto *original = linkedOriginal(layer, element);
    const auto values = original ? linkedProperties(element, *original) : element.properties;
    result.append(values);
    const auto pack = packName();
    const auto config = elementConfig(editorPackRoot(pack), pack, element.name);
    for (const auto &p : config.properties) {
        const QString name = QString::fromUtf8(p.name);
        const auto saved = std::any_of(values.cbegin(), values.cend(),
            [&](const auto &entry) { return entry.first.compare(name, Qt::CaseInsensitive) == 0; });
        if (saved) continue;
        auto value = QString::fromUtf8(p.initial);
        if (pack == "cpp" && element.name == "MainForm" && name == "Theme") {
            const auto theme = formThemeValue(diagram_, int(&layer - diagram_.layers.constData()), element);
            if (!theme.isEmpty()) value = theme;
        }
        result.append({name, value});
    }
    return result;
}

bool SchemeEditor::changeSelectedProperty(int row, const QString &value) {
    const auto properties = selectedProperties();
    return row >= firstPropertyRow && row < properties.size() && changeSelectedProperty(properties.at(row).first, value);
}

bool SchemeEditor::changeSelectedProperty(const QString &name, const QString &value) {
    return changeSelectedProperty(name, value, std::nullopt);
}

bool SchemeEditor::changeSelectedPath(const QString &name, const QString &value, bool relative) {
    return changeSelectedProperty(name, u'"' + value + u'"', relative);
}

bool SchemeEditor::changeSelectedProperty(const QString &name, const QString &value, std::optional<bool> pathRelative) {
    const auto selected = scene_->selectedItems();
    if (selected.size() != 1 || diagramDirty_ || diagram_.errorLine || value.contains(u'\n') ||
        value.contains(u'\r') || value.contains(QChar::ParagraphSeparator)) return false;
    const auto *inspected = inspectedElement();
    if (!inspected) return false;
    const auto *target = name.startsWith(u'@') ? inspected : linkedOriginal(inspectedLayer(), *inspected);
    if (!target) return false;
    const auto &e = *target;
    QList<QPair<SchemeTextSpan, QString>> edits;
    const auto setValue = [&](const QString &key, const QString &text) {
        const auto i = e.propertyIndex(key);
        if (i < 0) edits.append({{e.bodyEnd, 0}, " " + key + "=" + text + "\n"});
        else if (e.properties.at(i).second != text) edits.append({e.propertyValues.at(i), text});
    };
    if (pathRelative.has_value())
        setValue(name + PathProperty::modeSuffix, *pathRelative ? QStringLiteral("1") : QStringLiteral("0"));
    setValue(name, value);
    if (edits.isEmpty()) return true;

    // A frame owns the same interface in two SDKs. Remove links to discarded
    // ports in both layers in the same undo operation as the property change.
    if (!isFormView() && navigation_.size() > 1 && selected.first()->data(FrameRole).toBool() && name.endsWith("Count")) {
        const auto pack = packName();
        const auto config = elementConfig(editorPackRoot(pack), pack, e.name);
        auto changed = e.properties;
        const auto index = e.propertyIndex(name);
        if (index >= 0) changed[index].second = value;
        else changed.append({name, value});
        QSet<QString> removed;
        for (const auto &port : elementPorts(config, e.properties)) removed.insert(QString::fromUtf8(port.name).toCaseFolded());
        for (const auto &port : elementPorts(config, changed)) removed.remove(QString::fromUtf8(port.name).toCaseFolded());
        const auto removeLinks = [&](int layerId, int id) {
            const auto &layer = diagram_.layers.at(layerId);
            for (const auto &link : layer.connections) {
                if ((layer.elements.at(link.source).id == id && removed.contains(link.sourcePoint.toCaseFolded())) ||
                    (link.targetId == id && removed.contains(link.targetPoint.toCaseFolded())))
                    edits.append({link.line, QString()});
            }
        };
        removeLinks(navigation_.last().layer, e.id);
        removeLinks(navigation_.at(navigation_.size() - 2).layer, navigation_.last().ownerId);
    }
    applySourceEdits(edits);
    return true;
}

const SchemeLayer &SchemeEditor::inspectedLayer() const {
    const auto index = scene_->selectedItems().first()->data(0).toInt();
    return diagram_.layers.at(isFormView() ? form_->propertyTarget(index)->first : navigation_.last().layer);
}

QStringList SchemeEditor::selectedTranslations() const {
    const auto *element = inspectedElement();
    return element ? element->translatedProperties : QStringList{};
}

std::optional<bool> SchemeEditor::selectedTranslationState(const QString &name) const {
    const auto *element = inspectedElement();
    const auto pack = packName();
    if (!element || diagramDirty_ || (pack != "cpp" && pack != "fasm2" && pack != "_base")) return std::nullopt;
    const auto config = elementConfig(editorPackRoot(pack), pack, element->name);
    for (const auto &property : config.properties) {
        const auto key = QString::fromUtf8(property.name);
        if (key.compare(name, Qt::CaseInsensitive) != 0) continue;
        const auto stored = element->propertyIndex(key) >= 0 ? element->value(key) : QString::fromUtf8(property.initial);
        if (property.type == data_str || property.type == data_list ||
            (property.type == data_data && stored.startsWith(QStringLiteral("String("))))
            return element->translatedProperties.contains(key, Qt::CaseInsensitive);
        break;
    }
    return std::nullopt;
}

bool SchemeEditor::changeSelectedTranslation(const QString &name, bool enabled) {
    const auto state = selectedTranslationState(name);
    if (!state) return false;
    if (*state == enabled) return true;
    const auto *element = inspectedElement();
    TextEdits edits;
    if (enabled) edits.append({{element->bodyEnd, 0}, QStringLiteral(" MakeTrans(%1)\n").arg(name)});
    else for (qsizetype i = 0; i < element->translatedProperties.size(); ++i)
        if (element->translatedProperties[i].compare(name, Qt::CaseInsensitive) == 0)
            edits.append({element->translationLines.at(i), {}});
    applySourceEdits(edits);
    return true;
}

bool SchemeEditor::selectedPointEnabled(const QString &name) const {
    const auto *element = inspectedElement();
    if (!element) return false;
    const auto &layer = inspectedLayer();
    return element->explicitPorts.contains(name, Qt::CaseInsensitive) ||
        std::any_of(layer.connections.cbegin(), layer.connections.cend(), [&](const auto &link) {
            return (&layer.elements.at(link.source) == element && link.sourcePoint.compare(name, Qt::CaseInsensitive) == 0) ||
                (link.targetId == element->id && link.targetPoint.compare(name, Qt::CaseInsensitive) == 0);
        });
}

bool SchemeEditor::changeSelectedPoint(const QString &name, bool enabled) {
    const auto *element = inspectedElement();
    if (!element || diagramDirty_) return false;
    const auto pack = packName();
    const auto config = elementConfig(editorPackRoot(pack), pack, element->name);
    const auto port = std::find_if(config.ports.cbegin(), config.ports.cend(), [&](const auto &p) {
        return p.optional && QString::fromUtf8(p.name).compare(name, Qt::CaseInsensitive) == 0;
    });
    if (port == config.ports.cend()) return false;
    if (selectedPointEnabled(name) == enabled) return true;
    QList<SchemeTextSpan> removed;
    if (!enabled) {
        for (qsizetype i = 0; i < element->explicitPorts.size(); ++i)
            if (element->explicitPorts.at(i).compare(name, Qt::CaseInsensitive) == 0)
                removed.append(element->explicitPortLines.at(i));
        const auto &layer = inspectedLayer();
        for (const auto &link : layer.connections)
            if ((&layer.elements.at(link.source) == element && link.sourcePoint.compare(name, Qt::CaseInsensitive) == 0) ||
                (link.targetId == element->id && link.targetPoint.compare(name, Qt::CaseInsensitive) == 0))
                removed.append(link.line);
        std::sort(removed.begin(), removed.end(), [](auto a, auto b) { return a.start > b.start; });
    }
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    if (enabled) {
        cursor.setPosition(int(element->bodyEnd));
        cursor.insertText(QStringLiteral(" Point(%1)\n").arg(QString::fromUtf8(port->name)));
    } else {
        for (const auto span : removed) {
            cursor.setPosition(int(span.start));
            cursor.setPosition(int(span.start + span.length), QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
        }
    }
    cursor.endEditBlock();
    return true;
}

void SchemeEditor::refreshDiagram(bool resetNavigation) {
    pendingPort_.clear();
    diagram_ = readSchemeDiagram(source());
    diagramDirty_ = false;
    if (resetNavigation || diagram_.errorLine) navigation_.resize(1);
    for (qsizetype i = 1; i < navigation_.size(); ++i) {
        const auto &siblings = diagram_.layers.at(navigation_[i - 1].layer).elements;
        const auto owner = std::find_if(siblings.begin(), siblings.end(), [&](const auto &e) {
            return e.id == navigation_[i].ownerId && e.child >= 0;
        });
        if (owner == siblings.end() || navigation_[i].childIndex >= owner->childLayers.size()) {
            navigation_.resize(i); resetNavigation = true; break;
        }
        navigation_[i].layer = owner->childLayers.at(navigation_[i].childIndex);
        navigation_[i].name = owner->name;
    }
    drawLayer(!resetNavigation);
    if (isFormEditorOpen()) refreshForm();
}

void SchemeEditor::drawLayer(bool retainView) {
    cancelDiagramTool();
    clearTracedConnection();
    const QSignalBlocker blockScene(scene_);
    const auto selected = retainView ? selectionIds() : QSet<int>{};
    previousSelection_.clear();
    const int scrollX = ui_.canvas->horizontalScrollBar()->value();
    const int scrollY = ui_.canvas->verticalScrollBar()->value();
    resizePreview_ = nullptr;
    cancelWireDrag();
    cancelWireRouteDrag();
    wires_.clear();
    scene_->clear();
    elementItems_.clear();
    updateNavigation();
    ui_.diagramError->setVisible(diagram_.errorLine != 0);
    ui_.canvas->setVisible(diagram_.errorLine == 0);
    if (diagram_.errorLine) {
        ui_.diagramError->setText(trEditor("Scheme syntax error near line %1. Edit the source to restore the diagram.")
            .arg(diagram_.errorLine));
        emit selectionChanged();
        return;
    }

    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    const QFontMetrics metrics(font());
    const auto colors = palette();
    const auto settings = studioSettings();
    const bool dark = colors.color(QPalette::Base).lightness() < 128;
    const QColor missingColor(dark ? "#ffb66d" : "#973e0b");
    if (settings.value("editor/grid", true).toBool()) {
        const int step = qBound(3, settings.value("editor/gridStep", 10).toInt(), 100);
        QPixmap grid(step, step);
        grid.fill(colors.color(QPalette::Base));
        QPainter painter(&grid);
        auto dot = colors.color(QPalette::Text);
        dot.setAlpha(75);
        painter.setPen(dot);
        painter.drawPoint(0, 0);
        painter.end();
        scene_->setBackgroundBrush(grid);
    } else {
        scene_->setBackgroundBrush(colors.brush(QPalette::Base));
    }

    const auto pack = packName(), root = editorPackRoot(pack);
    const auto language = settings.value("appearance/language", "ru").toString();
    const PackagePalette localization(packageDirectory(root, pack), language);
    const bool showElementHints = settings.value("editor/elementHints", true).toBool();
    const bool showPointHints = settings.value("editor/pointHints", true).toBool();
    const bool showWireHints = settings.value("editor/wireHints", true).toBool();
    const auto elementHintText = settings.value("editor/elementHintText").toString();
    const auto pointHintText = settings.value("editor/pointHintText").toString();
    const auto wireHintText = settings.value("editor/wireHintText").toString();
    const auto elementColor = preferenceColor(settings, "editor/colors/element");
    const auto pointColor = preferenceColor(settings, "editor/colors/point", QColor("#79e65a"));
    const QColor pointColors[] = {pointColor, preferenceColor(settings, "editor/colors/workPoint", pointColor),
        preferenceColor(settings, "editor/colors/eventPoint", pointColor), preferenceColor(settings, "editor/colors/varPoint", pointColor),
        preferenceColor(settings, "editor/colors/dataPoint", pointColor)};
    const auto eventColor = preferenceColor(settings, "editor/colors/eventWire", QColor(dark ? "#89abff" : "#193991"));
    const auto dataColor = preferenceColor(settings, "editor/colors/dataWire", QColor(dark ? "#ff8888" : "#a72324"));
    const bool frameSelection = settings.value("editor/selectionFrame", true).toBool();
    const bool colorSelection = settings.value("editor/selectionColor", false).toBool();
    const bool markMissing = settings.value("editor/markMissingElements", true).toBool();
    const bool markInvalid = settings.value("editor/markMissingPoints", true).toBool();
    const bool markFrozen = settings.value("editor/markFrozen", true).toBool();
    QHash<int, QGraphicsRectItem *> itemsById;
    QHash<int, QSet<QString>> usedPorts;
    QHash<int, QHash<QString,QPointF>> anchors;
    QSet<QPair<int,QString>> dataSources;
    for (const auto &link : layer.connections) {
        usedPorts[layer.elements.at(link.source).id].insert(link.sourcePoint.toCaseFolded());
        usedPorts[link.targetId].insert(link.targetPoint.toCaseFolded());
    }
    for (qsizetype i = 0; i < layer.elements.size(); ++i) {
        const auto &element = layer.elements.at(i);
        auto visible = usedPorts.value(element.id);
        for (const auto &name : element.explicitPorts) visible.insert(name.toCaseFolded());
        const auto config = localizedElementConfig(root, pack, element.name, language);
        const bool missing = !config.defined;
        const bool frame = config.isSdkFrame();
        const auto *original = linkedOriginal(layer, element);
        const auto values = original && original != &element ? linkedProperties(element, *original) : element.properties;
        auto ports = element.child >= 0 ? schemeElementPorts(root, pack, diagram_, element) :
            elementPorts(config, values);
        ports.removeIf([&](const ConfigPort &p) {
            return p.kind < pt_Work || p.kind > pt_Data ||
                (p.optional && !visible.contains(QString::fromUtf8(p.name).toCaseFolded()));
        });
        std::array<int, 5> counts{};
        for (const auto &p : ports) ++counts[p.kind];
        const bool sdkButton = element.name == "SDKBtn";
        const bool visualStrings = element.name == "VisualStrings";
        const bool annotation = !missing && (visualStrings || (isCoreAnnotation(element.name) &&
            element.name != "BugReport" && element.name != "ScriptEvents" && element.name != "AccessFTP"));
        const bool lineBreak = config.className == "LineBreak" || config.className == "LineBreakEx";
        const bool labelOnly = lineBreak || element.name == "Check" || sdkButton;
        QString caption = labelOnly ? propertyText(element.value("Caption")) : element.name;
        if (caption.isEmpty()) caption = lineBreak ? QStringLiteral("+") : sdkButton ? QStringLiteral("Button") : element.name;
        if (missing && markMissing)
            caption = QStringLiteral("! ") + element.name;
        else if (element.name == "Check")
            caption.prepend(element.value("Check").toInt() == 0 ? QStringLiteral("☑ ") : QStringLiteral("☐ "));
        const auto icon = missing ? QIcon() : elementIcon(root, pack, element.name);
        const int labelWidth = icon.isNull() || labelOnly ? qBound(32, metrics.horizontalAdvance(caption) + 10, 200) : 32;
        const int hoff = frame ? qMin(frameProperty(element, "HOffset", 0), 1000000) : 0;
        const int voff = frame ? qMin(frameProperty(element, "VOffset", 0), 1000000) : 0;
        const QSize minimum(qMax(frame || visualStrings ? 32 : labelWidth, hoff + 7 * qMax(counts[pt_Var], counts[pt_Data]) + 3),
                            qMax(visualStrings ? 18 : 32, voff + 7 * qMax(counts[pt_Work], counts[pt_Event]) + 3));
        const auto initialSize = [&](const char *key, int fallback) {
            for (const auto &property : config.properties)
                if (property.name == key) return property.initial.toInt();
            return fallback;
        };
        const int width = frame ? qMax(minimum.width(), frameProperty(element, "Width", 300)) :
            annotation || sdkButton ? qBound(minimum.width(), frameProperty(element, "Width", initialSize("Width", element.name == "LinkTip" ? 220 : 100)), 8192) : minimum.width();
        const int height = frame ? qMax(minimum.height(), frameProperty(element, "Height", 200)) :
            annotation || sdkButton ? qBound(minimum.height(), frameProperty(element, "Height", initialSize("Height", 32)), 8192) : minimum.height();
        SchemeElementItem *item;
        if (frame) {
            item = new SdkFrameItem(0, 0, width, height);
            item->setData(FrameRole, true);
            item->setData(MinimumFrameSizeRole, minimum);
            item->setPen(QPen(colors.color(QPalette::Mid), 2));
            item->setZValue(-0.5);
            scene_->addItem(item);
        } else if (annotation) {
            auto picture = corePictures_.value(propertyText(element.value("PictureURL")));
            if (picture.isNull() && (element.name == "ViewSHA" || element.name == "ImageMulti")) {
                picture = decodePropertyImage(element.value("Picture"));
                if (picture.isNull() && element.name == "ImageMulti") {
                    QFile file(linkedSchemeFile(element, fileName()).absoluteFilePath());
                    if (file.open(QIODevice::ReadOnly) && file.size() <= 2 * 1024 * 1024) {
                        const auto linked = readSchemeDiagram(HiasmText::decode(file.readAll()));
                        if (!linked.errorLine && !linked.layers.isEmpty())
                            picture = schemeThumbnail(linked.layers.first(), root, pack, colors);
                    }
                }
                if (picture.isNull() && element.child >= 0)
                    picture = schemeThumbnail(diagram_.layers.at(element.child), root, pack, colors);
            }
            item = new CoreAnnotationItem(element.name, config, values, QRectF(0, 0, width, height), colors, font(),
                                          pack != "cpp" && pack != "_base" && pack != "web" && pack != "modules", std::move(picture));
            scene_->addItem(item);
        } else {
            const auto brush = colors.brush(element.child >= 0 ? QPalette::AlternateBase : QPalette::Button);
            bool custom = false;
            const auto bgr = element.value("@Color").toUInt(&custom);
            const QColor color((bgr & 255), (bgr >> 8) & 255, (bgr >> 16) & 255);
            item = new SchemeElementItem(0, 0, width, height);
            item->setPen(QPen(colors.color(QPalette::Mid)));
            item->setBrush(custom && bgr <= 0xffffff ? QBrush(color) : elementColor.isValid() ? QBrush(elementColor) : brush);
            scene_->addItem(item);
        }
        item->selectionFrame = frameSelection;
        item->selectionColor = colorSelection;
        item->highlight = colors.color(QPalette::Highlight);
        if (missing && markMissing) {
            item->setPen(QPen(missingColor, 1, Qt::DashLine));
            item->setBrush(colors.brush(QPalette::Button));
        }
        const bool frozen = element.value("@Freeze") == "1";
        if (frozen && markFrozen) {
            auto pen = item->pen();
            pen.setStyle(Qt::DashLine);
            item->setPen(pen);
        }
        item->setFlag(QGraphicsItem::ItemIsSelectable);
        item->setFlag(QGraphicsItem::ItemIsMovable, !frozen);
        item->setData(0, static_cast<int>(i));
        item->setData(ElementIdRole, element.id);
        item->setPos(element.position);
        auto tooltip = element.child >= 0
            ? trEditor("%1 (%2)\nDouble-click to open the nested scheme").arg(element.name).arg(element.id)
            : QStringLiteral("%1 (%2)").arg(element.name).arg(element.id);
        if (missing) tooltip += u'\n' + trEditor("Element unavailable in package %1.").arg(pack);
        const auto description = localization.text("hints", element.name, config.description);
        if (!description.isEmpty()) tooltip += u'\n' + description;
        QStringList comment;
        if (decodeSchemeLines(element.value("@Hint"), comment) && !comment.isEmpty())
            tooltip += "\n\n" + comment.join(u'\n');
        if (showElementHints) item->setToolTip(hintTemplate(elementHintText, tooltip,
            {{"%name%", element.name}, {"%id%", QString::number(element.id)}, {"%info%", description},
             {"%hint%", comment.join(u'\n')}}));
        if (!frame && !annotation && (icon.isNull() || labelOnly)) {
            auto *text = new QGraphicsSimpleTextItem(metrics.elidedText(caption, Qt::ElideRight, width - 8), item);
            text->setFont(font());
            text->setBrush(missing ? QBrush(missingColor) : colors.brush(QPalette::ButtonText));
            text->setPos(4, (height - text->boundingRect().height()) / 2);
            text->setAcceptedMouseButtons(Qt::NoButton);
        } else if (!frame && !annotation) {
            auto *picture = new QGraphicsPixmapItem(icon.pixmap(24,24), item);
            picture->setPos((width - picture->boundingRect().width()) / 2, (height - picture->boundingRect().height()) / 2);
            picture->setAcceptedMouseButtons(Qt::NoButton);
        }
        counts.fill(0);
        const auto primary = lineBreakPrimary(element);
        if (primary) itemsById.insert(primary->first, item);
        for (const auto &p : ports) {
            const int offset = 6 + 7 * counts[p.kind]++;
            const bool side = p.kind <= pt_Event;
            const bool farEdge = (side ? p.kind == pt_Event : p.kind == pt_Var) != frame;
            QPointF at = side ? QPointF(farEdge ? width : 0, offset + voff) :
                                      QPointF(offset + hoff, farEdge ? height : 0);
            const auto name = QString::fromUtf8(p.name);
            int portOwner = element.id;
            if (primary && (p.kind == pt_Work || p.kind == pt_Var)) {
                portOwner = primary->first;
                at = QPointF(primary->second) + (side ? QPointF(width, offset) : QPointF(offset, 0));
                auto *endpoint = new QGraphicsSimpleTextItem(caption, item);
                endpoint->setFont(font());
                endpoint->setBrush(colors.brush(QPalette::Text));
                endpoint->setPos(QPointF(primary->second));
                endpoint->setAcceptedMouseButtons(Qt::NoButton);
            }
            anchors[portOwner].insert(name.toCaseFolded(), element.position + at);
            if (p.kind == pt_Data) dataSources.insert({element.id,name.toCaseFolded()});
            auto *point = new QGraphicsEllipseItem(-2.5,-2.5,5,5,item);
            point->setPos(at);
            point->setPen(QPen(QColor("#435043"), 0));
            point->setBrush(pointColors[p.kind]);
            const auto description = QString::fromUtf8(p.description).trimmed();
            if (showPointHints) point->setToolTip(hintTemplate(pointHintText, description.isEmpty() ? name : name + u'\n' + description,
                {{"%name%", name}, {"%hint%", description}, {"%args%", QString::fromUtf8(p.description).section("ARG(", 1).section(')', 0, 0)}}));
            point->setData(2, name);
            point->setData(3, p.kind);
            point->setData(PortOwnerRole, portOwner);
            point->setCursor(Qt::CrossCursor);
        }
        if (linkHintsVisible_) drawLinkHints(item, element, values, config);
        elementItems_.append(item);
        itemsById.insert(element.id, item);
    }
    wires_.fill(nullptr, layer.connections.size());
    for (int l = 0; l < layer.connections.size(); ++l) {
        const auto &link = layer.connections.at(l);
        const auto *target = itemsById.value(link.targetId);
        if (!target) continue;
        const auto *source = elementItems_.at(link.source);
        const auto sourceRect = source->mapRectToScene(source->rect());
        const auto targetRect = target->mapRectToScene(target->rect());
        auto bends = link.bends;
        const auto targetPoint = link.targetPoint.toCaseFolded();
        const auto targetAnchors = anchors.value(link.targetId);
        if (source == target && bends.isEmpty() && !targetAnchors.contains(targetPoint))
            bends = {sourceRect.topRight() + QPointF(14, 0), sourceRect.topRight() + QPointF(14,-14),
                     sourceRect.topLeft() + QPointF(-14,-14), sourceRect.topLeft() + QPointF(-14,0)};
        const int id = layer.elements.at(link.source).id;
        const auto sourcePoint = link.sourcePoint.toCaseFolded();
        const auto sourceAnchors = anchors.value(id);
        const auto start = sourceAnchors.value(sourcePoint,
            wireAnchor(sourceRect, bends.isEmpty() ? targetRect.center() : bends.first()));
        const auto end = targetAnchors.value(targetPoint,
            wireAnchor(targetRect, bends.isEmpty() ? sourceRect.center() : bends.last()));
        const bool data = dataSources.contains({id, sourcePoint});
        const bool missing = !sourceAnchors.contains(sourcePoint) || !targetAnchors.contains(targetPoint);
        QPen wirePen(data ? dataColor : eventColor);
        if (missing && markInvalid) {
            wirePen.setColor(missingColor);
            wirePen.setStyle(Qt::DashLine);
        }
        wirePen.setCosmetic(true);
        auto *pathItem = scene_->addPath(wirePath(start, end, bends, data, sourceRect, targetRect), wirePen);
        pathItem->setZValue(-1);
        pathItem->setData(1, l);
        wires_[l] = pathItem;
        auto tooltip = trEditor("%1 → %2").arg(link.sourcePoint, link.targetPoint);
        if (missing) tooltip += u'\n' + trEditor("The connection uses a point unavailable in this package.");
        if (showWireHints) pathItem->setToolTip(hintTemplate(wireHintText, tooltip,
            {{"%from%", link.sourcePoint}, {"%to%", link.targetPoint}}));
    }
    for (auto *item : elementItems_)
        item->setSelected(selected.contains(item->data(ElementIdRole).toInt()));
    previousSelection_ = selectionIds();
    auto bounds = scene_->itemsBoundingRect().united(QRectF(0, 0, 1, 1));
    scene_->setSceneRect(bounds.adjusted(-24, -24, 24, 24));
    ui_.canvas->horizontalScrollBar()->setValue(retainView ? scrollX : ui_.canvas->horizontalScrollBar()->minimum());
    ui_.canvas->verticalScrollBar()->setValue(retainView ? scrollY : ui_.canvas->verticalScrollBar()->minimum());
    if (!isFormView()) emit selectionChanged();
}

void SchemeEditor::enterChild(int index, int childIndex) {
    const auto layer = navigation_.last().layer;
    const auto &original = diagram_.layers.at(layer).elements.at(index);
    const auto pack = packName();
    const bool dock = pack == "cpp" && original.name == "DockWidget";
    QSize dockSize = dock && isFormView() ? form_->dockSize(index) : QSize{};
    if (original.childLayers.isEmpty() && canCreateChild(pack, original)) {
        auto ids = schemeIds(diagram_);
        int frame = 1;
        while (ids.contains(frame)) ++frame;
        int content = frame + 1;
        while (ids.contains(content)) ++content;
        const auto end = original.declaration.start + original.declaration.length;
        auto addition = dock ? dockSdk(frame, content) :
            QStringLiteral("BEGIN_SDK\n  Add(EditMulti,%1,14,14)\n  {\n  }\nEND_SDK\n").arg(frame);
        if (end && source().at(end - 1) != u'\n') addition.prepend(u'\n');
        applySourceEdits({{{end, 0}, addition}});
        if (dock && isFormView()) dockSize = form_->dockSize(index);
    }
    const auto &e = diagram_.layers.at(layer).elements.at(index);
    if (e.childLayers.isEmpty()) return;
    if (childIndex < 0) {
        childIndex = int(e.childLayers.size()) - 1;
        if (e.name == "PolymorphMulti") {
            QStringList classes;
            decodeSchemeLines(e.value("Childrens"), classes);
            const auto selected = propertyText(e.value("Selected"));
            if (selected.compare(QStringLiteral("base"), Qt::CaseInsensitive) == 0) childIndex = 0;
            else for (int i = 0; i < classes.size(); ++i)
                if (classes[i].compare(selected, Qt::CaseInsensitive) == 0) { childIndex = i + 1; break; }
        }
    }
    if (childIndex >= e.childLayers.size()) return;
    navigation_.append({e.childLayers.at(childIndex), e.id, e.name, childIndex, dockSize});
    showCurrentLevel();
}

int SchemeEditor::selectedCompositeIndex() const {
    const auto selected = selectedIndices();
    if (selected.size() != 1) return -1;
    const int index = selected.first();
    const auto &element = diagram_.layers.at(navigation_.last().layer).elements.at(index);
    return element.childLayers.isEmpty() && !canCreateChild(packName(), element) ? -1 : index;
}

void SchemeEditor::editCompositeComponent() {
    if (const int index = selectedCompositeIndex(); index >= 0) enterChild(index);
}

void SchemeEditor::goToParentComponent() {
    if (canGoToParentComponent()) goToAncestor(int(navigation_.size()) - 2);
}

void SchemeEditor::goToAncestor(int level) {
    if (diagramDirty_) refreshDiagram(false);
    if (level + 1 >= navigation_.size()) return;
    const int owner = navigation_.at(level + 1).ownerId;
    navigation_.resize(level + 1);
    showCurrentLevel();
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    for (int i = 0; i < elements.size(); ++i)
        if (elements.at(i).id == owner) { elementItems_.at(i)->setSelected(true); break; }
}

void SchemeEditor::showCurrentLevel() {
    cancelPlacement();
    pendingPort_.clear();
    drawLayer();
    if (isFormEditorOpen()) refreshForm();
    if (ui_.editorViews->currentWidget() == ui_.sourcePage) revealSourceLevel();
}

void SchemeEditor::revealSourceLevel() {
    if (diagram_.errorLine) return;
    const auto offset = diagram_.layers.at(navigation_.last().layer).startOffset;
    ui_.sourceEditor->setTextCursor(QTextCursor(document()->findBlock(int(offset))));
    ui_.sourceEditor->centerCursor();
}

void SchemeEditor::updateNavigation() {
    bool canEnter = ui_.editorViews->currentWidget() == ui_.sourcePage;
    if (!diagram_.errorLine) {
        const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
        const auto pack = packName();
        canEnter |= std::any_of(elements.cbegin(), elements.cend(), [&](const auto &element) {
            return element.child >= 0 || canCreateChild(pack, element);
        });
    }
    ui_.childLevels->setEnabled(canEnter);

    QStringList path;
    for (const auto &level : navigation_) path.append(level.name);
    if (path == visiblePath_) return;
    visiblePath_ = path;
    while (ui_.pathLayout->count() > 1) {
        auto *item = ui_.pathLayout->takeAt(0);
        auto *widget = item->widget();
        widget->hide();
        widget->setObjectName({});
        widget->deleteLater();
        delete item;
    }
    for (int i = 0; i < path.size(); ++i) {
        const bool current = i == path.size() - 1;
        if (current) {
            auto *label = new QLabel(path.at(i), ui_.schemePath);
            label->setTextFormat(Qt::PlainText);
            label->setObjectName("currentSchemeLevel");
            ui_.pathLayout->insertWidget(2 * i, label);
        } else {
            auto *link = new LevelLink(path.at(i), ui_.schemePath);
            link->setObjectName(QStringLiteral("schemeLevel%1").arg(i));
            connect(link, &QToolButton::clicked, this, [this, i] { goToAncestor(i); });
            ui_.pathLayout->insertWidget(2 * i, link);
        }
        auto *separator = new QLabel(QStringLiteral("\\"), ui_.schemePath);
        ui_.pathLayout->insertWidget(2 * i + 1, separator);
    }
    updatePathHeight();
}

void SchemeEditor::updatePathHeight() {
    const auto *bar = ui_.pathScroll->horizontalScrollBar();
    const auto barHeight = bar->maximum() > 0 ? bar->sizeHint().height() : 0;
    ui_.pathScroll->setFixedHeight(ui_.pathLayout->sizeHint().height() + barHeight);
}

void SchemeEditor::populateChildLevels() {
    if (diagramDirty_) refreshDiagram(false);
    auto *menu = ui_.childLevels->menu();
    menu->clear();
    if (!diagram_.errorLine) {
        const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
        for (int i = 0; i < elements.size(); ++i) {
            const auto &element = elements.at(i);
            const auto pack = packName();
            if (element.child < 0 && !canCreateChild(pack, element)) continue;
            const auto title = QStringLiteral("%1 [%2]").arg(element.name).arg(element.id);
            const bool polymorph = element.name == "PolymorphMulti" && (pack == "cpp" || pack == "fasm2");
            const bool pagesSupported = packName() == "cpp" && PackagePorts::pageContainer(element.name.toUtf8());
            if (polymorph || pagesSupported || ((element.name == "ChildFormPoly" ||
                              element.name == "ChildPanelPoly") && element.childLayers.size() > 1)) {
                auto *pages = menu->addMenu(title);
                QStringList names;
                for (const auto &[key, value] : element.properties)
                    if (key == "Childrens") decodeSchemeLines(value, names);
                pages->addAction(trEditor("Base scheme"), this, [this, i] { enterChild(i, 0); });
                for (int child = 1; child < element.childLayers.size(); ++child)
                    pages->addAction(names.value(child - 1, QString::number(child)), this, [this, i, child] { enterChild(i, child); });
                if (polymorph || (pagesSupported && element.name != "PageControl")) {
                    pages->addSeparator();
                    pages->addAction(pagesSupported ? trEditor("Add page…") : trEditor("Add scheme class…"),
                                     this, [this, i] { addPolymorphicClass(i); });
                }
            } else menu->addAction(title, this, [this, i] { enterChild(i); });
        }
    }
    if (menu->isEmpty()) menu->addAction(trEditor("No nested schemes"))->setEnabled(false);
}

void SchemeEditor::addPolymorphicClass(int elementIndex) {
    const auto &element = diagram_.layers.at(navigation_.last().layer).elements.at(elementIndex);
    if (element.childLayers.isEmpty()) return;
    const bool page = PackagePorts::pageContainer(element.name.toUtf8());
    const auto title = page ? trEditor("Add page…") : trEditor("Add scheme class…");
    const auto &base = diagram_.layers.at(element.childLayers.first()).elements;
    if (base.isEmpty() || base.first().name != "EditPolyMulti") return;
    QStringList classes;
    decodeSchemeLines(element.value("Childrens"), classes);
    if (classes.size() + 1 != element.childLayers.size()) return;
    bool accepted = false;
    const auto name = QInputDialog::getText(this, title, page ? trEditor("Page name") : trEditor("Class name"),
                                           QLineEdit::Normal, {}, &accepted).trimmed();
    if (!accepted || name.isEmpty()) return;
    if (name.compare(QStringLiteral("base"), Qt::CaseInsensitive) == 0 ||
        std::any_of(classes.cbegin(), classes.cend(), [&](const QString &existing) {
            return existing.compare(name, Qt::CaseInsensitive) == 0;
        })) {
        QMessageBox::information(this, title, trEditor("A scheme class with this name already exists."));
        return;
    }

    QSet<int> ids;
    for (const auto &layer : diagram_.layers)
        for (const auto &node : layer.elements) {
            ids.insert(node.id);
            if (const auto primary = lineBreakPrimary(node)) ids.insert(primary->first);
        }
    int id = 1;
    while (ids.contains(id)) ++id;
    QString points;
    for (const auto *key : {"WorkCount", "EventCount", "VarCount", "DataCount"}) {
        const auto value = base.first().value(QString::fromLatin1(key));
        if (!value.isEmpty()) points += QStringLiteral("   %1=%2\n").arg(QString::fromLatin1(key), value);
    }
    auto addition = QStringLiteral("BEGIN_SDK\n  Add(EditPolyMulti,%1,14,14)\n  {\n%2  }\n").arg(id).arg(points);
    if (page) {
        do { ++id; } while (ids.contains(id));
        addition += QStringLiteral("  Add(PagePanel,%1,56,56)\n  {\n   Caption=%2\n  }\n")
            .arg(id).arg(encodeSchemeLines(QStringList{name}));
    }
    addition += "END_SDK\n";
    const auto end = element.declaration.start + element.declaration.length;
    const auto property = element.propertyIndex(QStringLiteral("Childrens"));
    classes.append(name);
    const auto encoded = encodeSchemeLines(classes);
    const auto propertySpan = property < 0 ? SchemeTextSpan{element.bodyEnd, 0} : element.propertyValues[property];
    const auto replacement = property < 0 ? QStringLiteral(" Childrens=%1\n").arg(encoded) : encoded;
    applySourceEdits({{propertySpan, replacement},
                      {{end, 0}, end && source().at(end - 1) == u'\n' ? addition : u'\n' + addition}});
    enterChild(elementIndex, int(classes.size()));
}

void SchemeEditor::refreshForm() {
    const auto pack = packName();
    const int layer = navigation_.last().layer;
    QString host;
    if (navigation_.size() > 1) {
        const auto &owner = navigation_.last().name;
        host = PackagePorts::nestedPanel(pack, owner) ? QStringLiteral("EditMulti") :
            QString::fromUtf8(elementConfig(editorPackRoot(pack), pack, owner).sub);
    }
    formAvailable_ = !diagram_.errorLine && form_->setLayer(diagram_, layer, pack, host, navigation_.last().dockSize);
    updateFormPresentation();
    if (formAvailable_) {
        const auto selected = scene_->selectedItems();
        form_->selectElement(selected.size() == 1 ? selected.first()->data(0).toInt() : -1);
    }
    emit selectionChanged();
}

bool SchemeEditor::isFormEditorOpen() const {
    return floatingFormEnabled_ ? floatingFormOpen_ : ui_.editorViews->currentWidget() == ui_.formPage;
}

bool SchemeEditor::isFormView() const {
    return isFormEditorOpen() && (!floatingFormEnabled_ || floatingFormEditing_);
}

void SchemeEditor::setFormView(bool enabled) {
    if (!floatingFormEnabled_) {
        ui_.editorViews->setCurrentWidget(enabled ? ui_.formPage : ui_.diagramPage);
        return;
    }
    floatingFormOpen_ = enabled;
    floatingFormEditing_ = enabled;
    cancelPlacement();
    if (enabled && editingSource()) ui_.editorViews->setCurrentWidget(ui_.diagramPage);
    else if (enabled && diagramDirty_) refreshDiagram(false);
    else if (enabled) refreshForm();
    else {
        updateFormPresentation();
        emit selectionChanged();
    }
    if (enabled && !formAvailable_) emit editorNotice(trEditor("This scheme has no editable form."));
}

void SchemeEditor::updateFormPresentation() {
    if (floatingFormEnabled_ && !floatingForm_) {
        floatingForm_ = form_->createFloatingWindow(this);
        floatingForm_->setAttribute(Qt::WA_ShowWithoutActivating);
        floatingForm_->setObjectName(QStringLiteral("floatingFormEditor"));
        floatingForm_->setWindowTitle(trEditor("Form editor"));
        floatingForm_->installEventFilter(this);
    }
    if (floatingFormEnabled_ && form_->parentWidget() != floatingForm_) {
        ui_.formScroll->takeWidget();
        form_->setFloatingWindow(floatingForm_);
    } else if (!floatingFormEnabled_ && ui_.formScroll->widget() != form_) {
        ui_.formScroll->setWidget(form_);
        form_->setFloatingWindow(nullptr);
    }
    const bool showForm = isFormEditorOpen() && formAvailable_ && isVisible();
    ui_.formScroll->setVisible(formAvailable_ && !floatingFormEnabled_);
    ui_.formUnavailable->setVisible(!formAvailable_);
    if (!floatingForm_) return;
    const bool floating = showForm && floatingFormEnabled_;
    if (floating) {
        for (auto *action : actions())
            if (!floatingForm_->actions().contains(action)) floatingForm_->addAction(action);
    }
    if (floating && !floatingFormPositioned_) {
        floatingForm_->move(ui_.editorViews->currentWidget()->mapToGlobal(QPoint(12, 26)));
        floatingFormPositioned_ = true;
    }
    if (floating && floatingForm_->isHidden() && floatingForm_->isMinimized())
        floatingForm_->setWindowState(floatingForm_->windowState() & ~Qt::WindowMinimized);
    floatingForm_->setVisible(floating);
}

void SchemeEditor::commitGeometry(int index, const QRect &rect, bool form, int layer, const QRect &before) {
    const bool sdkFrame = layer < 0 && elementItems_.at(index)->data(FrameRole).toBool();
    const auto &element = diagram_.layers.at(layer < 0 ? navigation_.last().layer : layer).elements.at(index);
    QList<QPair<QString, int>> values{{"Width", rect.width()}, {"Height", rect.height()}};
    if (!form) { values.append({"Left", rect.x()}); values.append({"Top", rect.y()}); }
    if (before.isValid()) {
        const QHash<QString,int> previous{{"Width",before.width()},{"Height",before.height()},{"Left",before.x()},{"Top",before.y()}};
        values.removeIf([&](const auto &value) { return previous.value(value.first) == value.second; });
    }
    QList<QPair<SchemeTextSpan,QString>> edits;
    QString added;
    for (const auto &entry : values) {
        const QString &key = entry.first;
        const int value = entry.second;
        auto p = std::find_if(element.properties.cbegin(), element.properties.cend(),
                              [&](const auto &entry) { return entry.first == key ||
                                  (sdkFrame && entry.first == u'@' + key); });
        if (p == element.properties.cend()) added += " " + key + "=" + QString::number(value) + "\n";
        else if (p->second.toInt() != value)
            edits.append({element.propertyValues.at(p - element.properties.cbegin()), QString::number(value)});
    }
    if (!added.isEmpty()) edits.append({{element.bodyEnd, 0}, added});
    applySourceEdits(edits);
}

void SchemeEditor::commitPositions() {
    if (ui_.editorViews->currentWidget() != ui_.diagramPage || diagram_.errorLine || diagramDirty_)
        return;
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    const auto settings = studioSettings();
    const bool snap = settings.value("editor/snap", false).toBool();
    const int step = qBound(1, settings.value("editor/snapStep", 5).toInt(), 100);
    QPointF adjustment;
    if (snap) {
        for (auto *item : elementItems_) {
            const auto &element = elements.at(item->data(0).toInt());
            if (item->pos() == element.position) continue;
            adjustment = snapToStep(item->pos(), step) - item->pos();
            break;
        }
    }
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    auto replace = [&cursor](const SchemeTextSpan &span, qreal value) {
        cursor.setPosition(static_cast<int>(span.start));
        cursor.setPosition(static_cast<int>(span.start + span.length), QTextCursor::KeepAnchor);
        cursor.insertText(QString::number(qRound64(value)));
    };
    // Work backwards so text replacements cannot shift the remaining offsets.
    for (qsizetype index = elements.size(); index-- > 0;) {
        const auto &element = elements.at(index);
        auto *item = elementItems_.at(index);
        if (item->pos() == element.position) continue;
        const auto newPosition = item->pos() + adjustment;
        item->setPos(newPosition);
        if (!qFuzzyCompare(newPosition.y() + 1, element.position.y() + 1))
            replace(element.yText, newPosition.y());
        if (!qFuzzyCompare(newPosition.x() + 1, element.position.x() + 1))
            replace(element.xText, newPosition.x());
    }
    cursor.endEditBlock();
}

bool SchemeEditor::portUsed(int id, const QString &name) const {
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    return std::any_of(layer.connections.cbegin(), layer.connections.cend(), [&](const auto &link) {
        return isSourcePort(layer, link, id, name) || isTargetPort(link, id, name);
    });
}

bool SchemeEditor::connectPorts(int fromId, const QString &fromPoint, int toId, const QString &toPoint) {
    return connectPorts(fromId, fromPoint, toId, toPoint, -1);
}

bool SchemeEditor::connectPorts(int fromId, const QString &fromPoint, int toId, const QString &toPoint, int replaced) {
    if (diagramDirty_ || diagram_.errorLine) return false;
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    const auto *old = replaced < 0 ? nullptr : &layer.connections.at(replaced);
    const bool sameSource = old && isSourcePort(layer, *old, fromId, fromPoint);
    const bool sameTarget = old && isTargetPort(*old, toId, toPoint);
    if (sameSource && sameTarget) return true;
    if ((!sameSource && portUsed(fromId, fromPoint)) || (!sameTarget && portUsed(toId, toPoint))) return false;
    const auto &elements = layer.elements;
    auto find = [&](int id) { return std::find_if(elements.cbegin(), elements.cend(), [id](const auto &e) { return e.id == id; }); };
    const auto from = find(fromId);
    auto to = find(toId);
    if (to == elements.cend())
        to = std::find_if(elements.cbegin(), elements.cend(), [toId](const auto &element) {
            const auto primary = lineBreakPrimary(element);
            return primary && primary->first == toId;
        });
    if (from == elements.cend() || to == elements.cend()) return false;
    const auto pack = packName(), root = editorPackRoot(pack);
    auto kind = [&](const SchemeElement &element, const QString &point) {
        auto resolved = element;
        if (const auto *original = linkedOriginal(layer, element))
            resolved.properties = linkedProperties(element, *original);
        for (const auto &port : schemeElementPorts(root, pack, diagram_, resolved))
            if (QString::fromUtf8(port.name).compare(point, Qt::CaseInsensitive) == 0) return port.kind;
        return 0;
    };
    const int a = kind(*from, fromPoint), b = kind(*to, toPoint);
    if (!((a == pt_Event && b == pt_Work) || (a == pt_Data && b == pt_Var))) return false;

    const auto line = QStringLiteral(" link(%1,%2:%3,[])\n").arg(fromPoint).arg(toId).arg(toPoint);
    QTextCursor cursor(document());
    cursor.setPosition(int(from->bodyEnd));
    if (!old) {
        cursor.insertText(line);
        return true;
    }
    if (elements.at(old->source).id == fromId) {
        cursor.setPosition(int(old->line.start));
        cursor.setPosition(int(old->line.start + old->line.length), QTextCursor::KeepAnchor);
        cursor.insertText(line);
        return true;
    }
    cursor.beginEditBlock();
    removeConnection(replaced);
    cursor.insertText(line);
    cursor.endEditBlock();
    return true;
}

// A numbered SDK frame can grow its public interface when a wire is dropped on its edge.
bool SchemeEditor::connectFrameEdge(QGraphicsRectItem *frame, const QPointF &at, const WireDrag &drag) {
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    const auto &entry = elements.at(frame->data(0).toInt());
    if (entry.id == drag.anchorId || portUsed(drag.anchorId, drag.anchorPort)) return false;
    const auto pack = packName();
    const auto config = elementConfig(editorPackRoot(pack), pack, entry.name);
    if (config.className != "EditMulti" && config.className != "HCEditMulti") return false;
    const auto pos = frame->mapFromScene(at);
    const char *key, *prefix;
    switch (drag.anchorKind) {
    case pt_Event:
        if (qAbs(pos.x() - frame->rect().right()) > 4) return false;
        key = "EventCount"; prefix = "onEvent"; break;
    case pt_Work:
        if (qAbs(pos.x()) > 4) return false;
        key = "WorkCount"; prefix = "doWork"; break;
    case pt_Var:
        if (qAbs(pos.y() - frame->rect().bottom()) > 4) return false;
        key = "VarCount"; prefix = "Var"; break;
    case pt_Data:
        if (qAbs(pos.y()) > 4) return false;
        key = "DataCount"; prefix = "Data"; break;
    default: return false;
    }
    int count = 0;
    for (const auto &p : config.properties) if (p.name == key) count = p.initial.toInt();
    const auto property = std::find_if(entry.properties.begin(), entry.properties.end(),
        [&](const auto &p) { return p.first == QLatin1String(key); });
    if (property != entry.properties.end()) count = property->second.toInt();
    if (count < 0 || count >= 65535) return false;
    const auto source = std::find_if(elements.begin(), elements.end(), [&](const auto &e) { return e.id == drag.anchorId; });
    if (source == elements.end()) return false;
    const auto next = QString::number(count + 1);
    const auto name = QLatin1String(prefix) + next;
    const bool outgoing = drag.anchorKind == pt_Event || drag.anchorKind == pt_Data;
    const auto link = QStringLiteral(" link(%1,%2:%3,[])\n")
        .arg(outgoing ? drag.anchorPort : name).arg(outgoing ? entry.id : source->id).arg(outgoing ? name : drag.anchorPort);
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    // A separate cursor tracks the link insertion point as the count changes.
    QTextCursor insertLink(document());
    insertLink.setPosition(int(outgoing ? source->bodyEnd : entry.bodyEnd));
    if (property == entry.properties.end()) {
        cursor.setPosition(int(entry.bodyEnd));
        cursor.insertText(u' ' + QLatin1String(key) + u'=' + next + u'\n');
    } else {
        const auto span = entry.propertyValues.at(property - entry.properties.begin());
        cursor.setPosition(int(span.start));
        cursor.setPosition(int(span.start + span.length), QTextCursor::KeepAnchor);
        cursor.insertText(next);
    }
    insertLink.insertText(link);
    cursor.endEditBlock();
    return true;
}

void SchemeEditor::removeConnection(int index) {
    const auto span = diagram_.layers.at(navigation_.last().layer).connections.at(index).line;
    QTextCursor cursor(document());
    cursor.setPosition(int(span.start));
    cursor.setPosition(int(span.start + span.length), QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
}

void SchemeEditor::beginWireDrag(QGraphicsItem *point, const QPoint &start) {
    cancelWireDrag();
    QToolTip::hideText();
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    int id = point->data(PortOwnerRole).toInt();
    auto name = point->data(2).toString();
    int kind = point->data(3).toInt();
    auto anchor = point->scenePos();
    const auto links = connectionsAtPort(layer, id, name);
    if (links.size() > 1) return; // Choose a specific wire from the point's menu.
    const int connection = links.isEmpty() ? -1 : links.first();
    if (connection >= 0) {
        const auto &link = layer.connections.at(connection);
        const bool source = isSourcePort(layer, link, id, name);
        id = source ? link.targetId : layer.elements.at(link.source).id;
        name = source ? link.targetPoint : link.sourcePoint;
        kind = kind % 2 ? kind + 1 : kind - 1;
        if (auto *wire = wires_.at(connection)) anchor = wire->path().pointAtPercent(source ? 1 : 0);
    }
    const QPen pen(palette().color(QPalette::Highlight), 2, Qt::DashLine);
    auto *preview = scene_->addLine(QLineF(anchor, anchor), pen);
    preview->setZValue(-2);
    preview->setVisible(connection < 0);
    wireDrag_ = WireDrag{preview, id, name, kind, connection, start};
}

void SchemeEditor::cancelWireDrag() {
    if (!wireDrag_) return;
    if (wireDrag_->tooltipPort) QToolTip::hideText();
    if (auto *wire = wires_.value(wireDrag_->connection)) wire->show();
    delete wireDrag_->preview;
    wireDrag_.reset();
}

void SchemeEditor::finishWireDrag(const QPoint &position) {
    const auto drag = *wireDrag_;
    auto *point = ui_.canvas->itemAt(position);
    if (point == drag.preview) point = nullptr;
    cancelWireDrag();
    if (!ui_.canvas->viewport()->rect().contains(position)) return;
    if (drag.connection >= 0 && (position - drag.start).manhattanLength() < QApplication::startDragDistance()) return;

    if (point && point->data(2).isValid()) {
        const int id = point->data(PortOwnerRole).toInt();
        const auto name = point->data(2).toString();
        if (drag.anchorKind == pt_Event || drag.anchorKind == pt_Data)
            connectPorts(drag.anchorId, drag.anchorPort, id, name, drag.connection);
        else
            connectPorts(id, name, drag.anchorId, drag.anchorPort, drag.connection);
    } else if (point && point->data(FrameRole).toBool() && drag.connection < 0) {
        connectFrameEdge(static_cast<QGraphicsRectItem *>(point), ui_.canvas->mapToScene(position), drag);
    } else if (!point && drag.connection >= 0) {
        removeConnection(drag.connection);
    }
}

bool SchemeEditor::beginWireRouteDrag(const QPoint &position) {
    constexpr int radius = 5;
    const QPoint margin(radius, radius);
    const auto candidates = ui_.canvas->items(QRect(position - margin, position + margin),
                                              Qt::IntersectsItemBoundingRect);
    const auto transform = ui_.canvas->viewportTransform();
    const auto distanceSquared = [position](QPointF point) {
        const auto delta = point - position;
        return QPointF::dotProduct(delta, delta);
    };
    for (const auto *item : candidates) {
        if (!item->data(1).isValid()) continue;
        const int connection = item->data(1).toInt();
        const auto *wire = wires_.value(connection);
        if (wire != item) continue;

        const auto &path = wire->path();
        QList<QPointF> vertices, screenVertices;
        for (int i = 0; i < path.elementCount(); ++i) {
            const QPointF vertex = path.elementAt(i);
            vertices.append(vertex);
            screenVertices.append(transform.map(vertex));
        }
        qreal nearest = radius * radius;
        qsizetype vertex = -1;
        std::optional<QPointF> insertion;
        for (qsizetype i = 1; i + 1 < vertices.size(); ++i) {
            const auto distance = distanceSquared(screenVertices.at(i));
            if (distance > nearest) continue;
            nearest = distance;
            vertex = i;
        }
        if (vertex < 0) {
            for (qsizetype i = 1; i < vertices.size(); ++i) {
                const auto a = screenVertices.at(i - 1);
                const auto edge = screenVertices.at(i) - a;
                const auto lengthSquared = QPointF::dotProduct(edge, edge);
                if (lengthSquared <= 0.) continue;
                const auto fraction = qBound(0., QPointF::dotProduct(position - a, edge) / lengthSquared, 1.);
                if (fraction == 0. || fraction == 1.) continue;
                const auto distance = distanceSquared(a + fraction * edge);
                if (distance > nearest) continue;
                nearest = distance;
                vertex = i;
                insertion = vertices.at(i - 1) + fraction * (vertices.at(i) - vertices.at(i - 1));
            }
        }
        if (vertex < 0) continue;

        wireRouteDrag_ = WireRouteDrag{vertices, ui_.canvas->mapToScene(position), connection, vertex, insertion};
        ui_.canvas->setFocus();
        ui_.canvas->viewport()->setCursor(Qt::SizeAllCursor);
        return true;
    }
    return false;
}

QList<QPointF> SchemeEditor::wireRouteAt(const QPoint &position) const {
    const auto &drag = *wireRouteDrag_;
    const auto delta = ui_.canvas->mapToScene(position) - drag.press;
    auto vertices = drag.vertices;
    const auto origin = drag.insertion.value_or(vertices.at(drag.vertex));
    constexpr qreal limit = std::numeric_limits<int>::max();
    const QPointF moved(qBound(-limit, origin.x() + delta.x(), limit),
                        qBound(-limit, origin.y() + delta.y(), limit));
    if (drag.insertion) {
        vertices.insert(drag.vertex, moved);
        return vertices;
    }
    vertices[drag.vertex] = moved;
    // Keep adjoining horizontal and vertical runs aligned without moving the ports.
    for (const int step : {-1, 1}) {
        auto neighbor = drag.vertex + step;
        if (neighbor <= 0 || neighbor >= vertices.size() - 1) continue;
        const bool vertical = drag.vertices.at(neighbor).x() == origin.x();
        for (; neighbor > 0 && neighbor < vertices.size() - 1; neighbor += step) {
            const auto point = drag.vertices.at(neighbor);
            if (vertical && point.x() == origin.x()) vertices[neighbor].setX(moved.x());
            else if (!vertical && point.y() == origin.y()) vertices[neighbor].setY(moved.y());
            else break;
        }
    }
    return vertices;
}

void SchemeEditor::finishWireRouteDrag(const QPoint &position) {
    const int connection = wireRouteDrag_->connection;
    auto vertices = wireRouteAt(position);
    const bool changed = vertices != wireRouteDrag_->vertices;
    cancelWireRouteDrag();
    if (changed && studioSettings().value("editor/simplifyWires", true).toBool()) {
        for (qsizetype i = vertices.size() - 2; i > 0; --i) {
            const auto a = vertices.at(i - 1), b = vertices.at(i), c = vertices.at(i + 1);
            const auto ab = b - a, bc = c - b;
            if (a == b || b == c || (qFuzzyIsNull(ab.x() * bc.y() - ab.y() * bc.x()) && QPointF::dotProduct(ab, bc) > 0))
                vertices.removeAt(i);
        }
    }
    if (changed) commitWireBends(connection, vertices.sliced(1, vertices.size() - 2));
}

void SchemeEditor::cancelWireRouteDrag() {
    if (!wireRouteDrag_) return;
    wires_.at(wireRouteDrag_->connection)->setPath(wirePolyline(wireRouteDrag_->vertices));
    wireRouteDrag_.reset();
    ui_.canvas->viewport()->unsetCursor();
}

bool SchemeEditor::editingSource() const {
    return ui_.editorViews->currentWidget() == ui_.sourcePage;
}

QList<int> SchemeEditor::selectedIndices() const {
    QList<int> indices;
    if (diagramDirty_ || diagram_.errorLine || editingSource()) return indices;
    for (const auto *item : scene_->selectedItems()) indices.append(item->data(0).toInt());
    std::sort(indices.begin(), indices.end());
    return indices;
}

QSet<int> SchemeEditor::selectionIds() const {
    QSet<int> ids;
    for (const auto *item : scene_->selectedItems()) ids.insert(item->data(ElementIdRole).toInt());
    return ids;
}

void SchemeEditor::selectIds(const QSet<int> &ids) {
    {
        const QSignalBlocker blockScene(scene_);
        for (auto *item : elementItems_) item->setSelected(ids.contains(item->data(ElementIdRole).toInt()));
        previousSelection_.clear();
    }
    selectionChangedInScene();
}

void SchemeEditor::selectionChangedInScene() {
    // Expand saved groups after the marquee settles. Qt replaces the selection as the marquee moves.
    if (!diagramDirty_ && !diagram_.errorLine && !isFormView() && ui_.canvas->rubberBandRect().isNull()) {
        const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
        const auto selected = selectionIds();
        const auto added = selected - previousSelection_;
        const auto removed = previousSelection_ - selected;
        QSet<int> selectGroups, deselectGroups;
        for (const auto &element : elements) {
            const int group = element.value("@Group").toInt();
            if (group <= 0) continue;
            if (added.contains(element.id)) selectGroups.insert(group);
            if (removed.contains(element.id)) deselectGroups.insert(group);
        }
        if (!selectGroups.isEmpty() || !deselectGroups.isEmpty()) {
            const QSignalBlocker blockScene(scene_);
            for (qsizetype i = 0; i < elements.size(); ++i) {
                const int group = elements.at(i).value("@Group").toInt();
                if (selectGroups.contains(group)) elementItems_.at(i)->setSelected(true);
                else if (deselectGroups.contains(group)) elementItems_.at(i)->setSelected(false);
            }
        }
    }
    previousSelection_ = selectionIds();
    if (isFormView()) {
        const auto items = scene_->selectedItems();
        form_->selectElement(items.size() == 1 ? items.first()->data(0).toInt() : -1);
    }
    emit selectionChanged();
}

bool SchemeEditor::protectedElement(int index) const {
    if (elementItems_.at(index)->data(FrameRole).toBool() || (isFormView() && index == form_->hostElement()))
        return true;
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    const auto &element = elements.at(index);
    const auto pack = packName();
    if (navigation_.size() > 1) {
        const auto host = elementConfig(editorPackRoot(pack), pack, navigation_.last().name).sub;
        return !host.isEmpty() && element.name.toUtf8() == host &&
            std::none_of(elements.cbegin(), elements.cbegin() + index, [&](const auto &other) {
                return other.name == element.name;
            });
    }
    const auto templatePack = pack == "delphi" ? QStringLiteral("cpp") : pack;
    return projectType(element.name, templatePack) != ProjectType::Unknown ||
        (pack == "_base" && (element.name == "hcTplForm" || element.name == "hcTplDialog"));
}

void SchemeEditor::showDiagram() {
    ui_.editorViews->setCurrentWidget(ui_.diagramPage);
    ui_.canvas->setFocus();
}

void SchemeEditor::showSource() {
    ui_.editorViews->setCurrentWidget(ui_.sourcePage);
    ui_.sourceEditor->setFocus();
}

void SchemeEditor::showSourceLine(int line) {
    showSource();
    const auto block = document()->findBlockByNumber(qMax(0, line - 1));
    if (block.isValid()) ui_.sourceEditor->setTextCursor(QTextCursor(block));
}

std::optional<int> SchemeEditor::buildMode() const {
    const auto pack = packName();
    if (rtcgPackageBackend(pack) != "cpp") return {};
    const auto diagram = readSchemeDiagram(source());
    if (diagram.errorLine || diagram.layers.isEmpty()) return {};
    for (const auto &element : diagram.layers.first().elements) {
        if (projectType(element.name, "cpp") == ProjectType::Unknown) continue;
        const auto config = elementConfig(editorPackRoot(pack), pack, element.name);
        for (const auto &p : config.properties) {
            if (p.name != "BuildMode") continue;
            for (const auto &[name, value] : element.properties)
                if (name == "BuildMode") return value.toInt();
            return p.initial.toInt();
        }
        break;
    }
    return {};
}

bool SchemeEditor::supportsSchemeDebugging() const {
    const auto pack = packName();
    if (rtcgPackageBackend(pack) != "cpp" && pack != "_base" && pack != "delphi" && pack != "fasm") return false;
    const auto updated = diagramDirty_ ? readSchemeDiagram(source()) : SchemeDiagram{};
    const auto &diagram = diagramDirty_ ? updated : diagram_;
    if (diagram.errorLine || diagram.layers.isEmpty()) return false;
    if (pack == "delphi" || pack == "fasm") {
#ifndef Q_OS_WIN
        if (legacyWineProgram().isEmpty()) return false;
#endif
        if (legacyCodegenBridge().isEmpty()) return false;
        const auto &elements = diagram.layers.first().elements;
        return std::any_of(elements.cbegin(), elements.cend(), [&](const auto &element) { return legacyDebugEntry(pack, element.name); });
    }
    for (const auto &element : diagram.layers.first().elements) {
        if (pack == "_base") {
            if (element.name == "hcTplForm" || element.name == "hcTplDialog") return true;
        } else if (const auto type = projectType(element.name, pack); type != ProjectType::Unknown) {
            return type == ProjectType::Form || type == ProjectType::Console;
        }
    }
    return false;
}

void SchemeEditor::clearTracedConnection() {
    if (!tracedWire_) return;
    tracedWire_->setPen(tracedWirePen_);
    tracedWire_->setZValue(-1);
    tracedWire_ = nullptr;
}

void SchemeEditor::focusTracedConnection(int from, const QString &source, int to, const QString &target) {
    if (diagramDirty_ || diagram_.errorLine) return;
    const auto findWire = [&](int layerIndex) {
        const auto &layer = diagram_.layers.at(layerIndex);
        for (int i = 0; i < layer.connections.size(); ++i) {
            const auto &link = layer.connections.at(i);
            if (isSourcePort(layer, link, from, source) && isTargetPort(link, to, target)) return i;
        }
        return -1;
    };
    int wire = findWire(navigation_.last().layer);
    if (wire < 0) {
        QList<Level> path{{0, 0, QStringLiteral("ROOT")}};
        const auto findPath = [&](auto &&visit) -> bool {
            const int layer = path.last().layer;
            wire = findWire(layer);
            if (wire >= 0) return true;
            for (const auto &element : diagram_.layers.at(layer).elements) {
                for (int i = 0; i < element.childLayers.size(); ++i) {
                    path.append({element.childLayers.at(i), element.id, element.name, i});
                    if (visit(visit)) return true;
                    path.removeLast();
                }
            }
            return false;
        };
        if (!findPath(findPath)) return;
        navigation_ = std::move(path);
        drawLayer();
    }
    ui_.editorViews->setCurrentWidget(ui_.diagramPage);
    clearTracedConnection();
    tracedWire_ = wires_.value(wire);
    if (!tracedWire_) return;
    tracedWirePen_ = tracedWire_->pen();
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    QPen pen(dark ? QColor("#ffd166") : QColor("#b44305"), 3);
    pen.setCosmetic(true);
    tracedWire_->setPen(pen);
    // Keep the highlighted wire above other links and behind connection points.
    tracedWire_->setZValue(-0.75);
    ui_.canvas->ensureVisible(tracedWire_, 20, 20);
}

void SchemeEditor::setBuildMode(int mode) {
    const auto current = buildMode();
    if (!current || *current == mode) return;
    const auto diagram = readSchemeDiagram(source());
    for (const auto &element : diagram.layers.first().elements) {
        if (projectType(element.name, "cpp") == ProjectType::Unknown) continue;
        QTextCursor cursor(document());
        for (int i = 0; i < element.properties.size(); ++i) {
            if (element.properties.at(i).first != "BuildMode") continue;
            const auto span = element.propertyValues.at(i);
            cursor.setPosition(int(span.start));
            cursor.setPosition(int(span.start + span.length), QTextCursor::KeepAnchor);
            cursor.insertText(QString::number(mode));
            return;
        }
        cursor.setPosition(int(element.bodyEnd));
        cursor.insertText(QStringLiteral(" BuildMode=%1\n").arg(mode));
        return;
    }
}

void SchemeEditor::canvasMenu(const QPoint &point) {
    if (!placement_.isEmpty()) { cancelPlacement(); return; }
    if (wireDrag_) { cancelWireDrag(); return; }
    if (wireRouteDrag_) { cancelWireRouteDrag(); return; }
    if (diagramTool_ != DiagramTool::None) { cancelDiagramTool(); return; }
    if (diagramDirty_ || diagram_.errorLine) return;
    auto *hit = ui_.canvas->itemAt(point);
    if (!hit) return;
    QMenu menu(this);
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    if (auto *item = elementItem(hit)) {
        if (!item->isSelected()) { scene_->clearSelection(); item->setSelected(true); }
        bool customDelete = false;
        for (auto *action : contextCommands_) {
            if (action) {
                menu.addAction(action);
                customDelete |= action->objectName() == "actionDelete";
            } else {
                menu.addSeparator();
            }
        }
        if (!contextCommands_.isEmpty()) menu.addSeparator();
        const auto &e = layer.elements.at(item->data(0).toInt());
        const int id = e.id;
        if (hit->data(2).isValid()) {
            const auto links = connectionsAtPort(layer, hit->data(PortOwnerRole).toInt(), hit->data(2).toString());
            if (links.size() == 1) {
                menu.addAction(trEditor("Remove connection"), this, [this, index = links.first()] { removeConnection(index); });
            } else if (!links.isEmpty()) {
                auto *remove = menu.addMenu(trEditor("Remove connection"));
                for (int index : links) {
                    const auto &wire = layer.connections.at(index);
                    const auto label = QStringLiteral("%1.%2 → %3.%4").arg(layer.elements.at(wire.source).id)
                        .arg(wire.sourcePoint).arg(wire.targetId).arg(wire.targetPoint);
                    remove->addAction(label, this, [this, index] { removeConnection(index); });
                }
            }
        }
        const auto pack = packName();
        const auto root = editorPackRoot(pack);
        auto *start = menu.addMenu(trEditor("Start connection"));
        auto *finish = menu.addMenu(trEditor("Finish connection"));
        int requiredKind = 0;
        if (!pendingPort_.isEmpty()) {
            for (const auto &source : layer.elements) if (source.id == pendingSource_) {
                for (const auto &p : schemeElementPorts(root, pack, diagram_, source))
                    if (QString::fromUtf8(p.name) == pendingPort_) requiredKind = p.kind == pt_Event ? pt_Work : pt_Var;
                break;
            }
        }
        const auto primary = lineBreakPrimary(e);
        for (const auto &p : schemeElementPorts(root, pack, diagram_, e)) {
            const auto name = QString::fromUtf8(p.name);
            const int owner = primary && (p.kind == pt_Work || p.kind == pt_Var) ? primary->first : id;
            if (portUsed(owner, name)) continue;
            if (p.kind == pt_Event || p.kind == pt_Data)
                start->addAction(name, this, [this, id, name] { pendingSource_ = id; pendingPort_ = name; });
            else if (requiredKind && p.kind == requiredKind)
                finish->addAction(name, this, [this, owner, name] { connectPorts(pendingSource_, pendingPort_, owner, name); });
        }
        start->setEnabled(!start->isEmpty());
        finish->setEnabled(!finish->isEmpty());
        if (e.name == "Check") {
            const auto next = e.value("Check").toInt() == 0 ? QStringLiteral("1") : QStringLiteral("0");
            menu.addAction(trEditor("Toggle check"), this, [this, id, next] {
                selectIds({id});
                changeSelectedProperty(QStringLiteral("Check"), next);
            });
        }
        if (!customDelete && editState().remove) menu.addAction(trEditor("Delete element"), this, &SchemeEditor::deleteSelection);
    } else if (hit->data(1).isValid()) {
        menu.addAction(trEditor("Remove connection"), this, [this, index = hit->data(1).toInt()] { removeConnection(index); });
    }
    if (!menu.isEmpty()) menu.exec(ui_.canvas->viewport()->mapToGlobal(point));
}

QWidget *SchemeEditor::captureSurface() const {
    if (editingSource()) return ui_.sourceEditor->viewport();
    if (isFormView()) return hasEditableForm() ? form_->parentWidget() : nullptr;
    return diagramActive() ? ui_.canvas->viewport() : nullptr;
}

void SchemeEditor::reloadElementDefinitions() {
    if (diagramDirty_) return;
    drawLayer(true);
    if (isFormEditorOpen()) refreshForm();
}

bool SchemeEditor::runEditorScripts(const QString &hook, const QString &argument, std::optional<int> button) {
    if (!source().contains(button ? QStringLiteral("Add(SDKBtn,") : QStringLiteral("Add(ScriptEvents,"))) return true;
    const auto diagram = readSchemeDiagram(source());
    if (diagram.errorLine) return true;
    const auto pack = packName(), root = editorPackRoot(pack);
    TextEdits sourceEdits;
    QStringList messages;
    for (int layerId = 0; layerId < diagram.layers.size(); ++layerId) {
        if (button && layerId != navigation_.last().layer) continue;
        const auto &layer = diagram.layers.at(layerId);
        QHash<QPair<int, QString>, QVariant> properties;
        const auto find = [&](int id) -> const SchemeElement * {
            for (const auto &element : layer.elements) if (element.id == id) return &element;
            return nullptr;
        };
        for (const auto &element : layer.elements) {
            if (button ? element.name != "SDKBtn" || element.id != *button : element.name != "ScriptEvents") continue;
            const auto code = element.value("Script");
            if (code.isEmpty()) continue;
            const auto result = runCoreEditorScript(propertyText(code).split(u'\n'), hook, element.id, argument,
                [&](int id, const QString &name) -> QVariant {
                    if (const auto old = properties.constFind({id, name.toCaseFolded()}); old != properties.cend()) return *old;
                    const auto *owner = find(id);
                    if (!owner) return {};
                    const auto index = owner->propertyIndex(name);
                    if (index >= 0) return propertyText(owner->properties.at(index).second);
                    for (const auto &property : elementConfig(root, pack, owner->name).properties)
                        if (QString::fromUtf8(property.name).compare(name, Qt::CaseInsensitive) == 0)
                            return propertyText(QString::fromUtf8(property.initial));
                    return {};
                });
            if (!result.error.isEmpty()) {
                emit editorNotice(QStringLiteral("%1 %2: %3").arg(element.name).arg(element.id).arg(result.error));
                return false;
            }
            for (const auto &edit : result.edits) properties.insert({edit.element, edit.property.toCaseFolded()}, edit.value);
            messages += result.messages;
        }
        for (auto it = properties.cbegin(); it != properties.cend(); ++it) {
            const auto *element = find(it.key().first);
            if (!element) {
                emit editorNotice(trEditor("Script refers to missing element %1.").arg(it.key().first));
                return false;
            }
            const auto name = it.key().second;
            QString actual;
            int type = 0;
            for (const auto &property : elementConfig(root, pack, element->name).properties) {
                const auto key = QString::fromUtf8(property.name);
                if (key.compare(name, Qt::CaseInsensitive) != 0) continue;
                actual = key;
                type = property.type;
                break;
            }
            for (const auto &[key, value] : element->properties)
                if (key.compare(name, Qt::CaseInsensitive) == 0) actual = key;
            const auto value = scriptValue(it.value(), type);
            if (actual.isEmpty() || value.isEmpty()) {
                emit editorNotice(trEditor("Script cannot set property %1.").arg(name));
                return false;
            }
            const int index = element->propertyIndex(actual);
            if (index < 0) sourceEdits.append({{element->bodyEnd, 0}, QStringLiteral(" %1=%2\n").arg(actual, value)});
            else if (element->properties.at(index).second != value) sourceEdits.append({element->propertyValues.at(index), value});
        }
    }
    applySourceEdits(sourceEdits);
    for (const auto &message : messages) QMessageBox::information(this, QStringLiteral("HiAsm"), message);
    return true;
}

void SchemeEditor::showCoreReport(const SchemeElement &element) {
    QStringList packs;
    for (const auto &root : nativePackRoots()) {
        for (const auto &entry : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (QFileInfo::exists(QDir(root).filePath(entry + "/conf"))) packs.append(entry);
    }
    packs.removeDuplicates();
    packs.sort();
    const auto pack = packName();
    const auto application = QCoreApplication::applicationFilePath();
    const auto compilerPath = QDir(packageDirectory(editorPackRoot(pack), pack)).filePath("compiler");
    const auto compilerFiles = QDir(compilerPath).entryInfoList({"*CodeGen*", "*codegen*"}, QDir::Files, QDir::Name);
    const auto compiler = pack == "_base" ? QStringLiteral("Qt") :
        (pack == "cpp" || pack == "web" || pack == "modules" || pack == "fasm2") ?
            QStringLiteral("RTCG") : QStringLiteral("HiAsm 4");
    const QList<QPair<QString, QString>> entries{
        {"WinVer", QSysInfo::prettyProductName()},
        {"HiAsmVer", QCoreApplication::applicationVersion()},
        {"CodeGenSize", compilerFiles.isEmpty() ? QString() : QString::number(compilerFiles.first().size())},
        {"HiAsmSize", QString::number(QFileInfo(application).size())},
        {"ProjectPath", fileName_.isEmpty() ? QString() : QFileInfo(fileName_).absolutePath()},
        {"WindowsPath", qEnvironmentVariable("WINDIR")},
        {"HiAsmPath", QCoreApplication::applicationDirPath()},
        {"Packs", packs.join(QStringLiteral(", "))}, {"SelPack", pack},
        {"Compilers", QStringLiteral("Qt, RTCG, HiAsm 4")}, {"SelCompiler", compiler}
    };
    TextEdits edits;
    QStringList report;
    for (const auto &[name, value] : entries) {
        const auto text = scriptValue(value, data_str);
        const auto index = element.propertyIndex(name);
        if (index < 0) edits.append({{element.bodyEnd, 0}, QStringLiteral(" %1=%2\n").arg(name, text)});
        else if (element.properties.at(index).second != text) edits.append({element.propertyValues.at(index), text});
        report.append(name + QStringLiteral(": ") + value);
    }
    applySourceEdits(edits);
    QMessageBox dialog(QMessageBox::Information, trEditor("Scheme report"), trEditor("Project and environment information"),
                       QMessageBox::Ok, this);
    dialog.setDetailedText(report.join(u'\n'));
    dialog.exec();
}

void SchemeEditor::loadCorePicture(const QString &address, bool cache, int refresh) {
    const QUrl url(address);
    if ((url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty() || pictureRequests_.contains(address)) return;
    if (!pictureNetwork_) pictureNetwork_ = new QNetworkAccessManager(this);
    pictureRequests_.insert(address);
    QNetworkRequest request(url);
    request.setTransferTimeout(15000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    if (!cache) request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    auto *reply = pictureNetwork_->get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
        constexpr qint64 limit = 4 * 1024 * 1024;
        if (received > limit || total > limit) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, address, cache, refresh] {
        pictureRequests_.remove(address);
        const auto image = reply->error() == QNetworkReply::NoError ? QImage::fromData(reply->readAll()) : QImage();
        if (!image.isNull()) corePictures_.insert(address, image);
        else {
            if (!cache) corePictures_.remove(address);
            emit editorNotice(trEditor("Could not load the picture."));
        }
        reply->deleteLater();
        if (!diagramDirty_) drawLayer(true);
        if (refresh > 0) QTimer::singleShot(qBound(1, refresh, 86400) * 1000, this, [this, address, cache, refresh] {
            for (const auto &layer : diagram_.layers) {
                for (const auto &element : layer.elements) {
                    if (propertyText(element.value("PictureURL")) != address || element.value("Refresh").toInt() != refresh) continue;
                    loadCorePicture(address, cache, refresh);
                    return;
                }
            }
        });
    });
}

void SchemeEditor::updateStudioPreferences() {
    auto settings = studioSettings();
    const bool floating = settings.value("form/editFormat", "fixed") == "floating";
    if (floatingFormEnabled_ != floating) {
        const bool wasOpen = isFormEditorOpen();
        floatingFormEnabled_ = floating;
        floatingFormOpen_ = floating && wasOpen;
        floatingFormEditing_ = floatingFormOpen_;
        if (floating && wasOpen) ui_.editorViews->setCurrentWidget(ui_.diagramPage);
        ui_.editorViews->setTabVisible(ui_.editorViews->indexOf(ui_.formPage), !floating);
        if (!floating && wasOpen) ui_.editorViews->setCurrentWidget(ui_.formPage);
    }
    ui_.editorViews->tabBar()->setVisible(settings.value("appearance/editorViewTabs", false).toBool());
    ui_.canvas->setRenderHint(QPainter::Antialiasing, settings.value("editor/smoothWires", true).toBool());
    const auto showHints = settings.value("editor/linkHints", true).toBool();
    if (showHints != preferredLinkHintsVisible_) linkHintsVisible_ = showHints;
    preferredLinkHintsVisible_ = showHints;
    copyOnCtrlDrag_ = settings.value("editor/copyOnCtrlDrag", false).toBool();
    const bool navigation = settings.value("appearance/showNavigation", true).toBool();
    ui_.pathScroll->setVisible(navigation);
    ui_.sourceEditor->setLineWrapMode(settings.value("source/wrap", false).toBool() ?
                                    QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    auto sourceFont = QApplication::font(ui_.sourceEditor);
    const auto pointSize = settings.value("source/fontSize", 0).toInt();
    if (pointSize > 0) sourceFont.setPointSize(pointSize);
    ui_.sourceEditor->setFont(sourceFont);
    ui_.sourceEditor->setDisplayOptions(settings.value("source/lineNumbers", false).toBool(),
                                       qBound(0, settings.value("source/leftMargin", 0).toInt(), 128));
    if (ui_.canvas->scene() && !diagramDirty_) reloadElementDefinitions();
    updateFormPresentation();
}

void SchemeEditor::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (isFormEditorOpen()) updateFormPresentation();
}

void SchemeEditor::hideEvent(QHideEvent *event) {
    if (floatingForm_) floatingForm_->hide();
    QWidget::hideEvent(event);
}

void SchemeEditor::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && !diagramDirty_) {
        drawLayer(true);
        if (isFormEditorOpen()) refreshForm();
    }
}

bool SchemeEditor::diagramActive() const {
    return ui_.editorViews->currentWidget() == ui_.diagramPage && !isFormView() && !diagramDirty_ && !diagram_.errorLine;
}

bool SchemeEditor::canZoom(bool in) const {
    return diagramActive() && ui_.zoomSlider->value() != (in ? ui_.zoomSlider->maximum() : ui_.zoomSlider->minimum());
}

void SchemeEditor::changeZoom(int amount) {
    if (diagramActive()) ui_.zoomSlider->setValue(ui_.zoomSlider->value() + amount);
}

bool SchemeEditor::hasLinkHints() const {
    if (!diagramActive()) return false;
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    return std::any_of(elements.cbegin(), elements.cend(), [](const auto &element) { return !element.hints.isEmpty(); });
}

void SchemeEditor::setLinkHintsVisible(bool visible) {
    if (linkHintsVisible_ == visible) return;
    linkHintsVisible_ = visible;
    if (diagramActive()) drawLayer(true);
    emit editorActionStateChanged();
}

void SchemeEditor::drawLinkHints(QGraphicsRectItem *item, const SchemeElement &element,
                                 const QList<QPair<QString, QString>> &values, const ElementConfig &config) {
    const auto colors = palette();
    const auto settings = studioSettings();
    const auto background = preferenceColor(settings, "editor/colors/linkedHint");
    const auto foreground = background.isValid() ? QColor(background.lightness() > 127 ? Qt::black : Qt::white) :
                                                   colors.color(QPalette::ToolTipText);
    const auto line = preferenceColor(settings, "editor/colors/hintLine", colors.color(QPalette::Mid));
    for (int index = 0; index < element.hints.size(); ++index) {
        const auto &hint = element.hints.at(index);
        const auto property = std::find_if(config.properties.cbegin(), config.properties.cend(), [&](const auto &p) {
            return QString::fromUtf8(p.name).compare(hint.property, Qt::CaseInsensitive) == 0;
        });
        const auto saved = std::find_if(values.cbegin(), values.cend(), [&](const auto &p) {
            return p.first.compare(hint.property, Qt::CaseInsensitive) == 0;
        });
        auto value = saved != values.cend() ? saved->second :
            property != config.properties.cend() ? QString::fromUtf8(property->initial) : QString();
        if (property != config.properties.cend() && (property->type == data_icon || property->type == data_pixbuf))
            value = hint.property;
        QStringList lines;
        if (decodeSchemeLines(value, lines)) value = lines.join(u'\n');
        else if (value.startsWith(u'"') && value.endsWith(u'"')) value = value.mid(1, value.size() - 2);
        else if (property != config.properties.cend() && (property->type == data_combo || property->type == data_comboEx)) {
            bool ok;
            const auto option = value.toInt(&ok);
            if (ok && option >= 0 && option < property->choices.size()) value = QString::fromUtf8(property->choices.at(option));
        }
        if (value.isEmpty()) value = trEditor("(empty)");

        auto *box = new QGraphicsRectItem(item);
        box->setPos(QPointF(hint.offset) - QPointF(3, 3));
        box->setBrush(background.isValid() ? QBrush(background) : colors.brush(QPalette::ToolTipBase));
        box->setPen(QPen(colors.color(QPalette::Mid), 0));
        box->setZValue(1);
        box->setData(HintIndexRole, index);
        box->setAcceptedMouseButtons(Qt::NoButton);
        auto *label = new QGraphicsTextItem(value, box);
        label->setFont(font());
        label->setDefaultTextColor(foreground);
        label->setAcceptedMouseButtons(Qt::NoButton);
        label->setTextWidth(qBound(36, hint.size.width(), 1200) + 6);
        auto area = label->boundingRect();
        area.setHeight(qMax(area.height(), qBound(0, hint.size.height(), 1200) + 6.0));
        box->setRect(area);
        auto *connector = new QGraphicsLineItem(QLineF(item->rect().center(), box->mapToParent(area.center())), item);
        connector->setPen(QPen(line, 0, Qt::DashLine));
        connector->setFlag(QGraphicsItem::ItemStacksBehindParent);
        connector->setAcceptedMouseButtons(Qt::NoButton);
    }
}

void SchemeEditor::addLinkHint(int index) {
    const int layer = navigation_.last().layer;
    const auto element = diagram_.layers.at(layer).elements.at(index);
    const auto pack = packName();
    const auto config = elementConfig(editorPackRoot(pack), pack, element.name);
    QStringList properties{QStringLiteral("@Hint")};
    for (const auto &property : config.properties) properties.append(QString::fromUtf8(property.name));
    for (const auto &property : element.properties) properties.append(property.first);
    properties.removeDuplicates();
    properties.sort(Qt::CaseInsensitive);
    const auto revision = document()->revision();
    const QPointer<SchemeEditor> editor(this);
    bool accepted;
    const auto property = QInputDialog::getItem(this, trEditor("Element hint"), trEditor("Property for the hint"),
                                                properties, 0, false, &accepted);
    if (!accepted || !editor || revision != document()->revision() || !diagramActive() || navigation_.last().layer != layer) return;
    const auto x = qRound(elementItems_.at(index)->rect().width()) + 12;
    const auto y = element.hints.size() * 30;
    applySourceEdits({{{element.bodyEnd, 0}, QStringLiteral(" AddHint(%1,%2,160,18,%3)\n").arg(x).arg(y).arg(property)}});
    setLinkHintsVisible(true);
}

void SchemeEditor::activateDiagramTool(DiagramTool tool) {
    if (!diagramActive()) return;
    cancelPlacement();
    cancelWireDrag();
    cancelWireRouteDrag();
    cancelDiagramTool();
    diagramTool_ = tool;
    ui_.canvas->setFocus();
    ui_.canvas->viewport()->setCursor(Qt::CrossCursor);
    if (tool == DiagramTool::SlideDown || tool == DiagramTool::SlideRight || tool == DiagramTool::SlideDiagonal) {
        slideGuide_ = scene_->addPath({}, QPen(palette().color(QPalette::Highlight), 0, Qt::DashLine));
        slideGuide_->setZValue(10);
        slideGuide_->setAcceptedMouseButtons(Qt::NoButton);
    }
}

void SchemeEditor::cancelDiagramTool() {
    if (diagramTool_ == DiagramTool::None) return;
    for (const auto &[item, original] : sliding_) item->setPos(original);
    sliding_.clear();
    slideStart_.reset();
    delete slideGuide_;
    slideGuide_ = nullptr;
    diagramTool_ = DiagramTool::None;
    ui_.canvas->viewport()->unsetCursor();
}

void SchemeEditor::updateSlide(const QPoint &point) {
    const auto at = ui_.canvas->mapToScene(point);
    if (slideStart_) {
        const auto delta = at - *slideStart_;
        constexpr auto limit = std::numeric_limits<int>::max();
        for (const auto &[item, original] : sliding_) {
            const auto next = original + delta;
            if (qAbs(next.x()) > limit || qAbs(next.y()) > limit) return;
        }
        for (const auto &[item, original] : sliding_) item->setPos(original + delta);
        return;
    }
    const auto view = ui_.canvas->mapToScene(ui_.canvas->viewport()->rect()).boundingRect();
    const bool down = diagramTool_ != DiagramTool::SlideRight;
    const bool right = diagramTool_ != DiagramTool::SlideDown;
    QPainterPath guide;
    if (down) { guide.moveTo(view.left(), at.y()); guide.lineTo(right ? at.x() : view.right(), at.y()); }
    if (right) { guide.moveTo(at.x(), view.top()); guide.lineTo(at.x(), down ? at.y() : view.bottom()); }
    slideGuide_->setPath(guide);
}

bool SchemeEditor::handleDiagramTool(QMouseEvent *event) {
    const auto point = event->position().toPoint();
    if (event->type() == QEvent::MouseMove) {
        if (slideGuide_) updateSlide(point);
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton && slideStart_) {
        updateSlide(point);
        sliding_.clear();
        cancelDiagramTool();
        commitPositions();
        return true;
    }
    if (event->type() != QEvent::MouseButtonPress) return true;
    if (event->button() != Qt::LeftButton) return true;
    if (slideGuide_) {
        slideStart_ = ui_.canvas->mapToScene(point);
        slideGuide_->hide();
        QSet<int> ids;
        const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
        for (const auto &element : elements)
            if ((diagramTool_ != DiagramTool::SlideRight && element.position.y() > slideStart_->y()) ||
                (diagramTool_ != DiagramTool::SlideDown && element.position.x() > slideStart_->x())) ids.insert(element.id);
        selectIds(ids);
        for (int index : selectedIndices()) {
            auto *item = elementItems_.at(index);
            if (item->flags().testFlag(QGraphicsItem::ItemIsMovable)) sliding_.append({item, item->pos()});
        }
        return true;
    }
    const auto tool = diagramTool_;
    cancelDiagramTool();
    auto *hit = ui_.canvas->itemAt(point);
    const auto *item = elementItem(hit);
    if (!item) return true;
    const int index = item->data(0).toInt();
    if (tool == DiagramTool::AddHint) {
        addLinkHint(index);
    } else {
        while (hit && !hit->data(HintIndexRole).isValid()) hit = hit->parentItem();
        if (hit) {
            const auto &element = diagram_.layers.at(navigation_.last().layer).elements.at(index);
            applySourceEdits({{element.hints.at(hit->data(HintIndexRole).toInt()).line, {}}});
        }
    }
    return true;
}

bool SchemeEditor::eventFilter(QObject *watched, QEvent *event) {
    if (watched == floatingForm_ && event->type() == QEvent::Close) {
        setFormView(false);
        return true;
    }
    if (watched == floatingForm_ && event->type() == QEvent::WindowActivate && floatingFormOpen_ && !floatingFormEditing_) {
        if (editingSource()) ui_.editorViews->setCurrentWidget(ui_.diagramPage);
        floatingFormEditing_ = true;
        emit selectionChanged();
    }
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape &&
        (!placement_.isEmpty() || form_->placementArmed() || wireDrag_ || wireRouteDrag_ || copyDrag_ ||
            diagramTool_ != DiagramTool::None)) {
        cancelPlacement();
        cancelWireDrag();
        cancelWireRouteDrag();
        copyDrag_.reset();
        ui_.canvas->viewport()->unsetCursor();
        cancelDiagramTool();
        return true;
    }
    if (watched == ui_.canvas->viewport()) {
        if (event->type() == QEvent::MouseButtonPress && floatingFormEditing_) {
            floatingFormEditing_ = false;
            form_->armPlacement({});
            emit selectionChanged();
        }
        if (copyDrag_) {
            if (event->type() == QEvent::Hide) {
                copyDrag_.reset();
                ui_.canvas->viewport()->unsetCursor();
            } else if (event->type() == QEvent::MouseMove) {
                const auto *mouse = static_cast<QMouseEvent *>(event);
                if ((mouse->position().toPoint() - copyDrag_->start).manhattanLength() >= QApplication::startDragDistance())
                    ui_.canvas->viewport()->setCursor(Qt::DragCopyCursor);
                return true;
            } else if (event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
                const auto mouse = static_cast<QMouseEvent *>(event)->position().toPoint();
                const auto [start, id] = *copyDrag_;
                copyDrag_.reset();
                ui_.canvas->viewport()->unsetCursor();
                auto ids = selectionIds();
                if ((mouse - start).manhattanLength() < QApplication::startDragDistance()) {
                    if (!ids.remove(id)) ids.insert(id);
                    selectIds(ids);
                } else {
                    if (!ids.contains(id)) selectIds({id});
                    const auto fragment = selectionFragment();
                    if (!fragment.isEmpty()) pasteFragment(fragment, false, ui_.canvas->mapToScene(mouse) - ui_.canvas->mapToScene(start));
                }
                return true;
            }
        }
        if (wireRouteDrag_) {
            if (event->type() == QEvent::Hide) cancelWireRouteDrag();
            if (event->type() == QEvent::MouseMove) {
                const auto *mouse = static_cast<QMouseEvent *>(event);
                wires_.at(wireRouteDrag_->connection)->setPath(wirePolyline(wireRouteAt(mouse->position().toPoint())));
                return true;
            }
            if (event->type() == QEvent::MouseButtonRelease) {
                const auto *mouse = static_cast<QMouseEvent *>(event);
                if (mouse->button() == Qt::LeftButton) {
                    finishWireRouteDrag(mouse->position().toPoint());
                    return true;
                }
            }
            if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::Wheel) return true;
        }
        if (wireDrag_ && (event->type() == QEvent::Leave || event->type() == QEvent::Hide)) {
            if (wireDrag_->tooltipPort) QToolTip::hideText();
            wireDrag_->tooltipPort = nullptr;
        }
        if (diagramTool_ != DiagramTool::None && (event->type() == QEvent::MouseMove ||
            event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease ||
            event->type() == QEvent::MouseButtonDblClick)) return handleDiagramTool(static_cast<QMouseEvent *>(event));
        if (!placement_.isEmpty()) {
            if (event->type() == QEvent::Enter || event->type() == QEvent::MouseMove) {
                ui_.canvas->viewport()->setCursor(placementCursor_);
                if (event->type() == QEvent::MouseMove) return true;
            }
            if (event->type() == QEvent::MouseButtonPress) {
                const auto *mouse = static_cast<QMouseEvent *>(event);
                if (mouse->button() == Qt::LeftButton) {
                    const auto name = placement_;
                    cancelPlacement();
                    insertElement(name, ui_.canvas->mapToScene(mouse->position().toPoint()).toPoint());
                    return true;
                }
            }
        }
        if (event->type() == QEvent::MouseButtonPress && !diagram_.errorLine) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            auto *point = ui_.canvas->itemAt(mouse->position().toPoint());
            if (mouse->button() == Qt::LeftButton && mouse->modifiers().testFlag(Qt::ControlModifier)) {
                if (auto *item = elementItem(point)) {
                    if (copyOnCtrlDrag_ && !protectedElement(item->data(0).toInt()))
                        copyDrag_ = CopyDrag{mouse->position().toPoint(), item->data(ElementIdRole).toInt()};
                    else item->setSelected(!item->isSelected());
                    return true;
                }
            }
            if (mouse->button() == Qt::LeftButton && point && point->data(FrameRole).toBool() &&
                point->flags().testFlag(QGraphicsItem::ItemIsMovable)) {
                auto *frame = static_cast<QGraphicsRectItem *>(point);
                const auto pos = frame->mapFromScene(ui_.canvas->mapToScene(mouse->position().toPoint()));
                resizeEdges_ = {};
                if (qAbs(pos.x() - frame->rect().right()) <= 4) resizeEdges_ |= Qt::RightEdge;
                if (qAbs(pos.y() - frame->rect().bottom()) <= 4) resizeEdges_ |= Qt::BottomEdge;
                if (resizeEdges_) {
                    scene_->clearSelection();
                    frame->setSelected(true);
                    resizeIndex_ = frame->data(0).toInt();
                    resizePreview_ = scene_->addRect(frame->mapRectToScene(frame->rect()),
                        QPen(palette().color(QPalette::Highlight), 1, Qt::DashLine));
                    return true;
                }
            }
            if (mouse->button() == Qt::LeftButton && point && point->data(2).isValid()) {
                beginWireDrag(point, mouse->position().toPoint());
                return true;
            }
            if (mouse->button() == Qt::LeftButton && !mouse->modifiers().testFlag(Qt::ControlModifier) &&
                (!point || point->data(1).isValid()) && beginWireRouteDrag(mouse->position().toPoint()))
                return true;
        } else if (resizePreview_ && (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease)) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const auto *item = elementItems_.at(resizeIndex_);
            const auto pos = item->mapFromScene(ui_.canvas->mapToScene(mouse->position().toPoint()));
            const auto minimum = item->data(MinimumFrameSizeRole).toSize();
            auto rect = item->rect().toRect();
            if (resizeEdges_.testFlag(Qt::RightEdge)) rect.setWidth(qMax(minimum.width(), qRound(pos.x())));
            if (resizeEdges_.testFlag(Qt::BottomEdge)) rect.setHeight(qMax(minimum.height(), qRound(pos.y())));
            resizePreview_->setRect(item->mapRectToScene(rect));
            if (event->type() == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton) {
                delete resizePreview_;
                resizePreview_ = nullptr;
                if (rect != item->rect().toRect()) commitGeometry(resizeIndex_, rect, true);
            }
            return true;
        } else if (wireDrag_ && event->type() == QEvent::MouseMove) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const auto position = mouse->position().toPoint();
            auto &drag = *wireDrag_;
            if (!drag.preview->isVisible() && (position - drag.start).manhattanLength() >= QApplication::startDragDistance()) {
                if (auto *wire = wires_.value(drag.connection)) wire->hide();
                drag.preview->show();
            }
            drag.preview->setLine(QLineF(drag.preview->line().p1(), ui_.canvas->mapToScene(position)));
            auto *viewport = ui_.canvas->viewport();
            const auto *port = drag.preview->isVisible() && viewport->rect().contains(position)
                ? ui_.canvas->itemAt(position) : nullptr;
            if (port && (!port->data(2).isValid() ||
                (port->data(PortOwnerRole).toInt() == drag.anchorId && port->data(2).toString() == drag.anchorPort)))
                port = nullptr;
            if (port != drag.tooltipPort) {
                if (port) {
                    const auto area = ui_.canvas->mapFromScene(port->sceneBoundingRect()).boundingRect();
                    QToolTip::showText(mouse->globalPosition().toPoint(), port->toolTip(), viewport, area);
                } else QToolTip::hideText();
                drag.tooltipPort = port;
            }
            return true;
        } else if (event->type() == QEvent::MouseButtonDblClick && !diagram_.errorLine) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            auto *item = elementItem(ui_.canvas->itemAt(mouse->position().toPoint()));
            if (mouse->button() == Qt::LeftButton && item) {
                if (mouse->modifiers().testFlag(Qt::ControlModifier)) return true;
                const auto &element = diagram_.layers.at(navigation_.last().layer).elements.at(item->data(0).toInt());
                if (element.name == "ImageMulti") {
                    const auto file = linkedSchemeFile(element, fileName());
                    if (file.isFile()) {
                        emit relatedSchemeRequested(file.absoluteFilePath());
                        return true;
                    }
                }
                if (element.child >= 0 || canCreateChild(packName(), element)) {
                    enterChild(item->data(0).toInt());
                    return true;
                }
                if (element.name == "VisualStrings") {
                    QStringList lines;
                    const auto value = element.value("Lines");
                    if (!decodeSchemeLines(value, lines))
                        lines = value.split(QStringLiteral("#13#10"));
                    const int id = element.id;
                    bool accepted = false;
                    const auto text = QInputDialog::getMultiLineText(this, trEditor("VisualStrings"), trEditor("Text"),
                                                                    lines.join(u'\n'), &accepted);
                    if (accepted) {
                        selectIds({id});
                        changeSelectedProperty(QStringLiteral("Lines"), encodeSchemeLines(text.split(u'\n')));
                    }
                    return true;
                }
                if (auto *annotation = dynamic_cast<CoreAnnotationItem *>(item)) {
                    if (const auto url = annotation->webLink(); !url.isEmpty()) {
                        QDesktopServices::openUrl(url);
                        return true;
                    }
                }
                if (element.name == "PictureTip" || element.name == "ImageMulti") {
                    const auto address = propertyText(element.value("PictureURL"));
                    if (!address.isEmpty() && !corePictures_.contains(address)) {
                        loadCorePicture(address, element.value("Cache").toInt() == 0, element.value("Refresh").toInt());
                        return true;
                    }
                }
                if (element.name == "PointHint") {
                    const auto &layer = diagram_.layers.at(navigation_.last().layer);
                    const auto hintIndex = item->data(0).toInt();
                    for (const auto &wire : layer.connections) {
                        const int linkedId = wire.source == hintIndex ? wire.targetId :
                            wire.targetId == element.id ? layer.elements.at(wire.source).id : -1;
                        if (linkedId < 0 || linkedId == element.id) continue;
                        for (auto *target : elementItems_) {
                            if (target->data(ElementIdRole).toInt() != linkedId) continue;
                            selectIds({linkedId});
                            ui_.canvas->ensureVisible(target);
                            return true;
                        }
                    }
                }
                if (element.name == "Check") {
                    const auto next = element.value("Check").toInt() == 0 ? QStringLiteral("1") : QStringLiteral("0");
                    selectIds({element.id});
                    changeSelectedProperty(QStringLiteral("Check"), next);
                    return true;
                }
                if (element.name == "SDKBtn") {
                    runEditorScripts(QStringLiteral("Click"), {}, element.id);
                    return true;
                }
                if (element.name == "BugReport") {
                    showCoreReport(element);
                    return true;
                }
                if (element.name == "AccessFTP") {
                    const auto field = [&](const char *name) { return propertyText(element.value(QString::fromLatin1(name))); };
                    const int port = field("Port").toInt();
                    openCoreFtp(this, {field("Host"), port, field("Folder"), field("Site"),
                        field("Username"), field("Password"), field("Template")});
                    return true;
                }
                if (!item->isSelected() || scene_->selectedItems().size() != 1) {
                    scene_->clearSelection();
                    item->setSelected(true);
                }
                emit primaryPropertyRequested();
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton && wireDrag_) {
                finishWireDrag(mouse->position().toPoint());
                return true;
            }
            if (mouse->button() == Qt::LeftButton)
                QTimer::singleShot(0, this, &SchemeEditor::commitPositions);
        } else if (event->type() == QEvent::Wheel) {
            const auto *wheel = static_cast<QWheelEvent *>(event);
            if (wheel->modifiers().testFlag(Qt::ControlModifier) && wheel->angleDelta().y() != 0) {
                const auto step = wheel->angleDelta().y() > 0 ? 1.2 : 1 / 1.2;
                ui_.zoomSlider->setValue(qRound(ui_.zoomSlider->value() * step));
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}
