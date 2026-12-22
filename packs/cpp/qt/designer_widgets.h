#pragma once

#include "widget_theme_colors.h"
#include <QCalendarWidget>
#include <QColumnView>
#include <QCommandLinkButton>
#include <QDateTimeEdit>
#include <QDial>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFrame>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLCDNumber>
#include <QListView>
#include <QMainWindow>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMetaEnum>
#include <QPainter>
#include <QRegularExpression>
#include <QStandardItemModel>
#include <QTableView>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeView>
#include <QUndoStack>
#include <QUndoView>
#include <QVBoxLayout>
#include <functional>

#ifdef HIASM_DESIGNER_OPENGL
#include <QOpenGLFunctions>
#include <QOpenGLWidget>
#endif

namespace HiasmDesigner {
using Properties = QHash<QString, QString>;
using Event = std::function<void(QVariant)>;

inline Properties properties(const QString &json) {
    Properties result;
    const auto object = QJsonDocument::fromJson(json.toUtf8()).object();
    for (auto item = object.begin(); item != object.end(); ++item)
        result.insert(item.key(), item.value().toString());
    return result;
}

inline QStringList lines(QString text) {
    if (text.isEmpty()) return {};
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    return text.split(u'\n');
}

inline QDialogButtonBox::StandardButtons standardButtons(const QString &text) {
    const auto options = QMetaEnum::fromType<QDialogButtonBox::StandardButtons>();
    QDialogButtonBox::StandardButtons result;
    const auto tokens = text.split(QRegularExpression(QStringLiteral("[,;|]")), Qt::SkipEmptyParts);
    for (const auto &token : tokens)
        for (int i = 0; i < options.keyCount(); ++i)
            if (token.trimmed().compare(QString::fromLatin1(options.key(i)), Qt::CaseInsensitive) == 0) {
                result |= QDialogButtonBox::StandardButton(options.value(i));
                break;
            }
    return result;
}

inline void modelItems(QAbstractItemView &view, const QString &text, const QString &headers) {
    auto *model = qobject_cast<QStandardItemModel *>(view.model());
    model->clear();
    if (!headers.isEmpty()) model->setHorizontalHeaderLabels(headers.split(u'\t'));
    const bool hierarchy = qobject_cast<QTreeView *>(&view) || qobject_cast<QColumnView *>(&view);
    const bool table = qobject_cast<QTableView *>(&view);
    QList<QStandardItem *> parents{model->invisibleRootItem()};
    for (const auto &line : lines(text)) {
        if (hierarchy) {
            qsizetype next = 0;
            while (next < line.size() && line.at(next) == u'\t') ++next;
            const auto depth = qMin(next, parents.size() - 1);
            auto *item = new QStandardItem(line.mid(next));
            parents.at(depth)->appendRow(item);
            parents.resize(depth + 1);
            parents.append(item);
        } else if (table) {
            QList<QStandardItem *> row;
            for (const auto &field : line.split(u'\t')) row.append(new QStandardItem(field));
            model->appendRow(row);
        } else {
            model->appendRow(new QStandardItem(line));
        }
    }
}

inline void setDateValue(QDateTimeEdit &widget, const QString &text) {
    if (qobject_cast<QDateEdit *>(&widget)) {
        if (const auto date = QDate::fromString(text, Qt::ISODate); date.isValid()) widget.setDate(date);
    } else if (qobject_cast<QTimeEdit *>(&widget)) {
        if (const auto time = QTime::fromString(text, Qt::ISODate); time.isValid()) widget.setTime(time);
    } else if (const auto dateTime = QDateTime::fromString(text, Qt::ISODate); dateTime.isValid()) {
        widget.setDateTime(dateTime);
    }
}

inline QString dateValue(const QDateTimeEdit &widget) {
    if (qobject_cast<const QDateEdit *>(&widget)) return widget.date().toString(Qt::ISODate);
    if (qobject_cast<const QTimeEdit *>(&widget)) return widget.time().toString(Qt::ISODate);
    return widget.dateTime().toString(Qt::ISODate);
}

class HistoryCommand final : public QUndoCommand {
public:
    HistoryCommand(QUndoView &view, const QString &label) : QUndoCommand(label), view_(view) {}
    void undo() override { dispatch("designerUndo"); }
    void redo() override {
        // doPush records an action already performed by the scheme.
        if (first_) first_ = false;
        else dispatch("designerRedo");
    }

private:
    void dispatch(const char *name) const {
        const auto call = view_.property(name).value<Event>();
        if (call) call(text());
    }
    QUndoView &view_;
    bool first_ = true;
};

inline void sceneItems(QGraphicsScene &scene, const QString &text) {
    scene.clear();
    qreal top = 0;
    for (const auto &line : lines(text)) {
        auto *item = scene.addText(line);
        item->setPos(0, top);
        top += item->boundingRect().height();
        item->setFlag(QGraphicsItem::ItemIsSelectable);
    }
}

#ifdef HIASM_DESIGNER_OPENGL
class OpenGLWidget final : public QOpenGLWidget, protected QOpenGLFunctions {
public:
    using QOpenGLWidget::QOpenGLWidget;
    Event painted;
    QColor background;
protected:
    void initializeGL() override { initializeOpenGLFunctions(); }
    void paintGL() override {
        const auto color = background.isValid() ? background : palette().color(QPalette::Window);
        glClearColor(color.redF(), color.greenF(), color.blueF(), color.alphaF());
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (painted) painted({});
    }
};
#endif

inline QWidget *create(const QString &kind, const Properties &p, QWidget *parent, bool preview = false) {
    if (kind == "ToolButton") {
        auto *widget = new QToolButton(parent);
        widget->setText(p.value("Caption"));
        widget->setCheckable(p.value("Checkable").toInt() != 0);
        widget->setChecked(p.value("Checked").toInt() != 0);
        widget->setAutoRaise(p.value("AutoRaise").toInt() != 0);
        return widget;
    }
    if (kind == "CommandLinkButton") return new QCommandLinkButton(p.value("Caption"), p.value("Description"), parent);
    if (kind == "DialogButtonBox") {
        const auto orientation = p.value("Orientation").toInt() ? Qt::Vertical : Qt::Horizontal;
        auto *widget = new QDialogButtonBox(standardButtons(p.value("Buttons")), orientation, parent);
        widget->setCenterButtons(p.value("CenterButtons").toInt() != 0);
        return widget;
    }
    if (kind == "ListView" || kind == "ModelTreeView" || kind == "TableView" || kind == "ColumnView") {
        QAbstractItemView *widget = nullptr;
        if (kind == "ListView") widget = new QListView(parent);
        if (kind == "ModelTreeView") widget = new QTreeView(parent);
        if (kind == "TableView") widget = new QTableView(parent);
        if (kind == "ColumnView") widget = new QColumnView(parent);
        widget->setModel(new QStandardItemModel(widget));
        widget->setEditTriggers(p.value("Editable").toInt() ? QAbstractItemView::DoubleClicked :
                                                              QAbstractItemView::NoEditTriggers);
        widget->setAlternatingRowColors(p.value("AlternatingRows").toInt() != 0);
        widget->setProperty("designerHeaders", p.value("Headers"));
        modelItems(*widget, p.value("Items"), p.value("Headers"));
        return widget;
    }
    if (kind == "UndoView") {
        auto *widget = new QUndoView(parent);
        widget->setStack(new QUndoStack(widget));
        if (!p.value("EmptyLabel").isEmpty()) widget->setEmptyLabel(p.value("EmptyLabel"));
        return widget;
    }
    if (kind == "Frame") {
        constexpr QFrame::Shape shapes[]{QFrame::NoFrame, QFrame::Box, QFrame::Panel, QFrame::StyledPanel,
                                         QFrame::WinPanel, QFrame::HLine, QFrame::VLine};
        constexpr QFrame::Shadow shadows[]{QFrame::Plain, QFrame::Raised, QFrame::Sunken};
        auto *widget = new QFrame(parent);
        widget->setFrameShape(shapes[qBound(0, p.value("Shape").toInt(), 6)]);
        widget->setFrameShadow(shadows[qBound(0, p.value("Shadow").toInt(), 2)]);
        widget->setLineWidth(qBound(0, p.value("LineWidth").toInt(), 32));
        return widget;
    }
    if (kind == "MdiArea") {
        auto *widget = new QMdiArea(parent);
        widget->setViewMode(p.value("Tabbed").toInt() ? QMdiArea::TabbedView : QMdiArea::SubWindowView);
        return widget;
    }
    if (kind == "DockWidget") {
        auto *host = new QMainWindow(parent);
        // QMainWindow adds Qt::Window in its constructor, even with a parent.
        host->setWindowFlags(Qt::Widget);
        host->setProperty("designerContent", p.value("Content"));
        auto *dock = new QDockWidget(p.value("Caption"), host);
        dock->setObjectName("designerDock");
        if (preview) {
            dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
        } else {
            dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable |
                (p.value("Closable").toInt() ? QDockWidget::DockWidgetClosable : QDockWidget::NoDockWidgetFeatures));
        }
        constexpr Qt::DockWidgetArea areas[]{Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea,
                                             Qt::TopDockWidgetArea, Qt::BottomDockWidgetArea};
        host->addDockWidget(areas[qBound(0, p.value("Area").toInt(), 3)], dock);
        return host;
    }
    if (kind == "FontComboBox") {
        auto *widget = new QFontComboBox(parent);
        constexpr QFontComboBox::FontFilter filters[]{QFontComboBox::AllFonts, QFontComboBox::ScalableFonts,
            QFontComboBox::MonospacedFonts, QFontComboBox::ProportionalFonts};
        widget->setFontFilters(filters[qBound(0, p.value("Filter").toInt(), 3)]);
        if (!p.value("FontName").isEmpty()) widget->setCurrentFont(QFont(p.value("FontName")));
        return widget;
    }
    if (kind == "DoubleSpinBox") {
        auto *widget = new QDoubleSpinBox(parent);
        widget->setDecimals(qBound(0, p.value("Decimals").toInt(), 15));
        const auto minimum = p.value("Min").toDouble();
        widget->setRange(minimum, qMax(minimum, p.value("Max").toDouble()));
        widget->setSingleStep(p.value("Step").toDouble());
        widget->setValue(p.value("Value").toDouble());
        return widget;
    }
    if (kind == "DateTimeEdit" || kind == "DateEdit" || kind == "TimeEdit") {
        QDateTimeEdit *widget = nullptr;
        if (kind == "DateEdit") widget = new QDateEdit(QDate::currentDate(), parent);
        if (kind == "TimeEdit") widget = new QTimeEdit(QTime::currentTime(), parent);
        if (kind == "DateTimeEdit") widget = new QDateTimeEdit(QDateTime::currentDateTime(), parent);
        if (!p.value("DisplayFormat").isEmpty()) widget->setDisplayFormat(p.value("DisplayFormat"));
        if (kind != "TimeEdit") widget->setCalendarPopup(p.value("CalendarPopup").toInt() != 0);
        setDateValue(*widget, p.value("Value"));
        return widget;
    }
    if (kind == "Dial") {
        auto *widget = new QDial(parent);
        const auto minimum = p.value("Min").toInt();
        widget->setRange(minimum, qMax(minimum, p.value("Max").toInt()));
        widget->setSingleStep(qMax(1, p.value("Step").toInt()));
        widget->setNotchesVisible(p.value("Notches").toInt() != 0);
        widget->setWrapping(p.value("Wrapping").toInt() != 0);
        widget->setValue(p.value("Value").toInt());
        return widget;
    }
    if (kind == "KeySequenceEdit") {
        auto *widget = new QKeySequenceEdit(QKeySequence::fromString(p.value("Sequence"), QKeySequence::PortableText), parent);
        widget->setMaximumSequenceLength(qBound(1, p.value("MaximumLength").toInt(), 4));
        widget->setClearButtonEnabled(true);
        return widget;
    }
    if (kind == "TextBrowser") {
        auto *widget = new QTextBrowser(parent);
        widget->setOpenLinks(false);
        widget->setHtml(p.value("Html"));
        return widget;
    }
    if (kind == "GraphicsView") {
        auto *widget = new QGraphicsView(parent);
        widget->setScene(new QGraphicsScene(widget));
        widget->setRenderHint(QPainter::Antialiasing);
        sceneItems(*widget->scene(), p.value("Items"));
        return widget;
    }
    if (kind == "CalendarWidget") {
        auto *widget = new QCalendarWidget(parent);
        widget->setGridVisible(p.value("GridVisible").toInt() != 0);
        if (const auto date = QDate::fromString(p.value("Value"), Qt::ISODate); date.isValid()) widget->setSelectedDate(date);
        return widget;
    }
    if (kind == "LCDNumber") {
        auto *widget = new QLCDNumber(qBound(1, p.value("DigitCount").toInt(), 99), parent);
        widget->setMode(static_cast<QLCDNumber::Mode>(qBound(0, p.value("Mode").toInt(), 3)));
        widget->setSegmentStyle(static_cast<QLCDNumber::SegmentStyle>(qBound(0, p.value("SegmentStyle").toInt(), 2)));
        widget->setSmallDecimalPoint(p.value("SmallDecimalPoint").toInt() != 0);
        widget->display(p.value("Value").toDouble());
        return widget;
    }
    if (kind == "OpenGLWidget") {
#ifdef HIASM_DESIGNER_OPENGL
        auto *widget = new OpenGLWidget(parent);
        widget->background = HiasmColors::resolve(p.value("ClearColor"), widget->palette());
#else
        auto *widget = new QFrame(parent);
        widget->setFrameShape(QFrame::StyledPanel);
        HiasmColors::applyBackground(widget, p.value("ClearColor"));
        widget->setAutoFillBackground(true);
#endif
        return widget;
    }
    return nullptr;
}

