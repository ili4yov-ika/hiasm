#include "studio_tools.h"

#include "appearance.h"
#include "legacy_build.h"
#include "package_paths.h"
#include "project_manager_dialog.h"
#include "scheme_editor.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTreeWidget>
#include <QUuid>
#include <algorithm>

namespace {
QString trTools(const char *text) { return QCoreApplication::translate("StudioTools", text); }

void setupDialog(QDialog &dialog, const char *name, const QString &title, const QSize &size = {}) {
    dialog.setObjectName(QString::fromLatin1(name));
    dialog.setWindowIcon(QIcon(studioLogoPath()));
    dialog.setWindowTitle(title);
    if (size.isValid()) dialog.resize(size);
}

QDialogButtonBox *dialogButtons(QDialog &dialog, QDialogButtonBox::StandardButtons flags, const QString &help = {}) {
    auto *buttons = new QDialogButtonBox(flags, &dialog);
    const QPair<QDialogButtonBox::StandardButton, QString> labels[] = {
        {QDialogButtonBox::Ok, trTools("OK")}, {QDialogButtonBox::Cancel, trTools("Cancel")},
        {QDialogButtonBox::Close, trTools("Close")}, {QDialogButtonBox::Help, trTools("Help")}
    };
    for (const auto &[button, label] : labels)
        if (auto *widget = buttons->button(button)) widget->setText(label);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (!help.isEmpty()) QObject::connect(buttons, &QDialogButtonBox::helpRequested, &dialog, [&dialog, help] {
        QMessageBox::information(&dialog, dialog.windowTitle(), help);
    });
    return buttons;
}

bool exportJson(QDialog &dialog, const QVariantMap &values) {
    const auto path = QFileDialog::getSaveFileName(&dialog, trTools("Export"), {}, trTools("JSON files (*.json)"));
    if (path.isEmpty()) return false;
    const auto destination = path.endsWith(".json", Qt::CaseInsensitive) ? path : path + ".json";
    if (isInLegacyInstallation(destination)) {
        QMessageBox::warning(&dialog, dialog.windowTitle(), trTools("Choose a path outside HiAsm 4."));
        return false;
    }
    QSaveFile file(destination);
    const auto bytes = QJsonDocument(QJsonObject::fromVariantMap(values)).toJson();
    if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit()) return true;
    QMessageBox::warning(&dialog, dialog.windowTitle(), file.errorString());
    return false;
}

std::optional<QVariantMap> importJson(QDialog &dialog) {
    const auto path = QFileDialog::getOpenFileName(&dialog, trTools("Import"), {}, trTools("JSON files (*.json)"));
    if (path.isEmpty()) return {};
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const auto document = QJsonDocument::fromJson(file.readAll());
        if (document.isObject()) return document.object().toVariantMap();
    }
    QMessageBox::warning(&dialog, dialog.windowTitle(), trTools("Could not read the JSON file."));
    return {};
}

QString actionLabel(QAction *action) {
    auto label = action->text();
    label.remove(u'&');
    return label;
}

QList<QPair<QString, QString>> packageChoices() {
    QList<QPair<QString, QString>> choices;
    for (const auto &entry : ProjectManagerDialog::projectCatalog()) {
        const auto pack = entry.toObject();
        const auto id = pack.value("id").toString();
        choices.append({id, id == "cpp" ? trTools("C++ package") : pack.value("title").toString()});
    }
    return choices;
}
}

QSettings studioSettings() { return QSettings(QSettings::defaultFormat(), QSettings::UserScope, "HiAsm", "Studio"); }

QString compilerSelection(const QString &pack) { return studioSettings().value("build/packCompiler/" + pack).toString(); }

void setCompilerSelection(const QString &pack, const QString &id) {
    studioSettings().setValue("build/packCompiler/" + pack, id);
}

QList<CompilerProfile> nativeCompilerProfiles() {
    auto settings = studioSettings();
    QList<CompilerProfile> profiles{{"native", trTools("Qt toolchain"), "cpp", settings.value("build/compiler").toString(),
                                     settings.value("build/compilerFlags").toString(), {}, true}};
    for (const auto &entry : settings.value("build/nativeProfiles").toList()) {
        const auto values = entry.toMap();
        profiles.append({values.value("id").toString(), values.value("name").toString(), "cpp",
                         values.value("program").toString(), values.value("arguments").toString(), {}});
    }
    return profiles;
}

