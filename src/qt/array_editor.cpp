#include "array_editor.h"

#include "element_config.h"
#include "package_paths.h"
#include "property_image_editor.h"
#include "../RTCG/CGTShare.h"
#include "../../packs/cpp/qt/widget_theme_colors.h"

#include <QColorDialog>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpressionValidator>
#include <QSaveFile>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTableWidget>
#include <algorithm>
#include <cmath>

namespace {
QString text(const char *source) { return QCoreApplication::translate("ArrayEditor", source); }

const char *typeName(int type) {
    static const char *const names[] = {
        "Data", "Integer", "String", "Data", "List", "Strings", "Icon", "Real", "Color", "Script",
        "Stream", "Bitmap", "Wave", "Array", "List", "Font", "Matrix", "JPEG", "Menu", "Code", "Element",
        "Flags", "Stock", "Picture"
    };
    return type >= 0 && type < int(std::size(names)) ? names[type] : "Data";
}

bool numericType(int type) {
    return type == data_int || type == data_combo || type == data_comboEx || type == data_flags;
}

bool textType(int type) {
    return type == data_str || type == data_list || type == data_stock || type == data_element ||
        type == data_code || type == data_script;
}

bool multiLineType(int type) {
    return type == data_list || type == data_code || type == data_script;
}

QString defaultValue(int type) {
    if (numericType(type) || type == data_real || type == data_color) return QStringLiteral("0");
    if (type == data_font) return QStringLiteral("[Sans Serif,9,0,0,1]");
    if (imageProperty(type) && type != data_pixbuf) return QStringLiteral("[]");
    if (multiLineType(type)) return QStringLiteral("#");
    if (textType(type)) return QStringLiteral("\"\"");
    if (type == data_array) return QStringLiteral("[]");
    return {};
}

bool singleLine(QStringView value) {
    return !value.contains(u'\r') && !value.contains(u'\n') &&
        !value.contains(QChar::LineSeparator) && !value.contains(QChar::ParagraphSeparator);
}

QString displayText(const QString &value) {
    QStringList lines;
    if (decodeSchemeLines(value, lines)) return lines.join(u'\n');
    if (value.size() >= 2 && value.startsWith(u'"') && value.endsWith(u'"')) return value.mid(1, value.size() - 2);
    return value;
}

class ImagePreview final : public QWidget {
public:
    explicit ImagePreview(QWidget *parent) : QWidget(parent) {
        setObjectName(QStringLiteral("arrayImagePreview"));
        setMinimumSize(200, 180);
        setAccessibleName(text("Image preview"));
    }

    void setImage(const QImage &image) { image_ = image; update(); }
    void setScaled(bool scaled) { scaled_ = scaled; update(); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette().base());
        const auto area = rect().adjusted(1, 1, -1, -1);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
        if (image_.isNull()) {
            painter.setPen(palette().color(QPalette::Text));
            painter.drawText(area, Qt::AlignCenter, text("No image"));
            return;
        }
        const auto size = scaled_ ? image_.size().scaled(area.size(), Qt::KeepAspectRatio) : image_.size();
        auto target = QRect(QPoint(), size);
        target.moveCenter(area.center());
        painter.setClipRect(area);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, scaled_);
        painter.drawImage(target, image_);
    }

private:
    QImage image_;
    bool scaled_ = true;
};

class ArrayEditor final : public QDialog {
public:
    ArrayEditor(QWidget *parent, int type, QList<SchemeArrayItem> items, bool legacyColors);
    QString value() const { return encodeSchemeArray(items_); }

private:
    void refresh(int selected);
    void showSelected();
    void editSelected();
    void importArray();
    void exportArray();
    bool validValue(const QString &value) const;

    const int type_;
    const bool legacyColors_;
    QList<SchemeArrayItem> items_;
    QTableWidget *table_;
    QLineEdit *name_;
    QLabel *count_, *index_;
    QPushButton *remove_, *clear_, *up_, *down_, *export_;
    ImagePreview *preview_ = nullptr;
    QPlainTextEdit *details_ = nullptr;
};