inline QDockWidget *dockOf(QWidget *widget) {
    return widget && qobject_cast<QMainWindow *>(widget) ?
        widget->findChild<QDockWidget *>("designerDock", Qt::FindDirectChildrenOnly) : nullptr;
}

inline QWidget *createDockContent(QWidget *host) {
    auto *dock = dockOf(host);
    auto *content = new QWidget(dock);
    content->setObjectName("designerDockContent");
    dock->setWidget(content);
    return content;
}

inline void attach(QWidget &host, QWidget &form, const QString &name) {
    const auto targets = host.property("designerTargets").value<Properties>();
    const auto object = targets.value(name.trimmed());
    if (object.isEmpty()) return;
    auto *content = form.findChild<QWidget *>(object);
    if (!content || content == &host || content->isWindow() || content->isAncestorOf(&host)) return;
    if (auto *mdi = qobject_cast<QMdiArea *>(&host)) {
        for (auto *window : mdi->subWindowList()) {
            if (window->widget() != content) continue;
            window->show();
            mdi->setActiveSubWindow(window);
            return;
        }
        auto *window = mdi->addSubWindow(content);
        window->setAttribute(Qt::WA_DeleteOnClose, false);
        window->setWindowTitle(name);
        window->show();
    } else if (auto *dock = dockOf(&host)) {
        if (dock->widget() != content) {
            if (auto *previous = dock->widget()) {
                previous->hide();
                previous->setParent(host.parentWidget());
            }
            dock->setWidget(content);
        }
        content->show();
    }
}