QList<CompilerProfile> packageCompilerProfiles(const QString &pack) {
    if (pack.isEmpty()) return {};
    if (pack == "fasm2" && !nativeFasm2Package().isEmpty()) return {{{}, QStringLiteral("RTCG / FASM2"), "asm", {}, {}, {}, true}};
    if (pack == "web" || pack == "modules") return {{{}, trTools("Native RTCG generator"), {}, {}, {}, {}, true}};
    auto profiles = pack == "cpp" || pack == "_base" ? nativeCompilerProfiles() : legacyCompilerProfiles(pack);
    const auto selected = compilerSelection(pack);
    if (std::any_of(profiles.cbegin(), profiles.cend(), [&](const auto &profile) { return profile.id == selected; }))
        for (auto &profile : profiles) profile.active = profile.id == selected;
    return profiles;
}

CompilerProfile selectedNativeCompiler(const QString &pack) {
    const auto profiles = nativeCompilerProfiles();
    const auto id = compilerSelection(pack);
    for (const auto &profile : profiles)
        if (profile.id == id) return profile;
    return profiles.first();
}

void saveCompilerProfile(const CompilerProfile &profile) {
    auto settings = studioSettings();
    if (!profile.installation.isEmpty()) {
        auto overrides = settings.value("build/legacyOverrides").toMap();
        overrides.insert(profile.id, QVariantMap{{"extension", profile.extension}, {"program", profile.program},
                                                 {"arguments", profile.arguments}});
        settings.setValue("build/legacyOverrides", overrides);
    } else if (profile.id == "native") {
        settings.setValue("build/compiler", profile.program);
        settings.setValue("build/compilerFlags", profile.arguments);
    } else {
        auto profiles = settings.value("build/nativeProfiles").toList();
        const QVariantMap row{{"id", profile.id}, {"name", profile.name}, {"program", profile.program},
                              {"arguments", profile.arguments}};
        const auto existing = std::find_if(profiles.begin(), profiles.end(), [&](const auto &item) {
            return item.toMap().value("id") == profile.id;
        });
        if (existing == profiles.end()) profiles.append(row);
        else *existing = row;
        settings.setValue("build/nativeProfiles", profiles);
    }
}

