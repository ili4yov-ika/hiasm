#include <QtGlobal>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "main_window.h"
#include "scheme_editor.h"
#include "form_canvas.h"
#include "../packs/cpp/qt/custom_widgets.h"
#include "../packs/cpp/qt/widget_align.h"
#include <QApplication>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QDockWidget>
#include <QGraphicsView>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGroupBox>
#include <QTableWidget>
#include <QTableView>
#include <QDateTimeEdit>
#include <QToolBox>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMimeData>
#include <QSettings>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QWindow>
#include <QFile>
#include <QListWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTimer>
#include <QTranslator>
#include <cstdio>
#include <memory>

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #c); return 1; } } while (false)

int checkFormThemes() {
    const auto scheme = readSchemeDiagram(QStringLiteral(R"(Make(cpp)
Add(MainForm,1,0,0)
{
 Theme=2
}
Add(Button,2,20,20)
{
 Color=#EFEFAD
 Color.Dark=#102030
}
Add(ChildForm,3,40,20)
{
 Theme=1
}
BEGIN_SDK
Add(MainForm,4,0,0)
{
}
Add(Button,5,20,20)
{
 Color=#EFEFAD
 Color.Dark=#102030
}
END_SDK
Add(ChildForm,6,40,40)
{
 Theme=1
}
BEGIN_SDK
Add(MainForm,7,0,0)
{
 Theme=2
}
END_SDK
)"));
    CHECK(!scheme.errorLine);
    FormCanvas canvas;
    const auto background = [&] { return canvas.findChild<QWidget *>("formClient")->palette().color(QPalette::Window); };
    const auto buttonColor = [&](const char *name) { return canvas.findChild<QWidget *>(name)->palette().color(QPalette::Button); };
    CHECK(canvas.setLayer(scheme, 0, "cpp", {}));
    CHECK(background().lightness() < 128 && buttonColor("control_2") == QColor("#102030"));
    CHECK(canvas.setLayer(scheme, 1, "cpp", "MainForm"));
    CHECK(background().lightness() > 128 && buttonColor("control_5") == QColor("#EFEFAD"));
    CHECK(canvas.setLayer(scheme, 2, "cpp", "MainForm"));
    CHECK(background().lightness() < 128);
    canvas.setPreviewColorScheme(Qt::ColorScheme::Light);
    CHECK(canvas.setLayer(scheme, 2, "cpp", "MainForm"));
    CHECK(background().lightness() > 128);
    return 0;
}

int checkDesignerWidgetPreviews() {
    const auto scheme = readSchemeDiagram(QStringLiteral(R"(Make(cpp)
Add(MainForm,1,0,0)
{
 Theme=2
}
Add(TableView,2,0,0)
{
 Items=#5:A	B	C|
}
Add(DateTimeEdit,3,0,0)
{
 Value="2025-02-03T04:05:06"
}
Add(OpenGLWidget,4,0,0)
{
 ClearColor=#ffffff
 ClearColor.Dark=#112233
}
Add(ToolBox,5,0,0)
{
 Childrens=#4:Page|
}
BEGIN_SDK
Add(EditPolyMulti,6,0,0)
{
}
END_SDK
BEGIN_SDK
Add(EditPolyMulti,7,0,0)
{
}
Add(PagePanel,8,0,0)
{
}
Add(Dial,9,0,0)
{
}
END_SDK
)"));
    CHECK(!scheme.errorLine);
    FormCanvas canvas;
    CHECK(canvas.setLayer(scheme, 0, "cpp", {}));
    const auto *table = canvas.findChild<QTableView *>("control_2");
    const auto *dateTime = canvas.findChild<QDateTimeEdit *>("control_3");
    const auto *gl = canvas.findChild<QWidget *>("control_4");
    const auto *toolbox = canvas.findChild<QToolBox *>("control_5");
    CHECK(table && table->model()->index(0, 2).data().toString() == "C");
    CHECK(dateTime && dateTime->time() == QTime(4, 5, 6));
    CHECK(gl && gl->palette().color(QPalette::Window) == QColor("#112233"));
    CHECK(toolbox && toolbox->count() == 1);
    CHECK(canvas.setLayer(scheme, 2, "cpp", "PagePanel"));
    CHECK(canvas.findChild<QWidget *>("control_9"));
    return 0;
}

int checkFasm2FormTheme() {
    const auto source = QStringLiteral(R"(Make(FASM2)
Add(MainForm,1,0,0)
{
 Theme=2
 Width=320
 Height=200
 Font=[Segoe UI,11,0,0,1]
 Color=#e0d0a0
 Color.Dark=#102030
}
Add(Button,2,20,20)
{
 Font=[Consolas,12,3,0,1]
 Color=#a0d0e0
 Color.Dark=#304050
}
Add(Edit,3,40,20)
{
 ParentFont=0
 Color=#98a8b8
}
Add(Panel,4,50,20)
{
 Color.Dark=#203040
}
)");
    const auto scheme = readSchemeDiagram(source);
    CHECK(!scheme.errorLine);
    FormCanvas canvas;
    const auto color = [&](const char *name, QPalette::ColorRole role) {
        const auto *widget = canvas.findChild<QWidget *>(name);
        return widget ? widget->palette().color(role) : QColor{};
    };
    CHECK(canvas.setLayer(scheme, 0, "fasm2", {}));
    const auto *client = canvas.findChild<QWidget *>("formClient");
    const auto *button = canvas.findChild<QWidget *>("control_2");
    const auto *edit = canvas.findChild<QWidget *>("control_3");
    CHECK(client && client->size() == QSize(320, 200));
    CHECK(button && button->font().family() == "Consolas" && button->font().pointSize() == 12 &&
          button->font().bold() && button->font().italic());
    CHECK(edit && edit->font().family() == "Segoe UI" && edit->font().pointSize() == 11);
    CHECK(color("formClient", QPalette::Window) == QColor("#102030"));
    CHECK(color("control_2", QPalette::Button) == QColor("#304050"));
    CHECK(color("control_3", QPalette::Base) == QColor("#98a8b8"));
    CHECK(color("control_4", QPalette::Window) == QColor("#203040"));
    canvas.setPreviewColorScheme(Qt::ColorScheme::Light);
    CHECK(canvas.setLayer(scheme, 0, "fasm2", {}));
    CHECK(color("formClient", QPalette::Window) == QColor("#e0d0a0"));
    CHECK(color("control_2", QPalette::Button) == QColor("#a0d0e0"));
    CHECK(color("control_3", QPalette::Base) == QColor("#98a8b8"));
    CHECK(color("control_4", QPalette::Window) == QColor("#e0d0a0"));

    QTemporaryDir directory;
    CHECK(directory.isValid());
    QFile file(directory.filePath("Appearance.sha"));
    CHECK(file.open(QIODevice::WriteOnly) && file.write(source.toUtf8()) > 0);
    file.close();
    HiasmQtMainWindow window;
    CHECK(window.openScheme(file.fileName()));
    auto *editor = qobject_cast<SchemeEditor *>(window.findChild<QTabWidget *>("tabs")->currentWidget());
    CHECK(editor);
    auto *diagram = editor->findChild<QGraphicsView *>("canvas")->scene();
    for (auto *item : diagram->items())
        if (item->flags().testFlag(QGraphicsItem::ItemIsSelectable) && item->data(0).isValid() && item->data(0).toInt() == 0)
            item->setSelected(true);
    QApplication::processEvents();
    auto *properties = window.findChild<QTreeWidget *>("properties");
    const auto property = [properties](const QString &key) -> QTreeWidgetItem * {
        for (QTreeWidgetItemIterator item(properties); *item; ++item)
            if ((*item)->data(0, Qt::UserRole + 1).toString() == key) return *item;
        return nullptr;
    };
    auto *themeItem = property("Theme");
    auto *darkItem = property("Color.Dark");
    CHECK(themeItem && darkItem && darkItem->parent() == property("Color"));
    auto *theme = qobject_cast<QComboBox *>(properties->itemWidget(themeItem, 1));
    CHECK(theme && theme->count() == 3 && theme->currentIndex() == 2);
    theme->activated(1);
    QApplication::processEvents();
    CHECK(editor->source().contains("Theme=1"));
    return 0;
}

int checkCustomWidgetPreviews() {
    const auto scheme = readSchemeDiagram(QStringLiteral(R"(Make(cpp)
Add(MainForm,1,0,0)
{
 Width=410
 Height=300
}
Add(PanelRush,2,0,0)
{
 Left=16
 Top=16
 Width=130
 ColorFrom=#ff0000
 ColorFrom.Dark=#00ff00
 ColorTo=#0000ff
 GradientStyle=2
}
Add(CheckBoxRush,3,0,0)
{
 Left=180
 Top=16
 Checked=0
}
Add(RadioButtonRush,4,0,0)
{
 Left=180
 Top=46
 Selected=0
}
Add(ButtonRush,5,0,0)
{
 Left=180
 Top=76
 Enabled=1
 ColorFromDis=#7140b0
 GradientStyleDis=0
}
Add(TrackBarRush,6,0,0)
{
 Left=16
 Top=85
 Width=144
 Max=100
 Position=60
 Frequency=5
 ThumbColorFrom=#ff00ff
 ThumbColorTo=#ff00ff
}
Add(ProgressBarRush,7,0,0)
{
 Left=16
 Top=133
 Max=25
 Color=#e0d0a0
}
Add(LedLadder,8,0,0)
{
 Left=16
 Top=165
 Width=144
}
Add(LedNumber,9,0,0)
{
 Left=180
 Top=165
 Text="25"
}
Add(GProgressBar,10,0,0)
{
 Left=16
 Top=200
 Color=#334455
}
Add(BitBtn,11,0,0)
{
 Left=180
 Top=200
 FrameColor=#0088ff
}
Add(ChildPanelRush,12,0,0)
{
}
BEGIN_SDK
Add(EditMultiEx,13,0,0)
{
}
Add(PanelRush,14,0,0)
{
 Left=280
 Top=16
 Width=80
 ColorFrom=#008800
 GradientStyle=0
}
END_SDK
)"));
    FormCanvas canvas;
    canvas.setPreviewColorScheme(Qt::ColorScheme::Light);
    CHECK(canvas.setLayer(scheme, 0, QStringLiteral("cpp"), {}));
    canvas.show();
    QApplication::processEvents();
    const auto control = [&](int id) { return canvas.findChild<QWidget *>(QStringLiteral("control_%1").arg(id)); };
    auto *panel = dynamic_cast<HiasmRushButton *>(control(2));
    CHECK(panel && panel->skins[0].from == Qt::red && !panel->useHoverAndPressSkins);
    const auto gradient = panel->grab().toImage();
    CHECK(gradient.pixelColor(4, 10).red() > 200 && gradient.pixelColor(120, 10).blue() > 200);
    auto *check = dynamic_cast<HiasmRushCheckBox *>(control(3));
    auto *radio = dynamic_cast<HiasmRushRadio *>(control(4));
    CHECK(check && check->isChecked() && radio && radio->isChecked());
    auto *button = dynamic_cast<HiasmRushButton *>(control(5));
    CHECK(button && !button->isEnabled() && button->grab().toImage().pixelColor(4, 4) == QColor("#7140b0"));
    auto *slider = dynamic_cast<HiasmRushSlider *>(control(6));
    CHECK(slider && slider->value() == 60 && slider->tickInterval() == 5);
    const auto track = slider->grab().toImage().convertToFormat(QImage::Format_RGB32);
    bool thumbVisible = false;
    for (int y = 0; y < track.height(); ++y)
        for (int x = 0; x < track.width(); ++x)
            thumbVisible |= track.pixelColor(x, y) == QColor(Qt::magenta);
    CHECK(thumbVisible);
    auto *bar = dynamic_cast<HiasmRushProgress *>(control(7));
    CHECK(bar && bar->maximum == 25 && bar->position == 0 && bar->caption == "%" && bar->drawProgress);
    CHECK(bar->grab().toImage().pixelColor(4, 5) == QColor("#e0d0a0"));
    auto *ladder = dynamic_cast<HiasmLedLadder *>(control(8));
    CHECK(ladder && ladder->count == 20 && ladder->grab().toImage().pixelColor(2, 4).green() > 60);
    auto *display = dynamic_cast<HiasmLedNumber *>(control(9));
    CHECK(display && display->text == "25");
    auto *progress = dynamic_cast<HiasmGradientProgress *>(control(10));
    CHECK(progress && progress->grab().toImage().pixelColor(4, 5) == QColor("#334455"));
    auto *bitButton = qobject_cast<QPushButton *>(control(11));
    CHECK(bitButton && bitButton->isFlat() && bitButton->grab().toImage().pixelColor(4, 0) == QColor("#0088ff"));
    CHECK(dynamic_cast<HiasmRushButton *>(control(12)));

    canvas.setPreviewColorScheme(Qt::ColorScheme::Dark);
    CHECK(canvas.setLayer(scheme, 0, QStringLiteral("cpp"), {}));
    panel = dynamic_cast<HiasmRushButton *>(control(2));
    CHECK(panel && panel->skins[0].from == Qt::green);
    CHECK(panel->grab().toImage().pixelColor(4, 10).green() > 200);
    CHECK(canvas.setLayer(scheme, 1, QStringLiteral("cpp"), QStringLiteral("PanelRush")));
    auto *childPanel = dynamic_cast<HiasmRushButton *>(canvas.findChild<QWidget *>("panelSurface"));
    CHECK(childPanel && childPanel->grab().toImage().pixelColor(10, 10) == QColor("#008800"));
    return 0;
}

void sendMouse(QWidget *widget, QEvent::Type type, QPoint screen, Qt::MouseButton button = Qt::NoButton,
               Qt::MouseButtons buttons = Qt::NoButton) {
    QMouseEvent event(type, widget->mapFromGlobal(screen), screen, button, buttons, Qt::NoModifier);
    QApplication::sendEvent(widget, &event);
}

void drag(QWidget *widget, QPoint from, QPoint to) {
    const auto start = widget->mapToGlobal(from);
    const auto end = widget->mapToGlobal(to);
    sendMouse(widget, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    sendMouse(widget, QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
    sendMouse(widget, QEvent::MouseButtonRelease, end, Qt::LeftButton);
}

int checkFloatingForm() {
    auto settings = studioSettings();
    const auto source = QStringLiteral(R"(Make(cpp)
Add(MainForm,1,0,0)
{
 BorderStyle=0
 Width=320
 Height=180
}
Add(Button,2,35,35)
{
 Left=35
 Top=35
}
Add(ChildPanel,3,100,100)
{
}
BEGIN_SDK
Add(EditMulti,4,0,0)
{
}
Add(Panel,5,50,50)
{
 Left=160
 Top=75
 Width=100
 Height=90
}
END_SDK
Add(ChildForm,6,150,150)
{
}
BEGIN_SDK
Add(EditMulti,7,0,0)
{
}
Add(MainForm,8,50,50)
{
 Width=260
 Height=150
 BorderStyle=0
}
END_SDK
Add(Panel,9,175,125)
{
 Left=170
 Top=65
 Width=100
 Height=55
}
)");
    QTabWidget documents;
    auto *editor = new SchemeEditor(source, {}, {});
    documents.addTab(editor, "First");
    documents.addTab(new QWidget, "Second");
    documents.resize(650, 400);
    documents.show();
    auto *views = editor->findChild<QTabWidget *>("editorViews");
    const int formTab = views->indexOf(editor->findChild<QWidget *>("formPage"));
    editor->setFormView(true);
    auto *canvas = editor->findChild<FormCanvas *>("formDesigner");
    auto *frame = canvas->findChild<QWidget *>("formFrame");
    auto *move = canvas->findChild<QToolButton *>("formMoveHandle");
    CHECK(canvas->isVisible() && move->isHidden() && canvas->window() == &documents && views->isTabVisible(formTab));
    const auto checkResize = [&] {
        const auto before = editor->source();
        const auto panel = [&] { return canvas->findChild<QWidget *>("control_9"); };
        CHECK(panel());
        const auto initialSize = panel()->size();
        const auto center = panel()->mapTo(canvas, panel()->rect().center());
        drag(canvas, center, center);
        const auto corner = panel()->mapTo(canvas, panel()->rect().bottomRight());
        sendMouse(canvas, QEvent::MouseMove, canvas->mapToGlobal(corner));
        CHECK(canvas->cursor().shape() == Qt::SizeFDiagCursor);
        drag(canvas, corner, corner + QPoint(24, 16));
        CHECK(panel()->size() == initialSize + QSize(24, 16));
        sendMouse(canvas, QEvent::MouseMove, canvas->mapToGlobal(center));
        CHECK(canvas->cursor().shape() == Qt::ArrowCursor);
        editor->document()->undo();
        CHECK(panel()->size() == initialSize && editor->source() == before);

        auto *client = canvas->findChild<QWidget *>("formClient");
        const auto oldSize = client->size();
        const auto blank = client->mapTo(canvas, QPoint(19, 110));
        drag(canvas, blank, blank);
        const auto formCorner = client->mapTo(canvas, client->rect().bottomRight() - QPoint(2, 2));
        auto *floating = editor->findChild<QWidget *>("floatingFormEditor");
        const bool detached = floating && canvas->parentWidget() == floating;
        if (detached) CHECK(floating->childAt(canvas->mapTo(floating, formCorner)) == canvas);
        sendMouse(canvas, QEvent::MouseMove, canvas->mapToGlobal(formCorner));
        CHECK(canvas->cursor().shape() == Qt::SizeFDiagCursor);
        const auto start = canvas->mapToGlobal(formCorner);
        sendMouse(canvas, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
        sendMouse(canvas, QEvent::MouseMove, start + QPoint(55, 33), Qt::NoButton, Qt::LeftButton);
        QApplication::processEvents();
        CHECK(client->size() == oldSize + QSize(55, 33) && editor->source() == before);
        if (detached) CHECK(canvas->geometry() == floating->rect());
        const auto end = start - QPoint(15, 20);
        sendMouse(canvas, QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
        QApplication::processEvents();
        CHECK(client->size() == oldSize - QSize(15, 20) && editor->source() == before);
        if (detached) CHECK(canvas->geometry() == floating->rect());
        sendMouse(canvas, QEvent::MouseButtonRelease, end, Qt::LeftButton);
        CHECK(client->size() == oldSize - QSize(15, 20) && editor->source() != before);
        editor->document()->undo();
        CHECK(client->size() == oldSize && editor->source() == before);
        return 0;
    };
    CHECK(checkResize() == 0);
    settings.setValue("form/editFormat", "floating");
    editor->updateStudioPreferences();
    auto *floating = editor->findChild<QWidget *>("floatingFormEditor");
    CHECK(floating && floating->isWindow() && floating->isVisible() && canvas->parentWidget() == floating);
    CHECK(!qobject_cast<QAbstractScrollArea *>(floating) && canvas->geometry() == floating->rect());
    CHECK(floating->windowHandle()->transientParent() == documents.windowHandle());
    CHECK(!views->isTabVisible(formTab) && views->currentWidget() == editor->findChild<QWidget *>("diagramPage"));
    CHECK(move->isVisible() && move->x() - frame->geometry().right() - 1 == 10 && move->y() == frame->y());
    CHECK(checkResize() == 0);
    const auto originalPos = floating->pos();
    const auto start = move->mapToGlobal(move->rect().center());
    const QPoint delta(35, 18);
    const auto send = [move](QEvent::Type type, QPoint screen, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, move->mapFromGlobal(screen), screen, button, buttons, Qt::NoModifier);
        QApplication::sendEvent(move, &event);
    };
    send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    send(QEvent::MouseMove, start + delta, Qt::NoButton, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, start + delta, Qt::LeftButton, Qt::NoButton);
    CHECK(floating->pos() == originalPos + delta && editor->source() == source);
    const auto button = [&] { return canvas->findChild<QPushButton *>("control_2"); };
    const auto center = button()->mapTo(canvas, button()->rect().center());
    drag(canvas, center, center + QPoint(8, 9));
    CHECK(button()->pos() == QPoint(43, 44));
    documents.setCurrentIndex(1);
    CHECK(floating->isHidden());
    documents.setCurrentIndex(0);
    CHECK(floating->isVisible() && floating->pos() == originalPos + delta);

    auto *client = canvas->findChild<QWidget *>("formClient");
    const auto selectForm = [&] { drag(canvas, frame->geometry().bottomRight() - QPoint(18, 18),
                                              frame->geometry().bottomRight() - QPoint(18, 18)); };
    selectForm();
    CHECK(editor->changeSelectedProperty("ClientSize", "0"));
    CHECK(editor->changeSelectedProperty("Caption", "Native form"));
    CHECK(editor->changeSelectedProperty("BorderStyle", "2"));
    QApplication::processEvents();
    CHECK(floating->isVisible());
    CHECK(floating->windowType() == Qt::Window);
    CHECK(floating->windowHandle()->transientParent() == documents.windowHandle());
    // Fractional display scaling can round a frame position by one logical pixel.
    const auto drift = floating->pos() - (originalPos + delta);
    const auto scale = floating->devicePixelRatioF();
    const int tolerance = qFuzzyCompare(scale, qreal(qRound(scale))) ? 0 : 1;
    CHECK(qAbs(drift.x()) <= tolerance && qAbs(drift.y()) <= tolerance);
    CHECK(floating->windowTitle() == "Native form" && !floating->windowIcon().isNull());
    CHECK(floating->windowFlags().testFlag(Qt::WindowTitleHint) && floating->windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
    CHECK(!canvas->findChild<QWidget *>("formTitle") && move->isHidden() && frame->pos().isNull() && client->geometry() == frame->rect());
    CHECK(floating->size() == QSize(320, 180) && frame->size() == floating->size() && canvas->size() == floating->size());
    floating->resize(350, 205);
    CHECK(client->size() == QSize(350, 205));
    QEventLoop waitForGeometry;
    QTimer::singleShot(250, &waitForGeometry, &QEventLoop::quit);
    waitForGeometry.exec();
    CHECK(editor->source().contains(" Width=350\n Height=205\n"));

    CHECK(editor->changeSelectedProperty("BorderStyle", "3"));
    CHECK(floating->isVisible() && floating->windowType() == Qt::Dialog);
    CHECK(floating->minimumSize() == floating->maximumSize() && !floating->windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
    CHECK(editor->changeSelectedProperty("BorderStyle", "5"));
    CHECK(floating->windowType() == Qt::Tool && floating->windowFlags().testFlag(Qt::WindowTitleHint));
    CHECK(floating->minimumSize() != floating->maximumSize());
    CHECK(checkResize() == 0);
    CHECK(editor->changeSelectedProperty("BorderStyle", "0"));
    CHECK(floating->windowFlags().testFlag(Qt::FramelessWindowHint) && move->isVisible());
    CHECK(editor->armPlacement("Label", {}));
    drag(canvas, QPoint(112, 63), QPoint(112, 63));
    CHECK(editor->source().contains("Add(Label,") && editor->source().contains(" Left=112\n Top=63\n"));
    floating->close();
    CHECK(!editor->isFormEditorOpen() && !views->isTabVisible(formTab) && floating->isHidden());
    auto *menu = editor->findChild<QToolButton *>("childLevels")->menu();
    CHECK(menu);
    const auto enter = [menu](const QString &name) {
        menu->aboutToShow();
        for (auto *action : menu->actions()) {
            if (!action->text().startsWith(name)) continue;
            action->trigger();
            return true;
        }
        return false;
    };
    CHECK(enter("ChildPanel"));
    editor->setFormView(true);
    CHECK(editor->currentLayerIndex() == 1 && floating->isVisible() && move->isVisible());
    editor->goToParentComponent();
    CHECK(enter("ChildForm"));
    CHECK(editor->currentLayerIndex() == 2 && floating->isVisible() && move->isVisible());
    settings.remove("form/editFormat");
    editor->updateStudioPreferences();
    CHECK(floating->isHidden() && move->isHidden() && editor->findChild<QScrollArea *>("formScroll")->widget() == canvas);
    CHECK(views->isTabVisible(formTab) && views->currentIndex() == formTab && editor->isFormView());
    return 0;
}

#ifdef Q_OS_WIN
int checkInitialFixedFormSize() {
    HiasmQtMainWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.resize(1100, 700);
    window.show();
    QApplication::processEvents();
    auto *tabs = window.findChild<QTabWidget *>("tabs");
    CHECK(tabs);

    const auto checkFormTab = [&](QSize requested, bool clientSize) {
        auto *editor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
        CHECK(editor && !editor->isFormEditorOpen());
        const auto source = editor->source();
        editor->setFormView(true);
        QApplication::processEvents();
        auto *frame = editor->findChild<QWidget *>("formFrame");
        auto *surface = editor->findChild<QWidget *>("formClient");
        CHECK(frame && frame->isVisible() && surface && surface->isVisible());
        const auto handle = reinterpret_cast<HWND>(frame->winId());
        RECT client{}, outer{};
        CHECK(GetClientRect(handle, &client) && GetWindowRect(handle, &outer));
        const auto scale = frame->devicePixelRatioF();
        const QSize expected(qRound(requested.width() * scale), qRound(requested.height() * scale));
        const QSize actual = clientSize ? QSize(client.right, client.bottom)
                                       : QSize(outer.right - outer.left, outer.bottom - outer.top);
        // The native border and the Qt client area round separately at fractional scaling.
        const int tolerance = !clientSize && !qFuzzyCompare(scale, qreal(qRound(scale))) ? 1 : 0;
        const bool correctSize = qAbs(actual.width() - expected.width()) <= tolerance &&
                                 qAbs(actual.height() - expected.height()) <= tolerance;
        if (!correctSize)
            std::fprintf(stderr, "Initial form size %dx%d, expected %dx%d\n",
                         actual.width(), actual.height(), expected.width(), expected.height());
        CHECK(correctSize);
        CHECK(client.right == qRound(surface->width() * scale) && client.bottom == qRound(surface->height() * scale));
        CHECK(editor->source() == source && !editor->document()->isModified());
        return 0;
    };
    CHECK(checkFormTab(QSize(400, 300), false) == 0);

    QTemporaryDir temp;
    CHECK(temp.isValid());
    QFile scheme(temp.filePath("Saved.sha"));
    CHECK(scheme.open(QIODevice::WriteOnly));
    CHECK(scheme.write("Make(cpp)\nAdd(MainForm,1,20,20)\n{\n Width=486\n Height=242\n ClientSize=0\n}\n") > 0);
    scheme.close();
    CHECK(window.openScheme(scheme.fileName()));
    CHECK(checkFormTab(QSize(486, 242), true) == 0);
    return 0;
}

int checkNativeWindowStyles() {
    CHECK(QGuiApplication::platformName() == "windows");
    CHECK(checkInitialFixedFormSize() == 0);
    QWidget owner;
    auto *canvas = new FormCanvas;
    auto *native = canvas->createFloatingWindow(&owner);
    canvas->setFloatingWindow(native);
    const auto setBorder = [&](int style) {
        const auto diagram = readSchemeDiagram(QStringLiteral(
            "Make(cpp)\nAdd(MainForm,1,0,0)\n{\n Width=300\n Height=180\n BorderStyle=%1\n}\n").arg(style));
        return canvas->setLayer(diagram, 0, "cpp", {});
    };
    const auto nativeHandle = [&] { return reinterpret_cast<HWND>(native->winId()); };
    const auto nativeStyle = [&](int index) { return GetWindowLongPtrW(nativeHandle(), index); };
    const auto ownerHandle = reinterpret_cast<HWND>(owner.winId());
    CHECK(setBorder(2));
    CHECK((nativeStyle(GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX)) ==
          (WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX));
    CHECK(GetWindow(nativeHandle(), GW_OWNER) == ownerHandle && (nativeStyle(GWL_EXSTYLE) & WS_EX_TOPMOST) == 0);
    CHECK(setBorder(3));
    CHECK((nativeStyle(GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX)) == WS_CAPTION);
    CHECK(setBorder(5));
    CHECK((nativeStyle(GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0);
    CHECK(setBorder(9));
    CHECK((nativeStyle(GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)) == WS_THICKFRAME);
    CHECK((nativeStyle(GWL_EXSTYLE) & WS_EX_CLIENTEDGE) != 0);
    CHECK(setBorder(7));
    CHECK((nativeStyle(GWL_EXSTYLE) & WS_EX_CLIENTEDGE) == 0);
    CHECK(setBorder(0));
    CHECK((nativeStyle(GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)) == 0);
    CHECK(GetWindow(nativeHandle(), GW_OWNER) == ownerHandle && native->isHidden());

    CHECK(setBorder(5));
    native->setAttribute(Qt::WA_DontShowOnScreen);
    native->show();
    QApplication::processEvents();
    QList<QSize> committed;
    QObject::connect(canvas, &FormCanvas::geometryEdited, canvas,
                     [&](int, int, const QRect &, const QRect &after, bool) { committed.append(after.size()); });
    const auto originalSize = native->size();
    auto *floatingClient = canvas->findChild<QWidget *>("formClient");
    CHECK(floatingClient && canvas->geometry() == native->rect() && floatingClient->size() == originalSize);
    const auto waitForTimer = [] {
        QEventLoop loop;
        QTimer::singleShot(220, &loop, &QEventLoop::quit);
        loop.exec();
    };
    SendMessageW(nativeHandle(), WM_ENTERSIZEMOVE, 0, 0);
    native->resize(originalSize + QSize(19, 16));
    waitForTimer();
    CHECK(committed.isEmpty() && canvas->geometry() == native->rect() && floatingClient->size() == native->size());
    native->resize(originalSize - QSize(27, 24));
    CHECK(canvas->geometry() == native->rect() && floatingClient->size() == native->size());
    SendMessageW(nativeHandle(), WM_EXITSIZEMOVE, 0, 0);
    waitForTimer();
    CHECK(committed == QList<QSize>{QSize(273, 156)});
    native->hide();

    FormCanvas fixed;
    const auto setFixedBorder = [&](int style) {
        const auto diagram = readSchemeDiagram(QStringLiteral(
            "Make(cpp)\nAdd(MainForm,1,0,0)\n{\n Width=300\n Height=180\n ClientSize=0\n Caption=Embedded\n BorderStyle=%1\n}\n"
            "Add(Panel,2,20,20)\n{\n Left=35\n Top=20\n Width=90\n Height=45\n}\n").arg(style));
        return fixed.setLayer(diagram, 0, "cpp", {});
    };
    CHECK(setFixedBorder(2));
    auto *frame = fixed.findChild<QWidget *>("formFrame");
    const auto frameHandle = reinterpret_cast<HWND>(frame->winId());
    CHECK(GetParent(frameHandle) == reinterpret_cast<HWND>(fixed.winId()));
    CHECK((GetWindowLongPtrW(frameHandle, GWL_STYLE) & (WS_CHILD | WS_CAPTION | WS_THICKFRAME)) ==
          (WS_CHILD | WS_CAPTION | WS_THICKFRAME));
    wchar_t caption[20]{};
    GetWindowTextW(frameHandle, caption, 20);
    CHECK(QString::fromWCharArray(caption) == QStringLiteral("Embedded"));
    RECT client{}, outer{};
    CHECK(GetClientRect(frameHandle, &client) && GetWindowRect(frameHandle, &outer));
    const auto scale = frame->devicePixelRatioF();
    CHECK(client.right == qRound(300 * scale) && client.bottom == qRound(180 * scale));
    auto *surface = fixed.findChild<QWidget *>("formClient");
    CHECK(outer.bottom - outer.top > client.bottom && surface->size() == QSize(300, 180));
    POINT frameOrigin{}, canvasOrigin{};
    CHECK(ClientToScreen(frameHandle, &frameOrigin));
    CHECK(ClientToScreen(reinterpret_cast<HWND>(fixed.winId()), &canvasOrigin));
    CHECK(outer.left - canvasOrigin.x == qRound(10 * scale) && outer.top - canvasOrigin.y == qRound(10 * scale));
    const QPoint nativeOffset(qRound((frameOrigin.x - canvasOrigin.x) / scale), qRound((frameOrigin.y - canvasOrigin.y) / scale));
    const auto placement = fixed.positionFor("Label", nativeOffset + QPoint(40, 35));
    CHECK(nativeOffset.y() > 10 && placement && placement->position == QPoint(40, 35));
    CHECK(frame->hasMouseTracking());
    fixed.selectElement(1);
    const auto panelEdge = fixed.mapToGlobal(nativeOffset + QPoint(124, 42));
    sendMouse(frame, QEvent::MouseMove, panelEdge);
    CHECK(frame->cursor().shape() == Qt::SizeHorCursor);
    QRect resized;
    int resizedIndex = -1;
    QObject::connect(&fixed, &FormCanvas::geometryEdited, &fixed,
                     [&](int, int index, const QRect &, const QRect &after, bool) { resizedIndex = index; resized = after; });
    sendMouse(frame, QEvent::MouseButtonPress, panelEdge, Qt::LeftButton, Qt::LeftButton);
    sendMouse(frame, QEvent::MouseMove, panelEdge + QPoint(18, 30), Qt::NoButton, Qt::LeftButton);
    sendMouse(frame, QEvent::MouseButtonRelease, panelEdge + QPoint(18, 30), Qt::LeftButton);
    CHECK(resizedIndex == 1 && resized == QRect(35, 20, 108, 45));

    const LPARAM corner = MAKELPARAM(outer.right - 2, outer.bottom - 2);
    CHECK(SendMessageW(frameHandle, WM_NCHITTEST, 0, corner) == HTBOTTOMRIGHT);
    SendMessageW(frameHandle, WM_NCLBUTTONDOWN, HTBOTTOMRIGHT, corner);
    CHECK(fixed.cursor().shape() == Qt::SizeFDiagCursor);
    const auto moved = fixed.mapToGlobal(QPoint(qRound((outer.right - 2 - canvasOrigin.x) / scale),
                                              qRound((outer.bottom - 2 - canvasOrigin.y) / scale))) + QPoint(16, 19);
    sendMouse(&fixed, QEvent::MouseMove, moved, Qt::NoButton, Qt::LeftButton);
    sendMouse(&fixed, QEvent::MouseButtonRelease, moved, Qt::LeftButton);
    CHECK(resizedIndex == 0 && resized.size() == QSize(316, 199) && surface->size() == resized.size());
    CHECK(setFixedBorder(3));
    CHECK((GetWindowLongPtrW(frameHandle, GWL_STYLE) & (WS_CHILD | WS_CAPTION | WS_THICKFRAME)) == (WS_CHILD | WS_CAPTION));
    CHECK(setFixedBorder(0) && frame->isHidden() && !fixed.findChild<QWidget *>("formTitle"));
    return 0;
}
#endif

int checkDockEditor() {
    SchemeEditor editor(QStringLiteral("Make(cpp)\nAdd(MainForm,1,0,0)\n{\n Width=540\n Height=260\n}\n"), {}, {});
    CHECK(editor.insertElement("DockWidget"));
    editor.resize(820, 480);
    editor.show();
    editor.setFormView(true);
    QApplication::processEvents();
    auto *canvas = editor.findChild<FormCanvas *>("formDesigner");
    auto *dockHost = canvas->findChild<QWidget *>("control_2");
    auto *dock = dockHost ? dockHost->findChild<QDockWidget *>() : nullptr;
    CHECK(dock && dock->widget() && !dockHost->isWindow() && !dock->isFloating() &&
          dock->features() == QDockWidget::NoDockWidgetFeatures);
    const auto *client = canvas->findChild<QWidget *>("formClient");
    CHECK(client && dockHost->geometry() == QRect(0, 0, 200, client->height()));
    const auto source = editor.source();
    const auto from = dock->mapTo(canvas, dock->rect().center());
    drag(canvas, from, from + QPoint(40, 35));
    CHECK(editor.source() == source);
    const auto position = dock->widget()->mapTo(canvas, QPoint(27, 38));
    CHECK(editor.armPlacement("Edit", {}));
    drag(canvas, position, position);
    CHECK(editor.currentLayerIndex() == 1);
    const auto diagram = readSchemeDiagram(editor.source());
    const auto &contents = diagram.layers.at(1).elements;
    CHECK(!diagram.errorLine && contents.size() == 3 && contents.at(1).name == "DockContent");
    const auto &child = contents.last();
    CHECK(child.name == "Edit" && child.value("Left") == "27" && child.value("Top") == "38");
    const auto *innerDock = canvas->findChild<QDockWidget *>("designerDock");
    auto *edit = canvas->findChild<QLineEdit *>(QStringLiteral("control_%1").arg(child.id));
    CHECK(innerDock && !innerDock->isFloating() && edit && edit->parentWidget() == innerDock->widget());
    const auto childPosition = edit->mapTo(canvas, edit->rect().center());
    drag(canvas, childPosition, childPosition + QPoint(10, 10));
    CHECK(editor.source().contains(" Left=37\n Top=48\n"));
    editor.goToParentComponent();
    CHECK(editor.currentLayerIndex() == 0);
    dock = canvas->findChild<QDockWidget *>("designerDock");
    CHECK(dock && dock->widget()->findChild<QLineEdit *>());

    SchemeEditor legacy(QStringLiteral("Make(cpp)\nAdd(MainForm,1,0,0)\n{\n}\n"
                                      "Add(DockWidget,2,45,20)\n{\n Content=SomePanel\n}\n"), {}, {});
    legacy.setFormView(true);
    auto *legacyCanvas = legacy.findChild<FormCanvas *>("formDesigner");
    const auto *legacyDock = legacyCanvas->findChild<QDockWidget *>("designerDock");
    CHECK(legacyDock);
    const auto legacyPoint = legacyDock->mapTo(legacyCanvas, legacyDock->rect().center());
    QMouseEvent open(QEvent::MouseButtonDblClick, legacyPoint, legacyCanvas->mapToGlobal(legacyPoint),
                     Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(legacyCanvas, &open);
    CHECK(legacy.currentLayerIndex() == 1 && legacy.source().contains(" Content=SomePanel\n") &&
          legacy.source().contains("Add(DockContent,"));
    return 0;
}

int checkFasm2PanelEditor() {
    SchemeEditor editor(QStringLiteral("Make(FASM2)\nAdd(MainForm,1,0,0)\n{\n Width=380\n Height=260\n}\n"
                                      "Add(Panel,2,70,20)\n{\n Left=65\n Top=40\n Width=200\n Height=100\n}\n"), {}, {});
    editor.resize(720, 440);
    editor.show();
    editor.setFormView(true);
    QApplication::processEvents();
    auto *canvas = editor.findChild<FormCanvas *>("formDesigner");
    auto *panel = canvas->findChild<QWidget *>("control_2");
    CHECK(panel && panel->geometry() == QRect(65, 40, 200, 100));
    const auto position = panel->mapTo(canvas, QPoint(27, 38));
    CHECK(editor.armPlacement("Edit", {}));
    drag(canvas, position, position);
    CHECK(editor.currentLayerIndex() == 1 && editor.hasEditableForm());
    const auto diagram = readSchemeDiagram(editor.source());
    CHECK(!diagram.errorLine && diagram.layers.size() == 2 && diagram.layers.at(0).elements.at(1).name == "Panel");
    const auto &contents = diagram.layers.at(1).elements;
    CHECK(contents.size() == 2 && contents.first().name == "EditMulti");
    const auto &child = contents.last();
    CHECK(child.name == "Edit" && child.value("Left") == "27" && child.value("Top") == "38");
    const auto name = QStringLiteral("control_%1").arg(child.id);
    auto *edit = canvas->findChild<QLineEdit *>(name);
    CHECK(edit && edit->geometry().topLeft() == QPoint(27, 38));
    const auto from = edit->mapTo(canvas, edit->rect().center());
    drag(canvas, from, from + QPoint(10, 10));
    CHECK(editor.source().contains(" Left=37\n Top=48\n"));
    editor.goToParentComponent();
    CHECK(editor.currentLayerIndex() == 0);
    panel = canvas->findChild<QWidget *>("control_2");
    edit = panel ? panel->findChild<QLineEdit *>(name) : nullptr;
    CHECK(edit && edit->parentWidget() == panel && edit->geometry().topLeft() == QPoint(37, 48));
    return 0;
}

int checkToolbar() {
    const QStringList requested{"actionBindEdges", "actionBindCenter", "actionBindPadding", "actionParentComponent",
        "actionEditComponent", "actionDelete", "actionDebug", "actionTrace", "actionStudioSettings", "actionHelp", "actionAbout"};
    QTemporaryDir temp;
    CHECK(temp.isValid());
    QFile file(temp.filePath("Toolbar.sha"));
    CHECK(file.open(QIODevice::WriteOnly));
    const QByteArray fixture = "Make(cpp)\nAdd(MainForm,1,10,10)\n{\n Width=380\n Height=260\n ClientSize=0\n}\n"
        "Add(Button,2,60,10)\n{\n Left=90\n Top=30\n Width=70\n Height=36\n}\n"
        "Add(Button,3,110,10)\n{\n Left=40\n Top=100\n Width=40\n Height=22\n}\n"
        "Add(ChildPanel,4,160,10)\n{\n}\nBEGIN_SDK\n Add(EditMulti,5,14,14)\n {\n }\n"
        " Add(Panel,6,56,56)\n {\n  Left=220\n  Top=165\n  Width=130\n  Height=60\n }\nEND_SDK\n";
    CHECK(file.write(fixture) == fixture.size());
    file.close();
    HiasmQtMainWindow window;
    const auto action = [&](const char *name) { return window.findChild<QAction *>(QString::fromLatin1(name)); };
    auto *toolbar = window.findChild<QToolBar *>("mainToolbar");
    CHECK(toolbar);
    for (const auto &name : requested) {
        auto *command = window.findChild<QAction *>(name);
        CHECK(command && toolbar->actions().contains(command) && !command->icon().isNull());
    }
    const auto deleteHasSeparators = [](const QList<QAction *> &actions, QAction *command) {
        const auto i = actions.indexOf(command);
        return i > 0 && i + 1 < actions.size() && actions.at(i - 1)->isSeparator() && actions.at(i + 1)->isSeparator();
    };
    CHECK(deleteHasSeparators(toolbar->actions(), action("actionDelete")));
    CHECK(toolbar->actions().at(toolbar->actions().indexOf(action("actionBuild")) + 1)->isSeparator());
    CHECK(window.findChild<QMenu *>("helpMenu")->actions().first() == action("actionHelp"));
    bool helpOpened = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            helpOpened = !box->text().isEmpty();
            box->accept();
        }
    });
    action("actionHelp")->trigger();
    CHECK(helpOpened && window.openScheme(file.fileName()));
    window.show();
    QApplication::processEvents();
    auto *editor = qobject_cast<SchemeEditor *>(window.findChild<QTabWidget *>("tabs")->currentWidget());
    auto *canvas = editor->findChild<FormCanvas *>("formDesigner");
    const auto button = [&](const char *id) { return qobject_cast<QToolButton *>(toolbar->widgetForAction(action(id))); };
    auto *edges = button("actionBindEdges"), *centers = button("actionBindCenter"), *padding = button("actionBindPadding");
    auto *parent = action("actionParentComponent"), *component = action("actionEditComponent");
    for (auto *binding : {edges, centers, padding}) CHECK(binding && binding->isCheckable() && !binding->isEnabled() && !binding->isChecked());
    CHECK(!parent->isEnabled() && !component->isEnabled());
    action("actionFormEdit")->trigger();
    CHECK(edges->isEnabled() && centers->isEnabled() && padding->isEnabled());
    const auto control = [&](int id) { return canvas->findChild<QWidget *>(QStringLiteral("control_%1").arg(id)); };
    const auto centerInCanvas = [&](int id) { return control(id)->mapTo(canvas, control(id)->rect().center()); };
    const auto moveButton = [&](int dx) { const auto from = centerInCanvas(3); drag(canvas, from, from + QPoint(dx, 0)); };
    CHECK(control(2) && control(3) && control(4));
    edges->click();
    CHECK(edges->isChecked());
    moveButton(47);
    CHECK(control(3)->x() == 90);
    editor->document()->undo();
    const auto resizeHandle = control(3)->mapTo(canvas, QPoint(control(3)->rect().right(), control(3)->rect().center().y()));
    drag(canvas, resizeHandle, resizeHandle + QPoint(8, 0));
    CHECK(control(3)->width() == 50);
    editor->document()->undo();
    edges->click();
    CHECK(!edges->isChecked());

    centers->click();
    CHECK(centers->isChecked());
    moveButton(62);
    CHECK(control(3)->x() == 105);
    editor->document()->undo();
    centers->click();
    CHECK(!centers->isChecked());

    padding->click();
    CHECK(padding->isChecked());
    moveButton(122);
    CHECK(control(3)->x() == 165);
    editor->document()->undo();
    moveButton(-33);
    CHECK(control(3)->x() == 5);
    editor->document()->undo();
    padding->click();
    CHECK(!padding->isChecked());

    const auto child = centerInCanvas(4);
    drag(canvas, child, child);
    CHECK(component->isEnabled());
    component->trigger();
    CHECK(editor->isFormView() && editor->currentLayerIndex() == 1 && parent->isEnabled());
    parent->trigger();
    CHECK(editor->currentLayerIndex() == 0 && !parent->isEnabled() && component->isEnabled());
    action("actionFormEdit")->trigger();
    CHECK(!edges->isEnabled() && !centers->isEnabled() && !padding->isEnabled() && component->isEnabled());
    component->trigger();
    CHECK(editor->diagramActive() && editor->currentLayerIndex() == 1);
    parent->trigger();
    CHECK(editor->source() == QString::fromUtf8(fixture));

    auto settings = studioSettings();
    settings.setValue("commands/layouts", QVariantMap{{"toolbar", QStringList{"actionOpen", "actionSave"}}});
    settings.remove("commands/toolbarVersion");
    {
        HiasmQtMainWindow migrated;
        const auto migratedActions = migrated.findChild<QToolBar *>("mainToolbar")->actions();
        CHECK(migratedActions.at(0)->objectName() == "actionOpen" && migratedActions.at(1)->objectName() == "actionSave");
        for (const auto &name : requested) CHECK(migratedActions.contains(migrated.findChild<QAction *>(name)));
        CHECK(deleteHasSeparators(migratedActions, migrated.findChild<QAction *>("actionDelete")));
    }
    CHECK(settings.value("commands/toolbarVersion").toInt() == 2);
    settings.remove("commands/layouts");
    return 0;
}

int checkAlignment(QApplication &app) {
    const auto diagram = readSchemeDiagram(QStringLiteral(R"(Make(cpp)
Add(MainForm,1,0,0)
{
 Width=400
 Height=240
 ClientSize=0
}
Add(Panel,2,0,0)
{
 Align=1
 Width=60
}
Add(Memo,3,0,0)
{
 Align=5
}
Add(ToolBar,4,0,0)
{
 Align=2
 Height=24
}
Add(PageControl,5,0,0)
{
 Align=4
 Height=40
 Childrens=#4:Page|
}
BEGIN_SDK
 Add(EditPolyMulti,6,0,0)
 {
 }
END_SDK
BEGIN_SDK
 Add(PagePanel,7,0,0)
 {
 }
END_SDK
)"));
    FormCanvas preview;
    CHECK(preview.setLayer(diagram, 0, "cpp", {}));
    const auto *panel = preview.findChild<QWidget *>("control_2");
    const auto *memo = preview.findChild<QWidget *>("control_3");
    const auto *bar = preview.findChild<QWidget *>("control_4");
    const auto *pages = preview.findChild<QTabWidget *>("control_5");
    CHECK(panel && panel->geometry() == QRect(0, 24, 60, 176));
    CHECK(memo && memo->geometry() == QRect(60, 24, 340, 176));
    CHECK(bar && bar->geometry() == QRect(0, 0, 400, 24));
    CHECK(pages && pages->geometry() == QRect(0, 200, 400, 40) && pages->tabText(0) == "Page");
    CHECK(preview.propertyTarget(4) == qMakePair(0, 4));

    QWidget form;
    form.resize(400, 240);
    QWidget left(&form), client(&form), top(&form), right(&form), bottom(&form), absolute(&form), inner(&left);
    left.setObjectName("left"); left.resize(60, 40);
    client.setObjectName("client");
    top.setObjectName("top"); top.resize(20, 24);
    right.setObjectName("right"); right.resize(40, 20);
    bottom.setObjectName("bottom"); bottom.resize(20, 20);
    absolute.setObjectName("absolute"); absolute.setGeometry(7, 8, 32, 21);
    inner.setObjectName("inner");
    HiasmWidgetAlign alignment(form, R"([["left",1],["client",5],["top",2],["right",3],["bottom",4],["absolute",0],["inner",5]])");
    form.show();
    app.processEvents();
    CHECK(left.geometry() == QRect(0, 24, 60, 196) && client.geometry() == QRect(60, 24, 300, 196));
    CHECK(inner.geometry() == left.contentsRect());
    CHECK(absolute.geometry() == QRect(7, 8, 32, 21));
    form.resize(470, 260);
    CHECK(right.geometry() == QRect(430, 24, 40, 216) && bottom.geometry() == QRect(0, 240, 470, 20));
    top.hide();
    CHECK(client.geometry() == QRect(60, 0, 370, 240));
    top.show();
    form.resize(35, 130);
    CHECK(left.width() == 35 && client.width() == 0);
    form.resize(470, 260);
    CHECK(left.width() == 60 && client.geometry() == QRect(60, 24, 370, 216));
    return 0;
}

int checkFormHierarchy(QApplication &app, const QString &path, const QStringList &snapshots) {
    QTemporaryDir temp;
    const auto copy = temp.filePath("Notepad.sha");
    CHECK(QFile::copy(path, copy));
    HiasmQtMainWindow window;
    window.findChild<QAction *>("theme_dark")->trigger();
    CHECK(window.openScheme(copy));
    window.show();
    auto *tabs = window.findChild<QTabWidget *>("tabs");
    auto *editor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    auto *toggle = window.findChild<QAction *>("actionFormEdit");
    CHECK(toggle && !toggle->isChecked());
    toggle->trigger();
    app.processEvents();
    auto *canvas = editor->findChild<QWidget *>("formDesigner");
    auto *levels = editor->findChild<QToolButton *>("childLevels");
    auto *pathBar = editor->findChild<QWidget *>("schemePath");
    const auto currentLevel = [](SchemeEditor *view) {
        const auto *label = view->findChild<QLabel *>("currentSchemeLevel");
        return label ? label->text() : QString();
    };
    auto bar = [&] { return canvas->findChild<QToolBar *>("control_93842"); };
    auto memo = [&] { return canvas->findChild<QPlainTextEdit *>("control_66999"); };
    CHECK(toggle->isChecked() && bar() && memo() && memo()->isVisible() &&
          pathBar && pathBar->isVisible() && levels && levels->isEnabled() && currentLevel(editor) == "ROOT");
    CHECK(bar()->actions().size() == 5 && bar()->actions().first()->text() == "New" &&
          !bar()->actions().first()->icon().pixmap(16,16).isNull() && bar()->actions().last()->isSeparator());
    const auto client = bar()->parentWidget()->rect();
    CHECK(bar()->geometry() == QRect(0,0,client.width(),25));
    CHECK(memo()->geometry() == client.adjusted(0,25,0,0));
    const auto original = editor->source();
    CHECK(!canvas->findChild<QWidget *>("control_15904"));
    auto center = bar()->mapTo(canvas, bar()->rect().center());
    drag(canvas, center, center);
    auto *inspector = window.findChild<QTreeWidget *>("properties");
    const auto align = inspector->findItems("Align",Qt::MatchExactly);
    CHECK(align.size() == 1 && align.first()->text(1) == "caTop");
    if (!snapshots.isEmpty()) CHECK(window.grab().save(snapshots.at(0)));
    const auto edge = bar()->mapTo(canvas, QPoint(bar()->rect().center().x(),24));
    drag(canvas, edge, edge + QPoint(0,12));
    CHECK(bar()->height() == 37 && memo()->geometry() == client.adjusted(0,37,0,0));
    auto expected = original;
    expected.replace(" Height=25\n", " Height=37\n");
    CHECK(editor->source() == expected);
    editor->document()->undo();
    CHECK(editor->source() == original && bar()->height() == 25);
    bool openedChild = false;
    QTimer::singleShot(0, levels, [&] {
        auto *menu = levels->menu();
        const auto actions = menu->actions();
        if (menu->isVisible() && actions.size() == 1 && actions.first()->text().startsWith("ChildForm ")) {
            actions.first()->trigger();
            openedChild = true;
        }
        menu->close();
    });
    levels->showMenu();
    CHECK(openedChild);
    app.processEvents();
    auto *label = canvas->findChild<QLabel *>("control_29715");
    CHECK(label && label->isVisible() && label->text().contains('\n') && currentLevel(editor) == "ChildForm");
    CHECK(!bar() && !memo() && label->geometry() == QRect(100,15,175,50));
    center = label->mapTo(canvas, label->rect().center());
    drag(canvas, center, center + QPoint(7,5));
    expected = original;
    expected.replace(" Left=100\n", " Left=107\n").replace(" Top=15\n", " Top=20\n");
    CHECK(editor->source() == expected && window.saveCurrent());
    if (snapshots.size() >= 2) CHECK(window.grab().save(snapshots.at(1)));
    toggle->trigger();
    CHECK(!toggle->isChecked() && pathBar->isVisible() && currentLevel(editor) == "ChildForm");
    auto *editorViews = editor->findChild<QTabWidget *>("editorViews");
    auto *source = editor->findChild<QPlainTextEdit *>("sourceEditor");
    editorViews->setCurrentWidget(source->parentWidget());
    CHECK(pathBar->isVisible() && currentLevel(editor) == "ChildForm" &&
          source->textCursor().block().text().trimmed() == "BEGIN_SDK");
    if (snapshots.size() >= 3) CHECK(window.grab().save(snapshots.at(2)));
    toggle->trigger();
    auto *root = pathBar->findChild<QToolButton *>("schemeLevel0");
    CHECK(root && root->text() == "ROOT" && root->isVisible());
    root->click();
    CHECK(bar() && memo() && currentLevel(editor) == "ROOT");
    CHECK(window.openScheme(copy));
    auto *reopened = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    CHECK(reopened->source() == expected && !toggle->isChecked());

    // A child panel is embedded on its parent form. Geometry belongs to its inner Panel.
    const auto panelFile = temp.filePath("panel.sha");
    QFile nested(panelFile);
    CHECK(nested.open(QIODevice::WriteOnly));
    nested.write("Make(cpp)\nAdd(MainForm,1,0,0)\n{\n}\nAdd(ChildPanel,2,80,70)\n{\n}\nBEGIN_SDK\n"
                 "Add(EditMulti,3,14,14)\n{\n}\nAdd(Panel,4,56,56)\n{\n Left=20\n Top=30\n Width=180\n Height=90\n}\n"
                 "Add(Button,5,100,90)\n{\n Left=12\n Top=10\n Caption=\"Child\"\n}\nEND_SDK\n"
                 "Add(GroupBox,6,200,80)\n{\n Left=210\n Top=30\n Caption=\"Options\"\n Flat=0\n}\n"
                 "Add(StringTable,7,200,140)\n{\n Left=210\n Top=140\n Width=125\n Height=90\n Grid=0\n Columns=#7:Name=70|8:Value=40|\n}\n"
                 "Add(StringTableMT,8,200,190)\n{\n Left=12\n Top=145\n Width=180\n Height=90\n ColumnWidth=58\n Columns=#12:Name=70=-1=2|5:Value|\n}\n");
    nested.close();
    CHECK(window.openScheme(panelFile));
    toggle->trigger();
    auto *panelEditor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    auto *designer = panelEditor->findChild<QWidget *>("formDesigner");
    auto panel = [&] { return designer->findChild<QWidget *>("control_2"); };
    CHECK(panel() && panel()->geometry() == QRect(20,30,180,90) && panel()->findChild<QPushButton *>("control_5"));
    CHECK(!qobject_cast<QGroupBox *>(panel()));
    auto *group = designer->findChild<QGroupBox *>("control_6");
    CHECK(group && group->title() == "Options" && group->isFlat());
    auto *table = designer->findChild<QTableWidget *>("control_7");
    CHECK(table && table->columnCount() == 2 && table->showGrid());
    CHECK(table->horizontalHeaderItem(0)->text() == "Name" && table->columnWidth(0) == 70);
    CHECK(table->horizontalHeaderItem(1)->text() == "Value" && table->columnWidth(1) == 40);
    auto *mtTable = designer->findChild<QTableWidget *>("control_8");
    CHECK(mtTable && mtTable->columnCount() == 2);
    CHECK(mtTable->horizontalHeaderItem(0)->text() == "Name" && mtTable->columnWidth(0) == 70);
    CHECK(mtTable->horizontalHeaderItem(1)->text() == "Value" && mtTable->columnWidth(1) == 58);
    auto origin = panel()->mapTo(designer, QPoint(100,50));
    const auto before = panelEditor->source();
    drag(designer, origin, origin + QPoint(8,4));
    expected = before;
    expected.replace(" Left=20\n Top=30\n", " Left=28\n Top=34\n");
    CHECK(panelEditor->source() == expected);
    panelEditor->document()->undo();
    CHECK(panelEditor->source() == before);
    origin = panel()->mapTo(designer, QPoint(100,50));
    QMouseEvent enter(QEvent::MouseButtonDblClick, origin, designer->mapToGlobal(origin), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(designer,&enter);
    CHECK(currentLevel(panelEditor) == "ChildPanel");
    CHECK(!panel() && designer->findChild<QPushButton *>("control_5")->isVisible());
    auto *childButton = designer->findChild<QPushButton *>("control_5");
    QWidget *surface = childButton->parentWidget();
    const auto placement = surface->mapTo(designer, QPoint(60,40));
    auto *palette = window.findChild<QDockWidget *>("paletteDock");
    QListWidgetItem *item = nullptr;
    QListWidget *grid = nullptr;
    for (auto *list : palette->findChildren<QListWidget *>()) {
        const auto buttons = list->findItems("Button", Qt::MatchExactly);
        if (!buttons.isEmpty()) { item = buttons.first(); grid = list; break; }
    }
    CHECK(grid && item);
    grid->itemClicked(item);
    CHECK(panelEditor->source() == before && !designer->cursor().pixmap().isNull() &&
          designer->cursor().hotSpot() == QPoint(3, 3));
    drag(designer, placement, placement);
    const auto inserted = panelEditor->source();
    CHECK(inserted.contains("Left=60\n Top=40") && inserted.lastIndexOf("Add(Button,") < inserted.indexOf("END_SDK") &&
          designer->cursor().pixmap().isNull());
    CHECK(inspector->topLevelItem(0)->text(1) == "Button");
    const auto positions = inspector->findItems("Left", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(positions.size() == 1 && positions.first()->text(1) == "60");
    const auto caption = inspector->findItems("Caption", Qt::MatchExactly).first();
    auto *captionEdit = qobject_cast<QLineEdit *>(inspector->itemWidget(caption, 1));
    CHECK(captionEdit);
    captionEdit->setText("Nested button");
    captionEdit->setModified(true);
    captionEdit->editingFinished();
    app.processEvents();
    CHECK(panelEditor->source().contains("Caption=\"Nested button\""));
    const auto left = inspector->findItems("Left", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(left.size() == 1 && left.first()->checkState(0) == Qt::Unchecked);
    left.first()->setCheckState(0, Qt::Checked);
    app.processEvents();
    CHECK(panelEditor->source().contains("Point(doLeft)"));
    const int buttonId = panelEditor->selectedProperties().at(1).second.toInt();
    CHECK(panelEditor->connectPorts(buttonId, "onClick", buttonId, "doLeft"));
    const auto withLink = panelEditor->source();
    const auto enabledLeft = inspector->findItems("Left", Qt::MatchExactly | Qt::MatchRecursive);
    CHECK(enabledLeft.size() == 1 && enabledLeft.first()->checkState(0) == Qt::Checked);
    enabledLeft.first()->setCheckState(0, Qt::Unchecked);
    app.processEvents();
    CHECK(!panelEditor->source().contains("Point(doLeft)") && !panelEditor->source().contains(":doLeft,"));
    panelEditor->document()->undo();
    CHECK(panelEditor->source() == withLink);
    panelEditor->document()->undo();
    panelEditor->document()->undo();
    CHECK(!panelEditor->source().contains("Point(doLeft)"));
    auto *points = window.findChild<QToolButton *>("propertyPoints");
    auto *values = window.findChild<QToolButton *>("propertyValues");
    auto *system = window.findChild<QToolButton *>("propertySystem");
    CHECK(points && values && system && !points->icon().isNull() && !values->icon().isNull() && !system->icon().isNull());
    points->click();
    const auto focus = inspector->findItems("doSetFocus", Qt::MatchExactly);
    CHECK(focus.size() == 1 && inspector->isColumnHidden(1));
    focus.first()->setCheckState(0, Qt::Checked);
    app.processEvents();
    CHECK(panelEditor->source().contains("Point(doSetFocus)"));
    panelEditor->document()->undo();
    values->click();
    system->click();
    CHECK(!inspector->isColumnHidden(1) && inspector->findItems("Group", Qt::MatchExactly | Qt::MatchRecursive).size() == 1);
    system->click();
    panelEditor->deleteSelection();
    CHECK(panelEditor->source() == before);
    const std::unique_ptr<QMimeData> mime(grid->model()->mimeData({grid->indexFromItem(item)}));
    CHECK(mime && mime->hasFormat(FormCanvas::elementMime));
    QDragEnterEvent dragEnter(placement, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(designer, &dragEnter);
    CHECK(dragEnter.isAccepted());
    QDropEvent drop(placement, Qt::CopyAction, mime.get(), Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(designer, &drop);
    CHECK(drop.isAccepted() && panelEditor->source() == inserted);
    return 0;
}

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    const auto applicationPalette = app.palette();
    QTranslator translator;
    if (argc >= 3 && translator.load(app.applicationDirPath() + "/src/qt/hiasm_ru.qm"))
        app.installTranslator(&translator);
    QTemporaryDir settings;
    CHECK(settings.isValid() && argc >= 2);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
#ifdef Q_OS_WIN
    if (app.arguments().at(1) == "--native-frames") return checkNativeWindowStyles();
#endif
    if (app.arguments().at(1) == "--floating") return checkFloatingForm();
    if (app.arguments().at(1) == "--hierarchy" && argc >= 3)
        return checkFormHierarchy(app, app.arguments().at(2), app.arguments().mid(3));
    if (checkAlignment(app) || checkToolbar()) return 1;
    HiasmQtMainWindow window;
    CHECK(window.openScheme(app.arguments().at(1)));
    auto *viewMenu = window.findChild<QMenu *>("viewMenu");
    CHECK(viewMenu && window.menuBar()->actions().contains(viewMenu->menuAction()));
    window.findChild<QAction *>("theme_dark")->trigger();
    window.show();
    app.processEvents();
    auto *editor = qobject_cast<SchemeEditor *>(window.findChild<QTabWidget *>("tabs")->currentWidget());
    auto *views = editor->findChild<QTabWidget *>("editorViews");
    auto *diagram = editor->findChild<QGraphicsView *>("canvas");
    auto *zoom = editor->findChild<QSlider *>("zoomSlider");
    CHECK(zoom && zoom->value() == 100);
    zoom->setValue(150);
    CHECK(qFuzzyCompare(diagram->transform().m11(), 1.5));
    CHECK(editor->findChild<QLabel *>("zoomValue")->text() == "150%");
    zoom->setValue(100);
    const auto port = [&](int elementIndex, const char *name) -> QGraphicsItem * {
        for (auto *item : diagram->scene()->items())
            if (item->parentItem() && item->data(2).toString() == QString::fromLatin1(name) &&
                item->parentItem()->data(0).toInt() == elementIndex) return item;
        return nullptr;
    };
    auto *output = port(0,"onCreate");
    auto *input = port(0,"doClose");
    CHECK(output && input);
    CHECK(output->pos().x() == qgraphicsitem_cast<QGraphicsRectItem *>(output->parentItem())->rect().width());
    CHECK(input->pos().x() == 0);
    drag(diagram->viewport(), diagram->mapFromScene(output->scenePos()), diagram->mapFromScene(input->scenePos()));
    CHECK(editor->source().contains("link(onCreate,1:doClose,[])"));
    editor->document()->undo();
    CHECK(!editor->source().contains("link(onCreate,1:doClose,[])"));
    if (argc == 4) CHECK(window.grab().save(app.arguments().at(3)));
    views->setCurrentWidget(editor->findChild<QWidget *>("formPage"));
    app.processEvents();
    auto *canvas = editor->findChild<FormCanvas *>("formDesigner");
    auto button = [&] { return canvas->findChild<QPushButton *>("control_4"); };
    CHECK(button() && button()->isVisible() && button()->geometry() == QRect(268,16,96,32));
    CHECK(button()->palette().color(QPalette::Button) == applicationPalette.color(QPalette::Button));
    CHECK(button()->palette().color(QPalette::ButtonText) == applicationPalette.color(QPalette::ButtonText));
    if (argc >= 3) CHECK(window.grab().save(app.arguments().at(2)));
    canvas->setPreviewColorScheme(Qt::ColorScheme::Dark);
    CHECK(button()->palette().color(QPalette::Button).lightness() < 100);
    CHECK(button()->palette().color(QPalette::ButtonText).lightness() > 150);
    const QString original = editor->source();
    auto center = button()->mapTo(canvas, button()->rect().center());
    drag(canvas, center, center + QPoint(-12,7));
    CHECK(button()->pos() == QPoint(256,23) && editor->source().contains(" Left=256"));
    auto edge = button()->mapTo(canvas,button()->rect().bottomRight() - QPoint(1,1));
    drag(canvas,edge,edge + QPoint(15,8));
    CHECK(button()->size() == QSize(111,40));
    editor->document()->undo();
    CHECK(button()->size() == QSize(96,32) && button()->pos() == QPoint(256,23));
    editor->document()->undo();
    CHECK(editor->source() == original);
    auto *core = new SchemeEditor(QStringLiteral("Make(_base)\nAdd(hcTplForm,1,0,0)\n{\n}\n"
        "Add(hcTplButton,2,20,20)\n{\n Caption=\"Core\"\n}\n"), {}, {}, &window);
    core->findChild<QTabWidget *>("editorViews")->setCurrentWidget(core->findChild<QWidget *>("formPage"));
    auto *coreButton = core->findChild<QPushButton *>("control_2");
    CHECK(coreButton && coreButton->text() == "Core" && coreButton->size() == QSize(55,25));
    auto *coreFrame = core->findChild<QWidget *>("formFrame");
    CHECK(coreFrame && coreFrame->windowIcon().availableSizes() == QList<QSize>{QSize(16, 16)});
    FormCanvas framePreview;
    framePreview.show();
    const auto preview = [&](int border, int clientSize) {
        const auto scheme = readSchemeDiagram(QStringLiteral("Make(cpp)\nAdd(MainForm,1,0,0)\n"
            "{\n Width=320\n Height=180\n BorderStyle=%1\n ClientSize=%2\n Color=#123456\n AlphaBlendValue=204\n}\n")
            .arg(border).arg(clientSize));
        return framePreview.setLayer(scheme, 0, QStringLiteral("cpp"), {});
    };
    CHECK(preview(2, 0));
    auto *frame = framePreview.findChild<QWidget *>("formFrame");
    auto *clientArea = framePreview.findChild<QWidget *>("formClient");
    CHECK(frame && !framePreview.findChild<QWidget *>("formTitle") && clientArea && clientArea->size() == QSize(320,180));
    CHECK(frame->windowIcon().availableSizes() == QList<QSize>{QSize(24, 24)});
    CHECK(clientArea->geometry() == frame->rect() && clientArea->palette().color(QPalette::Window) == QColor("#123456"));
    CHECK(preview(2, 1) && frame->width() <= 320 && frame->height() <= 180);
    CHECK(preview(0, 1) && clientArea->geometry() == frame->rect() && frame->size() == QSize(320,180));
    CHECK(preview(4, 0) && clientArea->size() == QSize(320,180));
    for (const int border : {0, 4}) {
        CHECK(preview(border, 0));
        QTimer::singleShot(0, &framePreview, [&] {
            if (auto *menu = framePreview.findChild<QMenu *>()) {
                QKeyEvent select(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
                QApplication::sendEvent(menu, &select);
                QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(menu, &activate);
                menu->close();
            }
        });
        framePreview.customContextMenuRequested(QPoint(20,20));
        auto *native = framePreview.findChild<QWidget *>("nativeFormPreview");
        CHECK(native && native->isWindow() && native->size() == QSize(320,180));
        CHECK(native->windowIcon().cacheKey() == frame->windowIcon().cacheKey());
        CHECK(native->windowFlags().testFlag(Qt::FramelessWindowHint) == (border == 0));
        CHECK(qAbs(native->windowOpacity() - 0.8) < 0.01);
        native->close();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    HiasmQtMainWindow reopened;
    CHECK(reopened.findChild<QAction *>("theme_dark")->isChecked());
    reopened.findChild<QAction *>("theme_light")->trigger();
    app.processEvents();
    CHECK(button()->palette().color(QPalette::Button).lightness() < 100);
    canvas->setPreviewColorScheme(Qt::ColorScheme::Light);
    CHECK(button()->palette().color(QPalette::Button).lightness() > 150);

    const auto widgets = readSchemeDiagram(QStringLiteral(R"(Make(cpp)
Add(MainForm,1,0,0)
{
 Width=340
 Height=230
 Color=#F1F1F1
}
Add(Label,2,0,0)
{
 Left=12
 Top=12
 Caption="Contrast"
}
Add(ColorBox,3,0,0)
{
 Left=110
 Top=12
 DefColor=#445566
}
Add(TrackBar,4,0,0)
{
 Left=12
 Top=45
 Max=20
 Position=9
 TickCount=3
 TickMarks=2
}
Add(VisualShape,5,0,0)
{
 Left=235
 Top=12
 Width=65
 Height=50
 Color2=#123456
}
Add(TreeViewEx,6,0,0)
{
 Left=12
 Top=90
 Width=140
 Height=100
 Strings=#4:Root|1:(|5:Child|1:)|
}
Add(ChildScrollBox,7,0,0)
{
}
BEGIN_SDK
Add(EditMulti,8,0,0)
{
}
Add(ScrollBox,9,0,0)
{
 Left=180
 Top=90
 Width=135
 Height=100
 BorderStyle=1
}
Add(Button,10,0,0)
{
 Left=10
 Top=100
 Caption="Below the viewport"
}
END_SDK
)"));
    CHECK(framePreview.setLayer(widgets, 0, QStringLiteral("cpp"), {}));
    app.processEvents();
    const auto *label = framePreview.findChild<QLabel *>("control_2");
    CHECK(label && label->palette().color(QPalette::WindowText) == applicationPalette.color(QPalette::WindowText));
    const auto *colors = framePreview.findChild<QComboBox *>("control_3");
    CHECK(colors && colors->count() == 1);
    const auto swatch = colors->itemIcon(0).pixmap(colors->iconSize()).toImage();
    CHECK(!swatch.isNull() && swatch.pixelColor(swatch.rect().center()) == QColor("#445566"));
    const auto *track = framePreview.findChild<QSlider *>("control_4");
    CHECK(track && track->value() == 9 && track->tickInterval() == 3 && track->tickPosition() == QSlider::TicksBothSides);
    auto *shape = framePreview.findChild<QWidget *>("control_5");
    CHECK(shape && shape->grab().toImage().pixelColor(shape->rect().center()) == QColor("#123456"));
    const auto *tree = framePreview.findChild<QTreeWidget *>("control_6");
    CHECK(tree && tree->topLevelItemCount() == 1 && tree->topLevelItem(0)->childCount() == 1);
    CHECK(tree->topLevelItem(0)->child(0)->text(0) == "Child");
    const auto *scroll = framePreview.findChild<QScrollArea *>("control_7");
    CHECK(scroll && scroll->widget()->findChild<QPushButton *>("control_10") && scroll->verticalScrollBar()->maximum() > 0);
    if (argc >= 4) CHECK(framePreview.grab().save(app.arguments().at(3)));
    CHECK(checkCustomWidgetPreviews() == 0);
    CHECK(checkDockEditor() == 0);
    CHECK(checkFasm2PanelEditor() == 0);
    CHECK(checkDesignerWidgetPreviews() == 0);
    CHECK(checkFasm2FormTheme() == 0);
    CHECK(checkFormThemes() == 0);
}
