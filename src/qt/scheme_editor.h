#pragma once

#include <QWidget>
#include <QCursor>
#include <QImage>
#include <QHash>
#include <QPen>
#include <QPointer>
#include <QSet>
#include <functional>
#include "scheme_diagram.h"
#include "ui_SchemeEditor.h"

class QGraphicsRectItem;
class QGraphicsScene;
class QGraphicsPathItem;
class FormCanvas;
class ExternalFormEditor;
class QNetworkAccessManager;
struct ElementConfig;

QString initialElementSource(const QString &pack, const QString &name, const ElementConfig &config, int ownerId,
                             const QPoint &position, std::optional<QPoint> formPosition,
                             const std::function<int()> &allocateId);

struct SchemeEditState {
    bool cut = false;
    bool copy = false;
    bool paste = false;
    bool remove = false;
    bool selection = false;
    bool frozen = false;
    bool copyLink = false;
    bool order = false;
    bool group = false;
    bool ungroup = false;
    bool clearLinks = false;
    bool connect = false;
    bool move = false;
    bool saveTemplate = false;
    bool replace = false;
};

struct SchemeFileFormat {
    QByteArray lineEnding = "\n";
    bool utf8Bom = false;
    bool windows1251 = false;
};

class SchemeEditor final : public QWidget {
    Q_OBJECT
public:
    enum class DiagramTool { None, SlideDown, SlideRight, SlideDiagonal, AddHint, RemoveHint };
    explicit SchemeEditor(const QString &source, const QString &fileName, const SchemeFileFormat &format,
                          QWidget *parent = nullptr);

