#include "main_window.h"
#include "array_editor.h"
#include "appearance.h"
#include "property_image_editor.h"
#include "../RTCG/CGTShare.h"
#include "../RTCG/fasm2_elements.h"
#include "../../packs/cpp/qt/widget_theme_colors.h"
#include <QPainter>
#include "element_config.h"
#include "example_build_windows.h"
#include "form_canvas.h"
#include "package_paths.h"
#include "package_manifest.h"
#include "mcp_server.h"
#include "chatbot_panel.h"
#include <QLocalServer>
#include <QUuid>
#include "package_ports.h"
#include "path_property.h"
#include "legacy_build.h"
#include "workspace_panels.h"
#include <QListWidget>
#include <QStyledItemDelegate>
#include <QToolButton>
#include "project_type.h"
#include "project_manager_dialog.h"
#include "scheme_editor.h"
#include "ui_AboutDialog.h"

#include <QAction>
#include <QActionGroup>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QPointer>
#include <cmath>
#include <QSettings>
#include <QShortcut>
#include <QStyleHints>
#include <QStyleFactory>
#include <QCloseEvent>
#include <QColorDialog>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QKeyEvent>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QTimer>
#include <QIntValidator>
#include <QDoubleValidator>
#include <QLocale>
#include <QSignalBlocker>
#include <QScrollBar>
#include <QSyntaxHighlighter>
#include <QFontDatabase>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTabBar>
#include <QToolTip>
#include <QDockWidget>
#include <QDir>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QStringConverter>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QUrl>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <memory>

namespace {
class StringsHighlighter final : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

    void setLanguage(int language) {
        language_ = language;
        rehighlight();
    }

protected:
    void highlightBlock(const QString &text) override {
        if (!language_) return;
        static const QRegularExpression literals(QStringLiteral(R"rx("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\b[0-9]+(?:\.[0-9]+)?\b)rx"));
        static const QRegularExpression keywords(QStringLiteral(
            R"(\b(if|else|elseif|then|for|while|do|end|begin|func|function|procedure|class|return|var|let|const|int|void|auto|true|false|null|select|from|where|insert|update|delete|Make|Add|link|BEGIN_SDK|END_SDK)\b)"),
            QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression ini(QStringLiteral(R"(^\s*(\[[^\]]+\]|[^=;#]+(?==)))"));
        static const QRegularExpression comments[] = {
            QRegularExpression(), QRegularExpression("//.*"), QRegularExpression("//.*|\\{.*\\}"),
            QRegularExpression("//.*|#.*"), QRegularExpression("'.*"), QRegularExpression("//.*"),
            QRegularExpression(";.*"), QRegularExpression("//.*"), QRegularExpression("^\\s*\\*.*"),
            QRegularExpression("--.*|#.*"), QRegularExpression("^\\s*[;#].*")
        };
        const auto apply = [&](const QRegularExpression &pattern, const QColor &color, bool bold = false) {
            QTextCharFormat format;
            format.setForeground(color);
            if (bold) format.setFontWeight(QFont::Bold);
            auto matches = pattern.globalMatch(text);
            while (matches.hasNext()) {
                const auto match = matches.next();
                setFormat(int(match.capturedStart()), int(match.capturedLength()), format);
            }
        };
        const bool dark = QApplication::palette().color(QPalette::Base).lightness() < 128;
        apply(language_ == 10 ? ini : keywords, dark ? QColor("#8ab4f8") : QColor("#17428a"), true);
        apply(literals, dark ? QColor("#f2ba87") : QColor("#973b20"));
        apply(comments[language_], dark ? QColor("#9ecb99") : QColor("#46733f"));
    }

private:
    int language_ = 0;
};

QColor propertyColor(QString value, const QPalette &palette) {
    value = value.trimmed();
    const bool delphiName = value.startsWith("cl", Qt::CaseInsensitive);
    if (delphiName) value.remove(0, 2);
    if (value.compare("BtnFace", Qt::CaseInsensitive) == 0) return palette.color(QPalette::Button);
    if (value.compare("BtnText", Qt::CaseInsensitive) == 0) return palette.color(QPalette::ButtonText);
    if (value.compare("Window", Qt::CaseInsensitive) == 0) return palette.color(QPalette::Base);
    if (value.compare("WindowText", Qt::CaseInsensitive) == 0) return palette.color(QPalette::Text);
    if (value.compare("Highlight", Qt::CaseInsensitive) == 0) return palette.color(QPalette::Highlight);
    if (value.compare("HighlightText", Qt::CaseInsensitive) == 0) return palette.color(QPalette::HighlightedText);
    if (delphiName && value.compare("Green", Qt::CaseInsensitive) == 0) return QColor(0, 128, 0);
    const auto named = QColor::fromString(value.toLower());
    if (named.isValid()) return named;
    bool ok = false;
    const auto bgr = value.startsWith(u'$') ? value.mid(1).toLongLong(&ok, 16) : value.toLongLong(&ok);
    if (ok && bgr >= 0 && bgr <= 0xffffff) return QColor(bgr & 255, (bgr >> 8) & 255, (bgr >> 16) & 255);
    return palette.color(QPalette::Window);
}

class PaletteIconDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override {
        QStyledItemDelegate::initStyleOption(option, index);
        if (!parent()->property("showCaptions").toBool()) {
            if (!option->icon.isNull()) option->text.clear();
            else option->text = option->text.left(3);
        }
    }
};

class PaletteGrid final : public QListWidget {
public:
    explicit PaletteGrid(QWidget *parent, bool captions = false) : QListWidget(parent) {
        setViewMode(QListView::IconMode);
        setMovement(QListView::Static);
        setResizeMode(QListView::Adjust);
        setIconSize(QSize(24, 24));
        setProperty("showCaptions", captions);
        setGridSize(captions ? QSize(95, 48) : QSize(32, 32));
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setItemDelegate(new PaletteIconDelegate(this));
        auto policy = QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setDragEnabled(true);
        setDragDropMode(QAbstractItemView::DragOnly);
        setDefaultDropAction(Qt::CopyAction);
    }
    int heightForWidth(int width) const override {
        const int columns = qMax(1, width / gridSize().width());
        return ((count() + columns - 1) / columns) * gridSize().height();
    }
    QSize minimumSizeHint() const override { return gridSize(); }
    QSize sizeHint() const override { return {160, heightForWidth(160)}; }

protected:
    QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override {
        auto *mime = new QMimeData;
        if (items.size() == 1) mime->setData(FormCanvas::elementMime, items.first()->text().toUtf8());
        return mime;
    }
};

const char *kUntitled = "Untitled.sha";

void applyTheme(const QString &mode) {
    FormCanvas::rememberApplicationStyle();
    const auto system = QGuiApplication::styleHints()->colorScheme();
    const bool dark = mode == "dark" || (mode == "system" && system == Qt::ColorScheme::Dark);
    if (qApp->style()->objectName() != "fusion") QApplication::setStyle("Fusion");
    QApplication::setPalette(themePalette(qApp->style()->standardPalette(), dark, mode == "light"));
}

QString trMain(const char *text) {
    return QCoreApplication::translate("MainWindow", text);
}

bool nonLocalPath(const QUrl &url) {
    // A drive letter is not a URL scheme.
    return url.scheme().size() > 1 && !url.isLocalFile();
}

QString localPath(const QString &path) {
    const QUrl url(path);
    return QDir::fromNativeSeparators(url.isLocalFile() ? url.toLocalFile() : PathProperty::normalizedRelativePath(path));
}

std::optional<QString> formattedPropertyPath(const QString &path, const QDir &base, bool relative) {
    if (path.isEmpty()) return QString();
    if (nonLocalPath(QUrl(path))) return relative ? std::nullopt : std::optional<QString>(path);
    const auto full = QDir::cleanPath(base.absoluteFilePath(localPath(path)));
    if (!relative) return QDir::toNativeSeparators(full);
    auto result = base.relativeFilePath(full);
    if (QDir::isAbsolutePath(result)) return std::nullopt;
    if (result != "." && result != ".." && !result.startsWith("../")) result.prepend("./");
    return QDir::toNativeSeparators(result);
}

SchemeFileFormat schemeFileFormat(const QByteArray &contents) {
    SchemeFileFormat format;
    const auto firstBreak = contents.indexOf('\r');
    const auto firstLf = contents.indexOf('\n');
    if (firstBreak >= 0 && (firstLf < 0 || firstBreak < firstLf))
        format.lineEnding = firstLf == firstBreak + 1 ? "\r\n" : "\r";
    format.utf8Bom = contents.startsWith("\xef\xbb\xbf");
    format.windows1251 = !contents.isValidUtf8();
    return format;
}

bool writeSchemeFile(const QString &path, const QByteArray &contents) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
}
}

HiasmQtMainWindow::HiasmQtMainWindow(QWidget *parent, bool restoreSession) : QMainWindow(parent) {
    ui_.setupUi(this);
    createActions();
    createDocks();
    connect(ui_.tabs, &QTabWidget::tabCloseRequested, this, &HiasmQtMainWindow::closeEditor);
    connect(ui_.tabs, &QTabWidget::currentChanged, this, [this] {
        updateWindowTitle();
        updateEditActions();
        updateProperties();
        updatePalette();
        updateProjectPanels();
    });

    createMenus();
    qApp->installEventFilter(this);
    ui_.tabs->tabBar()->setMouseTracking(true);
    initializeCommandLayouts();
    autosave_ = new QTimer(this);
    connect(autosave_, &QTimer::timeout, this, [this] {
        if (process_) return;
        const auto settings = studioSettings();
        const auto folder = settings.value("general/autosaveFolder").toString().trimmed();
        const bool activeOnly = settings.value("general/autosaveActiveOnly", false).toBool();
        if (!folder.isEmpty() && (isInLegacyInstallation(folder) || !QDir().mkpath(folder))) {
            statusBar()->showMessage(trMain("Could not create the autosave folder."), 5000);
            return;
        }
        for (int i = 0; i < ui_.tabs->count(); ++i) {
            auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i));
            if (!editor || (activeOnly && editor != currentEditor()) || !editor->document()->isModified()) continue;
            if (folder.isEmpty()) {
                if (!editor->fileName().isEmpty() && !isInLegacyInstallation(editor->fileName()))
                    saveEditor(editor, editor->fileName());
                continue;
            }
            auto id = editor->property("autosaveId").toString();
            if (id.isEmpty()) {
                id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                editor->setProperty("autosaveId", id);
            }
            const auto name = QFileInfo(editor->fileName()).completeBaseName();
            const auto path = QDir(folder).filePath((name.isEmpty() ? QStringLiteral("Project") : name) + '-' + id + ".sha");
            if (!writeSchemeFile(path, editor->encodedSource()))
                statusBar()->showMessage(trMain("Could not write an autosave copy."), 5000);
        }
    });
    updateStudioPreferences();
    statusBar()->showMessage(trMain("Ready"));
    if (restoreSession) restoreStudioSession();
    const auto settings = studioSettings();
    if (!ui_.tabs->count() && (!restoreSession || settings.value("general/newOnStartup", true).toBool()))
        createFromTemplate(QStringLiteral(":/hiasm/templates/cpp/MainForm.sha"));
    if (restoreSession && settings.value("general/startupLog", false).toBool()) {
        ui_.debugOutput->appendPlainText(trMain("Startup restored %1 scheme(s).").arg(editorCount()));
        ui_.debugOutput->appendPlainText(trMain("Package folders") + u'\n' + nativePackRoots().join(u'\n'));
    }
}

void HiasmQtMainWindow::createActions() {
    ui_.mainToolbar->setIconSize(QSize(20,20));
    for (auto *action : ui_.mainToolbar->actions()) {
        if (action->isSeparator() || !action->icon().isNull()) continue;
        const auto name = action->objectName().mid(6).toLower();
        action->setIcon(QIcon(":/hiasm/actions/" + name + ".png"));
    }
    connect(ui_.actionShowDiagram, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->showDiagram();
    });
    connect(ui_.actionShowSource, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->showSource();
    });
    connect(ui_.actionFormEdit, &QAction::triggered, this, [this](bool enabled) {
        if (auto *editor = currentEditor()) editor->setFormView(enabled);
    });
    connect(ui_.viewMenu, &QMenu::aboutToShow, this, [this] {
        const auto *editor = currentEditor();
        ui_.actionExternalFormEdit->setVisible(editor && editor->packName() == "delphi");
        ui_.actionExternalFormEdit->setEnabled(editor && editor->externalFormAvailable());
    });
    connect(ui_.actionExternalFormEdit, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->openExternalForm();
    });
    const QPair<QAction *, FormCanvas::Binding> bindings[] = {
        {ui_.actionBindEdges, FormCanvas::BindEdges}, {ui_.actionBindCenter, FormCanvas::BindCenter},
        {ui_.actionBindPadding, FormCanvas::BindPadding}
    };
    const auto enabledBindings = FormCanvas::bindings();
    for (const auto &[action, binding] : bindings) {
        action->setChecked(enabledBindings.testFlag(binding));
        connect(action, &QAction::toggled, this, [mode = binding](bool enabled) { FormCanvas::setBinding(mode, enabled); });
    }
    connect(ui_.actionParentComponent, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->goToParentComponent();
    });
    connect(ui_.actionEditComponent, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->editCompositeComponent();
    });
    saveAction_ = ui_.actionSave;
    connect(saveAction_, &QAction::triggered, this, &HiasmQtMainWindow::saveScheme);
    connect(ui_.actionSaveAs, &QAction::triggered, this, &HiasmQtMainWindow::saveCurrentAs);
    closeAction_ = ui_.actionClose;
    connect(closeAction_, &QAction::triggered, this, &HiasmQtMainWindow::closeCurrent);
    ui_.actionUndo->setShortcuts(QKeySequence::Undo);
    ui_.actionRedo->setShortcuts(QKeySequence::Redo);
    ui_.actionUndo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    ui_.actionRedo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(ui_.actionUndo, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->document()->undo();
    });
    connect(ui_.actionRedo, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->document()->redo();
    });
    createEditMenu();
    createEditorMenu();
    createToolsMenu();
    runAction_ = ui_.actionRun;
    connect(runAction_, &QAction::triggered, this, &HiasmQtMainWindow::runCurrent);
    ui_.actionDebug->setIcon(QIcon(":/hiasm/actions/debug.png"));
    ui_.actionTrace->setIcon(QIcon(":/hiasm/actions/trace.png"));
    connect(ui_.actionDebug, &QAction::triggered, this, [this] { startBuild(LaunchMode::Debug); });
    connect(ui_.actionAnimatedDebug, &QAction::triggered, this, [this] { startBuild(LaunchMode::Animated); });
    connect(ui_.actionTrace, &QAction::triggered, this, [this] { startBuild(LaunchMode::Trace); });
    connect(ui_.runMenu, &QMenu::aboutToShow, this, &HiasmQtMainWindow::updateDebugActions);
    connect(ui_.actionStop, &QAction::triggered, this, [this] {
        if (!process_) return;
        process_->setProperty("stopRequested", true);
        process_->kill();
    });
    buildAction_ = ui_.actionBuild;
    connect(buildAction_, &QAction::triggered, this, &HiasmQtMainWindow::buildCurrent);
    connect(ui_.actionNew, &QAction::triggered, this, &HiasmQtMainWindow::newScheme);
    connect(ui_.actionOpen, &QAction::triggered, this, &HiasmQtMainWindow::openSchemeDialog);
    connect(ui_.actionAbout, &QAction::triggered, this, &HiasmQtMainWindow::showAbout);
    connect(ui_.actionHelp, &QAction::triggered, this, [this] {
        QMessageBox::information(this, trMain("Help contents"), trMain("Help is being prepared."));
    });
    connect(ui_.actionExit, &QAction::triggered, this, &QWidget::close);
    connect(ui_.actionProjectManager, &QAction::triggered, this, &HiasmQtMainWindow::newScheme);
    createToolbarMenus();
}

void HiasmQtMainWindow::createToolbarMenus() {
    toolbarDebugMenu_ = new QMenu(this);
    toolbarDebugMenu_->setObjectName("toolbarDebugMenu");
    toolbarDebugMenu_->addAction(ui_.actionAnimatedDebug);
    connect(toolbarDebugMenu_, &QMenu::aboutToShow, this, &HiasmQtMainWindow::updateDebugActions);

    toolbarCompilerMenu_ = new QMenu(this);
    toolbarCompilerMenu_->setObjectName("toolbarCompilerMenu");
    auto *compilerGroup = new QActionGroup(toolbarCompilerMenu_);
    connect(toolbarCompilerMenu_, &QMenu::aboutToShow, this, [this, compilerGroup] {
        toolbarCompilerMenu_->clear();
        const auto *editor = currentEditor();
        const auto pack = editor ? editor->packName() : QString{};
        const auto profiles = packageCompilerProfiles(pack);
        if (profiles.isEmpty()) {
            toolbarCompilerMenu_->addAction(trMain("No compilers available"))->setEnabled(false);
            return;
        }
        for (const auto &profile : profiles) {
            auto *action = toolbarCompilerMenu_->addAction(profile.name);
            compilerGroup->addAction(action);
            action->setCheckable(true);
            action->setChecked(profile.active);
            auto font = action->font();
            font.setBold(profile.active);
            action->setFont(font);
            action->setEnabled(!profile.id.isEmpty());
            connect(action, &QAction::triggered, this, [this, pack, id = profile.id] {
                setCompilerSelection(pack, id);
                updateBuildSettings();
            });
        }
    });
}