inline QVariant value(QWidget *widget, const QString &port) {
    if (!widget) return {};
    if (port == "Width") return widget->width();
    if (port == "Height") return widget->height();
    if (port == "Left") return widget->x();
    if (port == "Top") return widget->y();
    if (port == "Handle") return qulonglong(widget->winId());
    if (port == "PHandle") return qulonglong(quintptr(widget));
    if (port == "Checked") return widget->property("checked");
    if (port == "Value" && widget->metaObject()->indexOfProperty("value") >= 0)
        return widget->property("value");
    if (auto *history = qobject_cast<QUndoView *>(widget)) {
        if (port == "Index") return history->stack()->index();
        if (port == "Count") return history->stack()->count();
    }
    if (auto *view = qobject_cast<QAbstractItemView *>(widget)) {
        if (port == "Index") return view->currentIndex().row();
        if (port == "Text") return view->currentIndex().data();
        if (port == "Count") return view->model()->rowCount(view->rootIndex());
    }
    if (auto *font = qobject_cast<QFontComboBox *>(widget)) return font->currentFont().family();
    if (auto *editor = qobject_cast<QDateTimeEdit *>(widget)) return dateValue(*editor);
    if (auto *calendar = qobject_cast<QCalendarWidget *>(widget)) return calendar->selectedDate().toString(Qt::ISODate);
    if (auto *keys = qobject_cast<QKeySequenceEdit *>(widget)) return keys->keySequence().toString(QKeySequence::PortableText);
    if (auto *browser = qobject_cast<QTextBrowser *>(widget))
        return port == "Source" ? browser->source().toString() : browser->toPlainText();
    if (auto *graphics = qobject_cast<QGraphicsView *>(widget)) return graphics->scene()->items().size();
    if (auto *mdi = qobject_cast<QMdiArea *>(widget)) {
        if (port == "Count") return mdi->subWindowList().size();
        if (auto *active = mdi->activeSubWindow()) return active->windowTitle();
        return QString{};
    }
    if (auto *dock = dockOf(widget)) return dock->isFloating();
    return {};
}

