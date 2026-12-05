#include <QtWidgets>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>
#include "align_geometry.h"
#include "core_widgets.h"
#include "core_values.h"
#include "widget_theme_colors.h"

namespace {
struct Control {
    void *element;
    QPointer<QWidget> widget;
    QPointer<QWidget> content;
    QByteArray text;
    QImage image;
};

const HiasmQtHost *host;
std::unique_ptr<QApplication> app;
std::vector<std::unique_ptr<Control>> controls;
bool ending = false;
int argc = 1;
char appName[] = "HiAsm Core";
char *argv[] = {appName, nullptr};

QString prop(Control *c, const char *name) {
    return QString::fromUtf8(host->property(c->element, name));
}

void send(Control *c, const char *name, const QString &value = {}, double number = 0, int type = 0) {
    if (!ending) host->event(c->element, name, value.toUtf8().constData(), number, type);
}

void sendPair(Control *c, const char *name, int first, int second) {
    send(c, name, QString::fromUtf8(QJsonDocument(QJsonArray{first, second}).toJson(QJsonDocument::Compact)), 0, 5);
}

class ControlEvents final : public QObject {
public:
    ControlEvents(QWidget *widget, Control *control) : QObject(widget), control_(control) {
        widget->installEventFilter(this);
    }

    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Resize) {
            const auto size = static_cast<QResizeEvent *>(event)->size();
            sendPair(control_, "onResize", size.width(), size.height());
        } else if (event->type() == QEvent::KeyPress) {
            send(control_, "onKeyDown", {}, static_cast<QKeyEvent *>(event)->key(), 2);
        }
        return false;
    }

private:
    Control *control_;
};

int start(const HiasmQtHost *callbacks, const char *directory) {
    if (host || (QCoreApplication::instance() && !qobject_cast<QApplication *>(QCoreApplication::instance()))) return 0;
    host = callbacks;
    if (*directory) QCoreApplication::addLibraryPath(QString::fromUtf8(directory));
    if (!QCoreApplication::instance()) {
        app = std::make_unique<QApplication>(argc, argv);
        app->setQuitOnLastWindowClosed(false);
    }
    return 1;
}

void stop() {
    ending = true;
    for (auto i = controls.rbegin(); i != controls.rend(); ++i) delete (*i)->widget.data();
    controls.clear();
    app.reset();
    host = nullptr;
    ending = false;
}