void HiasmQtMainWindow::createToolsMenu() {
    ui_.actionStudioSettings->setIcon(studioSettingsIcon());
    ui_.actionPackages->setIcon(QIcon(":/hiasm/actions/pack.png"));
    ui_.actionSchemeStatistics->setIcon(QIcon(":/hiasm/actions/stinfo.png"));
    ui_.actionScreenshot->setIcon(QIcon(":/hiasm/actions/capture.png"));
    connect(ui_.actionStudioSettings, &QAction::triggered, this, [this] {
        const auto previous = studioSettings().value(additionalPacksSetting).toString();
        if (!editStudioPreferences(this)) return;
        if (studioSettings().value(additionalPacksSetting).toString() != previous) updateProjectCatalog();
        updateStudioPreferences();
    });
    connect(ui_.actionCommandEditor, &QAction::triggered, this, [this] {
        QList<CommandTarget> targets;
        for (const auto &[target, surface] : commandSurfaces()) targets.append(target);
        if (!editCommandLayouts(this, targets, commandActions_, commandDefaults_, commandLayouts_)) return;
        QVariantMap values;
        for (auto it = commandLayouts_.cbegin(); it != commandLayouts_.cend(); ++it) values.insert(it.key(), it.value());
        studioSettings().setValue("commands/layouts", values);
        applyCommandLayouts();
    });
    const auto currentPack = [this] { return currentEditor() ? currentEditor()->packName() : QStringLiteral("cpp"); };
    connect(ui_.actionCompilers, &QAction::triggered, this, [this, currentPack] {
        if (editCompilerProfiles(this, currentPack())) updateBuildSettings();
    });
    connect(ui_.actionPackages, &QAction::triggered, this, [this, currentPack] {
        if (editPackageCompilers(this, currentPack())) updateBuildSettings();
    });
    auto *install = new QAction(trMain("Install package…"), this);
    install->setObjectName(QStringLiteral("actionInstallPackage"));
    ui_.serviceMenu->insertAction(ui_.actionPackages, install);
    connect(install, &QAction::triggered, this, [this] {
        const auto file = QFileDialog::getOpenFileName(this, trMain("Install package…"), {},
            trMain("HiAsm packages (*.his *.hiz)"));
        if (file.isEmpty()) return;
        try {
            const auto path = installPackage(file);
            updateProjectCatalog();
            QMessageBox::information(this, trMain("Install package…"), trMain("Package installed in %1").arg(path));
        } catch (const std::exception &error) {
            QMessageBox::warning(this, trMain("Install package…"), QString::fromUtf8(error.what()));
        }
    });
    connect(ui_.actionElementEditor, &QAction::triggered, this, [this, currentPack] {
        const auto properties = currentEditor() ? currentEditor()->selectedProperties() : QList<QPair<QString, QString>>{};
        if (!editElementDefinition(this, currentPack(), properties.value(0).second)) return;
        palettePack_.clear();
        updatePalette();
        for (int i = 0; i < ui_.tabs->count(); ++i)
            if (auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i))) editor->reloadElementDefinitions();
        updateProperties();
    });
    connect(ui_.actionSchemeStatistics, &QAction::triggered, this, [this] {
        if (const auto *editor = currentEditor()) showSchemeStatistics(this, *editor);
    });
    connect(ui_.actionScreenshot, &QAction::triggered, this, &HiasmQtMainWindow::captureScreenshot);
    connect(ui_.serviceMenu, &QMenu::aboutToShow, this, [this] {
        const auto *editor = currentEditor();
        ui_.actionSchemeStatistics->setEnabled(editor != nullptr);
        ui_.actionScreenshot->setEnabled(editor && editor->captureSurface());
    });
}

QList<QPair<CommandTarget, QWidget *>> HiasmQtMainWindow::commandSurfaces() const {
    return {{{"context", trMain("Element context menu")}, nullptr},
        {{"file", ui_.fileMenu->title()}, ui_.fileMenu}, {{"edit", ui_.editMenu->title()}, ui_.editMenu},
        {{"editor", ui_.editorMenu->title()}, ui_.editorMenu}, {{"run", ui_.runMenu->title()}, ui_.runMenu},
        {{"toolbar", ui_.mainToolbar->windowTitle()}, ui_.mainToolbar}};
}

void HiasmQtMainWindow::initializeCommandLayouts() {
    for (auto *action : findChildren<QAction *>())
        if (action->objectName().startsWith("action") && !action->isSeparator()) commandActions_.insert(action->objectName(), action);
    commandDefaults_["context"] = {"actionCopy", "actionCut", "actionComment", "-", "actionDelete",
        "actionBringToFront", "actionSendToBack"};
    for (const auto &[target, surface] : commandSurfaces()) {
        if (!surface) continue;
        QStringList entries;
        for (auto *action : surface->actions()) {
            const auto id = action->menu() ? action->menu()->objectName() : action->objectName();
            if (action->isSeparator()) entries.append("-");
            else if (!id.isEmpty()) {
                commandActions_.insert(id, action);
                entries.append(id);
            }
        }
        commandDefaults_.insert(target.id, entries);
    }
    auto settings = studioSettings();
    auto stored = settings.value("commands/layouts").toMap();
    const auto toolbarVersion = settings.value("commands/toolbarVersion", 0).toInt();
    if (toolbarVersion < 2) {
        if (stored.contains("toolbar")) {
            const auto savedToolbar = stored.value("toolbar").toStringList();
            auto toolbar = savedToolbar;
            if (toolbarVersion < 1) {
                const QStringList added{"actionBindEdges", "actionBindCenter", "actionBindPadding", "actionParentComponent",
                    "actionEditComponent", "actionDelete", "actionDebug", "actionTrace", "actionStudioSettings", "actionHelp", "actionAbout"};
                QStringList missing;
                for (const auto &id : added)
                    if (!toolbar.contains(id)) missing.append(id);
                if (!missing.isEmpty()) {
                    if (!toolbar.isEmpty() && toolbar.last() != "-") toolbar.append("-");
                    toolbar.append(missing);
                }
            }
            const auto deleteIndex = toolbar.indexOf("actionDelete");
            if (deleteIndex >= 0) {
                if (toolbar.value(deleteIndex + 1, "-") != "-") toolbar.insert(deleteIndex + 1, "-");
                if (toolbar.value(deleteIndex - 1, "-") != "-") toolbar.insert(deleteIndex, "-");
            }
            if (toolbar != savedToolbar) {
                stored.insert("toolbar", toolbar);
                settings.setValue("commands/layouts", stored);
            }
        }
        settings.setValue("commands/toolbarVersion", 2);
    }
    for (auto it = stored.cbegin(); it != stored.cend(); ++it)
        if (commandDefaults_.contains(it.key())) commandLayouts_.insert(it.key(), it.value().toStringList());
    applyCommandLayouts();
}

void HiasmQtMainWindow::applyCommandLayouts() {
    contextCommands_.clear();
    for (const auto &[target, surface] : commandSurfaces()) {
        const auto entries = commandLayouts_.value(target.id, commandDefaults_.value(target.id));
        if (surface) {
            for (auto *action : surface->actions()) {
                surface->removeAction(action);
                if (action->property("studioSeparator").toBool()) action->deleteLater();
            }
        }
        for (const auto &id : entries) {
            if (!surface) {
                if (id == "-" || commandActions_.contains(id)) contextCommands_.append(commandActions_.value(id));
            } else if (id == "-") {
                auto *separator = new QAction(surface);
                separator->setSeparator(true);
                separator->setProperty("studioSeparator", true);
                surface->addAction(separator);
            } else if (auto *action = commandActions_.value(id)) {
                surface->addAction(action);
            }
        }
    }
    const QPair<QAction *, QMenu *> splitButtons[] = {
        {ui_.actionDebug, toolbarDebugMenu_}, {ui_.actionBuild, toolbarCompilerMenu_}
    };
    for (const auto &[action, menu] : splitButtons) {
        if (auto *button = qobject_cast<QToolButton *>(ui_.mainToolbar->widgetForAction(action))) {
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
    }
    for (int i = 0; i < ui_.tabs->count(); ++i)
        if (auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i))) editor->setContextCommands(contextCommands_);
}

void HiasmQtMainWindow::updateStudioPreferences() {
    auto settings = studioSettings();
    updateMcpConnection(settings.value("mcp/ideEnabled", false).toBool());
    const auto theme = settings.value("appearance/theme", "system").toString();
    if (auto *action = findChild<QAction *>("theme_" + theme); action && !action->isChecked()) action->trigger();
    ui_.menuBar->setVisible(settings.value("appearance/showMenu", true).toBool());
    ui_.tabs->tabBar()->setVisible(settings.value("appearance/tabHeaders", true).toBool());
    const int splitterWidth = qBound(0, settings.value("appearance/splitterWidth", 0).toInt(), 24);
    QString style;
    if (splitterWidth) style += QStringLiteral("QMainWindow::separator { width: %1px; height: %1px; }").arg(splitterWidth);
    if (settings.value("appearance/titleGradient", false).toBool())
        style += QStringLiteral("QDockWidget::title { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
                                "stop:0 palette(button), stop:1 palette(window)); }");
    if (style != styleSheet()) setStyleSheet(style);
    const auto mode = settings.value("appearance/paletteMode", "docked").toString();
    if (ui_.paletteDock->property("studioDockMode") != mode) {
        if (mode == "floating" || ui_.paletteDock->property("studioDockMode").isValid()) ui_.paletteDock->setFloating(mode == "floating");
        ui_.paletteDock->setProperty("studioDockMode", mode);
    }
    propertyDescription_->setMinimumHeight(qBound(0, settings.value("appearance/propertyHintHeight", 42).toInt(), 300));
    const int nameWidth = qBound(0, settings.value("appearance/propertyNameWidth", 0).toInt(), 500);
    ui_.properties->header()->setSectionResizeMode(0, nameWidth ? QHeaderView::Interactive : QHeaderView::Stretch);
    if (nameWidth) ui_.properties->setColumnWidth(0, nameWidth);
    auto tipPalette = QApplication::palette("QTipLabel");
    if (const auto background = preferenceColor(settings, "editor/colors/tooltip"); background.isValid()) {
        tipPalette.setColor(QPalette::ToolTipBase, background);
        tipPalette.setColor(QPalette::ToolTipText, background.lightness() > 127 ? Qt::black : Qt::white);
    }
    QToolTip::setPalette(tipPalette);
    const auto bindings = FormCanvas::bindings();
    const QPair<QAction *, FormCanvas::Binding> bindingActions[]{{ui_.actionBindEdges, FormCanvas::BindEdges},
        {ui_.actionBindCenter, FormCanvas::BindCenter}, {ui_.actionBindPadding, FormCanvas::BindPadding}};
    for (const auto &[action, binding] : bindingActions) {
        const QSignalBlocker blocker(action);
        action->setChecked(bindings.testFlag(binding));
    }
    for (int i = 0; i < ui_.tabs->count(); ++i)
        if (auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i))) editor->updateStudioPreferences();
    const auto minutes = qBound(0, settings.value("general/autosaveMinutes", 0).toInt(), 120);
    if (minutes) autosave_->start(minutes * 60000);
    else autosave_->stop();
    palettePack_.clear();
    updatePalette();
    updateProperties();
    updateEditActions();
    updateProjectPanels();
}

void HiasmQtMainWindow::updateMcpConnection(bool enabled) {
    if (!enabled) {
        delete mcpConnection_;
        mcpConnection_ = nullptr;
    } else if (!mcpConnection_) {
        mcpConnection_ = startMcpIdeBridge(this, [this](const QString &tool, const QJsonObject &args) {
            return handleMcpIdeTool(tool, args);
        });
        if (!mcpConnection_) ui_.debugOutput->appendPlainText(trMain("Could not start the MCP connection."));
    }
}

QJsonObject HiasmQtMainWindow::handleMcpIdeTool(const QString &tool, const QJsonObject &args) {
    const auto error = [](const char *text) { return QJsonObject{{"error", QLatin1String(text)}}; };
    if (tool == "ide_new") {
        const auto pack = args.value("package").toString();
        const auto entry = args.value("template").toString();
        for (const auto &value : ProjectManagerDialog::projectCatalog()) {
            const auto package = value.toObject();
            if (package.value("id") != pack) continue;
            for (const auto &item : package.value("projects").toArray()) {
                const auto project = item.toObject();
                if (project.value("id") != entry) continue;
                QFile file(project.value("template").toString());
                if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return error("Could not open the project template.");
                const auto contents = file.readAll();
                if (file.error() != QFileDevice::NoError || contents.isEmpty()) return error("Could not read the project template.");
                addEditor(new SchemeEditor(decodePackageText(contents), {}, {}, this));
                return handleMcpIdeTool("ide_current", {});
            }
        }
        return error("Project template not found.");
    }
    if (tool == "ide_refresh_packages") {
        updateProjectCatalog();
        palettePack_.clear();
        updatePalette();
        for (int i = 0; i < ui_.tabs->count(); ++i)
            if (auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i))) editor->reloadElementDefinitions();
        updateProjectPanels();
        return {{"accepted", true}};
    }
    if (tool == "ide_current" || tool == "ide_edit") {
        auto *editor = currentEditor();
        if (!editor) return error("No scheme is open.");
        if (!editor->property("mcpDocument").isValid())
            editor->setProperty("mcpDocument", QUuid::createUuid().toString(QUuid::WithoutBraces));
        const auto documentId = editor->property("mcpDocument").toString();
        try {
            const auto source = editor->source();
            auto result = mcpSchemeSnapshot(source, args.value("includeSource").toBool());
            if (tool == "ide_edit") {
                if (process_) return error("Stop the active build or program before editing.");
                if (documentId != args.value("document").toString() || result.value("revision") != args.value("revision"))
                    return error("The active scheme changed. Read the editor again.");
                const auto updated = mcpEditedSource(source, args);
                result = mcpSchemeSnapshot(updated, false);
                if (updated != source) {
                    QTextCursor cursor(editor->document());
                    cursor.beginEditBlock();
                    cursor.select(QTextCursor::Document);
                    cursor.insertText(updated);
                    cursor.endEditBlock();
                }
            }
            result["path"] = editor->fileName();
            result["document"] = documentId;
            result["unsaved"] = editor->document()->isModified();
            return result;
        } catch (const std::exception &exception) {
            return {{"error", QString::fromUtf8(exception.what())}};
        }
    }
    if (tool == "ide_trace") {
        QJsonArray rows, errors;
        const auto after = args.value("after").toInteger();
        const auto limit = qBound(1, args.value("limit").toInt(100), 500);
        for (int i = 0; i < ui_.debugTrace->topLevelItemCount() && rows.size() < limit; ++i) {
            const auto *item = ui_.debugTrace->topLevelItem(i);
            const auto sequence = item->text(0).toLongLong();
            if (sequence > after) rows.append(QJsonObject{{"sequence", sequence}, {"from", item->text(1)}, {"to", item->text(2)},
                {"fromId", item->data(1, Qt::UserRole).toInt()}, {"toId", item->data(2, Qt::UserRole).toInt()}});
        }
        for (int i = 0; i < qMin(100, ui_.errors->topLevelItemCount()); ++i) {
            const auto *item = ui_.errors->topLevelItem(i);
            errors.append(QJsonObject{{"scheme", item->text(0)}, {"line", item->text(1).toInt()}, {"message", item->text(2)}});
        }
        return {{"running", process_ != nullptr}, {"paused", debugPaused_}, {"records", rows},
            {"errors", errors}, {"log", ui_.debugOutput->toPlainText().right(16000)}};
    }
    if (tool == "ide_debug_control") {
        const auto action = args.value("action").toString();
        if (action == "stop" && ui_.actionStop->isEnabled()) ui_.actionStop->trigger();
        else if ((action == "continue" || action == "step") && debugPaused_) resumeDebugging(action == "step");
        else return error("The debugger cannot perform this action in its current state.");
        return {{"accepted", true}};
    }
    if (tool != "ide_open" && tool != "ide_run") return error("Unknown IDE tool.");
    const auto launch = [&](SchemeEditor *editor) {
        if (!editor) return error("No scheme is open.");
        if (process_) return error("A build or program is already active.");
        if (!editor->fileName().isEmpty() && editor->document()->isModified())
            return error("Save the changes in the open editor before building.");
        const auto mode = args.value("mode").toString("run");
        const QHash<QString, LaunchMode> modes{{"build", LaunchMode::Build}, {"run", LaunchMode::Run},
            {"debug", LaunchMode::Debug}, {"animated", LaunchMode::Animated}, {"trace", LaunchMode::Trace}};
        if (!modes.contains(mode)) return error("Unknown run mode.");
        if (tracedRun(modes.value(mode)) && !editor->supportsSchemeDebugging())
            return error("This scheme does not support debugging in HiAsm.");
        const auto path = editor->fileName();
        startBuild(modes.value(mode));
        if (!process_) return error("The build could not start. Inspect the IDE diagnostics.");
        return QJsonObject{{"accepted", true}, {"mode", mode}, {"path", path}};
    };
    if (tool == "ide_run" && !args.contains("path")) return launch(currentEditor());
    const auto info = QFileInfo(args.value("path").toString());
    const auto fileName = info.canonicalFilePath();
    if (fileName.isEmpty() || !info.isFile() || info.suffix().compare("sha", Qt::CaseInsensitive) != 0)
        return error("Expected an existing .sha file.");
    if (tool == "ide_run" && process_) return error("A build or program is already active.");
    SchemeEditor *editor = nullptr;
    for (int i = 0; i < ui_.tabs->count(); ++i) {
        auto *candidate = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i));
        if (candidate && QFileInfo(candidate->fileName()).canonicalFilePath() == fileName) {
            editor = candidate;
            break;
        }
    }
    if (!editor) {
        if (!openScheme(fileName)) return error("Could not open the scheme.");
        editor = currentEditor();
    } else {
        if (editor->document()->isModified()) {
            if (tool == "ide_run") return error("Save the changes in the open editor before running.");
        } else {
            QFile file(fileName);
            if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024) return error("Could not reload the scheme.");
            const auto bytes = file.readAll();
            const auto format = schemeFileFormat(bytes);
            if (bytes.contains('\0') || (format.utf8Bom && format.windows1251)) return error("Invalid scheme encoding.");
            const auto text = decodePackageText(bytes).replace("\r\n", "\n").replace(u'\r', u'\n');
            if (text != editor->source()) {
                QTextCursor cursor(editor->document());
                cursor.select(QTextCursor::Document);
                cursor.insertText(text);
                editor->setSavedFile(fileName, format);
                editor->document()->setModified(false);
            }
        }
        ui_.tabs->setCurrentWidget(editor);
    }
    if (tool == "ide_open") return {{"path", fileName}, {"unsaved", editor->document()->isModified()}};
    return launch(editor);
}

