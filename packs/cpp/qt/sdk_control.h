#pragma once

#include "legacy_text.h"
#include "scheme_diagram.h"
#include <QFile>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHash>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QShortcut>
#include <QSet>
#include <QTabWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace HiasmControls {

class SdkView final : public QGraphicsView {
public:
    using QGraphicsView::QGraphicsView;
    std::function<void()> moved;
    std::function<void(int)> entered;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override {
        QGraphicsView::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton && moved) moved();
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override {
        auto *item = itemAt(event->position().toPoint());
        while (item && item->parentItem()) item = item->parentItem();
        if (event->button() == Qt::LeftButton && item && item->data(0).isValid() && entered) {
            entered(item->data(0).toInt());
        } else {
            QGraphicsView::mouseDoubleClickEvent(event);
        }
    }
};

class SdkControl final : public QWidget {
public:
    explicit SdkControl(QWidget *owner) : QWidget(owner), tabs(new QTabWidget(this)),
        view(new SdkView(tabs)), source(new QPlainTextEdit(tabs)), scene(new QGraphicsScene(view)) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(tabs);
        view->setScene(scene);
        view->setDragMode(QGraphicsView::RubberBandDrag);
        view->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        tabs->addTab(view, tr("Scheme"));
        tabs->addTab(source, tr("Source"));
        setFocusProxy(view);
        source->setPlainText(QStringLiteral("Make(cpp)\n"));
        connect(source, &QPlainTextEdit::textChanged, this, [this] { dirty = true; });
        connect(tabs, &QTabWidget::currentChanged, this, [this](int page) {
            if (page == 0) { if (dirty) levels = {0}; redraw(); }
        });
        view->moved = [this] { savePositions(); };
        view->entered = [this](int index) {
            const auto &layers = diagram.layers.at(levels.last()).elements.at(index).childLayers;
            if (layers.isEmpty()) return;
            levels.append(layers.first());
            redraw();
        };
        shortcut(QKeySequence(Qt::Key_Backspace), QStringLiteral("parent"));
        shortcut(QKeySequence(Qt::Key_Delete), QStringLiteral("delete"));
        shortcut(QKeySequence::SelectAll, QStringLiteral("selectall"));
        shortcut(QKeySequence::Undo, QStringLiteral("undo"));
        shortcut(QKeySequence::Redo, QStringLiteral("redo"));
        redraw();
    }

    bool load(const QString &name) {
        if (name.isEmpty()) return false;
        QFile file(name);
        if (!file.open(QIODevice::ReadOnly)) return false;
        const auto bytes = file.readAll();
        if (file.error() != QFileDevice::NoError || bytes.contains('\0')) return false;
        auto text = HiasmText::decode(bytes);
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
        if (readSchemeDiagram(text).errorLine) return false;
        bom = bytes.startsWith("\xef\xbb\xbf");
        preserveCrlf = bytes.contains("\r\n");
        delphiEncoding = !bom && (!bytes.isValidUtf8() ||
            text.trimmed().startsWith(QStringLiteral("Make(delphi)"), Qt::CaseInsensitive));
        source->setPlainText(text);
        levels = {0};
        redraw();
        return true;
    }

    bool save(const QString &name) const {
        auto text = source->toPlainText();
        if (name.isEmpty() || readSchemeDiagram(text).errorLine) return false;
        QSaveFile file(name);
        if (!file.open(QIODevice::WriteOnly)) return false;
        if (preserveCrlf) text.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
        auto data = delphiEncoding ? HiasmText::encodeDelphi(text) : text.toUtf8();
        if (bom) data.prepend("\xef\xbb\xbf");
        return file.write(data) == data.size() && file.commit();
    }

    void setSchemeCursor(const QString &value) {
        static const QStringList names{
            "crDefault", "crArrow", "crIBeam", "crHandPoint", "crHourGlass", "crHelp", "crBusy", "crWait",
            "crCross", "crSize", "crNo", "crSizeAll", "crSizeNESW", "crSizeNS", "crSizeNWSE", "crSizeWE",
            "crUpArrow", "crPen", "crCD"};
        static constexpr Qt::CursorShape shapes[]{
            Qt::ArrowCursor, Qt::ArrowCursor, Qt::IBeamCursor, Qt::PointingHandCursor, Qt::WaitCursor,
            Qt::WhatsThisCursor, Qt::BusyCursor, Qt::WaitCursor, Qt::CrossCursor, Qt::SizeAllCursor,
            Qt::ForbiddenCursor, Qt::SizeAllCursor, Qt::SizeBDiagCursor, Qt::SizeVerCursor, Qt::SizeFDiagCursor,
            Qt::SizeHorCursor, Qt::UpArrowCursor, Qt::CrossCursor, Qt::ArrowCursor};
        bool numeric;
        const int valueIndex = value.toInt(&numeric);
        const auto index = numeric ? qsizetype(valueIndex) : names.indexOf(value);
        if (index <= 0 || index >= names.size()) view->viewport()->unsetCursor();
        else view->viewport()->setCursor(shapes[index]);
    }

    void command(const QString &name, const QString &param = {}) {
        const auto key = name.trimmed().toLower();
        if (key == "openfile") { load(param); return; }
        if (key == "savefile") { save(param); return; }
        if (key == "source") { tabs->setCurrentIndex(1); return; }
        if (key == "scheme") { tabs->setCurrentIndex(0); return; }
        if (key == "undo" || key == "redo") {
            if (key == "undo") source->undo();
            else source->redo();
            if (tabs->currentIndex() == 0) redraw();
            return;
        }
        if (tabs->currentIndex() == 1) {
            if (key == "selectall") source->selectAll();
            else if (key == "copy") source->copy();
            else if (key == "cut") source->cut();
            else if (key == "paste") source->paste();
            return;
        }
        if (key == "root" || key == "parent") {
            if (key == "root") levels = {0};
            else if (levels.size() > 1) levels.removeLast();
            redraw();
        } else if (key == "delete") {
            removeSelected();
        } else if (key == "selectall") {
            for (auto *item : nodes) item->setSelected(true);
        } else if (key == "zoomin" || key == "zoomout") {
            const auto scale = key == "zoomin" ? 1.2 : 1.0 / 1.2;
            if (const auto next = view->transform().m11() * scale; next >= 0.25 && next <= 4.0)
                view->scale(scale, scale);
        }
    }

