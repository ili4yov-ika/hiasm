#include "studio_tools.h"

#include "appearance.h"
#include "element_config.h"
#include "package_paths.h"
#include "project_manager_dialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>

namespace {
QString trElement(const char *text) { return QCoreApplication::translate("ElementEditor", text); }

bool writeDefinition(const QString &path, const QByteArray &bytes) {
    if (isInLegacyInstallation(path)) return false;
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

struct Definition {
    QString path;
    QStringList lines, saved;
    QString lineEnding = "\n";
    bool bom = false, windows1251 = false;

    bool load(const QString &source) {
        QFile input(source);
        if (!input.open(QIODevice::ReadOnly)) return false;
        const auto bytes = input.readAll();
        if (input.error() != QFileDevice::NoError || bytes.contains('\0')) return false;
        path = source;
        bom = bytes.startsWith("\xef\xbb\xbf");
        windows1251 = !bytes.isValidUtf8();
        lineEnding = bytes.contains("\r\n") ? "\r\n" : bytes.contains('\r') && !bytes.contains('\n') ? "\r" : "\n";
        auto text = decodePackageText(bytes);
        text.replace("\r\n", "\n").replace(u'\r', u'\n');
        lines = saved = text.split(u'\n');
        return true;
    }

    QPair<int, int> section(const QString &name) const {
        const auto heading = u'[' + name + u']';
        const auto isHeading = [](const QString &text) { return text.startsWith(u'[') && text.endsWith(u']'); };
        const int count = int(lines.size());
        for (int i = 0; i < count; ++i) {
            if (lines.at(i).trimmed().compare(heading, Qt::CaseInsensitive) != 0) continue;
            int end = i + 1;
            while (end < count && !isHeading(lines.at(end).trimmed())) ++end;
            return {i + 1, end};
        }
        return {-1, -1};
    }

    int ensureSection(const QString &name) {
        const auto existing = section(name);
        if (existing.first >= 0) {
            int end = existing.second;
            while (end > existing.first && lines.at(end - 1).isEmpty()) --end;
            return end;
        }
        if (lines.isEmpty() || !lines.last().isEmpty()) lines.append(QString());
        lines.append(u'[' + name + u']');
        lines.append(QString());
        return int(lines.size()) - 1;
    }

    int fieldIndex(const QString &group, const QString &key) const {
        const auto range = section(group);
        for (int i = range.first; i < range.second; ++i) {
            const auto &line = lines.at(i);
            const auto equals = line.indexOf(u'=');
            if (equals >= 0 && line.left(equals).trimmed().compare(key, Qt::CaseInsensitive) == 0) return i;
        }
        return -1;
    }

    QString value(const QString &group, const QString &key) const {
        const auto index = fieldIndex(group, key);
        return index < 0 ? QString() : lines.at(index).sliced(lines.at(index).indexOf(u'=') + 1);
    }

    void setValue(const QString &group, const QString &key, const QString &value) {
        const auto index = fieldIndex(group, key);
        if (index < 0) {
            if (!value.isEmpty()) lines.insert(ensureSection(group), key + u'=' + value);
        } else {
            auto &line = lines[index];
            line.truncate(line.indexOf(u'=') + 1);
            line += value;
        }
    }

    bool save(const QString &destination) {
        const auto text = lines.join(lineEnding);
        const auto encoded = windows1251 ? encodeWindows1251(text) : std::nullopt;
        auto bytes = encoded ? *encoded : text.toUtf8();
        if (bom || (windows1251 && !encoded)) bytes.prepend("\xef\xbb\xbf");
        if (!writeDefinition(destination, bytes)) return false;
        path = destination;
        saved = lines;
        return true;
    }
};

class MemberEditor final : public QGroupBox {
public:
    MemberEditor(Definition &document, bool property, QWidget *parent)
        : QGroupBox(trElement(property ? "Properties" : "Methods"), parent), document_(document),
          section_(property ? QStringLiteral("Property") : QStringLiteral("Methods")) {
        setObjectName(property ? "elementProperties" : "elementMethods");
        auto *columns = new QHBoxLayout(this);
        auto *left = new QVBoxLayout;
        auto *toolbar = new QHBoxLayout;
        auto *add = new QPushButton(trElement("Add"), this);
        auto *remove = new QPushButton(trElement("Delete"), this);
        toolbar->addWidget(add);
        toolbar->addWidget(remove);
        for (const int offset : {-1, 1}) {
            auto *b = new QPushButton(offset < 0 ? QStringLiteral("↑") : QStringLiteral("↓"), this);
            b->setMaximumWidth(30);
            toolbar->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, offset] { moveMember(offset); });
        }
        left->addLayout(toolbar);
        list_ = new QListWidget(this);
        list_->setObjectName(property ? "propertyMembers" : "methodMembers");
        list_->setMinimumWidth(145);
        left->addWidget(list_, 1);
        columns->addLayout(left, 1);

        auto *form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        name_ = new QLineEdit(this);
        name_->setObjectName("memberName");
        name_->setToolTip(trElement("Keep the optional flags at the start of the name (+, @, *)."));
        type_ = new QComboBox(this);
        type_->setEditable(true);
        type_->addItems(property ? QStringList{"1", "2", "3", "4", "5", "6", "7", "8", "11", "13", "14", "15", "20", "23"}
                                 : QStringList{"1", "2", "3", "4"});
        type_->setToolTip(property ? trElement("Numeric type used by HiAsm INI files.") :
                                    trElement("1 — work, 2 — event, 3 — variable, 4 — data."));
        value_ = new QLineEdit(this);
        tail_ = new QLineEdit(this);
        description_ = new QPlainTextEdit(this);
        description_->setObjectName("memberDescription");
        description_->setMinimumHeight(60);
        form->addRow(trElement("Name"), name_);
        form->addRow(trElement("Type"), type_);
        form->addRow(trElement(property ? "Default value" : "Data type"), value_);
        form->addRow(trElement(property ? "List" : "Additional values"), tail_);
        description_->setAccessibleName(trElement("Description"));
        form->addRow(description_);
        columns->addLayout(form, 2);
        connect(list_, &QListWidget::currentRowChanged, this, [this] { showMember(); });
        connect(add, &QPushButton::clicked, this, [this, property] {
            const auto position = document_.ensureSection(section_);
            QString name = property ? QStringLiteral("Property") : QStringLiteral("doWork");
            while (document_.fieldIndex(section_, name) >= 0) name += '1';
            document_.lines.insert(position, name + (property ? "=|2|" : "=|1|0"));
            reload(list_->count());
            name_->setFocus();
            name_->selectAll();
        });
        connect(remove, &QPushButton::clicked, this, [this] {
            const auto index = memberLine();
            if (index < 0) return;
            document_.lines.removeAt(index);
            reload(list_->currentRow());
        });
        connect(name_, &QLineEdit::textEdited, this, [this] { updateMember(); });
        connect(type_, &QComboBox::currentTextChanged, this, [this] { updateMember(); });
        connect(value_, &QLineEdit::textEdited, this, [this] { updateMember(); });
        connect(tail_, &QLineEdit::textEdited, this, [this] { updateMember(); });
        connect(description_, &QPlainTextEdit::textChanged, this, [this] { updateMember(); });
    }