void HiasmQtMainWindow::restoreStudioSession() {
    auto settings = studioSettings();
    if (!settings.value("general/restoreDocuments", false).toBool()) return;
    for (const auto &path : settings.value("session/documents").toStringList())
        if (QFileInfo(path).isFile()) openFromPanel(path);
    if (settings.value("general/restoreActive", true).toBool()) {
        const auto active = settings.value("session/active").toString();
        if (!active.isEmpty() && QFileInfo(active).isFile() && openFromPanel(active)) return;
    }
    if (ui_.tabs->count()) ui_.tabs->setCurrentIndex(0);
}

void HiasmQtMainWindow::saveStudioSession() {
    auto settings = studioSettings();
    if (!settings.value("general/restoreDocuments", false).toBool()) return;
    QStringList paths;
    for (int i = 0; i < ui_.tabs->count(); ++i)
        if (const auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i)); editor && !editor->fileName().isEmpty())
            paths.append(editor->fileName());
    settings.setValue("session/documents", paths);
    settings.setValue("session/active", currentEditor() ? currentEditor()->fileName() : QString());
}

void HiasmQtMainWindow::captureScreenshot() {
    auto *editor = currentEditor();
    auto *surface = editor ? editor->captureSurface() : nullptr;
    if (!surface) return;
    const auto picture = surface->grab();
    const QFileInfo scheme(editor->fileName());
    const auto directory = editor->fileName().isEmpty() || isInLegacyInstallation(editor->fileName()) ? QDir::home() : scheme.absoluteDir();
    QFileDialog dialog(this, trMain("Screenshot"), directory.filePath(editor->fileName().isEmpty() ? "Scheme.png" : scheme.completeBaseName() + ".png"),
                       trMain("PNG image (*.png)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("png");
    if (dialog.exec() != QDialog::Accepted) return;
    const auto destination = dialog.selectedFiles().first();
    QSaveFile file(destination);
    if (isInLegacyInstallation(destination) || picture.isNull() || !file.open(QIODevice::WriteOnly) || !picture.save(&file, "PNG") || !file.commit()) {
        QMessageBox::warning(this, trMain("Screenshot"), trMain("Could not save the screenshot."));
        return;
    }
    statusBar()->showMessage(trMain("Screenshot saved to %1.").arg(destination), 5000);
}

void HiasmQtMainWindow::createEditMenu() {
    ui_.actionUndo->setIcon(QIcon(":/hiasm/actions/undo.png"));
    ui_.actionRedo->setIcon(QIcon(":/hiasm/actions/redo.png"));
    ui_.replaceMenu->setIcon(QIcon(":/hiasm/actions/replaceto.png"));
    ui_.actionCut->setShortcuts(QKeySequence::Cut);
    ui_.actionCopy->setShortcuts(QKeySequence::Copy);
    ui_.actionPaste->setShortcuts(QKeySequence::Paste);
    ui_.actionDelete->setShortcuts(QKeySequence::Delete);
    ui_.actionGroup->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    ui_.actionUngroup->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
    for (auto *action : {ui_.actionCut, ui_.actionCopy, ui_.actionPaste, ui_.actionDelete,
                         ui_.actionGroup, ui_.actionUngroup})
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    const auto bind = [this](QAction *action, void (SchemeEditor::*command)()) {
        connect(action, &QAction::triggered, this, [this, command] {
            if (auto *editor = currentEditor()) (editor->*command)();
        });
    };
    bind(ui_.actionCut, &SchemeEditor::cutSelection);
    bind(ui_.actionCopy, &SchemeEditor::copySelection);
    bind(ui_.actionPaste, &SchemeEditor::pasteSelection);
    bind(ui_.actionDelete, &SchemeEditor::deleteSelection);
    bind(ui_.actionFreeze, &SchemeEditor::toggleSelectionFreeze);
    bind(ui_.actionCopyLink, &SchemeEditor::copySelectionLink);
    bind(ui_.actionClearLinks, &SchemeEditor::clearSelectionLinks);
    bind(ui_.actionConnectElements, &SchemeEditor::connectSelection);
    bind(ui_.actionMoveTo, &SchemeEditor::moveSelectionTo);
    connect(ui_.actionBringToFront, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->orderSelection(true);
    });
    connect(ui_.actionSendToBack, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->orderSelection(false);
    });
    connect(ui_.actionGroup, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->groupSelection(true);
    });
    connect(ui_.actionUngroup, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->groupSelection(false);
    });
    connect(ui_.actionChooseReplacement, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor()) editor->chooseReplacement();
    });
    connect(ui_.actionComment, &QAction::triggered, this, &HiasmQtMainWindow::editSelectionComment);
    connect(ui_.actionColor, &QAction::triggered, this, &HiasmQtMainWindow::editSelectionColor);
    connect(ui_.actionSaveTemplate, &QAction::triggered, this, &HiasmQtMainWindow::saveSelectionTemplate);
    connect(ui_.actionCreateElement, &QAction::triggered, this, &HiasmQtMainWindow::createCustomElement);
    connect(ui_.editMenu, &QMenu::aboutToShow, this, &HiasmQtMainWindow::updateEditActions);
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &HiasmQtMainWindow::updateEditActions);
    updateEditActions();
}

void HiasmQtMainWindow::updateEditActions() {
    const auto *editor = currentEditor();
    ui_.actionUndo->setEnabled(editor && editor->document()->isUndoAvailable());
    ui_.actionRedo->setEnabled(editor && editor->document()->isRedoAvailable());
    const auto state = editor ? editor->editState() : SchemeEditState{};
    const bool hasForm = editor && editor->hasEditableForm() && studioSettings().value("form/alignment", true).toBool();
    for (auto *action : {ui_.actionBindEdges, ui_.actionBindCenter, ui_.actionBindPadding}) action->setEnabled(hasForm);
    ui_.actionParentComponent->setEnabled(editor && editor->canGoToParentComponent());
    ui_.actionEditComponent->setEnabled(editor && editor->canEditCompositeComponent());
    ui_.actionCut->setEnabled(state.cut);
    ui_.actionCopy->setEnabled(state.copy);
    ui_.actionPaste->setEnabled(state.paste);
    ui_.actionDelete->setEnabled(state.remove);
    ui_.actionFreeze->setEnabled(state.selection);
    ui_.actionFreeze->setChecked(state.frozen);
    ui_.actionCopyLink->setEnabled(state.copyLink);
    ui_.actionComment->setEnabled(state.selection);
    ui_.actionColor->setEnabled(state.selection);
    ui_.actionBringToFront->setEnabled(state.order);
    ui_.actionSendToBack->setEnabled(state.order);
    ui_.actionGroup->setEnabled(state.group);
    ui_.actionUngroup->setEnabled(state.ungroup);
    ui_.actionClearLinks->setEnabled(state.clearLinks);
    ui_.actionConnectElements->setEnabled(state.connect);
    ui_.actionMoveTo->setEnabled(state.move);
    ui_.actionSaveTemplate->setEnabled(state.saveTemplate);
    const auto root = editor && editor->packName() == "cpp" ? codePackRoot() : QString();
    ui_.actionCreateElement->setEnabled(!root.isEmpty() && QFileInfo(root + "/cpp/code").isWritable() &&
        QDir(root) == QDir(editorPackRoot("cpp")));
    ui_.replaceMenu->setEnabled(state.replace);
    updateEditorActions();
}

void HiasmQtMainWindow::createEditorMenu() {
    const auto bind = [this](QAction *action, auto command) {
        connect(action, &QAction::triggered, this, [this, command](bool checked) {
            if (auto *editor = currentEditor()) command(*editor, checked);
        });
    };
    const auto icon = [](const char *name) { return QIcon(QStringLiteral(":/hiasm/actions/%1.png").arg(QString::fromLatin1(name))); };
    const QPair<QAction *, const char *> icons[] = {
        {ui_.actionZoomIn, "zoomin"}, {ui_.actionZoomOut, "zoomout"}, {ui_.actionSlideDown, "slidedown"},
        {ui_.actionSlideRight, "slideright"}, {ui_.actionSlideDiagonal, "slidediag"}, {ui_.actionFind, "search"},
        {ui_.actionAddLinkHint, "makehint"}, {ui_.actionRemoveLinkHint, "remove_lh"}
    };
    for (const auto &[action, name] : icons) action->setIcon(icon(name));
    ui_.alignMenu->setIcon(icon("align"));

    bind(ui_.actionZoomIn, [](SchemeEditor &editor, bool) { editor.changeZoom(20); });
    bind(ui_.actionZoomOut, [](SchemeEditor &editor, bool) { editor.changeZoom(-20); });
    using Tool = SchemeEditor::DiagramTool;
    const QPair<QAction *, Tool> tools[] = {{ui_.actionSlideDown, Tool::SlideDown}, {ui_.actionSlideRight, Tool::SlideRight},
        {ui_.actionSlideDiagonal, Tool::SlideDiagonal}, {ui_.actionAddLinkHint, Tool::AddHint}, {ui_.actionRemoveLinkHint, Tool::RemoveHint}};
    for (const auto &[action, tool] : tools)
        bind(action, [selectedTool = tool](SchemeEditor &editor, bool) { editor.activateDiagramTool(selectedTool); });
    const QPair<Qt::Alignment, QString> edges[] = {
        {Qt::AlignLeft, trMain("Align left")}, {Qt::AlignHCenter, trMain("Center horizontally")},
        {Qt::AlignRight, trMain("Align right")}, {Qt::AlignTop, trMain("Align top")},
        {Qt::AlignVCenter, trMain("Center vertically")}, {Qt::AlignBottom, trMain("Align bottom")}
    };
    for (const auto &[edge, name] : edges)
        bind(ui_.alignMenu->addAction(name), [alignment = edge](SchemeEditor &editor, bool) { editor.alignSelection(alignment); });
    bind(ui_.actionSelectAll, [](SchemeEditor &editor, bool) { editor.selectAll(); });
    bind(ui_.actionShowLinkHints, [](SchemeEditor &editor, bool checked) { editor.setLinkHintsVisible(checked); });
    ui_.actionFind->setShortcuts(QKeySequence::Find);
    ui_.actionFindNext->setShortcut(QKeySequence(Qt::Key_F3));
    ui_.actionSelectAll->setShortcuts(QKeySequence::SelectAll);
    for (auto *action : {ui_.actionFind, ui_.actionFindNext, ui_.actionSelectAll})
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(ui_.actionFind, &QAction::triggered, this, [this] { findInEditor(false); });
    connect(ui_.actionFindNext, &QAction::triggered, this, [this] { findInEditor(true); });
    connect(ui_.editorMenu, &QMenu::aboutToShow, this, &HiasmQtMainWindow::updateEditorActions);
    updateEditorActions();
}

void HiasmQtMainWindow::updateEditorActions() {
    const auto *editor = currentEditor();
    const bool diagram = editor && editor->diagramActive();
    const bool search = editor && editor->canSearch();
    ui_.actionZoomIn->setEnabled(diagram && editor->canZoom(true));
    ui_.actionZoomOut->setEnabled(diagram && editor->canZoom(false));
    ui_.actionSlideDown->setEnabled(diagram);
    ui_.actionSlideRight->setEnabled(diagram);
    ui_.actionSlideDiagonal->setEnabled(diagram);
    ui_.alignMenu->setEnabled(diagram && editor->canAlignSelection());
    ui_.actionFind->setEnabled(search);
    ui_.actionFindNext->setEnabled(search && !editor->searchText().isEmpty());
    ui_.actionSelectAll->setEnabled(search);
    ui_.actionAddLinkHint->setEnabled(diagram);
    ui_.actionShowLinkHints->setEnabled(diagram);
    ui_.actionShowLinkHints->setChecked(editor && editor->linkHintsVisible());
    ui_.actionRemoveLinkHint->setEnabled(diagram && editor->linkHintsVisible() && editor->hasLinkHints());
}

void HiasmQtMainWindow::findInEditor(bool next) {
    const QPointer<SchemeEditor> editor(currentEditor());
    if (!editor || !editor->canSearch()) return;
    auto text = editor->searchText();
    if (!next) {
        bool accepted;
        text = QInputDialog::getText(this, trMain("Find"), trMain("Search for"), QLineEdit::Normal, text, &accepted);
        if (!accepted || !editor || editor != currentEditor()) return;
    }
    if (!text.isEmpty() && !editor->findNext(text, !next)) statusBar()->showMessage(trMain("No matches found."), 4000);
}

void HiasmQtMainWindow::editSelectionComment() {
    const QPointer<SchemeEditor> editor(currentEditor());
    if (!editor || !editor->editState().selection) return;
    const auto revision = propertyRevision_;
    const auto raw = editor->selectedValue("@Hint");
    QStringList lines;
    const auto original = decodeSchemeLines(raw, lines) ? lines.join(u'\n') : raw;
    bool accepted;
    const auto text = QInputDialog::getMultiLineText(this, trMain("Comment"), trMain("Element comment"),
                                                     original, &accepted);
    if (!accepted || !editor || editor != currentEditor() || revision != propertyRevision_) return;
    QString value = "#";
    if (!text.isEmpty())
        for (const auto &line : text.split(u'\n')) value += QString::number(line.toUcs4().size()) + ':' + line + '|';
    editor->setSelectionValue("@Hint", value);
}

void HiasmQtMainWindow::editSelectionColor() {
    const QPointer<SchemeEditor> editor(currentEditor());
    if (!editor || !editor->editState().selection) return;
    const auto revision = propertyRevision_;
    const auto color = QColorDialog::getColor(propertyColor(editor->selectedValue("@Color"), palette()),
                                              this, trMain("Choose color"));
    if (!color.isValid() || !editor || editor != currentEditor() || revision != propertyRevision_) return;
    const auto bgr = color.red() | (color.green() << 8) | (color.blue() << 16);
    editor->setSelectionValue("@Color", QString::number(bgr));
}

void HiasmQtMainWindow::saveSelectionTemplate() {
    const auto *editor = currentEditor();
    const auto text = editor ? editor->selectionFragment() : QString();
    if (text.isEmpty()) return;
    const auto folder = editor->fileName().isEmpty() ? QDir::homePath() : QFileInfo(editor->fileName()).absolutePath();
    QFileDialog dialog(this, trMain("Add template"), folder, trMain("HiAsm schemes (*.sha)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("sha");
    if (dialog.exec() != QDialog::Accepted) return;
    if (!writeSchemeFile(dialog.selectedFiles().first(), text.toUtf8())) {
        QMessageBox::warning(this, trMain("Add template"), trMain("Could not save the selected elements as a template."));
        return;
    }
    statusBar()->showMessage(trMain("To reuse the template, copy its file and choose Paste in the scheme."), 8000);
}

void HiasmQtMainWindow::createCustomElement() {
    const auto *editor = currentEditor();
    if (!editor || editor->packName() != "cpp" || !ui_.actionCreateElement->isEnabled()) return;
    const QDir pack(QDir(codePackRoot()).filePath("cpp"));
    QDialog dialog(this);
    dialog.setObjectName("createElementDialog");
    dialog.setWindowTitle(trMain("Create element"));
    auto *layout = new QFormLayout(&dialog);
    auto *input = new QLineEdit("UserElement", &dialog);
    input->setObjectName("elementName");
    auto *info = new QLineEdit(trMain("Custom event relay"), &dialog);
    info->setObjectName("elementDescription");
    layout->addRow(trMain("Element name"), input);
    layout->addRow(trMain("Description"), info);
    const auto identifier = QRegularExpression(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]{0,63}$"));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(input, &QLineEdit::textChanged, buttons, [=](const QString &value) {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(identifier.match(value).hasMatch());
    });
    layout->addRow(buttons);
    input->selectAll();
    if (dialog.exec() != QDialog::Accepted) return;
    const auto name = input->text();
    if (!identifier.match(name).hasMatch()) return;
    const auto contains = [](const QDir &directory, const QString &file) {
        return directory.entryList(QDir::Files | QDir::System).contains(file, Qt::CaseInsensitive);
    };
    const auto fileName = name + ".ini";
    const auto scriptName = "hi" + name + ".hws";
    const QDir custom(pack.filePath("user-elements"));
    if (contains(QDir(pack.filePath("conf")), fileName) || contains(QDir(pack.filePath("../_base/conf")), fileName) ||
        contains(custom, fileName) || contains(QDir(pack.filePath("code")), scriptName) ||
        contains(QDir(pack.filePath("code")), name + ".hws")) {
        QMessageBox::warning(this, trMain("Create element"), trMain("An element with this name already exists."));
        return;
    }
    const auto writeNew = [](const QString &path, const QByteArray &data) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
        const bool ok = file.write(data) == data.size() && file.flush();
        file.close();
        if (!ok) QFile::remove(path);
        return ok;
    };
    const auto script = pack.filePath("code/" + scriptName);
    auto preferences = studioSettings();
    const auto config = QStringLiteral("[About]\nAuthor=%1\nMail=%2\n\n[Type]\nClass=Element\nInfo=%3\n"
                                       "[Methods]\ndoWork=Input|1|0\nonEvent=Output|2|0\n")
        .arg(preferences.value("user/name").toString().simplified(), preferences.value("user/email").toString().simplified(),
             info->text().simplified());
    bool saved = false;
    if (QDir().mkpath(custom.path()) && writeNew(script, "func doWork(_data)\n  event(onEvent, _data)\nend\n")) {
        saved = writeNew(custom.filePath(fileName), config.toUtf8());
        if (!saved) QFile::remove(script);
    }
    if (!saved) {
        QMessageBox::warning(this, trMain("Create element"), trMain("Could not write to the C++ package."));
        return;
    }
    palettePack_.clear();
    updatePalette();
    statusBar()->showMessage(trMain("Created %1. Configuration: %2. RTCG: %3.")
        .arg(name, QDir::toNativeSeparators(custom.filePath(fileName)), QDir::toNativeSeparators(script)), 10000);
}

