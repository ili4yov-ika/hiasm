#include "legacy_build.h"
#include "main_window.h"
#include "package_paths.h"
#include "project_manager_dialog.h"
#include "scheme_editor.h"

#include <QApplication>
#include <QCalendarWidget>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QInputDialog>
#include <QScrollArea>
#include <QListWidget>
#include <QPushButton>
#include <QPointer>
#include <QSplitter>
#include <QSpinBox>
#include <QTimer>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QToolBar>
#include <QToolButton>
#include <QTranslator>
#include <QCheckBox>
#include <QUrl>
#include <algorithm>
#include <cstdio>

namespace {
bool currentEditorUsesTemplate(QTabWidget *tabs, const QString &path) {
    auto *editor = tabs->currentWidget()->findChild<QPlainTextEdit *>("sourceEditor");
    QFile file(path);
    return editor && !editor->document()->isModified() &&
        file.open(QIODevice::ReadOnly | QIODevice::Text) &&
        editor->toPlainText() == QString::fromUtf8(file.readAll());
}

int fail(const char *message) {
    std::fprintf(stderr, "%s\n", message);
    return 1;
}

bool hasLocalizedPalette(const HiasmQtMainWindow &window, const QString &group, const QString &section, const QString &hint) {
    const auto *palette = window.findChild<QScrollArea *>("palette");
    if (!palette) return false;
    const auto hasHeading = [&](const char *name, const QString &caption) {
        const auto headings = palette->findChildren<QToolButton *>(QString::fromLatin1(name));
        return std::any_of(headings.cbegin(), headings.cend(), [&](auto *button) { return button->text() == caption; });
    };
    if (!hasHeading("paletteGroup", group) || !hasHeading("paletteSection", section)) return false;
    for (const auto *grid : palette->findChildren<QListWidget *>()) {
        for (const auto *item : grid->findItems("Label", Qt::MatchExactly))
            if (item->toolTip() == QStringLiteral("Label\n") + hint) return true;
    }
    return false;
}

const char *testErrorSelection(QTreeWidget &errors) {
    errors.clear();
    for (int row = 0; row < 4; ++row)
        new QTreeWidgetItem(&errors, {"Demo.sha", QString::number(row + 10), QString("Error %1").arg(row)});
    QApplication::processEvents();
    auto *viewport = errors.viewport();
    auto *window = errors.window();
    const auto position = [&](int row) { return errors.visualRect(errors.model()->index(row, 0)).center(); };
    const auto click = [&](int row, Qt::MouseButton button, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        errors.scrollToItem(errors.topLevelItem(row));
        QTest::mouseClick(window->windowHandle(), button, modifiers, viewport->mapTo(window, position(row)));
    };
    click(2, Qt::LeftButton);
    click(0, Qt::LeftButton, Qt::ShiftModifier);
    if (errors.selectedItems().size() != 3 || errors.topLevelItem(3)->isSelected())
        return "Shift-click must select a range of errors";
    click(3, Qt::LeftButton, Qt::ControlModifier);
    click(1, Qt::LeftButton, Qt::ControlModifier);
    if (errors.selectedItems().size() != 3 || errors.topLevelItem(1)->isSelected())
        return "Ctrl-click must add and remove errors";

    const auto openMenu = [&] {
        click(2, Qt::RightButton);
        if (auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget())) return popup;
        const auto point = position(2);
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, viewport->mapToGlobal(point));
        QApplication::sendEvent(viewport, &event);
        return qobject_cast<QMenu *>(QApplication::activePopupWidget());
    };
    auto *menu = openMenu();
    if (!menu || menu->actions().size() != 2 || errors.selectedItems().size() != 3)
        return "The error context menu must preserve the selection";
    menu->actions().first()->trigger();
    menu->close();
    if (QApplication::clipboard()->text() != "Demo.sha\t10\tError 0\nDemo.sha\t12\tError 2\nDemo.sha\t13\tError 3")
        return "Copy must include the selected error rows in display order";
    menu = openMenu();
    if (!menu) return "The error context menu must reopen";
    menu->actions().last()->trigger();
    menu->close();
    if (errors.selectedItems().size() != 4) return "Select all must select every error row";
    return nullptr;
}

const char *testEditCommands(HiasmQtMainWindow &window, QTabWidget *tabs, const QTemporaryDir &temp) {
    const auto action = [&](const char *name) { return window.findChild<QAction *>(name); };
    const auto trigger = [&](const char *name) {
        const auto *item = action(name);
        if (!item || !item->isEnabled()) return false;
        action(name)->trigger();
        return true;
    };
    auto *menu = window.findChild<QMenu *>("editMenu");
    const QStringList expected{"actionUndo", "actionRedo", "actionCut", "actionPaste", "actionCopy", "actionDelete",
        "actionFreeze", "actionCopyLink", "actionComment", "actionColor", "actionBringToFront", "actionSendToBack",
        "actionGroup", "actionUngroup", "actionClearLinks", "actionConnectElements", "actionMoveTo",
        "actionSaveTemplate", "actionCreateElement", "replaceMenu"};
    QStringList items;
    for (const auto *entry : menu->actions())
        if (!entry->isSeparator()) items.append(entry->menu() ? entry->menu()->objectName() : entry->objectName());
    if (items != expected || !action("actionChooseReplacement")) return "Edit menu layout";
    QFile file(temp.filePath("EditCommands.sha"));
    if (!file.open(QIODevice::WriteOnly)) return "Creating Edit menu fixture";
    file.write("Make(cpp)\nAdd(MainForm,1,10,10)\n{\n}\n"
               "Add(Button,2,62,40)\n{\n Caption=\"Example\"\n link(onClick,3:doText,[(140,40)])\n}\n"
               "Add(Edit,3,182,40)\n{\n}\n");
    file.close();
    if (!window.openScheme(file.fileName())) return "Opening Edit menu fixture";
    auto *editor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    auto *scene = editor->findChild<QGraphicsView *>("canvas")->scene();
    const auto model = [&] { return readSchemeDiagram(editor->source()).layers.first(); };
    const auto select = [&](int id, bool keep = false) {
        if (!keep) scene->clearSelection();
        const auto elements = model().elements;
        const auto found = std::find_if(elements.cbegin(), elements.cend(), [id](const auto &e) { return e.id == id; });
        if (found == elements.cend()) return;
        for (auto *item : scene->items())
            if (!item->parentItem() && item->data(0).isValid() && item->data(0).toInt() == found - elements.cbegin()) {
                item->setSelected(true);
                return;
            }
    };
    select(2);
    select(3, true);
    if (!trigger("actionGroup") || model().elements.at(1).value("@Group").toInt() <= 0)
        return "Group selected elements";
    select(2);
    if (scene->selectedItems().size() != 2) return "Selecting one member must select the group";
    if (!trigger("actionCopy") || !trigger("actionPaste")) return "Copy and paste selected elements";
    const auto pasted = model();
    if (pasted.elements.size() != 5 || pasted.connections.size() != 2 ||
        pasted.connections.last().targetId != pasted.elements.last().id ||
        pasted.connections.last().bends != QList<QPointF>{{154,54}} ||
        pasted.elements.last().value("@Group") == pasted.elements.at(2).value("@Group"))
        return "Pasting must remap IDs, wire routes and groups";
    if (!trigger("actionUndo") || model().elements.size() != 3) return "Undo paste as one edit";
    select(2);
    if (!trigger("actionUngroup") || model().elements.last().value("@Group") != "0")
        return "Ungroup all members";
    select(2);
    if (!trigger("actionFreeze") || !action("actionFreeze")->isChecked() ||
        scene->selectedItems().first()->flags().testFlag(QGraphicsItem::ItemIsMovable) ||
        !trigger("actionUndo") || action("actionFreeze")->isChecked())
        return "Freeze and undo through the edit history";
    if (!trigger("actionBringToFront") || model().elements.last().id != 2 ||
        !trigger("actionSendToBack") || model().elements.at(1).id != 2 ||
        model().connections.first().targetId != 3)
        return "Reordering preserves selected element IDs and links";
    if (!trigger("actionCopyLink") || !trigger("actionPaste") || model().elements.last().linkOwner != 2)
        return "Pasting a linked element must retain its original";
    if (!editor->changeSelectedProperty("Caption", "\"Shared\"") || model().elements.at(1).value("Caption") != "\"Shared\"")
        return "A linked instance edits the shared property";
    if (!trigger("actionCut") || model().elements.size() != 3 ||
        QApplication::clipboard()->text().contains("elink(") || !trigger("actionPaste") ||
        model().elements.last().value("Caption") != "\"Shared\"")
        return "Copying an instance by value must preserve the shared settings";
    select(2);
    if (!trigger("actionClearLinks") || !model().connections.isEmpty() ||
        !trigger("actionUndo") || model().connections.size() != 1)
        return "Clear links and undo";
    if (!trigger("actionClearLinks")) return "Remove link before reconnecting";
    select(3, true);
    QTimer connectionDialog;
    connectionDialog.setSingleShot(true);
    QObject::connect(&connectionDialog, &QTimer::timeout, &window, [] {
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) dialog->accept();
    });
    connectionDialog.start(0);
    if (!trigger("actionConnectElements") || model().connections.size() != 1)
        return "Connect selected elements";
    connectionDialog.stop();
    select(2);
    if (!trigger("actionClearLinks")) return "Remove links before replacing";
    QTimer::singleShot(0, &window, [] {
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
            dialog->setTextValue("Label");
            dialog->accept();
        }
    });
    if (!trigger("actionChooseReplacement") || model().elements.at(1).name != "Label" ||
        model().elements.at(1).value("Caption") != "\"Shared\"")
        return "Replace an element while preserving its assigned properties";
    QTimer::singleShot(0, &window, [] {
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
            dialog->setTextValue("100, 120");
            dialog->accept();
        }
    });
    if (!trigger("actionMoveTo") || model().elements.at(1).position != QPointF(100,120))
        return "Move selected element to coordinates";
    QFile snippet(temp.filePath("Selection.sha"));
    if (!snippet.open(QIODevice::WriteOnly)) return "Creating template fixture";
    snippet.write(editor->selectionFragment().toUtf8());
    snippet.close();
    auto *clipboard = new QMimeData;
    clipboard->setUrls({QUrl::fromLocalFile(snippet.fileName())});
    QApplication::clipboard()->setMimeData(clipboard);
    if (!trigger("actionPaste") || model().elements.size() != 5 || model().elements.last().name != "Label")
        return "Insert a template .sha from the clipboard";
    QApplication::clipboard()->clear();
    editor->document()->setModified(false);
    tabs->tabCloseRequested(tabs->currentIndex());
    return nullptr;
}