    ~SchemeEditor() override;
    QTextDocument *document() const;
    QString source() const;
    int currentLayerIndex() const { return navigation_.last().layer; }
    QWidget *captureSurface() const;
    void updateStudioPreferences();
    void reloadElementDefinitions();
    void setContextCommands(const QList<QAction *> &commands) { contextCommands_ = commands; }
    QByteArray encodedSource() const;
    QString packName() const;
    bool isFormEditorOpen() const;
    bool isFormView() const;
    bool hasEditableForm() const { return isFormView() && formAvailable_; }
    bool externalFormAvailable() const;
    void openExternalForm();
    void setFormView(bool enabled);
    bool canGoToParentComponent() const { return navigation_.size() > 1; }
    void goToParentComponent();
    bool canEditCompositeComponent() const { return selectedCompositeIndex() >= 0; }
    void editCompositeComponent();
    bool insertElement(const QString &name);
    bool armPlacement(const QString &name, const QIcon &icon);
    void showDiagram();
    void showSource();
    void showSourceLine(int line);
    std::optional<int> buildMode() const;
    void setBuildMode(int mode);
    bool supportsSchemeDebugging() const;
    bool runEditorScripts(const QString &hook, const QString &argument = {}, std::optional<int> button = {});
    void focusTracedConnection(int from, const QString &source, int to, const QString &target);
    void clearTracedConnection();
    QString fileName() const { return fileName_; }
    void setSavedFile(const QString &fileName, const SchemeFileFormat &format) { fileName_ = fileName; format_ = format; }
    QList<QPair<QString, QString>> selectedProperties() const;
    void deleteSelection();
    bool connectPorts(int fromId, const QString &fromPoint, int toId, const QString &toPoint);
    bool changeSelectedProperty(int row, const QString &value);
    bool changeSelectedProperty(const QString &name, const QString &value);
    bool changeSelectedPath(const QString &name, const QString &value, bool relative);
    QStringList selectedTranslations() const;
    std::optional<bool> selectedTranslationState(const QString &name) const;
    bool changeSelectedTranslation(const QString &name, bool enabled);
    bool selectedPointEnabled(const QString &name) const;
    bool changeSelectedPoint(const QString &name, bool enabled);
    SchemeEditState editState() const;
    void cutSelection();
    void copySelection();
    void pasteSelection();
    void copySelectionLink();
    void toggleSelectionFreeze();
    void orderSelection(bool front);
    void groupSelection(bool create);
    void clearSelectionLinks();
    void connectSelection();
    void moveSelectionTo();
    QString selectionFragment() const;
    QString selectedValue(const QString &name) const;
    void setSelectionValue(const QString &name, const QString &value);
    void chooseReplacement();
    bool diagramActive() const;
    bool canSearch() const { return editingSource() || diagramActive(); }
    bool canZoom(bool in) const;
    void changeZoom(int amount);
    void activateDiagramTool(DiagramTool tool);
    bool canAlignSelection() const;
    void alignSelection(Qt::Alignment edge);
    void selectAll();
    QString searchText() const { return searchText_; }
    bool findNext(const QString &text, bool restart);
    bool linkHintsVisible() const { return linkHintsVisible_; }
    void setLinkHintsVisible(bool visible);
    bool hasLinkHints() const;
    static constexpr int firstPropertyRow = 4; // Element, ID, X and Y precede serialized properties.

signals:
    void selectionChanged();
    void editorActionStateChanged();
    void primaryPropertyRequested();
    void relatedSchemeRequested(const QString &fileName);
    void editorNotice(const QString &message);
    void externalFormError(const QString &reason);

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool changeSelectedProperty(const QString &name, const QString &value, std::optional<bool> pathRelative);
    friend class ExternalFormEditor;
    using TextEdits = QList<QPair<SchemeTextSpan, QString>>;
    struct ConnectionChoice {
        int from;
        QString source;
        int to;
        QString target;
    };
    bool editingSource() const;
    QList<int> selectedIndices() const;
    int selectedCompositeIndex() const;
    QSet<int> selectionIds() const;
    void selectIds(const QSet<int> &ids);
    void selectionChangedInScene();
    bool protectedElement(int index) const;
    QString clipboardScope() const;
    bool pasteFragment(const QString &source, bool allowExternalLink = false, std::optional<QPointF> dropOffset = {});
    QList<ConnectionChoice> connectionChoices() const;
    void applySourceEdits(TextEdits edits);
    void refreshDiagram(bool resetNavigation);
    void drawLayer(bool retainView = false);
    void showCoreReport(const SchemeElement &element);
    void loadCorePicture(const QString &address, bool cache, int refresh);
    void updateNavigation();
    void updatePathHeight();
    void populateChildLevels();
    void addPolymorphicClass(int elementIndex);
    void showCurrentLevel();
    void revealSourceLevel();
    void commitPositions();
    void refreshForm();
    void updateFormPresentation();
    bool insertElement(const QString &name, std::optional<QPoint> position);
    bool insertFormElement(const QString &name, const QPoint &position, int container);
    void cancelPlacement();
    const SchemeElement *inspectedElement() const;
    const SchemeLayer &inspectedLayer() const;
    void enterChild(int index, int childIndex = -1);
    void goToAncestor(int level);
    void commitGeometry(int index, const QRect &rect, bool form, int layer = -1, const QRect &before = {});
    struct WireDrag {
        QGraphicsLineItem *preview;
        int anchorId;
        QString anchorPort;
        int anchorKind;
        int connection;
        QPoint start;
        const QGraphicsItem *tooltipPort = nullptr;
    };
    bool connectFrameEdge(QGraphicsRectItem *frame, const QPointF &at, const WireDrag &drag);
    bool connectPorts(int fromId, const QString &fromPoint, int toId, const QString &toPoint, int replaced);
    void beginWireDrag(QGraphicsItem *point, const QPoint &start);
    void finishWireDrag(const QPoint &position);
    void cancelWireDrag();
    struct WireRouteDrag {
        QList<QPointF> vertices;
        QPointF press;
        int connection;
        qsizetype vertex;
        std::optional<QPointF> insertion;
    };
    bool beginWireRouteDrag(const QPoint &position);
    QList<QPointF> wireRouteAt(const QPoint &position) const;
    void finishWireRouteDrag(const QPoint &position);
    void cancelWireRouteDrag();
    void commitWireBends(int connection, const QList<QPointF> &bends);
    void removeConnection(int index);
    void canvasMenu(const QPoint &point);
    void cancelDiagramTool();
    bool handleDiagramTool(QMouseEvent *event);
    void updateSlide(const QPoint &point);
    void addLinkHint(int index);
    void drawLinkHints(QGraphicsRectItem *item, const SchemeElement &element,
                       const QList<QPair<QString, QString>> &values, const ElementConfig &config);
    bool portUsed(int id, const QString &name) const;
    QGraphicsRectItem *resizePreview_ = nullptr;
    Qt::Edges resizeEdges_;
    int resizeIndex_ = -1;
    std::optional<WireDrag> wireDrag_;
    std::optional<WireRouteDrag> wireRouteDrag_;
    struct CopyDrag { QPoint start; int elementId; };
    std::optional<CopyDrag> copyDrag_;
    QList<QGraphicsPathItem *> wires_;
    QList<QAction *> contextCommands_;
    QGraphicsPathItem *tracedWire_ = nullptr;
    QPen tracedWirePen_;
    int pendingSource_ = 0;
    QString pendingPort_;
    QString placement_;
    QCursor placementCursor_;
    DiagramTool diagramTool_ = DiagramTool::None;
    QGraphicsPathItem *slideGuide_ = nullptr;
    std::optional<QPointF> slideStart_;
    QList<QPair<QGraphicsRectItem *, QPointF>> sliding_;
    bool linkHintsVisible_ = true;
    bool preferredLinkHintsVisible_ = true;
    bool copyOnCtrlDrag_ = false;
    QNetworkAccessManager *pictureNetwork_ = nullptr;
    QHash<QString, QImage> corePictures_;
    QSet<QString> pictureRequests_;
    QString searchText_;
    int searchLayer_ = -1;
    int searchIndex_ = -1;

    Ui::SchemeEditor ui_;
    QGraphicsScene *scene_;
    FormCanvas *form_;
    QWidget *floatingForm_ = nullptr;
    bool formAvailable_ = false;
    bool floatingFormEnabled_ = false;
    bool floatingFormOpen_ = false;
    bool floatingFormEditing_ = false;
    bool floatingFormPositioned_ = false;
    QPointer<ExternalFormEditor> externalForm_;
    QString fileName_;
    SchemeFileFormat format_;
    SchemeDiagram diagram_;
    struct Level { int layer; int ownerId; QString name; int childIndex = 0; QSize dockSize; };
    QList<Level> navigation_{{0, 0, QStringLiteral("ROOT")}};
    QStringList visiblePath_;
    QList<QGraphicsRectItem *> elementItems_;
    QSet<int> previousSelection_;
    QString clipboardToken_;
    bool diagramDirty_ = true;
};
