#include "main_window.h"
#include "element_config.h"
#include "form_canvas.h"
#include "property_image_editor.h"
#include "scheme_editor.h"

#include <QApplication>
#include <QEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QLineEdit>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QDialog>
#include <QDir>
#include <QInputDialog>
#include <QComboBox>
#include <QColorDialog>
#include <QClipboard>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMimeData>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QTreeWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolTip>
#include <QTextBlock>
#include <QTextLayout>
#include <QTranslator>
#include <QUrl>
#include <QSettings>
#include <algorithm>
#include <cstdio>

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (false)

namespace {
QGraphicsRectItem *element(QGraphicsScene *scene, int index) {
    for (auto *item : scene->items()) {
        auto *rect = qgraphicsitem_cast<QGraphicsRectItem *>(item);
        if (rect && rect->data(0).toInt() == index)
            return rect;
    }
    return nullptr;
}

QGraphicsPathItem *wire(QGraphicsScene *scene) {
    for (auto *item : scene->items()) {
        if (auto *path = qgraphicsitem_cast<QGraphicsPathItem *>(item))
            return path;
    }
    return nullptr;
}

void mouse(QWidget *viewport, QEvent::Type type, const QPoint &position, Qt::MouseButton button,
           Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(type, position, viewport->mapToGlobal(position), button, buttons, modifiers);
    QApplication::sendEvent(viewport, &event);
}

QString pasteAndReadReport(SchemeEditor &editor) {
    QString report;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &editor, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            if (auto *details = dialog->findChild<QPlainTextEdit *>()) report = details->toPlainText();
            else report = dialog->windowTitle();
            dialog->accept();
        }
    });
    timer.start(0);
    editor.pasteSelection();
    return report;
}

int checkCrossPackagePaste();

int checkFixtureCrossPackagePaste() {
    const QTemporaryDir packs;
    CHECK(packs.isValid());
    const QDir root(packs.path());
    const auto writeDefinition = [&](const QString &pack, const QString &name, const QByteArray &points) {
        if (!root.mkpath(pack + "/conf")) return false;
        QFile config(root.filePath(pack + "/conf/" + name + ".ini"));
        return config.open(QIODevice::WriteOnly) && config.write(points) == points.size();
    };
    for (const QString &pack : {QStringLiteral("fasm"), QStringLiteral("delphi")}) {
        CHECK(writeDefinition(pack, "Edit", "[Methods]\nonChange=Changed|2|\n"));
        CHECK(writeDefinition(pack, "FormatStr", pack == "fasm"
            ? "[Methods]\ndoString=Format text|1|\n*doMask=Set mask|1|\n"
            : "[Property]\n+@Mask=Format mask|2|%1 %2\n[Methods]\ndoString=Format text|1|\n"));
        CHECK(writeDefinition(pack, "ComboBox", pack == "fasm"
            ? "[Methods]\ndoAdd=Add an item|1|\n"
            : "[Methods]\ndoAdd=Add an item|1|\n*onSelect=Selected|2|\n"
              "*doSelect=Select an item|1|\n*doEditTextNoEvents=Edit text|1|\n"));
        CHECK(writeDefinition(pack, "EditMulti", "[Type]\nClass=EditMulti\n[Methods]\ndoShow=Show|2|\n"));
    }
    CHECK(writeDefinition("delphi", "MainForm", "[Edit]\nClass=Form\n"));
    CHECK(writeDefinition("delphi", "ChildScrollBox", "[Type]\nClass=MultiElement\nSub=ScrollBox\n"));
    CHECK(writeDefinition("delphi", "Application", "[Methods]\ndoProcessMessages=Process messages|1|\n"));
    CHECK(writeDefinition("Extra_Pack", "Notice", "[Methods]\ndoShow=Show a notice|1|\n"));
    struct PackPath {
        QByteArray previous = qgetenv("HIASM_PACKS_DIR");
        ~PackPath() {
            if (previous.isNull()) qunsetenv("HIASM_PACKS_DIR");
            else qputenv("HIASM_PACKS_DIR", previous);
        }
    } restorePackPath;
    qputenv("HIASM_PACKS_DIR", packs.path().toUtf8());

    SchemeEditor extra(QStringLiteral("Make(Extra_Pack)\n"), {}, {});
    QApplication::clipboard()->setText(QStringLiteral(
        "Make(UninstalledPack)\nAdd(Notice,1,20,20)\n{\n Point(doShow)\n Point(doHide)\n}\n"));
    CHECK(extra.editState().paste && pasteAndReadReport(extra) == "Missing points\nNotice.doHide");
    const auto *notice = element(extra.findChild<QGraphicsView *>("canvas")->scene(), 0);
    CHECK(notice && notice->pen().style() == Qt::SolidLine);

    return checkCrossPackagePaste();
}

int checkCrossPackagePaste() {
    const QString delphiSource = QStringLiteral(
        "Make(delphi)\nAdd(MainForm,9,10,10)\n{\n}\n"
        "Add(Edit,1,44,35)\n{\n link(onChange,2:doSelect,[(65,42)])\n}\n"
        "Add(ComboBox,2,130,48)\n{\n Point(onSelect)\n Point(doEditTextNoEvents)\n link(onSelect,3:doShow,[])\n}\n"
        "Add(ChildScrollBox,3,200,40)\n{\n Caption=\"Original panel\"\n}\nBEGIN_SDK\n"
        "Add(EditMulti,5,0,0)\n{\n}\nAdd(Application,1,20,20)\n{\n}\nEND_SDK\n");
    const QString fasmSource = QStringLiteral("Make(Fasm)\nAdd(Edit,1,10,10)\n{\n}\n");
    SchemeEditor fromDelphi(delphiSource, {}, {});
    SchemeEditor toFasm(fasmSource, {}, {});
    fromDelphi.selectAll();
    CHECK(fromDelphi.editState().copy);
    fromDelphi.copySelection();
    CHECK(!QApplication::clipboard()->text().contains("Add(MainForm"));
    CHECK(toFasm.editState().paste);
    const auto report = pasteAndReadReport(toFasm);
    CHECK(report == "Missing elements\nApplication\nChildScrollBox\n\nMissing points\n"
                    "ComboBox.doEditTextNoEvents\nComboBox.doSelect\nComboBox.onSelect");
    CHECK(toFasm.packName() == "fasm");
    const auto model = readSchemeDiagram(toFasm.source());
    CHECK(!model.errorLine && model.layers.size() == 2);
    const auto &layer = model.layers.first();
    CHECK(layer.elements.size() == 4 && layer.connections.size() == 2);
    CHECK(layer.connections.first().targetId == layer.elements.at(2).id);
    CHECK(layer.connections.first().bends == QList<QPointF>({{79, 56}}));
    CHECK(layer.connections.last().targetId == layer.elements.last().id);
    CHECK(layer.elements.last().value("Caption") == "\"Original panel\"");
    CHECK(model.layers.last().elements.last().name == "Application");

    SchemeEditor reopened(toFasm.source(), {}, {});
    auto *scene = reopened.findChild<QGraphicsView *>("canvas")->scene();
    auto *placeholder = element(scene, 3);
    CHECK(placeholder && placeholder->toolTip().contains("Element unavailable in package fasm."));
    CHECK(placeholder->pen().style() == Qt::DashLine && wire(scene) && wire(scene)->pen().style() == Qt::DashLine);
    placeholder->setSelected(true);
    reopened.editCompositeComponent();
    CHECK(reopened.currentLayerIndex() == 1);
    CHECK(element(scene, 1) && element(scene, 1)->pen().style() == Qt::DashLine);
    toFasm.document()->undo();
    CHECK(toFasm.source() == fasmSource);

    const QString fasmFragment = QStringLiteral("Add(Edit,7,30,30)\n{\n"
        " link(onChange,8:doMask,[])\n}\nAdd(FormatStr,8,90,30)\n{\n Point(doMask)\n}\n");
    SchemeEditor fromFasm(QStringLiteral("Make(Fasm)\n") + fasmFragment, {}, {});
    SchemeEditor toDelphi(QStringLiteral("Make(delphi)\n"), {}, {});
    fromFasm.selectAll();
    CHECK(fromFasm.editState().copy);
    fromFasm.copySelection();
    CHECK(toDelphi.editState().paste);
    CHECK(pasteAndReadReport(toDelphi).isEmpty());
    CHECK(toDelphi.source().contains(" link(onChange,2:doMask,[])"));
    toDelphi.document()->undo();
    QApplication::clipboard()->setText(QString(fasmFragment).remove(" Point(doMask)\n").replace("doMask", "doString"));
    CHECK(toDelphi.editState().paste && pasteAndReadReport(toDelphi).isEmpty());
    CHECK(toDelphi.source().contains(" link(onChange,2:doString,[])"));
    QApplication::clipboard()->clear();
    return 0;
}

int checkNativePackagePaste() {
    struct Transfer {
        QString sourcePackage;
        QString targetPackage;
        QString elementName;
        bool available;
    };
    const Transfer transfers[] = {
        {"cpp", "web", "Button", false},
        {"web", "_base", "Document", false},
        {"_base", "modules", "hcMessage", true},
    };
    for (const auto &transfer : transfers) {
        SchemeEditor source(QStringLiteral("Make(%1)\nAdd(%2,1,20,20)\n{\n}\n")
                                .arg(transfer.sourcePackage, transfer.elementName), {}, {});
        SchemeEditor target(QStringLiteral("Make(%1)\n").arg(transfer.targetPackage), {}, {});
        source.selectAll();
        source.copySelection();
        CHECK(target.editState().paste);
        const auto report = pasteAndReadReport(target);
        CHECK(report == (transfer.available ? QString() : "Missing elements\n" + transfer.elementName));
        CHECK(target.packName() == transfer.targetPackage);
        const auto *pasted = element(target.findChild<QGraphicsView *>("canvas")->scene(), 0);
        CHECK(pasted && pasted->pen().style() == (transfer.available ? Qt::SolidLine : Qt::DashLine));
    }

    const QTemporaryDir temp;
    CHECK(temp.isValid());
    QFile file(temp.filePath("Module.sha"));
    CHECK(file.open(QIODevice::WriteOnly));
    const QByteArray source = "Make(modules)\nAdd(MainForm,1,10,10)\n{\n}\nAdd(Edit,2,70,30)\n"
        "{\n link(onChange,3:doDeclare,[(99,41)])\n link(onEnter,1:doClose,[])\n}\n"
        "Add(MakeProject,3,155,30)\n{\n}\n";
    CHECK(file.write(source) == source.size());
    file.close();
    auto *clipboard = new QMimeData;
    clipboard->setUrls({QUrl::fromLocalFile(file.fileName())});
    QApplication::clipboard()->setMimeData(clipboard);
    const QString cpp = QStringLiteral("Make(cpp)\nAdd(MainForm,7,10,10)\n{\n Caption=\"Original\"\n}\n");
    SchemeEditor target(cpp, {}, {});
    CHECK(target.editState().paste);
    CHECK(pasteAndReadReport(target) == "Missing elements\nMakeProject\n\nSkipped structural elements\nMainForm");
    const auto model = readSchemeDiagram(target.source());
    const auto &layer = model.layers.first();
    CHECK(!model.errorLine && layer.elements.size() == 3 && layer.connections.size() == 1);
    CHECK(layer.elements.first().id == 7 && layer.elements.first().value("Caption") == "\"Original\"");
    CHECK(layer.elements.last().name == "MakeProject" && layer.connections.first().targetId == layer.elements.last().id);
    target.document()->undo();
    CHECK(target.source() == cpp);
    QApplication::clipboard()->clear();
    return 0;
}