int testToolsMenu(const QTemporaryDir &temp, const QString &snapshotFolder) {
    HiasmQtMainWindow window;
    window.show();
    QApplication::processEvents();
    auto *menu = window.findChild<QMenu *>("serviceMenu");
    const auto action = [&](const char *name) { return window.findChild<QAction *>(QString::fromLatin1(name)); };
    QStringList ids;
    for (auto *item : menu->actions()) if (!item->isSeparator()) ids.append(item->objectName());
    if (ids != QStringList{"actionStudioSettings", "actionCommandEditor", "actionCompilers", "actionInstallPackage", "actionPackages",
                           "actionElementEditor", "actionSchemeStatistics", "actionScreenshot"}) return fail("Tools menu order");

    auto *projects = window.findChild<QTabWidget *>("tabs");
    const auto editorViews = [](QWidget *editor) { return editor->findChild<QTabWidget *>("editorViews"); };
    auto *initialViews = editorViews(projects->currentWidget());
    if (!initialViews->tabBar()->isHidden() || !projects->tabBar()->isVisible())
        return fail("Editor tabs are hidden by default while project tabs are visible");

    const auto additionalPacks = temp.filePath("Shared packs");
    const auto sharedPack = additionalPacks + "/shared_demo";
    for (const auto *directory : {"conf", "new", "example", "user-elements/SharedRelay"})
        if (!QDir().mkpath(QDir(sharedPack).filePath(directory))) return fail("Create additional package");
    QFile manifest(sharedPack + "/shared_demo.his");
    if (!manifest.open(QIODevice::WriteOnly)) return fail("Create additional package manifest");
    manifest.write("function run() {\n"
                   "  sys.addpack(\"shared_demo\",\"Shared demo\",\"\",\"hws\");\n"
                   "  sys.addproject(\"shared_demo\",\"Entry\",\"Console\",\"\",\"\",\"\");\n"
                   "  sys.setcompiler(\"shared_demo\",\"RTCG:cpp\");\n}\n");
    manifest.close();
    QFile sharedScheme(sharedPack + "/new/Entry.sha");
    if (!sharedScheme.open(QIODevice::WriteOnly)) return fail("Create additional package template");
    sharedScheme.write("Make(shared_demo)\nAdd(Entry,1,0,0)\n{\n}\n");
    sharedScheme.close();
    if (!QFile::copy(sharedScheme.fileName(), sharedPack + "/example/Example.sha"))
        return fail("Create additional package example");
    QFile sharedElement(sharedPack + "/user-elements/SharedRelay/element.ini");
    if (!sharedElement.open(QIODevice::WriteOnly)) return fail("Create additional package element");
    sharedElement.write("[Type]\nClass=Element\nInfo=Shared relay\n");
    sharedElement.close();

    const auto snapshot = [&](QWidget *widget, const QString &name) {
        if (!snapshotFolder.isEmpty()) widget->grab().save(QDir(snapshotFolder).filePath(name + ".png"));
    };
    const auto run = [&](const char *command, const char *name, auto check) {
        bool passed = false;
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                snapshot(dialog, QString::fromLatin1(name));
                passed = dialog->objectName() == name && check(*dialog);
                if (passed) dialog->accept();
                else dialog->reject();
            }
        });
        action(command)->trigger();
        return passed;
    };
    if (!run("actionStudioSettings", "studioPreferences", [&](QDialog &dialog) {
        auto *categories = dialog.findChild<QListWidget *>("settingsCategories");
        if (!categories || categories->count() != 9 || categories->item(0)->icon().isNull()) return false;
        categories->setCurrentRow(1);
        snapshot(&dialog, "preferencesScheme");
        auto *zoom = dialog.findChild<QSpinBox *>("editor/initialZoom");
        auto *grid = dialog.findChild<QCheckBox *>("editor/grid");
        if (!zoom || !grid || !dialog.findChild<QSpinBox *>("editor/gridStep")) return false;
        zoom->setValue(135);
        grid->setChecked(false);
        categories->setCurrentRow(2);
        snapshot(&dialog, "preferencesSource");
        auto *numbers = dialog.findChild<QCheckBox *>("source/lineNumbers");
        auto *margin = dialog.findChild<QSpinBox *>("source/leftMargin");
        if (!numbers || !margin) return false;
        numbers->setChecked(true);
        margin->setValue(16);
        categories->setCurrentRow(3);
        snapshot(&dialog, "preferencesInterface");
        auto *editorTabs = dialog.findChild<QCheckBox *>("appearance/editorViewTabs");
        if (!editorTabs || editorTabs->isChecked()) return false;
        editorTabs->setChecked(true);
        categories->setCurrentRow(4);
        snapshot(&dialog, "preferencesForm");
        const auto *format = dialog.findChild<QComboBox *>("form/editFormat");
        if (!format || format->currentData() != "fixed" || format->findData("floating") < 0 ||
            !dialog.findChild<QCheckBox *>("form/alignment")) return false;
        categories->setCurrentRow(5);
        auto *packsDirectory = dialog.findChild<QLineEdit *>(additionalPacksSetting);
        if (!packsDirectory || !packsDirectory->text().isEmpty() ||
            !dialog.findChild<QPushButton *>("browseAdditionalPacksDirectory")) return false;
        packsDirectory->setText(QDir::toNativeSeparators(additionalPacks));
        snapshot(&dialog, "preferencesIntegration");
        categories->setCurrentRow(8);
        const auto *mcp = dialog.findChild<QCheckBox *>("mcp/ideEnabled");
        const auto *authoring = dialog.findChild<QCheckBox *>("mcp/packageAuthoring");
        auto *fullAccess = dialog.findChild<QCheckBox *>(chatbotFullAccessSetting);
        if (!mcp || mcp->isChecked() || !authoring || authoring->isChecked() || !fullAccess || fullAccess->isChecked()) return false;
        fullAccess->setChecked(true);
        return true;
    }) || !initialViews->tabBar()->isVisible()) return fail("Environment settings dialog and editor tab visibility");
    if (!studioSettings().value(chatbotFullAccessSetting).toBool()) return fail("Save full access for chatbot tools");
    const auto catalog = ProjectManagerDialog::projectCatalog();
    auto *examples = window.findChild<QTreeWidget *>("projectCatalog");
    if (nativePackagePath("shared_demo") != sharedPack || rtcgPackageBackend("shared_demo") != "cpp" ||
        nativePackagePath("cpp").isEmpty() || codePackRoot().isEmpty() ||
        packageExtensionFile("shared_demo", "SharedRelay", "element.ini") != sharedElement.fileName() ||
        !packageExtensionNames("shared_demo").contains("SharedRelay") ||
        !std::any_of(catalog.begin(), catalog.end(), [](const auto &item) {
            return item.toObject().value("id") == "shared_demo";
        }) || !examples || examples->findItems("shared_demo", Qt::MatchExactly).size() != 1)
        return fail("Use additional packs for project templates, examples and code generation");
    if (!run("actionStudioSettings", "studioPreferences", [](QDialog &dialog) {
        dialog.findChild<QListWidget *>("settingsCategories")->setCurrentRow(5);
        auto *directory = dialog.findChild<QLineEdit *>(additionalPacksSetting);
        if (!directory || directory->text().isEmpty()) return false;
        directory->clear();
        return true;
    }) || !nativePackagePath("shared_demo").isEmpty() || !examples->findItems("shared_demo", Qt::MatchExactly).isEmpty())
        return fail("Clear the additional packs directory and refresh examples");

    QFile scheme(temp.filePath("Service.sha"));
    if (!scheme.open(QIODevice::WriteOnly)) return fail("Create statistics scheme");
    scheme.write("Make(cpp)\nAdd(MainForm,1,10,10)\n{\n}\nAdd(Button,2,100,70)\n{\n link(onClick,3:doText,[])\n}\nAdd(Edit,3,200,70)\n{\n}\n");
    scheme.close();
    if (!window.openScheme(scheme.fileName())) return fail("Open statistics scheme");
    auto *editor = projects->currentWidget();
    auto *views = editorViews(editor);
    if (!views->tabBar()->isVisible()) return fail("Newly opened projects use the editor tab preference");
    if (editor->findChild<QSlider *>("zoomSlider")->value() != 135 ||
        editor->findChild<QGraphicsView *>("canvas")->scene()->backgroundBrush().style() != Qt::SolidPattern)
        return fail("Environment preferences applied to scheme");
    auto *source = editor->findChild<QPlainTextEdit *>("sourceEditor");
    action("actionShowSource")->trigger();
    if (views->currentWidget() != editor->findChild<QWidget *>("sourcePage")) return fail("Show source from View menu");
    const auto *gutter = source->findChild<QWidget *>("sourceLineNumbers");
    if (!gutter || !gutter->isVisible() || source->viewport()->x() - gutter->geometry().right() != 17)
        return fail("Source editor line numbers and left margin");
    if (!run("actionStudioSettings", "studioPreferences", [](QDialog &dialog) {
        dialog.findChild<QListWidget *>("settingsCategories")->setCurrentRow(3);
        auto *editorTabs = dialog.findChild<QCheckBox *>("appearance/editorViewTabs");
        if (!editorTabs || !editorTabs->isChecked()) return false;
        editorTabs->setChecked(false);
        return true;
    }) || !views->tabBar()->isHidden() || !initialViews->tabBar()->isHidden() ||
        views->currentWidget() != editor->findChild<QWidget *>("sourcePage"))
        return fail("Hide editor tabs in all open projects without changing the current view");
    action("actionShowDiagram")->trigger();
    if (views->currentWidget() != editor->findChild<QWidget *>("diagramPage")) return fail("Show diagram from View menu");

    if (!run("actionCommandEditor", "commandEditor", [](QDialog &dialog) {
        auto *target = dialog.findChild<QComboBox *>("commandLayoutTarget");
        auto *list = dialog.findChild<QListWidget *>("availableCommands");
        target->setCurrentIndex(target->findData("file"));
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->data(Qt::UserRole) != "actionSchemeStatistics") continue;
            list->setCurrentRow(i);
            dialog.findChild<QPushButton *>("insertCommand")->click();
            return true;
        }
        return false;
    }) || !window.findChild<QMenu *>("fileMenu")->actions().contains(action("actionSchemeStatistics")))
        return fail("Command layout must update the live menu");

    auto *toolbar = window.findChild<QToolBar *>("mainToolbar");
    const auto splitMenu = [&](const char *id) -> QMenu * {
        auto *command = action(id);
        auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(command));
        if (!button || button->popupMode() != QToolButton::MenuButtonPopup || button->defaultAction() != command)
            return nullptr;
        return button->menu();
    };
    auto *debugMenu = splitMenu("actionDebug");
    auto *compilerMenu = splitMenu("actionBuild");
    if (!debugMenu || debugMenu->actions() != QList<QAction *>{action("actionAnimatedDebug")} ||
        !compilerMenu || action("actionDebug")->menu() || action("actionBuild")->menu())
        return fail("Toolbar split buttons must preserve their main commands");

    if (!run("actionCompilers", "compilerSettings", [&](QDialog &dialog) {
        QTimer::singleShot(0, &dialog, [] {
            if (auto *name = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                name->setTextValue("Fixture profile");
                name->accept();
            }
        });
        dialog.findChild<QPushButton *>("addCompilerProfile")->click();
        auto *arguments = dialog.findChild<QPlainTextEdit *>("compilerArguments");
        auto *profile = dialog.findChild<QComboBox *>("compilerProfile");
        if (profile->currentText() != "Fixture profile") return false;
        arguments->setPlainText("-DHIASM_PROFILE_TEST=1");
        dialog.findChild<QPushButton *>("saveCompilerProfile")->click();
        return true;
    }) || !run("actionPackages", "packageCompilerSettings", [](QDialog &dialog) {
        auto *list = dialog.findChild<QListWidget *>("packageCompilers");
        const auto matches = list->findItems("Fixture profile", Qt::MatchExactly);
        if (matches.size() != 1) return false;
        matches.first()->setCheckState(Qt::Checked);
        return true;
    }) || selectedNativeCompiler("cpp").arguments != "-DHIASM_PROFILE_TEST=1") return fail("Compiler profile and package selection");

    const auto showCompilers = [&] {
        compilerMenu->popup(toolbar->mapToGlobal(QPoint(0, toolbar->height())));
        const auto actions = compilerMenu->actions();
        compilerMenu->hide();
        return actions;
    };
    auto compilers = showCompilers();
    if (compilers.size() != 2 || compilers.last()->text() != "Fixture profile" ||
        !compilers.last()->isChecked() || !compilers.last()->font().bold() || compilers.first()->isChecked())
        return fail("The compiler menu must mark the current C++ profile");
    compilers.first()->trigger();
    if (selectedNativeCompiler("cpp").id != "native" || !showCompilers().first()->isChecked())
        return fail("The compiler menu must persist a new C++ profile");

    QFile definition(temp.filePath("Fixture.ini"));
    const QByteArray ini = "\xef\xbb\xbf[About]\r\nAuthor=Before\r\n[Property]\r\n@Value=Example|2|one|a,b\r\n"
                           "[Methods]\r\n*onDone=Done|2|0\r\n[Unknown]\r\nKeep=untouched\r\n";
    if (!definition.open(QIODevice::WriteOnly) || definition.write(ini) != ini.size()) return fail("Create element definition fixture");
    definition.close();
    if (!run("actionElementEditor", "elementDefinitionEditor", [&](QDialog &dialog) {
        QTimer::singleShot(0, &dialog, [&] {
            if (auto *open = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
                open->selectFile(definition.fileName());
                static_cast<QDialog *>(open)->accept();
            }
        });
        dialog.findChild<QPushButton *>("loadElementDefinition")->click();
        auto *author = dialog.findChild<QLineEdit *>("About/Author");
        auto *properties = dialog.findChild<QListWidget *>("propertyMembers");
        auto *methods = dialog.findChild<QListWidget *>("methodMembers");
        if (!author || author->text() != "Before" || properties->count() != 1 || methods->count() != 1) return false;
        author->setText("After");
        author->textEdited(author->text());
        dialog.findChild<QPushButton *>("saveElementDefinition")->click();
        return true;
    }) || !definition.open(QIODevice::ReadOnly) || definition.readAll() != QByteArray(ini).replace("Author=Before", "Author=After"))
        return fail("Element editor must preserve encoding and untouched sections");

    if (!run("actionSchemeStatistics", "schemeStatistics", [](QDialog &dialog) {
        dialog.findChild<QPushButton *>("copySchemeStatistics")->click();
        const auto lines = QApplication::clipboard()->text().split(u'\n');
        return lines.size() == 6 && lines.first().endsWith("\t3") && lines.last().endsWith("\t2");
    })) return fail("Scheme statistics");

    const auto png = temp.filePath("captured.png");
    QTimer::singleShot(0, &window, [&] {
        if (auto *save = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            save->selectFile(png);
            static_cast<QDialog *>(save)->accept();
        }
    });
    action("actionScreenshot")->trigger();
    if (QImage(png).isNull()) return fail("Screenshot must create a readable PNG");

    const auto installation = temp.filePath("legacy");
    const auto elements = installation + "/Elements";
    if (!QDir().mkpath(elements + "/Delphi/conf") || !QDir().mkpath(installation + "/Int") ||
        !QFile::copy(QApplication::applicationDirPath() + "/packs/cpp/elements.db", elements + "/Delphi/Elements.db"))
        return fail("Create test HiAsm 4 package");
    {
        auto catalog = QSqlDatabase::addDatabase("QSQLITE", "compiler-menu-fixture");
        catalog.setDatabaseName(installation + "/Int/hiasm.db");
        if (!catalog.open()) return fail(qPrintable(catalog.lastError().text()));
        QSqlQuery query(catalog);
        const QStringList statements{
            "CREATE TABLE packs(id, codename)", "INSERT INTO packs VALUES(1, 'Delphi')",
            "CREATE TABLE compilers(id, name, ext, path, cmd)",
            "INSERT INTO compilers VALUES(1, 'Delphi', 'dpr', 'dcc32.exe', ''), (2, 'FPC', 'pas', 'fpc.exe', '')",
            "CREATE TABLE pack_compilers(pack_id, cmp_id, active)", "INSERT INTO pack_compilers VALUES(1, 1, 1), (1, 2, 0)",
            "CREATE TABLE projects(pack_id, entry, ext, make)", "INSERT INTO projects VALUES(1, 'MainForm', 'exe', 'make.exe')",
        };
        for (const auto &sql : statements) if (!query.exec(sql)) return fail(qPrintable(query.lastError().text()));
    }
    QSqlDatabase::removeDatabase("compiler-menu-fixture");
    qputenv("HIASM4_ROOTS", installation.toUtf8());
    QFile legacyScheme(temp.filePath("Legacy.sha"));
    const QByteArray legacySource = "Make(delphi)\nAdd(MainForm,1,0,0)\n{\n}";
    if (!legacyScheme.open(QIODevice::WriteOnly) || legacyScheme.write(legacySource) != legacySource.size())
        return fail("Create test Delphi project");
    legacyScheme.close();
    if (!window.openScheme(legacyScheme.fileName())) return fail("Open test Delphi project");
    compilers = showCompilers();
    if (compilers.size() != 2 || compilers.first()->text() != "Delphi" || compilers.last()->text() != "FPC" ||
        !compilers.first()->isChecked() || compilers.last()->isChecked())
        return fail("The compiler menu must list the compilers for the active Delphi project");
    compilers.last()->trigger();
    const auto project = legacyProject("delphi", readSchemeDiagram(QString::fromUtf8(legacySource)));
    if (project.compiler != "fpc.exe" || project.sourceExtension != "pas" || compilerSelection("cpp") != "native" ||
        !showCompilers().last()->isChecked()) return fail("Select FPC for Delphi without changing the C++ profile");
    QFile fasm(temp.filePath("Components.sha"));
    if (!fasm.open(QIODevice::WriteOnly)) return fail("Create test FASM2 project");
    fasm.write("Make(FASM2)\nAdd(MainForm,1,10,10)\n{\n Width=380\n Height=240\n}\n");
    fasm.close();
    if (!window.openScheme(fasm.fileName())) return fail("Open FASM2 project with a shared widget");
    const auto *palette = window.findChild<QScrollArea *>("palette");
    const auto grids = palette->findChildren<QListWidget *>();
    const auto paletteItem = [&](const char *name) -> QPair<QListWidget *, QListWidgetItem *> {
        for (auto *grid : grids) {
            const auto items = grid->findItems(QString::fromLatin1(name), Qt::MatchExactly);
            if (!items.isEmpty() && !items.first()->icon().isNull()) return {grid, items.first()};
        }
        return {};
    };
    for (const auto *name : {"CalendarWidget", "ChildForm", "FTPS_Client", "ArraySum", "VolumeSummator"}) {
        if (!paletteItem(name).first) return fail("Shared FASM2 palette items and icons");
    }
    auto *fasmEditor = qobject_cast<SchemeEditor *>(projects->currentWidget());
    fasmEditor->setFormView(true);
    auto *designer = fasmEditor->findChild<QWidget *>("formDesigner");
    auto *client = designer->findChild<QWidget *>("formClient");
    const auto [calendarGrid, calendarItem] = paletteItem("CalendarWidget");
    calendarGrid->itemClicked(calendarItem);
    QTest::mouseClick(designer, Qt::LeftButton, Qt::NoModifier, client->mapTo(designer, QPoint(27, 35)));
    const auto root = readSchemeDiagram(fasmEditor->source()).layers.first();
    if (root.elements.size() != 2 || root.elements.last().name != "CalendarWidget" ||
        root.elements.last().value("Left") != "27" || root.elements.last().value("Top") != "35" ||
        !designer->findChild<QCalendarWidget *>("control_2"))
        return fail("Click to place the FASM2 calendar on the form");

    fasmEditor->setFormView(false);
    const auto [childGrid, childItem] = paletteItem("ChildForm");
    childGrid->itemDoubleClicked(childItem);
    const auto child = readSchemeDiagram(fasmEditor->source()).layers.first().elements.last();
    if (child.name != "ChildForm" || child.child < 0) return fail("Insert a child form in FASM2");
    fasmEditor->editCompositeComponent();
    fasmEditor->setFormView(true);
    if (fasmEditor->currentLayerIndex() != child.child || !fasmEditor->hasEditableForm())
        return fail("Open the nested FASM2 form editor");
    calendarGrid->itemDoubleClicked(calendarItem);
    const auto nested = readSchemeDiagram(fasmEditor->source()).layers.at(child.child).elements;
    if (nested.size() != 3 || nested.at(0).name != "EditMulti" || nested.at(1).name != "MainForm" ||
        nested.last().name != "CalendarWidget" || !designer->findChild<QCalendarWidget *>(QStringLiteral("control_%1").arg(nested.last().id)))
        return fail("Insert a calendar in the nested FASM2 form editor");

    fasmEditor->setFormView(false);
    fasmEditor->goToParentComponent();
    if (!fasmEditor->insertElement("PolymorphMulti") ||
        readSchemeDiagram(fasmEditor->source()).layers.first().elements.last().childLayers.size() != 2)
        return fail("Insert a polymorphic container in FASM2");
    return 0;
}