void HiasmQtMainWindow::createMenus() {
    auto *themes = ui_.viewMenu->addMenu(trMain("Theme"));
    auto *group = new QActionGroup(themes);
    const auto saved = QSettings(QSettings::defaultFormat(), QSettings::UserScope, "HiAsm", "Studio").value("appearance/theme", "system").toString();
    for (const auto &mode : {QStringLiteral("system"), QStringLiteral("light"), QStringLiteral("dark")}) {
        auto *action = themes->addAction(mode == "dark" ? trMain("Dark") :
                                         mode == "light" ? trMain("Light") : trMain("Follow system"));
        action->setObjectName("theme_" + mode);
        action->setData(mode);
        action->setCheckable(true);
        group->addAction(action);
        action->setChecked(mode == saved);
    }
    if (!group->checkedAction()) group->actions().first()->setChecked(true);
    applyTheme(group->checkedAction()->data().toString());
    connect(group, &QActionGroup::triggered, this, [](QAction *action) {
        const QString mode = action->data().toString();
        QSettings(QSettings::defaultFormat(), QSettings::UserScope, "HiAsm", "Studio").setValue("appearance/theme", mode);
        applyTheme(mode);
    });
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [group] {
        if (group->checkedAction()->data() == "system") applyTheme("system");
    });
    ui_.viewMenu->addSeparator();
    for (auto *dock : findChildren<QDockWidget *>()) ui_.viewMenu->addAction(dock->toggleViewAction());
    createQuickPanelMenu();
}

void HiasmQtMainWindow::createDocks() {
    ui_.properties->setHeaderLabels({trMain("Property"), trMain("Value")});
    ui_.properties->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    ui_.properties->header()->resizeSection(0, 145);
    auto *toolbar = new QWidget(ui_.propertyDockContents);
    auto *buttons = new QHBoxLayout(toolbar);
    buttons->setContentsMargins(0,0,0,0);
    buttons->setSpacing(2);
    const auto button = [&](const char *name, const char *icon, const QString &label) {
        auto *tool = new QToolButton(toolbar);
        tool->setObjectName(QString::fromLatin1(name));
        tool->setCheckable(true);
        tool->setIcon(QIcon(QStringLiteral(":/hiasm/actions/%1.png").arg(QString::fromLatin1(icon))));
        tool->setAccessibleName(label);
        tool->setToolTip(label);
        buttons->addWidget(tool);
        return tool;
    };
    auto *values = button("propertyValues", "property", trMain("Properties"));
    propertyPoints_ = button("propertyPoints", "points", trMain("Optional points"));
    propertySystem_ = button("propertySystem", "switch", trMain("Show system properties"));
    auto *modes = new QButtonGroup(toolbar);
    modes->addButton(values);
    modes->addButton(propertyPoints_);
    values->setChecked(true);
    buttons->addStretch();
    ui_.propertyLayout->insertWidget(0, toolbar);
    propertyDescription_ = new QLabel(ui_.propertyDockContents);
    propertyDescription_->setObjectName(QStringLiteral("propertyDescription"));
    propertyDescription_->setWordWrap(true);
    propertyDescription_->setTextFormat(Qt::PlainText);
    propertyDescription_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    propertyDescription_->setMinimumHeight(42);
    propertyDescription_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui_.propertyLayout->addWidget(propertyDescription_);
    connect(propertyPoints_, &QToolButton::toggled, this, &HiasmQtMainWindow::updateProperties);
    connect(propertySystem_, &QToolButton::toggled, this, &HiasmQtMainWindow::updateProperties);
    connect(ui_.properties, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        propertyDescription_->setText(item ? item->toolTip(0) : QString());
    });
    connect(ui_.properties, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        const auto array = item->data(0, Qt::UserRole + 2).toString();
        if (!array.isEmpty()) editProperty(array);
    });
    connect(ui_.properties, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
        const auto point = item->data(0, Qt::UserRole).toString();
        if (column != 0 || point.isEmpty()) return;
        const bool enabled = item->checkState(0) == Qt::Checked;
        const auto revision = propertyRevision_;
        QTimer::singleShot(0, this, [this, revision, point, enabled] {
            if (revision == propertyRevision_ && currentEditor()) currentEditor()->changeSelectedPoint(point, enabled);
        });
    });
    ui_.properties->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui_.properties, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        const QPointer<SchemeEditor> editor = currentEditor();
        auto *item = ui_.properties->itemAt(point);
        if (!editor || !item) return;
        const auto name = item->data(0, Qt::UserRole + 1).toString();
        if (name.isEmpty()) return;
        const auto state = editor->selectedTranslationState(name);
        if (!state) return;
        QMenu menu(this);
        auto *translate = menu.addAction(trMain("Translate at startup"));
        translate->setCheckable(true);
        translate->setChecked(*state);
        if (menu.exec(ui_.properties->viewport()->mapToGlobal(point)) == translate && editor && editor == currentEditor())
            editor->changeSelectedTranslation(name, translate->isChecked());
    });
    ui_.properties->setAlternatingRowColors(false);
    ui_.debugOutput->setMaximumBlockCount(5000);
    ui_.debugOutput->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    ui_.debugTrace->setHeaderLabels({trMain("Event number"), trMain("From"), trMain("To")});
    ui_.debugTrace->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    ui_.debugTrace->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    ui_.debugStop->setDefaultAction(ui_.actionStop);
    connect(ui_.debugClear, &QToolButton::clicked, this, [this] {
        ui_.debugOutput->clear();
        ui_.debugTrace->clear();
        if (debugEditor_) debugEditor_->clearTracedConnection();
    });
    connect(ui_.debugContinue, &QToolButton::clicked, this, [this] { resumeDebugging(false); });
    connect(ui_.debugStep, &QToolButton::clicked, this, [this] { resumeDebugging(true); });
    connect(ui_.debugTrace, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) { focusTrace(item); });

    projectCatalog_ = new ProjectTree(ui_.catalogDockContents);
    projectCatalog_->setObjectName("projectCatalog");
    const auto openFromPanel = [this](const QString &path) {
        if (!this->openFromPanel(path)) statusBar()->showMessage(trMain("The scheme could not be opened."), 5000);
    };
    projectCatalog_->openScheme = openFromPanel;
    auto *catalogLayout = new QVBoxLayout(ui_.catalogDockContents);
    catalogLayout->setContentsMargins(0, 0, 0, 0);
    catalogLayout->addWidget(projectCatalog_);
    updateProjectCatalog();

    repository_ = new RepositoryPanel(ui_.repositoryDockContents);
    repository_->openScheme = openFromPanel;
    repository_->saveCopy = [this](const QString &path) {
        if (auto *editor = currentEditor()) saveEditor(editor, path, true);
    };
    auto *repositoryLayout = new QVBoxLayout(ui_.repositoryDockContents);
    repositoryLayout->setContentsMargins(0, 0, 0, 0);
    repositoryLayout->addWidget(repository_);
    terminal_ = new TerminalPanel(ui_.terminalDockContents);
    auto *terminalLayout = new QVBoxLayout(ui_.terminalDockContents);
    terminalLayout->setContentsMargins(0, 0, 0, 0);
    terminalLayout->addWidget(terminal_);

    auto *buildLayout = new QVBoxLayout(ui_.buildSettingsDockContents);
    buildPackage_ = new QLabel(ui_.buildSettingsDockContents);
    buildPackage_->setWordWrap(true);
    buildLayout->addWidget(buildPackage_);
    auto *compiler = new QLineEdit(ui_.buildSettingsDockContents);
    compiler->setObjectName("buildCompiler");
    compiler->setPlaceholderText(trMain("Qt toolchain (automatic)"));
    compiler->setText(QSettings(QSettings::defaultFormat(), QSettings::UserScope, "HiAsm", "Studio")
        .value("build/compiler").toString());
    auto *pick = new QPushButton(trMain("Browse..."), ui_.buildSettingsDockContents);
    pick->setObjectName("browseBuildCompiler");
    auto *compilerRow = new QHBoxLayout;
    compilerRow->addWidget(compiler, 1);
    compilerRow->addWidget(pick);
    buildLayout->addWidget(new QLabel(trMain("C++ compiler"), ui_.buildSettingsDockContents));
    buildLayout->addLayout(compilerRow);
    const auto saveCompiler = [this, compiler] {
        const auto pack = currentEditor() ? currentEditor()->packName() : QString();
        if (rtcgPackageBackend(pack) != "cpp" && pack != "_base") return;
        auto profile = selectedNativeCompiler(pack);
        if (profile.program == compiler->text().trimmed()) return;
        profile.program = compiler->text().trimmed();
        saveCompilerProfile(profile);
    };
    connect(compiler, &QLineEdit::editingFinished, this, saveCompiler);
    connect(pick, &QPushButton::clicked, this, [this, compiler, saveCompiler] {
        const auto path = QFileDialog::getOpenFileName(this, trMain("C++ compiler"), compiler->text());
        if (!path.isEmpty()) { compiler->setText(path); saveCompiler(); }
    });
    buildMode_ = new QComboBox(ui_.buildSettingsDockContents);
    buildMode_->setObjectName("buildMode");
    buildMode_->addItems({"Debug", "Release"});
    buildLayout->addWidget(new QLabel(trMain("Build mode"), ui_.buildSettingsDockContents));
    buildLayout->addWidget(buildMode_);
    buildButton_ = new QPushButton(trMain("Build"), ui_.buildSettingsDockContents);
    buildLayout->addWidget(buildButton_);
    buildLayout->addStretch(1);
    connect(buildButton_, &QPushButton::clicked, this, &HiasmQtMainWindow::buildCurrent);
    connect(buildMode_, &QComboBox::activated, this, [this](int mode) {
        if (auto *editor = currentEditor()) editor->setBuildMode(mode);
    });

    ui_.errors->setHeaderLabels({trMain("Scheme"), trMain("Line"), trMain("Message")});
    ui_.errors->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    ui_.errors->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    auto *errors = ui_.errors;
    auto *errorMenu = new QMenu(errors);
    auto *copyErrors = errorMenu->addAction(trMain("Copy"), errors, [errors] {
        QStringList rows;
        for (int row = 0; row < errors->topLevelItemCount(); ++row) {
            const auto *item = errors->topLevelItem(row);
            if (!item->isSelected()) continue;
            QStringList columns;
            for (int column = 0; column < errors->columnCount(); ++column)
                columns.append(item->text(column));
            rows.append(columns.join(u'\t'));
        }
        if (!rows.isEmpty()) QApplication::clipboard()->setText(rows.join(u'\n'));
    });
    auto *selectAllErrors = errorMenu->addAction(trMain("Select all"), errors, &QTreeWidget::selectAll);
    connect(errorMenu, &QMenu::aboutToShow, errors, [errors, copyErrors, selectAllErrors] {
        copyErrors->setEnabled(errors->selectionModel()->hasSelection());
        selectAllErrors->setEnabled(errors->topLevelItemCount() > 0);
    });
    connect(errors, &QTreeWidget::customContextMenuRequested, errorMenu, [errors, errorMenu](const QPoint &point) {
        errorMenu->popup(errors->viewport()->mapToGlobal(point));
    });
    connect(ui_.errors, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        const auto line = item->text(1).toInt();
        if (buildErrorEditor_) {
            ui_.tabs->setCurrentWidget(buildErrorEditor_);
            buildErrorEditor_->showSourceLine(line);
            return;
        }
        const auto path = item->data(0, Qt::UserRole).toString();
        if (!path.isEmpty() && this->openFromPanel(path))
            if (auto *editor = currentEditor()) editor->showSourceLine(line);
    });
    for (auto *dock : {ui_.catalogDock, ui_.repositoryDock, ui_.buildSettingsDock})
        tabifyDockWidget(ui_.propertyDock, dock);
    auto *chat = new QDockWidget(trMain("Chatbot"), this);
    chat->setObjectName("chatbotDock");
    chat->toggleViewAction()->setObjectName("actionChatbot");
    chat->setWidget(new ChatbotPanel(
        [this] {
            const auto *editor = currentEditor();
            return editor ? editor->source() : QString();
        },
        [this] {
            const auto *editor = currentEditor();
            return editor && !editor->fileName().isEmpty() ? QFileInfo(editor->fileName()).dir().canonicalPath() : QString();
        },
        [this](const QString &tool, const QJsonObject &args) { return handleMcpIdeTool(tool, args); }, chat));
    addDockWidget(Qt::RightDockWidgetArea, chat);
    tabifyDockWidget(ui_.propertyDock, chat);
    setTabPosition(Qt::RightDockWidgetArea, QTabWidget::East);
    chat->raise();
    tabifyDockWidget(ui_.debugDock, ui_.errorsDock);
    tabifyDockWidget(ui_.debugDock, ui_.terminalDock);
    for (auto *dock : findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        const auto updateTitle = [dock] {
            const bool vertical = !dock->isFloating() && dock->dockLocation() == Qt::BottomDockWidgetArea;
            auto features = dock->features();
            features.setFlag(QDockWidget::DockWidgetVerticalTitleBar, vertical);
            dock->setFeatures(features);
        };
        connect(dock, &QDockWidget::dockLocationChanged, this, updateTitle);
        connect(dock, &QDockWidget::topLevelChanged, this, updateTitle);
        updateTitle();
    }
    ui_.debugDock->raise();
    resizeDocks({ui_.paletteDock, chat}, {242, 385}, Qt::Horizontal);
    resizeDocks({ui_.debugDock}, {180}, Qt::Vertical);
}