ArrayEditor::ArrayEditor(QWidget *parent, int type, QList<SchemeArrayItem> items, bool legacyColors)
    : QDialog(parent), type_(type), legacyColors_(legacyColors), items_(std::move(items)) {
    setObjectName(QStringLiteral("arrayEditor"));
    setWindowTitle(text("Array editor"));
    resize(700, 410);
    auto *layout = new QVBoxLayout(this);
    auto *summary = new QHBoxLayout;
    summary->addWidget(new QLabel(text("Type: %1").arg(QString::fromLatin1(typeName(type_))), this));
    summary->addSpacing(12);
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("arrayCount"));
    summary->addWidget(count_);
    summary->addStretch();
    layout->addLayout(summary);

    auto *body = new QHBoxLayout;
    layout->addLayout(body, 1);
    auto *list = new QVBoxLayout;
    body->addLayout(list, 3);
    auto *nameRow = new QHBoxLayout;
    list->addLayout(nameRow);
    auto *nameLabel = new QLabel(text("&Name"), this);
    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("arrayItemName"));
    name_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[^'\\r\\n\\x{2028}\\x{2029}]*")), name_));
    nameLabel->setBuddy(name_);
    nameRow->addWidget(nameLabel);
    nameRow->addWidget(name_, 1);

    auto *tableAndActions = new QHBoxLayout;
    list->addLayout(tableAndActions, 1);
    table_ = new QTableWidget(0, 3, this);
    table_->setObjectName(QStringLiteral("arrayItems"));
    table_->setHorizontalHeaderLabels({text("Name"), text("Value"), {}});
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table_->setColumnWidth(0, 105);
    tableAndActions->addWidget(table_, 1);

    auto *actions = new QVBoxLayout;
    tableAndActions->addLayout(actions);
    const auto button = [&](const char *id, const QString &label, auto action) {
        auto *widget = new QPushButton(label, this);
        widget->setObjectName(QString::fromLatin1(id));
        widget->setAutoDefault(false);
        actions->addWidget(widget);
        connect(widget, &QPushButton::clicked, this, action);
        return widget;
    };
    button("arrayAdd", text("Add"), [this] {
        items_.append({text("Item %1").arg(items_.size() + 1), defaultValue(type_)});
        refresh(int(items_.size()) - 1);
        name_->setFocus();
        name_->selectAll();
    });
    remove_ = button("arrayDelete", text("Delete"), [this] {
        const auto row = table_->currentRow();
        if (row < 0 || row >= items_.size()) return;
        items_.removeAt(row);
        refresh(qMin(row, int(items_.size()) - 1));
    });
    clear_ = button("arrayClear", text("Clear"), [this] {
        items_.clear();
        refresh(-1);
    });
    const auto move = [this](int delta) {
        const auto row = table_->currentRow();
        const auto target = row + delta;
        if (row < 0 || target < 0 || target >= items_.size()) return;
        items_.swapItemsAt(row, target);
        refresh(target);
    };
    up_ = button("arrayMoveUp", text("Up"), [move] { move(-1); });
    down_ = button("arrayMoveDown", text("Down"), [move] { move(1); });
    actions->addSpacing(10);
    export_ = button("arrayExport", text("Export"), [this] { exportArray(); });
    button("arrayImport", text("Import"), [this] { importArray(); });
    actions->addStretch();
    index_ = new QLabel(this);
    index_->setObjectName(QStringLiteral("arrayIndex"));
    list->addWidget(index_);

    auto *right = new QVBoxLayout;
    body->addLayout(right, 2);
    if (imageProperty(type_)) {
        preview_ = new ImagePreview(this);
        right->addWidget(preview_, 1);
        auto *modes = new QHBoxLayout;
        right->addLayout(modes);
        auto *center = new QRadioButton(text("Centered"), this);
        auto *scaled = new QRadioButton(text("Scale to fit"), this);
        center->setObjectName(QStringLiteral("arrayCenterImage"));
        scaled->setObjectName(QStringLiteral("arrayScaleImage"));
        scaled->setChecked(true);
        modes->addWidget(center);
        modes->addWidget(scaled);
        connect(scaled, &QRadioButton::toggled, preview_, [this](bool fit) { preview_->setScaled(fit); });
    } else {
        details_ = new QPlainTextEdit(this);
        details_->setObjectName(QStringLiteral("arrayValuePreview"));
        details_->setAccessibleName(text("Value preview"));
        details_->setReadOnly(true);
        right->addWidget(details_);
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Cancel)->setText(text("Cancel"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(table_, &QTableWidget::currentCellChanged, this, [this] { showSelected(); });
    connect(table_, &QTableWidget::cellClicked, this, [this](int, int column) {
        if (column == 2) editSelected();
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int, int column) {
        if (column != 2) editSelected();
    });
    auto *editShortcut = new QShortcut(QKeySequence(Qt::Key_F2), table_);
    editShortcut->setKeys({QKeySequence(Qt::Key_F2), QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    editShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(editShortcut, &QShortcut::activated, this, [this] { editSelected(); });
    connect(name_, &QLineEdit::textEdited, this, [this](const QString &name) {
        const auto row = table_->currentRow();
        if (row < 0 || row >= items_.size() || !name_->hasAcceptableInput()) return;
        items_[row].name = name;
        table_->item(row, 0)->setText(name);
    });
    refresh(items_.isEmpty() ? -1 : 0);
}

void ArrayEditor::refresh(int selected) {
    const QSignalBlocker blocker(table_);
    table_->setRowCount(int(items_.size()));
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto &item = items_.at(row);
        const auto value = imageProperty(type_) ? (type_ == data_icon ? text("[Icon]") : text("[Image]")) :
            displayText(item.value).section(u'\n', 0, 0).left(160);
        table_->setItem(row, 0, new QTableWidgetItem(item.name));
        table_->setItem(row, 1, new QTableWidgetItem(value));
        auto *edit = new QTableWidgetItem(QStringLiteral("…"));
        edit->setToolTip(text("Edit value"));
        edit->setTextAlignment(Qt::AlignCenter);
        table_->setItem(row, 2, edit);
    }
    table_->setCurrentCell(selected, 0);
    if (selected >= 0) table_->scrollToItem(table_->item(selected, 0));
    showSelected();
}

void ArrayEditor::showSelected() {
    const auto row = table_->currentRow();
    const bool selected = row >= 0 && row < items_.size();
    const auto value = selected ? items_.at(row).value : QString();
    count_->setText(text("Count: %1").arg(items_.size()));
    index_->setText(text("Index: %1").arg(selected ? QString::number(row) : QStringLiteral("—")));
    name_->setEnabled(selected);
    name_->setText(selected ? items_.at(row).name : QString());
    remove_->setEnabled(selected);
    clear_->setEnabled(!items_.isEmpty());
    export_->setEnabled(!items_.isEmpty());
    up_->setEnabled(selected && row > 0);
    down_->setEnabled(selected && row + 1 < items_.size());
    if (preview_) preview_->setImage(decodePropertyImage(value));
    if (details_) details_->setPlainText(displayText(value));
}

bool ArrayEditor::validValue(const QString &value) const {
    if (!singleLine(value)) return false;
    if (imageProperty(type_) || type_ == data_wave || type_ == data_stream) {
        if (value.isEmpty() || value == "[]") return true;
        if (type_ == data_pixbuf) return !decodePropertyImage(value).isNull();
        return value.startsWith(u'[') && value.endsWith(u']');
    }
    if (numericType(type_)) {
        bool ok = false;
        value.toInt(&ok);
        return ok;
    }
    if (type_ == data_real) {
        bool ok = false;
        const auto number = value.toDouble(&ok);
        return ok && std::isfinite(number);
    }
    const auto item = decodeSchemeArray(encodeSchemeArray({{QStringLiteral("item"), value}}));
    return item && item->size() == 1 && item->first().value == value;
}

void ArrayEditor::editSelected() {
    const auto row = table_->currentRow();
    if (row < 0 || row >= items_.size()) return;
    const auto original = items_.at(row).value;
    std::optional<QString> value;
    if (imageProperty(type_)) {
        value = editPropertyImage(this, type_, type_ == data_icon, original);
        if (value && value->isEmpty() && type_ != data_pixbuf) *value = QStringLiteral("[]");
    } else if (type_ == data_color) {
        const auto initial = HiasmColors::resolve(original, palette());
        const auto color = QColorDialog::getColor(initial, this, text("Edit value"), QColorDialog::DontUseNativeDialog);
        if (color.isValid() && color != initial) {
            value = legacyColors_ ? QString::number(color.red() | (color.green() << 8) | (color.blue() << 16)) :
                color.name(QColor::HexRgb).toUpper();
        }
    } else {
        bool accepted = false;
        const auto initial = textType(type_) ? displayText(original) : original;
        const auto edited = textType(type_) ?
            QInputDialog::getMultiLineText(this, text("Edit value"), text("Value"), initial, &accepted) :
            QInputDialog::getText(this, text("Edit value"), text("Value"), QLineEdit::Normal, initial, &accepted);
        if (!accepted || edited == initial) return;
        if (multiLineType(type_) || (textType(type_) && (!singleLine(edited) || edited.contains(u'"'))))
            value = encodeSchemeLines(edited.isEmpty() ? QStringList() : edited.split(u'\n'));
        else if (textType(type_)) value = u'"' + edited + u'"';
        else value = edited;
    }
    if (!value || *value == original) return;
    if (!validValue(*value)) {
        QMessageBox::warning(this, windowTitle(), text("Invalid value for this array type."));
        return;
    }
    items_[row].value = *value;
    refresh(row);
}

void ArrayEditor::importArray() {
    const auto arrays = text("HiAsm arrays (*.arr);;All files (*)");
    const auto filters = imageProperty(type_) ?
        text("Images (*.ico *.png *.bmp *.jpg *.jpeg *.gif *.webp)") + QStringLiteral(";;") + arrays : arrays;
    const auto paths = QFileDialog::getOpenFileNames(this, text("Import"), {}, filters);
    QList<SchemeArrayItem> imported;
    for (const auto &path : paths) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, windowTitle(), file.errorString());
            return;
        }
        const auto info = QFileInfo(path);
        if (imageProperty(type_) && info.suffix().compare("arr", Qt::CaseInsensitive) != 0) {
            QImageReader reader(&file);
            reader.setAutoTransform(true);
            const auto dimensions = reader.size();
            const auto image = dimensions.width() <= 1024 && dimensions.height() <= 1024 ? reader.read() : QImage();
            const auto encoded = encodePropertyImage(image, type_);
            if (image.isNull() || !encoded || image.width() > 1024 || image.height() > 1024) {
                QMessageBox::warning(this, windowTitle(), text("Could not import the image. Maximum size is 1024 × 1024."));
                return;
            }
            auto name = info.completeBaseName();
            name.replace(u'\'', u'’');
            if (!singleLine(name)) name = text("Item %1").arg(items_.size() + imported.size() + 1);
            imported.append({name, *encoded});
        } else {
            const auto parsed = decodeSchemeArray(decodePackageText(file.readAll()).trimmed());
            if (!parsed || !std::all_of(parsed->cbegin(), parsed->cend(), [this](const auto &item) {
                return singleLine(item.name) && validValue(item.value);
            })) {
                QMessageBox::warning(this, windowTitle(), text("Invalid HiAsm array file or incompatible item type."));
                return;
            }
            imported.append(*parsed);
        }
    }
    if (imported.isEmpty()) return;
    const auto selected = int(items_.size());
    items_.append(imported);
    refresh(selected);
}

void ArrayEditor::exportArray() {
    QFileDialog dialog(this, text("Export"), {}, text("HiAsm arrays (*.arr)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("arr"));
    if (dialog.exec() != QDialog::Accepted) return;
    QSaveFile file(dialog.selectedFiles().value(0));
    const auto bytes = (value() + u'\n').toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        QMessageBox::warning(this, windowTitle(), file.errorString());
}
}

std::optional<QString> editArrayProperty(QWidget *parent, int itemType, const QString &value, bool legacyColors) {
    auto items = decodeSchemeArray(value.isEmpty() ? QStringLiteral("[]") : value);
    if (!items) {
        QMessageBox::warning(parent, text("Array editor"), text("The saved array has an invalid format."));
        return std::nullopt;
    }
    ArrayEditor dialog(parent, itemType, std::move(*items), legacyColors);
    const auto original = dialog.value();
    if (dialog.exec() != QDialog::Accepted || dialog.value() == original) return std::nullopt;
    return dialog.value();
}