int testQuickPanels(const QTemporaryDir &temp) {
    HiasmQtMainWindow window;
    window.show();
    QApplication::processEvents();

    const auto action = [&](const char *name) { return window.findChild<QAction *>(name); };
    auto *tabs = window.findChild<QTabWidget *>("tabs");
    auto *editor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    auto *view = window.findChild<QMenu *>("viewMenu");
    auto *panels = window.findChild<QMenu *>("quickPanelsMenu");
    auto *add = action("actionAddQuickPanel");
    auto *showAll = action("actionShowAllQuickPanels");
    auto *hideAll = action("actionHideAllQuickPanels");
    if (!view || !panels || !add || !showAll || !hideAll ||
        view->actions().last(4) != QList<QAction *>{add, panels->menuAction(), showAll, hideAll})
        return fail("View menu must end with the four panel commands");
    if (!add->isEnabled() || panels->isEnabled() || showAll->isEnabled() || hideAll->isEnabled())
        return fail("Initially, only adding a panel must be enabled");

    const auto create = [&](const QString &name) {
        QTimer::singleShot(0, &window, [name] {
            if (auto *input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                input->setTextValue(name);
                input->accept();
            }
        });
        add->trigger();
        QApplication::processEvents();
        return window.findChild<QToolBar *>(QStringLiteral("quickPanel_") + name);
    };
    auto *first = create("Favorites");
    auto *second = create("Other");
    if (!first || !second || first->isHidden() || second->isHidden() || panels->actions().size() != 2)
        return fail("Creating panels must open them and list them in View");
    panels->actions().first()->trigger();
    if (!first->isHidden() || second->isHidden() || !showAll->isEnabled() || !hideAll->isEnabled())
        return fail("Show panel must toggle only the selected panel");
    showAll->trigger();
    if (first->isHidden() || second->isHidden() || showAll->isEnabled())
        return fail("Show all panels must show both panels");

    QListWidget *grid = nullptr;
    QListWidgetItem *button = nullptr;
    auto *palette = window.findChild<QScrollArea *>("palette");
    for (auto *list : palette->findChildren<QListWidget *>()) {
        const auto matches = list->findItems("Button", Qt::MatchExactly);
        if (!matches.isEmpty() && list->isVisible()) {
            grid = list;
            button = matches.first();
            break;
        }
    }
    if (!button) return fail("Cannot find C++ Button in the palette");
    grid->scrollToItem(button);
    const auto itemPos = grid->visualItemRect(button).center();
    QTimer::singleShot(0, &window, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu) return;
        auto *destination = menu->actions().last()->menu();
        if (!destination) {
            menu->close();
            return;
        }
        menu->setActiveAction(destination->menuAction());
        QTest::keyClick(menu, Qt::Key_Right);
        for (auto *choice : destination->actions()) {
            if (choice->data() != "Favorites") continue;
            destination->setActiveAction(choice);
            QTest::keyClick(destination, Qt::Key_Return);
            return;
        }
        menu->close();
    });
    emit grid->customContextMenuRequested(itemPos);
    if (first->actions().size() != 1 || first->actions().first()->data() != "Button")
        return fail("The Elements context menu must populate the chosen panel");

    auto *canvas = editor->findChild<QGraphicsView *>("canvas");
    if (!canvas) return fail("Scheme canvas is missing");
    first->actions().first()->trigger();
    QTest::mouseClick(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(240, 150));
    if (!editor->source().contains("Add(Button,"))
        return fail("A panel button must arm insertion on the canvas");

    hideAll->trigger();
    if (!first->isHidden() || !second->isHidden() || hideAll->isEnabled())
        return fail("Hide all panels must hide both panels");

    QFile other(temp.filePath("CorePanel.sha"));
    if (!other.open(QIODevice::WriteOnly)) return fail("Cannot create Core test project");
    other.write("Make(_base)\nAdd(hcTplForm,1,10,10)\n{\n}\n");
    other.close();
    if (!window.openScheme(other.fileName()) || !panels->actions().isEmpty())
        return fail("Switching package must hide the previous package's panels");
    auto *coreEditor = tabs->currentWidget();
    auto *core = create("Favorites");
    if (!core || core->isHidden() || core->actions().first()->data().isValid())
        return fail("Core must have an independent panel with the same name");

    tabs->setCurrentWidget(editor);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    first = window.findChild<QToolBar *>("quickPanel_Favorites");
    if (!first || !first->isHidden() || first->actions().first()->data() != "Button" || panels->actions().size() != 2)
        return fail("Returning to C++ must restore its elements and visibility");
    tabs->setCurrentWidget(coreEditor);
    if (panels->actions().size() != 1 || !panels->actions().first()->isChecked())
        return fail("Core panel visibility must remain independent");

    HiasmQtMainWindow reopened;
    auto *restored = reopened.findChild<QToolBar *>("quickPanel_Favorites");
    if (!restored || !restored->isHidden() || restored->actions().first()->data() != "Button")
        return fail("Panel contents and visibility must survive reopening HiAsm");
    return 0;
}