int checkPlatformContainer() {
    const QList<QPair<QString, QString>> entries{{"cpp", "Entry"}, {"fasm2", "MainForm"}};
    for (const auto &[pack, entry] : entries) {
        SchemeEditor editor(QStringLiteral("Make(%1)\nAdd(%2,1,20,20)\n{\n}\n").arg(pack, entry), {}, {});
        CHECK(editor.insertElement("Win32FlagContainer"));
        CHECK(editor.canEditCompositeComponent());
        const auto diagram = readSchemeDiagram(editor.source());
        CHECK(!diagram.errorLine && diagram.layers.size() == 2 && diagram.layers.last().elements.size() == 1);
        const auto &container = diagram.layers.first().elements.last();
        const auto ports = schemeElementPorts(editorPackRoot(pack), pack, diagram, container);
        CHECK(ports.size() == 1 && ports.first().name == "doWork1" && ports.first().kind == 1);
        editor.editCompositeComponent();
        CHECK(editor.currentLayerIndex() == 1);
        CHECK(editor.insertElement("DoData"));
        CHECK(readSchemeDiagram(editor.source()).layers.last().elements.last().name == "DoData");
    }
    return 0;
}

int checkRenamedLocalizationElement() {
    const auto fragment = QStringLiteral("Add(QtTranslateText,1,20,20)\n{\n Source=\"Open\"\n}\n");
    const auto source = QStringLiteral("Make(cpp)\n") + fragment;
    SchemeEditor original(source, {}, {});
    const auto *node = element(original.findChild<QGraphicsView *>("canvas")->scene(), 0);
    CHECK(node && node->pen().style() == Qt::SolidLine);
    CHECK(original.source() == source);
    CHECK(readSchemeDiagram("Make(web)\n" + fragment).layers.first().elements.first().name == "QtTranslateText");

    for (const auto &clipboardText : {source, fragment}) {
        SchemeEditor target(QStringLiteral("Make(cpp)\n"), {}, {});
        QApplication::clipboard()->setText(clipboardText);
        CHECK(target.editState().paste && pasteAndReadReport(target).isEmpty());
        CHECK(target.source().contains("Add(TranslateText,") && target.source().contains("Source=\"Open\""));
    }
    QApplication::clipboard()->clear();
    return 0;
}