bool editStudioPreferences(QWidget *parent) {
    QDialog dialog(parent);
    setupDialog(dialog, "studioPreferences", trTools("Environment settings"), {700, 440});
    auto *layout = new QVBoxLayout(&dialog);
    auto *body = new QHBoxLayout;
    auto *categories = new QListWidget(&dialog);
    categories->setObjectName("settingsCategories");
    categories->setMaximumWidth(180);
    categories->addItems({trTools("General"), trTools("Editor"), trTools("Code editor"), trTools("Interface"),
                          trTools("Integration"), trTools("Debugging"), trTools("User")});
    body->addWidget(categories);
    auto *right = new QVBoxLayout;
    auto *tree = new QTreeWidget(&dialog);
    tree->setObjectName("settingsValues");
    tree->setHeaderLabels({trTools("Setting"), trTools("Value")});
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    tree->setColumnWidth(1, 175);
    right->addWidget(tree, 1);
    auto *description = new QLabel(&dialog);
    description->setWordWrap(true);
    description->setMinimumHeight(44);
    right->addWidget(description);
    body->addLayout(right, 1);
    layout->addLayout(body, 1);

    struct Field { int category; QString key, label; QVariant initial; QString description; int min = 0, max = 100; };
    const QList<Field> fields{
        {0, "general/autosaveMinutes", trTools("Autosave interval (min)"), 0, trTools("Save modified named schemes periodically. Zero disables autosave."), 0, 120},
        {0, "general/restoreDocuments", trTools("Restore open documents"), false, trTools("Reopen saved documents from the last session.")},
        {0, "general/restoreActive", trTools("Restore active tab"), true, trTools("Select the last active document when restoring a session.")},
        {1, "editor/initialZoom", trTools("Initial zoom (%)"), 100, trTools("Set the starting scale of newly opened diagrams."), 30, 400},
        {1, "editor/grid", trTools("Show diagram grid"), true, trTools("Show dots behind the scheme elements.")},
        {2, "source/wrap", trTools("Wrap long lines"), false, trTools("Wrap source lines at the right edge of the editor.")},
        {2, "source/fontSize", trTools("Source font size"), 0, trTools("Zero uses the default font size."), 0, 40},
        {3, "appearance/theme", trTools("Theme"), "system", trTools("Set the application colours.")},
        {4, "integration/projectTerminal", trTools("Start terminal in project directory"), true, trTools("Use the active scheme folder when opening a shell.")},
        {5, "debug/animationMs", trTools("Animation delay (ms)"), 180, trTools("Delay between highlighted transitions."), 20, 2000},
        {6, "user/name", trTools("Author"), QString(), trTools("Default author for new element definitions.")},
        {6, "user/email", trTools("E-mail"), QString(), trTools("Default e-mail for new element definitions.")}
    };
    auto settings = studioSettings();
    QVariantMap values;
    for (const auto &field : fields) values.insert(field.key, settings.value(field.key, field.initial));
    auto *bottom = new QHBoxLayout;
    auto *language = new QComboBox(&dialog);
    language->setObjectName("studioLanguage");
    language->addItem(QStringLiteral("Русский"), "ru");
    language->addItem(QStringLiteral("English"), "en");
    language->setToolTip(trTools("Interface language after restart"));
    language->setCurrentIndex(settings.value("appearance/language", "ru") == "en" ? 1 : 0);
    bottom->addWidget(language);
    auto *reset = new QPushButton(trTools("Defaults"), &dialog);
    bottom->addWidget(reset);
    bottom->addStretch();
    auto *output = new QPushButton(trTools("Export"), &dialog);
    auto *input = new QPushButton(trTools("Import"), &dialog);
    bottom->addWidget(output);
    bottom->addWidget(input);
    bottom->addWidget(dialogButtons(dialog, QDialogButtonBox::Help | QDialogButtonBox::Cancel | QDialogButtonBox::Ok,
        trTools("Changes apply after clicking OK. The interface language changes on the next start.")));
    layout->addLayout(bottom);

    const auto showCategory = [&] {
        tree->clear();
        description->clear();
        QTreeWidgetItem *general = categories->currentRow() == 0 ? new QTreeWidgetItem(tree, {trTools("Autosave and session")}) : nullptr;
        for (const auto &field : fields) {
            if (field.category != categories->currentRow()) continue;
            auto *row = general ? new QTreeWidgetItem(general, {field.label}) : new QTreeWidgetItem(tree, {field.label});
            row->setData(0, Qt::UserRole, field.description);
            const auto value = values.value(field.key);
            QWidget *control;
            if (field.key == "appearance/theme") {
                auto *combo = new QComboBox(tree);
                combo->addItem(trTools("Follow system"), "system");
                combo->addItem(trTools("Light"), "light");
                combo->addItem(trTools("Dark"), "dark");
                combo->setCurrentIndex(qMax(0, combo->findData(value)));
                QObject::connect(combo, &QComboBox::currentIndexChanged, &dialog, [&, combo, key = field.key] { values[key] = combo->currentData(); });
                control = combo;
            } else if (field.initial.metaType().id() == QMetaType::Bool) {
                auto *check = new QCheckBox(tree);
                check->setChecked(value.toBool());
                QObject::connect(check, &QCheckBox::toggled, &dialog, [&, key = field.key](bool checked) { values[key] = checked; });
                control = check;
            } else if (field.initial.metaType().id() == QMetaType::Int) {
                auto *number = new QSpinBox(tree);
                number->setRange(field.min, field.max);
                number->setValue(value.toInt());
                QObject::connect(number, &QSpinBox::valueChanged, &dialog, [&, key = field.key](int v) { values[key] = v; });
                control = number;
            } else {
                auto *text = new QLineEdit(value.toString(), tree);
                QObject::connect(text, &QLineEdit::textChanged, &dialog, [&, key = field.key](const QString &v) { values[key] = v; });
                control = text;
            }
            control->setObjectName(field.key);
            control->setAccessibleName(field.label);
            control->setToolTip(field.description);
            tree->setItemWidget(row, 1, control);
        }
        if (general) general->setExpanded(true);
        tree->setCurrentItem(general ? general->child(0) : tree->topLevelItem(0));
    };
    QObject::connect(categories, &QListWidget::currentRowChanged, &dialog, showCategory);
    QObject::connect(tree, &QTreeWidget::currentItemChanged, &dialog, [description](QTreeWidgetItem *item) {
        description->setText(item ? item->data(0, Qt::UserRole).toString() : QString());
    });
    QObject::connect(reset, &QPushButton::clicked, &dialog, [&] {
        for (const auto &field : fields) values[field.key] = field.initial;
        language->setCurrentIndex(0);
        showCategory();
    });
    QObject::connect(output, &QPushButton::clicked, &dialog, [&] {
        auto exported = values;
        exported.insert("appearance/language", language->currentData());
        exportJson(dialog, exported);
    });
    QObject::connect(input, &QPushButton::clicked, &dialog, [&] {
        const auto imported = importJson(dialog);
        if (!imported) return;
        for (const auto &field : fields) {
            auto value = imported->value(field.key);
            if (!value.isValid() || !value.convert(field.initial.metaType())) continue;
            if (value.metaType().id() == QMetaType::Int) value = qBound(field.min, value.toInt(), field.max);
            if (field.key == "appearance/theme" && !QStringList{"dark", "light", "system"}.contains(value.toString())) continue;
            values[field.key] = value;
        }
        if (const int index = language->findData(imported->value("appearance/language")); index >= 0) language->setCurrentIndex(index);
        showCategory();
    });
    categories->setCurrentRow(0);
    if (dialog.exec() != QDialog::Accepted) return false;
    for (auto it = values.cbegin(); it != values.cend(); ++it) settings.setValue(it.key(), it.value());
    settings.setValue("appearance/language", language->currentData());
    return true;
}