int testPathProperties(const QTemporaryDir &temp) {
    const auto textName = QStringLiteral("текст.txt");
    const auto filePath = temp.filePath(textName);
    QFile text(filePath);
    QFile scheme(temp.filePath("Paths.sha"));
    if (!text.open(QIODevice::WriteOnly) || !scheme.open(QIODevice::WriteOnly) ||
        !QDir(temp.path()).mkdir("locale"))
        return fail("Creating path properties fixture");
    text.close();
    scheme.write("Make(cpp)\nAdd(MainForm,1,10,10)\n{\n}\nAdd(TsExport,2,60,10)\n{\n}\n"
                 "Add(TranslationCatalog,3,100,10)\n{\n}\n");
    scheme.close();
    HiasmQtMainWindow window;
    window.show();
    if (!window.openScheme(scheme.fileName())) return fail("Opening path properties fixture");
    auto *tabs = window.findChild<QTabWidget *>("tabs");
    auto *properties = window.findChild<QTreeWidget *>("properties");
    const auto editor = [&] { return qobject_cast<SchemeEditor *>(tabs->currentWidget()); };
    const auto select = [&](int index) {
        auto *scene = editor()->findChild<QGraphicsView *>("canvas")->scene();
        scene->clearSelection();
        for (auto *item : scene->items())
            if (!item->parentItem() && item->data(0).isValid() && item->data(0).toInt() == index) {
                item->setSelected(true);
                break;
            }
    };
    const auto row = [&](const QString &name) -> QTreeWidgetItem * {
        return properties->findItems(name, Qt::MatchExactly | Qt::MatchRecursive).value(0);
    };
    const auto input = [&](const QString &name) {
        return qobject_cast<QLineEdit *>(properties->itemWidget(row(name), 1));
    };
    const auto mode = [&](const QString &name) -> QComboBox * {
        const auto *parent = row(name);
        return parent ? qobject_cast<QComboBox *>(properties->itemWidget(parent->child(0), 1)) : nullptr;
    };
    const auto toggle = [&](const QString &name, int index) {
        auto *combo = mode(name);
        combo->setCurrentIndex(index);
        combo->activated(index);
        QApplication::processEvents();
    };
    const auto pick = [&](const QString &property, const QString &path, QFileDialog::FileMode expected, bool accept = true) {
        const auto *field = input(property);
        if (!field || field->actions().size() != 1) return false;
        bool opened = false;
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
                opened = dialog->fileMode() == expected;
                if (opened && accept) {
                    dialog->selectFile(path);
                    static_cast<QDialog *>(dialog)->accept();
                }
                if (dialog->result() != QDialog::Accepted) dialog->reject();
            }
        });
        field->actions().first()->trigger();
        QApplication::processEvents();
        return opened;
    };

    select(1);
    if (!mode("FileName") || mode("FileName")->currentText() != "False" ||
        !pick("FileName", filePath, QFileDialog::AnyFile) || input("FileName")->text() != QDir::toNativeSeparators(filePath))
        return fail("Choosing a Unicode file should store an absolute path");
    const auto absoluteSource = editor()->source();
    toggle("FileName", 0);
    if (input("FileName")->text() != QDir::toNativeSeparators("./" + textName))
        return fail("Relative mode should rebase the current value");
    window.findChild<QAction *>("actionUndo")->trigger();
    if (editor()->source() != absoluteSource || mode("FileName")->currentText() != "False")
        return fail("Undo should restore the file path and mode together");
    window.findChild<QAction *>("actionRedo")->trigger();
    auto *field = input("FileName");
    field->setText("manual.ts");
    field->setModified(true);
    QTest::keyClick(field, Qt::Key_Return);
    QApplication::processEvents();
    if (input("FileName")->text() != QDir::toNativeSeparators("./manual.ts"))
        return fail("Manually entered paths should use the current mode");

    select(2);
    if (!mode("NameDir") || mode("NameDir")->currentText() != "False" || !input("NameDir")->text().isEmpty())
        return fail("An empty catalog path should keep its default behavior");
    toggle("NameDir", 0);
    if (!window.saveCurrent()) return fail("Saving the empty path with relative mode enabled");
    HiasmQtMainWindow reopened;
    if (!reopened.openScheme(scheme.fileName())) return fail("Reopening relative path settings");
    const auto *reopenedEditor = qobject_cast<SchemeEditor *>(reopened.findChild<QTabWidget *>("tabs")->currentWidget());
    const auto catalog = readSchemeDiagram(reopenedEditor->source()).layers.first().elements.at(2);
    if (catalog.value("NameDir$Relative") != "1" || catalog.value("NameDir") != "\"\"")
        return fail("An empty relative path preference must survive saving");
    if (!pick("NameDir", temp.filePath("locale"), QFileDialog::Directory) ||
        input("NameDir")->text() != QDir::toNativeSeparators("./locale"))
        return fail("Choosing a folder should honor relative mode");
    const auto relativeSource = editor()->source();
    if (!pick("NameDir", temp.path(), QFileDialog::Directory, false) || editor()->source() != relativeSource)
        return fail("Cancelling the path dialog must leave the scheme unchanged");
    return 0;
}
}

