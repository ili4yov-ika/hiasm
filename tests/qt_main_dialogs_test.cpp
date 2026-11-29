#include "main_window.h"
#include "package_paths.h"
#include "scheme_editor.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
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
#include <QThread>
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
    if (ids != QStringList{"actionStudioSettings", "actionCommandEditor", "actionCompilers", "actionPackages",
                           "actionElementEditor", "actionSchemeStatistics", "actionScreenshot"}) return fail("Tools menu order");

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
    if (!run("actionStudioSettings", "studioPreferences", [](QDialog &dialog) {
        auto *categories = dialog.findChild<QListWidget *>("settingsCategories");
        if (!categories || categories->count() != 7) return false;
        categories->setCurrentRow(1);
        auto *zoom = dialog.findChild<QSpinBox *>("editor/initialZoom");
        auto *grid = dialog.findChild<QCheckBox *>("editor/grid");
        if (!zoom || !grid) return false;
        zoom->setValue(135);
        grid->setChecked(false);
        return true;
    })) return fail("Environment settings dialog");

    QFile scheme(temp.filePath("Service.sha"));
    if (!scheme.open(QIODevice::WriteOnly)) return fail("Create statistics scheme");
    scheme.write("Make(cpp)\nAdd(MainForm,1,10,10)\n{\n}\nAdd(Button,2,100,70)\n{\n link(onClick,3:doText,[])\n}\nAdd(Edit,3,200,70)\n{\n}\n");
    scheme.close();
    if (!window.openScheme(scheme.fileName())) return fail("Open statistics scheme");
    auto *editor = window.findChild<QTabWidget *>("tabs")->currentWidget();
    if (editor->findChild<QSlider *>("zoomSlider")->value() != 135 ||
        editor->findChild<QGraphicsView *>("canvas")->scene()->backgroundBrush().style() != Qt::SolidPattern)
        return fail("Environment preferences applied to scheme");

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
    return 0;
}
}

int main(int argc, char **argv) {
    const bool tools = argc >= 2 && QByteArray(argv[1]) == "--tools";
    if (tools) QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return fail("Temporary directory unavailable");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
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

    auto *editMenu = window.findChild<QMenu *>("editMenu");
    auto *undo = window.findChild<QAction *>("actionUndo");
    auto *redo = window.findChild<QAction *>("actionRedo");
    if (!editMenu || !undo || !redo || editMenu->actions().mid(0, 2) != QList<QAction *>{undo, redo} ||
        !window.menuBar()->actions().contains(editMenu->menuAction()) || undo->isEnabled() || redo->isEnabled())
        return fail("The Edit menu must show disabled Undo and Redo for a fresh scheme");

    auto *catalog = window.findChild<QTreeWidget *>("projectCatalog");
    if (window.dockCount() != 8 || !catalog || catalog->topLevelItemCount() < 4)
        return fail("Workspace docks and package examples must be available");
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
        const char *templatePath;
    } projectCases[] = {
        {"cpp", 0, ":/hiasm/templates/cpp/Entry.sha"},
        {"cpp", 1, ":/hiasm/templates/cpp/MainForm.sha"},
        {"_base", 0, ":/hiasm/templates/_base/hcTplForm.sha"},
        {"_base", 1, ":/hiasm/templates/_base/hcTplDialog.sha"}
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
            !currentEditorUsesTemplate(tabs, QString::fromLatin1(project.templatePath)))
            return fail(project.templatePath);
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