    void reload(int select = 0) {
        const QSignalBlocker blocker(list_);
        list_->clear();
        const auto range = document_.section(section_);
        for (int i = range.first; i < range.second; ++i) {
            const auto line = document_.lines.at(i).trimmed();
            const auto equals = line.indexOf(u'=');
            if (equals < 1 || line.startsWith(u';') || line.startsWith(u'#')) continue;
            auto *item = new QListWidgetItem(line.left(equals), list_);
            item->setData(Qt::UserRole, i - range.first);
        }
        list_->setCurrentRow(qMin(select, list_->count() - 1));
        showMember();
    }

private:
    int memberLine(const QListWidgetItem *item = nullptr) const {
        if (!item) item = list_->currentItem();
        return item ? document_.section(section_).first + item->data(Qt::UserRole).toInt() : -1;
    }

    void showMember() {
        loading_ = true;
        const auto index = memberLine();
        const auto line = index < 0 ? QString() : document_.lines.at(index);
        const auto equals = line.indexOf(u'=');
        const auto fields = index < 0 ? QStringList() : line.sliced(equals + 1).split(u'|');
        name_->setText(index < 0 ? QString() : line.left(equals).trimmed());
        description_->setPlainText(fields.value(0));
        type_->setCurrentText(fields.value(1));
        value_->setText(fields.value(2));
        tail_->setText(fields.size() > 3 ? fields.sliced(3).join(u'|') : QString());
        for (QWidget *widget : QList<QWidget *>{name_, description_, type_, value_, tail_}) widget->setEnabled(index >= 0);
        loading_ = false;
    }