int checkDiagramSelection() {
    const QString scheme = QStringLiteral(
        "Make(cpp)\nAdd(MainForm,1,24,24)\n{\n}\n"
        "Add(Button,2,110,34)\n{\n}\nAdd(Edit,3,175,65)\n{\n}\n"
        "Add(Label,4,265,65)\n{\n}\n"
        "Add(Button,5,110,145)\n{\n @Group=7\n}\nAdd(Button,6,265,145)\n{\n @Group=7\n}\n");
    SchemeEditor editor(scheme, {}, {});
    editor.resize(620, 320);
    editor.show();
    QApplication::processEvents();
    auto *canvas = editor.findChild<QGraphicsView *>("canvas");
    CHECK(canvas);
    auto *viewport = canvas->viewport();
    auto *scene = canvas->scene();
    const auto click = [&](const QPoint &at, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        mouse(viewport, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, modifiers);
        mouse(viewport, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, modifiers);
    };
    const auto drag = [&](const QPoint &from, const QPoint &to) {
        mouse(viewport, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        mouse(viewport, QEvent::MouseMove, (from + to) / 2, Qt::NoButton, Qt::LeftButton);
        mouse(viewport, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
        mouse(viewport, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
    };
    const auto center = [&](int index) { return canvas->mapFromScene(element(scene, index)->sceneBoundingRect().center()); };
    const auto selected = [&](std::initializer_list<int> indices) {
        for (const int index : indices)
            if (!element(scene, index)->isSelected()) return false;
        return scene->selectedItems().size() == qsizetype(indices.size());
    };

    drag(canvas->mapFromScene(QPointF(190, 104)), canvas->mapFromScene(QPointF(100, 27)));
    CHECK(selected({1, 2}) && editor.editState().group);
    click(center(3), Qt::ControlModifier);
    CHECK(selected({1, 2, 3}));
    click(center(3), Qt::ControlModifier);
    CHECK(selected({1, 2}) && editor.source() == scheme && !editor.document()->isModified());
    const auto from = center(1);
    drag(from, from + QPoint(16, 13));
    CHECK(element(scene, 1)->pos() == QPointF(126, 47) && element(scene, 2)->pos() == QPointF(191, 78));
    CHECK(element(scene, 3)->pos() == QPointF(265, 65));
    editor.document()->undo();
    CHECK(editor.source() == scheme);

    drag(canvas->mapFromScene(QPointF(100, 132)), canvas->mapFromScene(QPointF(152, 181)));
    CHECK(selected({4, 5}));
    click(center(4), Qt::ControlModifier);
    CHECK(selected({}));
    click(center(1));
    CHECK(selected({1}));
    click(canvas->mapFromScene(QPointF(230, 135)));
    CHECK(selected({}) && editor.source() == scheme);
    auto settings = studioSettings();
    settings.setValue("editor/copyOnCtrlDrag", true);
    editor.updateStudioPreferences();
    click(center(1));
    click(center(2), Qt::ControlModifier);
    CHECK(selected({1, 2}));
    const auto copyFrom = center(1), copyTo = copyFrom + QPoint(34, 24);
    mouse(viewport, QEvent::MouseButtonPress, copyFrom, Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    mouse(viewport, QEvent::MouseMove, copyTo, Qt::NoButton, Qt::LeftButton, Qt::ControlModifier);
    mouse(viewport, QEvent::MouseButtonRelease, copyTo, Qt::LeftButton, Qt::NoButton, Qt::ControlModifier);
    CHECK(selected({6, 7}));
    CHECK(element(scene, 1)->pos() == QPointF(110, 34) && element(scene, 6)->pos() == QPointF(144, 58));
    CHECK(element(scene, 2)->pos() == QPointF(175, 65) && element(scene, 7)->pos() == QPointF(209, 89));
    editor.document()->undo();
    CHECK(editor.source() == scheme);
    settings.remove("editor/copyOnCtrlDrag");
    return 0;
}

int checkCloseWireRouting() {
    SchemeEditor editor(QStringLiteral(
        "Make(cpp)\nAdd(MainForm,1,112,36)\n{\n}\nAdd(Edit,2,40,30)\n{\n}\n"
        "Add(Label,3,226,79)\n{\n}\nAdd(Edit,4,220,30)\n{\n}\n"), {}, {});
    editor.resize(620, 320);
    editor.show();
    QApplication::processEvents();
    auto *canvas = editor.findChild<QGraphicsView *>("canvas");
    CHECK(canvas);
    auto *scene = canvas->scene();
    const auto compact = [](const QGraphicsPathItem *item) {
        const auto path = item->path();
        return path.elementCount() > 1 &&
               path.boundingRect() == QRectF(path.pointAtPercent(0), path.currentPosition()).normalized();
    };

    CHECK(editor.connectPorts(2, "onChange", 1, "doCaption"));
    CHECK(wire(scene) && compact(wire(scene)));
    const auto from = canvas->mapFromScene(element(scene, 1)->sceneBoundingRect().center());
    const auto to = from + QPoint(20, 0);
    auto *viewport = canvas->viewport();
    mouse(viewport, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    mouse(viewport, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    mouse(viewport, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    CHECK(element(scene, 1)->pos() == QPointF(60, 30) && compact(wire(scene)));

    CHECK(editor.connectPorts(3, "Text", 4, "Text"));
    int checked = 0;
    for (auto *item : scene->items()) {
        if (auto *path = qgraphicsitem_cast<QGraphicsPathItem *>(item)) {
            CHECK(compact(path));
            ++checked;
        }
    }
    CHECK(checked == 2);
    return 0;
}

int checkWireRouteEditing() {
    const QString scheme = QStringLiteral(
        "Make(cpp)\nAdd(MainForm,1,55,142)\n{\n}\nAdd(Edit,2,235,40)\n{\n"
        "  link(onChange,1:doCaption,[])\n}\n");
    SchemeEditor editor(scheme, {}, {});
    editor.resize(620, 340);
    editor.show();
    QApplication::processEvents();
    auto *canvas = editor.findChild<QGraphicsView *>("canvas");
    CHECK(canvas && wire(canvas->scene()));
    auto *viewport = canvas->viewport();
    const auto route = [&] {
        QList<QPointF> vertices;
        const auto path = wire(canvas->scene())->path();
        for (int i = 0; i < path.elementCount(); ++i) vertices.append(path.elementAt(i));
        return vertices;
    };
    const auto press = [&](QPoint at) {
        mouse(viewport, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
    };
    const auto move = [&](QPoint to) {
        mouse(viewport, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    };
    const auto release = [&](QPoint at) {
        mouse(viewport, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    };

    const auto original = route();
    CHECK(original.size() == 6);
    const auto corner = canvas->mapFromScene(original.at(2));
    press(corner);
    release(corner);
    CHECK(editor.source() == scheme && !editor.document()->isUndoAvailable());

    press(corner);
    const auto cornerDest = corner + QPoint(13, -17);
    move(cornerDest);
    const auto moved = route();
    const auto delta = canvas->mapToScene(cornerDest) - canvas->mapToScene(corner);
    const auto movedCorner = original.at(2) + delta;
    CHECK(editor.source() == scheme && moved.size() == original.size());
    CHECK(moved.at(2) == movedCorner && moved.at(1) == QPointF(movedCorner.x(), original.at(1).y()));
    CHECK(moved.at(3) == QPointF(original.at(3).x(), movedCorner.y()) && moved.at(4) == original.at(4));
    CHECK(moved.first() == original.first() && moved.last() == original.last());
    release(cornerDest);
    const auto movedSource = editor.source();
    CHECK(movedSource.contains("  link(onChange,1:doCaption,[") && movedSource != scheme && route() == moved);
    CHECK(readSchemeDiagram(movedSource).layers.first().connections.first().bends == moved.sliced(1, 4));
    editor.document()->undo();
    CHECK(editor.source() == scheme && route() == original);
    editor.document()->redo();
    CHECK(editor.source() == movedSource && route() == moved);

    const auto segment = canvas->mapFromScene((moved.at(2) + moved.at(3)) / 2) + QPoint(0, 3);
    const auto segmentDest = segment + QPoint(0, 27);
    press(segment);
    move(segmentDest);
    const auto inserted = route();
    auto expected = moved;
    expected.insert(3, QPointF(canvas->mapToScene(segment).x(), movedCorner.y() + 27));
    CHECK(inserted == expected && editor.source() == movedSource);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(viewport, &escape);
    release(segmentDest);
    CHECK(editor.source() == movedSource && route() == moved);

    press(segment);
    move(segmentDest);
    release(segmentDest);
    CHECK(route() == inserted);
    CHECK(readSchemeDiagram(editor.source()).layers.first().connections.first().bends == inserted.sliced(1, 5));
    editor.document()->undo();
    CHECK(editor.source() == movedSource && route() == moved);
    return 0;
}

int checkEditorMenu(HiasmQtMainWindow &window, const QTemporaryDir &folder) {
    const auto scheme = QStringLiteral(
        "Make(cpp)\nAdd(MainForm,1,24,24)\n{\n}\n"
        "Add(Button,2,98,65)\n{\n Caption=\"First button\"\n}\n"
        "Add(Button,3,204,132)\n{\n Caption=\"Second button\"\n AddHint(52,0,120,16,Caption)\n}\n"
        "Add(Edit,4,55,165)\n{\n @Freeze=1\n}\n");
    QFile file(folder.filePath("editor-menu.sha"));
    CHECK(file.open(QIODevice::WriteOnly) && file.write(scheme.toUtf8()) > 0);
    file.close();
    CHECK(window.openScheme(file.fileName()));
    auto *editor = qobject_cast<SchemeEditor *>(window.findChild<QTabWidget *>("tabs")->currentWidget());
    auto *menu = window.findChild<QMenu *>("editorMenu");
    CHECK(editor && menu && window.menuBar()->actions().at(2) == menu->menuAction());
    QStringList items;
    for (auto *action : menu->actions()) {
        if (action->isSeparator()) continue;
        items.append(action->menu() ? action->menu()->objectName() : action->objectName());
    }
    CHECK(items == QStringList({"actionZoomIn", "actionZoomOut", "actionSlideDown", "actionSlideRight",
        "actionSlideDiagonal", "actionFind", "actionFindNext", "alignMenu", "actionSelectAll", "actionAddLinkHint",
        "actionShowLinkHints", "actionRemoveLinkHint"}));
    const auto action = [&](const char *name) { return window.findChild<QAction *>(QString::fromLatin1(name)); };
    auto *canvas = editor->findChild<QGraphicsView *>("canvas");
    auto *scene = canvas->scene();
    auto *viewport = canvas->viewport();
    auto *zoom = editor->findChild<QSlider *>("zoomSlider");
    QApplication::processEvents();
    CHECK(!action("actionZoomIn")->icon().isNull() && !action("actionFindNext")->isEnabled());
    action("actionZoomIn")->trigger();
    CHECK(zoom->value() == 120);
    action("actionZoomOut")->trigger();
    CHECK(zoom->value() == 100);

    const auto answer = [&](const QString &text) {
        QTimer::singleShot(0, &window, [text] {
            if (auto *input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                input->setTextValue(text);
                input->accept();
            }
        });
    };
    answer("Button");
    action("actionFind")->trigger();
    CHECK(element(scene, 1)->isSelected() && action("actionFindNext")->isEnabled());
    action("actionFindNext")->trigger();
    CHECK(element(scene, 2)->isSelected() && !element(scene, 1)->isSelected());
    auto *views = editor->findChild<QTabWidget *>("editorViews");
    views->setCurrentIndex(1);
    CHECK(!action("actionZoomIn")->isEnabled());
    answer("Second button");
    action("actionFind")->trigger();
    auto *source = editor->findChild<QPlainTextEdit *>("sourceEditor");
    CHECK(source->textCursor().selectedText() == "Second button");
    action("actionSelectAll")->trigger();
    CHECK(source->textCursor().selectionEnd() == source->toPlainText().size());
    views->setCurrentIndex(0);
    action("actionSelectAll")->trigger();
    CHECK(scene->selectedItems().size() == 4);
    auto *align = menu->findChild<QMenu *>("alignMenu");
    CHECK(align && align->isEnabled() && align->actions().size() == 6);
    align->actions().first()->trigger();
    CHECK(element(scene, 1)->x() == 24 && element(scene, 2)->x() == 24 && element(scene, 3)->x() == 55);
    editor->document()->undo();
    CHECK(editor->source() == scheme);

    const auto slide = [&](const char *name, QPoint guide, QPoint delta) {
        action(name)->trigger();
        const auto from = canvas->mapFromScene(guide);
        const auto to = canvas->mapFromScene(guide + delta);
        mouse(viewport, QEvent::MouseMove, from, Qt::NoButton, Qt::NoButton);
        mouse(viewport, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        mouse(viewport, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
        mouse(viewport, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    };
    slide("actionSlideDown", {80, 105}, {0, 18});
    CHECK(element(scene, 1)->pos() == QPointF(98, 65) && element(scene, 2)->pos() == QPointF(204, 150));
    CHECK(element(scene, 3)->pos() == QPointF(55, 165));
    editor->document()->undo();
    slide("actionSlideRight", {150, 96}, {17, 0});
    CHECK(element(scene, 1)->pos() == QPointF(98, 65) && element(scene, 2)->pos() == QPointF(221, 132));
    editor->document()->undo();
    slide("actionSlideDiagonal", {150, 52}, {10, 12});
    CHECK(element(scene, 1)->pos() == QPointF(108, 77) && element(scene, 2)->pos() == QPointF(214, 144));
    editor->document()->undo();
    CHECK(editor->source() == scheme);

    const auto label = [&](const QString &text) -> QGraphicsTextItem * {
        for (auto *item : scene->items())
            if (auto *note = qgraphicsitem_cast<QGraphicsTextItem *>(item); note && note->toPlainText() == text) return note;
        return nullptr;
    };
    CHECK(label("Second button") && action("actionShowLinkHints")->isChecked());
    action("actionShowLinkHints")->trigger();
    CHECK(!label("Second button") && !action("actionRemoveLinkHint")->isEnabled() && editor->source() == scheme);
    action("actionShowLinkHints")->trigger();
    CHECK(label("Second button"));
    action("actionAddLinkHint")->trigger();
    answer("Caption");
    const auto press = [&](QGraphicsItem *item) {
        const auto point = canvas->mapFromScene(item->sceneBoundingRect().center());
        mouse(viewport, QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton);
        mouse(viewport, QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton);
    };
    press(element(scene, 1));
    CHECK(label("First button") && editor->source().contains("AddHint(44,0,160,18,Caption)"));
    action("actionRemoveLinkHint")->trigger();
    press(label("First button"));
    CHECK(!label("First button") && label("Second button") && editor->source() == scheme);
    editor->document()->undo();
    CHECK(label("First button"));
    return 0;
}

int checkArrayEditor(HiasmQtMainWindow &window, const QTemporaryDir &folder) {
    const auto parsed = decodeSchemeArray(QStringLiteral("['title,=x'=#5:a,b]\U0001F600|,'other'=[Sans,9,0,0,1]]"));
    CHECK(parsed && parsed->size() == 2 && parsed->first().name == "title,=x");
    CHECK(parsed->first().value == QStringLiteral("#5:a,b]\U0001F600|") && parsed->last().value == "[Sans,9,0,0,1]");
    CHECK(!decodeSchemeArray(QStringLiteral("['bad'=#50:x|]")));
    CHECK(!decodeSchemeArray(QStringLiteral("['bad'=x,]")));

    QImage image(12, 8, QImage::Format_RGB32);
    image.fill(Qt::red);
    const auto bitmap = encodePropertyImage(image, 11);
    CHECK(bitmap && bitmap->startsWith("[ZIP"));
    QApplication::clipboard()->setImage(image);
    const auto fileName = folder.filePath("arrays.sha");
    const auto exportName = folder.filePath("toolbar.arr");
    QFile scheme(fileName);
    const auto fixture = QStringLiteral(
        "Make(cpp)\nAdd(MainForm,1,30,30)\n{\n}\n"
        "Add(ToolBar,2,120,60)\n{\n Buttons=['First'=%1,'Second'=[]]\n}\n"
        "Add(IndexManager,3,185,60)\n{\n}\n").arg(*bitmap);
    CHECK(scheme.open(QIODevice::WriteOnly) && scheme.write(fixture.toUtf8()) > 0);
    scheme.close();
    CHECK(window.openScheme(fileName));
    auto *editor = qobject_cast<SchemeEditor *>(window.findChild<QTabWidget *>("tabs")->currentWidget());
    CHECK(editor);
    auto *canvas = editor->findChild<QGraphicsView *>("canvas");
    auto *properties = window.findChild<QTreeWidget *>("properties");
    element(canvas->scene(), 1)->setSelected(true);
    const auto buttonFor = [&](const QString &property) -> QToolButton * {
        const auto rows = properties->findItems(property, Qt::MatchExactly | Qt::MatchRecursive);
        if (rows.size() != 1) return nullptr;
        const auto *cell = properties->itemWidget(rows.first(), 1);
        return cell ? cell->findChild<QToolButton *>("editArrayProperty") : nullptr;
    };
    auto *button = buttonFor("Buttons");
    CHECK(button);
    bool edited = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("arrayEditor");
        if (!dialog) return;
        auto *rows = dialog->findChild<QTableWidget *>("arrayItems");
        auto *preview = dialog->findChild<QWidget *>("arrayImagePreview");
        auto *center = dialog->findChild<QRadioButton *>("arrayCenterImage");
        const auto picture = preview ? preview->grab().toImage() : QImage();
        if (!rows || !preview || !center || rows->rowCount() != 2 ||
            picture.isNull() || picture.pixelColor(picture.rect().center()) != QColor(Qt::red)) {
            dialog->reject();
            return;
        }
        center->click();
        rows->setCurrentCell(1, 1);
        QTimer::singleShot(0, dialog, [dialog] {
            if (auto *pictureEditor = dialog->findChild<QDialog *>("pictureEditor")) {
                pictureEditor->findChild<QToolButton *>("imagePaste")->click();
                pictureEditor->accept();
            }
        });
        rows->cellDoubleClicked(1, 1);
        const auto unscaled = preview->grab().toImage();
        const bool bitmapEdited = unscaled.pixelColor(unscaled.rect().center()) == QColor(Qt::red);
        dialog->findChild<QPushButton *>("arrayAdd")->click();
        auto *name = dialog->findChild<QLineEdit *>("arrayItemName");
        name->setText("New");
        name->textEdited(name->text());
        dialog->findChild<QPushButton *>("arrayMoveUp")->click();
        QTimer::singleShot(0, dialog, [dialog, &exportName] {
            if (auto *file = dialog->findChild<QFileDialog *>()) {
                file->selectFile(exportName);
                QMetaObject::invokeMethod(file, "accept");
            }
        });
        dialog->findChild<QPushButton *>("arrayExport")->click();
        dialog->findChild<QPushButton *>("arrayDelete")->click();
        QTimer::singleShot(0, dialog, [dialog, &exportName] {
            if (auto *file = dialog->findChild<QFileDialog *>()) {
                file->selectFile(exportName);
                QMetaObject::invokeMethod(file, "accept");
            }
        });
        dialog->findChild<QPushButton *>("arrayImport")->click();
        edited = bitmapEdited && rows->rowCount() == 5 && rows->item(3, 0)->text() == "New";
        dialog->accept();
    });
    button->click();
    QFile exported(exportName);
    CHECK(edited && exported.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(exported.readAll()).trimmed() == QStringLiteral("['First'=%1,'New'=[],'Second'=%1]").arg(*bitmap));
    CHECK(editor->source().contains(QStringLiteral("Buttons=['First'=%1,'Second'=%1,'First'=%1,'New'=[],'Second'=%1]").arg(*bitmap)));
    editor->document()->undo();
    CHECK(editor->source() == fixture);

    auto *toolbar = element(canvas->scene(), 1);
    CHECK(toolbar);
    bool primaryOpened = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("arrayEditor")) {
            dialog->findChild<QPushButton *>("arrayClear")->click();
            primaryOpened = dialog->findChild<QTableWidget *>("arrayItems")->rowCount() == 0;
            dialog->reject();
        }
    });
    mouse(canvas->viewport(), QEvent::MouseButtonDblClick, canvas->mapFromScene(toolbar->sceneBoundingRect().center()),
          Qt::LeftButton, Qt::LeftButton);
    CHECK(primaryOpened && editor->source() == fixture);

    editor->setFormView(true);
    auto *designer = editor->findChild<QWidget *>("formDesigner");
    auto *toolbarPreview = designer->findChild<QWidget *>("control_2");
    CHECK(toolbarPreview);
    bool openedFromForm = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("arrayEditor")) {
            openedFromForm = true;
            dialog->reject();
        }
    });
    mouse(designer, QEvent::MouseButtonDblClick, toolbarPreview->mapTo(designer, toolbarPreview->rect().center()),
          Qt::LeftButton, Qt::LeftButton);
    CHECK(openedFromForm && editor->source() == fixture);
    editor->setFormView(false);

    canvas->scene()->clearSelection();
    element(canvas->scene(), 2)->setSelected(true);
    button = buttonFor("Index");
    CHECK(button);
    bool scalarEdited = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("arrayEditor")) {
            auto *rows = dialog->findChild<QTableWidget *>("arrayItems");
            const bool initiallyEmpty = rows->rowCount() == 0;
            dialog->findChild<QPushButton *>("arrayAdd")->click();
            QTimer::singleShot(0, dialog, [dialog] {
                if (auto *value = dialog->findChild<QInputDialog *>()) {
                    value->setTextValue("17");
                    value->accept();
                }
            });
            rows->cellDoubleClicked(0, 1);
            scalarEdited = initiallyEmpty && rows->rowCount() == 1 && rows->item(0, 1)->text() == "17";
            dialog->accept();
        }
    });
    button->click();
    CHECK(scalarEdited && editor->source().contains("=17]\n"));
    editor->document()->undo();
    CHECK(editor->source() == fixture);
    return 0;
}
}

int main(int argc, char **argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const auto legacyPaste = argc == 3 && app.arguments().at(1) == "--legacy-paste";
    CHECK(argc == 2 || argc == 4 || legacyPaste);
    QTemporaryDir settings;
    CHECK(settings.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    if (legacyPaste) {
        qputenv("HIASM4_ROOTS", app.arguments().at(2).toUtf8());
        qputenv("HIASM_FASM_LEGACY", "1");
        CHECK(!editorPackRoot("fasm").isEmpty() && !editorPackRoot("delphi").isEmpty());
        return checkCrossPackagePaste();
    }
    if (checkDiagramSelection() || checkCloseWireRouting() || checkWireRouteEditing() ||
        checkFixtureCrossPackagePaste() || checkNativePackagePaste() || checkPlatformContainer() ||
        checkRenamedLocalizationElement()) return 1;
    {
        const auto script = QStringList{
            "Function CmdEvent(Command)", "If Command = \"build\" Then",
            "Dim value as Real", "value = Real(SDK.GetProp(1, \"Caption\"))",
            "SDK.SetProp(1, \"Caption\", Str(value + 0.001))", "End If", "End"
        };
        const QString scheme = QStringLiteral("Make(_base)\nAdd(hcTplForm,1,0,0)\n{\n Caption=\"1\"\n}\n"
            "Add(ScriptEvents,2,70,0)\n{\n Script=%1\n}\n").arg(encodeSchemeLines(script));
        SchemeEditor editor(scheme, {}, {});
        CHECK(editor.runEditorScripts("CmdEvent", "build"));
        CHECK(editor.source().contains("Caption=\"1.001\""));
        editor.document()->undo();
        CHECK(editor.source() == scheme);

        auto broken = script;
        broken.insert(5, "invalidCall()");
        auto invalid = scheme;
        invalid.replace(encodeSchemeLines(script), encodeSchemeLines(broken));
        SchemeEditor brokenEditor(invalid, {}, {});
        CHECK(!brokenEditor.runEditorScripts("CmdEvent", "build"));
        CHECK(brokenEditor.source() == invalid);
    }
    {
        const QString scheme = QStringLiteral(
            "Make(_base)\nAdd(hcTplForm,1,0,0)\n{\n link(onCreate,20:In,[])\n}\n"
            "Add(LineBreak,2,110,50)\n{\n Primary=[20,-40,0]\n link(Out,3:doPrint,[])\n}\n"
            "Add(hcConsole,3,200,50)\n{\n}\nAdd(InfoTip,4,0,100)\n{\n Info=#4:Core|\n Width=220\n}\n");
        SchemeEditor editor(scheme, {}, {});
        const auto *canvas = editor.findChild<QGraphicsView *>("canvas");
        CHECK(canvas && wire(canvas->scene()));
        CHECK(element(canvas->scene(), 3)->rect().width() == 220);
        int wires = 0;
        for (auto *item : canvas->scene()->items())
            if (qgraphicsitem_cast<QGraphicsPathItem *>(item)) ++wires;
        CHECK(wires == 2);
        element(canvas->scene(), 1)->setSelected(true);
        CHECK(editor.editState().clearLinks);
        editor.deleteSelection();
        CHECK(!editor.source().contains("20:In") && !wire(canvas->scene()));
        editor.document()->undo();
        CHECK(editor.source() == scheme && wire(canvas->scene()));
    }
    QTranslator translator;
    if (argc == 4 && translator.load(app.applicationDirPath() + "/src/qt/hiasm_ru.qm"))
        app.installTranslator(&translator);
    HiasmQtMainWindow window;
    window.show();
    auto *tabs = window.findChild<QTabWidget *>("tabs");
    auto *properties = window.findChild<QTreeWidget *>("properties");
    CHECK(tabs && properties && !properties->alternatingRowColors());

    CHECK(window.openScheme(app.arguments().at(1)));
    auto *exampleCanvas = tabs->currentWidget()->findChild<QGraphicsView *>("canvas");
    CHECK(exampleCanvas && element(exampleCanvas->scene(), 2) && wire(exampleCanvas->scene()));

    const QString scheme = QStringLiteral(
        "Make(cpp)\n* Схема\nAdd(MainForm,1,24,30)\n{\n"
        " Caption=Привет\u00a0мир {=)}\n link(onCreate,2:doWork,[(150,36)(150,105)])\n}\n"
        "Add(MultiElement,2, 196 , 100)\n{\n}\nBEGIN_SDK\n"
        "  Add(EditMulti,3,-12,8)\n  {\n  }\nEND_SDK\n");
    QTemporaryDir folder;
    CHECK(folder.isValid());
    const auto fileName = folder.filePath("editor.sha");
    QFile file(fileName);
    const QByteArray original = QByteArray("\xef\xbb\xbf") + scheme.toUtf8().replace("\n", "\r\n");
    CHECK(file.open(QIODevice::WriteOnly) && file.write(original) == original.size());
    file.close();
    CHECK(window.openScheme(fileName));
    auto *editor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    CHECK(editor && editor->source() == scheme);
    auto *canvas = editor->findChild<QGraphicsView *>("canvas");
    auto *views = editor->findChild<QTabWidget *>("editorViews");
    const auto root = [editor] { return editor->findChild<QToolButton *>("schemeLevel0"); };
    auto *source = editor->findChild<QPlainTextEdit *>("sourceEditor");
    auto *error = editor->findChild<QLabel *>("diagramError");
    CHECK(canvas && views && !root() && source && error);
    app.processEvents();
    auto *scene = canvas->scene();
    auto *form = element(scene, 0);
    CHECK(form && element(scene, 1) && !element(scene, 2) && wire(scene));
    const auto originalWire = wire(scene)->path();
    CHECK(originalWire.elementCount() == 4 && originalWire.elementAt(1).x == 150);
    QGraphicsItem *occupied = nullptr;
    for (auto *child : form->childItems())
        if (child->data(2).toString() == "onCreate") occupied = child;
    CHECK(occupied);
    const auto contact = canvas->mapFromScene(occupied->scenePos());
    const auto blankPoint = canvas->mapFromScene(QPointF(140, 145));
    CHECK(!canvas->itemAt(blankPoint));
    mouse(canvas->viewport(), QEvent::MouseButtonPress, contact, Qt::LeftButton, Qt::LeftButton);
    mouse(canvas->viewport(), QEvent::MouseMove, blankPoint, Qt::NoButton, Qt::LeftButton);
    mouse(canvas->viewport(), QEvent::MouseButtonRelease, blankPoint, Qt::LeftButton, Qt::NoButton);
    CHECK(!wire(scene) && !editor->source().contains("link("));
    editor->document()->undo();
    CHECK(editor->source() == scheme && wire(scene) && wire(scene)->path() == originalWire);
    form = element(scene, 0);

    const auto from = canvas->mapFromScene(form->sceneBoundingRect().center());
    const QPoint delta(42, 51);
    mouse(canvas->viewport(), QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    mouse(canvas->viewport(), QEvent::MouseMove, from + delta, Qt::NoButton, Qt::LeftButton);
    mouse(canvas->viewport(), QEvent::MouseButtonRelease, from + delta, Qt::LeftButton, Qt::NoButton);
    app.processEvents();
    QString moved = scheme;
    moved.replace("Add(MainForm,1,24,30)", "Add(MainForm,1,66,81)");
    CHECK(editor->source() == moved && editor->document()->isModified());
    CHECK(element(scene, 0)->pos() == QPointF(66, 81));
    CHECK(wire(scene)->path() != originalWire && wire(scene)->path().elementAt(1).x == 150);
    const auto captions = properties->findItems("Caption", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(captions.size() == 1);
    auto *caption = qobject_cast<QLineEdit *>(properties->itemWidget(captions.first(), 1));
    CHECK(caption);
    caption->setText(QStringLiteral("Новая подпись"));
    caption->setModified(true);
    caption->editingFinished();
    app.processEvents();
    CHECK(editor->source().contains(QStringLiteral(" Caption=\"Новая подпись\"\n link(")));
    editor->document()->undo();
    CHECK(editor->source() == moved);

    const auto modal = properties->findItems("Modal", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(modal.size() == 1);
    auto *modalEdit = qobject_cast<QComboBox *>(properties->itemWidget(modal.first(), 1));
    CHECK(modalEdit && modalEdit->currentText() == "False" && modalEdit->itemText(0) == "True");
    modalEdit->setCurrentIndex(0);
    modalEdit->activated(0);
    app.processEvents();
    CHECK(editor->source().contains(" Modal=0\n"));
    editor->document()->undo();
    const auto borders = properties->findItems("BorderStyle", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(borders.size() == 1);
    auto *borderEdit = qobject_cast<QComboBox *>(properties->itemWidget(borders.first(), 1));
    CHECK(borderEdit && borderEdit->currentIndex() == 2);
    borderEdit->setCurrentIndex(0);
    borderEdit->activated(0);
    app.processEvents();
    CHECK(editor->source().contains(" BorderStyle=0\n"));
    editor->document()->undo();
    CHECK(editor->source() == moved);

    editor->document()->undo();
    CHECK(editor->source() == scheme && element(scene, 0)->pos() == QPointF(24, 30));
    editor->document()->redo();
    CHECK(editor->source() == moved && element(scene, 0)->pos() == QPointF(66, 81));
    CHECK(window.saveCurrent());
    CHECK(file.open(QIODevice::ReadOnly));
    CHECK(file.readAll() == QByteArray("\xef\xbb\xbf") + moved.toUtf8().replace("\n", "\r\n"));
    file.close();

    const auto nested = canvas->mapFromScene(element(scene, 1)->sceneBoundingRect().center());
    mouse(canvas->viewport(), QEvent::MouseButtonDblClick, nested, Qt::LeftButton, Qt::LeftButton);
    app.processEvents();
    CHECK(root() && root()->isVisible() && element(scene, 0)->pos() == QPointF(-12, 8));
    CHECK(!element(scene, 1) && !wire(scene));
    auto *palette = window.findChild<QScrollArea *>("palette");
    CHECK(palette);
    QListWidgetItem *button = nullptr;
    for (auto *group : palette->findChildren<QListWidget *>()) {
        const auto matches = group->findItems("Button", Qt::MatchExactly);
        if (!matches.isEmpty()) button = matches.first();
    }
    CHECK(button && !button->icon().isNull());
    button->listWidget()->itemDoubleClicked(button);
    CHECK(element(scene, 1) && editor->source().contains("Add(Button,4,"));
    CHECK(editor->changeSelectedProperty(4, "37"));
    editor->document()->undo();
    CHECK(editor->source().indexOf("Add(Button,4,") < editor->source().indexOf("END_SDK"));
    editor->document()->undo();
    CHECK(editor->source() == moved && !element(scene, 1));

    auto *viewport = canvas->viewport();
    auto *zoom = editor->findChild<QSlider *>("zoomSlider");
    CHECK(zoom);
    zoom->setValue(145);
    app.processEvents();
    const QPoint destination(160, 105);
    const auto expectedPosition = canvas->mapToScene(destination).toPoint();
    button->listWidget()->itemClicked(button);
    mouse(viewport, QEvent::MouseMove, destination, Qt::NoButton, Qt::NoButton);
    CHECK(editor->source() == moved && !viewport->cursor().pixmap().isNull() &&
          viewport->cursor().hotSpot() == QPoint(3, 3));
    mouse(viewport, QEvent::MouseButtonPress, destination, Qt::LeftButton, Qt::LeftButton);
    mouse(viewport, QEvent::MouseButtonRelease, destination, Qt::LeftButton, Qt::NoButton);
    CHECK(element(scene, 1) && element(scene, 1)->pos() == expectedPosition && viewport->cursor().pixmap().isNull());
    editor->document()->undo();
    CHECK(editor->source() == moved && !element(scene, 1));
    button->listWidget()->itemClicked(button);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(canvas, &escape);
    CHECK(viewport->cursor().pixmap().isNull() && editor->source() == moved);
    zoom->setValue(100);
    root()->click();
    CHECK(!root() && element(scene, 1) && wire(scene));

    CHECK(editor->connectPorts(1, "onClose", 1, "doClose"));
    CHECK(!editor->connectPorts(1, "onClose", 1, "doClose"));
    CHECK(editor->source().contains("link(onClose,1:doClose,[])"));
    editor->document()->undo();
    element(scene,1)->setSelected(true);
    editor->deleteSelection();
    CHECK(!editor->source().contains("BEGIN_SDK") && !editor->source().contains("link("));
    editor->document()->undo();
    CHECK(editor->source() == moved);

    views->setCurrentIndex(1);
    source->setPlainText("Make(cpp)\nAdd(Bad,7,10)\n{\n}\n");
    views->setCurrentIndex(0);
    CHECK(!error->isHidden() && !element(scene, 0));
    views->setCurrentIndex(1);
    source->setPlainText(moved);
    source->document()->setModified(true);
    views->setCurrentIndex(0);
    CHECK(error->isHidden() && element(scene, 0) && wire(scene));

    // The document still needs confirmation when closing a background tab or the main window.
    const int editorIndex = tabs->indexOf(editor);
    tabs->setCurrentIndex(0);
    bool asked = false;
    auto cancel = [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            asked = box->text().contains("editor.sha");
            box->button(QMessageBox::Cancel)->click();
        }
    };
    QTimer::singleShot(0, &window, cancel);
    tabs->tabCloseRequested(editorIndex);
    CHECK(asked && tabs->indexOf(editor) == editorIndex);
    asked = false;
    QTimer::singleShot(0, &window, cancel);
    CHECK(!window.close() && asked);

    // Reproduce the ChildPanel workflow using the same palette and mouse gestures as the IDE.
    HiasmQtMainWindow nestedWindow;
    nestedWindow.findChild<QAction *>("theme_dark")->trigger();
    nestedWindow.resize(1440, 900);
    nestedWindow.show();
    app.processEvents();
    auto *childEditor = qobject_cast<SchemeEditor *>(nestedWindow.findChild<QTabWidget *>("tabs")->currentWidget());
    auto *view = childEditor->findChild<QGraphicsView *>("canvas");
    auto *childScene = view->scene();
    auto addFromPalette = [&](const QString &name) {
        const auto groups = nestedWindow.findChild<QScrollArea *>("palette")->findChildren<QListWidget *>();
        for (auto *group : groups) {
            const auto items = group->findItems(name, Qt::MatchExactly);
            if (!items.isEmpty()) { group->itemDoubleClicked(items.first()); return true; }
        }
        return false;
    };
    auto drag = [&](QPointF start, QPointF end) {
        const auto a = view->mapFromScene(start), b = view->mapFromScene(end);
        mouse(view->viewport(), QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
        mouse(view->viewport(), QEvent::MouseMove, b, Qt::NoButton, Qt::LeftButton);
        mouse(view->viewport(), QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
        app.processEvents();
    };
    auto port = [&](int node, const QString &name) -> QGraphicsItem * {
        if (auto *owner = element(childScene, node))
            for (auto *item : owner->childItems())
                if (item->data(2).toString() == name) return item;
        return nullptr;
    };
    CHECK(addFromPalette("Edit") && addFromPalette("ChildPanel"));
    auto *owner = element(childScene, 2);
    CHECK(owner && childEditor->source().contains("Add(EditMulti,3,14,14)") &&
          childEditor->source().contains("Add(Panel,4,56,56)"));
    const auto rootSource = childEditor->source();
    childEditor->document()->undo();
    CHECK(!childEditor->source().contains("BEGIN_SDK"));
    childEditor->document()->redo();
    CHECK(rootSource == childEditor->source());
    auto enter = [&] {
        auto *node = element(childScene, 2);
        mouse(view->viewport(), QEvent::MouseButtonDblClick, view->mapFromScene(node->mapToScene(node->rect().center())),
              Qt::LeftButton, Qt::LeftButton);
    };
    enter();
    const auto currentLevel = [childEditor] {
        return childEditor->findChild<QLabel *>("currentSchemeLevel")->text();
    };
    CHECK(currentLevel() == "ChildPanel");
    auto *frame = element(childScene, 0);
    CHECK(frame && frame->rect().size() == QSize(300,200));
    CHECK(!childScene->itemAt(QPointF(110,110), QTransform()));
    frame->setSelected(true);
    childEditor->deleteSelection();
    CHECK(rootSource == childEditor->source());
    drag(frame->mapToScene(frame->rect().bottomRight()), QPointF(378,258));
    CHECK(element(childScene,0)->rect().size() == QSize(364,244));
    childEditor->document()->undo();
    CHECK(element(childScene,0)->rect().size() == QSize(300,200));
    childEditor->document()->redo();
    CHECK(addFromPalette("Label") && addFromPalette("Button"));
    CHECK(port(2,"onClick") && port(2,"Caption") && port(3,"onClick"));
    const auto buttonCenter = element(childScene,3)->sceneBoundingRect().center();
    drag(buttonCenter, buttonCenter + QPointF(28,42));
    const auto beforeLinks = childEditor->source();
    CHECK(view->viewport()->rect().contains(view->mapFromScene(QPointF(378,85))));
    drag(port(2,"onClick")->scenePos(), QPointF(378,85));
    CHECK(port(0,"onEvent1") && port(0,"onEvent1")->pos() == QPointF(364,6));
    CHECK(childEditor->source().contains("link(onClick,3:onEvent1,[])"));
    childEditor->document()->undo();
    CHECK(childEditor->source() == beforeLinks);
    childEditor->document()->redo();
    drag(port(3,"onClick")->scenePos(), QPointF(378,95));
    drag(port(2,"Caption")->scenePos(), QPointF(110,258));
    CHECK(port(0,"onEvent2") && port(0,"Var1") && port(0,"Var1")->pos() == QPointF(6,244));
    CHECK(childEditor->source().contains("link(Var1,5:Caption,[])"));
    const auto connected = childEditor->source();
    const QPointF blank(323,215);
    CHECK(!childScene->itemAt(blank, QTransform()));
    auto *labelClick = port(2,"onClick");
    drag(labelClick->scenePos(), labelClick->scenePos());
    CHECK(childEditor->source() == connected);
    drag(labelClick->scenePos(), blank);
    CHECK(!childEditor->source().contains("link(onClick,3:onEvent1,[])") &&
          childEditor->source().contains("link(onClick,3:onEvent2,[])"));
    childEditor->document()->undo();
    CHECK(childEditor->source() == connected);
    CHECK(port(1,"doCaption"));
    const auto sourcePoint = view->mapFromScene(port(0,"onEvent1")->scenePos());
    const auto targetPoint = view->mapFromScene(port(1,"doCaption")->scenePos());
    mouse(view->viewport(), QEvent::MouseButtonPress, sourcePoint, Qt::LeftButton, Qt::LeftButton);
    mouse(view->viewport(), QEvent::MouseMove, targetPoint, Qt::NoButton, Qt::LeftButton);
    CHECK(QToolTip::isVisible() && QToolTip::text().startsWith("doCaption\n"));
    mouse(view->viewport(), QEvent::MouseButtonRelease, targetPoint, Qt::LeftButton, Qt::NoButton);
    CHECK(childEditor->source().contains("link(onClick,4:doCaption,[])"));
    childEditor->document()->undo();
    CHECK(childEditor->source() == connected);
    drag(port(2,"onClick")->scenePos(), port(1,"onClick")->scenePos());
    const auto reconnect = readSchemeDiagram(childEditor->source());
    CHECK(reconnect.layers.at(1).connections.size() == 3);
    const auto &rewired = reconnect.layers.at(1);
    CHECK(std::any_of(rewired.connections.cbegin(), rewired.connections.cend(), [&](const auto &link) {
        return rewired.elements.at(link.source).id == 4 && link.sourcePoint == "onClick" && link.targetPoint == "onEvent1";
    }));
    childEditor->document()->undo();
    CHECK(childEditor->source() == connected);
    drag(port(2,"onClick")->scenePos(), port(2,"Caption")->scenePos());
    CHECK(childEditor->source() == connected);

    QTimer::singleShot(0, &nestedWindow, [] {
        if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
            const auto remove = QCoreApplication::translate("SchemeEditor", "Remove connection");
            for (auto *action : menu->actions())
                if (action->text() == remove) { action->trigger(); break; }
            menu->close();
        }
    });
    view->customContextMenuRequested(view->mapFromScene(port(2,"Caption")->scenePos()));
    CHECK(!childEditor->source().contains("link(Var1,5:Caption,[])"));
    childEditor->document()->undo();
    CHECK(childEditor->source() == connected);
    if (argc == 4) CHECK(nestedWindow.grab().save(app.arguments().at(2)));
    childEditor->findChild<QToolButton *>("schemeLevel0")->click();
    CHECK(currentLevel() == "ROOT" && element(childScene,2)->isSelected());
    CHECK(port(2,"onEvent1") && port(2,"onEvent1")->pos() == QPointF(32,6));
    CHECK(port(2,"Var1") && port(2,"Var1")->pos() == QPointF(6,32));
    CHECK(childEditor->connectPorts(2, "onEvent2", 1, "doText"));
    CHECK(childEditor->connectPorts(1, "Str", 2, "Var1"));
    if (argc == 4) CHECK(nestedWindow.grab().save(app.arguments().at(3)));
    const auto wired = childEditor->source();
    enter();
    element(childScene,0)->setSelected(true);
    const auto rows = childEditor->selectedProperties();
    int eventRow = -1;
    for (int i = 0; i < rows.size(); ++i) if (rows[i].first == "EventCount") eventRow = i;
    CHECK(eventRow >= 0 && childEditor->changeSelectedProperty(eventRow, "1"));
    CHECK(!port(0,"onEvent2") && !childEditor->source().contains("onEvent2") && port(0,"onEvent1"));
    childEditor->document()->undo();
    CHECK(childEditor->source() == wired && port(0,"onEvent2"));

    CHECK(addFromPalette("ChildPanel"));
    auto *childViews = childEditor->findChild<QTabWidget *>("editorViews");
    auto *childSource = childEditor->findChild<QPlainTextEdit *>("sourceEditor");
    auto *chooseChild = childEditor->findChild<QToolButton *>("childLevels");
    CHECK(childViews && childSource && chooseChild);
    childViews->setCurrentWidget(childEditor->findChild<QWidget *>("sourcePage"));
    const auto withNestedPanel = childEditor->source();
    const auto outerSdkOffset = withNestedPanel.indexOf("BEGIN_SDK");
    const auto innerSdkOffset = withNestedPanel.indexOf("BEGIN_SDK", outerSdkOffset + 1);
    CHECK(childSource->textCursor().position() == outerSdkOffset && innerSdkOffset > outerSdkOffset &&
          childEditor->findChild<QWidget *>("schemePath")->isVisible() &&
          childEditor->findChild<QSlider *>("zoomSlider")->isHidden());
    const auto enterNestedPanel = [&] {
        chooseChild->menu()->aboutToShow();
        auto *action = chooseChild->menu()->actions().first();
        if (!action->text().startsWith("ChildPanel ") || !action->isEnabled()) return false;
        action->trigger();
        return childSource->textCursor().position() == innerSdkOffset;
    };
    CHECK(enterNestedPanel());
    app.processEvents();
    auto *middle = childEditor->findChild<QToolButton *>("schemeLevel1");
    CHECK(middle && middle->isVisible() && middle->text() == "ChildPanel");
    QEnterEvent hover(QPointF(1,1), QPointF(1,1), middle->mapToGlobal(QPoint(1,1)));
    QApplication::sendEvent(middle, &hover);
    CHECK(middle->font().underline());
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(middle, &leave);
    CHECK(!middle->font().underline());
    middle->click();
    CHECK(childSource->textCursor().position() == outerSdkOffset && !childEditor->findChild<QToolButton *>("schemeLevel1"));
    CHECK(enterNestedPanel());
    childEditor->findChild<QToolButton *>("schemeLevel0")->click();
    CHECK(currentLevel() == "ROOT" && childSource->textCursor().position() == 0 &&
          childViews->currentWidget() == childSource->parentWidget() && childEditor->source() == withNestedPanel);
    childViews->setCurrentWidget(childEditor->findChild<QWidget *>("diagramPage"));
    enter();
    childEditor->document()->undo();
    CHECK(childEditor->source() == wired && currentLevel() == "ChildPanel");

    const auto nestedFile = folder.filePath("nested.sha");
    QFile saved(nestedFile);
    CHECK(saved.open(QIODevice::WriteOnly));
    CHECK(saved.write(childEditor->encodedSource()) == childEditor->encodedSource().size());
    saved.close();
    CHECK(nestedWindow.openScheme(nestedFile));
    auto *reopened = qobject_cast<SchemeEditor *>(nestedWindow.findChild<QTabWidget *>("tabs")->currentWidget());
    CHECK(reopened->source() == childEditor->source() && !readSchemeDiagram(reopened->source()).errorLine);
    const auto legacyFile = folder.filePath("legacy.sha");
    QFile legacy(legacyFile);
    const QByteArray cp1251 = "* " + QByteArray::fromHex("cff0e8e2e5f2") + "\r\n" + wired.toUtf8().replace("\n", "\r\n");
    CHECK(legacy.open(QIODevice::WriteOnly) && legacy.write(cp1251) == cp1251.size());
    legacy.close();
    CHECK(nestedWindow.openScheme(legacyFile));
    auto *oldEditor = qobject_cast<SchemeEditor *>(nestedWindow.findChild<QTabWidget *>("tabs")->currentWidget());
    CHECK(oldEditor->source().startsWith(QStringLiteral("* Привет\n")) && nestedWindow.saveCurrent());
    CHECK(legacy.open(QIODevice::ReadOnly) && legacy.readAll() == cp1251);
    legacy.close();
    QTextCursor comment(oldEditor->document());
    comment.setPosition(2);
    comment.insertText(QStringLiteral("Ω"));
    CHECK(nestedWindow.saveCurrent() && legacy.open(QIODevice::ReadOnly));
    const auto upgraded = legacy.readAll();
    CHECK(upgraded.startsWith("\xef\xbb\xbf* ") && upgraded.isValidUtf8() && upgraded.contains("\r\n"));

    SchemeEditor pages(QStringLiteral("Make(cpp)\nAdd(MainForm,1,0,0)\n{\n Backend=1\n}\n"), {}, {});
    CHECK(pages.insertElement(QStringLiteral("PageControl")));
    const auto pageDiagram = readSchemeDiagram(pages.source());
    CHECK(!pageDiagram.errorLine && pageDiagram.layers.size() == 3);
    const auto &pageControl = pageDiagram.layers.first().elements.last();
    CHECK(pageControl.childLayers == QList<int>({1, 2}));
    CHECK(pageDiagram.layers[1].elements.size() == 1 && pageDiagram.layers[2].elements.last().name == "PagePanel");
    auto *pageMenu = pages.findChild<QToolButton *>("childLevels")->menu();
    pageMenu->aboutToShow();
    auto *classes = pageMenu->actions().first()->menu();
    CHECK(classes && classes->actions().size() == 2);
    pages.findChild<QTabWidget *>("editorViews")->setCurrentWidget(pages.findChild<QWidget *>("sourcePage"));
    classes->actions().first()->trigger();
    auto *pageSource = pages.findChild<QPlainTextEdit *>("sourceEditor");
    CHECK(pageSource->textCursor().position() == pageDiagram.layers[1].startOffset);
    pages.findChild<QToolButton *>("schemeLevel0")->click();
    pageMenu->aboutToShow();
    classes = pageMenu->actions().first()->menu();
    CHECK(classes && classes->actions().last()->text() == "Page");
    classes->actions().last()->trigger();
    CHECK(pageSource->textCursor().position() == pageDiagram.layers[2].startOffset);

    SchemeEditor toolbox(QStringLiteral("Make(cpp)\nAdd(MainForm,1,0,0)\n{\n}\n"), {}, {});
    CHECK(toolbox.insertElement(QStringLiteral("ToolBox")));
    auto *toolboxMenu = toolbox.findChild<QToolButton *>("childLevels")->menu();
    toolboxMenu->aboutToShow();
    auto *toolboxPages = toolboxMenu->actions().first()->menu();
    CHECK(toolboxPages && toolboxPages->actions().size() == 4);
    QTimer::singleShot(0, &toolbox, [] {
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
            dialog->setTextValue(QStringLiteral("Next page"));
            dialog->accept();
        }
    });
    toolboxPages->actions().last()->trigger();
    CHECK(toolbox.insertElement(QStringLiteral("Dial")));
    const auto toolboxDiagram = readSchemeDiagram(toolbox.source());
    CHECK(!toolboxDiagram.errorLine && toolboxDiagram.layers.size() == 4);
    CHECK(toolboxDiagram.layers.first().elements.last().value("Childrens") == "#4:Page|9:Next page|");
    const auto &nextPage = toolboxDiagram.layers.last().elements;
    CHECK(nextPage.size() == 3 && nextPage[1].name == "PagePanel" && nextPage[2].name == "Dial");

    SchemeEditor polymorph(QStringLiteral("Make(cpp)\nAdd(MainForm,1,0,0)\n{\n Backend=1\n}\n"), {}, {});
    CHECK(polymorph.insertElement(QStringLiteral("PolymorphMulti")));
    auto *polymorphMenu = polymorph.findChild<QToolButton *>("childLevels")->menu();
    polymorphMenu->aboutToShow();
    auto *polymorphClasses = polymorphMenu->actions().first()->menu();
    CHECK(polymorphClasses && polymorphClasses->actions().size() == 4);
    QTimer::singleShot(0, &polymorph, [] {
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
            dialog->setTextValue(QStringLiteral("Second"));
            dialog->accept();
        }
    });
    polymorphClasses->actions().last()->trigger();
    const auto polymorphDiagram = readSchemeDiagram(polymorph.source());
    CHECK(!polymorphDiagram.errorLine && polymorphDiagram.layers.size() == 4);
    const auto &polymorphElement = polymorphDiagram.layers.first().elements.last();
    CHECK(polymorphElement.value("Childrens") == "#5:Class|6:Second|");
    CHECK(polymorphDiagram.layers.last().elements.first().name == "EditPolyMulti");
    polymorph.document()->undo();
    CHECK(readSchemeDiagram(polymorph.source()).layers.size() == 3);

    const auto ftpTemplate = encodeSchemeLines({QStringLiteral("Add(InfoTip,17,0,0)"), QStringLiteral("{"),
        QStringLiteral(" Info='%name'"), QStringLiteral("}"), QStringLiteral("Add(LinkTip,18,0,17)"), QStringLiteral("{"),
        QStringLiteral(" Link=\"Get locally=load://%fname\""), QStringLiteral("}")});
    SchemeEditor helpers(QStringLiteral(
        "Make(cpp)\nAdd(MainForm,1,0,0)\n{\n}\nAdd(Check,2,70,20)\n{\n}\n"
        "Add(AccessFTP,3,150,20)\n{\n Template=%1\n}\n").arg(ftpTemplate), {}, {});
    CHECK(!readSchemeDiagram(helpers.source()).errorLine);
    helpers.resize(760, 420);
    helpers.show();
    QApplication::processEvents();
    auto *helperCanvas = helpers.findChild<QGraphicsView *>("canvas");
    CHECK(helpers.armPlacement(QStringLiteral("ViewSHA"), {}));
    mouse(helperCanvas->viewport(), QEvent::MouseButtonPress, helperCanvas->mapFromScene(QPointF(70, 90)),
          Qt::LeftButton, Qt::LeftButton);
    auto helperDiagram = readSchemeDiagram(helpers.source());
    const int viewIndex = int(helperDiagram.layers.first().elements.size()) - 1;
    CHECK(helperDiagram.layers.size() == 2 && helperDiagram.layers.first().elements.last().child == 1);
    auto previewAt = [&] {
        auto *item = element(helperCanvas->scene(), viewIndex);
        QImage preview(100, 100, QImage::Format_ARGB32_Premultiplied);
        preview.fill(Qt::transparent);
        QPainter painter(&preview);
        helperCanvas->scene()->render(&painter, QRectF(preview.rect()), item->sceneBoundingRect());
        painter.end();
        return preview;
    };
    helperCanvas->scene()->clearSelection();
    const auto emptyPreview = previewAt();
    const auto helperClick = [&](int index) {
        const auto *item = element(helperCanvas->scene(), index);
        mouse(helperCanvas->viewport(), QEvent::MouseButtonDblClick, helperCanvas->mapFromScene(item->sceneBoundingRect().center()),
              Qt::LeftButton, Qt::LeftButton);
    };
    helperClick(viewIndex);
    CHECK(helpers.insertElement(QStringLiteral("DoData")));
    helpers.goToParentComponent();
    helperCanvas->scene()->clearSelection();
    CHECK(previewAt() != emptyPreview);
    helperClick(1);
    CHECK(readSchemeDiagram(helpers.source()).layers.first().elements[1].value("Check") == "1");
    helperClick(1);
    CHECK(readSchemeDiagram(helpers.source()).layers.first().elements[1].value("Check") == "0");

    bool ftpTemplateApplied = false;
    QTimer::singleShot(0, &helpers, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            auto *entries = dialog->findChild<QTreeWidget *>(QStringLiteral("ftpEntries"));
            const auto buttons = dialog->findChildren<QPushButton *>();
            ftpTemplateApplied = entries && entries->columnCount() == 1 &&
                std::any_of(buttons.cbegin(), buttons.cend(), [](const QPushButton *button) {
                    return button->text() == "Get locally";
                });
            dialog->reject();
        }
    });
    helperClick(2);
    CHECK(ftpTemplateApplied);
    helperCanvas->scene()->clearSelection();
    element(helperCanvas->scene(), 0)->setSelected(true);
    CHECK(helpers.selectedTranslationState(QStringLiteral("Caption")) == false);
    CHECK(!helpers.selectedTranslationState(QStringLiteral("Width")));
    CHECK(helpers.changeSelectedTranslation(QStringLiteral("Caption"), true));
    CHECK(helpers.source().contains("MakeTrans(Caption)"));
    CHECK(helpers.selectedTranslationState(QStringLiteral("Caption")) == true);
    CHECK(helpers.changeSelectedTranslation(QStringLiteral("Caption"), false));
    CHECK(!helpers.source().contains("MakeTrans(Caption)"));
    helpers.close();

    QFile dataScheme(folder.filePath("typed-data.sha"));
    CHECK(dataScheme.open(QIODevice::WriteOnly));
    CHECK(dataScheme.write("Make(cpp)\nAdd(MainForm,1,0,0)\n{\n}\nAdd(Button,2,120,55)\n{\n Data=String(original)\n Color=clBtnFace\n Hint=\"Existing hint\"\n}\n"
                           "Add(Memo,3,210,100)\n{\n Left=12\n Top=80\n Strings=#5:First|0:|6:Second|\n}\n") > 0);
    dataScheme.close();
    CHECK(window.openScheme(dataScheme.fileName()));
    auto *dataEditor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    auto *dataCanvas = dataEditor->findChild<QGraphicsView *>("canvas");
    auto *buttonItem = element(dataCanvas->scene(), 1);
    CHECK(buttonItem);
    buttonItem->setSelected(true);
    const auto dataRows = properties->findItems("Data", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(dataRows.size() == 1 && dataRows.first()->font(0).bold());
    auto *dataCell = properties->itemWidget(dataRows.first(), 1);
    CHECK(dataCell);
    auto *openData = dataCell->findChild<QToolButton *>("editDataProperty");
    CHECK(openData);
    bool validated = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("dataEditor");
        if (!dialog) return;
        auto *value = dialog->findChild<QLineEdit *>("dataValue");
        auto *types = dialog->findChild<QButtonGroup *>();
        const bool preserved = value->text() == "original" && types->checkedId() == 2;
        types->button(1)->click();
        auto *ok = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        const bool rejectsText = !ok->isEnabled();
        value->setText("42");
        validated = preserved && rejectsText && ok->isEnabled();
        if (validated) ok->click();
        else dialog->reject();
    });
    openData->click();
    CHECK(validated && dataEditor->source().contains(" Data=Integer(42)\n"));
    bool dataDialogReopened = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("dataEditor")) {
            dataDialogReopened = dialog->findChild<QButtonGroup *>()->checkedId() == 1;
            dialog->reject();
        }
    });
    buttonItem = element(dataCanvas->scene(), 1);
    CHECK(buttonItem);
    mouse(dataCanvas->viewport(), QEvent::MouseButtonDblClick,
          dataCanvas->mapFromScene(buttonItem->sceneBoundingRect().center()), Qt::LeftButton, Qt::LeftButton);
    CHECK(dataDialogReopened && dataEditor->source().contains(" Data=Integer(42)\n"));

    dataEditor->setFormView(true);
    app.processEvents();
    auto *designer = dataEditor->findChild<FormCanvas *>("formDesigner");
    CHECK(designer);
    auto *buttonPreview = designer->findChild<QWidget *>("control_2");
    CHECK(buttonPreview);
    bool openedOnForm = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("dataEditor")) {
            openedOnForm = dialog->findChild<QLineEdit *>("dataValue")->text() == "42";
            dialog->findChild<QButtonGroup *>()->button(0)->click();
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        }
    });
    mouse(designer, QEvent::MouseButtonDblClick, buttonPreview->mapTo(designer, buttonPreview->rect().center()),
          Qt::LeftButton, Qt::LeftButton);
    CHECK(openedOnForm && dataEditor->source().contains(" Data=\n"));
    dataEditor->document()->undo();
    CHECK(dataEditor->source().contains(" Data=Integer(42)\n"));

    const auto colorButton = [&]() -> QToolButton * {
        const auto rows = properties->findItems("Color", Qt::MatchExactly | Qt::MatchRecursive);
        if (rows.size() != 1) return nullptr;
        auto *field = properties->itemWidget(rows.first(), 1);
        if (!field) return nullptr;
        for (auto *button : field->findChildren<QToolButton *>())
            if (button->defaultAction() && button->defaultAction()->objectName() == "choosePropertyColor") return button;
        return nullptr;
    };
    auto *swatch = colorButton();
    CHECK(swatch);
    const auto beforeColor = dataEditor->source();
    bool loadedColor = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QColorDialog *>()) {
            loadedColor = dialog->currentColor() == QColor("#efefef");
            dialog->setCurrentColor(QColor("#123456"));
            dialog->accept();
        }
    });
    swatch->click();
    app.processEvents();
    CHECK(loadedColor);
    CHECK(dataEditor->source().contains(" Color=#123456\n"));
    const auto afterColor = dataEditor->source();
    swatch = colorButton();
    CHECK(swatch);
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QColorDialog *>()) {
            dialog->setCurrentColor(Qt::red);
            dialog->reject();
        }
    });
    swatch->click();
    app.processEvents();
    CHECK(dataEditor->source() == afterColor);
    const auto darkField = [&]() -> QLineEdit * {
        const auto rows = properties->findItems("Color", Qt::MatchExactly | Qt::MatchRecursive);
        if (rows.size() != 1 || rows.first()->childCount() != 1) return nullptr;
        return qobject_cast<QLineEdit *>(properties->itemWidget(rows.first()->child(0), 1));
    };
    auto *dark = darkField();
    CHECK(dark && dark->text().isEmpty() && !dark->placeholderText().isEmpty());
    CHECK(dark->palette().color(QPalette::Base) == QColor(Qt::black));
    CHECK(swatch->parentWidget()->palette().color(QPalette::Base) == QColor(Qt::white));
    auto *darkChoice = dark->findChild<QAction *>("chooseDarkPropertyColor");
    CHECK(darkChoice);
    bool loadedDark = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QColorDialog *>()) {
            loadedDark = dialog->currentColor() == QColor("#123456");
            dialog->setCurrentColor(QColor("#092033"));
            dialog->accept();
        }
    });
    darkChoice->trigger();
    app.processEvents();
    CHECK(loadedDark && darkField() && darkField()->text() == "#092033");
    CHECK(dataEditor->source().contains(" Color=#123456\n") && dataEditor->source().contains(" Color.Dark=#092033\n"));
    designer->setPreviewColorScheme(Qt::ColorScheme::Dark);
    app.processEvents();
    CHECK(designer->findChild<QPushButton *>("control_2")->palette().color(QPalette::Button) == QColor("#092033"));
    designer->setPreviewColorScheme(Qt::ColorScheme::Light);
    app.processEvents();
    CHECK(designer->findChild<QPushButton *>("control_2")->palette().color(QPalette::Button) == QColor("#123456"));
    dataEditor->document()->undo();
    CHECK(dataEditor->source() == afterColor && darkField() && darkField()->text().isEmpty());
    dataEditor->document()->undo();
    CHECK(dataEditor->source() == beforeColor);

    dataEditor->setFormView(false);
    auto *memoItem = element(dataCanvas->scene(), 2);
    CHECK(memoItem);
    bool stringsOpened = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("stringsEditor");
        if (!dialog) return;
        auto *text = dialog->findChild<QPlainTextEdit *>("stringsValue");
        auto *syntax = dialog->findChild<QComboBox *>("stringsSyntax");
        stringsOpened = text && syntax && text->toPlainText() == "First\n\nSecond" && syntax->findText("Delphi") >= 0;
        if (!stringsOpened) { dialog->reject(); return; }
        text->setPlainText("begin");
        syntax->setCurrentIndex(syntax->findText("Delphi"));
        stringsOpened = !text->document()->firstBlock().layout()->formats().isEmpty();
        text->setPlainText(QStringLiteral("\u0421\u0442\u0440\u043E\u043A\u0430 | \U0001F600\n\n"));
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    mouse(dataCanvas->viewport(), QEvent::MouseButtonDblClick,
          dataCanvas->mapFromScene(memoItem->sceneBoundingRect().center()), Qt::LeftButton, Qt::LeftButton);
    const auto editedStrings = dataEditor->source();
    CHECK(stringsOpened && editedStrings.contains(QStringLiteral(" Strings=#10:\u0421\u0442\u0440\u043E\u043A\u0430 | \U0001F600|0:|0:|\n")));

    const auto stringRows = properties->findItems("Strings", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(stringRows.size() == 1 && stringRows.first()->font(0).bold());
    auto *stringsCell = properties->itemWidget(stringRows.first(), 1);
    CHECK(stringsCell);
    auto *openStrings = stringsCell->findChild<QToolButton *>("editStringsProperty");
    CHECK(openStrings && openStrings->width() == openStrings->height());
    bool stringsReopened = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("stringsEditor")) {
            auto *text = dialog->findChild<QPlainTextEdit *>("stringsValue");
            stringsReopened = text && text->toPlainText() == QStringLiteral("\u0421\u0442\u0440\u043E\u043A\u0430 | \U0001F600\n\n");
            if (text) text->setPlainText("discarded");
            dialog->reject();
        }
    });
    openStrings->click();
    CHECK(stringsReopened && dataEditor->source() == editedStrings);
    dataEditor->document()->undo();
    CHECK(dataEditor->source() == beforeColor);

    dataCanvas->scene()->clearSelection();
    element(dataCanvas->scene(), 1)->setSelected(true);
    const auto hintEditor = [&]() -> QLineEdit * {
        const auto rows = properties->findItems("Hint", Qt::MatchExactly | Qt::MatchRecursive);
        return rows.size() == 1 ? qobject_cast<QLineEdit *>(properties->itemWidget(rows.first(), 1)) : nullptr;
    };
    auto *hint = hintEditor();
    CHECK(hint && !hint->isReadOnly() && hint->text() == "Existing hint");
    auto *hintAction = hint->findChild<QAction *>("editTextProperty");
    CHECK(hintAction);
    bool hintOpened = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("stringsEditor")) {
            auto *text = dialog->findChild<QPlainTextEdit *>("stringsValue");
            hintOpened = text && text->toPlainText() == "Existing hint";
            if (text) text->setPlainText("First\nSecond");
            dialog->accept();
        }
    });
    hintAction->trigger();
    CHECK(hintOpened && dataEditor->source().contains(" Hint=#5:First|6:Second|\n"));
    hint = hintEditor();
    CHECK(hint && hint->isReadOnly() && hint->text() == "First" && hint->toolTip() == "First\nSecond");
    hintAction = hint->findChild<QAction *>("editTextProperty");
    CHECK(hintAction);
    bool hintReopened = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("stringsEditor")) {
            auto *text = dialog->findChild<QPlainTextEdit *>("stringsValue");
            hintReopened = text && text->toPlainText() == "First\nSecond";
            dialog->reject();
        }
    });
    hintAction->trigger();
    CHECK(hintReopened && dataEditor->source().contains(" Hint=#5:First|6:Second|\n"));
    dataEditor->document()->undo();
    CHECK(dataEditor->source() == beforeColor);

    const auto imageButton = [&](const QString &name) -> QToolButton * {
        const auto rows = properties->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
        if (rows.size() != 1) return nullptr;
        auto *cell = properties->itemWidget(rows.first(), 1);
        return cell ? cell->findChild<QToolButton *>("editImageProperty") : nullptr;
    };
    dataCanvas->scene()->clearSelection();
    element(dataCanvas->scene(), 0)->setSelected(true);
    auto *iconButton = imageButton("Icon");
    CHECK(iconButton);
    QImage sample(8, 5, QImage::Format_ARGB32);
    sample.fill(QColor(20, 80, 160, 200));
    QApplication::clipboard()->setImage(sample);
    bool iconLoaded = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("iconEditor")) {
            dialog->findChild<QToolButton *>("imagePaste")->click();
            iconLoaded = !dialog->findChild<QLabel *>("imagePreview")->pixmap().isNull();
            dialog->accept();
        }
    });
    iconButton->click();
    CHECK(iconLoaded && dataEditor->source().contains(" Icon=iVBOR"));
    const auto withIcon = dataEditor->source();
    auto *pictureButton = imageButton("Picture");
    CHECK(pictureButton);
    bool pictureEdited = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("pictureEditor")) {
            dialog->findChild<QToolButton *>("imagePaste")->click();
            dialog->findChild<QToolButton *>("imageRotate")->click();
            const auto preview = dialog->findChild<QLabel *>("imagePreview")->pixmap();
            pictureEdited = !preview.isNull() && preview.height() > preview.width();
            dialog->accept();
        }
    });
    pictureButton->click();
    CHECK(pictureEdited && dataEditor->source().contains(" Picture=iVBOR"));
    pictureButton = imageButton("Picture");
    CHECK(pictureButton);
    bool pictureRestored = false;
    const auto withPicture = dataEditor->source();
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = window.findChild<QDialog *>("pictureEditor")) {
            pictureRestored = !dialog->findChild<QLabel *>("imagePreview")->pixmap().isNull();
            dialog->findChild<QToolButton *>("imageClear")->click();
            dialog->reject();
        }
    });
    pictureButton->click();
    CHECK(pictureRestored && dataEditor->source() == withPicture);
    dataEditor->document()->undo();
    CHECK(dataEditor->source() == withIcon);
    if (checkArrayEditor(window, folder)) return 1;
    return checkEditorMenu(window, folder);
}