bool editCommandLayouts(QWidget *parent, const QList<CommandTarget> &targets, const CommandActions &actions,
                        const CommandLayouts &defaults, CommandLayouts &layouts) {
    QDialog dialog(parent);
    setupDialog(dialog, "commandEditor", trTools("Command editor"), {690, 456});
    auto *root = new QVBoxLayout(&dialog);
    auto *group = new QGroupBox(trTools("Command lists"), &dialog);
    root->addWidget(group, 1);
    auto *columns = new QHBoxLayout(group);
    auto *available = new QListWidget(group);
    available->setObjectName("availableCommands");
    available->setMinimumWidth(190);
    const auto addItem = [&](QListWidget *list, const QString &id) {
        auto *action = actions.value(id);
        if (id != "-" && !action) return;
        auto *item = new QListWidgetItem(action ? action->icon() : QIcon{},
                                         action ? actionLabel(action) : QStringLiteral("-"), list);
        item->setData(Qt::UserRole, id);
    };
    addItem(available, "-");
    auto sorted = actions.keys();
    std::sort(sorted.begin(), sorted.end(), [&](const QString &a, const QString &b) {
        return actionLabel(actions.value(a)).localeAwareCompare(actionLabel(actions.value(b))) < 0;
    });
    for (const auto &id : sorted) addItem(available, id);
    columns->addWidget(available, 2);
    auto *arrows = new QVBoxLayout;
    arrows->addStretch();
    auto *insert = new QPushButton(QStringLiteral(">>"), group);
    insert->setObjectName("insertCommand");
    insert->setToolTip(trTools("Add command"));
    arrows->addWidget(insert);
    auto *remove = new QPushButton(QStringLiteral("<<"), group);
    remove->setToolTip(trTools("Remove command"));
    arrows->addWidget(remove);
    arrows->addStretch(2);
    columns->addLayout(arrows);
    auto *right = new QVBoxLayout;
    auto *target = new QComboBox(group);
    target->setObjectName("commandLayoutTarget");
    target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    target->setMinimumContentsLength(24);
    for (const auto &entry : targets) target->addItem(entry.title, entry.id);
    auto *chosen = new QListWidget(group);
    chosen->setObjectName("layoutCommands");
    right->addWidget(target);
    right->addWidget(chosen, 1);
    auto *bar = new QHBoxLayout;
    right->addLayout(bar);
    columns->addLayout(right, 3);
    root->addWidget(dialogButtons(dialog, QDialogButtonBox::Help | QDialogButtonBox::Cancel | QDialogButtonBox::Ok,
        trTools("Choose a menu or toolbar, add commands and arrange their order. Changes apply after clicking OK.")));

    auto edited = layouts;
    const auto key = [target] { return target->currentData().toString(); };
    const auto showLayout = [&] {
        chosen->clear();
        for (const auto &id : edited.value(key(), defaults.value(key()))) addItem(chosen, id);
        if (chosen->count()) chosen->setCurrentRow(0);
    };
    const auto save = [&] {
        QStringList ids;
        for (int row = 0; row < chosen->count(); ++row) ids.append(chosen->item(row)->data(Qt::UserRole).toString());
        edited[key()] = ids;
    };
    QObject::connect(target, &QComboBox::currentIndexChanged, &dialog, showLayout);
    const auto add = [&] {
        auto *item = available->currentItem();
        if (!item) return;
        const auto id = item->data(Qt::UserRole).toString();
        if (id != "-") {
            for (int i = 0; i < chosen->count(); ++i) {
                if (chosen->item(i)->data(Qt::UserRole) != id) continue;
                chosen->setCurrentRow(i);
                return;
            }
        }
        addItem(chosen, id);
        chosen->setCurrentRow(chosen->count() - 1);
        save();
    };
    QObject::connect(insert, &QPushButton::clicked, &dialog, add);
    QObject::connect(available, &QListWidget::itemDoubleClicked, &dialog, add);
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        delete chosen->takeItem(chosen->currentRow());
        save();
    });
    for (const int offset : {-1, 1}) {
        auto *move = new QPushButton(offset < 0 ? QStringLiteral("↑") : QStringLiteral("↓"), group);
        move->setToolTip(offset < 0 ? trTools("Move up") : trTools("Move down"));
        move->setMaximumWidth(34);
        bar->addWidget(move);
        QObject::connect(move, &QPushButton::clicked, &dialog, [&, offset] {
            const int row = chosen->currentRow(), next = row + offset;
            if (row < 0 || next < 0 || next >= chosen->count()) return;
            auto *item = chosen->takeItem(row);
            chosen->insertItem(next, item);
            chosen->setCurrentRow(next);
            save();
        });
    }
    auto *reset = new QPushButton(trTools("Defaults"), group);
    auto *saveFile = new QPushButton(trTools("Export"), group);
    auto *loadFile = new QPushButton(trTools("Import"), group);
    bar->addWidget(reset);
    bar->addStretch();
    bar->addWidget(saveFile);
    bar->addWidget(loadFile);
    QObject::connect(reset, &QPushButton::clicked, &dialog, [&] { edited.remove(key()); showLayout(); });
    QObject::connect(saveFile, &QPushButton::clicked, &dialog, [&] {
        QVariantMap data;
        for (const auto &entry : targets) data.insert(entry.id, edited.value(entry.id, defaults.value(entry.id)));
        exportJson(dialog, data);
    });
    QObject::connect(loadFile, &QPushButton::clicked, &dialog, [&] {
        const auto data = importJson(dialog);
        if (!data) return;
        for (const auto &entry : targets) {
            auto values = data->value(entry.id);
            if (!values.isValid() || !values.convert(QMetaType::fromType<QStringList>())) continue;
            QStringList ids;
            for (const auto &id : values.toStringList())
                if (id == "-" || (actions.contains(id) && !ids.contains(id))) ids.append(id);
            edited.insert(entry.id, ids);
        }
        showLayout();
    });
    available->setCurrentRow(0);
    showLayout();
    if (dialog.exec() != QDialog::Accepted) return false;
    layouts = edited;
    return true;
}