void HiasmQtMainWindow::updatePalette() {
    const auto *editor = currentEditor();
    const auto pack = editor ? editor->packName() : QString();
    if (palettePack_ == pack) return;
    palettePack_ = pack;
    delete ui_.palette->takeWidget();
    auto *contents = new QWidget;
    auto *groups = new QVBoxLayout(contents);
    groups->setContentsMargins(2,2,2,2);
    groups->setSpacing(1);
    groups->setAlignment(Qt::AlignTop);
    ui_.palette->setWidget(contents);
    contents->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(contents, &QWidget::customContextMenuRequested, this, [this, contents](const QPoint &pos) {
        showPalettePanelMenu(contents->mapToGlobal(pos));
    });
    static const QRegularExpression identifier(QStringLiteral("^[a-z0-9_]+$"));
    const bool validPack = identifier.match(pack).hasMatch();
    loadQuickPanels(validPack ? pack : QString());
    if (!validPack) return;
    const auto root = editorPackRoot(pack);
    const auto catalog = editorPackageDatabase(pack);
    if (catalog.isEmpty()) {
        ui_.debugOutput->appendPlainText(trMain("Element catalog not found for %1.").arg(pack));
        return;
    }
    const auto elementNames = [](const QListWidget *grid) {
        QStringList result;
        for (int i = 0; i < grid->count(); ++i) result.append(grid->item(i)->text());
        return result;
    };
    const auto connection = QUuid::createUuid().toString();
    const auto settings = studioSettings();
    const PackagePalette localization(packageDirectory(root, pack), settings.value("appearance/language", "ru").toString());
    const bool captions = settings.value("appearance/paletteLabels", false).toBool();
    const bool hints = settings.value("appearance/paletteHints", true).toBool();
    const bool collapse = settings.value("appearance/paletteCollapse", false).toBool();
    const bool activate = settings.value("appearance/paletteActivate", false).toBool();
    const bool closeAfterSelection = settings.value("appearance/paletteClose", false).toBool();
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
        db.setDatabaseName(catalog);
        db.setConnectOptions("QSQLITE_OPEN_READONLY");
        QSqlQuery query(db);
        if (db.open() && query.exec("SELECT g.id,cast(g.name as blob),cast(e.name as blob),cast(e.info as blob) FROM groups g JOIN elements e ON e.tab=g.id "
                                    "WHERE g.name<>'' ORDER BY g.pos,g.id,e.pos,e.id")) {
            QWidget *group = nullptr;
            QVBoxLayout *sections = nullptr;
            QListWidget *grid = nullptr;
            int lastGroup = -1;
            struct PaletteRow { int id; QString group, name, description; };
            QList<PaletteRow> rows;
            while (query.next()) {
                const auto name = decodePackageText(query.value(2).toByteArray());
                if (pack == "fasm2" && !name.startsWith('*') && !elementConfig(root, pack, name).error.isEmpty()) continue;
                rows.append({query.value(0).toInt(), decodePackageText(query.value(1).toByteArray()),
                             name, decodePackageText(query.value(3).toByteArray())});
            }
            if (pack == "cpp") {
                const QDir directory(QDir(root).filePath("cpp/user-elements"));
                for (const auto &file : directory.entryInfoList({"*.ini"}, QDir::Files, QDir::Name)) {
                    const auto name = file.completeBaseName();
                    const auto config = elementConfig(root, pack, name);
                    if (config.custom && config.error.isEmpty())
                        rows.append({-2, trMain("Custom elements"), name, config.description});
                }
            }
            auto extensions = packageExtensionNames(pack);
            const auto base = rtcgPackageBackend(pack);
            if (!base.isEmpty() && base != pack) extensions.append(packageExtensionNames(base));
            extensions.removeDuplicates();
            for (const auto &name : extensions) {
                const auto config = elementConfig(root, pack, name);
                if (config.custom && config.error.isEmpty())
                    rows.append({-2, trMain("Custom elements"), name, config.description});
            }
            for (const auto &[id, groupName, name, description] : rows) {
                if (lastGroup != id) {
                    const bool first = !group;
                    auto *header = new QToolButton(contents);
                    header->setText(localization.text("groups", groupName, groupName));
                    header->setObjectName("paletteGroup");
                    header->setCheckable(true);
                    header->setChecked(first);
                    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                    header->setArrowType(first ? Qt::DownArrow : Qt::RightArrow);
                    groups->addWidget(header);
                    group = new QWidget(contents);
                    sections = new QVBoxLayout(group);
                    sections->setContentsMargins(0, 0, 0, 0);
                    sections->setSpacing(2);
                    groups->addWidget(group);
                    group->setVisible(first);
                    connect(header, &QToolButton::toggled, group, [header,group](bool open) {
                        header->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
                        group->setVisible(open);
                    });
                    if (collapse) connect(header, &QToolButton::toggled, contents, [contents, header](bool open) {
                        if (!open) return;
                        for (auto *other : contents->findChildren<QToolButton *>("paletteGroup", Qt::FindDirectChildrenOnly))
                            if (other != header) other->setChecked(false);
                    });
                    header->setContextMenuPolicy(Qt::CustomContextMenu);
                    connect(header, &QWidget::customContextMenuRequested, this, [this, header, group, elementNames](const QPoint &pos) {
                        QStringList names;
                        for (auto *section : group->findChildren<QListWidget *>(QString(), Qt::FindDirectChildrenOnly))
                            names.append(elementNames(section));
                        showPalettePanelMenu(header->mapToGlobal(pos), names);
                    });
                    grid = nullptr;
                    lastGroup = id;
                }
                if (name.startsWith('*')) {
                    grid = new PaletteGrid(group, captions);
                    auto section = localization.text("sections", name, description.isEmpty() ? name.mid(name.indexOf(u'_') + 1) : description);
                    if (section.startsWith('*')) section.remove(0, 1);
                    auto *heading = new QToolButton(group);
                    heading->setObjectName("paletteSection");
                    heading->setText(section);
                    heading->setCheckable(true);
                    heading->setChecked(true);
                    heading->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                    heading->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                    heading->setArrowType(Qt::DownArrow);
                    sections->addWidget(heading);
                    connect(heading, &QToolButton::toggled, grid, [heading, grid](bool visible) {
                        heading->setArrowType(visible ? Qt::DownArrow : Qt::RightArrow);
                        grid->setVisible(visible && grid->count() > 0);
                    });
                    grid->setAccessibleName(section);
                    heading->setContextMenuPolicy(Qt::CustomContextMenu);
                    connect(heading, &QWidget::customContextMenuRequested, this, [this, heading, grid, elementNames](const QPoint &pos) {
                        showPalettePanelMenu(heading->mapToGlobal(pos), elementNames(grid));
                    });
                }
                if (!grid || name.startsWith('*')) {
                    if (!grid) grid = new PaletteGrid(group, captions);
                    sections->addWidget(grid);
                    grid->setVisible(!name.startsWith('*'));
                    connect(grid, &QListWidget::itemClicked, this, [this, activate, closeAfterSelection](QListWidgetItem *item) {
                        if (activate) {
                            if (auto *editor = currentEditor()) editor->insertElement(item->text());
                        } else armPaletteElement(item->text(), item->icon());
                        if (closeAfterSelection) ui_.paletteDock->hide();
                    });
                    grid->setContextMenuPolicy(Qt::CustomContextMenu);
                    connect(grid, &QWidget::customContextMenuRequested, this, [this, grid](const QPoint &pos) {
                        auto *item = grid->itemAt(pos);
                        showPalettePanelMenu(grid->viewport()->mapToGlobal(pos), item ? QStringList{item->text()} : QStringList{});
                    });
                    const auto insert = [this](QListWidgetItem *item) {
                        if (auto *editor = currentEditor()) editor->insertElement(item->text());
                    };
                    if (!activate) connect(grid, &QListWidget::itemDoubleClicked, this, insert);
                    auto *enter = new QShortcut(QKeySequence(Qt::Key_Return), grid);
                    enter->setKeys({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
                    enter->setContext(Qt::WidgetWithChildrenShortcut);
                    connect(enter, &QShortcut::activated, grid, [grid, insert] {
                        if (auto *item = grid->currentItem()) insert(item);
                    });
                }
                if (name.startsWith('*')) continue;
                auto *item = new QListWidgetItem(elementIcon(root, pack, name), name, grid);
                if (hints) item->setToolTip(name + "\n" + localization.text("hints", name, description));
                grid->show();
            }
        } else {
            ui_.debugOutput->appendPlainText(catalog + ": " +
                (db.isOpen() ? query.lastError().text() : db.lastError().text()));
        }
    }
    QSqlDatabase::removeDatabase(connection);
}

SchemeEditor *HiasmQtMainWindow::currentEditor() const {
    return qobject_cast<SchemeEditor *>(ui_.tabs->currentWidget());
}

std::shared_ptr<QTemporaryDir> HiasmQtMainWindow::draftWorkspace(SchemeEditor *editor) {
    auto workspace = draftWorkspaces_.value(editor);
    if (!workspace) {
        workspace = std::make_shared<QTemporaryDir>(QDir::temp().filePath("hiasm-project-XXXXXX"));
        if (!workspace->isValid()) return {};
        draftWorkspaces_.insert(editor, workspace);
    }
    return workspace;
}

void HiasmQtMainWindow::addPathPropertyEditors(QTreeWidgetItem *item, const QString &name,
                                               const QString &value, const QString &mode) {
    const auto revision = propertyRevision_;
    const QPointer<SchemeEditor> editor(currentEditor());
    const auto baseDirectory = [this, editor]() -> std::optional<QDir> {
        if (!editor) return std::nullopt;
        if (!editor->fileName().isEmpty()) return QFileInfo(editor->fileName()).absoluteDir();
        if (const auto workspace = draftWorkspace(editor)) return QDir(workspace->path());
        statusBar()->showMessage(trMain("Could not create the temporary project directory."), 5000);
        return std::nullopt;
    };
    const auto path = value.size() >= 2 && value.startsWith(u'"') && value.endsWith(u'"')
        ? value.mid(1, value.size() - 2) : value;
    const bool relative = mode == "1" || (mode.isEmpty() && !path.isEmpty() &&
        !nonLocalPath(QUrl(path)) && QDir::isRelativePath(localPath(path)));

    auto *input = new QLineEdit(path, ui_.properties);
    input->setAccessibleName(item->text(0));
    input->setFrame(false);
    item->setText(1, path);
    ui_.properties->setItemWidget(item, 1, input);

    const auto relativeLabel = trMain("(relative path)");
    auto *modeItem = new QTreeWidgetItem(item, {relativeLabel, relative ? QStringLiteral("True") : QStringLiteral("False")});
    modeItem->setData(0, Qt::UserRole + 1, name + PathProperty::modeSuffix);
    modeItem->setToolTip(0, trMain("Resolve the path from the scheme directory."));
    auto *combo = new QComboBox(ui_.properties);
    combo->setAccessibleName(relativeLabel);
    combo->setFocusPolicy(Qt::TabFocus);
    combo->addItems({QStringLiteral("True"), QStringLiteral("False")});
    combo->setCurrentIndex(relative ? 0 : 1);
    ui_.properties->setItemWidget(modeItem, 1, combo);
    item->setExpanded(true);

    const auto commit = [this, editor, revision, input, combo, baseDirectory, name, path, relative](const QString &text, bool useRelative) {
        if (!editor || revision != propertyRevision_) return;
        const auto base = baseDirectory();
        if (!base) return;
        const auto formatted = formattedPropertyPath(text, *base, useRelative);
        // A refresh destroys the controls, so commit after their signal completes.
        if (!formatted) {
            combo->setCurrentIndex(relative ? 0 : 1);
            input->setText(path);
            statusBar()->showMessage(trMain("This path cannot be made relative to the scheme directory."), 5000);
            return;
        }
        input->setText(*formatted);
        input->setModified(false);
        if (useRelative == relative && *formatted == path) return;
        QTimer::singleShot(0, this, [this, editor, revision, name, path = *formatted, useRelative] {
            if (editor && revision == propertyRevision_) editor->changeSelectedPath(name, path, useRelative);
        });
    };
    connect(combo, &QComboBox::activated, this, [input, commit](int index) { commit(input->text(), index == 0); });
    connect(input, &QLineEdit::editingFinished, this, [input, combo, commit] {
        if (input->isModified()) commit(input->text(), combo->currentIndex() == 0);
    });

    const bool directory = PathProperty::isDirectory(name);
    const auto title = directory ? trMain("Choose a directory") : trMain("Choose a file");
    auto *picker = input->addAction(style()->standardIcon(QStyle::SP_DialogOpenButton), QLineEdit::TrailingPosition);
    picker->setObjectName(directory ? "choosePropertyDirectory" : "choosePropertyFile");
    picker->setToolTip(title);
    connect(picker, &QAction::triggered, this, [this, input, combo, baseDirectory, commit, directory, title] {
        const auto base = baseDirectory();
        if (!base) return;
        const auto text = input->text();
        const auto initial = text.isEmpty() || nonLocalPath(QUrl(text))
            ? base->absolutePath() : base->absoluteFilePath(localPath(text));
        const QFileInfo target(initial);
        const QPointer<QLineEdit> field(input);
        QFileDialog dialog(this, title);
        dialog.setFileMode(directory ? QFileDialog::Directory : QFileDialog::AnyFile);
        dialog.setOption(QFileDialog::ShowDirsOnly, directory);
        dialog.setDirectory(target.isDir() ? target.absoluteFilePath() : target.absolutePath());
        if (!directory && !target.isDir()) dialog.selectFile(target.fileName());
        if (dialog.exec() == QDialog::Accepted && field)
            commit(dialog.selectedFiles().value(0), combo->currentIndex() == 0);
    });
}

void HiasmQtMainWindow::editProperty(const QString &name) {
    const QPointer<SchemeEditor> editor(currentEditor());
    if (!editor) return;
    const auto rows = editor->selectedProperties();
    if (rows.isEmpty()) return;
    const auto pack = editor->packName();
    const auto config = elementConfig(editorPackRoot(pack), pack, rows.first().second);
    const auto property = std::find_if(config.properties.cbegin(), config.properties.cend(), [&](const auto &p) {
        return (p.type == 2 || p.type == 3 || p.type == 5 || p.type == 19 || p.type == data_array || imageProperty(p.type)) &&
            (name.isEmpty() ? p.primary : QString::fromUtf8(p.name).compare(name, Qt::CaseInsensitive) == 0);
    });
    const bool systemHint = name == "@Hint";
    if (!systemHint && property == config.properties.cend()) return;
    const auto key = systemHint ? name : QString::fromUtf8(property->name);
    const int propertyType = systemHint ? 5 : property->type;
    const auto row = std::find_if(rows.cbegin() + SchemeEditor::firstPropertyRow, rows.cend(), [&](const auto &p) {
        return p.first.compare(key, Qt::CaseInsensitive) == 0;
    });
    const auto original = row == rows.cend() ? (systemHint ? QString() : QString::fromUtf8(property->initial)) : row->second;
    const auto revision = propertyRevision_;
    if (propertyType == data_array) {
        const auto itemType = property->initial.toInt();
        const auto value = original == QString::fromUtf8(property->initial) ? QString() : original;
        const auto array = editArrayProperty(this, itemType, value, !nativePackRoots().contains(editorPackRoot(pack)));
        if (array && editor && currentEditor() == editor && revision == propertyRevision_)
            editor->changeSelectedProperty(key, *array);
        return;
    }
    if (imageProperty(propertyType)) {
        const bool icon = propertyType == 6 || key.compare("Icon", Qt::CaseInsensitive) == 0;
        const auto image = editPropertyImage(this, propertyType, icon, original);
        if (image && *image != original && editor && currentEditor() == editor && revision == propertyRevision_)
            editor->changeSelectedProperty(key, *image);
        return;
    }
    if (propertyType != 3) {
        QDialog dialog(this);
        dialog.setObjectName("stringsEditor");
        dialog.setWindowTitle(trMain("Strings editor"));
        dialog.resize(570, 390);
        auto *layout = new QVBoxLayout(&dialog);
        auto *tools = new QHBoxLayout;
        layout->addLayout(tools);
        auto *input = new QPlainTextEdit(&dialog);
        input->setObjectName("stringsValue");
        input->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        input->setLineWrapMode(QPlainTextEdit::NoWrap);
        QStringList lines;
        const bool encoded = decodeSchemeLines(original, lines);
        auto text = encoded ? lines.join(u'\n') : original;
        if (!encoded && propertyType == 2 && text.size() >= 2 && text.startsWith(u'"') && text.endsWith(u'"'))
            text = text.mid(1, text.size() - 2);
        else if (!encoded && !nativePackRoots().contains(editorPackRoot(pack))) text.replace("#13#10", "\n");
        input->setPlainText(text);
        const auto initialText = input->toPlainText();

        const auto tool = [&](const QString &label, QStyle::StandardPixmap icon) {
            auto *button = new QToolButton(&dialog);
            button->setIcon(dialog.style()->standardIcon(icon));
            button->setToolTip(label);
            button->setAccessibleName(label);
            tools->addWidget(button);
            return button;
        };
        auto *clear = tool(trMain("Clear text"), QStyle::SP_FileIcon);
        auto *open = tool(trMain("Open text file"), QStyle::SP_DialogOpenButton);
        auto *save = tool(trMain("Save text file"), QStyle::SP_DialogSaveButton);
        connect(clear, &QToolButton::clicked, input, [input] {
            auto cursor = input->textCursor();
            cursor.select(QTextCursor::Document);
            cursor.removeSelectedText();
        });
        connect(open, &QToolButton::clicked, &dialog, [&] {
            const auto path = QFileDialog::getOpenFileName(&dialog, trMain("Open text file"));
            if (path.isEmpty()) return;
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                QMessageBox::warning(&dialog, trMain("Open text file"), file.errorString());
                return;
            }
            auto loaded = decodePackageText(file.readAll());
            loaded.replace("\r\n", "\n").replace(u'\r', u'\n');
            auto cursor = input->textCursor();
            cursor.select(QTextCursor::Document);
            cursor.insertText(loaded);
        });
        connect(save, &QToolButton::clicked, &dialog, [&] {
            const auto path = QFileDialog::getSaveFileName(&dialog, trMain("Save text file"));
            if (path.isEmpty()) return;
            QSaveFile file(path);
            const auto bytes = input->toPlainText().toUtf8();
            if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
                QMessageBox::warning(&dialog, trMain("Save text file"), file.errorString());
        });
        auto *syntax = new QComboBox(&dialog);
        syntax->setObjectName("stringsSyntax");
        syntax->setAccessibleName(trMain("Syntax highlighting"));
        syntax->addItems({trMain("None"), "C++", "Delphi", "PHP", "Basic", "JavaScript", "ASM", "HWS", "SHA", "MySQL", "INI"});
        tools->addWidget(syntax);
        tools->addStretch();
        auto *highlighter = new StringsHighlighter(input->document());
        connect(syntax, &QComboBox::currentIndexChanged, &dialog, [highlighter](int i) { highlighter->setLanguage(i); });
        layout->addWidget(input, 1);

        auto *bottom = new QHBoxLayout;
        layout->addLayout(bottom);
        auto *status = new QLabel(&dialog);
        status->setTextFormat(Qt::PlainText);
        bottom->addWidget(status, 1);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        bottom->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        const auto updateStatus = [&] {
            const auto cursor = input->textCursor();
            status->setText(trMain("Lines: %1   Cursor: %2:%3   Editing: %4")
                .arg(input->document()->isEmpty() ? 0 : input->blockCount())
                .arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1).arg(key));
        };
        connect(input, &QPlainTextEdit::textChanged, &dialog, updateStatus);
        connect(input, &QPlainTextEdit::cursorPositionChanged, &dialog, updateStatus);
        updateStatus();
        input->setFocus();
        if (dialog.exec() != QDialog::Accepted || !editor || currentEditor() != editor || revision != propertyRevision_) return;
        const auto edited = input->toPlainText();
        if (edited == initialText) return;
        const auto editedLines = edited.split(u'\n');
        QString serialized;
        if (propertyType == 2 && editedLines.size() == 1) {
            serialized = u'"' + edited + u'"';
        } else {
            serialized = encodeSchemeLines(edited.isEmpty() ? QStringList() : editedLines);
        }
        editor->changeSelectedProperty(key, serialized);
        return;
    }
    const QStringList formats{"Null", "Integer", "String", "Real"};
    const auto opening = original.indexOf(u'(');
    int initial = original.isEmpty() ? 0 : -1;
    if (opening > 0 && original.endsWith(u')')) initial = formats.indexOf(original.left(opening));
    const auto payload = initial > 0 ? original.mid(opening + 1, original.size() - opening - 2) :
        initial < 0 ? original : QString();

    QDialog dialog(this);
    dialog.setObjectName("dataEditor");
    dialog.setWindowTitle(trMain("Data editor"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *types = new QHBoxLayout;
    layout->addLayout(types);
    auto *choices = new QButtonGroup(&dialog);
    const QStringList labels{QStringLiteral("NULL"), trMain("Integer"), trMain("String"), trMain("Real"), trMain("Raw value")};
    const bool showRaw = initial < 0 || (pack != "cpp" && pack != "delphi" && pack != "_base");
    for (int i = 0; i < (showRaw ? labels.size() : formats.size()); ++i) {
        auto *choice = new QToolButton(&dialog);
        choice->setText(labels.at(i));
        choice->setCheckable(true);
        choices->addButton(choice, i);
        types->addWidget(choice);
    }
    choices->button(initial < 0 ? formats.size() : initial)->setChecked(true);
    auto *input = new QLineEdit(payload, &dialog);
    input->setObjectName("dataValue");
    layout->addWidget(input);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto validate = [&] {
        const int type = choices->checkedId();
        bool valid = true;
        if (type == 1) input->text().toInt(&valid);
        if (type == 3) {
            auto locale = QLocale::c();
            locale.setNumberOptions(QLocale::RejectGroupSeparator);
            const auto value = locale.toDouble(input->text(), &valid);
            valid = valid && std::isfinite(value);
        }
        input->setEnabled(type != 0);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(valid);
    };
    connect(choices, &QButtonGroup::idClicked, &dialog, validate);
    connect(input, &QLineEdit::textChanged, &dialog, validate);
    validate();
    if (dialog.exec() != QDialog::Accepted || !editor || currentEditor() != editor || revision != propertyRevision_) return;
    const int type = choices->checkedId();
    auto text = input->text();
    if (type == 0) text = original == "Null()" ? original : QString();
    else if (type < formats.size()) text = formats.at(type) + u'(' + text + u')';
    if (text != original) editor->changeSelectedProperty(key, text);
}

void HiasmQtMainWindow::updateProperties() {
    ++propertyRevision_;
    const QSignalBlocker updates(ui_.properties);
    const auto selectedName = ui_.properties->currentItem() ? ui_.properties->currentItem()->text(0) : QString();
    const auto selectedKey = ui_.properties->currentItem() ? ui_.properties->currentItem()->data(0, Qt::UserRole + 1).toString() : QString();
    const auto scroll = ui_.properties->verticalScrollBar()->value();
    ui_.actionShowDiagram->setEnabled(currentEditor() != nullptr);
    ui_.actionShowSource->setEnabled(currentEditor() != nullptr);
    ui_.actionFormEdit->setEnabled(currentEditor() != nullptr);
    ui_.actionFormEdit->setChecked(currentEditor() && currentEditor()->isFormEditorOpen());
    ui_.properties->clear();
    propertyDescription_->clear();
    if (const auto *editor = currentEditor()) {
        const auto rows = editor->selectedProperties();
        if (rows.isEmpty()) return;
        const auto pack = editor->packName();
        const auto packRoot = editorPackRoot(pack);
        const auto translations = editor->selectedTranslations();
        const auto settings = studioSettings();
        const auto config = localizedElementConfig(packRoot, pack, rows.first().second,
                                                   settings.value("appearance/language", "ru").toString());
        const bool highlightProperties = settings.value("appearance/highlightProperties", true).toBool();
        const bool showPropertyPoints = settings.value("appearance/propertyPoints", true).toBool();
        const auto defaultColor = preferenceColor(settings, "appearance/colors/defaultProperty");
        const auto managerColor = preferenceColor(settings, "appearance/colors/managerProperty");
        const auto methodColor = preferenceColor(settings, "appearance/colors/methodProperty");
        const bool legacyColors = !nativePackRoots().contains(packRoot);
        const bool fasmTheme = pack == "fasm2" && fasm2ThemedControl(rows.first().second.toStdString());
        const bool themedColors = !legacyColors && (pack == "cpp" || pack == "fasm2");
        const auto supportsDarkColor = [=](const QString &name) {
            return themedColors && (!fasmTheme || name.compare("Color", Qt::CaseInsensitive) == 0);
        };
        const auto darkSuffix = QString::fromLatin1(HiasmColors::darkSuffix);
        QHash<QString,ConfigProperty> properties;
        for (const auto &p : config.properties) properties.insert(QString::fromUtf8(p.name).toCaseFolded(), p);
        const bool points = propertyPoints_->isChecked();
        ui_.properties->setColumnHidden(1, points);
        const auto checkbox = [&](QTreeWidgetItem *item, const QString &point) {
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(0, editor->selectedPointEnabled(point) ? Qt::Checked : Qt::Unchecked);
            item->setData(0, Qt::UserRole, point);
        };
        if (points) {
            static const char *icons[] = {"work", "event", "variable", "data"};
            for (const auto &port : config.ports) {
                if (!port.optional) continue;
                const auto name = QString::fromUtf8(port.name);
                auto *item = new QTreeWidgetItem(ui_.properties, {name});
                if (port.kind >= 1 && port.kind <= 4)
                    item->setIcon(0, QIcon(QStringLiteral(":/hiasm/points/%1.png").arg(QString::fromLatin1(icons[port.kind - 1]))));
                item->setToolTip(0, QString::fromUtf8(port.description));
                checkbox(item, name);
            }
        } else {
            const auto revision = propertyRevision_;
            const auto commit = [this, revision](const QString &name, const QString &value) {
                QTimer::singleShot(0, this, [this, revision, name, value] {
                    if (revision == propertyRevision_ && currentEditor()) currentEditor()->changeSelectedProperty(name, value);
                });
            };
            QHash<QString, QTreeWidgetItem *> groups;
            const auto group = [&](const QString &label, const QString &description = {}) {
                if (auto *existing = groups.value(label)) return existing;
                auto *item = new QTreeWidgetItem(ui_.properties, {label});
                item->setToolTip(0, description);
                item->setExpanded(true);
                groups.insert(label, item);
                return item;
            };
            const auto addProperty = [&](const QString &name, const QString &value, const ConfigProperty &p,
                                         QTreeWidgetItem *parent = nullptr, bool dark = false, const QString &fallback = {}) {
                const bool formTheme = themedColors && name.compare("Theme", Qt::CaseInsensitive) == 0 &&
                    (rows.first().second == "MainForm" || rows.first().second == "ChildForm");
                const auto label = dark ? trMain("(for the dark theme)") : formTheme ? trMain("Form theme") :
                    name.startsWith('@') ? name.mid(1) : name;
                auto *item = parent ? new QTreeWidgetItem(parent, {label, value}) : new QTreeWidgetItem(ui_.properties, {label, value});
                auto description = formTheme ? trMain("Choose the system, light or dark color scheme for this window.") :
                    QString::fromUtf8(p.description);
                if (translations.contains(name, Qt::CaseInsensitive))
                    description += u'\n' + trMain("Translated at startup");
                item->setToolTip(0, description.trimmed());
                item->setData(0, Qt::UserRole + 1, name);
                if (dark) {
                    auto font = item->font(0);
                    font.setItalic(true);
                    item->setFont(0, font);
                }
                if (p.primary) {
                    auto font = item->font(0);
                    font.setBold(true);
                    item->setFont(0, font);
                }
                if (p.setter && showPropertyPoints) checkbox(item, QStringLiteral("do") + name);
                if (p.type == data_str && PathProperty::isPath(name)) {
                    const auto key = name + PathProperty::modeSuffix;
                    const auto mode = std::find_if(rows.cbegin() + SchemeEditor::firstPropertyRow, rows.cend(),
                        [&](const auto &row) { return row.first.compare(key, Qt::CaseInsensitive) == 0; });
                    addPathPropertyEditors(item, name, value, mode == rows.cend() ? QString() : mode->second);
                    return item;
                }
                if (p.type == 3 || p.type == 5 || p.type == 19 || p.type == data_array || imageProperty(p.type)) {
                    const bool data = p.type == 3;
                    const bool array = p.type == data_array;
                    const bool image = imageProperty(p.type);
                    const bool icon = p.type == 6 || name.compare("Icon", Qt::CaseInsensitive) == 0;
                    item->setText(1, data ? trMain("[Data]") : array ? trMain("[Array]") :
                        image ? (icon ? trMain("[Icon]") : trMain("[Image]")) : trMain("[List]"));
                    if (data) item->setToolTip(1, value);
                    if (array) item->setData(0, Qt::UserRole + 2, name);
                    auto *cell = new QWidget(ui_.properties);
                    auto *layout = new QHBoxLayout(cell);
                    layout->setContentsMargins(2, 0, 0, 0);
                    layout->addWidget(new QLabel(item->text(1), cell), 1);
                    auto *button = new QToolButton(cell);
                    button->setObjectName(data ? "editDataProperty" : array ? "editArrayProperty" :
                        image ? "editImageProperty" : "editStringsProperty");
                    button->setText(QStringLiteral("..."));
                    button->setFixedSize(button->sizeHint().height(), button->sizeHint().height());
                    button->setToolTip(data ? trMain("Data editor") : array ? trMain("Array editor") :
                        image ? (icon ? trMain("Icon") : trMain("Picture editor")) : trMain("Strings editor"));
                    layout->addWidget(button);
                    connect(button, &QToolButton::clicked, this, [this, name] { editProperty(name); });
                    ui_.properties->setItemWidget(item, 1, cell);
                    return item;
                }
                if (p.type == 4 || p.type == 14) {
                    if (!p.choices.isEmpty()) {
                        auto *combo = new QComboBox(ui_.properties);
                        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
                        combo->setAccessibleName(label);
                        for (const auto &choice : p.choices) {
                            const auto caption = !formTheme ? QString::fromUtf8(choice) : choice == "System" ?
                                trMain("Follow system") : trMain(choice.constData());
                            combo->addItem(caption);
                        }
                        bool number = false;
                        const int index = value.toInt(&number);
                        const int named = formTheme ? p.choices.indexOf(value.toUtf8()) : combo->findText(value, Qt::MatchFixedString);
                        combo->setCurrentIndex(number ? index : named);
                        if (combo->currentIndex() >= 0) item->setText(1, combo->currentText());
                        connect(combo, &QComboBox::activated, this, [commit, name](int i) { commit(name, QString::number(i)); });
                        ui_.properties->setItemWidget(item, 1, combo);
                        return item;
                    }
                }
                auto *input = new QLineEdit(ui_.properties);
                input->setAccessibleName(label);
                input->setFrame(false);
                if (p.type == 1) input->setValidator(new QIntValidator(input));
                if (p.type == 7) {
                    auto *validator = new QDoubleValidator(input);
                    validator->setLocale(QLocale::c());
                    input->setValidator(validator);
                }
                if ((p.type == 2 || p.type == 20) && value.size() >= 2 && value.startsWith(u'"') && value.endsWith(u'"')) {
                    input->setText(value.mid(1, value.size() - 2));
                } else input->setText(value);
                if (p.type == 2) {
                    QStringList lines;
                    if (decodeSchemeLines(value, lines)) {
                        input->setText(lines.value(0));
                        input->setToolTip(lines.join(u'\n'));
                        input->setReadOnly(lines.size() > 1);
                    }
                    auto *action = input->addAction(style()->standardIcon(QStyle::SP_FileDialogDetailedView), QLineEdit::TrailingPosition);
                    action->setObjectName("editTextProperty");
                    action->setToolTip(trMain("Strings editor"));
                    connect(action, &QAction::triggered, this, [this, name] { editProperty(name); });
                }
                if (p.type == 8) {
                    const bool paired = supportsDarkColor(name) && !name.startsWith(u'@');
                    if (paired) {
                        auto colors = input->palette();
                        colors.setColor(QPalette::Base, dark ? Qt::black : Qt::white);
                        colors.setColor(QPalette::Text, dark ? Qt::white : Qt::black);
                        colors.setColor(QPalette::PlaceholderText, dark ? QColor("#b8b8b8") : QColor("#505050"));
                        input->setPalette(colors);
                        input->setBackgroundRole(QPalette::Base);
                        input->setAutoFillBackground(true);
                    }
                    if (dark) input->setPlaceholderText(trMain("Use the light theme color"));
                    const auto readColor = [this, fallback, dark, paired](const QString &text) {
                        const auto colors = paired ? themePalette(qApp->style()->standardPalette(), dark) : palette();
                        const auto color = text.isEmpty() ? fallback : text;
                        if (const auto resolved = HiasmColors::resolve(color, colors); resolved.isValid()) return resolved;
                        return propertyColor(color, colors);
                    };
                    auto *action = input->addAction(QIcon(), QLineEdit::LeadingPosition);
                    action->setObjectName(dark ? "chooseDarkPropertyColor" : "choosePropertyColor");
                    action->setToolTip(trMain("Choose color"));
                    const auto updateSwatch = [action, readColor, dark](const QString &text) {
                        QPixmap swatch(14, 14);
                        swatch.fill(readColor(text));
                        QPainter painter(&swatch);
                        painter.setPen(dark ? Qt::white : Qt::black);
                        painter.drawRect(0, 0, 13, 13);
                        painter.end();
                        action->setIcon(QIcon(swatch));
                    };
                    updateSwatch(value);
                    connect(input, &QLineEdit::textChanged, input, updateSwatch);
                    connect(action, &QAction::triggered, this, [this, commit, input, name, value, legacyColors, readColor, paired] {
                        const QPointer<QLineEdit> field(input);
                        const auto current = readColor(input->text());
                        input->setProperty("choosingColor", true);
                        QColorDialog dialog(current, this);
                        dialog.setWindowTitle(trMain("Choose color"));
                        dialog.setOption(QColorDialog::DontUseNativeDialog);
                        const bool accepted = dialog.exec() == QDialog::Accepted;
                        if (!field) return;
                        field->setProperty("choosingColor", false);
                        if (!accepted || !dialog.selectedColor().isValid()) return;
                        const auto color = dialog.selectedColor();
                        if (color == current && !field->isModified()) return;
                        const auto serialized = legacyColors
                            ? QString::number(color.red() | (color.green() << 8) | (color.blue() << 16))
                            : paired ? color.name().toUpper() : color.name();
                        field->setModified(false);
                        if (serialized != value) commit(name, serialized);
                    });
                }
                connect(input, &QLineEdit::editingFinished, this, [commit, name, value, input, type = p.type] {
                    if (input->property("choosingColor").toBool() || !input->isModified() || !input->hasAcceptableInput()) return;
                    auto text = input->text();
                    if (type == 2 || type == 20) {
                        text = u'"' + text + u'"';
                    } else if (type == 8) text = text.trimmed();
                    if (text != value) commit(name, text);
                });
                ui_.properties->setItemWidget(item, 1, input);
                return item;
            };
            for (int i = 0; i < SchemeEditor::firstPropertyRow; ++i) {
                const auto &[name, value] = rows.at(i);
                auto *item = new QTreeWidgetItem(ui_.properties, {name, value});
                item->setHidden(editor->isFormView() && i >= 2);
            }
            auto saved = rows.mid(SchemeEditor::firstPropertyRow);
            for (const auto &p : config.properties) {
                const auto name = QString::fromUtf8(p.name);
                const auto found = std::find_if(saved.cbegin(), saved.cend(), [&](const auto &row) {
                    return row.first.compare(name, Qt::CaseInsensitive) == 0;
                });
                const auto value = found == saved.cend() ? QString::fromUtf8(p.initial) : found->second;
                const auto separator = p.group.indexOf('=');
                auto *parent = p.group.isEmpty() ? nullptr : group(QString::fromUtf8(p.group.left(separator)),
                    separator < 0 ? QString() : QString::fromUtf8(p.group.mid(separator + 1)));
                auto *item = addProperty(name, value, p, parent);
                const auto color = p.setter && methodColor.isValid() ? methodColor :
                    p.type == data_element && managerColor.isValid() ? managerColor :
                    found == saved.cend() ? defaultColor : QColor();
                if (color.isValid()) item->setForeground(0, color);
                if (highlightProperties && found != saved.cend()) {
                    auto font = item->font(0);
                    font.setBold(true);
                    item->setFont(0, font);
                }
                if (p.type == 8 && supportsDarkColor(name) && !name.startsWith(u'@')) {
                    const auto key = name + darkSuffix;
                    auto dark = p;
                    dark.setter = dark.primary = false;
                    const auto current = std::find_if(saved.cbegin(), saved.cend(), [&](const auto &row) {
                        return row.first.compare(key, Qt::CaseInsensitive) == 0;
                    });
                    addProperty(key, current == saved.cend() ? QString() : current->second, dark, item, true, value);
                    item->setExpanded(true);
                }
            }
            for (const auto &[name, value] : saved) {
                if (name.startsWith('@') || properties.contains(name.toCaseFolded())) continue;
                if (name.endsWith(PathProperty::modeSuffix, Qt::CaseInsensitive)) {
                    const auto key = name.chopped(PathProperty::modeSuffix.size());
                    if (PathProperty::isPath(key) && properties.value(key.toCaseFolded()).type == data_str) continue;
                }
                if (name.endsWith(darkSuffix, Qt::CaseInsensitive) && supportsDarkColor(name.chopped(darkSuffix.size())) &&
                    properties.value(name.chopped(darkSuffix.size()).toCaseFolded()).type == 8) continue;
                addProperty(name, value, {});
            }
            if (propertySystem_->isChecked()) {
                auto *system = group(trMain("System properties"), trMain("Internal element properties"));
                const auto systemProperty = [&](const QString &name, int type, const QString &fallback, const QString &description) {
                    const auto found = std::find_if(saved.cbegin(), saved.cend(), [&](const auto &row) { return row.first.compare(name, Qt::CaseInsensitive) == 0; });
                    ConfigProperty p;
                    p.type = type;
                    p.description = description.toUtf8();
                    addProperty(name, found == saved.cend() ? fallback : found->second, p, system);
                };
                systemProperty("@Hint", 5, {}, trMain("Element description"));
                systemProperty("@Group", 1, "0", trMain("Selection group identifier"));
                systemProperty("@Color", 8, {}, trMain("Element color"));
                for (const auto &[name, value] : saved)
                    if (name.startsWith('@') && name != "@Hint" && name != "@Group" && name != "@Color") addProperty(name, value, {}, system);
            }
        }
        const auto matches = ui_.properties->findItems(selectedName, Qt::MatchExactly | Qt::MatchRecursive);
        const auto match = std::find_if(matches.cbegin(), matches.cend(), [&](const auto *item) {
            return item->data(0, Qt::UserRole + 1).toString() == selectedKey;
        });
        if (match != matches.cend()) {
            ui_.properties->setCurrentItem(*match);
            propertyDescription_->setText((*match)->toolTip(0));
        }
        ui_.properties->verticalScrollBar()->setValue(scroll);
    }
}

int HiasmQtMainWindow::editorCount() const { return ui_.tabs->count(); }
int HiasmQtMainWindow::dockCount() const { return findChildren<QDockWidget *>().size(); }

void HiasmQtMainWindow::newScheme() {
    ProjectManagerDialog dialog(ProjectManagerDialog::projectCatalog(), this);
    if (dialog.exec() == QDialog::Accepted)
        createFromTemplate(dialog.selectedTemplate());
}

void HiasmQtMainWindow::createFromTemplate(const QString &templatePath) {
    QFile file(templatePath);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const auto contents = file.readAll();
        if (file.error() == QFileDevice::NoError && !contents.isEmpty()) {
            addEditor(new SchemeEditor(decodePackageText(contents), {}, {}, this));
            return;
        }
    }
    QMessageBox::warning(this, trMain("New"), trMain("The project template could not be opened."));
}