inline void work(QWidget *widget, QWidget &form, const QString &port, const QVariant &data) {
    if (!widget) return;
    if (port == "doLeft") { widget->move(data.toInt(), widget->y()); return; }
    if (port == "doTop") { widget->move(widget->x(), data.toInt()); return; }
    if (port == "doWidth") { widget->resize(data.toInt(), widget->height()); return; }
    if (port == "doHeight") { widget->resize(widget->width(), data.toInt()); return; }
    if (port == "doEnabled") { widget->setEnabled(data.toBool()); return; }
    if (port == "doSetFocus") { widget->setFocus(); return; }
    if (port == "doSendToBack") { widget->lower(); return; }
    if (port == "doBringToFront") { widget->raise(); return; }
    if (port == "doColor") { HiasmColors::applyBackground(widget, data.toString()); return; }
    if (port == "doHint") { widget->setToolTip(data.toString()); return; }
    if (port == "doVisible") {
        if (auto *dock = dockOf(widget)) dock->setVisible(data.toBool());
        else widget->setVisible(data.toBool());
        return;
    }
    if (port == "doCaption") {
        if (auto *dock = dockOf(widget)) dock->setWindowTitle(data.toString());
        else widget->setProperty("text", data.toString());
        return;
    }
    if (port == "doSetContent" || port == "doAddWindow") {
        attach(*widget, form, data.toString());
        return;
    }
    if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
        if (port == "doClick") button->click();
        if (port == "doChecked") button->setChecked(data.toBool());
    } else if (auto *box = qobject_cast<QDialogButtonBox *>(widget)) {
        if (port == "doButtons") box->setStandardButtons(standardButtons(data.toString()));
    } else if (auto *history = qobject_cast<QUndoView *>(widget)) {
        auto *stack = history->stack();
        if (port == "doPush") stack->push(new HistoryCommand(*history, data.toString()));
        if (port == "doUndo") stack->undo();
        if (port == "doRedo") stack->redo();
        if (port == "doClear") stack->clear();
    } else if (auto *view = qobject_cast<QAbstractItemView *>(widget)) {
        if (port == "doItems" || port == "doClear")
            modelItems(*view, port == "doItems" ? data.toString() : QString(), view->property("designerHeaders").toString());
        if (port == "doSelect") view->setCurrentIndex(view->model()->index(data.toInt(), 0, view->rootIndex()));
    } else if (auto *font = qobject_cast<QFontComboBox *>(widget)) {
        if (port == "doFont") font->setCurrentFont(QFont(data.toString()));
    } else if (auto *editor = qobject_cast<QDateTimeEdit *>(widget)) {
        if (port == "doValue") setDateValue(*editor, data.toString());
    } else if (auto *calendar = qobject_cast<QCalendarWidget *>(widget)) {
        if (port == "doValue") {
            const auto date = QDate::fromString(data.toString(), Qt::ISODate);
            if (date.isValid()) calendar->setSelectedDate(date);
        }
    } else if (auto *keys = qobject_cast<QKeySequenceEdit *>(widget)) {
        if (port == "doSequence") keys->setKeySequence(QKeySequence::fromString(data.toString(), QKeySequence::PortableText));
        if (port == "doClear") keys->clear();
    } else if (auto *browser = qobject_cast<QTextBrowser *>(widget)) {
        if (port == "doHtml") browser->setHtml(data.toString());
        if (port == "doText") browser->setPlainText(data.toString());
        if (port == "doSource") browser->setSource(QUrl::fromUserInput(data.toString(), QDir::currentPath(), QUrl::AssumeLocalFile));
        if (port == "doBack") browser->backward();
        if (port == "doForward") browser->forward();
    } else if (auto *graphics = qobject_cast<QGraphicsView *>(widget)) {
        if (port == "doItems") sceneItems(*graphics->scene(), data.toString());
        if (port == "doClear") graphics->scene()->clear();
        if (port == "doAddRect") {
            const auto coordinates = data.toString().split(u';');
            if (coordinates.size() == 4) {
                auto *rect = graphics->scene()->addRect(coordinates.at(0).toDouble(), coordinates.at(1).toDouble(),
                    coordinates.at(2).toDouble(), coordinates.at(3).toDouble(), QPen(graphics->palette().color(QPalette::Text)));
                rect->setFlag(QGraphicsItem::ItemIsSelectable);
            }
        }
    } else if (auto *mdi = qobject_cast<QMdiArea *>(widget)) {
        if (port == "doTile") mdi->tileSubWindows();
        if (port == "doCascade") mdi->cascadeSubWindows();
        if (port == "doClose") mdi->closeActiveSubWindow();
    } else if (auto *dock = dockOf(widget)) {
        if (port == "doFloat") dock->setFloating(data.toBool());
    } else if (auto *lcd = qobject_cast<QLCDNumber *>(widget)) {
        if (port == "doValue") lcd->display(data.toDouble());
        if (port == "doText") lcd->display(data.toString());
#ifdef HIASM_DESIGNER_OPENGL
    } else if (auto *gl = dynamic_cast<OpenGLWidget *>(widget)) {
        if (port == "doClearColor") gl->background = HiasmColors::resolve(data.toString(), gl->palette());
        gl->update();
#endif
    } else if (port == "doValue") {
        widget->setProperty("value", data);
    }
}

