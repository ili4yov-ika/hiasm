#include "form_canvas.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "../../packs/cpp/qt/align_geometry.h"
#include "package_paths.h"
#include "appearance.h"
#include "element_config.h"
#include "property_image_editor.h"
#include "package_ports.h"
#include "studio_tools.h"
#include "../RTCG/CGTShare.h"
#include "../RTCG/fasm2_elements.h"
#include "../../packs/cpp/qt/custom_widgets.h"
#include "../../packs/cpp/qt/designer_widgets.h"
#include "../../packs/cpp/qt/widget_theme_colors.h"
#include "../../packs/cpp/qt/visual_shape.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QDragEnterEvent>
#include <QtWidgets/qdrawutil.h>
#include <QFrame>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QProgressBar>
#include <QRadioButton>
#include <QRegularExpression>
#include <QStyleFactory>
#include <QStyleHints>
#include <QWindow>
#include <QScrollArea>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QStorageInfo>
#include <QTabWidget>
#include <QToolBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTextEdit>
#include <QHeaderView>
#include <QToolBar>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <functional>

namespace {
class FormMoveHandle final : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(palette().color(QPalette::Mid));
        painter.setBrush(palette().color(underMouse() ? QPalette::Highlight : QPalette::Button));
        painter.drawEllipse(rect().adjusted(1, 1, -1, -1));
        painter.translate(rect().center() + QPoint(1, 1));
        painter.setPen(QPen(palette().color(underMouse() ? QPalette::HighlightedText : QPalette::ButtonText), 1.5,
                            Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (int i = 0; i < 4; ++i) {
            painter.drawLine(0, 0, 0, -6);
            painter.drawPolyline(QPolygon{QPoint(-3, -3), QPoint(0, -6), QPoint(3, -3)});
            painter.rotate(90);
        }
    }
};
using Values = QHash<QString,QString>;

struct ApplicationAppearance {
    QString style;
    QPalette palette;
    Qt::ColorScheme scheme;
};

const ApplicationAppearance &applicationAppearance() {
    static const ApplicationAppearance value{
        QApplication::style()->name(), QApplication::palette(), QGuiApplication::styleHints()->colorScheme()
    };
    return value;
}

class FormSurface final : public QWidget {
public:
    using QWidget::QWidget;
    QImage picture;

protected:
    void paintEvent(QPaintEvent *) override {
        if (!picture.isNull()) {
            QPainter painter(this);
            painter.drawImage(QPoint(), picture);
        }
    }
};

QString displayString(QString value) {
    QStringList lines;
    if (decodeSchemeLines(value, lines)) return lines.join(u'\n');
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.mid(1, value.size() - 2);
    return value.replace(QStringLiteral("\\r\\n"), QStringLiteral("\n"));
}

Values formProperties(const SchemeElement &element, const ElementConfig &config, bool dark = false) {
    Values values;
    for (const auto &p : config.properties) values.insert(QString::fromUtf8(p.name), QString::fromUtf8(p.initial));
    for (const auto &[name, value] : element.properties) values.insert(name, value);
    if (dark) for (const auto &p : config.properties) {
        if (p.type != 8) continue;
        const auto name = QString::fromUtf8(p.name);
        const auto key = name + QString::fromLatin1(HiasmColors::darkSuffix);
        for (const auto &[property, value] : element.properties) {
            if (!value.trimmed().isEmpty() && property.compare(key, Qt::CaseInsensitive) == 0) {
                values.insert(name, value);
                break;
            }
        }
    }
    for (const auto &[preview, property] : config.editProperties) {
        const auto key = QString::fromUtf8(property);
        if (values.contains(key)) values.insert(QString::fromUtf8(preview), values.value(key));
    }
    return values;
}

QString previewKind(const QString &name, const ElementConfig &config) {
    if (name == "StringTable" || name == "StringTableMT" || name == "DataGrid") return name;
    if (name == "AlphaImage" || name == "ImgBtn" || name == "Flash") return name;
    if (name == "LED" || name == "FontBox" || name == "BitBtn" || name == "DatePicker" || name == "Image") return name;
    if (name == "ColorBox" || name == "DriveBox" || name == "CtrlPalette" || name == "VisualShape" ||
        name == "RichEdit" || name == "TreeViewEx") return name;
    if (!config.editClass.isEmpty()) return QString::fromUtf8(config.editClass);
    return config.className.startsWith("HCWE_") ? QString::fromUtf8(config.className.mid(5)) : name;
}

void applyFormFont(QWidget *widget, const Values &values, bool root = false) {
    if (!root && values.value("ParentFont", "1") == "0") return;
    const auto spec = values.value("Font");
    if (!spec.startsWith('[') || !spec.endsWith(']')) return;
    const auto fields = spec.mid(1, spec.size()-2).split(',');
    const auto size = fields.value(1).toInt();
    if (fields.size() < 3 || size < 1 || size > 256) return;
    QFont font(fields.first(), size);
    const int flags = fields.at(2).toInt();
    font.setBold(flags & 1);
    font.setItalic(flags & 2);
    font.setUnderline(flags & 4);
    font.setStrikeOut(flags & 8);
    widget->setFont(font);
}

class PanelPreview final : public QWidget {
public:
    PanelPreview(const Values &values, QWidget *parent) : QWidget(parent), values_(values) {
        setAutoFillBackground(true);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        QRect area = rect();
        const auto bevel = [&](int style) {
            const int width = qBound(0, values_.value("BevelWidth").toInt(), qMax(0, qMin(area.width(), area.height()) / 2));
            if (!style || !width) return;
            qDrawShadeRect(&painter, area, palette(), style == 1, width);
            area.adjust(width, width, -width, -width);
        };
        bevel(values_.value("BevelOuter").toInt());
        if (values_.value("BorderStyle").toInt() && !area.isEmpty()) {
            painter.setPen(palette().color(QPalette::Dark));
            painter.drawRect(area.adjusted(0, 0, -1, -1));
            area.adjust(1, 1, -1, -1);
        }
        const int padding = qBound(0, values_.value("BorderWidth").toInt(), qMax(0, qMin(area.width(), area.height()) / 2));
        area.adjust(padding, padding, -padding, -padding);
        bevel(values_.value("BevelInner").toInt());
        const Qt::Alignment align[] = {Qt::AlignLeft, Qt::AlignRight, Qt::AlignHCenter};
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(area.adjusted(2, 0, -2, 0), align[qBound(0, values_.value("Alignment").toInt(), 2)] |
            Qt::AlignVCenter, displayString(values_.value("Caption")));
    }

private:
    const Values values_;
};

QRect geometryFor(const Values &v) {
    return {v.value("Left").toInt(), v.value("Top").toInt(),
            qBound(1, v.value("Width").toInt(), 16384), qBound(1, v.value("Height").toInt(), 16384)};
}

int hostIndex(const SchemeLayer &layer, const QString &hostName, const QString &root, const QString &pack) {
    for (int i = 0; i < layer.elements.size(); ++i) {
        const auto &e = layer.elements.at(i);
        if (!hostName.isEmpty() && e.name == hostName) return i;
        if (hostName.isEmpty() && (e.name == "MainForm" || e.name == "hcTplForm" ||
            e.name == "hcTplDialog" || e.name == "Form" || e.name == "Dialog")) return i;
        if (hostName.isEmpty()) {
            const auto cls = elementConfig(root, pack, e.name).editClass;
            if (cls == "Form" || cls == "Dialog") return i;
        }
    }
    return -1;
}

QIcon previewIcon(const QString &value) {
    return QIcon(QPixmap::fromImage(decodePropertyImage(value)));
}

QList<QIcon> previewIcons(const QString &value) {
    QList<QIcon> icons;
    if (const auto entries = decodeSchemeArray(value))
        for (const auto &entry : *entries) icons.append(previewIcon(entry.value));
    return icons;
}

QWidget *previewCppControl(const SchemeElement &element, const ElementConfig &config, const Values &v, QWidget *parent) {
    if (element.name == "VideoPlayer") {
        auto *preview = new QLabel(QStringLiteral("▶"), parent);
        preview->setAlignment(Qt::AlignCenter);
        preview->setStyleSheet(QStringLiteral("background: #000; color: #fff;"));
        return preview;
    }
    if (PackagePorts::designerWidgets.contains(element.name.toUtf8())) {
        auto properties = v;
        for (const auto &property : config.properties)
            if (property.type == data_str || property.type == data_list) {
                const auto name = QString::fromUtf8(property.name);
                properties[name] = displayString(v.value(name));
            }
        return HiasmDesigner::create(element.name, properties, parent, true);
    }
    const auto number = [&](const QString &name) { return v.value(name).toInt(); };
    const auto flag = [&](const QString &name) { return v.value(name) == "0"; };
    const auto &palette = parent->palette();
    const auto colorText = [&](const QString &name) {
        const auto value = v.value(name);
        const auto resolved = HiasmColors::resolve(value, palette);
        return resolved.isValid() ? resolved.name(resolved.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb) : value;
    };
    const auto color = [&](const QString &name, const QColor &fallback) {
        return qt_led_color(colorText(name), fallback);
    };
    const auto skinFields = [&](const QString &suffix) {
        return QStringList{colorText("ColorFrom" + suffix), colorText("ColorTo" + suffix),
            colorText("ColorText" + suffix), colorText("BorderColor" + suffix), colorText("ColorShadow" + suffix),
            v.value("GradientStyle" + suffix), v.value("BorderWidth" + suffix), v.value("ShadowOffset" + suffix)};
    };

    const auto &kind = element.name;
    const auto caption = displayString(v.value("Caption"));
    const bool vertical = number("Kind") == 1;
    if (kind == "ButtonRush" || kind == "PanelRush") {
        auto *button = new HiasmRushButton(caption, parent);
        button->roundWidth = number("RoundWidth");
        button->roundHeight = number("RoundHeight");
        button->spacing = number("Spacing");
        button->opacity = number("AlphaBlendValue");
        button->dots = number("DotsCount");
        button->verticalDots = number("DotsOrient") == 1;
        button->glyphAlpha = flag("Alpha");
        button->singleGlyph = flag("OnlyGlyphDef");
        button->glyphX = number("GlyphHAlign");
        button->glyphY = number("GlyphVAlign");
        button->textX = number("HAlign");
        button->textY = number("VAlign");
        button->setSkin(0, skinFields({}));
        button->setSkin(3, skinFields("Dis"));
        if (kind == "PanelRush") {
            button->useHoverAndPressSkins = false;
            if (button->textX != 0) button->textX = 3 - button->textX;
        } else {
            button->setSkin(1, skinFields("Over"));
            button->setSkin(2, skinFields("Down"));
        }
        if (const auto entries = decodeSchemeArray(v.value("Glyphs")))
            for (const auto &entry : *entries) button->glyphs.append(decodePropertyImage(entry.value));
        return button;
    }
    if (kind == "CheckBoxRush" || kind == "RadioButtonRush") {
        const auto configureChoice = [&](auto *choice, bool checked) {
            choice->setChecked(checked);
            choice->transparent = flag("Transparent");
            choice->checkMetric = number("CheckMetric");
            choice->checkColor = color("ColorCheck", Qt::blue);
            choice->textX = 0;
            choice->setSkin(0, skinFields({}));
            choice->setSkin(1, skinFields("Over"));
            choice->setSkin(2, skinFields("Down"));
            choice->setSkin(3, skinFields("Dis"));
            return choice;
        };
        if (kind == "CheckBoxRush") return configureChoice(new HiasmRushCheckBox(caption, parent), flag("Checked"));
        return configureChoice(new HiasmRushRadio(caption, parent), flag("Selected"));
    }
    if (kind == "ProgressBarRush") {
        auto *bar = new HiasmRushProgress(parent);
        bar->maximum = qMax(0, number("Max"));
        bar->vertical = vertical;
        bar->frame = flag("Frame");
        bar->transparent = flag("Transparent");
        bar->drawProgress = flag("DrawProgress");
        bar->roundWidth = number("RoundWidth");
        bar->roundHeight = number("RoundHeight");
        bar->caption = caption;
        bar->background = color("Color", palette.color(QPalette::Window));
        const auto skin = [&](const QString &suffix, const QColor &end, const QColor &shadow) {
            return HiasmRushSkin{color("ColorFrom" + suffix, Qt::white), color("ColorTo" + suffix, end),
                color("ColorText" + suffix, Qt::black), color("BorderColor" + suffix, Qt::gray),
                color("ColorShadow" + suffix, shadow), number("GradientStyle" + suffix),
                number("BorderWidth" + suffix), number("ShadowOffset" + suffix)};
        };
        bar->normal = skin({}, Qt::blue, Qt::white);
        bar->disabled = skin("Dis", Qt::gray, Qt::gray);
        return bar;
    }
    if (kind == "TrackBarRush") {
        auto *track = new HiasmRushSlider(vertical ? Qt::Vertical : Qt::Horizontal, parent);
        track->setRange(number("Min"), number("Max"));
        track->setValue(number("Position"));
        track->setTickInterval(qMax(1, number("Frequency")));
        const QSlider::TickPosition ticks[]{QSlider::TicksBelow, QSlider::TicksAbove, QSlider::TicksBothSides};
        track->setTickPosition(ticks[qBound(0, number("TickMarks"), 2)]);
        for (const auto *name : {"SlideColorFrom", "SlideColorTo", "ActSlideColorFrom", "ActSlideColorTo",
                "ThumbColorFrom", "ThumbColorTo", "TickColor", "BorderColor", "SlideColorFromDis", "SlideColorToDis",
                "ThumbColorFromDis", "ThumbColorToDis", "TickColorDis", "BorderColorDis",
                "ThumbColorFromOver", "ThumbColorToOver", "ThumbColorFromDown", "ThumbColorToDown"})
            track->colors.append(colorText(QString::fromLatin1(name)));
        track->activeSlide = std::any_of(config.properties.cbegin(), config.properties.cend(), [&](const auto &property) {
            if (property.name != "ActSlideColorFrom" && property.name != "ActSlideColorTo") return false;
            const auto name = QString::fromUtf8(property.name);
            const auto value = element.value(name);
            return (!value.isEmpty() && value != QString::fromUtf8(property.initial)) ||
                   !element.value(name + QString::fromLatin1(HiasmColors::darkSuffix)).isEmpty();
        });
        track->slideGradient = number("SlideGradientStyle");
        track->thumbGradient = number("ThumbGradientStyle");
        track->hoverGradient = number("ThumbGradientStyleOver");
        track->pressGradient = number("ThumbGradientStyleDown");
        track->disabledSlideGradient = number("SlideGradientStyleDis");
        track->disabledThumbGradient = number("ThumbGradientStyleDis");
        track->border = number("BorderWidth");
        track->hoverBorder = number("BorderWidthOver");
        track->pressBorder = number("BorderWidthDown");
        track->disabledBorder = number("BorderWidthDis");
        track->tickWidth = number("TickBorderWidth");
        track->slideRound = number("SlideRoundWidth");
        track->thumbRound = number("ThumbRoundWidth");
        track->thumbLength = number("ThumbLength");
        track->thumbWidth = number("ThumbWidth");
        track->applyTheme();
        return track;
    }
    if (kind == "LedLadder") {
        auto *ladder = new HiasmLedLadder(parent);
        ladder->vertical = vertical;
        ladder->gradient = flag("Gradient");
        ladder->count = number("Count");
        ladder->spacing = number("Spacing");
        ladder->maximum = number("Max");
        ladder->minMid = number("MinMid");
        ladder->midMax = number("MidMax");
        ladder->background = color("FonColor", ladder->background);
        const QString suffixes[]{"Min", "Mid", "Max"};
        for (int i = 0; i < 3; ++i) {
            ladder->active[i] = color("SegColor" + suffixes[i], ladder->active[i]);
            ladder->inactive[i] = color("NoSegColor" + suffixes[i], ladder->inactive[i]);
        }
        return ladder;
    }
    if (kind == "LedNumber") {
        auto *display = new HiasmLedNumber(parent);
        display->text = displayString(v.value("Text"));
        display->alignment = number("Alignment");
        display->showLines = flag("ShowLines");
        display->colorHover = flag("ColorHover");
        display->background = color("FonColor", display->background);
        display->foreground = color("SegColor", display->foreground);
        display->inactive = color("NoSegColor", display->inactive);
        display->hoverBackground = color("FonHover", display->hoverBackground);
        display->hoverForeground = color("SegHover", display->hoverForeground);
        display->hoverInactive = color("NoSegHover", display->hoverInactive);
        return display;
    }
    if (kind == "GProgressBar") {
        auto *bar = new HiasmGradientProgress(parent);
        bar->setMaximum(number("Max"));
        bar->vertical = vertical;
        bar->invertGradient = flag("InvKindGrad");
        auto background = bar->palette();
        background.setColor(QPalette::Window, color("Color", background.color(QPalette::Window)));
        bar->setPalette(background);
        bar->light = color("LightProgress", Qt::cyan);
        bar->dark = color("DarkProgress", Qt::blue);
        return bar;
    }
    return nullptr;
}

QWidget *previewControl(const QString &kind, const Values &v, QWidget *parent) {
    const auto caption = displayString(v.value("Caption"));
    if (kind == "Image" || kind == "AlphaImage" || kind == "ImgBtn") {
        class ImagePreview final : public QWidget {
        public:
            ImagePreview(QImage bitmap, int mode, bool smooth, qreal opacity, QWidget *parent)
                : QWidget(parent), bitmap_(std::move(bitmap)), mode_(mode), smooth_(smooth), opacity_(opacity) {}

        protected:
            void paintEvent(QPaintEvent *) override {
                if (bitmap_.isNull()) return;
                QPainter painter(this);
                painter.setOpacity(opacity_);
                painter.setRenderHint(QPainter::SmoothPixmapTransform, smooth_);
                if (mode_ == 3) {
                    painter.drawTiledPixmap(rect(), QPixmap::fromImage(bitmap_));
                    return;
                }
                auto target = bitmap_.size();
                if (mode_ == 1) target = size();
                if (mode_ == 2) target.scale(size(), Qt::KeepAspectRatio);
                if (mode_ == 5) target.scale(size(), Qt::KeepAspectRatioByExpanding);
                QRect area(QPoint(), target);
                if (mode_ != 4) area.moveCenter(rect().center());
                painter.drawImage(area, bitmap_);
            }

        private:
            const QImage bitmap_;
            const int mode_;
            const bool smooth_;
            const qreal opacity_;
        };
        const bool button = kind == "ImgBtn";
        const bool useOpacity = kind == "AlphaImage" || (button && v.value("Alpha", "1") == "0");
        const auto picture = v.value(button ? "Normal" : "Picture");
        auto bitmap = decodePropertyImage(picture);
        if ((kind == "AlphaImage" && v.value("AlphaMode", "0") != "0") || (button && !useOpacity))
            bitmap = bitmap.convertToFormat(QImage::Format_RGB32);
        const qreal opacity = useOpacity ? qBound(0, v.value("AlphaBlendValue", "255").toInt(), 255) / 255.0 : 1.0;
        return new ImagePreview(std::move(bitmap), button ? 4 : v.value("ViewStyle", "2").toInt(),
                                v.value("HalfTone", "0") == "0", opacity, parent);
    }
    if (kind == "LED") {
        class LedPreview final : public QWidget {
        public:
            LedPreview(const Values &values, QWidget *parent) : QWidget(parent), values_(values) {}

        protected:
            void paintEvent(QPaintEvent *) override {
                QPainter painter(this);
                painter.setRenderHint(QPainter::Antialiasing);
                const QRectF area = QRectF(rect()).adjusted(1, 1, -1, -1);
                const bool lit = values_.value("Value", "1") == "0";
                const auto color = readColor(lit ? "ColorOn" : "ColorOff", lit ? QColor(Qt::red) : QColor(128, 0, 0));
                painter.setBrush(color);
                painter.setPen(color.darker());
                if (values_.value("Shape").toInt() == 0) painter.drawEllipse(area);
                else painter.drawRect(area);
                if (values_.value("Blick", "0") == "0") {
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(readColor("ColorBlick", Qt::white));
                    painter.setOpacity(0.65);
                    painter.drawEllipse(QRectF(area.left() + area.width() * 0.23, area.top() + area.height() * 0.20,
                                               area.width() * 0.28, area.height() * 0.17));
                }
            }

        private:
            QColor readColor(const char *key, const QColor &fallback) const {
                auto value = values_.value(QString::fromLatin1(key));
                if (value.startsWith("cl", Qt::CaseInsensitive)) value.remove(0, 2);
                const auto named = QColor::fromString(value.toLower());
                if (named.isValid()) return named;
                bool ok = false;
                const auto rgb = value.toUInt(&ok);
                return ok ? QColor(rgb & 255, (rgb >> 8) & 255, (rgb >> 16) & 255) : fallback;
            }

            const Values values_;
        };
        return new LedPreview(v, parent);
    }
    if (kind == "Button" || kind == "BitBtn") {
        auto *button = new QPushButton(caption, parent);
        if (kind == "BitBtn") {
            button->setIcon(previewIcon(v.value("Bitmap")));
            const bool flat = v.value("Flat", "0") == "0";
            button->setFlat(flat);
            if (flat && v.value("Frame") == "0") {
                if (const auto frame = HiasmColors::resolve(v.value("FrameColor"), button->palette()); frame.isValid())
                    button->setStyleSheet(QStringLiteral("QPushButton { border: 1px solid %1; }").arg(frame.name()));
            }
        }
        return button;
    }
    if (kind == "CheckBox") {
        auto *check = new QCheckBox(caption, parent);
        check->setChecked(v.value("Checked").toInt() == 0);
        return check;
    }
    if (kind == "Edit") return new QLineEdit(displayString(v.value("Text")), parent);
    if (kind == "RadioButton") {
        auto *radio = new QRadioButton(caption, parent);
        radio->setChecked(v.value("Selected", "1").toInt() == 0);
        return radio;
    }
    if (kind == "DatePicker") {
        auto *picker = new QDateTimeEdit(QDateTime::currentDateTime(), parent);
        const bool time = v.value("Time", "1") == "0";
        picker->setDisplayFormat(time ? picker->locale().timeFormat(QLocale::ShortFormat) :
            picker->locale().dateFormat(v.value("DateFormat") == "1" ? QLocale::LongFormat : QLocale::ShortFormat));
        picker->setCalendarPopup(!time && v.value("DateMode").toInt() == 0);
        return picker;
    }
    if (kind == "FontBox") {
        auto *fonts = new QComboBox(parent);
        fonts->addItem(QStringLiteral("???"));
        auto families = QFontDatabase::families();
        families.sort(Qt::CaseInsensitive);
        fonts->addItems(families);
        fonts->setCurrentIndex(qMax(0, fonts->findText(displayString(v.value("SelFont")), Qt::MatchFixedString)));
        return fonts;
    }
    if (kind == "ColorBox") {
        auto *box = new QComboBox(parent);
        const auto size = qBound(1, v.value("ColorSize", "14").toInt(), 255);
        box->setIconSize(QSize(size * 2, size));
        const auto color = HiasmColors::resolve(v.value("DefColor"), parent->palette());
        QPixmap swatch(box->iconSize());
        swatch.fill(color.isValid() ? color : QColor(Qt::black));
        box->addItem(QIcon(swatch), QString());
        return box;
    }
    if (kind == "DriveBox") {
        auto *box = new QComboBox(parent);
        QStringList roots;
#ifdef Q_OS_WIN
        for (const auto &drive : QDir::drives()) roots.append(drive.absoluteFilePath());
#else
        for (const auto &volume : QStorageInfo::mountedVolumes()) roots.append(volume.rootPath());
#endif
        roots.removeDuplicates();
        roots.sort();
        for (const auto &root : roots) {
            auto label = QDir::toNativeSeparators(root);
#ifdef Q_OS_WIN
            if (root.size() >= 2 && root[1] == u':')
                label = v.value("UpperCharInBox", "1") == "0" ? root.left(2).toUpper() : root.left(2).toLower();
#endif
            box->addItem(label, root);
        }
        if (v.value("AutoSetDisk", "1") == "0") {
            auto disk = QDir::fromNativeSeparators(displayString(v.value("Disk")));
#ifdef Q_OS_WIN
            if (disk.size() == 1) disk += QStringLiteral(":/");
            else if (disk.endsWith(u':')) disk += u'/';
#endif
            for (int index = 0; index < box->count(); ++index) {
                if (disk.compare(box->itemData(index).toString(), Qt::CaseInsensitive) != 0) continue;
                box->setCurrentIndex(index);
                break;
            }
        }
        return box;
    }
    if (kind == "ComboBox") {
        auto *combo = new QComboBox(parent);
        combo->addItems(displayString(v.value("Strings")).split(u'\n', Qt::SkipEmptyParts));
        if (v.value("Sort", "1") == "0") combo->model()->sort(0);
        combo->setEditable(v.value("ReadOnly", "1") != "0");
        const auto initial = displayString(v.value("Text"));
        if (combo->isEditable() && !initial.isEmpty()) combo->setEditText(initial);
        else if (!initial.isEmpty()) combo->setCurrentText(initial);
        return combo;
    }
    if (kind == "StringTable" || kind == "StringTableMT" || kind == "DataGrid") {
        auto *table = new QTableWidget(parent);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setMinimumSectionSize(0);
        table->setShowGrid(v.value("Grid", "1") == "0");
        const bool extended = kind == "StringTableMT";
        if (extended && v.value("Style") == "4") table->horizontalHeader()->hide();
        const auto definitions = displayString(v.value("Columns")).split(u'\n', Qt::SkipEmptyParts);
        for (auto definition : definitions) {
            const auto fields = definition.split(u'=');
            const int defaultWidth = extended ? qMax(0, v.value("ColumnWidth", "80").toInt()) : 80;
            const int width = fields.size() > 1 ? qMax(0, fields.at(1).toInt()) : defaultWidth;
            const int column = table->columnCount();
            table->insertColumn(column);
            table->setHorizontalHeaderItem(column, new QTableWidgetItem(fields.first()));
            table->setColumnWidth(column, width);
        }
        return table;
    }
    if (kind == "ListBox") {
        auto *list = new QListWidget(parent);
        list->addItems(displayString(v.value("Strings")).split(u'\n', Qt::SkipEmptyParts));
        return list;
    }
    if (kind == "TreeView" || kind == "TreeViewEx") {
        auto *tree = new QTreeWidget(parent);
        tree->setHeaderHidden(true);
        tree->setRootIsDecorated(v.value("LinesRoot", "0") == "0");
        const auto icons = previewIcons(v.value("Icons"));
        const auto states = previewIcons(v.value("IconsState"));
        const bool checks = kind == "TreeViewEx" && v.value("CheckBoxes", "1") == "0";
        auto *node = tree->invisibleRootItem();
        QTreeWidgetItem *last = nullptr;
        int index = 0;
        const auto lines = displayString(v.value("Strings")).split(u'\n', Qt::SkipEmptyParts);
        for (auto line : lines) {
            if (line == "(") { if (last && last != node) { node = last; last = nullptr; } continue; }
            if (line == ")") { if (node != tree->invisibleRootItem()) { last = node; node = node->parent() ? node->parent() : tree->invisibleRootItem(); } continue; }
            int icon = index++, state = 0;
            if (v.value("IconByIndex", "1") == "0" && line.startsWith(u'<')) {
                const auto end = line.indexOf(u'>');
                if (end > 0) {
                    const auto fields = line.mid(1, end - 1).split(u',');
                    icon = fields.value(0).toInt();
                    state = fields.value(2).toInt();
                    line.remove(0, end + 1);
                }
            }
            last = new QTreeWidgetItem(node, {line});
            last->setIcon(0, icons.value(icon).isNull() && state > 0 && !checks ? states.value(state - 1) : icons.value(icon));
            if (checks) last->setCheckState(0, state > 1 ? Qt::Checked : Qt::Unchecked);
        }
        tree->expandAll();
        return tree;
    }
    if (kind == "Progress" || kind == "ProgressBar") {
        auto *bar = new QProgressBar(parent);
        bar->setOrientation(v.value("Kind").toInt() == 1 ? Qt::Vertical : Qt::Horizontal);
        if (kind == "ProgressBar") bar->setTextVisible(false);
        bar->setMaximum(v.value("Max", "100").toInt());
        bar->setValue(v.value("Position").toInt());
        return bar;
    }
    if (kind == "ScrollBar" || kind == "TrackBar") {
        const auto orientation = v.value("Kind").toInt() == 1 ? Qt::Vertical : Qt::Horizontal;
        QAbstractSlider *slider = kind == "ScrollBar" ? static_cast<QAbstractSlider *>(new QScrollBar(orientation, parent))
                                                     : static_cast<QAbstractSlider *>(new QSlider(orientation, parent));
        slider->setRange(v.value("Min", "0").toInt(), v.value("Max", "100").toInt());
        slider->setValue(v.value("Position").toInt());
        if (auto *track = qobject_cast<QSlider *>(slider)) {
            const QSlider::TickPosition positions[] = {QSlider::TicksBelow, QSlider::TicksAbove, QSlider::TicksBothSides};
            track->setTickPosition(positions[qBound(0, v.value("TickMarks").toInt(), 2)]);
            track->setTickInterval(qMax(0, v.value("TickCount", v.value("Frequency")).toInt()));
        }
        return slider;
    }
    if (kind == "UpDown") {
        auto *spin = new QSpinBox(parent);
        spin->setRange(v.value("Min", "0").toInt(), v.value("Max", "10").toInt());
        spin->setSingleStep(qMax(1, v.value("Step", "1").toInt()));
        spin->setValue(v.value("Position").toInt());
        return spin;
    }
    if (PackagePorts::pageContainer(kind.toUtf8())) {
        QStringList pages;
        decodeSchemeLines(v.value("Childrens"), pages);
        const auto selected = pages.indexOf(displayString(v.value("Selected")));
        if (kind == "ToolBox") {
            auto *box = new QToolBox(parent);
            for (const auto &title : pages) box->addItem(new QWidget, title);
            if (selected >= 0) box->setCurrentIndex(selected);
            return box;
        }
        if (kind == "StackedWidget") {
            auto *stack = new QStackedWidget(parent);
            for (qsizetype i = 0; i < pages.size(); ++i) stack->addWidget(new QWidget);
            if (selected >= 0) stack->setCurrentIndex(selected);
            return stack;
        }
        auto *tabs = new QTabWidget(parent);
        tabs->setDocumentMode(v.value("Buttons", "1") == "0");
        for (const auto &title : pages) tabs->addTab(new QWidget, title);
        if (selected >= 0) tabs->setCurrentIndex(selected);
        return tabs;
    }
    if (kind == "Tab") {
        auto *tabs = new QTabWidget(parent);
        const bool vertical = v.value("Vertical", "1") == "0";
        const bool bottom = v.value("Bottom", "1") == "0";
        tabs->setTabPosition(vertical ? (bottom ? QTabWidget::East : QTabWidget::West)
                                     : (bottom ? QTabWidget::South : QTabWidget::North));
        tabs->setDocumentMode(v.value("Border", "1") != "0");
        const auto icons = previewIcons(v.value("Bitmaps"));
        const auto titles = displayString(v.value("Tabs"));
        if (!titles.isEmpty()) {
            static const QRegularExpression iconPrefix(QStringLiteral("^<([0-9]+)>"));
            for (auto title : titles.split(u'\n')) {
                int icon = tabs->count();
                if (v.value("IconByIndex", "1") == "0") {
                    const auto match = iconPrefix.match(title);
                    icon = match.hasMatch() ? match.captured(1).toInt() : -1;
                    if (match.hasMatch()) title.remove(0, match.capturedLength());
                }
                tabs->addTab(new QWidget, icons.value(icon), title);
            }
        }
        return tabs;
    }
    if (kind == "Label") {
        auto *label = new QLabel(caption, parent);
        label->setTextFormat(Qt::PlainText);
        const Qt::Alignment align[] = {Qt::AlignLeft, Qt::AlignRight, Qt::AlignHCenter};
        label->setAlignment(align[qBound(0, v.value("Alignment").toInt(), 2)] | Qt::AlignVCenter);
        return label;
    }
    if (kind == "Memo" || kind == "RichEdit") {
        const int bars = v.value("ScrollBars").toInt();
        QAbstractScrollArea *memo;
        const auto content = displayString(v.value("Strings"));
        if (kind == "RichEdit") {
            auto *rich = new QTextEdit(parent);
            rich->setPlainText(content);
            rich->setReadOnly(v.value("ReadOnly", "1") == "0");
            rich->setLineWrapMode(v.value("WordWrap", "1") == "0" ? QTextEdit::WidgetWidth : QTextEdit::NoWrap);
            memo = rich;
        } else {
            auto *plain = new QPlainTextEdit(content, parent);
            plain->setReadOnly(v.value("ReadOnly", "1") == "0");
            plain->setLineWrapMode(v.value("WordWrap", "1") == "0" ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
            memo = plain;
        }
        memo->setFrameShape(v.value("Ctl3D", "0") == "0" ? QFrame::NoFrame : QFrame::StyledPanel);
        memo->setHorizontalScrollBarPolicy(bars & 1 ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        memo->setVerticalScrollBarPolicy(bars & 2 ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        return memo;
    }
    if (kind == "ToolBar") {
        auto *bar = new QToolBar(parent);
        bar->setIconSize(QSize(16,16));
        bar->setToolButtonStyle(v.value("Caption").toInt() ? Qt::ToolButtonTextUnderIcon : Qt::ToolButtonTextBesideIcon);
        QActionGroup *exclusive = nullptr;
        if (const auto entries = decodeSchemeArray(v.value("Buttons"))) for (const auto &entry : *entries) {
            auto label = entry.name.section(u'=', 0, 0);
            if (label == "-") { bar->addSeparator(); exclusive = nullptr; continue; }
            const bool dropdown = label.startsWith(u'^');
            if (dropdown) label.remove(0, 1);
            const bool checked = label.startsWith(u'+');
            const bool checkable = checked || label.startsWith(u'-');
            if (checkable) label.remove(0, 1);
            const bool grouped = checkable && label.startsWith(u'!');
            if (grouped) label.remove(0, 1);
            auto *action = bar->addAction(previewIcon(entry.value), label);
            if (grouped) {
                if (!exclusive) exclusive = new QActionGroup(bar);
                exclusive->addAction(action);
            } else exclusive = nullptr;
            action->setCheckable(checkable);
            action->setChecked(checked);
            if (auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(action))) {
                button->setAutoRaise(v.value("Flat", "0") == "0");
                if (dropdown) {
                    button->setMenu(new QMenu(button));
                    button->setPopupMode(QToolButton::MenuButtonPopup);
                }
            }
        }
        return bar;
    }
    if (kind == "VisualShape") {
        auto *shape = new HiasmVisualShape(parent);
        const auto resolve = [&](const char *name, const QColor &fallback) {
            const auto color = HiasmColors::resolve(v.value(QString::fromLatin1(name)), parent->palette());
            return color.isValid() ? color : fallback;
        };
        shape->transparent = v.value("Transparent", "1") == "0";
        shape->background = resolve("Color", parent->palette().color(QPalette::Button));
        shape->setProperty("shapeFill", resolve("Color2", Qt::white));
        shape->setProperty("shapePen", resolve("PColor", Qt::black));
        shape->setProperty("shapeType", v.value("ShapeType", "7").toInt());
        shape->setProperty("shapePenWidth", v.value("PWidth", "1").toInt());
        shape->setProperty("shapePenStyle", v.value("PStyle").toInt());
        return shape;
    }
    if (kind == "Splitter") {
        auto *splitter = new QFrame(parent);
        splitter->setAutoFillBackground(true);
        if (v.value("Beveled", "1") == "0") splitter->setFrameStyle(QFrame::Panel | QFrame::Sunken);
        return splitter;
    }
    if (kind == "ScrollBox") {
        auto *scroll = new QScrollArea(parent);
        const auto border = v.value("BorderStyle").toInt();
        scroll->setFrameStyle(border == 0 ? QFrame::NoFrame : QFrame::Panel | (border == 1 ? QFrame::Sunken : QFrame::Raised));
        auto *content = new QWidget;
        content->setAutoFillBackground(true);
        scroll->setWidget(content);
        scroll->setWidgetResizable(true);
        return scroll;
    }
    if (kind == "CtrlPalette") {
        auto *palette = new QFrame(parent);
        palette->setFrameShape(QFrame::Box);
        auto *layout = new QVBoxLayout(palette);
        layout->setContentsMargins(1, 1, 1, 1);
        layout->setSpacing(0);
        const bool expanded = v.value("DefDropDown", "0") == "0";
        auto *title = new QToolButton(palette);
        title->setText(caption);
        title->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        title->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        title->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        layout->addWidget(title);
        auto *items = new QListWidget(palette);
        items->setFrameStyle(QFrame::NoFrame);
        items->addItems(displayString(v.value("Strings")).split(u'\n', Qt::SkipEmptyParts));
        layout->addWidget(items, 1);
        items->setVisible(expanded);
        return palette;
    }
    if (kind == "Panel") return new PanelPreview(v, parent);
    if (kind == "GroupBox") {
        auto *group = new QGroupBox(caption, parent);
        group->setFlat(v.value("Flat", "1") == "0");
        return group;
    }
    // Configs for toolkit-specific controls still describe their geometry.
    if (!kind.isEmpty() && v.contains("Width") && v.contains("Height")) {
        auto *placeholder = new QLabel(caption.isEmpty() ? kind : caption, parent);
        placeholder->setTextFormat(Qt::PlainText);
        placeholder->setFrameStyle(QFrame::StyledPanel);
        placeholder->setAlignment(Qt::AlignCenter);
        placeholder->setToolTip(kind);
        return placeholder;
    }
    return nullptr;
}

#ifdef Q_OS_WIN
class EmbeddedFormFrame final : public QWidget {
public:
    explicit EmbeddedFormFrame(FormCanvas *parent) : QWidget(parent), canvas_(parent) {
        setAttribute(Qt::WA_NativeWindow);
        setMouseTracking(true);
    }

    ~EmbeddedFormFrame() override {
        if (icon_) DestroyIcon(icon_);
    }

    QMargins applyStyle(Qt::WindowFlags flags, int border, bool resizable, const QString &caption, const QIcon &icon) {
        const auto window = reinterpret_cast<HWND>(winId());
        const auto oldStyle = GetWindowLongPtrW(window, GWL_STYLE);
        const auto oldExtended = GetWindowLongPtrW(window, GWL_EXSTYLE);
        LONG_PTR style = oldStyle & ~LONG_PTR(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
        LONG_PTR extended = oldExtended & ~LONG_PTR(WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW | WS_EX_WINDOWEDGE);
        if (flags.testFlag(Qt::WindowTitleHint)) style |= WS_CAPTION;
        if (flags.testFlag(Qt::WindowSystemMenuHint)) style |= WS_SYSMENU;
        if (flags.testFlag(Qt::WindowMinimizeButtonHint)) style |= WS_MINIMIZEBOX;
        if (flags.testFlag(Qt::WindowMaximizeButtonHint)) style |= WS_MAXIMIZEBOX;
        if (resizable) style |= WS_THICKFRAME;
        if (border == 3) extended |= WS_EX_WINDOWEDGE;
        if (border == 4 || border == 5 || border == 7) extended |= WS_EX_TOOLWINDOW;
        if (border == 6 || border == 8) extended |= WS_EX_DLGMODALFRAME;
        if (border == 8 || border == 9) extended |= WS_EX_CLIENTEDGE;
        if (style != oldStyle || extended != oldExtended) {
            SetWindowLongPtrW(window, GWL_STYLE, style);
            SetWindowLongPtrW(window, GWL_EXSTYLE, extended);
            SetWindowPos(window, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        setWindowTitle(caption);
        SetWindowTextW(window, reinterpret_cast<LPCWSTR>(caption.utf16()));
        if (icon.cacheKey() != iconKey_) {
            const auto nextIcon = icon.pixmap(QSize(16, 16), devicePixelRatioF()).toImage().toHICON();
            SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(nextIcon));
            if (icon_) DestroyIcon(icon_);
            icon_ = nextIcon;
            iconKey_ = icon.cacheKey();
        }
        RECT bounds{};
        AdjustWindowRectExForDpi(&bounds, style, FALSE, extended, GetDpiForWindow(window));
        frameMargins_ = QMargins(-bounds.left, -bounds.top, bounds.right, bounds.bottom);
        const auto scale = devicePixelRatioF();
        return {qRound(frameMargins_.left() / scale), qRound(frameMargins_.top() / scale),
                qRound(frameMargins_.right() / scale), qRound(frameMargins_.bottom() / scale)};
    }

    void setClientSize(const QSize &size) {
        clientSize_ = size;
        const auto bounds = nativeBounds();
        SetWindowPos(reinterpret_cast<HWND>(winId()), nullptr, bounds.x(), bounds.y(), bounds.width(), bounds.height(),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void setResizeEnabled(bool enabled) { resizeEnabled_ = enabled; }

protected:
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override {
        if (type == "windows_generic_MSG") {
            const auto *event = static_cast<MSG *>(message);
            if (event->message == WM_WINDOWPOSCHANGING && clientSize_.isValid()) {
                // Qt may replay the child widget's initial geometry when the tab becomes visible.
                const auto bounds = nativeBounds();
                auto *position = reinterpret_cast<WINDOWPOS *>(event->lParam);
                if (!(position->flags & SWP_NOMOVE)) {
                    position->x = bounds.x();
                    position->y = bounds.y();
                }
                if (!(position->flags & SWP_NOSIZE)) {
                    position->cx = bounds.width();
                    position->cy = bounds.height();
                }
            }
            if (event->message == WM_NCHITTEST) {
                const auto hit = DefWindowProcW(event->hwnd, event->message, event->wParam, event->lParam);
                const bool sizing = hit >= HTLEFT && hit <= HTBOTTOMRIGHT;
                const bool anchored = hit == HTRIGHT || hit == HTBOTTOM || hit == HTBOTTOMRIGHT;
                if (sizing && (!resizeEnabled_ || !anchored)) {
                    *result = HTBORDER;
                    return true;
                }
            }
            if (event->message == WM_NCLBUTTONDOWN) {
                Qt::Edges edges;
                if (event->wParam == HTRIGHT || event->wParam == HTBOTTOMRIGHT) edges |= Qt::RightEdge;
                if (event->wParam == HTBOTTOM || event->wParam == HTBOTTOMRIGHT) edges |= Qt::BottomEdge;
                if (edges) {
                    POINT point{SHORT(LOWORD(event->lParam)), SHORT(HIWORD(event->lParam))};
                    ScreenToClient(reinterpret_cast<HWND>(canvas_->winId()), &point);
                    const auto scale = canvas_->devicePixelRatioF();
                    canvas_->beginEmbeddedResize(edges, canvas_->mapToGlobal(QPoint(qRound(point.x / scale), qRound(point.y / scale))));
                    *result = 0;
                    return true;
                }
            }
            if ((event->message == WM_NCLBUTTONDOWN || event->message == WM_NCLBUTTONDBLCLK) && event->wParam == HTCAPTION) {
                canvas_->elementSelected(canvas_->hostElement());
                *result = 0;
                return true;
            }
            if (event->message == WM_SYSCOMMAND) {
                const auto command = event->wParam & 0xFFF0;
                if (command == SC_CLOSE || command == SC_MINIMIZE) {
                    QTimer::singleShot(0, canvas_, &FormCanvas::closeRequested);
                    *result = 0;
                    return true;
                }
                if (command == SC_MOVE || command == SC_SIZE || command == SC_MAXIMIZE) {
                    *result = 0;
                    return true;
                }
            }
        }
        return QWidget::nativeEvent(type, message, result);
    }

private:
    QRect nativeBounds() const {
        const auto scale = devicePixelRatioF();
        const int offset = qRound(10 * scale);
        const int width = qRound(clientSize_.width() * scale) + frameMargins_.left() + frameMargins_.right();
        const int height = qRound(clientSize_.height() * scale) + frameMargins_.top() + frameMargins_.bottom();
        return {offset, offset, width, height};
    }

    FormCanvas *canvas_;
    HICON icon_ = nullptr;
    qint64 iconKey_ = 0;
    QMargins frameMargins_;
    QSize clientSize_;
    bool resizeEnabled_ = true;
};
#endif

class FloatingFormWindow final : public QWidget {
public:
    explicit FloatingFormWindow(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint) {}
    std::function<void(bool)> nativeSizingChanged;

protected:
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override {
#ifdef Q_OS_WIN
        if (type == "windows_generic_MSG") {
            const auto code = static_cast<const MSG *>(message)->message;
            if (nativeSizingChanged && (code == WM_ENTERSIZEMOVE || code == WM_EXITSIZEMOVE))
                nativeSizingChanged(code == WM_ENTERSIZEMOVE);
        }
#endif
        return QWidget::nativeEvent(type, message, result);
    }
};

class SelectionHandles final : public QWidget {
public:
    using QWidget::QWidget;
    struct Handle { QPoint center; Qt::Edges edges; };

    void updateHandles(const QRect &selection, Qt::Edges allowed) {
        box_ = selection;
        handles_.clear();
        const auto bounds = rect().adjusted(2, 2, -2, -2);
        if (bounds.isValid()) {
            for (const int x : {box_.left(), box_.center().x(), box_.right()}) {
                for (const int y : {box_.top(), box_.center().y(), box_.bottom()}) {
                    Qt::Edges edges;
                    if (x != box_.center().x()) edges |= x == box_.left() ? Qt::LeftEdge : Qt::RightEdge;
                    if (y != box_.center().y()) edges |= y == box_.top() ? Qt::TopEdge : Qt::BottomEdge;
                    if (!edges || (edges & allowed) != edges || !rect().contains(QPoint(x, y))) continue;
                    handles_.append({QPoint(qBound(bounds.left(), x, bounds.right()), qBound(bounds.top(), y, bounds.bottom())), edges});
                }
            }
        }
        update();
    }

    Qt::Edges edgesAt(const QPoint &point) const {
        Qt::Edges edges;
        int best = 51;
        for (const auto &handle : handles_) {
            const auto delta = handle.center - point;
            if (qAbs(delta.x()) > 5 || qAbs(delta.y()) > 5) continue;
            const int distance = QPoint::dotProduct(delta, delta);
            if (distance < best) {
                best = distance;
                edges = handle.edges;
            }
        }
        return edges;
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setPen(QPen(palette().color(QPalette::Highlight), 1, Qt::DashLine));
        p.drawRect(box_);
        p.setPen(palette().color(QPalette::WindowText));
        p.setBrush(palette().brush(QPalette::Window));
        for (const auto &handle : handles_) p.drawRect(QRect(handle.center - QPoint(2, 2), QSize(4, 4)));
    }

private:
    QRect box_;
    QList<Handle> handles_;
};

Qt::CursorShape resizeCursor(Qt::Edges edges) {
    const bool horizontal = edges & (Qt::LeftEdge | Qt::RightEdge);
    const bool vertical = edges & (Qt::TopEdge | Qt::BottomEdge);
    if (horizontal && vertical)
        return edges.testFlag(Qt::LeftEdge) == edges.testFlag(Qt::TopEdge) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
    return horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor;
}
}

void FormCanvas::rememberApplicationStyle() {
    applicationAppearance();
}

FormCanvas::FormCanvas(QWidget *parent) : QWidget(parent), frame_(new QWidget(this)), plainFrame_(frame_),
    surface_(new FormSurface(frame_)), selection_(new SelectionHandles(frame_)), moveHandle_(new FormMoveHandle(this)),
    floatingResizeTimer_(new QTimer(this)), previewStyle_(QStyleFactory::create(applicationAppearance().style)) {
    if (!previewStyle_) previewStyle_ = QStyleFactory::create(QStringLiteral("Fusion"));
    previewStyle_->setParent(this);
    frame_->setStyle(previewStyle_);
    surface_->setStyle(previewStyle_);
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    setMouseTracking(true);
    frame_->setBackgroundRole(QPalette::Window);
    frame_->setObjectName(QStringLiteral("formFrame"));
    surface_->setObjectName(QStringLiteral("formClient"));
    moveHandle_->setObjectName(QStringLiteral("formMoveHandle"));
    moveHandle_->setFixedSize(24, 24);
    moveHandle_->setCursor(Qt::SizeAllCursor);
    moveHandle_->setToolTip(tr("Move the form editor window"));
    moveHandle_->setAccessibleName(moveHandle_->toolTip());
    moveHandle_->setFocusPolicy(Qt::NoFocus);
    moveHandle_->installEventFilter(this);
    moveHandle_->hide();
    floatingResizeTimer_->setSingleShot(true);
    floatingResizeTimer_->setInterval(160);
    connect(floatingResizeTimer_, &QTimer::timeout, this, &FormCanvas::commitFloatingResize);
    surface_->setBackgroundRole(QPalette::Window);
    frame_->setAutoFillBackground(true);
    frame_->setAttribute(Qt::WA_TransparentForMouseEvents);
    surface_->setAutoFillBackground(true);
    surface_->setAttribute(Qt::WA_TransparentForMouseEvents);
    selection_->setAttribute(Qt::WA_TransparentForMouseEvents);
    setBackgroundRole(QPalette::Mid);
    setAutoFillBackground(true);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &position) {
        if (!windowPreviewAvailable_) return;
        QMenu menu(this);
        auto *previewAction = menu.addAction(tr("Preview in a native window"));
        auto *themes = menu.addMenu(tr("Preview theme"));
        const auto addTheme = [&](Qt::ColorScheme scheme, const QString &label) {
            auto *action = themes->addAction(label);
            action->setCheckable(true);
            action->setChecked(previewScheme_ == scheme);
            connect(action, &QAction::triggered, this, [this, scheme] { setPreviewColorScheme(scheme); });
        };
        addTheme(Qt::ColorScheme::Unknown, pack_ == "cpp" ? tr("Use form theme") : tr("Follow system"));
        addTheme(Qt::ColorScheme::Light, tr("Light"));
        addTheme(Qt::ColorScheme::Dark, tr("Dark"));
        if (menu.exec(mapToGlobal(position)) != previewAction) return;
        auto *preview = new QLabel(window(), previewFlags_);
        preview->setObjectName(QStringLiteral("nativeFormPreview"));
        preview->setAttribute(Qt::WA_DeleteOnClose);
        auto *close = new QShortcut(QKeySequence(Qt::Key_Escape), preview);
        connect(close, &QShortcut::activated, preview, &QWidget::close);
        preview->setWindowTitle(previewCaption_);
        preview->setWindowIcon(previewIcon_);
        preview->setPalette(frame_->palette());
        preview->setWindowOpacity(previewOpacity_);
        preview->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        preview->setPixmap(surface_->grab());
        if (previewResizable_) preview->resize(surface_->size());
        else preview->setFixedSize(surface_->size());
        preview->show();
    });
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (previewScheme_ == Qt::ColorScheme::Unknown) emit previewThemeChanged();
    });
}

QWidget *FormCanvas::createFloatingWindow(QWidget *owner) {
    auto *window = new FloatingFormWindow(owner);
    const QPointer<FormCanvas> canvas(this);
    window->nativeSizingChanged = [canvas, window](bool sizing) {
        if (!canvas || canvas->floatingWindow_ != window) return;
        canvas->nativeSizing_ = sizing;
        canvas->floatingResizeTimer_->stop();
        if (!sizing && canvas->floatingResizePending_)
            QTimer::singleShot(0, canvas, &FormCanvas::commitFloatingResize);
    };
    return window;
}

void FormCanvas::setFloatingWindow(QWidget *window) {
    cancelDrag();
    if (floatingWindow_) floatingWindow_->removeEventFilter(this);
    floatingWindow_ = window;
    floatingFlags_.reset();
    windowDragOffset_.reset();
    floatingResizeTimer_->stop();
    nativeSizing_ = floatingResizePending_ = false;
    if (floatingWindow_) {
        setMinimumSize(0, 0);
        setParent(floatingWindow_);
        setGeometry(floatingWindow_->rect());
        floatingWindow_->installEventFilter(this);
        show();
    }
    if (formIndex_ < 0) {
        updateWorkspaceSize();
        return;
    }
    configureFrame(controls_.front().requested.size());
    arrange();
    fitFloatingWindow();
    selectElement(selected_);
}

void FormCanvas::configureFrame(const QSize &requestedSize) {
    QMargins systemMargins;
    const bool hasSystemBorder = windowPreviewAvailable_ && !previewFlags_.testFlag(Qt::FramelessWindowHint);
    auto *nextFrame = plainFrame_;
#ifdef Q_OS_WIN
    if (!floatingWindow_ && hasSystemBorder && QGuiApplication::platformName() == "windows") {
        if (!nativeFrame_) {
            nativeFrame_ = new EmbeddedFormFrame(this);
            nativeFrame_->installEventFilter(this);
        }
        nextFrame = nativeFrame_;
    }
#endif
    if (nextFrame != frame_) {
        nextFrame->setStyle(frame_->style());
        nextFrame->setPalette(frame_->palette());
        frame_->hide();
        frame_->setObjectName({});
        frame_ = nextFrame;
        frame_->setObjectName(QStringLiteral("formFrame"));
        surface_->setParent(frame_);
        surface_->show();
        selection_->setParent(frame_);
        controls_.front().widget = frame_;
    }
    frame_->setWindowTitle(previewCaption_);
    frame_->setWindowIcon(previewIcon_);
    if (floatingWindow_) {
        const QScopedValueRollback guard(adjustingFloatingWindow_, true);
        const auto flags = windowPreviewAvailable_ ? previewFlags_ : Qt::Tool | Qt::FramelessWindowHint;
        std::optional<QPoint> framePosition;
        if (floatingFlags_ != flags) {
            const bool wasVisible = floatingWindow_->isVisible();
            if (wasVisible) framePosition = floatingWindow_->frameGeometry().topLeft();
            floatingFlags_ = flags;
            floatingWindow_->setWindowFlags(flags);
            if (auto *parent = floatingWindow_->parentWidget()) {
                auto *owner = parent->window();
                owner->winId();
                floatingWindow_->winId();
                floatingWindow_->windowHandle()->setTransientParent(owner->windowHandle());
            }
            if (wasVisible) floatingWindow_->show();
        }
        floatingWindow_->setWindowTitle(windowPreviewAvailable_ ? previewCaption_ : tr("Form editor"));
        floatingWindow_->setWindowIcon(previewIcon_);
        if (!previewResizable_ && floatingWindow_->isMaximized())
            floatingWindow_->setWindowState(floatingWindow_->windowState() & ~Qt::WindowMaximized);
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows") {
            // The legacy BoxEdge styles add a native sunken edge to the captionless frame.
            const auto handle = reinterpret_cast<HWND>(floatingWindow_->winId());
            const auto style = GetWindowLongPtrW(handle, GWL_EXSTYLE);
            const bool edge = windowPreviewAvailable_ && (previewBorderStyle_ == 8 || previewBorderStyle_ == 9);
            const auto updated = edge ? style | WS_EX_CLIENTEDGE : style & ~LONG_PTR(WS_EX_CLIENTEDGE);
            if (updated != style) {
                SetWindowLongPtrW(handle, GWL_EXSTYLE, updated);
                SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                             SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
#endif
        if (hasSystemBorder) {
            floatingWindow_->winId();
            systemMargins = floatingWindow_->windowHandle()->frameMargins();
        }
        if (framePosition && floatingWindow_->windowHandle()) floatingWindow_->windowHandle()->setFramePosition(*framePosition);
    }
#ifdef Q_OS_WIN
    else if (frame_ == nativeFrame_) {
        auto *embedded = static_cast<EmbeddedFormFrame *>(frame_);
        embedded->setResizeEnabled(!controls_.front().frozen);
        systemMargins = embedded->applyStyle(previewFlags_, previewBorderStyle_, previewResizable_, previewCaption_, previewIcon_);
    }
#endif
    else if (hasSystemBorder && !previewClientSize_) {
        QWindow probe;
        probe.setFlags(previewFlags_);
        probe.create();
        systemMargins = probe.frameMargins();
    }
    embeddedMargins_ = frame_ == nativeFrame_ ? systemMargins : QMargins{};
    const QSize total(systemMargins.left() + systemMargins.right(), systemMargins.top() + systemMargins.bottom());
    decoration_ = previewClientSize_ ? QSize(0, 0) : QSize(-total.width(), -total.height());
    if (frame_ != nativeFrame_) frame_->move(floatingWindow_ ? QPoint() : QPoint(10, 10));
    if (floatingWindow_ && floatingWindow_->isMaximized())
        frame_->resize(floatingFrameSize(floatingWindow_->size()));
    else setFrameSize(requestedSize);
    frame_->show();
}

void FormCanvas::setFrameSize(const QSize &requestedSize) {
    const auto size = (requestedSize + decoration_).expandedTo(QSize(1, 1));
#ifdef Q_OS_WIN
    if (frame_ == nativeFrame_) {
        embeddedClientSize_ = size;
        static_cast<EmbeddedFormFrame *>(frame_)->setClientSize(size);
        return;
    }
#endif
    frame_->resize(size);
}

void FormCanvas::updateWorkspaceSize() {
    const bool showHandle = floatingWindow_ && formIndex_ >= 0 && floatingHandleSpace() > 0;
    moveHandle_->setVisible(showHandle);
    if (floatingWindow_) {
        if (showHandle) {
            moveHandle_->move(frame_->geometry().right() + 11, frame_->y());
            moveHandle_->raise();
        }
        return;
    }
    if (formIndex_ < 0) {
        setMinimumSize(0, 0);
        return;
    }
    setMinimumSize(surface_->size() + QSize(20 + embeddedMargins_.left() + embeddedMargins_.right(),
                                          20 + embeddedMargins_.top() + embeddedMargins_.bottom()));
}

int FormCanvas::floatingHandleSpace() const {
    return previewHasCaption_ ? 0 : moveHandle_->width() + 20;
}

QSize FormCanvas::floatingFrameSize(const QSize &windowSize) const {
    return (windowSize - QSize(floatingHandleSpace(), 0)).expandedTo(QSize(1, 1));
}

void FormCanvas::fitFloatingWindow() {
    if (!floatingWindow_) return;
    const QScopedValueRollback guard(adjustingFloatingWindow_, true);
    if (!floatingWindow_->isMaximized()) {
        const int handleSpace = floatingHandleSpace();
        const int handleHeight = handleSpace ? moveHandle_->height() + 10 : 0;
        const auto size = (surface_->size() + QSize(handleSpace, 0)).expandedTo(QSize(1, handleHeight));
        if (previewResizable_ && !controls_.front().frozen) {
            floatingWindow_->setMinimumSize(handleSpace + 1, qMax(1, handleHeight));
            floatingWindow_->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            floatingWindow_->resize(size);
        } else floatingWindow_->setFixedSize(size);
    }
    setGeometry(floatingWindow_->rect());
}

void FormCanvas::commitFloatingResize() {
    if (!floatingResizePending_ || nativeSizing_) return;
    floatingResizePending_ = false;
    if (!floatingWindow_ || floatingWindow_->isMaximized() || floatingWindow_->isMinimized() || formIndex_ < 0)
        return;
    const auto host = controls_.front();
    const auto size = surface_->size() - decoration_;
    const QRect after(host.requested.topLeft(), size.expandedTo(QSize(1, 1)));
    if (after != host.requested) emit geometryEdited(host.layer, host.index, host.requested, after, true);
}

bool FormCanvas::moveFloatingWindow(QMouseEvent *event) {
    if (!floatingWindow_) return false;
    if (event->type() == QEvent::MouseButtonPress && event->button() == Qt::LeftButton) {
        auto *handle = floatingWindow_->windowHandle();
        if (!handle || !handle->startSystemMove())
            windowDragOffset_ = event->globalPosition().toPoint() - floatingWindow_->pos();
    } else if (windowDragOffset_ && event->type() == QEvent::MouseMove && event->buttons().testFlag(Qt::LeftButton)) {
        floatingWindow_->move(event->globalPosition().toPoint() - *windowDragOffset_);
    } else if (windowDragOffset_ && event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton) {
        floatingWindow_->move(event->globalPosition().toPoint() - *windowDragOffset_);
        windowDragOffset_.reset();
    } else return false;
    event->accept();
    return true;
}

bool FormCanvas::event(QEvent *event) {
    if (dragging_ && (event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse))
        cancelDrag();
    return QWidget::event(event);
}

bool FormCanvas::eventFilter(QObject *watched, QEvent *event) {
    if (watched == moveHandle_ && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove ||
                                  event->type() == QEvent::MouseButtonRelease))
        return moveFloatingWindow(static_cast<QMouseEvent *>(event));
    if (watched == nativeFrame_) {
        switch (event->type()) {
        case QEvent::MouseMove:
            mouseMoveEvent(static_cast<QMouseEvent *>(event));
            return true;
        case QEvent::MouseButtonPress: {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() != Qt::LeftButton && !(mouse->button() == Qt::RightButton && placementArmed())) break;
            mousePressEvent(mouse);
            return true;
        }
        case QEvent::MouseButtonRelease:
            if (static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton) break;
            mouseReleaseEvent(static_cast<QMouseEvent *>(event));
            return true;
        case QEvent::MouseButtonDblClick:
            if (static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton) break;
            mouseDoubleClickEvent(static_cast<QMouseEvent *>(event));
            return true;
        case QEvent::Enter:
            updateResizeCursor(mapFromGlobal(static_cast<QEnterEvent *>(event)->globalPosition().toPoint()));
            break;
        case QEvent::Leave:
            if (!dragging_ && !placementArmed()) setEditorCursor({});
            break;
        default:
            break;
        }
    }
    if (watched == floatingWindow_ && event->type() == QEvent::Resize)
        setGeometry(QRect(QPoint(), static_cast<QResizeEvent *>(event)->size()));
    if (watched == floatingWindow_ && !adjustingFloatingWindow_ && formIndex_ >= 0) {
        if (event->type() == QEvent::Show && windowPreviewAvailable_ && !previewFlags_.testFlag(Qt::FramelessWindowHint)) {
            QTimer::singleShot(0, this, [this] {
                if (!floatingWindow_ || !floatingWindow_->isVisible() || formIndex_ < 0 || dragging_ || nativeSizing_ || floatingResizePending_) return;
                configureFrame(controls_.front().requested.size());
                arrange();
                fitFloatingWindow();
                selectElement(selected_);
            });
        } else if (event->type() == QEvent::Resize && floatingWindow_->isVisible() && previewResizable_ &&
                   !controls_.front().frozen && windowPreviewAvailable_ && !previewFlags_.testFlag(Qt::FramelessWindowHint)) {
            frame_->resize(floatingFrameSize(static_cast<QResizeEvent *>(event)->size()));
            arrange();
            selectElement(selected_);
            floatingResizePending_ = !floatingWindow_->isMaximized() && !floatingWindow_->isMinimized();
            if (floatingResizePending_ && !nativeSizing_) floatingResizeTimer_->start();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FormCanvas::setPreviewColorScheme(Qt::ColorScheme scheme) {
    if (previewScheme_ == scheme) return;
    previewScheme_ = scheme;
    emit previewThemeChanged();
}

bool FormCanvas::setLayer(const SchemeDiagram &diagram, int layer, const QString &pack, const QString &hostName,
                          const QSize &dockSize) {
    const int previous = selected_;
    floatingResizeTimer_->stop();
    floatingResizePending_ = false;
    finishDrag();
    windowPreviewAvailable_ = false;
    if (pack != pack_) armPlacement({});
    pack_ = pack;
    dockPreview_ = nullptr;
    for (auto *widget : surface_->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) delete widget;
    controls_.clear();
    groups_.clear();
    childIndices_.clear();
    const auto &elements = diagram.layers.at(layer).elements;
    activeControls_.fill(-1, elements.size());
    const auto root = editorPackRoot(pack);
    formIndex_ = root.isEmpty() ? -1 : hostIndex(diagram.layers.at(layer), hostName, root, pack);
    selected_ = -1;
    frame_->setVisible(formIndex_ >= 0);
    selection_->hide();
    if (formIndex_ < 0) { updateWorkspaceSize(); return false; }
    QHash<QString, ElementConfig> configs;
    const auto configFor = [&](const SchemeElement &e) {
        auto found = configs.constFind(e.name);
        if (found != configs.cend()) return found.value();
        const auto config = elementConfig(root, pack, e.name);
        configs.insert(e.name, config);
        return config;
    };
    int frameLayer = layer;
    int frameIndex = formIndex_;
    const bool dockHost = pack == "cpp" && hostName == "DockContent";
    const bool panelHost = pack == "fasm2" && hostName == "EditMulti";
    if (dockHost || panelHost) {
        for (int i = layer - 1; i >= 0; --i) {
            const auto &siblings = diagram.layers.at(i).elements;
            const auto owner = std::find_if(siblings.cbegin(), siblings.cend(), [&](const SchemeElement &e) {
                return e.child == layer && (dockHost ? e.name == "DockWidget" : PackagePorts::nestedPanel(pack, e.name));
            });
            if (owner == siblings.cend()) continue;
            frameLayer = i;
            frameIndex = int(owner - siblings.cbegin());
            break;
        }
    }
    const auto &host = diagram.layers.at(frameLayer).elements.at(frameIndex);
    const bool dockLayer = dockHost && frameLayer != layer;
    const auto cfg = configFor(host);
    const auto systemScheme = QGuiApplication::styleHints()->colorScheme();
    const auto &appearance = applicationAppearance();
    const auto native = systemScheme == appearance.scheme ? appearance.palette : previewStyle_->standardPalette();
    const bool themedPack = pack == "cpp" || pack == "fasm2";
    const bool themedForm = themedPack && host.name == "MainForm";
    const auto selectedScheme = previewScheme_ == Qt::ColorScheme::Unknown && themedForm
        ? HiasmColors::colorScheme(HiasmColors::formTheme(formThemeValue(diagram, layer, host).toInt()))
        : previewScheme_;
    const auto scheme = selectedScheme == Qt::ColorScheme::Unknown ? systemScheme : selectedScheme;
    const bool dark = scheme == Qt::ColorScheme::Dark || (scheme == Qt::ColorScheme::Unknown && HiasmColors::darkPalette(native));
    auto windowPalette = selectedScheme == Qt::ColorScheme::Unknown ? native : themePalette(native, dark);
    auto *controlStyle = previewStyle_;
    if (selectedScheme != Qt::ColorScheme::Unknown) {
        if (!fixedThemeStyle_) {
            fixedThemeStyle_ = QStyleFactory::create(QStringLiteral("Fusion"));
            if (fixedThemeStyle_) fixedThemeStyle_->setParent(this);
        }
        if (fixedThemeStyle_) controlStyle = fixedThemeStyle_;
    }
    frame_->setStyle(controlStyle);
    surface_->setStyle(controlStyle);
    // An unresolved role would inherit the surrounding IDE palette.
    for (int group = 0; group < QPalette::NColorGroups; ++group) {
        const auto colorGroup = static_cast<QPalette::ColorGroup>(group);
        for (int role = 0; role < QPalette::NColorRoles; ++role) {
            const auto colorRole = static_cast<QPalette::ColorRole>(role);
            if (colorRole != QPalette::NoRole)
                windowPalette.setBrush(colorGroup, colorRole, windowPalette.brush(colorGroup, colorRole));
        }
    }
    const auto values = formProperties(host, cfg, themedPack && dark);
    const bool window = cfg.editClass == "Form" || cfg.editClass == "Dialog" || host.name == "MainForm" ||
        host.name == "hcTplDialog" || host.name == "hcTplForm";
    int border = window ? values.value("BorderStyle", "2").toInt() : 0;
    if (window && pack == "cnet" && values.contains("FormBorderStyle")) {
        constexpr int borderStyles[]{0, 1, 1, 3, 2, 4, 5};
        border = borderStyles[qBound(0, border, 6)];
    }
    const bool titled = border >= 1 && border <= 5;
    const bool tool = border == 4 || border == 5;
    const bool resizable = values.value("Resizable", "0") == "0" &&
        (border == 0 || border == 2 || border == 5 || border == 7 || border == 9);
    auto flags = Qt::WindowFlags(tool ? Qt::Tool : border == 3 ? Qt::Dialog : Qt::Window);
    flags |= Qt::CustomizeWindowHint;
    if (titled) {
        flags |= Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint;
        if (!tool && border != 3) flags |= Qt::WindowMinimizeButtonHint;
        if (border == 2 && resizable) flags |= Qt::WindowMaximizeButtonHint;
    } else if (border < 6) flags |= Qt::FramelessWindowHint;
    if (!resizable) flags |= Qt::MSWindowsFixedSizeDialogHint;
    windowPreviewAvailable_ = window;
    previewFlags_ = flags;
    previewBorderStyle_ = border;
    previewHasCaption_ = titled;
    previewClientSize_ = values.value("ClientSize", pack == "cpp" ? "1" : "0") == "0";
    previewResizable_ = resizable;
    previewOpacity_ = qBound(0, values.value("AlphaBlendValue", "255").toInt(), 255) / 255.0;
    previewCaption_ = displayString(values.value("Caption"));
    previewIcon_ = previewIcon(values.value("Icon"));
    if (previewIcon_.isNull()) previewIcon_ = QIcon(packageFormIconPath(root, pack));
    if (previewIcon_.isNull()) previewIcon_ = QIcon(studioLogoPath());
    surface_->setFont(font());
    frame_->setPalette(windowPalette);
    auto surfacePalette = windowPalette;
    const auto color = themedPack ? HiasmColors::resolve(values.value("Color"), surfacePalette) :
        QColor::fromString(values.value("Color"));
    if (color.isValid() && (!themedForm || host.propertyIndex("Color") >= 0 || (dark && !host.value("Color.Dark").isEmpty())))
        surfacePalette.setColor(QPalette::Window, color);
    surface_->setPalette(surfacePalette);
    static_cast<FormSurface *>(surface_)->picture = decodePropertyImage(values.value("Picture"));
    surface_->update();
    applyFormFont(surface_, values, true);
    auto *client = surface_;
    if (dockLayer) {
        dockPreview_ = previewCppControl(host, cfg, values, surface_);
        dockPreview_->setStyle(controlStyle);
        client = HiasmDesigner::createDockContent(dockPreview_);
        for (auto *child : dockPreview_->findChildren<QWidget *>()) child->setStyle(controlStyle);
        dockPreview_->show();
    } else if (previewKind(host.name, cfg) == "Panel") {
        auto *preview = pack == "cpp" ? previewCppControl(host, cfg, values, surface_) : nullptr;
        if (!preview) preview = new PanelPreview(values, surface_);
        preview->setObjectName(QStringLiteral("panelSurface"));
        preview->setStyle(controlStyle);
        preview->setEnabled(values.value("Enabled", "0").toInt() == 0);
        preview->show();
    }
    auto requested = geometryFor(values);
    if (dockLayer && dockSize.isValid()) {
        const auto side = values.value("Align").toInt();
        if (HiasmAlign::vertical(side ? side : PackagePorts::dockAlignment(values.value("Area").toInt())))
            requested.setWidth(dockSize.width());
        else requested.setHeight(dockSize.height());
    }
    controls_.append({frame_, frameLayer, frameIndex, 0, requested, dockLayer || host.value("@Freeze") == "1"});
    activeControls_[formIndex_] = 0;
    configureFrame(requested.size());

    // Parent groups precede their children so docking can be recalculated after a resize.
    struct Pending { int layer, host; QWidget *parent; QScrollArea *scroll; };
    QList<Pending> pending{{layer, formIndex_, client, nullptr}};
    for (qsizetype g = 0; g < pending.size(); ++g) {
        const auto current = pending.at(g);
        const auto &items = diagram.layers.at(current.layer).elements;
        Group group{current.parent, {}, current.scroll};
        for (int i = 0; i < items.size(); ++i) {
            if (i == current.host) continue;
            const auto &e = items.at(i);
            auto cfg = configFor(e);
            const bool pageControl = pack == "cpp" && PackagePorts::pageContainer(e.name.toUtf8());
            const bool dock = pack == "cpp" && e.name == "DockWidget";
            const bool panel = PackagePorts::nestedPanel(pack, e.name) && !e.linkOwner;
            int propLayer = current.layer, propIndex = i;
            if ((e.child >= 0 || dock || panel) && current.layer == layer) childIndices_.append(i);
            if (e.child >= 0 && !pageControl && !dock && !panel) {
                if (cfg.sub.isEmpty()) continue;
                propLayer = e.child;
                propIndex = hostIndex(diagram.layers.at(propLayer), QString::fromUtf8(cfg.sub), root, pack);
                if (propIndex < 0) continue;
                cfg = configFor(diagram.layers.at(propLayer).elements.at(propIndex));
            }
            const auto &target = diagram.layers.at(propLayer).elements.at(propIndex);
            auto resolved = target;
            if (target.linkOwner)
                if (const auto *original = linkedOriginal(diagram.layers.at(propLayer), target))
                    resolved.properties = linkedProperties(target, *original);
            const auto properties = formProperties(resolved, cfg, themedPack && dark);
            const auto kind = pageControl ? e.name : previewKind(target.name, cfg);
            if (kind == "Form" || kind == "Dialog" || target.name == "MainForm" ||
                (cfg.editClass.isEmpty() && !cfg.className.startsWith("HCWE_"))) continue;
            const bool cppControl = pack == "cpp" || (pack == "fasm2" && !fasm2ThemedControl(target.name.toStdString()));
            auto *widget = cppControl ? previewCppControl(resolved, cfg, properties, current.parent) : nullptr;
            if (!widget) widget = previewControl(kind, properties, current.parent);
            if (!widget) continue;
            auto *dockContent = dock ? HiasmDesigner::createDockContent(widget) : nullptr;
            widget->setStyle(controlStyle);
            for (auto *child : widget->findChildren<QWidget *>()) child->setStyle(controlStyle);
            widget->setObjectName(QStringLiteral("control_%1").arg(e.id));
            if (themedPack && target.name != "ProgressBarRush" &&
                (!resolved.value("Color").isEmpty() ||
                (dark && !resolved.value("Color" + QString::fromLatin1(HiasmColors::darkSuffix)).isEmpty())))
                HiasmColors::applyBackground(widget, properties.value("Color"));
            applyFormFont(widget, properties);
            widget->setEnabled(properties.value("Enabled", "0").toInt() == 0);
            widget->show();
            const int index = controls_.size();
            int align = properties.value("Align").toInt();
            if (!align && dock && e.child >= 0) align = PackagePorts::dockAlignment(properties.value("Area").toInt());
            controls_.append({widget, propLayer, propIndex, align, geometryFor(properties),
                              dock || e.value("@Freeze") == "1" || target.linkOwner.has_value(), dockContent, panel});
            group.controls.append(index);
            if (current.layer == layer) activeControls_[i] = index;
            if (dockContent && e.child >= 0) {
                const int host = hostIndex(diagram.layers.at(e.child), QStringLiteral("DockContent"), root, pack);
                pending.append({e.child, host, dockContent, nullptr});
            } else if (panel && e.child >= 0) {
                const int frame = hostIndex(diagram.layers.at(e.child), QStringLiteral("EditMulti"), root, pack);
                pending.append({e.child, frame, widget, nullptr});
            } else if (e.child >= 0 && !pageControl) {
                auto *scroll = qobject_cast<QScrollArea *>(widget);
                pending.append({e.child, propIndex, scroll && scroll->widget() ? scroll->widget() : widget, scroll});
            }
        }
        groups_.append(group);
    }
    arrange();
    fitFloatingWindow();
    selectElement(previous);
    return true;
}

void FormCanvas::arrange() {
    surface_->resize(frame_ == nativeFrame_ ? embeddedClientSize_ : frame_->size());
    if (dockPreview_) {
        dockPreview_->setGeometry(surface_->rect());
        dockPreview_->layout()->activate();
    }
    if (auto *preview = surface_->findChild<QWidget *>(QStringLiteral("panelSurface"), Qt::FindDirectChildrenOnly))
        preview->setGeometry(surface_->rect());
    for (const auto &group : groups_) {
        if (group.scroll && group.parent == group.scroll->widget()) {
            QRect bounds;
            for (int i : group.controls)
                if (controls_[i].align == 0) bounds = bounds.united(controls_[i].requested);
            group.parent->setMinimumSize(qMax(0, bounds.right() + 1), qMax(0, bounds.bottom() + 1));
        }
        auto free = pack_ == "cpp" ? group.parent->contentsRect() : group.parent->rect();
        for (int pass = 0; pass < 3; ++pass) {
            for (int i : group.controls) {
                const auto &c = controls_[i];
                const int side = c.align;
                if (side == HiasmAlign::None) {
                    if (pass == 0) {
                        c.widget->setGeometry(c.requested);
                        if (c.dockContent) c.widget->layout()->activate();
                    }
                    continue;
                }
                const int order = pack_ == "cpp" || side == HiasmAlign::Client ? HiasmAlign::pass(side) : 0;
                if (order != pass) continue;
                const int extent = HiasmAlign::vertical(side) ? c.requested.height() : c.requested.width();
                c.widget->setGeometry(HiasmAlign::take(free, side, extent));
                if (c.dockContent) c.widget->layout()->activate();
            }
        }
    }
    updateWorkspaceSize();
}

QRect FormCanvas::selectedRect() const {
    const auto *widget = selected_ == formIndex_ ? surface_ : controls_.at(activeControls_.at(selected_)).widget;
    return {canvasPoint(widget, QPoint()), widget->size()};
}

QPoint FormCanvas::canvasPoint(const QWidget *widget, const QPoint &point) const {
    // Qt's geometry for a native child omits the non-client area added by Win32.
    if (frame_ == nativeFrame_)
        return widget->mapTo(frame_, point) + QPoint(10 + embeddedMargins_.left(), 10 + embeddedMargins_.top());
    return widget->mapTo(this, point);
}

QPoint FormCanvas::widgetPoint(const QWidget *widget, const QPoint &point) const {
    return point - canvasPoint(widget, QPoint());
}

void FormCanvas::selectElement(int index) {
    if (index < 0 || index >= activeControls_.size() || activeControls_.at(index) < 0) index = -1;
    if (index != selected_) cancelDrag();
    selected_ = index;
    selection_->setVisible(selected_ >= 0);
    if (selected_ < 0) return;
    selection_->setGeometry(surface_->rect());
    auto rect = selectedRect();
    rect.moveTopLeft(widgetPoint(frame_, rect.topLeft()));
    static_cast<SelectionHandles *>(selection_)->updateHandles(rect, resizeEdges());
    selection_->raise();
}

int FormCanvas::hitControl(const QPoint &position) const {
    if (!surface_->rect().contains(widgetPoint(surface_, position))) return -1;
    for (int i = activeControls_.size()-1; i >= 0; --i) {
        if (i == formIndex_ || activeControls_[i] < 0) continue;
        const auto *w = controls_[activeControls_[i]].widget;
        if (w->rect().contains(widgetPoint(w, position))) return i;
    }
    return formIndex_;
}

void FormCanvas::armPlacement(const QString &name, const QIcon &icon) {
    cancelDrag();
    placement_ = name;
    if (name.isEmpty()) setEditorCursor({});
    else {
        setEditorCursor(elementPlacementCursor(icon, palette()));
        setFocus();
    }
}

std::optional<FormCanvas::Placement> FormCanvas::positionFor(const QString &name, std::optional<QPoint> at) const {
    if (formIndex_ < 0) return {};
    static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    if (!identifier.match(name).hasMatch()) return {};
    const auto root = editorPackRoot(pack_);
    auto config = elementConfig(root, pack_, name);
    if (!config.sub.isEmpty() && !PackagePorts::designerWidget(pack_, name.toUtf8())) {
        if (!config.createsSdkOnInsertion()) return {};
        config = elementConfig(root, pack_, QString::fromUtf8(config.sub));
    }
    if (!config.error.isEmpty() || config.editClass == "Form" ||
        (config.editClass.isEmpty() && !config.className.startsWith("HCWE_"))) return {};
    const auto properties = formProperties({}, config);
    if (!properties.contains("Width") || !properties.contains("Height")) return {};
    const int hit = at ? hitControl(*at) : selected_;
    if (hit >= 0 && hit != formIndex_ && activeControls_.at(hit) >= 0) {
        const auto &control = controls_.at(activeControls_.at(hit));
        if (auto *content = control.panelContainer ? control.widget : control.dockContent) {
            const auto pos = at ? widgetPoint(content, *at) : content->rect().center();
            if (content->rect().contains(pos)) return Placement{pos, hit};
            return {};
        }
    }
    auto *client = dockPreview_ ? HiasmDesigner::dockOf(dockPreview_)->widget() : surface_;
    const auto pos = at ? widgetPoint(client, *at) : client->rect().center();
    if (!client->rect().contains(pos)) return {};
    return Placement{pos};
}

QSize FormCanvas::dockSize(int index) const {
    if (index < 0 || index >= activeControls_.size() || activeControls_.at(index) < 0) return {};
    const auto &control = controls_.at(activeControls_.at(index));
    return control.dockContent ? control.widget->size() : QSize{};
}

std::optional<QPair<int, int>> FormCanvas::propertyTarget(int index) const {
    if (index < 0 || index >= activeControls_.size() || activeControls_.at(index) < 0) return {};
    const auto &control = controls_.at(activeControls_.at(index));
    return QPair<int, int>{control.layer, control.index};
}

Qt::Edges FormCanvas::handleAt(const QPoint &pos) const {
    if (selected_ < 0) return {};
    return static_cast<const SelectionHandles *>(selection_)->edgesAt(widgetPoint(frame_, pos));
}

Qt::Edges FormCanvas::resizeEdges() const {
    if (selected_ < 0) return {};
    const auto &control = controls_[activeControls_[selected_]];
    if (control.frozen || control.dockContent || (selected_ == formIndex_ && dockPreview_)) return {};
    if (selected_ == formIndex_) return Qt::RightEdge | Qt::BottomEdge;
    switch (control.align) {
    case 1: return Qt::RightEdge;
    case 2: return Qt::BottomEdge;
    case 3: return Qt::LeftEdge;
    case 4: return Qt::TopEdge;
    case 5: return {};
    }
    return Qt::TopEdge | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge;
}

FormCanvas::Bindings FormCanvas::bindings() {
    return Bindings::fromInt(studioSettings().value("form/bindings", 0).toInt());
}

void FormCanvas::setBinding(Binding binding, bool enabled) {
    auto modes = bindings();
    modes.setFlag(binding, enabled);
    studioSettings().setValue("form/bindings", modes.toInt());
}

QPoint FormCanvas::snapDrag(const Control &control, QPoint delta) const {
    if (!dragBindings_ || delta.isNull() || selected_ == formIndex_) return delta;
    const auto *parent = control.widget->parentWidget();
    const auto solveAxis = [&](bool horizontal) {
        const auto firstEdge = horizontal ? Qt::LeftEdge : Qt::TopEdge;
        const auto lastEdge = horizontal ? Qt::RightEdge : Qt::BottomEdge;
        const bool moveFirst = !edges_ || edges_.testFlag(firstEdge);
        const bool moveLast = !edges_ || edges_.testFlag(lastEdge);
        if (!moveFirst && !moveLast) return 0;
        const auto from = [horizontal](const QRectF &rect) { return horizontal ? rect.left() : rect.top(); };
        const auto to = [horizontal](const QRectF &rect) { return horizontal ? rect.right() : rect.bottom(); };
        const int motion = horizontal ? delta.x() : delta.y();
        const qreal first = from(initialWidgetGeometry_) + (moveFirst ? motion : 0);
        const qreal last = to(initialWidgetGeometry_) + (moveLast ? motion : 0);
        int correction = 0, distance = dragSnapDistance_ + 1;
        const auto tryGuide = [&](qreal moving, qreal guide, int scale = 1) {
            const auto gap = (guide - moving) * scale;
            if (qAbs(gap) >= distance) return;
            correction = qRound(gap);
            distance = qAbs(correction);
        };
        const auto compare = [&](const QRectF &target, bool container) {
            const auto start = from(target), end = to(target);
            if (dragBindings_.testFlag(BindEdges)) {
                for (const auto edge : {start, end}) {
                    if (moveFirst) tryGuide(first, edge);
                    if (moveLast) tryGuide(last, edge);
                }
            }
            if (dragBindings_.testFlag(BindCenter))
                tryGuide((first + last) / 2, (start + end) / 2, edges_ ? 2 : 1);
            if (dragBindings_.testFlag(BindPadding)) {
                if (moveFirst) tryGuide(first, (container ? start : end) + dragSnapPadding_);
                if (moveLast) tryGuide(last, (container ? end : start) - dragSnapPadding_);
            }
        };
        for (const auto &candidate : controls_)
            if (candidate.widget != control.widget && candidate.widget->parentWidget() == parent && !candidate.widget->isHidden())
                compare(candidate.widget->geometry(), false);
        compare(parent->contentsRect(), true);
        return correction;
    };
    return delta + QPoint(solveAxis(true), solveAxis(false));
}

void FormCanvas::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::RightButton && placementArmed()) {
        armPlacement({});
        return;
    }
    if (event->button() != Qt::LeftButton || formIndex_ < 0) return;
    const auto screenPosition = event->globalPosition().toPoint();
    const auto position = mapFromGlobal(screenPosition);
    if (!placement_.isEmpty()) {
        const auto name = placement_;
        if (const auto placement = positionFor(name, position)) {
            armPlacement({});
            emit placementRequested(name, placement->position, placement->container);
        }
        return;
    }
    auto edges = handleAt(position);
    if (!edges) {
        const int hit = hitControl(position);
        selectElement(hit);
        emit elementSelected(hit);
        edges = handleAt(position);
    }
    startDrag(screenPosition, edges);
    updateResizeCursor(position);
}

void FormCanvas::beginEmbeddedResize(Qt::Edges edges, const QPoint &screenPosition) {
    if (placementArmed() || formIndex_ < 0 || controls_.front().frozen) return;
    selectElement(formIndex_);
    emit elementSelected(formIndex_);
    edges &= resizeEdges();
    if (edges) startDrag(screenPosition, edges);
}

void FormCanvas::startDrag(const QPoint &screenPosition, Qt::Edges edges) {
    if (selected_ < 0 || dragging_) return;
    const auto &c = controls_[activeControls_[selected_]];
    if (c.frozen || (!edges && (c.align || selected_ == formIndex_))) return;
    dragStart_ = screenPosition;
    initial_ = c.requested;
    initialWidgetGeometry_ = c.widget->geometry();
    edges_ = edges;
    const auto settings = studioSettings();
    dragBindings_ = settings.value("form/alignment", true).toBool() ? bindings() : Bindings{};
    dragSnapDistance_ = qBound(1, settings.value("form/snapDistance", 5).toInt(), 30);
    dragSnapPadding_ = qBound(0, settings.value("form/snapPadding", 5).toInt(), 100);
    dragging_ = true;
    if (edges_) setEditorCursor(QCursor(resizeCursor(edges_)));
    if (isVisible()) grabMouse();
}

void FormCanvas::setEditorCursor(const std::optional<QCursor> &cursor) {
    for (auto *target : {static_cast<QWidget *>(this), nativeFrame_}) {
        if (!target) continue;
        if (cursor) {
            if (!target->testAttribute(Qt::WA_SetCursor) || target->cursor() != *cursor) target->setCursor(*cursor);
        } else if (target->testAttribute(Qt::WA_SetCursor)) {
            target->unsetCursor();
        }
    }
}

void FormCanvas::updateResizeCursor(const QPoint &position) {
    if (placementArmed()) return;
    const auto edges = dragging_ ? edges_ : handleAt(position);
    setEditorCursor(edges ? std::optional<QCursor>(resizeCursor(edges)) : std::nullopt);
}

void FormCanvas::leaveEvent(QEvent *event) {
    if (!dragging_ && !placementArmed()) setEditorCursor({});
    QWidget::leaveEvent(event);
}

void FormCanvas::mouseMoveEvent(QMouseEvent *event) {
    const auto screenPosition = event->globalPosition().toPoint();
    if (!dragging_) {
        updateResizeCursor(mapFromGlobal(screenPosition));
        return;
    }
    auto &c = controls_[activeControls_[selected_]];
    const auto delta = snapDrag(c, screenPosition - dragStart_);
    auto rect = initial_;
    if (!edges_) rect.translate(delta);
    else {
        const auto minimum = selected_ == formIndex_ ? QSize(8, 8) - decoration_ : QSize(8, 8);
        if (edges_.testFlag(Qt::LeftEdge)) rect.setLeft(qBound(rect.right() - 16383, rect.left() + delta.x(), rect.right() - minimum.width() + 1));
        if (edges_.testFlag(Qt::RightEdge)) rect.setWidth(qBound(minimum.width(), rect.width() + delta.x(), 16384));
        if (edges_.testFlag(Qt::TopEdge)) rect.setTop(qBound(rect.bottom() - 16383, rect.top() + delta.y(), rect.bottom() - minimum.height() + 1));
        if (edges_.testFlag(Qt::BottomEdge)) rect.setHeight(qBound(minimum.height(), rect.height() + delta.y(), 16384));
    }
    if (c.align) rect.moveTopLeft(initial_.topLeft());
    c.requested = rect;
    if (selected_ == formIndex_) setFrameSize(rect.size());
    arrange();
    if (selected_ == formIndex_) fitFloatingWindow();
    selectElement(selected_);
}

void FormCanvas::mouseReleaseEvent(QMouseEvent *event) {
    if (!dragging_ || event->button() != Qt::LeftButton) return;
    mouseMoveEvent(event);
    const auto c = controls_.at(activeControls_.at(selected_));
    const auto before = initial_;
    const bool form = selected_ == formIndex_;
    finishDrag();
    if (c.requested != before) emit geometryEdited(c.layer, c.index, before, c.requested, form);
    updateResizeCursor(mapFromGlobal(event->globalPosition().toPoint()));
}

void FormCanvas::finishDrag() {
    if (!dragging_) return;
    dragging_ = false;
    edges_ = {};
    if (QWidget::mouseGrabber() == this) releaseMouse();
    setEditorCursor({});
}

void FormCanvas::cancelDrag() {
    if (!dragging_) return;
    finishDrag();
    auto &control = controls_[activeControls_[selected_]];
    if (control.requested == initial_) return;
    control.requested = initial_;
    if (selected_ == formIndex_) setFrameSize(initial_.size());
    arrange();
    if (selected_ == formIndex_) fitFloatingWindow();
    selectElement(selected_);
}

void FormCanvas::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || formIndex_ < 0) return;
    cancelDrag();
    const int hit = hitControl(mapFromGlobal(event->globalPosition().toPoint()));
    if (childIndices_.contains(hit)) emit childActivated(hit);
    else if (hit >= 0) emit controlActivated(hit);
}

void FormCanvas::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasFormat(elementMime)) event->acceptProposedAction();
}

void FormCanvas::dragMoveEvent(QDragMoveEvent *event) {
    if (positionFor(QString::fromUtf8(event->mimeData()->data(elementMime)), event->position().toPoint()))
        event->acceptProposedAction();
}

void FormCanvas::dropEvent(QDropEvent *event) {
    const auto name = QString::fromUtf8(event->mimeData()->data(elementMime));
    if (const auto position = positionFor(name, event->position().toPoint())) {
        event->acceptProposedAction();
        armPlacement({});
        emit placementRequested(name, position->position, position->container);
    }
}
