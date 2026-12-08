#include "main_window.h"
#include "element_config.h"
#include "scheme_editor.h"

#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>
#include <algorithm>

namespace {
QString trPanels(const char *text) {
    return QCoreApplication::translate("MainWindow", text);
}

QString settingsGroup(const QString &pack) {
    return QStringLiteral("quickPanels/") + pack;
}
}

void HiasmQtMainWindow::createQuickPanelMenu() {
    auto *view = ui_.viewMenu;
    view->addSeparator();
    addQuickPanelAction_ = view->addAction(QIcon(":/hiasm/actions/qpan_add.png"), trPanels("Add panel"));
    addQuickPanelAction_->setObjectName("actionAddQuickPanel");
    quickPanelsMenu_ = view->addMenu(trPanels("Show panel"));
    quickPanelsMenu_->setObjectName("quickPanelsMenu");
    showQuickPanelsAction_ = view->addAction(trPanels("Show all panels"));
    showQuickPanelsAction_->setObjectName("actionShowAllQuickPanels");
    hideQuickPanelsAction_ = view->addAction(trPanels("Hide all panels"));
    hideQuickPanelsAction_->setObjectName("actionHideAllQuickPanels");
    connect(addQuickPanelAction_, &QAction::triggered, this, [this] { addQuickPanel(); });
    connect(showQuickPanelsAction_, &QAction::triggered, this, [this] { setQuickPanelsVisible(true); });
    connect(hideQuickPanelsAction_, &QAction::triggered, this, [this] { setQuickPanelsVisible(false); });
    updateQuickPanelActions();
}

void HiasmQtMainWindow::loadQuickPanels(const QString &pack) {
    if (pack == quickPanelPack_) return;
    for (const auto &panel : quickPanels_) {
        removeToolBar(panel.bar);
        panel.bar->deleteLater();
    }
    quickPanels_.clear();
    quickPanelPack_ = pack;
    if (!pack.isEmpty()) {
        QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, "HiAsm", "Studio");
        const int count = settings.beginReadArray(settingsGroup(pack));
        for (int i = 0; i < count; ++i) {
            settings.setArrayIndex(i);
            QuickPanel panel{settings.value("name").toString(), settings.value("elements").toStringList(),
                             settings.value("visible", true).toBool()};
            if (panel.name.isEmpty() || quickPanel(panel.name)) continue;
            panel.elements.removeDuplicates();
            quickPanels_.append(panel);
            createQuickPanelBar(quickPanels_.last());
        }
        settings.endArray();
    }
    updateQuickPanelMenu();
}

void HiasmQtMainWindow::saveQuickPanels() const {
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, "HiAsm", "Studio");
    const auto group = settingsGroup(quickPanelPack_);
    settings.remove(group);
    settings.beginWriteArray(group, int(quickPanels_.size()));
    for (int i = 0; i < quickPanels_.size(); ++i) {
        const auto &panel = quickPanels_.at(i);
        settings.setArrayIndex(i);
        settings.setValue("name", panel.name);
        settings.setValue("elements", panel.elements);
        settings.setValue("visible", panel.visible);
    }
    settings.endArray();
}

void HiasmQtMainWindow::updateQuickPanelMenu() {
    quickPanelsMenu_->clear();
    for (const auto &panel : quickPanels_) {
        auto label = panel.name;
        label.replace(u'&', QStringLiteral("&&"));
        auto *action = quickPanelsMenu_->addAction(label);
        action->setData(panel.name);
        action->setCheckable(true);
        connect(action, &QAction::triggered, this, [this, name = panel.name](bool checked) {
            setQuickPanelsVisible(checked, name);
        });
    }
    updateQuickPanelActions();
}

void HiasmQtMainWindow::updateQuickPanelActions() {
    addQuickPanelAction_->setEnabled(!quickPanelPack_.isEmpty());
    quickPanelsMenu_->setEnabled(!quickPanels_.isEmpty());
    bool hasVisible = false;
    bool hasHidden = false;
    const auto actions = quickPanelsMenu_->actions();
    for (qsizetype i = 0; i < quickPanels_.size(); ++i) {
        const bool visible = quickPanels_.at(i).visible;
        actions.at(i)->setChecked(visible);
        hasVisible |= visible;
        hasHidden |= !visible;
    }
    showQuickPanelsAction_->setEnabled(hasHidden);
    hideQuickPanelsAction_->setEnabled(hasVisible);
}

void HiasmQtMainWindow::setQuickPanelsVisible(bool visible, const QString &name) {
    bool changed = false;
    for (auto &panel : quickPanels_) {
        if ((!name.isEmpty() && panel.name != name) || panel.visible == visible) continue;
        panel.visible = visible;
        panel.bar->setVisible(visible);
        changed = true;
    }
    if (changed) saveQuickPanels();
    updateQuickPanelActions();
}

HiasmQtMainWindow::QuickPanel *HiasmQtMainWindow::quickPanel(const QString &name) {
    const auto found = std::find_if(quickPanels_.begin(), quickPanels_.end(), [&](const auto &panel) {
        return panel.name.compare(name, Qt::CaseInsensitive) == 0;
    });
    return found == quickPanels_.end() ? nullptr : &*found;
}