protected:
    void changeEvent(QEvent *event) override {
        QWidget::changeEvent(event);
        if (tabs->currentIndex() == 0 &&
            (event->type() == QEvent::FontChange || event->type() == QEvent::PaletteChange)) redraw();
    }

private:
    void shortcut(const QKeySequence &sequence, const QString &commandName) {
        auto *binding = new QShortcut(sequence, view);
        binding->setContext(Qt::WidgetWithChildrenShortcut);
        connect(binding, &QShortcut::activated, this, [this, commandName] { command(commandName); });
    }

    void redraw() {
        scene->clear();
        nodes.clear();
        diagram = readSchemeDiagram(source->toPlainText());
        dirty = false;
        if (diagram.errorLine) {
            scene->addText(tr("Invalid scheme at line %1").arg(diagram.errorLine));
            view->setSceneRect(scene->itemsBoundingRect());
            return;
        }
        while (levels.size() > 1 && levels.last() >= diagram.layers.size()) levels.removeLast();
        const auto colors = palette();
        view->setBackgroundBrush(colors.base());
        const auto &layer = diagram.layers.at(levels.last());
        QHash<int, QRectF> rectangles;
        for (const auto &element : layer.elements) {
            const qreal width = qMax(42, fontMetrics().horizontalAdvance(element.name) + 10);
            auto *node = scene->addRect(QRectF(0, 0, width, 26), QPen(colors.mid().color()), colors.button());
            node->setData(0, nodes.size());
            node->setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable);
            node->setPos(element.position);
            auto *text = new QGraphicsSimpleTextItem(element.name, node);
            text->setFont(font());
            text->setBrush(colors.buttonText());
            text->setPos(5, (26 - text->boundingRect().height()) / 2);
            rectangles.insert(element.id, node->sceneBoundingRect());
            nodes.append(node);
        }
        for (const auto &connection : layer.connections) {
            if (!rectangles.contains(connection.targetId)) continue;
            const auto from = rectangles.value(layer.elements.at(connection.source).id);
            const auto to = rectangles.value(connection.targetId);
            QPainterPath path(QPointF(from.right(), from.center().y()));
            for (const auto &bend : connection.bends) path.lineTo(bend);
            if (connection.bends.isEmpty()) {
                const auto x = (from.right() + to.left()) / 2;
                path.lineTo(x, from.center().y());
                path.lineTo(x, to.center().y());
            }
            path.lineTo(to.left(), to.center().y());
            auto *wire = scene->addPath(path, QPen(colors.highlight().color()));
            wire->setZValue(-1);
        }
        view->setSceneRect(scene->itemsBoundingRect().united(QRectF(0, 0, 1, 1)).adjusted(-12, -12, 12, 12));
    }

    using Edits = QList<QPair<SchemeTextSpan, QString>>;

    void apply(Edits changes) {
        if (changes.isEmpty()) return;
        std::sort(changes.begin(), changes.end(), [](const auto &a, const auto &b) { return a.first.start > b.first.start; });
        QTextCursor cursor(source->document());
        cursor.beginEditBlock();
        for (const auto &[span, value] : changes) {
            cursor.setPosition(int(span.start));
            cursor.setPosition(int(span.start + span.length), QTextCursor::KeepAnchor);
            cursor.insertText(value);
        }
        cursor.endEditBlock();
        redraw();
    }

    void savePositions() {
        if (diagram.errorLine) return;
        Edits changes;
        const auto &elements = diagram.layers.at(levels.last()).elements;
        for (qsizetype i = 0; i < nodes.size(); ++i) {
            const auto &element = elements.at(i);
            const auto position = nodes.at(i)->pos();
            if (position == element.position) continue;
            changes.append({element.xText, QString::number(position.x(), 'f', 3)});
            changes.append({element.yText, QString::number(position.y(), 'f', 3)});
        }
        apply(changes);
    }

    void removeSelected() {
        if (diagram.errorLine) return;
        Edits changes;
        const auto &layer = diagram.layers.at(levels.last());
        QSet<int> ids;
        for (qsizetype i = 0; i < nodes.size(); ++i) {
            if (!nodes.at(i)->isSelected()) continue;
            const auto &element = layer.elements.at(i);
            ids.insert(element.id);
            changes.append({element.declaration, {}});
        }
        for (const auto &connection : layer.connections) {
            if (ids.contains(connection.targetId) && !ids.contains(layer.elements.at(connection.source).id))
                changes.append({connection.line, {}});
        }
        apply(changes);
    }

    QTabWidget *tabs;
    SdkView *view;
    QPlainTextEdit *source;
    QGraphicsScene *scene;
    QList<QGraphicsRectItem *> nodes;
    QList<int> levels{0};
    SchemeDiagram diagram;
    bool dirty = false, delphiEncoding = false, preserveCrlf = false, bom = false;
};

} // namespace HiasmControls