bool HiasmQtMainWindow::openFromPanel(const QString &path) {
    for (int i = 0; i < ui_.tabs->count(); ++i) {
        const auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i));
        if (editor && !editor->fileName().isEmpty() && QFileInfo(editor->fileName()) == QFileInfo(path)) {
            ui_.tabs->setCurrentIndex(i);
            return true;
        }
    }
    return openScheme(path);
}

bool HiasmQtMainWindow::openScheme(const QString &fileName) {
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto contents = file.readAll();
    if (file.error() != QFileDevice::NoError) return false;
    const auto format = schemeFileFormat(contents);
    if ((format.utf8Bom && format.windows1251) || contents.contains('\0')) return false;
    addEditor(new SchemeEditor(decodePackageText(contents), QFileInfo(fileName).absoluteFilePath(), format, this));
    return true;
}

void HiasmQtMainWindow::addEditor(SchemeEditor *editor) {
    const auto fileName = editor->fileName();
    editor->setContextCommands(contextCommands_);
    editor->addActions({ui_.actionUndo, ui_.actionRedo, ui_.actionCut, ui_.actionCopy, ui_.actionPaste,
                        ui_.actionDelete, ui_.actionGroup, ui_.actionUngroup, ui_.actionFind, ui_.actionFindNext, ui_.actionSelectAll});
    connect(editor, &SchemeEditor::editorActionStateChanged, this, &HiasmQtMainWindow::updateEditorActions);
    connect(editor->document(), &QTextDocument::undoAvailable, this, &HiasmQtMainWindow::updateEditActions);
    connect(editor->document(), &QTextDocument::redoAvailable, this, &HiasmQtMainWindow::updateEditActions);
    connect(editor, &SchemeEditor::selectionChanged, this, &HiasmQtMainWindow::updateEditActions);
    connect(editor, &SchemeEditor::selectionChanged, this, &HiasmQtMainWindow::updateProperties);
    connect(editor, &SchemeEditor::externalFormError, this, [this](const QString &reason) {
        statusBar()->showMessage(reason, 10000);
    });
    connect(editor, &SchemeEditor::primaryPropertyRequested, this, [this] { editProperty(); });
    connect(editor, &SchemeEditor::relatedSchemeRequested, this, [this](const QString &fileName) { openScheme(fileName); });
    connect(editor, &SchemeEditor::editorNotice, this, [this](const QString &message) {
        ui_.debugOutput->appendPlainText(message);
        statusBar()->showMessage(message, 10000);
    });
    connect(editor->document(), &QTextDocument::modificationChanged, this, &HiasmQtMainWindow::updateWindowTitle);
    connect(editor->document(), &QTextDocument::contentsChanged, this, &HiasmQtMainWindow::updatePalette);
    connect(editor->document(), &QTextDocument::contentsChanged, this, &HiasmQtMainWindow::updateBuildSettings);
    const auto name = fileName.isEmpty() ? trMain(kUntitled) : QFileInfo(fileName).fileName();
    const int index = ui_.tabs->addTab(editor, name);
    ui_.tabs->setCurrentIndex(index);
    updateWindowTitle();
    editor->runEditorScripts(QStringLiteral("Load"));
}