bool editCompilerProfiles(QWidget *parent, const QString &pack) {
    QDialog dialog(parent);
    setupDialog(dialog, "compilerSettings", trTools("Compiler settings"), {620, 340});
    auto profiles = nativeCompilerProfiles();
    for (const auto &[id, label] : packageChoices()) {
        for (const auto &candidate : legacyCompilerProfiles(id)) {
            if (std::none_of(profiles.cbegin(), profiles.cend(), [&](const auto &profile) { return profile.id == candidate.id; }))
                profiles.append(candidate);
        }
    }
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QGridLayout;
    auto *selector = new QComboBox(&dialog);
    selector->setObjectName("compilerProfile");
    auto *extension = new QLineEdit(&dialog);
    extension->setObjectName("compilerExtension");
    extension->setMaximumWidth(80);
    auto *program = new QLineEdit(&dialog);
    program->setObjectName("compilerProgram");
    program->setPlaceholderText(trTools("Automatic"));
    auto *browse = new QPushButton(QStringLiteral("…"), &dialog);
    browse->setToolTip(trTools("Browse..."));
    browse->setMaximumWidth(36);
    form->addWidget(new QLabel(trTools("Compiler"), &dialog), 0, 0);
    form->addWidget(new QLabel(trTools("Extension"), &dialog), 0, 1);
    form->addWidget(new QLabel(trTools("Path"), &dialog), 0, 2);
    form->addWidget(selector, 1, 0);
    form->addWidget(extension, 1, 1);
    form->addWidget(program, 1, 2);
    form->addWidget(browse, 1, 3);
    form->setColumnStretch(2, 1);
    layout->addLayout(form);
    auto *command = new QGroupBox(trTools("Command line"), &dialog);
    auto *commandLayout = new QVBoxLayout(command);
    auto *arguments = new QPlainTextEdit(command);
    arguments->setObjectName("compilerArguments");
    commandLayout->addWidget(arguments);
    auto *hint = new QLabel(command);
    hint->setWordWrap(true);
    commandLayout->addWidget(hint);
    layout->addWidget(command, 1);
    auto *buttons = dialogButtons(dialog, QDialogButtonBox::Help | QDialogButtonBox::Close,
        trTools("Save a compiler profile here. Choose which profile a package uses in Tools → Packages."));
    auto *add = buttons->addButton(trTools("Add"), QDialogButtonBox::ActionRole);
    add->setObjectName("addCompilerProfile");
    auto *save = buttons->addButton(trTools("Save"), QDialogButtonBox::ActionRole);
    save->setObjectName("saveCompilerProfile");
    layout->addWidget(buttons);

    const auto showProfile = [&] {
        const auto &profile = profiles.at(selector->currentIndex());
        extension->setText(profile.extension);
        extension->setReadOnly(profile.installation.isEmpty());
        program->setText(profile.program);
        arguments->setPlainText(profile.arguments);
        hint->setText(profile.installation.isEmpty() ? trTools("Additional flags passed to the C++ compiler by CMake.") :
            trTools("HiAsm 4 macros: %fname%, %oname%, %opath%, %upath%, %curdir%. Changes are stored in HiAsm Studio."));
    };
    for (const auto &profile : profiles) selector->addItem(profile.name, profile.id);
    selector->setCurrentIndex(qMax(0, selector->findData(compilerSelection(pack))));
    showProfile();
    QObject::connect(selector, &QComboBox::currentIndexChanged, &dialog, showProfile);
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, trTools("Compiler"), program->text());
        if (!path.isEmpty()) program->setText(path);
    });
    bool saved = false;
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        bool accepted = false;
        const auto name = QInputDialog::getText(&dialog, trTools("Add compiler"), trTools("Name"),
                                                QLineEdit::Normal, {}, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        profiles.append({QUuid::createUuid().toString(QUuid::WithoutBraces), name, "cpp", {}, {}, {}});
        selector->addItem(name, profiles.last().id);
        selector->setCurrentIndex(selector->count() - 1);
    });
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        auto &profile = profiles[selector->currentIndex()];
        const auto ext = extension->text().trimmed();
        if (!QRegularExpression(QStringLiteral("^[A-Za-z0-9]{1,16}$")).match(ext).hasMatch() ||
            (!profile.installation.isEmpty() && program->text().trimmed().isEmpty())) {
            QMessageBox::warning(&dialog, dialog.windowTitle(), trTools("Enter a valid extension and compiler path."));
            return;
        }
        profile.extension = ext;
        profile.program = program->text().trimmed();
        profile.arguments = arguments->toPlainText().trimmed();
        saveCompilerProfile(profile);
        saved = true;
    });
    dialog.exec();
    return saved;
}