void HiasmQtMainWindow::addQuickPanel(const QStringList &elements) {
    const auto pack = quickPanelPack_;
    if (pack.isEmpty()) return;
    bool accepted = false;
    const auto name = QInputDialog::getText(this, trPanels("Add panel"), trPanels("Panel name"),
                                           QLineEdit::Normal, {}, &accepted).trimmed();
    if (!accepted || name.isEmpty() || pack != quickPanelPack_) return;
    if (quickPanel(name)) {
        QMessageBox::information(this, trPanels("Add panel"), trPanels("A panel with this name already exists."));
        return;
    }
    quickPanels_.append({name, elements});
    auto &panel = quickPanels_.last();
    panel.elements.removeDuplicates();
    createQuickPanelBar(panel);
    saveQuickPanels();
    updateQuickPanelMenu();
}

void HiasmQtMainWindow::createQuickPanelBar(QuickPanel &panel) {
    auto *bar = new QToolBar(panel.name, this);
    panel.bar = bar;
    bar->setObjectName(QStringLiteral("quickPanel_") + panel.name);
    bar->setIconSize(QSize(20, 20));
    bar->setFloatable(false);
    bar->setToolTip(panel.name);
    bar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(bar, &QWidget::customContextMenuRequested, this, [this, name = panel.name](const QPoint &pos) {
        showQuickPanelContextMenu(name, pos);
    });
    connect(bar->toggleViewAction(), &QAction::triggered, this, [this, name = panel.name](bool visible) {
        setQuickPanelsVisible(visible, name);
    });
    populateQuickPanelBar(panel);
    addToolBar(Qt::TopToolBarArea, bar);
    bar->setVisible(panel.visible);
}

void HiasmQtMainWindow::populateQuickPanelBar(QuickPanel &panel) {
    qDeleteAll(panel.bar->actions());
    const auto root = editorPackRoot(quickPanelPack_);
    for (const auto &name : panel.elements) {
        const auto icon = elementIcon(root, quickPanelPack_, name);
        auto *action = panel.bar->addAction(icon, name);
        action->setData(name);
        connect(action, &QAction::triggered, this, [this, pack = quickPanelPack_, name, icon] {
            if (quickPanelPack_ == pack) armPaletteElement(name, icon);
        });
    }
    if (panel.elements.isEmpty()) {
        auto *label = new QLabel(panel.name, panel.bar);
        label->setTextFormat(Qt::PlainText);
        label->setToolTip(trPanels("Use the Elements context menu to add items to this panel."));
        panel.bar->addWidget(label);
    }
}

void HiasmQtMainWindow::showPalettePanelMenu(const QPoint &position, const QStringList &elements) {
    const auto pack = quickPanelPack_;
    if (pack.isEmpty()) return;
    QMenu menu;
    auto *create = menu.addAction(addQuickPanelAction_->icon(), trPanels("Add panel"));
    QAction *createWithElements = nullptr;
    if (!elements.isEmpty()) {
        auto *destinations = menu.addMenu(trPanels("Add to panel"));
        createWithElements = destinations->addAction(trPanels("New panel…"));
        if (!quickPanels_.isEmpty()) destinations->addSeparator();
        for (const auto &panel : quickPanels_) {
            auto label = panel.name;
            auto *action = destinations->addAction(label.replace(u'&', QStringLiteral("&&")));
            action->setData(panel.name);
        }
    }
    auto *chosen = menu.exec(position);
    if (!chosen || pack != quickPanelPack_) return;
    if (chosen == create || chosen == createWithElements) {
        addQuickPanel(chosen == create ? QStringList{} : elements);
    } else if (auto *panel = quickPanel(chosen->data().toString())) {
        panel->elements.append(elements);
        panel->elements.removeDuplicates();
        populateQuickPanelBar(*panel);
        saveQuickPanels();
    }
}

void HiasmQtMainWindow::showQuickPanelContextMenu(const QString &name, const QPoint &position) {
    const auto pack = quickPanelPack_;
    const auto *panel = quickPanel(name);
    if (!panel) return;
    QMenu menu;
    const auto *elementAction = panel->bar->actionAt(position);
    const auto element = elementAction ? elementAction->data().toString() : QString();
    const auto *removeElement = element.isEmpty() ? nullptr : menu.addAction(trPanels("Remove from panel"));
    const auto *hide = menu.addAction(trPanels("Hide panel"));
    const auto *remove = menu.addAction(trPanels("Remove panel"));
    const auto *chosen = menu.exec(panel->bar->mapToGlobal(position));
    if (!chosen || pack != quickPanelPack_) return;
    if (chosen == hide) {
        setQuickPanelsVisible(false, name);
    } else if (auto *current = quickPanel(name)) {
        if (chosen == removeElement) {
            current->elements.removeAll(element);
            populateQuickPanelBar(*current);
        } else if (chosen == remove) {
            removeToolBar(current->bar);
            current->bar->deleteLater();
            quickPanels_.removeAt(current - quickPanels_.data());
            updateQuickPanelMenu();
        }
        saveQuickPanels();
    }
}

void HiasmQtMainWindow::armPaletteElement(const QString &name, const QIcon &icon) {
    if (auto *editor = currentEditor()) {
        if (editor->armPlacement(name, icon))
            statusBar()->showMessage(trPanels("Click the canvas to place %1.").arg(name), 5000);
        else if (editor->isFormView())
            statusBar()->showMessage(trPanels("%1 belongs on the scheme.").arg(name), 5000);
    }
}