void HiasmQtMainWindow::openSchemeDialog() {
    const auto fileName = QFileDialog::getOpenFileName(this, trMain("Open scheme"), studioSettings().value("general/projectFolder").toString(),
        trMain("HiAsm schemes (*.sha);;All files (*)"));
    if (!fileName.isEmpty() && !openScheme(fileName))
        QMessageBox::warning(this, trMain("Open scheme"), trMain("The scheme could not be opened."));
}

bool HiasmQtMainWindow::saveCurrent() {
    auto *editor = currentEditor();
    if (!editor) return false;
    return editor->fileName().isEmpty() || isInLegacyInstallation(editor->fileName())
        ? saveEditorAs(editor) : saveEditor(editor, editor->fileName());
}

bool HiasmQtMainWindow::saveEditor(SchemeEditor *editor, const QString &fileName, bool copy) {
    if (isInLegacyInstallation(fileName)) {
        QMessageBox::warning(this, trMain("Save scheme"), trMain("Save the scheme outside the HiAsm 4 installation."));
        return false;
    }
    if (!editor->runEditorScripts(QStringLiteral("SaveBefore"))) return false;
    const auto contents = editor->encodedSource();
    if (!writeSchemeFile(fileName, contents)) {
        QMessageBox::warning(this, trMain("Save scheme"), trMain("The scheme could not be saved."));
        return false;
    }
    // An explicitly saved file must survive even if the user chose a draft directory.
    const auto savedPath = QFileInfo(fileName).canonicalFilePath();
    for (auto work = draftWorkspaces_.begin(); work != draftWorkspaces_.end();) {
        const auto root = QDir(work.value()->path()).canonicalPath();
        const auto relative = QDir(root).relativeFilePath(savedPath);
        if (!root.isEmpty() && !savedPath.isEmpty() && !QDir::isAbsolutePath(relative) &&
            relative != ".." && !relative.startsWith("../")) {
            work.value()->setAutoRemove(false);
            work = draftWorkspaces_.erase(work);
        } else {
            ++work;
        }
    }
    if (copy) {
        statusBar()->showMessage(trMain("Scheme saved"), 3000);
        editor->runEditorScripts(QStringLiteral("Save"));
        return true;
    }
    editor->setSavedFile(fileName, schemeFileFormat(contents));
    draftWorkspaces_.remove(editor);
    ui_.tabs->setTabText(ui_.tabs->indexOf(editor), QFileInfo(fileName).fileName());
    editor->document()->setModified(false);
    updateWindowTitle();
    updateProjectPanels();
    statusBar()->showMessage(trMain("Scheme saved"), 3000);
    editor->runEditorScripts(QStringLiteral("Save"));
    return true;
}

bool HiasmQtMainWindow::saveCurrentAs() {
    auto *editor = currentEditor();
    return editor && saveEditorAs(editor);
}

bool HiasmQtMainWindow::saveEditorAs(SchemeEditor *editor) {
    const auto settings = studioSettings();
    const auto folder = settings.value("general/projectFolder").toString().trimmed();
    const auto directory = !folder.isEmpty() && QDir(folder).exists() && !isInLegacyInstallation(folder) ? QDir(folder) :
        isInLegacyInstallation(editor->fileName()) ? QDir::home() : QDir::current();
    auto seed = QFileInfo(editor->fileName()).fileName();
    if (seed.isEmpty()) {
        const auto mask = QFileInfo(settings.value("general/projectName", "Project%num%.sha").toString().trimmed()).fileName();
        seed = mask.isEmpty() ? QStringLiteral("Project%num%.sha") : mask;
        if (seed.contains("%num%")) {
            for (int number = 1; number <= 10000; ++number) {
                auto candidate = seed;
                candidate.replace("%num%", QString::number(number));
                if (directory.exists(candidate)) continue;
                seed = candidate;
                break;
            }
        }
    }
    const auto fileName = QFileDialog::getSaveFileName(this, trMain("Save scheme"), directory.filePath(seed),
        trMain("HiAsm schemes (*.sha);;All files (*)"));
    return !fileName.isEmpty() && saveEditor(editor, fileName);
}

void HiasmQtMainWindow::saveScheme() { saveCurrent(); }
void HiasmQtMainWindow::closeCurrent() { closeEditor(ui_.tabs->currentIndex()); }

bool HiasmQtMainWindow::confirmClose(SchemeEditor *editor) {
    if (!editor->document()->isModified())
        return true;
    if (studioSettings().value("general/saveNamedChanges", false).toBool() && !editor->fileName().isEmpty() &&
        !isInLegacyInstallation(editor->fileName())) return saveEditor(editor, editor->fileName());
    const auto name = ui_.tabs->tabText(ui_.tabs->indexOf(editor));
    const auto answer = QMessageBox::question(this, trMain("Close scheme"),
        trMain("Save changes to %1 before closing?").arg(name),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save) {
        return editor->fileName().isEmpty() || isInLegacyInstallation(editor->fileName())
            ? saveEditorAs(editor) : saveEditor(editor, editor->fileName());
    }
    return answer == QMessageBox::Discard;
}

void HiasmQtMainWindow::closeEditor(int index) {
    auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(index));
    if (editor && confirmClose(editor)) {
        draftWorkspaces_.remove(editor);
        ui_.tabs->removeTab(index);
        delete editor;
    }
}

void HiasmQtMainWindow::closeEvent(QCloseEvent *event) {
    if (process_ && !ui_.actionStop->isEnabled()) {
        // Let the compiler helper reap CMake and its compiler children first.
        closeAfterBuild_ = true;
        event->ignore();
        return;
    }
    closeAfterBuild_ = false;
    for (int i = 0; i < ui_.tabs->count(); ++i) {
        auto *editor = qobject_cast<SchemeEditor *>(ui_.tabs->widget(i));
        if (editor && !confirmClose(editor)) {
            event->ignore();
            return;
        }
    }
    if (process_) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(3000);
    }
    saveStudioSession();
    QMainWindow::closeEvent(event);
}

bool HiasmQtMainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == ui_.tabs->tabBar() && event->type() == QEvent::MouseMove &&
        studioSettings().value("appearance/tabMode", "click") == "hover") {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const int index = ui_.tabs->tabBar()->tabAt(mouse->position().toPoint());
        if (index >= 0 && mouse->buttons() == Qt::NoButton) ui_.tabs->setCurrentIndex(index);
    }
    if (event->type() == QEvent::KeyRelease && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Alt &&
        QApplication::activeWindow() == this && !studioSettings().value("appearance/showMenu", true).toBool())
        ui_.menuBar->setVisible(ui_.menuBar->isHidden());
    return QMainWindow::eventFilter(watched, event);
}

void HiasmQtMainWindow::runCurrent() {
    startBuild(LaunchMode::Run);
}

void HiasmQtMainWindow::buildCurrent() {
    startBuild(LaunchMode::Build);
}

void HiasmQtMainWindow::updateProjectCatalog() {
    projectCatalog_->clear();
    const auto roots = nativePackRoots();
    QSet<QString> seen;
    const auto addNative = [&](const QString &id) {
        if (seen.contains(id)) return;
        seen.insert(id);
        for (const auto &root : roots) {
            const auto package = packageDirectory(root, id);
            const auto examples = packageDirectory(package, "example");
            if (examples.isEmpty()) continue;
            projectCatalog_->addExamples(id == "_base" ? QStringLiteral("Core") : id, examples,
                packageDirectory(QDir(package).filePath("lang/ru"), "example"));
            break;
        }
    };
    for (const auto *id : {"_base", "cpp", "fasm2", "web", "modules"}) addNative(QString::fromLatin1(id));
    for (const auto &root : roots) {
        for (const auto &dir : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const auto id = dir.fileName().toLower();
            if (seen.contains(id) || !QFileInfo(QDir(dir.filePath()).filePath("conf")).isDir()) continue;
            if (id == "fasm" && nativePackagePath(id).isEmpty()) continue;
            addNative(id);
        }
    }
    for (const auto &pack : legacyPackDirectories())
        projectCatalog_->addDirectory(pack.fileName(), packageDirectory(pack.filePath(), "example"));
}

void HiasmQtMainWindow::updateProjectPanels() {
    auto *editor = currentEditor();
    const auto path = editor ? editor->fileName() : QString();
    repository_->setProject(path, editor != nullptr);
    terminal_->setProjectDirectory(path.isEmpty() || !studioSettings().value("integration/projectTerminal", true).toBool() ?
                                  QString() : QFileInfo(path).absolutePath());
    updateBuildSettings();
}

void HiasmQtMainWindow::updateBuildSettings() {
    const auto *editor = currentEditor();
    const auto pack = editor ? editor->packName() : QString();
    const auto mode = editor ? editor->buildMode() : std::nullopt;
    const auto backend = rtcgPackageBackend(pack);
    const bool native = pack == "_base" || !backend.isEmpty();
    buildPackage_->setText(pack.isEmpty() ? trMain("No package selected") :
        trMain("Package: %1").arg(pack) + (native ? QString() :
        '\n' + trMain("Building %1 requires the HiAsm 4 compiler bridge.").arg(pack)));
    buildMode_->setEnabled(mode.has_value());
    buildMode_->setCurrentIndex(mode ? qBound(0, *mode, 1) : -1);
    buildButton_->setEnabled(editor && !process_ && !pack.isEmpty());
    auto *compilerField = findChild<QLineEdit *>("buildCompiler");
    const bool nativeCompiler = backend == "cpp" || pack == "_base";
    compilerField->setReadOnly(!nativeCompiler);
    findChild<QPushButton *>("browseBuildCompiler")->setEnabled(nativeCompiler);
    if (!compilerField->hasFocus()) compilerField->setText(nativeCompiler ? selectedNativeCompiler(pack).program : QString());
    updateDebugActions();
}

void HiasmQtMainWindow::updateDebugActions() {
    const auto *editor = currentEditor();
    const bool enabled = editor && !process_ && editor->supportsSchemeDebugging();
    for (auto *action : {ui_.actionDebug, ui_.actionAnimatedDebug, ui_.actionTrace}) action->setEnabled(enabled);
}

void HiasmQtMainWindow::setDebugPaused(bool paused) {
    debugPaused_ = paused;
    ui_.debugStep->setEnabled(paused);
    ui_.debugContinue->setEnabled(paused);
}

void HiasmQtMainWindow::resumeDebugging(bool step) {
    if (!process_ || !debugPaused_) return;
    if (legacyDebug_) legacyDebug_->resume(step);
    else if (process_->write(step ? "step\n" : "continue\n") < 0) return;
    setDebugPaused(false);
    ui_.debugStatus->setText(trMain("Running scheme"));
}

bool HiasmQtMainWindow::recordTrace(const QByteArray &line, LaunchMode mode) {
    const QByteArray prefix("\036HIASM_EVENT\t");
    if (!line.startsWith(prefix)) return false;
    const auto fields = line.sliced(prefix.size()).trimmed().split('\t');
    const bool named = fields.size() == 7;
    if (!named && fields.size() != 5) return false;
    bool sourceOk, targetOk;
    const int source = fields.at(0).toInt(&sourceOk), target = fields.at(2).toInt(&targetOk);
    if (!sourceOk || !targetOk || (fields.last() != "0" && fields.last() != "1")) return false;
    const auto sourcePort = QString::fromUtf8(fields.at(1)), targetPort = QString::fromUtf8(fields.at(3));
    addTrace(source, sourcePort, target, targetPort, mode == LaunchMode::Debug && fields.last() == "1", mode,
             named ? QString::fromUtf8(fields.at(4)) : QString(), named ? QString::fromUtf8(fields.at(5)) : QString());
    return true;
}

