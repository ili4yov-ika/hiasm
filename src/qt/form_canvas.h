#pragma once

#include "scheme_diagram.h"
#include <QCursor>
#include <QIcon>
#include <QWidget>
#include <optional>

class QLabel;
class QScrollArea;
class QStyle;
class QToolButton;
class QTimer;
class FormCanvas final : public QWidget {
    Q_OBJECT
public:
    enum Binding { BindEdges = 1, BindCenter = 2, BindPadding = 4 };
    Q_DECLARE_FLAGS(Bindings, Binding)

    explicit FormCanvas(QWidget *parent = nullptr);
    static void rememberApplicationStyle();
    static Bindings bindings();
    static void setBinding(Binding binding, bool enabled);
    QWidget *createFloatingWindow(QWidget *owner);
    void setFloatingWindow(QWidget *window);
    void beginEmbeddedResize(Qt::Edges edges, const QPoint &screenPosition);
    void setPreviewColorScheme(Qt::ColorScheme scheme);
    bool setLayer(const SchemeDiagram &diagram, int layer, const QString &pack, const QString &hostName,
                  const QSize &dockSize = {});
    void selectElement(int index);
    void armPlacement(const QString &name, const QIcon &icon = {});
    bool placementArmed() const { return !placement_.isEmpty(); }
    struct Placement { QPoint position; int container = -1; };
    std::optional<Placement> positionFor(const QString &name, std::optional<QPoint> at = {}) const;
    QSize dockSize(int index) const;
    std::optional<QPair<int, int>> propertyTarget(int index) const;
    int hostElement() const { return formIndex_; }
    static constexpr auto elementMime = "application/x-hiasm-element";

signals:
    void previewThemeChanged();
    void elementSelected(int index);
    void childActivated(int index);
    void controlActivated(int index);
    void placementRequested(const QString &name, const QPoint &position, int container);
    void geometryEdited(int layer, int index, const QRect &before, const QRect &after, bool form);
    void closeRequested();

protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    struct Control {
        QWidget *widget = nullptr;
        int layer = -1;
        int index = -1;
        int align = 0;
        QRect requested;
        bool frozen = false;
        QWidget *dockContent = nullptr;
        bool panelContainer = false;
    };
    struct Group { QWidget *parent; QList<int> controls; QScrollArea *scroll; };
    void arrange();
    int hitControl(const QPoint &position) const;
    Qt::Edges resizeEdges() const;
    Qt::Edges handleAt(const QPoint &position) const;
    QRect selectedRect() const;
    QPoint canvasPoint(const QWidget *widget, const QPoint &point) const;
    QPoint widgetPoint(const QWidget *widget, const QPoint &point) const;
    QPoint snapDrag(const Control &control, QPoint delta) const;
    void configureFrame(const QSize &requestedSize);
    void setFrameSize(const QSize &requestedSize);
    void fitFloatingWindow();
    int floatingHandleSpace() const;
    QSize floatingFrameSize(const QSize &windowSize) const;
    void commitFloatingResize();
    void updateWorkspaceSize();
    bool moveFloatingWindow(QMouseEvent *event);
    void setEditorCursor(const std::optional<QCursor> &cursor);
    void updateResizeCursor(const QPoint &position);
    void startDrag(const QPoint &screenPosition, Qt::Edges edges);
    void finishDrag();
    void cancelDrag();

    QWidget *frame_;
    QWidget *plainFrame_;
    QWidget *nativeFrame_ = nullptr;
    QWidget *surface_;
    QWidget *selection_;
    QToolButton *moveHandle_;
    QWidget *floatingWindow_ = nullptr;
    std::optional<Qt::WindowFlags> floatingFlags_;
    std::optional<QPoint> windowDragOffset_;
    QTimer *floatingResizeTimer_;
    bool adjustingFloatingWindow_ = false;
    bool nativeSizing_ = false;
    bool floatingResizePending_ = false;
    QWidget *dockPreview_ = nullptr;
    QStyle *previewStyle_;
    QStyle *fixedThemeStyle_ = nullptr;
    Qt::ColorScheme previewScheme_ = Qt::ColorScheme::Unknown;
    QList<Control> controls_;
    QList<Group> groups_;
    QList<int> activeControls_;
    QList<int> childIndices_;
    int selected_ = -1;
    int formIndex_ = -1;
    QMargins embeddedMargins_;
    QSize decoration_;
    QSize embeddedClientSize_;
    QString previewCaption_;
    QIcon previewIcon_;
    bool windowPreviewAvailable_ = false;
    Qt::WindowFlags previewFlags_ = Qt::FramelessWindowHint;
    int previewBorderStyle_ = 0;
    bool previewHasCaption_ = false;
    bool previewClientSize_ = true;
    bool previewResizable_ = true;
    qreal previewOpacity_ = 1.0;
    QPoint dragStart_;
    QRect initial_;
    QRect initialWidgetGeometry_;
    Bindings dragBindings_;
    int dragSnapDistance_ = 5;
    int dragSnapPadding_ = 5;
    Qt::Edges edges_;
    bool dragging_ = false;
    QString pack_;
    QString placement_;
};