inline void observe(QWidget *widget, const QString &port, const Event &call) {
    if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
        if (port == "onClick") QObject::connect(button, &QAbstractButton::clicked, button, call);
        if (port == "onToggle") QObject::connect(button, &QAbstractButton::toggled, button, call);
    } else if (auto *box = qobject_cast<QDialogButtonBox *>(widget)) {
        if (port == "onAccept") QObject::connect(box, &QDialogButtonBox::accepted, box, [call] { call({}); });
        if (port == "onReject") QObject::connect(box, &QDialogButtonBox::rejected, box, [call] { call({}); });
        if (port == "onClick") QObject::connect(box, &QDialogButtonBox::clicked, box,
            [box, call](QAbstractButton *clicked) { call(int(box->standardButton(clicked))); });
    } else if (auto *history = qobject_cast<QUndoView *>(widget)) {
        if (port == "onUndo") history->setProperty("designerUndo", QVariant::fromValue(call));
        if (port == "onRedo") history->setProperty("designerRedo", QVariant::fromValue(call));
        if (port == "onChange") QObject::connect(history->stack(), &QUndoStack::indexChanged, history, call);
    } else if (auto *view = qobject_cast<QAbstractItemView *>(widget)) {
        if (port == "onClick")
            QObject::connect(view, &QAbstractItemView::clicked, view, [call](const QModelIndex &item) { call(item.row()); });
        if (port == "onChange")
            QObject::connect(view->selectionModel(), &QItemSelectionModel::currentChanged, view,
                [call](const QModelIndex &item) { call(item.row()); });
    } else if (auto *font = qobject_cast<QFontComboBox *>(widget)) {
        QObject::connect(font, &QFontComboBox::currentFontChanged, font, [call](const QFont &value) { call(value.family()); });
    } else if (auto *editor = qobject_cast<QDateTimeEdit *>(widget)) {
        QObject::connect(editor, &QDateTimeEdit::dateTimeChanged, editor, [editor, call] { call(dateValue(*editor)); });
    } else if (auto *calendar = qobject_cast<QCalendarWidget *>(widget)) {
        if (port == "onClick") QObject::connect(calendar, &QCalendarWidget::clicked, calendar,
            [call](QDate day) { call(day.toString(Qt::ISODate)); });
        if (port == "onChange") QObject::connect(calendar, &QCalendarWidget::selectionChanged, calendar,
            [calendar, call] { call(calendar->selectedDate().toString(Qt::ISODate)); });
    } else if (auto *keys = qobject_cast<QKeySequenceEdit *>(widget)) {
        if (port == "onChange") QObject::connect(keys, &QKeySequenceEdit::keySequenceChanged, keys,
            [call](const QKeySequence &sequence) { call(sequence.toString(QKeySequence::PortableText)); });
        if (port == "onEditingFinished") QObject::connect(keys, &QKeySequenceEdit::editingFinished, keys,
            [keys, call] { call(keys->keySequence().toString(QKeySequence::PortableText)); });
    } else if (auto *browser = qobject_cast<QTextBrowser *>(widget)) {
        if (port == "onLink") QObject::connect(browser, &QTextBrowser::anchorClicked, browser,
            [call](const QUrl &url) { call(url.toString()); });
        if (port == "onChange") QObject::connect(browser, &QTextBrowser::sourceChanged, browser,
            [call](const QUrl &url) { call(url.toString()); });
    } else if (auto *graphics = qobject_cast<QGraphicsView *>(widget)) {
        QObject::connect(graphics->scene(), &QGraphicsScene::selectionChanged, graphics,
            [graphics, call] { call(graphics->scene()->selectedItems().size()); });
    } else if (auto *mdi = qobject_cast<QMdiArea *>(widget)) {
        QObject::connect(mdi, &QMdiArea::subWindowActivated, mdi,
            [call](QMdiSubWindow *window) { call(window ? window->windowTitle() : QString()); });
    } else if (auto *dock = dockOf(widget)) {
        if (port == "onFloat") QObject::connect(dock, &QDockWidget::topLevelChanged, dock, call);
        if (port == "onVisible") QObject::connect(dock, &QDockWidget::visibilityChanged, dock, call);
    } else if (auto *lcd = qobject_cast<QLCDNumber *>(widget)) {
        QObject::connect(lcd, &QLCDNumber::overflow, lcd, [call] { call({}); });
#ifdef HIASM_DESIGNER_OPENGL
    } else if (auto *gl = dynamic_cast<OpenGLWidget *>(widget)) {
        gl->painted = call;
#endif
    } else if (auto *dial = qobject_cast<QDial *>(widget)) {
        QObject::connect(dial, &QDial::valueChanged, dial, call);
    } else if (auto *spin = qobject_cast<QDoubleSpinBox *>(widget)) {
        QObject::connect(spin, &QDoubleSpinBox::valueChanged, spin, call);
    }
}
}