    void updateMember() {
        const auto index = memberLine();
        if (loading_ || index < 0) return;
        const auto key = name_->text().trimmed();
        if (key.isEmpty() || key.contains(u'=') || key.contains(u'|') || key.startsWith(u'[') || key.startsWith(u'#')) return;
        const auto original = document_.lines.at(index);
        const auto indent = original.indexOf(original.trimmed());
        const auto desc = description_->toPlainText().replace(u'\n', u' ').replace(u'|', u'/');
        const auto suffix = tail_->text().isEmpty() ? QString() : u'|' + tail_->text();
        document_.lines[index] = original.left(qMax<qsizetype>(0, indent)) + key + u'=' + desc + u'|' +
            type_->currentText().section(u'|', 0, 0) + u'|' + value_->text().section(u'|', 0, 0) + suffix;
        list_->currentItem()->setText(key);
    }

    void moveMember(int offset) {
        const auto row = list_->currentRow(), next = row + offset;
        if (row < 0 || next < 0 || next >= list_->count()) return;
        document_.lines.swapItemsAt(memberLine(), memberLine(list_->item(next)));
        reload(next);
    }

    Definition &document_;
    QString section_;
    QListWidget *list_;
    QLineEdit *name_, *value_, *tail_;
    QComboBox *type_;
    QPlainTextEdit *description_;
    bool loading_ = false;
};

class ElementDialog final : public QDialog {
public:
    ElementDialog(const QString &pack, const QString &element, QWidget *parent) : QDialog(parent) {
        setObjectName("elementDefinitionEditor");
        setWindowTitle(trElement("Element editor"));
        setWindowIcon(QIcon(studioLogoPath()));
        resize(910, 640);
        auto *layout = new QVBoxLayout(this);
        auto *columns = new QHBoxLayout;
        auto *metadata = new QWidget(this);
        metadata->setMaximumWidth(330);
        auto *left = new QVBoxLayout(metadata);
        left->setContentsMargins(0, 0, 0, 0);
        auto *tabs = new QGroupBox(trElement("Tabs"), this);
        auto *tabForm = new QFormLayout(tabs);
        names_ = new QComboBox(tabs);
        names_->setObjectName("elementDefinitionName");
        names_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        names_->setMinimumContentsLength(14);
        tabForm->addRow(trElement("Name"), names_);
        addField(*tabForm, "Type", "Tab", trElement("Tab"));
        addField(*tabForm, "Type", "Info", trElement("Hint"));
        left->addWidget(tabs);

        auto *about = new QGroupBox(trElement("About"), this);
        auto *aboutForm = new QFormLayout(about);
        addField(*aboutForm, "About", "Version", trElement("Version"));
        addField(*aboutForm, "About", "Author", trElement("Author"));
        addField(*aboutForm, "About", "Mail", trElement("E-mail"));
        left->addWidget(about);
        auto *type = new QGroupBox(trElement("Type"), this);
        auto *typeForm = new QFormLayout(type);
        addField(*typeForm, "Type", "Class", trElement("Class"));
        addField(*typeForm, "Type", "Inherit", trElement("Inherit"));
        addField(*typeForm, "Type", "Sub", trElement("Sub"));
        addField(*typeForm, "Type", "Interfaces", trElement("Interfaces"));
        left->addWidget(type);
        auto *edit = new QGroupBox(trElement("Edit"), this);
        auto *editForm = new QFormLayout(edit);
        addField(*editForm, "Edit", "Class", trElement("Class"));
        mappings_ = new QPlainTextEdit(edit);
        mappings_->setObjectName("elementEditMappings");
        editForm->addRow(mappings_);
        left->addWidget(edit, 1);
        connect(mappings_, &QPlainTextEdit::textChanged, this, [this] { updateMappings(); });
        auto *packRow = new QHBoxLayout;
        packs_ = new QComboBox(this);
        packs_->setObjectName("elementDefinitionPack");
        packs_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        packs_->setMinimumContentsLength(11);
        for (const auto &entry : ProjectManagerDialog::projectCatalog()) {
            const auto data = entry.toObject();
            const auto id = data.value("id").toString();
            packs_->addItem(id == "cpp" ? trElement("C++ package") : data.value("title").toString(), id);
        }
        packRow->addWidget(new QLabel(trElement("Package"), this));
        packRow->addWidget(packs_, 1);
        auto *script = new QPushButton(QStringLiteral("HIS"), this);
        script->setToolTip(trElement("Open element template"));
        packRow->addWidget(script);
        left->addLayout(packRow);
        columns->addWidget(metadata, 2);

        auto *right = new QVBoxLayout;
        properties_ = new MemberEditor(document_, true, this);
        methods_ = new MemberEditor(document_, false, this);
        right->addWidget(properties_, 1);
        right->addWidget(methods_, 1);
        columns->addLayout(right, 3);
        layout->addLayout(columns, 1);

        auto *buttons = new QDialogButtonBox(this);
        save_ = buttons->addButton(trElement("Save"), QDialogButtonBox::ActionRole);
        save_->setObjectName("saveElementDefinition");
        auto *load = buttons->addButton(trElement("Load"), QDialogButtonBox::ActionRole);
        load->setObjectName("loadElementDefinition");
        auto *reset = buttons->addButton(trElement("Reset"), QDialogButtonBox::ResetRole);
        auto *exportFile = buttons->addButton(trElement("Save as…"), QDialogButtonBox::ActionRole);
        auto *close = buttons->addButton(trElement("Close"), QDialogButtonBox::RejectRole);
        layout->addWidget(buttons);
        connect(close, &QPushButton::clicked, this, &ElementDialog::reject);
        connect(save_, &QPushButton::clicked, this, [this] { save(false); });
        connect(exportFile, &QPushButton::clicked, this, [this] { save(true); });
        connect(load, &QPushButton::clicked, this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, trElement("Load element"), {}, trElement("Element definitions (*.ini)"));
            if (!path.isEmpty() && discardChanges()) open(path);
        });
        connect(reset, &QPushButton::clicked, this, [this] {
            if (!discardChanges()) return;
            document_.lines = document_.saved;
            refresh();
        });
        connect(script, &QPushButton::clicked, this, [this] { showScript(); });
        connect(packs_, &QComboBox::activated, this, [this] {
            if (!discardChanges()) { packs_->setCurrentIndex(packIndex_); return; }
            choosePack({});
        });
        connect(names_, &QComboBox::activated, this, [this] {
            if (!discardChanges() || !open(names_->currentData().toString())) names_->setCurrentIndex(nameIndex_);
        });
        const auto index = packs_->findData(pack);
        packs_->setCurrentIndex(index >= 0 ? index : packs_->findData("cpp"));
        choosePack(element);
    }

    void reject() override { if (discardChanges()) QDialog::reject(); }
    bool saved() const { return saved_; }