bool editPackageCompilers(QWidget *parent, const QString &pack) {
    QDialog dialog(parent);
    setupDialog(dialog, "packageCompilerSettings", trTools("Projects"), {330, 350});
    auto *layout = new QVBoxLayout(&dialog);
    auto *packages = new QComboBox(&dialog);
    packages->setObjectName("packageSelector");
    for (const auto &[id, name] : packageChoices()) packages->addItem(name, id);
    auto *profiles = new QListWidget(&dialog);
    profiles->setObjectName("packageCompilers");
    layout->addWidget(packages);
    layout->addWidget(profiles, 1);
    layout->addWidget(dialogButtons(dialog, QDialogButtonBox::Ok | QDialogButtonBox::Cancel));
    QHash<QString, QString> selected;
    const auto showProfiles = [&] {
        const QSignalBlocker blocker(profiles);
        profiles->clear();
        const auto id = packages->currentData().toString();
        const auto saved = selected.value(id, compilerSelection(id));
        const auto addChoice = [&](const QString &label, const QString &key, bool checked, bool editable = true) {
            auto *item = new QListWidgetItem(label, profiles);
            item->setData(Qt::UserRole, key);
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
            if (!editable) item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        };
        if (id == "fasm2" && !nativeFasm2Package().isEmpty()) {
            addChoice(QStringLiteral("RTCG / FASM2"), {}, true, false);
        } else if (id == "web" || id == "modules") {
            addChoice(trTools("Native RTCG generator"), {}, true, false);
        } else if (id == "cpp" || id == "_base") {
            const auto list = nativeCompilerProfiles();
            auto choice = saved;
            if (std::none_of(list.cbegin(), list.cend(), [&](const auto &profile) { return profile.id == saved; })) choice = "native";
            for (const auto &profile : list) addChoice(profile.name, profile.id, profile.id == choice);
        } else {
            const auto list = legacyCompilerProfiles(id);
            const auto found = std::any_of(list.cbegin(), list.cend(), [&](const auto &profile) { return profile.id == saved; });
            addChoice(trTools("Package default"), {}, !found);
            for (const auto &profile : list) addChoice(profile.name, profile.id, profile.id == saved);
        }
    };
    QObject::connect(packages, &QComboBox::currentIndexChanged, &dialog, showProfiles);
    QObject::connect(profiles, &QListWidget::itemChanged, &dialog, [&](QListWidgetItem *item) {
        const QSignalBlocker blocker(profiles);
        item->setCheckState(Qt::Checked);
        for (int i = 0; i < profiles->count(); ++i)
            if (profiles->item(i) != item) profiles->item(i)->setCheckState(Qt::Unchecked);
        selected[packages->currentData().toString()] = item->data(Qt::UserRole).toString();
    });
    const auto current = packages->findData(pack);
    packages->setCurrentIndex(current < 0 ? packages->findData("cpp") : current);
    showProfiles();
    if (dialog.exec() != QDialog::Accepted) return false;
    for (auto it = selected.cbegin(); it != selected.cend(); ++it) setCompilerSelection(it.key(), it.value());
    return true;
}