void HiasmQtMainWindow::addTrace(int source, const QString &sourcePort, int target, const QString &targetPort,
                                bool paused, LaunchMode mode, const QString &sourceName, const QString &targetName) {
    const auto endpoint = [this](int id, const QString &name, const QString &port) {
        return QStringLiteral("%1%2.%3").arg(name.isEmpty() ? traceElementNames_.value(id) : name, QString::number(id), port);
    };
    auto *item = new QTreeWidgetItem(ui_.debugTrace, {QString::number(++traceSequence_),
        endpoint(source, sourceName, sourcePort), endpoint(target, targetName, targetPort)});
    item->setData(1, Qt::UserRole, source);
    item->setData(2, Qt::UserRole, target);
    item->setData(1, Qt::UserRole + 1, sourcePort);
    item->setData(2, Qt::UserRole + 1, targetPort);
    if (ui_.debugTrace->topLevelItemCount() > 2000) delete ui_.debugTrace->takeTopLevelItem(0);
    if (paused) {
        setDebugPaused(true);
        ui_.debugStatus->setText(trMain("Paused at %1").arg(item->text(1)));
    }
    if ((paused || mode == LaunchMode::Animated) && debugEditor_ == currentEditor()) focusTrace(item);
    ui_.debugTrace->scrollToBottom();
}

void HiasmQtMainWindow::focusTrace(QTreeWidgetItem *item) {
    if (!debugEditor_ || debugEditor_->document()->revision() != debugRevision_) return;
    ui_.tabs->setCurrentWidget(debugEditor_);
    debugEditor_->focusTracedConnection(item->data(1, Qt::UserRole).toInt(), item->data(1, Qt::UserRole + 1).toString(),
                                       item->data(2, Qt::UserRole).toInt(), item->data(2, Qt::UserRole + 1).toString());
}

void HiasmQtMainWindow::showBuildError(const QString &scheme, const QString &message, int line) {
    const auto name = scheme.isEmpty() ? trMain(kUntitled) : QFileInfo(scheme).fileName();
    auto *item = new QTreeWidgetItem(ui_.errors, {name,
        line > 0 ? QString::number(line) : QString(), message});
    item->setData(0, Qt::UserRole, scheme);
    item->setToolTip(2, message);
    ui_.errorsDock->show();
    ui_.errorsDock->raise();
}

void HiasmQtMainWindow::startBuild(LaunchMode mode) {
    auto *editor = currentEditor();
    if (process_ || !editor) return;
    const bool tracing = tracedRun(mode);
    const bool run = mode != LaunchMode::Build;
    if (tracing && !editor->supportsSchemeDebugging()) return;
    ui_.errors->clear();
    buildErrorEditor_ = editor;
    if (!editor->runEditorScripts(QStringLiteral("CmdEvent"), QStringLiteral("build"))) return;
    const auto pack = editor->packName();
    const bool externalSource = isInLegacyInstallation(editor->fileName());
    const bool modified = editor->document()->isModified();
    bool protectedDraft = false;
#ifdef Q_OS_WIN
    const QFileInfo original(editor->fileName());
    if (modified && !externalSource && !editor->fileName().isEmpty() &&
        isInstalledExampleDirectory(original.absolutePath(), installedPacksDirectory()))
        protectedDraft = buildAccessDenied(original.absoluteFilePath());
#endif
    if (!editor->fileName().isEmpty() && !externalSource && !protectedDraft && modified && !saveCurrent()) return;
    const auto fileName = editor->fileName();
    auto diagram = readSchemeDiagram(editor->source());
    if (diagram.errorLine) {
        showBuildError(fileName, trMain("Invalid scheme."), diagram.errorLine);
        return;
    }
    LegacyProject legacy;
    try {
        legacy = legacyProject(pack, diagram);
    } catch (const std::exception &e) {
        showBuildError(fileName, QString::fromUtf8(e.what()));
        return;
    }
    const bool legacyBuild = !legacy.directory.isEmpty();
    std::shared_ptr<QTemporaryDir> workspace;
    QString input = fileName;
    if (input.isEmpty() || externalSource || protectedDraft) {
        workspace = draftWorkspace(editor);
        if (!workspace) {
            showBuildError(fileName, trMain("Could not create the temporary project directory."));
            return;
        }
        const auto temporaryName = fileName.isEmpty() ? QStringLiteral("Project.sha") :
            externalSource ? QFileInfo(fileName).completeBaseName() + ".sha" : QFileInfo(fileName).fileName();
        input = workspace->filePath(temporaryName);
        if (!writeSchemeFile(input, editor->encodedSource())) {
            showBuildError(fileName, trMain("Could not write the temporary scheme."));
            return;
        }
    }
    const QFileInfo scheme(input);
    const auto sourceDir = protectedDraft ? QFileInfo(fileName).absoluteDir() : scheme.absoluteDir();
    const bool cppBackend = rtcgPackageBackend(pack) == "cpp";
    if (cppBackend) PackagePorts::pruneInactivePlatformSchemes(diagram);
    const bool webWidgets = cppBackend && schemeWebWidgets(diagram).needsWebEngine();
#ifdef Q_OS_WIN
    const QString webBuildDir = QStringLiteral("build/qt-webview2");
#else
    const QString webBuildDir = QStringLiteral("build/qt-webengine");
#endif
    QString buildDir = legacyBuild ? QStringLiteral("build")
        : webWidgets ? webBuildDir : QStringLiteral("build/qt-native");
    if (tracing) buildDir += "-debug";
    const QDir directory(sourceDir.absoluteFilePath(buildDir));
    bool createBuildDirectory = true;
#ifdef Q_OS_WIN
    createBuildDirectory = !installedExampleBuild(directory.filePath("output"), installedPacksDirectory()).has_value();
#endif
    if (isInLegacyInstallation(directory.absolutePath()) || (createBuildDirectory && !directory.mkpath("."))) {
        showBuildError(fileName, trMain("Could not create the build directory."));
        return;
    }
    ProjectType type = ProjectType::Unknown;
    if (!diagram.layers.empty())
        for (const auto &e : diagram.layers.first().elements)
            if ((type = projectType(e.name, pack)) != ProjectType::Unknown) break;
    const auto output = directory.absoluteFilePath(scheme.completeBaseName() + (legacyBuild ? '.' + legacy.suffix : artifactSuffix(type)));
    const auto builder = QCoreApplication::applicationDirPath() + "/hiasm" + artifactSuffix(ProjectType::Console);
    const bool standalone = legacyBuild ? pack != "pocketpc" && legacy.suffix.compare("exe", Qt::CaseInsensitive) == 0 &&
        legacy.entry != "Service" && legacy.entry != "NTService" :
        !textArtifact(type) && !sharedArtifact(type) && type != ProjectType::WindowsService;
    if (legacyBuild && tracing) {
        const int delay = mode == LaunchMode::Animated ? qBound(20, studioSettings().value("debug/animationMs", 180).toInt(), 2000) : 0;
        auto session = std::make_unique<LegacyDebugSession>(mode == LaunchMode::Debug, delay, pack == "fasm");
        if (!session->start()) {
            showBuildError(fileName, trMain("Could not start the HiAsm 4 debugger connection."));
            return;
        }
        connect(session.get(), &LegacyDebugSession::linkReached, this,
            [this, mode](int source, const QString &from, int target, const QString &to, bool paused) {
                addTrace(source, from, target, to, paused, mode);
            });
        legacyDebug_ = std::move(session);
    }
    ui_.debugDock->show();
    ui_.debugDock->raise();
    ui_.debugTabs->setCurrentWidget(ui_.debugLogPage);
    ui_.debugOutput->clear();
    if (protectedDraft)
        ui_.debugOutput->appendPlainText(trMain("Building with the changes in the editor. The example file stays unchanged."));
    ui_.debugTrace->clear();
    traceSequence_ = 0;
    traceElementNames_.clear();
    if (tracing)
        for (const auto &layer : diagram.layers)
            for (const auto &element : layer.elements)
                traceElementNames_.try_emplace(element.id, element.name);
    if (debugEditor_) debugEditor_->clearTracedConnection();
    debugEditor_ = tracing ? editor : nullptr;
    debugRevision_ = editor->document()->revision();
    if (run && !standalone) ui_.debugOutput->appendPlainText(trMain("This project builds an artifact for an external host."));
    QStringList runCommand;
    if (run && standalone) {
#ifndef Q_OS_WIN
        if (legacyBuild) runCommand.append(legacyWineProgram());
#endif
        runCommand.append(output);
    }
    startProcess(builder, {tracing ? "--build-debug" : "--build", scheme.absoluteFilePath(), output},
                 legacyBuild ? directory.absolutePath() : sourceDir.absolutePath(), mode, fileName, runCommand, workspace);
}

void HiasmQtMainWindow::startProcess(const QString &program, const QStringList &args,
                                     const QString &directory, LaunchMode mode, std::optional<QString> scheme, const QStringList &runCommand,
                                     const std::shared_ptr<QTemporaryDir> &workspace) {
    auto *p = new QProcess(this);
    // Keep the working directory alive until the process stops, even if the draft tab closes.
    if (workspace)
        connect(p, &QObject::destroyed, [keep = workspace]() mutable { keep.reset(); });
    process_ = p;
    const bool building = scheme.has_value();
    const bool tracing = !building && tracedRun(mode);
    ui_.actionStop->setEnabled(!building);
    ui_.debugStatus->setText(trMain(building ? "Compiling scheme" : "Running scheme"));
    updateWindowTitle();
    updateBuildSettings();
    p->setWorkingDirectory(directory);
    auto env = QProcessEnvironment::systemEnvironment();
    env.remove("HIASM_TRACE_MODE");
    if (building && legacyDebug_) {
        env.insert("HIASM4_DEBUG_PORT", QString::number(legacyDebug_->port()));
        env.insert("HIASM4_DEBUG_MAP", legacyDebug_->mapPath());
    }
    if (tracing) env.insert("HIASM_TRACE_MODE", mode == LaunchMode::Debug ? "debug" :
        mode == LaunchMode::Animated ? "animated" : "trace");
    if (tracing && mode == LaunchMode::Animated)
        env.insert("HIASM_TRACE_DELAY_MS", QString::number(qBound(20, studioSettings().value("debug/animationMs", 180).toInt(), 2000)));
    const QString appDir = QCoreApplication::applicationDirPath();
    env.insert("PATH", appDir + QDir::listSeparator() + env.value("PATH"));
    const auto programDir = QFileInfo(program).absolutePath();
    if (!building && QDir(programDir + "/platforms").exists()) env.insert("QT_PLUGIN_PATH", programDir);
    else if (QDir(appDir + "/platforms").exists()) env.insert("QT_PLUGIN_PATH", appDir);
    if (building && currentEditor()) {
        const auto pack = currentEditor()->packName();
        if (rtcgPackageBackend(pack) == "cpp" || pack == "_base") {
            const auto compiler = selectedNativeCompiler(pack);
            if (!compiler.program.isEmpty()) env.insert("CXX", compiler.program);
            if (!compiler.arguments.isEmpty()) env.insert("HIASM_CXX_FLAGS", compiler.arguments);
        }
    }
    p->setProcessEnvironment(env);
    auto *log = building || tracing ? ui_.debugOutput : terminal_->showRunOutput();
    if (tracing) {
        ui_.debugDock->show();
        ui_.debugDock->raise();
        ui_.debugTabs->setCurrentWidget(ui_.debugTracePage);
    } else if (!building) {
        ui_.terminalDock->show();
        ui_.terminalDock->raise();
    }
    const auto diagnostics = std::make_shared<QString>();
    const auto append = [log](const QString &text) {
        auto cursor = log->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(text);
        log->setTextCursor(cursor);
        log->ensureCursorVisible();
    };
    const auto stdoutDecoder = std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    const auto stderrDecoder = std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    const auto buildOutput = std::make_shared<QString>();
    const auto readOutput = [p, append, stdoutDecoder, buildOutput, building] {
        const QString output = (*stdoutDecoder)(p->readAllStandardOutput());
        append(output);
        if (building) *buildOutput = (*buildOutput + output).right(65536);
    };
    const auto traceBuffer = std::make_shared<QByteArray>();
    const auto readError = [this, p, append, stderrDecoder, diagnostics, building, tracing, traceBuffer, mode] {
        auto bytes = p->readAllStandardError();
        if (!tracing) {
            const QString output = (*stderrDecoder)(bytes);
            append(output);
            if (building) *diagnostics = (*diagnostics + output).right(65536);
            return;
        }
        *traceBuffer += bytes;
        constexpr auto marker = "\036HIASM_EVENT\t";
        qsizetype start = 0;
        while (true) {
            const auto end = traceBuffer->indexOf('\n', start);
            if (end < 0) break;
            const auto line = traceBuffer->mid(start, end - start + 1);
            const auto record = line.indexOf(marker);
            if (record >= 0 && recordTrace(line.sliced(record), mode)) {
                if (record > 0) append((*stderrDecoder)(line.first(record)));
            } else {
                append((*stderrDecoder)(line));
            }
            start = end + 1;
        }
        traceBuffer->remove(0, start);
        if (traceBuffer->size() > 65536) {
            append((*stderrDecoder)(traceBuffer->first(traceBuffer->size() - 4096)));
            *traceBuffer = traceBuffer->last(4096);
        }
    };
    connect(p, &QProcess::readyReadStandardOutput, this, readOutput);
    connect(p, &QProcess::readyReadStandardError, this, readError);
    auto clearProcess = [this, p, building] {
        process_ = nullptr;
        if (!building) legacyDebug_.reset();
        ui_.actionStop->setEnabled(false);
        setDebugPaused(false);
        p->deleteLater();
        updateWindowTitle();
        updateBuildSettings();
        if (closeAfterBuild_) QMetaObject::invokeMethod(this, &QWidget::close, Qt::QueuedConnection);
    };
    connect(p, &QProcess::errorOccurred, this, [this, p, log, scheme, clearProcess](QProcess::ProcessError error) {
        if (!p->property("stopRequested").toBool()) log->appendPlainText(p->errorString());
        if (error != QProcess::FailedToStart) return;
        legacyDebug_.reset();
        ui_.debugStatus->setText(trMain("Could not start the process."));
        if (scheme) showBuildError(*scheme, p->errorString());
        clearProcess();
    });
    connect(p, &QProcess::finished, this, [this, p, log, directory, mode, scheme, runCommand, workspace, diagnostics,
            buildOutput, clearProcess, readOutput, readError, append, stderrDecoder, traceBuffer](int code, QProcess::ExitStatus status) {
        readOutput();
        readError();
        if (!traceBuffer->isEmpty()) append((*stderrDecoder)(*traceBuffer));
        const bool stopped = p->property("stopRequested").toBool();
        clearProcess();
        const auto exitMessage = stopped ? trMain("Execution stopped.") : status == QProcess::CrashExit ?
            trMain("The process crashed.") : trMain("Process exited with code %1.").arg(code);
        ui_.debugStatus->setText(exitMessage);
        log->appendPlainText(exitMessage);
        if (code != 0 || status != QProcess::NormalExit) {
            legacyDebug_.reset();
            if (!scheme) return;
            auto messages = diagnostics->trimmed().split(u'\n', Qt::SkipEmptyParts);
            static const QRegularExpression diagnostic(QStringLiteral(R"((?:\berror:|^CMake Error\b|^FAILED:))"));
            for (const auto &line : buildOutput->split(u'\n'))
                if (diagnostic.match(line).hasMatch() && !messages.contains(line.trimmed())) messages.append(line.trimmed());
            if (messages.isEmpty()) showBuildError(*scheme, exitMessage);
            for (const auto &message : messages) {
                const auto trimmed = message.trimmed();
                if (!trimmed.isEmpty()) showBuildError(*scheme, trimmed);
            }
        } else if (!closeAfterBuild_ && !runCommand.isEmpty()) {
            if (legacyDebug_ && !legacyDebug_->loadPoints()) {
                legacyDebug_.reset();
                showBuildError(scheme.value_or(QString{}), trMain("Could not read the HiAsm 4 debugger point map."));
                return;
            }
            startProcess(runCommand.first(), runCommand.sliced(1), directory, mode, std::nullopt, {}, workspace);
        } else legacyDebug_.reset();
    });
    p->start(program, args);
}

void HiasmQtMainWindow::showAbout() {
    QDialog dialog(this);
    Ui::AboutDialog about;
    about.setupUi(&dialog);
    about.logo->setPixmap(QIcon(studioLogoPath()).pixmap(QSize(32, 32), dialog.devicePixelRatioF()));
    about.programName->setText(QStringLiteral("HiAsm " HIASM_QT_VERSION));
    about.buttons->button(QDialogButtonBox::Close)->setText(trMain("Close"));
    QFile license(QStringLiteral(":/hiasm/license"));
    if (license.open(QIODevice::ReadOnly | QIODevice::Text))
        about.licenseText->setPlainText(QString::fromUtf8(license.readAll()));
    dialog.exec();
}

void HiasmQtMainWindow::updateWindowTitle() {
    const auto *editor = currentEditor();
    const auto fileName = editor ? editor->fileName() : QString();
    const auto name = fileName.isEmpty() ? trMain(kUntitled) : QFileInfo(fileName).fileName();
    setWindowTitle(name + (editor && editor->document()->isModified() ? QStringLiteral(" *") : QString()) + QStringLiteral(" - HiAsm"));
    if (saveAction_) saveAction_->setEnabled(editor != nullptr);
    ui_.actionSaveAs->setEnabled(editor != nullptr);
    if (closeAction_) closeAction_->setEnabled(editor != nullptr);
    if (runAction_) runAction_->setEnabled(editor && !process_);
    if (buildAction_) buildAction_->setEnabled(editor && !process_);
}