private:
    void addField(QFormLayout &form, const QString &section, const QString &key, const QString &label) {
        auto *edit = new QLineEdit(this);
        edit->setObjectName(section + '/' + key);
        fields_.append({section, key, edit});
        form.addRow(label, edit);
        connect(edit, &QLineEdit::textEdited, this, [this, section, key](const QString &value) {
            document_.setValue(section, key, value);
        });
    }

    bool discardChanges() {
        return document_.lines == document_.saved || QMessageBox::question(this, windowTitle(),
            trElement("Discard unsaved changes?"), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
    }

    void choosePack(const QString &element) {
        packIndex_ = packs_->currentIndex();
        const auto pack = packs_->currentData().toString();
        const auto root = packageDirectory(editorPackRoot(pack), pack);
        names_->clear();
        if (!root.isEmpty()) {
            for (const auto &folder : {"conf", "user-elements"}) {
                const QDir directory(QDir(root).filePath(QString::fromLatin1(folder)));
                for (const auto &file : directory.entryInfoList({"*.ini"}, QDir::Files | QDir::Readable, QDir::Name))
                    names_->addItem(file.completeBaseName(), file.absoluteFilePath());
            }
        }
        for (const auto &name : packageExtensionNames(pack))
            names_->addItem(name, packageExtensionFile(pack, name, "element.ini"));
        auto index = names_->findText(element, Qt::MatchFixedString);
        if (index < 0 && pack == "cpp") index = names_->findText("MainForm");
        if (names_->count()) {
            names_->setCurrentIndex(qMax(0, index));
            if (open(names_->currentData().toString())) return;
        }
        nameIndex_ = -1;
        document_ = {};
        refresh();
    }

    bool open(const QString &path) {
        if (!document_.load(path)) {
            QMessageBox::warning(this, windowTitle(), trElement("Could not read the element definition."));
            return false;
        }
        nameIndex_ = names_->findData(path);
        names_->setCurrentIndex(nameIndex_);
        refresh();
        return true;
    }

    void refresh() {
        const bool loaded = !document_.path.isEmpty();
        for (const auto &[section, key, edit] : fields_) {
            edit->setEnabled(loaded);
            edit->setText(document_.value(section, key));
        }
        const QSignalBlocker blocker(mappings_);
        const auto edit = document_.section("Edit");
        const int classIndex = document_.fieldIndex("Edit", "Class");
        QStringList lines;
        for (int i = edit.first; i < edit.second; ++i)
            if (i != classIndex) lines.append(document_.lines.at(i));
        while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
        mappings_->setPlainText(lines.join(u'\n'));
        mappings_->setEnabled(loaded);
        save_->setEnabled(loaded);
        properties_->setEnabled(loaded);
        methods_->setEnabled(loaded);
        properties_->reload();
        methods_->reload();
        const auto name = nameIndex_ < 0 ? QFileInfo(document_.path).completeBaseName() : names_->currentText();
        setWindowTitle(loaded ? trElement("Element editor") + " — " + name : trElement("Element editor"));
    }

    void updateMappings() {
        const auto range = document_.section("Edit");
        const int classIndex = document_.fieldIndex("Edit", "Class");
        for (int i = range.second - 1; i >= qMax(0, range.first); --i)
            if (i != classIndex) document_.lines.removeAt(i);
        if (mappings_->toPlainText().isEmpty()) return;
        int index = document_.ensureSection("Edit");
        for (const auto &line : mappings_->toPlainText().split(u'\n')) {
            const auto key = line.section(u'=', 0, 0).trimmed();
            if (key.compare("Class", Qt::CaseInsensitive) != 0 && !line.trimmed().startsWith(u'['))
                document_.lines.insert(index++, line);
        }
        document_.lines.insert(index, QString());
    }

    void save(bool copy) {
        auto path = document_.path;
        if (path.isEmpty()) return;
        if (copy || isInLegacyInstallation(path) || !QFileInfo(path).isWritable()) {
            path = QFileDialog::getSaveFileName(this, trElement("Save element"), QFileInfo(path).fileName(),
                                                trElement("Element definitions (*.ini)"));
            if (path.isEmpty()) return;
            if (QFileInfo(path).suffix().isEmpty()) path += ".ini";
        }
        if (!document_.save(path)) {
            QMessageBox::warning(this, windowTitle(), trElement("Could not save the element definition. Choose a writable path outside HiAsm 4."));
            return;
        }
        saved_ = true;
        nameIndex_ = names_->findData(path);
        names_->setCurrentIndex(nameIndex_);
        refresh();
    }

    void showScript() {
        if (document_.path.isEmpty()) return;
        const QFileInfo definition(document_.path);
        const QDir code(definition.dir().filePath("../code"));
        const auto element = definition.completeBaseName();
        const auto package = packs_->currentData().toString();
        const auto authored = nameIndex_ >= 0 && document_.path == packageExtensionFile(package, names_->currentText(), "element.ini");
        auto path = authored ? packageExtensionFile(package, names_->currentText(), "template.hws") : code.filePath(element + ".hws");
        if (!QFileInfo::exists(path)) path = code.filePath("hi" + element + ".hws");
        if (!QFileInfo::exists(path)) path = code.filePath("hi" + element + ".pas");
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::information(this, windowTitle(), trElement("No template file for this element."));
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(QFileInfo(path).fileName());
        dialog.resize(690, 475);
        auto *layout = new QVBoxLayout(&dialog);
        auto *view = new QPlainTextEdit(decodePackageText(file.readAll()), &dialog);
        view->setReadOnly(true);
        layout->addWidget(view);
        auto *close = new QPushButton(trElement("Close"), &dialog);
        layout->addWidget(close, 0, Qt::AlignRight);
        connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
        dialog.exec();
    }

    struct Field { QString section, key; QLineEdit *edit; };
    QList<Field> fields_;
    Definition document_;
    QComboBox *packs_, *names_;
    QPlainTextEdit *mappings_;
    MemberEditor *properties_, *methods_;
    QPushButton *save_;
    int packIndex_ = -1, nameIndex_ = -1;
    bool saved_ = false;
};
}

bool editElementDefinition(QWidget *parent, const QString &pack, const QString &element) {
    ElementDialog dialog(pack, element, parent);
    dialog.exec();
    return dialog.saved();
}