void showSchemeStatistics(QWidget *parent, const SchemeEditor &editor) {
    const auto diagram = readSchemeDiagram(editor.source());
    if (diagram.errorLine) {
        QMessageBox::warning(parent, trTools("Scheme statistics"), trTools("Invalid scheme at line %1.").arg(diagram.errorLine));
        return;
    }
    qsizetype elements = 0, containers = 0, system = 0, linked = 0, points = 0;
    for (const auto &layer : diagram.layers) {
        elements += layer.elements.size();
        for (const auto &item : layer.elements) {
            containers += item.child >= 0;
            system += item.name.startsWith("hc", Qt::CaseInsensitive) || item.name.startsWith("EditMulti") || item.name == "EditPolyMulti";
            linked += item.linkOwner.has_value();
        }
        QSet<QPair<int, QString>> connected;
        for (const auto &wire : layer.connections) {
            connected.insert({layer.elements.at(wire.source).id, wire.sourcePoint.toCaseFolded()});
            connected.insert({wire.targetId, wire.targetPoint.toCaseFolded()});
        }
        points += connected.size();
    }
    const auto *current = editor.currentLayerIndex() < diagram.layers.size() ? &diagram.layers.at(editor.currentLayerIndex()) : nullptr;
    const QPair<QString, qsizetype> rows[] = {{trTools("Total elements"), elements},
        {trTools("In current container"), current ? current->elements.size() : 0}, {trTools("Total containers"), containers},
        {trTools("Environment elements"), system}, {trTools("Linked instances"), linked}, {trTools("Connected points"), points}};
    QDialog dialog(parent);
    setupDialog(dialog, "schemeStatistics", trTools("Scheme statistics"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    QStringList text;
    for (const auto &[label, count] : rows) {
        auto *value = new QLabel(QString::number(count), &dialog);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(label, value);
        text.append(label + u'\t' + value->text());
    }
    layout->addLayout(form);
    auto *buttons = dialogButtons(dialog, QDialogButtonBox::Close);
    auto *copy = buttons->addButton(trTools("Copy"), QDialogButtonBox::ActionRole);
    copy->setObjectName("copySchemeStatistics");
    QObject::connect(copy, &QPushButton::clicked, &dialog, [&] { QApplication::clipboard()->setText(text.join(u'\n')); });
    layout->addWidget(buttons);
    dialog.exec();
}
