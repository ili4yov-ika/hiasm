#pragma once

#include <QMainWindow>
#include <QHash>
#include <QPointer>
#include <QProcess>
#include <memory>
#include <optional>
#include "legacy_debug.h"
#include "studio_tools.h"
#include "ui_MainWindow.h"

class SchemeEditor;
class TerminalPanel;
class RepositoryPanel;
class ProjectTree;
class QLabel;
class QComboBox;
class QPushButton;
class QTemporaryDir;
class QToolButton;
class QToolBar;
class QTimer;
class QLocalServer;

class HiasmQtMainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit HiasmQtMainWindow(QWidget *parent = nullptr, bool restoreSession = false);
    bool openScheme(const QString &fileName);
    bool saveCurrent();
    bool saveCurrentAs();
    int editorCount() const;
    int dockCount() const;

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void newScheme();
    void openSchemeDialog();
    void saveScheme();
    void closeCurrent();
    void showAbout();
    void runCurrent();
    void buildCurrent();
    void updateWindowTitle();
    void updateProperties();
    void editProperty(const QString &name = {});
    void updatePalette();
    void updateBuildSettings();

private:
    enum class LaunchMode { Build, Run, Debug, Animated, Trace };
    static bool tracedRun(LaunchMode mode) { return mode != LaunchMode::Build && mode != LaunchMode::Run; }
    void createActions();
    void createEditMenu();
    void createEditorMenu();
    void createToolsMenu();
    void createToolbarMenus();
    QList<QPair<CommandTarget, QWidget *>> commandSurfaces() const;
    void initializeCommandLayouts();
    void applyCommandLayouts();
    void updateStudioPreferences();
    void updateMcpConnection(bool enabled);
    QJsonObject handleMcpIdeTool(const QString &tool, const QJsonObject &args);
    void captureScreenshot();
    void restoreStudioSession();
    void saveStudioSession();
    void updateEditActions();
    void updateEditorActions();
    void findInEditor(bool next);
    void editSelectionComment();
    void editSelectionColor();
    void saveSelectionTemplate();
    void createCustomElement();
    void createMenus();
    void createDocks();
    void createQuickPanelMenu();
    void loadQuickPanels(const QString &pack);
    void saveQuickPanels() const;
    void updateQuickPanelMenu();
    void updateQuickPanelActions();
    void addQuickPanel(const QStringList &elements = {});
    void showPalettePanelMenu(const QPoint &position, const QStringList &elements = {});
    void setQuickPanelsVisible(bool visible, const QString &name = {});
    void armPaletteElement(const QString &name, const QIcon &icon);
    void addEditor(SchemeEditor *editor);
    void createFromTemplate(const QString &templatePath);
    SchemeEditor *currentEditor() const;
    std::shared_ptr<QTemporaryDir> draftWorkspace(SchemeEditor *editor);
    void addPathPropertyEditors(QTreeWidgetItem *item, const QString &name, const QString &value, const QString &mode);
    bool saveEditor(SchemeEditor *editor, const QString &fileName, bool copy = false);
    bool saveEditorAs(SchemeEditor *editor);
    bool confirmClose(SchemeEditor *editor);
    void closeEditor(int index);
    void startBuild(LaunchMode mode);
    void startProcess(const QString &program, const QStringList &args, const QString &directory,
                      LaunchMode mode,
                      std::optional<QString> scheme = {}, const QStringList &runCommand = {},
                      const std::shared_ptr<QTemporaryDir> &workspace = {});
    void updateDebugActions();
    void setDebugPaused(bool paused);
    void resumeDebugging(bool step);
    bool recordTrace(const QByteArray &line, LaunchMode mode);
    void addTrace(int source, const QString &sourcePort, int target, const QString &targetPort, bool paused, LaunchMode mode,
                  const QString &sourceName = {}, const QString &targetName = {});
    void focusTrace(QTreeWidgetItem *item);
    void showBuildError(const QString &scheme, const QString &message, int line = 0);
    void updateProjectCatalog();
    void updateProjectPanels();
    bool openFromPanel(const QString &path);

    Ui::MainWindow ui_;
    QAction *saveAction_ = nullptr;
    QAction *closeAction_ = nullptr;
    QAction *runAction_ = nullptr;
    QAction *buildAction_ = nullptr;
    QProcess *process_ = nullptr;
    QHash<SchemeEditor *, std::shared_ptr<QTemporaryDir>> draftWorkspaces_;
    QPointer<SchemeEditor> buildErrorEditor_;
    QPointer<SchemeEditor> debugEditor_;
    std::unique_ptr<LegacyDebugSession> legacyDebug_;
    QHash<int, QString> traceElementNames_;
    int debugRevision_ = -1;
    quint64 traceSequence_ = 0;
    bool debugPaused_ = false;
    bool closeAfterBuild_ = false;
    QString palettePack_;
    struct QuickPanel {
        QString name;
        QStringList elements;
        bool visible = true;
        QToolBar *bar = nullptr;
    };
    QuickPanel *quickPanel(const QString &name);
    void createQuickPanelBar(QuickPanel &panel);
    void populateQuickPanelBar(QuickPanel &panel);
    void showQuickPanelContextMenu(const QString &name, const QPoint &position);
    QString quickPanelPack_;
    QList<QuickPanel> quickPanels_;
    QAction *addQuickPanelAction_ = nullptr;
    QMenu *quickPanelsMenu_ = nullptr;
    QAction *showQuickPanelsAction_ = nullptr;
    QAction *hideQuickPanelsAction_ = nullptr;
    TerminalPanel *terminal_ = nullptr;
    RepositoryPanel *repository_ = nullptr;
    ProjectTree *projectCatalog_ = nullptr;
    QLabel *buildPackage_ = nullptr;
    QComboBox *buildMode_ = nullptr;
    QTimer *autosave_ = nullptr;
    QMenu *toolbarDebugMenu_ = nullptr;
    QMenu *toolbarCompilerMenu_ = nullptr;
    CommandActions commandActions_;
    CommandLayouts commandDefaults_;
    CommandLayouts commandLayouts_;
    QList<QAction *> contextCommands_;
    QPushButton *buildButton_ = nullptr;
    QToolButton *propertyPoints_ = nullptr;
    QToolButton *propertySystem_ = nullptr;
    QLabel *propertyDescription_ = nullptr;
    quint64 propertyRevision_ = 0;
    QLocalServer *mcpConnection_ = nullptr;
};