int main(int argc, char **argv) {
    const bool tools = argc >= 2 && QByteArray(argv[1]) == "--tools";
    const bool paths = argc >= 2 && QByteArray(argv[1]) == "--path-properties";
    if (tools || paths) QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return fail("Temporary directory unavailable");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    if (paths) return testPathProperties(temp);
    if (app.arguments().contains("--quick-panels")) return testQuickPanels(temp);
    QTranslator translator;
    if (tools) {
        if (argc >= 3 && translator.load(app.applicationDirPath() + "/src/qt/hiasm_ru.qm")) app.installTranslator(&translator);
#ifdef Q_OS_WIN
        if (argc >= 3) {
            const int id = QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/segoeui.ttf");
            const auto families = QFontDatabase::applicationFontFamilies(id);
            if (!families.isEmpty()) QApplication::setFont(QFont(families.first(), 9));
        }
#endif
        return testToolsMenu(temp, app.arguments().value(2));
    }
    const bool capture = argc >= 2;
    if (capture && translator.load(app.applicationDirPath() + "/src/qt/hiasm_ru.qm"))
        app.installTranslator(&translator);
    if (!capture) {
        const auto openLabel = [] {
            HiasmQtMainWindow window(nullptr, false);
            const auto *action = window.findChild<QAction *>("actionOpen");
            return action ? action->text() : QString();
        };
        if (openLabel() != "Open...") return fail("English application menu");
        if (!translator.load(app.applicationDirPath() + "/src/qt/hiasm_ru.qm") || !app.installTranslator(&translator))
            return fail("Russian application catalog");
        if (!openLabel().startsWith(QStringLiteral("Открыть")) ||
            QCoreApplication::translate("MainWindow", "HiAsm schemes (*.sha)") != QStringLiteral("Схемы HiAsm (*.sha)"))
            return fail("Russian application menu and file filters");
        app.removeTranslator(&translator);
        const auto install = temp.filePath("installation");
        qputenv("HIASM4_ROOTS", install.toUtf8() + ";" + install.toUtf8());
        const auto pack = install + "/Elements/CNET";
        for (const auto &dir : {"conf", "new", "icon", "Example/Examples"})
            if (!QDir().mkpath(pack + "/" + dir)) return fail("Creating fixture package");
        const auto db = app.applicationDirPath() + "/packs/cpp/elements.db";
        if (!QFile::copy(db, pack + "/Elements.db") || !QFile::copy(":/hiasm/logo.png", pack + "/icon/Console.png"))
            return fail("Creating fixture catalog");
        QFile file(pack + "/new/Console.sha");
        if (!file.open(QIODevice::WriteOnly)) return fail("Creating fixture template");
        file.write("Make(CNET)\nAdd(Console,1,0,0)\n{\n Caption=" + QByteArray::fromHex("cff0e8e2e5f2") + "\n}\n");
        file.close();
        if (!QFile::copy(file.fileName(), pack + "/Example/Examples/Sample.sha")) return fail("Creating fixture example");
        {
            auto catalog = QSqlDatabase::addDatabase("QSQLITE", "palette-fixture");
            catalog.setDatabaseName(pack + "/Elements.db");
            if (!catalog.open()) return fail(qPrintable(catalog.lastError().text()));
            QSqlQuery query(catalog);
            if (!query.exec("INSERT INTO elements(name,info,tab,pos) SELECT '*separator','Example subsection',id,99998 FROM groups WHERE name='Widgets'") ||
                !query.exec("INSERT INTO elements(name,info,tab,pos) SELECT 'SampleElement','',id,99999 FROM groups WHERE name='Widgets'"))
                return fail(qPrintable(query.lastError().text()));
        }
        QSqlDatabase::removeDatabase("palette-fixture");
        // The same legacy installation can also contain a native package.
        if (!QDir().mkpath(install + "/Elements/Web/conf") ||
            !QFile::copy(db, install + "/Elements/Web/Elements.db")) return fail("Creating shadow package");
    }
    HiasmQtMainWindow window;
    if (capture) window.findChild<QAction *>("theme_dark")->trigger();
    window.show();
    auto *tabs = window.findChild<QTabWidget *>("tabs");
    auto *create = window.findChild<QAction *>("actionNew");
    auto *manager = window.findChild<QAction *>("actionProjectManager");
    auto *about = window.findChild<QAction *>("actionAbout");
    if (!tabs || !create || !manager || !about)
        return fail("Main window actions or tabs are missing");
    if (!currentEditorUsesTemplate(tabs, ":/hiasm/templates/cpp/MainForm.sha"))
        return fail("The initial tab must use the default package template");
    if (!hasLocalizedPalette(window, QStringLiteral("Виджеты"), QStringLiteral("Rush-Контролы"), QStringLiteral("Надпись")))
        return fail("Russian package palette");
    if (!capture) {
        auto settings = studioSettings();
        settings.setValue("appearance/language", "en");
        HiasmQtMainWindow english;
        const bool localized = hasLocalizedPalette(english, "Widgets", "Rush Controls", "Label");
        settings.remove("appearance/language");
        if (!localized) return fail("English package palette");
    }

    auto *editMenu = window.findChild<QMenu *>("editMenu");
    auto *undo = window.findChild<QAction *>("actionUndo");
    auto *redo = window.findChild<QAction *>("actionRedo");
    if (!editMenu || !undo || !redo || editMenu->actions().mid(0, 2) != QList<QAction *>{undo, redo} ||
        !window.menuBar()->actions().contains(editMenu->menuAction()) || undo->isEnabled() || redo->isEnabled())
        return fail("The Edit menu must show disabled Undo and Redo for a fresh scheme");

    auto *catalog = window.findChild<QTreeWidget *>("projectCatalog");
    if (window.dockCount() != 9 || !catalog || catalog->topLevelItemCount() < 4)
        return fail("Workspace docks and package examples must be available");
    for (const auto *name : {"Core", "cpp", "fasm2", "web", "modules"}) {
        const auto packages = catalog->findItems(QString::fromLatin1(name), Qt::MatchExactly);
        if (packages.size() != 1 || packages.first()->childCount() != 2 ||
            packages.first()->child(0)->text(0) != "English" ||
            packages.first()->child(1)->text(0) != QStringLiteral("Русский"))
            return fail("The project catalog must show both languages for each built-in package");
    }
    auto *buildMode = window.findChild<QComboBox *>("buildMode");
    if (!buildMode || !buildMode->isEnabled() || buildMode->currentIndex() != 0)
        return fail("Default C++ build mode");
    buildMode->activated(1);
    auto *initial = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    if (!initial || !initial->source().contains("BuildMode=1")) return fail("Build setting must update the scheme");
    if (!undo->isEnabled() || redo->isEnabled()) return fail("A scheme edit must enable Undo");
    undo->trigger();
    if (!currentEditorUsesTemplate(tabs, ":/hiasm/templates/cpp/MainForm.sha") ||
        undo->isEnabled() || !redo->isEnabled())
        return fail("Undo must restore the scheme and enable Redo");
    initial->setFormView(true);
    redo->trigger();
    if (!initial->source().contains("BuildMode=1") || !undo->isEnabled() || redo->isEnabled())
        return fail("Redo in the form editor must restore the same scheme edit");
    undo->trigger();
    initial->setFormView(false);
    if (!capture)
        if (const auto *error = testEditCommands(window, tabs, temp)) return fail(error);

    bool cancelled = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            auto *packs = dialog->findChild<QListWidget *>("packs");
            auto *projects = dialog->findChild<QListWidget *>("projects");
            auto *splitter = dialog->findChild<QSplitter *>("splitter");
            if (dialog->parentWidget() == &window && dialog->objectName() == "ProjectManager" &&
                packs && packs->currentItem() && packs->currentItem()->data(Qt::UserRole) == "cpp" && projects && projects->currentRow() == 1 &&
                splitter && splitter->orientation() == Qt::Vertical) {
                const auto height = projects->height();
                dialog->resize(dialog->width(), dialog->height() + 120);
                app.processEvents();
                cancelled = projects->height() > height;
            }
            dialog->reject();
        }
    });
    manager->trigger();
    if (!cancelled || tabs->count() != 1)
        return fail("Cancelling the project manager must preserve the tabs");

    const struct {
        const char *packId;
        int projectRow;
        QString templatePath;
    } projectCases[] = {
        {"cpp", 0, ":/hiasm/templates/cpp/Entry.sha"},
        {"cpp", 1, ":/hiasm/templates/cpp/MainForm.sha"},
        {"_base", 0, ":/hiasm/templates/_base/hcTplForm.sha"},
        {"_base", 1, ":/hiasm/templates/_base/hcTplDialog.sha"},
        {"fasm2", 0, nativeFasm2Package() + "/new/MainForm.sha"}
    };
    for (const auto &project : projectCases) {
        const int previousCount = tabs->count();
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                auto *packs = dialog->findChild<QListWidget *>("packs");
                auto *projects = dialog->findChild<QListWidget *>("projects");
                auto *buttons = dialog->findChild<QDialogButtonBox *>("buttons");
                if (packs && projects && buttons) {
                    for (int i = 0; i < packs->count(); ++i)
                        if (packs->item(i)->data(Qt::UserRole) == project.packId) packs->setCurrentRow(i);
                    if (QByteArray(project.packId) == "fasm2" && projects->count() != 1) {
                        dialog->reject();
                        return;
                    }
                    projects->setCurrentRow(project.projectRow);
                    if (auto *ok = buttons->button(QDialogButtonBox::Ok); ok && ok->isEnabled()) {
                        ok->click();
                        return;
                    }
                }
                dialog->reject();
            }
        });
        create->trigger();
        if (tabs->count() != previousCount + 1 ||
            !currentEditorUsesTemplate(tabs, project.templatePath))
            return fail(qPrintable(project.templatePath));
    }
    const auto lastTab = tabs->currentIndex();
    if (undo->isEnabled() || redo->isEnabled()) return fail("Each scheme must have its own edit history");
    tabs->setCurrentWidget(initial);
    if (undo->isEnabled() || !redo->isEnabled()) return fail("Switching tabs must restore the active edit history");
    tabs->setCurrentIndex(lastTab);

    bool external = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        auto *packs = dialog->findChild<QListWidget *>("packs");
        auto *projects = dialog->findChild<QListWidget *>("projects");
        auto *ok = dialog->findChild<QDialogButtonBox *>("buttons")->button(QDialogButtonBox::Ok);
        const auto cnet = packs->findItems("HiAsm 4: cnet", Qt::MatchExactly);
        if (cnet.size() == 1 && packs->findItems("HiAsm 4: web", Qt::MatchExactly).isEmpty()) {
            packs->setCurrentItem(cnet.first());
            const auto console = projects->findItems("Console", Qt::MatchExactly);
            external = !ok->isEnabled() && projects->currentRow() < 0 && console.size() == 1 &&
                !console.first()->icon().pixmap(20).isNull() &&
                !dialog->findChild<QPlainTextEdit *>("description")->toPlainText().isEmpty();
            if (external && capture) {
                app.processEvents();
                external = dialog->grab().save(app.arguments().at(1));
                std::printf("%d packages, %d cnet templates\n", packs->count(), projects->count());
            }
            if (external) {
                projects->setCurrentItem(console.first());
                ok->click();
                return;
            }
        }
        dialog->reject();
    });
    create->trigger();
    auto *externalEditor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    if (!external || !externalEditor || externalEditor->packName() != "cnet" ||
        !externalEditor->fileName().isEmpty() || (!capture && !externalEditor->source().contains(QStringLiteral("Привет"))))
        return fail("Opening an external template as a new scheme");
    auto *palette = window.findChild<QDockWidget *>("paletteDock")->findChild<QListWidget *>();
    if (!palette || !palette->count()) return fail("Loading the external package palette");
    if (!capture) {
        auto *paletteDock = window.findChild<QDockWidget *>("paletteDock");
        const auto sections = paletteDock->findChildren<QToolButton *>("paletteSection");
        const auto subsection = std::find_if(sections.cbegin(), sections.cend(),
            [](const auto *button) { return button->text() == "Example subsection"; });
        if (subsection == sections.cend()) return fail("Legacy palette must render a subsection");
        QListWidget *sectionGrid = nullptr;
        for (auto *grid : paletteDock->findChildren<QListWidget *>()) {
            if (!grid->findItems("*separator", Qt::MatchExactly).isEmpty()) return fail("Subsection offered as an element");
            if (!grid->findItems("SampleElement", Qt::MatchExactly).isEmpty()) sectionGrid = grid;
        }
        if (!sectionGrid || sectionGrid->isHidden()) return fail("Subsection must contain elements");
        (*subsection)->click();
        if (!sectionGrid->isHidden()) return fail("Subsection must collapse");
    }

    window.findChild<QAction *>("actionBuild")->trigger();
    const auto *errors = window.findChild<QTreeWidget *>("errors");
    if (errors->topLevelItemCount() != 1 || !errors->topLevelItem(0)->text(2).contains("cnet"))
        return fail("Missing build configuration diagnostic for the external project");

    QFile malformed(temp.filePath("malformed.sha"));
    if (!malformed.open(QIODevice::WriteOnly)) return fail("Creating invalid scheme");
    malformed.write("Make(cpp)\nAdd(MainForm,1,0,0)\n{\nAdd(Label,2,0,0)\n");
    malformed.close();
    if (!window.openScheme(malformed.fileName())) return fail("Opening invalid scheme for diagnosis");
    window.findChild<QAction *>("actionBuild")->trigger();
    if (errors->topLevelItemCount() != 1 || errors->topLevelItem(0)->text(1).isEmpty())
        return fail("Syntax error must identify a line");
    auto *currentErrors = window.findChild<QTreeWidget *>("errors");
    currentErrors->itemActivated(currentErrors->topLevelItem(0), 0);
    auto *source = tabs->currentWidget()->findChild<QPlainTextEdit *>("sourceEditor");
    if (!source || !source->isVisible()) return fail("Activating a diagnostic must open the scheme source");
    if (const auto *error = testErrorSelection(*currentErrors)) return fail(error);
    auto *repo = window.findChild<QTreeWidget *>("repositoryTree");
    if (!repo || repo->findItems("malformed.sha", Qt::MatchExactly | Qt::MatchRecursive).size() != 1)
        return fail("The repository tree must follow the current project");

    if (!capture && !QStandardPaths::findExecutable("git").isEmpty()) {
        // The test repository is independent of command-scoped Git configuration.
        qputenv("GIT_CONFIG_COUNT", "0");
        auto *actions = window.findChild<QPushButton *>("repositoryActions");
        auto *log = window.findChild<QPlainTextEdit *>("repositoryOutput");
        const auto trigger = [&](const QString &label) {
            for (auto *action : actions->menu()->actions()) {
                if (action->text() != label) continue;
                action->trigger();
                QElapsedTimer timer;
                timer.start();
                while (!actions->isEnabled() && timer.elapsed() < 5000) {
                    app.processEvents();
                    QThread::msleep(10);
                }
                return actions->isEnabled() && log->toPlainText().contains("Process exited with code 0.");
            }
            return false;
        };
        if (!trigger("Create Git repository") || !QFileInfo(temp.filePath(".git")).isDir() ||
            !trigger("Status") || !log->toPlainText().contains("?? malformed.sha"))
            return fail(qPrintable(log->toPlainText()));
    }

    const auto dockState = window.saveState();
    for (auto *dock : window.findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        const auto vertical = [dock] { return dock->features().testFlag(QDockWidget::DockWidgetVerticalTitleBar); };
        if (vertical() != (window.dockWidgetArea(dock) == Qt::BottomDockWidgetArea))
            return fail("Initial dock title orientation");
        window.addDockWidget(Qt::BottomDockWidgetArea, dock);
        if (!vertical()) return fail("Bottom dock title must be vertical");
        dock->setFloating(true);
        if (vertical()) return fail("Floating dock title must be horizontal");
        dock->setFloating(false);
        if (!vertical()) return fail("Dock title must become vertical when docked again");
        for (auto area : {Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea}) {
            window.addDockWidget(area, dock);
            if (vertical()) return fail("Side dock title must be horizontal");
        }
    }
    if (!window.restoreState(dockState)) return fail("Restoring original dock layout");
    for (auto *dock : window.findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (dock->features().testFlag(QDockWidget::DockWidgetVerticalTitleBar) !=
            (window.dockWidgetArea(dock) == Qt::BottomDockWidgetArea))
            return fail("Restored dock title orientation");
    window.findChild<QDockWidget *>("terminalDock")->raise();
    app.processEvents();
    auto *terminalTabs = window.findChild<QTabWidget *>("terminalTabs");
    auto *shells = window.findChild<QComboBox *>("terminalShell");
    auto *add = window.findChild<QToolButton *>("addTerminalTab");
    if (!terminalTabs || terminalTabs->tabPosition() != QTabWidget::South || terminalTabs->count() != 1 ||
        !shells || !add || !terminalTabs->cornerWidget(Qt::BottomRightCorner)->isAncestorOf(add))
        return fail("Missing terminal tabs or bottom profile selector");
    const auto send = [](QPlainTextEdit *session, const QString &command) {
        session->moveCursor(QTextCursor::End);
        QKeyEvent type(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, command);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(session, &type);
        QApplication::sendEvent(session, &enter);
    };
    const auto waitFor = [&app](auto ready) {
        QElapsedTimer timer;
        timer.start();
        while (!ready() && timer.elapsed() < 3500) {
            app.processEvents();
            QThread::msleep(10);
        }
        return ready();
    };
    QStringList profiles{"cmd", "Windows PowerShell", "PowerShell 7", "sh"};
    if (!profiles.contains(terminalTabs->tabText(0))) profiles.prepend(terminalTabs->tabText(0));
    const auto distro = qEnvironmentVariable("HIASM_TEST_WSL");
    if (!distro.isEmpty()) {
        const auto label = "WSL: " + distro;
        if (!waitFor([&] { return shells->findText(label) >= 0; })) return fail("Missing installed WSL profile");
        profiles.append(label);
    }
    for (const auto &name : profiles) {
        const auto profile = shells->findText(name);
        if (profile < 0) continue;
        if (terminalTabs->tabText(0) == name) {
            terminalTabs->setCurrentIndex(0);
        } else {
            const int count = terminalTabs->count();
            shells->setCurrentIndex(profile);
            add->click();
            if (terminalTabs->count() != count + 1) return fail("New shell must open a separate tab");
        }
        auto *session = qobject_cast<QPlainTextEdit *>(terminalTabs->currentWidget());
        if (!session || terminalTabs->tabText(terminalTabs->currentIndex()) != name)
            return fail("The shell needs its own console");
        if (!waitFor([&] { return !session->isReadOnly(); })) return fail("The shell must start");
        if (name == "cmd") {
            send(session, "set HIASM_TEST=terminal");
            send(session, "echo %HIASM_TEST%-works");
        } else if (name != "Windows PowerShell" && name != "PowerShell 7") {
            send(session, "HIASM_TEST=terminal");
            send(session, "echo \"$HIASM_TEST-works\"");
        } else {
            send(session, "$hiasmTest = 'terminal-'");
            send(session, "$hiasmTest + 'works'");
        }
        if (!waitFor([&] { return session->toPlainText().contains("terminal-works\n"); })) {
            std::fprintf(stderr, "%s: %s\n", qPrintable(name), qPrintable(session->toPlainText()));
            return fail("Shell must execute commands and retain session state");
        }
        if (name.startsWith("WSL: ")) {
            send(session, "pwd");
            if (!waitFor([&] { return session->toPlainText().contains(QFileInfo(temp.path()).fileName()); }))
                return fail("WSL shell must start in the project directory");
        }
    }
    if (terminalTabs->count() == 1) add->click();
    if (terminalTabs->count() < 2) return fail("Multiple shell sessions must coexist");
    if (argc >= 3) {
        terminalTabs->setCurrentIndex(0);
        app.processEvents();
        if (!window.grab().save(app.arguments().at(2))) return fail("Could not save terminal snapshot");
    }
    auto *first = qobject_cast<QPlainTextEdit *>(terminalTabs->widget(0));
    const auto transcript = first->toPlainText();
    first->selectAll();
    QKeyEvent erase(QEvent::KeyPress, Qt::Key_Backspace, Qt::ControlModifier);
    QApplication::sendEvent(first, &erase);
    if (first->toPlainText() != transcript) return fail("Shell input must protect the output");
    first->moveCursor(QTextCursor::End);
    QKeyEvent previous(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
    QApplication::sendEvent(first, &previous);
    if (first->toPlainText() == transcript || !first->toPlainText().startsWith(transcript))
        return fail("Shell history must recall a command in the input area");
    QKeyEvent next(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QApplication::sendEvent(first, &next);
    if (first->toPlainText() != transcript) return fail("Shell history must restore the draft");
    QPointer<QWidget> closing(terminalTabs->widget(1));
    terminalTabs->tabCloseRequested(1);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    if (closing || first->findChild<QProcess *>()->state() == QProcess::NotRunning)
        return fail("Closing a shell tab must leave other sessions running");
    send(first, "exit 0");
    if (!waitFor([&] { return first->isReadOnly() && first->findChild<QProcess *>()->state() == QProcess::NotRunning; }))
        return fail("An exited shell must stop accepting input");

    if (!capture) {
        const auto packs = catalog->findItems("CNET", Qt::MatchFixedString);
        if (packs.size() != 1) return fail("Legacy package examples must appear in the catalog");
        packs.first()->setExpanded(true);
        auto *folder = packs.first()->child(0);
        if (!folder || folder->text(0) != "Examples") return fail("Catalog directory tree");
        folder->setExpanded(true);
        auto *example = folder->child(0);
        if (!example) return fail("Catalog example is missing");
        catalog->itemActivated(example, 0);
        const auto *selected = qobject_cast<SchemeEditor *>(tabs->currentWidget());
        if (!selected || !selected->fileName().endsWith("/Examples/Sample.sha") ||
            !isInLegacyInstallation(selected->fileName())) return fail("Opening a legacy example from the catalog");
    }

    bool aboutLoaded = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            auto *logo = dialog->findChild<QLabel *>("logo");
            auto *license = dialog->findChild<QPlainTextEdit *>("licenseText");
            aboutLoaded = dialog->objectName() == "AboutDialog" && logo && !logo->pixmap().isNull() &&
                license && license->isReadOnly() && !license->toPlainText().isEmpty();
            dialog->reject();
        }
    });
    about->trigger();
    if (!aboutLoaded)
        return fail("The About dialog must show the bundled logo and license");
}