void pump() {
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

class Form : public QWidget {
    Control *control;
public:
    Form(Control *c, QWidget *owner) : QWidget(owner, Qt::Window), control(c) {}
    void closeEvent(QCloseEvent *event) override {
        QWidget::closeEvent(event);
        if (!parentWidget()) send(control, "@close");
    }
};

class CoreAlignment final : public QObject {
public:
    static void attach(QWidget *owner, QWidget *widget, int side, QSize size) {
        auto *alignment = dynamic_cast<CoreAlignment *>(owner->findChild<QObject *>(
            QStringLiteral("hiasmCoreAlignment"), Qt::FindDirectChildrenOnly));
        if (!alignment) alignment = new CoreAlignment(owner);
        alignment->children_.append({widget, side, size, {}});
        widget->installEventFilter(alignment);
        alignment->arrange();
    }

    static void enableSplitter(QWidget *owner, QWidget *widget, int mode, int minimum, const QColor &color, bool standard) {
        auto *alignment = dynamic_cast<CoreAlignment *>(owner->findChild<QObject *>(
            QStringLiteral("hiasmCoreAlignment"), Qt::FindDirectChildrenOnly));
        if (!alignment) return;
        for (auto &child : alignment->children_) {
            if (child.widget != widget || child.side == HiasmAlign::Client) continue;
            const auto update = [alignment, widget](int extent) {
                for (auto &current : alignment->children_) {
                    if (current.widget != widget) continue;
                    if (HiasmAlign::vertical(current.side)) current.size.setHeight(extent);
                    else current.size.setWidth(extent);
                    break;
                }
                alignment->arrange();
            };
            child.handle = new Handle(owner, widget, child.side, mode, minimum, color, standard, update);
            alignment->arrange();
            break;
        }
    }

private:
    class Handle final : public QWidget {
    public:
        Handle(QWidget *owner, QWidget *control, int side, int mode, int minimum, const QColor &color, bool standard,
               std::function<void(int)> resizeControl)
            : QWidget(owner), control_(control), side_(side), mode_(mode), minimum_(minimum), color_(color),
              standard_(standard), resizeControl_(std::move(resizeControl)) {
            setObjectName(QStringLiteral("hiasmCoreSplitter"));
            setCursor(HiasmAlign::vertical(side_) ? Qt::SplitVCursor : Qt::SplitHCursor);
        }

    protected:
        void paintEvent(QPaintEvent *) override {
            QPainter painter(this);
            painter.fillRect(rect(), color_.isValid() ? color_ : palette().color(QPalette::Button));
            if (standard_) {
                painter.setPen(palette().color(QPalette::Mid));
                painter.drawRect(rect().adjusted(0, 0, -1, -1));
            }
        }

        void mousePressEvent(QMouseEvent *event) override {
            if (event->button() != Qt::LeftButton || !control_) return;
            anchor_ = coordinate(event);
            extent_ = HiasmAlign::vertical(side_) ? control_->height() : control_->width();
            if (mode_ != 2) {
                band_ = new QRubberBand(QRubberBand::Line, parentWidget());
                band_->setGeometry(geometry());
                band_->show();
            }
        }

        void mouseMoveEvent(QMouseEvent *event) override {
            if (!(event->buttons() & Qt::LeftButton) || !control_) return;
            if (!band_) {
                resizeControl_(requested(event));
            } else {
                auto marker = geometry();
                const int delta = (requested(event) - extent_) * direction();
                marker.translate(HiasmAlign::vertical(side_) ? 0 : delta, HiasmAlign::vertical(side_) ? delta : 0);
                band_->setGeometry(marker);
            }
        }

        void mouseReleaseEvent(QMouseEvent *event) override {
            if (event->button() != Qt::LeftButton || !band_) return;
            delete band_.data();
            resizeControl_(requested(event));
        }

    private:
        int direction() const { return side_ == HiasmAlign::Bottom || side_ == HiasmAlign::Right ? -1 : 1; }
        int coordinate(QMouseEvent *event) const {
            return qRound(HiasmAlign::vertical(side_) ? event->globalPosition().y() : event->globalPosition().x());
        }
        int requested(QMouseEvent *event) const {
            const int limit = qMax(0, (HiasmAlign::vertical(side_) ? parentWidget()->height() : parentWidget()->width()) - 4);
            return qBound(qBound(0, minimum_, limit), extent_ + (coordinate(event) - anchor_) * direction(), limit);
        }
        QPointer<QWidget> control_;
        QPointer<QRubberBand> band_;
        int side_, mode_, minimum_, anchor_ = 0, extent_ = 0;
        QColor color_;
        bool standard_;
        std::function<void(int)> resizeControl_;
    };

    struct Child { QPointer<QWidget> widget; int side; QSize size; QPointer<Handle> handle; };
    QList<Child> children_;
    QWidget *owner_;

    explicit CoreAlignment(QWidget *owner) : QObject(owner), owner_(owner) {
        setObjectName(QStringLiteral("hiasmCoreAlignment"));
        owner->installEventFilter(this);
    }

    bool eventFilter(QObject *watched, QEvent *event) override {
        if ((watched == owner_ && event->type() == QEvent::Resize) ||
            event->type() == QEvent::Show || event->type() == QEvent::Hide) arrange();
        return false;
    }

    void arrange() {
        auto free = owner_->contentsRect();
        for (const bool client : {false, true}) {
            for (const auto &child : children_) {
                if (!child.widget || child.widget->isHidden()) {
                    if (child.handle) child.handle->hide();
                    continue;
                }
                if ((child.side == HiasmAlign::Client) != client) continue;
                child.widget->setGeometry(HiasmAlign::take(free, child.side,
                    HiasmAlign::vertical(child.side) ? child.size.height() : child.size.width()));
                if (child.handle) {
                    child.handle->setGeometry(HiasmAlign::take(free, child.side, 4));
                    child.handle->show();
                }
            }
        }
    }
};

void addMenuItem(QMenu *menu, Control *control, const QString &label) {
    const int index = menu->actions().size();
    if (label == QStringLiteral("-")) {
        menu->addSeparator();
        return;
    }
    auto *action = menu->addAction(label);
    QObject::connect(action, &QAction::triggered, menu, [control, index] {
        send(control, "onClick", {}, index, 2);
    });
}

void *create(void *element, const char *kind, void *parentHandle) {
    auto record = std::make_unique<Control>();
    auto *c = record.get();
    c->element = element;
    auto *parent = static_cast<Control *>(parentHandle);
    QWidget *owner = parent ? (parent->content ? parent->content.data() : parent->widget.data()) : nullptr;
    const QByteArray cls(kind);
    const auto text = [&](const char *name) { return prop(c, name); };
    const auto number = [&](const char *name) { return text(name).toInt(); };
    const auto caption = text("Caption");
    QWidget *w = nullptr;
    const bool form = cls == "HCWE_Form" || cls == "HCWE_MainForm";
    const bool dialog = cls == "HCWE_Dialog";
    if (cls == "HCPopupMenu") {
        auto *menu = new QMenu(owner);
        for (const auto &label : text("Menu").split('\n', Qt::SkipEmptyParts))
            addMenuItem(menu, c, label);
        QObject::connect(menu, &QMenu::aboutToHide, menu, [c] { send(c, "onEndPopup"); });
        c->widget = menu;
        controls.push_back(std::move(record));
        return c;
    } else if (cls == "HCMessage") {
        auto *message = new QMessageBox(owner);
        message->setTextFormat(Qt::PlainText);
        const QMessageBox::StandardButtons buttons[] = {QMessageBox::NoButton, QMessageBox::Ok,
            QMessageBox::Close, QMessageBox::Cancel, QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Ok | QMessageBox::Cancel};
        message->setStandardButtons(buttons[qBound(0, number("Type"), 5)]);
        QObject::connect(message, &QMessageBox::finished, message, [c](int result) {
            int response = -4;
            switch (result) {
            case QMessageBox::Ok: response = -5; break;
            case QMessageBox::Cancel: response = -6; break;
            case QMessageBox::Close: response = -7; break;
            case QMessageBox::Yes: response = -8; break;
            case QMessageBox::No: response = -9; break;
            }
            send(c, "onMessage", {}, response, 2);
        });
        c->widget = message;
        controls.push_back(std::move(record));
        return c;
    } else if (cls == "HCOpenDialog" || cls == "HCSaveDialog") {
        auto *chooser = new QFileDialog(owner, text("Title"), text("StartDir"), text("Filter"));
        chooser->setAcceptMode(cls == "HCSaveDialog" ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
        chooser->setFileMode(cls == "HCSaveDialog" ? QFileDialog::AnyFile : QFileDialog::ExistingFile);
        QObject::connect(chooser, &QFileDialog::fileSelected, chooser, [c](const QString &file) { send(c, "onExecute", file, 0, 1); });
        QObject::connect(chooser, &QFileDialog::rejected, chooser, [c] { send(c, "onCancel"); });
        c->widget = chooser;
        controls.push_back(std::move(record));
        return c;
    } else if (form || dialog) {
        w = dialog ? static_cast<QWidget *>(new QDialog(owner)) : new Form(c, owner);
        w->setWindowTitle(caption);
        if (form && number("BorderStyle") == 0) w->setWindowFlag(Qt::FramelessWindowHint);
        if (form && text("StayOnTop") == "0") w->setWindowFlag(Qt::WindowStaysOnTopHint);
        if (form && number("Modal") == 0) w->setWindowModality(Qt::ApplicationModal);
        if (dialog) {
            auto *buttons = new QDialogButtonBox(w);
            const auto labels = text("Buttons").split('\n', Qt::SkipEmptyParts);
            for (int i = 0; i < labels.size(); ++i) {
                auto *button = buttons->addButton(labels.at(i), QDialogButtonBox::ActionRole);
                QObject::connect(button, &QPushButton::clicked, w, [c, i] { send(c, "onButtonDown", {}, i, 2); });
            }
            auto *layout = new QVBoxLayout(w);
            layout->addWidget(buttons);
            if (!owner) QObject::connect(static_cast<QDialog *>(w), &QDialog::finished, w, [c] { send(c, "@close"); });
        }
    } else if (cls == "HCWE_Button" || cls == "HCWE_BitBtn") {
        auto *button = new QPushButton(caption, owner);
        QObject::connect(button, &QPushButton::clicked, button, [c] { send(c, "onClick"); });
        w = button;
    } else if (cls == "HCWE_Label" || cls == "HCWE_Image") {
        auto *label = new QLabel(caption, owner);
        label->setTextFormat(Qt::PlainText);
        if (cls == "HCWE_Label") {
            const Qt::Alignment alignments[]{Qt::AlignLeft, Qt::AlignRight, Qt::AlignHCenter, Qt::AlignJustify};
            label->setAlignment(alignments[qBound(0, number("Alignment"), 3)] | Qt::AlignVCenter);
        }
        if (cls == "HCWE_Image") {
            c->image.loadFromData(QByteArray::fromBase64(text("Image").toLatin1()));
            if (c->image.isNull() && !text("FileName").isEmpty()) c->image.load(text("FileName"));
            label->setPixmap(QPixmap::fromImage(c->image));
        }
        w = label;
    } else if (cls == "HCWE_Edit") {
        auto *edit = new QLineEdit(text("Text"), owner);
        edit->setReadOnly(number("ReadOnly") == 0);
        if (number("Password") == 0) edit->setEchoMode(QLineEdit::Password);
        QObject::connect(edit, &QLineEdit::textChanged, edit, [c](const QString &value) { send(c, "onChange", value, 0, 1); });
        QObject::connect(edit, &QLineEdit::returnPressed, edit, [c, edit] {
            const auto value = edit->text();
            edit->clear();
            send(c, "onEnter", value, 0, 1);
        });
        w = edit;
    } else if (cls == "HCWE_Memo" || cls == "HCWE_SynEdit" || cls == "HCWE_SDKEdit") {
        auto *edit = new QPlainTextEdit(text("Strings"), owner);
        edit->setReadOnly(number("ReadOnly") == 0);
        if (cls == "HCWE_Memo" && !text("ScrollBars").isEmpty()) {
            const int bars = number("ScrollBars");
            edit->setHorizontalScrollBarPolicy(bars & 1 ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
            edit->setVerticalScrollBarPolicy(bars & 2 ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
            edit->setLineWrapMode(bars & 1 ? QPlainTextEdit::NoWrap : QPlainTextEdit::WidgetWidth);
        }
        QObject::connect(edit, &QPlainTextEdit::textChanged, edit, [c, edit] { send(c, "onChange", edit->toPlainText(), 0, 1); });
        w = edit;
    } else if (cls == "HCWE_CheckBox") {
        auto *check = new QCheckBox(caption, owner);
        check->setChecked(number("Checked") == 0);
        QObject::connect(check, &QCheckBox::toggled, check, [c](bool value) { send(c, "onCheck", {}, value, 2); });
        w = check;
    } else if (cls == "HCWE_ListBox" || cls == "HCWE_ComboBox") {
        const auto items = CoreValues::lines(text("Strings"));
        if (cls == "HCWE_ListBox") {
            auto *list = new QListWidget(owner);
            list->addItems(items);
            QObject::connect(list, &QListWidget::currentRowChanged, list, [c, list](int row) {
                if (row < 0) return;
                if (prop(c, "DataType").toInt() == 0) send(c, "onClick", {}, row, 2);
                else send(c, "onClick", list->item(row)->text(), 0, 1);
            });
            w = list;
        } else {
            auto *combo = new QComboBox(owner);
            combo->setEditable(number("ReadOnly") != 0);
            combo->addItems(items);
            QObject::connect(combo, &QComboBox::currentIndexChanged, combo, [c, combo](int row) {
                if (prop(c, "DataType").toInt() == 0) send(c, "onClick", {}, row, 2);
                else send(c, "onClick", combo->currentText(), 0, 1);
            });
            w = combo;
        }
    } else if (cls == "HCWE_ScrollBar") {
        auto *bar = new QScrollBar(number("Kind") ? Qt::Vertical : Qt::Horizontal, owner);
        bar->setRange(qRound(text("Min").toDouble()), text("Max").isEmpty() ? 100 : qRound(text("Max").toDouble()));
        bar->setValue(qRound(text("Position").toDouble()));
        bar->setTracking(number("ScrollMode") == 0);
        QObject::connect(bar, &QScrollBar::valueChanged, bar, [c](int value) { send(c, "onPosition", {}, value, 2); });
        QObject::connect(bar, &QScrollBar::actionTriggered, bar, [c, bar](int action) {
            static constexpr int codes[]{-1, 1, 0, 3, 2, 6, 7, 4};
            if (action > 0 && action < int(std::size(codes)))
                sendPair(c, "onScroll", action == QAbstractSlider::SliderMove && bar->isSliderDown() ? 5 : codes[action],
                         bar->sliderPosition());
        });
        QObject::connect(bar, &QScrollBar::sliderReleased, bar, [c, bar] { sendPair(c, "onScroll", 8, bar->sliderPosition()); });
        w = bar;
    } else if (cls == "HCWE_ProgressBar") {
        auto *bar = new QProgressBar(owner);
        bar->setRange(0, 1000);
        bar->setValue(0);
        bar->setOrientation(number("Orientation") >= 2 ? Qt::Vertical : Qt::Horizontal);
        bar->setInvertedAppearance(number("Orientation") % 2);
        if (!text("Text").isEmpty()) bar->setFormat(text("Text"));
        QObject::connect(bar, &QProgressBar::valueChanged, bar, [c](int value) { send(c, "onValue", {}, value / 1000.0, 3); });
        w = bar;
    } else if (cls == "HCWE_FileChooserButton" || cls == "HCWE_ColorButton" || cls == "HCWE_ColorPicker") {
        auto *button = new QPushButton(text("Title"), owner);
        if (cls == "HCWE_FileChooserButton") {
            QObject::connect(button, &QPushButton::clicked, button, [c, button] {
                const auto title = prop(c, "Title");
                const auto mode = prop(c, "Action").toInt();
                auto *chooser = new QFileDialog(button, title);
                chooser->setAttribute(Qt::WA_DeleteOnClose);
                if (mode >= 2) chooser->setFileMode(QFileDialog::Directory);
                if (mode == 1) chooser->setAcceptMode(QFileDialog::AcceptSave);
                QObject::connect(chooser, &QFileDialog::fileSelected, button, [c](const QString &file) { send(c, "onSelect", file, 0, 1); });
                chooser->open();
            });
        } else {
            button->setText(text("Color"));
            QObject::connect(button, &QPushButton::clicked, button, [c, button, cls] {
                auto *chooser = new QColorDialog(QColor(button->text()), button);
                chooser->setAttribute(Qt::WA_DeleteOnClose);
                QObject::connect(chooser, &QColorDialog::colorSelected, button, [c, button, cls](const QColor &color) {
                    button->setText(color.name());
                    if (cls == "HCWE_ColorPicker") send(c, "onClickColor", {}, color.red() | color.green() << 8 | color.blue() << 16, 2);
                    else send(c, "onSelect", color.name(), 0, 1);
                });
                chooser->open();
            });
        }
        w = button;
    } else if (cls == "HCWE_VPaned" || cls == "HCWE_HPaned") {
        w = new QSplitter(cls == "HCWE_VPaned" ? Qt::Vertical : Qt::Horizontal, owner);
    } else if (cls == "HCWE_TabControl") {
        auto *tabs = new QTabWidget(owner);
        const QTabWidget::TabPosition positions[] = {QTabWidget::North, QTabWidget::South, QTabWidget::West, QTabWidget::East};
        tabs->setTabPosition(positions[qBound(0, number("Position"), 3)]);
        QObject::connect(tabs, &QTabWidget::currentChanged, tabs, [c](int index) { send(c, "onChange", {}, index, 2); });
        w = tabs;
    } else if (cls == "HCWE_Expander") {
        w = new QWidget(owner);
        auto *layout = new QVBoxLayout(w);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(number("Spacing"));
        auto *toggle = new QToolButton(w);
        toggle->setText(text("Label"));
        toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        toggle->setCheckable(true);
        layout->addWidget(toggle, 0, Qt::AlignLeft);
        auto *content = new QWidget(w);
        c->content = content;
        auto *contentLayout = new QVBoxLayout(content);
        contentLayout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(content, 1);
        const auto expand = [toggle, content](bool expanded) {
            toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
            content->setVisible(expanded);
        };
        QObject::connect(toggle, &QToolButton::toggled, content, expand);
        toggle->setChecked(number("State") == 1);
        expand(toggle->isChecked());
    } else if (cls == "HCWE_VBox" || cls == "HCWE_HBox" || cls.endsWith("ButtonBox") ||
               cls == "HCWE_GroupBox" || cls == "HCWE_Frame" || cls == "HCWE_Panel" ||
               cls == "HCWE_HandleBox" || cls == "HCWE_Fixed") {
        const bool framed = cls == "HCWE_GroupBox" || cls == "HCWE_Frame" || cls == "HCWE_Panel";
        w = framed ? static_cast<QWidget *>(new QGroupBox(caption, owner)) : new QWidget(owner);
        if (cls != "HCWE_Fixed" && cls != "HCWE_Panel") {
            const bool horizontal = cls == "HCWE_HBox" || cls == "HCWE_HButtonBox";
            auto *layout = new QBoxLayout(horizontal ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom, w);
            layout->setSpacing(number("Spacing"));
            if (!framed) layout->setContentsMargins(0, 0, 0, 0);
        }
    }
    if (!w) return nullptr;
    c->widget = w;
    w->setObjectName(QString::fromLatin1(kind));
    if (owner && !form && !dialog) {
        if (auto *split = qobject_cast<QSplitter *>(owner)) split->addWidget(w);
        else if (auto *tabs = qobject_cast<QTabWidget *>(owner)) {
            const QSignalBlocker blocker(tabs);
            tabs->addTab(w, caption);
        } else if (auto *layout = qobject_cast<QBoxLayout *>(owner->layout())) {
            const int position = qobject_cast<QDialog *>(owner) ? layout->count() - 1 : layout->count();
            layout->insertWidget(position, w, number("Expand") == 0 ? 1 : 0);
        }
    }
    const QSize size(qMax(1, number("Width")), qMax(1, number("Height")));
    w->resize(size);
    w->move(number("Left"), number("Top"));
    if (form && (number("Resizable") != 0 || number("BorderStyle") == 1 || number("BorderStyle") == 3 ||
                 number("BorderStyle") == 4 || number("BorderStyle") == 6 || number("BorderStyle") == 8))
        w->setFixedSize(size);
    w->setEnabled(number("Enabled") == 0);
    w->setToolTip(text("Hint"));
    static constexpr Qt::CursorShape cursors[]{Qt::ArrowCursor, Qt::IBeamCursor, Qt::PointingHandCursor,
        Qt::WaitCursor, Qt::WhatsThisCursor, Qt::BusyCursor, Qt::WaitCursor, Qt::CrossCursor, Qt::SizeAllCursor,
        Qt::ForbiddenCursor, Qt::SizeAllCursor, Qt::SizeBDiagCursor, Qt::SizeVerCursor, Qt::SizeFDiagCursor,
        Qt::SizeHorCursor, Qt::UpArrowCursor, Qt::CrossCursor, Qt::BusyCursor};
    const int cursor = number("Cursor");
    if (cursor > 0 && cursor < int(std::size(cursors))) w->setCursor(cursors[cursor]);
    if (!text("Ctl3D").isEmpty()) {
        if (auto *frame = qobject_cast<QFrame *>(w))
            frame->setFrameShadow(number("Ctl3D") == 0 ? QFrame::Sunken : QFrame::Plain);
        if (auto *edit = qobject_cast<QLineEdit *>(w)) edit->setFrame(number("Ctl3D") == 0);
    }
    new ControlEvents(w, c);
    const auto color = HiasmColors::resolve(text("Color"), w->palette());
    if (color.isValid()) HiasmColors::applyBackground(w, color.name());
    const auto fontValue = text("Font");
    if (text("ParentFont") != "0" && fontValue.startsWith(u'[') && fontValue.endsWith(u']')) {
        const auto fontFields = fontValue.mid(1, fontValue.size() - 2).split(u',');
        if (fontFields.size() >= 3) {
            auto font = w->font();
            if (!fontFields.at(0).isEmpty()) font.setFamily(fontFields.at(0));
            const int size = fontFields.at(1).toInt(), style = fontFields.at(2).toInt();
            if (size > 0) font.setPointSize(qMin(120, size));
            font.setBold(style & 1);
            font.setItalic(style & 2);
            font.setUnderline(style & 4);
            font.setStrikeOut(style & 8);
            w->setFont(font);
            const auto ink = HiasmColors::resolve(fontFields.value(3), w->palette());
            if (ink.isValid()) {
                auto palette = w->palette();
                for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) palette.setColor(role, ink);
                w->setPalette(palette);
            }
        }
    }
    if (cls == "HCWE_Label" && text("AutoSize") == "0") w->adjustSize();
    if (owner && !form && !dialog) w->setVisible(number("Visible") == 0);
    if (owner && !form && !dialog && !owner->layout() && !qobject_cast<QTabWidget *>(owner) && !qobject_cast<QSplitter *>(owner)) {
        const int align = number("Align");
        if (align >= HiasmAlign::Left && align <= HiasmAlign::Client) {
            CoreAlignment::attach(owner, w, align, size);
            if (number("ModeSp") > 0) CoreAlignment::enableSplitter(owner, w, number("ModeSp"), number("MinOwn"),
                HiasmColors::resolve(text("ColorSp"), w->palette()), number("StyleSp") == 1);
        }
    }
    controls.push_back(std::move(record));
    return c;
}

void show(void *handle) {
    auto *c = static_cast<Control *>(handle);
    if (!c->widget || prop(c, "Visible").toInt() != 0) return;
    QList<QPair<int, QWidget *>> order;
    for (const auto &control : controls) {
        auto *widget = control->widget.data();
        if (widget && c->widget->isAncestorOf(widget) && widget->window() == c->widget && widget->focusPolicy() != Qt::NoFocus)
            order.append({prop(control.get(), "TabOrder").toInt(), widget});
    }
    if (std::any_of(order.cbegin(), order.cend(), [](const auto &entry) { return entry.first != 0; })) {
        std::stable_sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (qsizetype i = 1; i < order.size(); ++i) QWidget::setTabOrder(order.at(i - 1).second, order.at(i).second);
    }
    c->widget->show();
}

int work(void *handle, const char *name, const char *value, double number) {
    auto *c = static_cast<Control *>(handle);
    auto *widget = c->widget.data();
    if (!widget) return 0;
    const QByteArray command(name);
    const auto text = QString::fromUtf8(value);
    if (!std::isfinite(number)) number = 0;
    const int index = qBound(-2147483647.0, number, 2147483647.0);
    if (auto *menu = qobject_cast<QMenu *>(widget)) {
        if (command == "doPopup") menu->popup(QCursor::pos());
        else if (command == "doAddItem") addMenuItem(menu, c, text);
        else if (command == "doClear") menu->clear();
        else return 0;
    } else if (command == "doVisible") widget->setVisible(number != 0);
    else if (command == "doEnabled") widget->setEnabled(number != 0);
    else if (command == "doShow") widget->show();
    else if (command == "doShowModal" && widget->isWindow()) {
        widget->setWindowModality(Qt::ApplicationModal);
        widget->show();
    }
    else if (command == "doClose") {
        if (widget->isWindow()) widget->close();
        else widget->hide();
    }
    else if (command == "doRun" && qobject_cast<QDialog *>(widget)) static_cast<QDialog *>(widget)->open();
    else if (auto *message = qobject_cast<QMessageBox *>(widget); message && command == "doMessage") {
        message->setWindowTitle(prop(c, "Caption"));
        message->setText(text);
        message->open();
    } else if (auto *chooser = qobject_cast<QFileDialog *>(widget); chooser && command == "doExecute") {
        if (!text.isEmpty()) chooser->selectFile(text);
        chooser->open();
    }
    else if (auto *edit = qobject_cast<QLineEdit *>(widget)) {
        if (command == "doText") edit->setText(text);
        else if (command == "doText2") { const QSignalBlocker blocker(edit); edit->setText(text); }
        else return 0;
    } else if (auto *edit = qobject_cast<QPlainTextEdit *>(widget)) {
        if (command == "doText") edit->setPlainText(text);
        else if (command == "doAdd") edit->appendPlainText(text);
        else if (command == "doClear") edit->clear();
        else if (command == "doSetSelect") edit->textCursor().insertText(text);
        else if (command == "doLoad") {
            if (const auto loaded = CoreValues::loadText(text)) edit->setPlainText(*loaded);
        } else if (command == "doSave") {
            CoreValues::saveText(text, edit->toPlainText());
        } else return 0;
    } else if (auto *label = qobject_cast<QLabel *>(widget)) {
        if (command == "doCaption") {
            label->setText(text);
            if (prop(c, "AutoSize") == "0" && prop(c, "Align").toInt() == 0) label->adjustSize();
        }
        else if (command == "doLoadFromFile") {
            c->image = QImage(text);
            label->setPixmap(QPixmap::fromImage(c->image));
        }
        else if (command == "doLoadFromImage") {
            c->image = QImage::fromData(QByteArray::fromBase64(text.toLatin1()));
            label->setPixmap(QPixmap::fromImage(c->image));
        }
        else return 0;
    } else if (auto *check = qobject_cast<QCheckBox *>(widget); check && command == "doCheck") check->setChecked(number != 0);
    else if (auto *scroll = qobject_cast<QScrollBar *>(widget); scroll && command == "doPosition") scroll->setValue(index);
    else if (auto *bar = qobject_cast<QProgressBar *>(widget); bar && command == "doValue") bar->setValue(qRound(qBound(0.0, number, 1.0) * 1000));
    else if (auto *tabs = qobject_cast<QTabWidget *>(widget); tabs && command == "doSelect") tabs->setCurrentIndex(index);
    else if (auto *combo = qobject_cast<QComboBox *>(widget)) {
        if (command == "doSelectByIndex") { combo->setCurrentIndex(index); return 1; }
        const QSignalBlocker blocker(combo);
        if (command == "doAdd") combo->addItem(text);
        else if (command == "doClear") combo->clear();
        else if (command == "doDelete") combo->removeItem(index);
        else if (command == "doInsert") combo->insertItem(qBound(0, index, combo->count()), text);
        else if (command == "doText") { combo->clear(); combo->addItems(CoreValues::lines(text)); }
        else if (command == "doLoad") {
            if (const auto loaded = CoreValues::loadText(text)) { combo->clear(); combo->addItems(CoreValues::lines(*loaded)); }
            else return 1;
        } else if (command == "doSave") {
            QStringList items;
            for (int i = 0; i < combo->count(); ++i) items.append(combo->itemText(i));
            CoreValues::saveText(text, items.join(u'\n'));
            return 1;
        }
        else return 0;
        send(c, "onChange");
    } else if (auto *list = qobject_cast<QListWidget *>(widget)) {
        if (command == "doAdd") list->addItem(text);
        else if (command == "doText") { list->clear(); list->addItems(text.split('\n')); }
        else if (command == "doClear") list->clear();
        else if (command == "doDelete") delete list->takeItem(index);
        else if (command == "doInsert") list->insertItem(index, text);
        else if (command == "doSelectByIndex") list->setCurrentRow(index);
        else if (command == "doLoad") {
            QFile file(text);
            if (file.open(QIODevice::ReadOnly)) { list->clear(); list->addItems(QString::fromUtf8(file.readAll()).split('\n')); }
        } else if (command == "doSave") {
            QStringList lines;
            for (int i = 0; i < list->count(); ++i) lines.append(list->item(i)->text());
            QSaveFile file(text);
            if (file.open(QIODevice::WriteOnly)) { file.write(lines.join('\n').toUtf8()); file.commit(); }
        } else return 0;
    } else if (auto *button = qobject_cast<QPushButton *>(widget); button && command == "doColor") button->setText(text);
    else return 0;
    return 1;
}

int read(void *handle, const char *name, const char **value, double *number) {
    auto *c = static_cast<Control *>(handle);
    auto *widget = c->widget.data();
    const QByteArray point(name);
    QString text;
    const auto array = [&](const QStringList &items) {
        c->text = QJsonDocument(QJsonArray::fromStringList(items)).toJson(QJsonDocument::Compact);
        *value = c->text.constData();
        return 5;
    };
    if (auto *edit = qobject_cast<QLineEdit *>(widget); edit && point == "Text") text = edit->text();
    else if (auto *edit = qobject_cast<QPlainTextEdit *>(widget)) {
        if (point == "Count") { *number = edit->blockCount(); return 2; }
        if (point == "Array") return array(CoreValues::lines(edit->toPlainText()));
        if (point != "Text" && point != "Array") return 0;
        text = edit->toPlainText();
    } else if (auto *list = qobject_cast<QListWidget *>(widget)) {
        if (point == "Index") { *number = list->currentRow(); return 2; }
        if (point == "Count") { *number = list->count(); return 2; }
        if (point != "Text" && point != "Array") return 0;
        QStringList lines;
        for (int i = 0; i < list->count(); ++i) lines.append(list->item(i)->text());
        if (point == "Array") return array(lines);
        text = lines.join('\n');
    } else if (auto *combo = qobject_cast<QComboBox *>(widget)) {
        if (point == "Index") { *number = combo->currentIndex(); return 2; }
        if (point == "Count") { *number = combo->count(); return 2; }
        if (point == "EditText") text = combo->currentText();
        else if (point == "Text" || point == "Array") {
            QStringList items;
            for (int i = 0; i < combo->count(); ++i) items.append(combo->itemText(i));
            if (point == "Array") return array(items);
            text = items.join(u'\n');
        } else return 0;
    } else if (qobject_cast<QLabel *>(widget) && point == "Picture") {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!c->image.isNull() && !c->image.save(&buffer, "PNG")) return 0;
        c->text = png.toBase64();
        *value = c->text.constData();
        return 4;
    } else if (auto *label = qobject_cast<QLabel *>(widget); label && point == "Caption") text = label->text();
    else if (auto *check = qobject_cast<QCheckBox *>(widget); check && point == "Checked") { *number = check->isChecked(); return 2; }
    else if (auto *scroll = qobject_cast<QScrollBar *>(widget); scroll && point == "CurPos") { *number = scroll->value(); return 2; }
    else if (auto *tabs = qobject_cast<QTabWidget *>(widget); tabs && point == "CurrentIndex") { *number = tabs->currentIndex(); return 2; }
    else return 0;
    c->text = text.toUtf8();
    *value = c->text.constData();
    return 1;
}
}

extern "C" Q_DECL_EXPORT const HiasmQtWidgets *hiasm_qt_widgets(unsigned version) {
    static const HiasmQtWidgets api{start, stop, pump, create, show, work, read};
    return version == 2 ? &api : nullptr;
}
