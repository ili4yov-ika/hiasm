#include "scheme_editor.h"
#include "element_config.h"
#include "package_paths.h"
#include "project_type.h"
#include "studio_tools.h"
#include "../RTCG/CGTShare.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QGraphicsItem>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>

namespace {
const auto linkMimeType = QStringLiteral("application/x-hiasm-linked-element");

QString trEdit(const char *text) {
    return QCoreApplication::translate("SchemeEditor", text);
}

using Edits = QList<QPair<SchemeTextSpan, QString>>;

void sortEdits(Edits &edits) {
    std::stable_sort(edits.begin(), edits.end(), [](const auto &a, const auto &b) {
        return a.first.start > b.first.start;
    });
}

QString editedText(QString text, Edits edits, qsizetype offset = 0) {
    sortEdits(edits);
    for (const auto &[span, value] : edits) text.replace(span.start - offset, span.length, value);
    return text;
}

void editProperty(Edits &edits, const SchemeElement &element, const QString &name, const QString &value) {
    const int index = element.propertyIndex(name);
    if (index < 0) {
        edits.append({{element.bodyEnd, 0}, " " + name + '=' + value + '\n'});
    } else if (element.properties.at(index).second != value) {
        edits.append({element.propertyValues.at(index), value});
    }
}

QString withNewline(QString text) {
    if (!text.isEmpty() && !text.endsWith(u'\n')) text += u'\n';
    return text;
}

QString declaration(const QString &source, const SchemeElement &element, const Edits &edits = {}) {
    const auto &span = element.declaration;
    return withNewline(editedText(source.mid(span.start, span.length), edits, span.start));
}

QString elementProperties(const SchemeElement &element, bool system) {
    QString result;
    for (const auto &[key, value] : element.properties) {
        if (key.startsWith(u'@') == system && key != "@IsLib")
            result += " " + key + '=' + value + '\n';
    }
    return result;
}

int freeId(QSet<int> &used, int &candidate) {
    while (used.contains(candidate)) ++candidate;
    used.insert(candidate);
    return candidate;
}

QSet<int> includeLineBreakEndpoints(QSet<int> ids, const SchemeLayer &layer) {
    for (const auto &element : layer.elements) {
        if (!ids.contains(element.id)) continue;
        if (const auto primary = lineBreakPrimary(element)) ids.insert(primary->first);
    }
    return ids;
}

bool supportedClipboardFile(const QMimeData *data) {
    if (!data || !data->hasUrls() || data->urls().size() != 1) return false;
    const auto url = data->urls().first();
    return url.isLocalFile() && QFileInfo(url.toLocalFile()).suffix().compare("sha", Qt::CaseInsensitive) == 0;
}

bool looksLikeFragment(const QString &text) {
    static const QRegularExpression add(R"(^[ \t]*Add\()", QRegularExpression::MultilineOption);
    return add.match(text).hasMatch();
}

void showPasteCompatibility(QWidget *parent, const SchemeDiagram &fragment, const QString &root, const QString &pack,
                            const QStringList &reservedElements) {
    QMap<QString, QString> missingElements;
    QMap<QString, QString> missingPoints;
    for (const auto &layer : fragment.layers) {
        QHash<int, qsizetype> pointOwners;
        QList<std::optional<QSet<QString>>> availablePoints(layer.elements.size());
        for (qsizetype i = 0; i < layer.elements.size(); ++i) {
            const auto &element = layer.elements.at(i);
            pointOwners.insert(element.id, i);
            if (const auto primary = lineBreakPrimary(element)) pointOwners.insert(primary->first, i);
            const auto config = elementConfig(root, pack, element.name);
            if (!config.defined) {
                missingElements.insert(element.name.toCaseFolded(), element.name);
                continue;
            }
            const auto *original = linkedOriginal(layer, element);
            const auto values = original && original != &element ? linkedProperties(element, *original) : element.properties;
            const auto points = element.child >= 0 ? schemeElementPorts(root, pack, fragment, element) : elementPorts(config, values);
            auto &available = availablePoints[i].emplace();
            for (const auto &point : points)
                if (point.kind >= pt_Work && point.kind <= pt_Data)
                    available.insert(QString::fromUtf8(point.name).toCaseFolded());
        }
        const auto checkPoint = [&](qsizetype index, const QString &name) {
            const auto &available = availablePoints.at(index);
            if (!available || available->contains(name.toCaseFolded())) return;
            const auto qualified = layer.elements.at(index).name + u'.' + name;
            missingPoints.insert(qualified.toCaseFolded(), qualified);
        };
        for (qsizetype i = 0; i < layer.elements.size(); ++i)
            for (const auto &point : layer.elements.at(i).explicitPorts) checkPoint(i, point);
        for (const auto &wire : layer.connections) {
            const auto target = pointOwners.constFind(wire.targetId);
            if (target == pointOwners.cend()) continue; // An external link was omitted from the paste.
            checkPoint(wire.source, wire.sourcePoint);
            checkPoint(*target, wire.targetPoint);
        }
    }
    QStringList sections;
    if (!missingElements.isEmpty())
        sections.append(trEdit("Missing elements") + u'\n' + QStringList(missingElements.values()).join(u'\n'));
    if (!missingPoints.isEmpty())
        sections.append(trEdit("Missing points") + u'\n' + QStringList(missingPoints.values()).join(u'\n'));
    if (!reservedElements.isEmpty())
        sections.append(trEdit("Skipped structural elements") + u'\n' + reservedElements.join(u'\n'));
    if (sections.isEmpty()) return;

    QDialog dialog(parent);
    dialog.setWindowTitle(trEdit("Fragment compatibility"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel(trEdit("Pasting into package %1").arg(pack), &dialog);
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *details = new QPlainTextEdit(sections.join(QStringLiteral("\n\n")), &dialog);
    details->setReadOnly(true);
    layout->addWidget(details);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog.resize(450, 280);
    dialog.exec();
}

QString connectionBendsText(const QList<QPointF> &bends, QPointF offset = {}) {
    const auto coordinate = [](qreal position) {
        auto text = QString::number(position, 'f', 6);
        while (text.endsWith(u'0')) text.chop(1);
        if (text.endsWith(u'.')) text.chop(1);
        return text;
    };
    QString route;
    for (const auto &point : bends)
        route += QStringLiteral("(%1,%2)").arg(coordinate(point.x() + offset.x()), coordinate(point.y() + offset.y()));
    return route;
}

QString connectionText(const QString &from, int to, const QString &target, const QList<QPointF> &bends = {},
                       QPointF offset = {}) {
    return QStringLiteral(" link(%1,%2:%3,[%4])\n").arg(from).arg(to).arg(target, connectionBendsText(bends, offset));
}
}

void SchemeEditor::commitWireBends(int connection, const QList<QPointF> &bends) {
    const auto &link = diagram_.layers.at(navigation_.last().layer).connections.at(connection);
    if (link.bends != bends) applySourceEdits({{link.bendText, connectionBendsText(bends)}});
}

void SchemeEditor::applySourceEdits(TextEdits edits) {
    if (edits.isEmpty()) return;
    sortEdits(edits);
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (const auto &[span, value] : edits) {
        cursor.setPosition(int(span.start));
        cursor.setPosition(int(span.start + span.length), QTextCursor::KeepAnchor);
        cursor.insertText(value);
    }
    cursor.endEditBlock();
}

void SchemeEditor::selectAll() {
    if (editingSource()) {
        ui_.sourceEditor->selectAll();
        return;
    }
    if (!diagramActive()) return;
    QSet<int> ids;
    for (const auto &element : diagram_.layers.at(navigation_.last().layer).elements) ids.insert(element.id);
    selectIds(ids);
}

bool SchemeEditor::findNext(const QString &text, bool restart) {
    if (text.isEmpty() || !canSearch()) return false;
    restart |= searchText_ != text;
    if (restart) searchLayer_ = -1;
    searchText_ = text;
    emit editorActionStateChanged();
    if (editingSource()) {
        const auto start = restart ? QTextCursor(document()) : ui_.sourceEditor->textCursor();
        auto match = document()->find(text, start);
        if (match.isNull() && !restart) match = document()->find(text, 0);
        if (match.isNull()) return false;
        ui_.sourceEditor->setTextCursor(match);
        ui_.sourceEditor->ensureCursorVisible();
        return true;
    }
    const int layer = navigation_.last().layer;
    const auto &elements = diagram_.layers.at(layer).elements;
    int first = restart || searchLayer_ != layer ? 0 : searchIndex_ + 1;
    for (int i = 0; i < elements.size(); ++i) {
        const int index = (first + i) % elements.size();
        const auto &element = elements.at(index);
        if (element.name.contains(text, Qt::CaseInsensitive) || QString::number(element.id) == text ||
            std::any_of(element.properties.cbegin(), element.properties.cend(), [&](const auto &p) {
                return p.first.contains(text, Qt::CaseInsensitive) || p.second.contains(text, Qt::CaseInsensitive);
            })) {
            searchLayer_ = layer;
            searchIndex_ = index;
            selectIds({element.id});
            ui_.canvas->ensureVisible(elementItems_.at(index));
            return true;
        }
    }
    return false;
}

bool SchemeEditor::canAlignSelection() const {
    if (!diagramActive()) return false;
    const auto indices = selectedIndices();
    return indices.size() > 1 && std::any_of(indices.cbegin(), indices.cend(), [this](int index) {
        return elementItems_.at(index)->flags().testFlag(QGraphicsItem::ItemIsMovable);
    });
}

void SchemeEditor::alignSelection(Qt::Alignment edge) {
    if (!canAlignSelection()) return;
    const auto indices = selectedIndices();
    QRectF bounds;
    for (int index : indices) {
        const auto *item = elementItems_.at(index);
        bounds = bounds.united(item->mapRectToScene(item->rect()));
    }
    TextEdits edits;
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    const bool horizontal = edge.testAnyFlags(Qt::AlignHorizontal_Mask);
    for (int index : indices) {
        const auto *item = elementItems_.at(index);
        if (!item->flags().testFlag(QGraphicsItem::ItemIsMovable)) continue;
        const auto rect = item->rect();
        qreal coordinate;
        if (horizontal) {
            coordinate = edge == Qt::AlignLeft ? bounds.left() : edge == Qt::AlignRight ?
                bounds.right() - rect.width() : bounds.center().x() - rect.width() / 2;
        } else {
            coordinate = edge == Qt::AlignTop ? bounds.top() : edge == Qt::AlignBottom ?
                bounds.bottom() - rect.height() : bounds.center().y() - rect.height() / 2;
        }
        if (qAbs(coordinate) > std::numeric_limits<int>::max()) return;
        const auto &element = elements.at(index);
        if (coordinate != (horizontal ? element.position.x() : element.position.y()))
            edits.append({horizontal ? element.xText : element.yText, QString::number(coordinate, 'g', 16)});
    }
    applySourceEdits(edits);
}

SchemeEditState SchemeEditor::editState() const {
    SchemeEditState state;
    const auto *clipboard = QApplication::clipboard()->mimeData();
    if (editingSource()) {
        state.copy = ui_.sourceEditor->textCursor().hasSelection();
        state.cut = state.remove = state.copy;
        state.paste = ui_.sourceEditor->canPaste();
        return state;
    }
    if (diagramDirty_ || diagram_.errorLine) return state;
    if (clipboard && clipboard->hasFormat(linkMimeType)) {
        state.paste = clipboard->data(linkMimeType) == clipboardScope().toUtf8();
    } else if (clipboard && clipboard->hasText()) {
        state.paste = looksLikeFragment(clipboard->text());
    }
    state.paste = state.paste || supportedClipboardFile(clipboard);
    const auto indices = selectedIndices();
    if (indices.isEmpty()) return state;
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    const auto &first = layer.elements.at(indices.first());
    const auto ids = selectionIds();
    const bool ordinary = std::none_of(indices.cbegin(), indices.cend(), [this](int index) {
        return protectedElement(index);
    });
    state.selection = true;
    state.saveTemplate = ordinary;
    state.copy = ordinary || std::any_of(indices.cbegin(), indices.cend(), [this](int index) {
        return !protectedElement(index);
    });
    state.order = ordinary && indices.size() < layer.elements.size();
    state.remove = state.cut = ordinary && std::none_of(layer.elements.cbegin(), layer.elements.cend(), [&](const auto &element) {
        return element.linkOwner && ids.contains(*element.linkOwner) && !ids.contains(element.id);
    });
    const int firstGroup = first.value("@Group").toInt();
    bool oneGroup = firstGroup > 0;
    state.frozen = true;
    for (const int i : indices) {
        const auto &element = layer.elements.at(i);
        const int group = element.value("@Group").toInt();
        oneGroup &= group == firstGroup;
        state.ungroup |= group > 0;
        state.frozen &= element.value("@Freeze") == "1";
        state.move |= element.value("@Freeze") != "1";
    }
    state.group = ordinary && indices.size() > 1 && !oneGroup;
    state.move &= !isFormView();
    state.copyLink = ordinary && indices.size() == 1 && first.child < 0 && !lineBreakPrimary(first) &&
                     linkedOriginal(layer, first);
    state.replace = state.copyLink && !first.linkOwner &&
        std::none_of(layer.elements.cbegin(), layer.elements.cend(), [&](const auto &element) {
            return element.linkOwner == first.id;
        });
    const auto endpoints = includeLineBreakEndpoints(ids, layer);
    state.clearLinks = std::any_of(layer.connections.cbegin(), layer.connections.cend(), [&](const auto &wire) {
        return ids.contains(layer.elements.at(wire.source).id) || endpoints.contains(wire.targetId);
    });
    state.connect = indices.size() == 2 && !connectionChoices().isEmpty();
    return state;
}

QString SchemeEditor::selectionFragment() const {
    if (editingSource()) return {};
    auto indices = selectedIndices();
    indices.removeIf([this](int i) { return protectedElement(i); });
    if (indices.isEmpty()) return {};
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    QSet<int> selected;
    for (const int index : indices) selected.insert(layer.elements.at(index).id);
    const auto ids = includeLineBreakEndpoints(selected, layer);
    const auto text = source();
    QString fragment = QStringLiteral("Make(%1)\n").arg(packName());
    for (const int index : indices) {
        const auto &element = layer.elements.at(index);
        Edits edits;
        for (const auto &wire : layer.connections)
            if (wire.source == index && !ids.contains(wire.targetId)) edits.append({wire.line, {}});
        if (element.linkOwner && !ids.contains(*element.linkOwner)) {
            if (const auto *original = linkedOriginal(layer, element)) {
                edits.append({element.linkOwnerLine, elementProperties(*original, false)});
                for (qsizetype p = 0; p < element.properties.size(); ++p) {
                    if (element.properties.at(p).first.startsWith(u'@')) continue;
                    const auto span = element.propertyValues.at(p);
                    const auto start = text.lastIndexOf(u'\n', span.start - 1) + 1;
                    edits.append({{start, span.start + span.length + 1 - start}, {}});
                }
            } else return {};
        }
        fragment += declaration(text, element, edits);
    }
    return fragment;
}

void SchemeEditor::copySelection() {
    if (editingSource()) {
        ui_.sourceEditor->copy();
    } else if (const auto fragment = selectionFragment(); !fragment.isEmpty()) {
        QApplication::clipboard()->setText(fragment);
    }
}

void SchemeEditor::cutSelection() {
    if (editingSource()) {
        ui_.sourceEditor->cut();
    } else if (editState().cut) {
        if (const auto fragment = selectionFragment(); !fragment.isEmpty()) {
            QApplication::clipboard()->setText(fragment);
            deleteSelection();
        }
    }
}

void SchemeEditor::deleteSelection() {
    if (editingSource()) {
        auto cursor = ui_.sourceEditor->textCursor();
        if (cursor.hasSelection()) cursor.removeSelectedText();
        return;
    }
    const auto indices = selectedIndices();
    if (indices.isEmpty() || !editState().remove) return;
    if (studioSettings().value("appearance/confirmDelete", false).toBool() &&
        QMessageBox::question(this, trEdit("Delete elements"), trEdit("Delete the selected elements?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    const auto ids = includeLineBreakEndpoints(selectionIds(), layer);
    TextEdits edits;
    for (const int index : indices) edits.append({layer.elements.at(index).declaration, {}});
    for (const auto &wire : layer.connections)
        if (!ids.contains(layer.elements.at(wire.source).id) && ids.contains(wire.targetId)) edits.append({wire.line, {}});
    applySourceEdits(edits);
}

QString SchemeEditor::clipboardScope() const {
    if (clipboardToken_.isEmpty()) return {};
    auto scope = clipboardToken_;
    for (const auto &level : navigation_) scope += QStringLiteral("/%1:%2").arg(level.ownerId).arg(level.childIndex);
    return scope;
}

void SchemeEditor::copySelectionLink() {
    if (!editState().copyLink) return;
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    const auto &element = layer.elements.at(selectedIndices().first());
    const auto *original = linkedOriginal(layer, element);
    const auto text = QStringLiteral("Make(%1)\nAdd(%2,%3,%4,%5)\n{\n elink(%6)\n%7}\n")
        .arg(packName(), element.name).arg(element.id).arg(element.position.x()).arg(element.position.y())
        .arg(original->id).arg(elementProperties(element, true));
    if (clipboardToken_.isEmpty()) clipboardToken_ = QUuid::createUuid().toString();
    auto *data = new QMimeData;
    data->setText(text);
    data->setData(linkMimeType, clipboardScope().toUtf8());
    QApplication::clipboard()->setMimeData(data);
}

void SchemeEditor::pasteSelection() {
    if (editingSource()) {
        ui_.sourceEditor->paste();
        return;
    }
    const auto *data = QApplication::clipboard()->mimeData();
    if (!data) return;
    if (supportedClipboardFile(data)) {
        QFile file(data->urls().first().toLocalFile());
        if (file.open(QIODevice::ReadOnly) && pasteFragment(decodePackageText(file.readAll()))) return;
    } else if (data->hasText()) {
        const bool external = data->hasFormat(linkMimeType) && data->data(linkMimeType) == clipboardScope().toUtf8();
        if (pasteFragment(data->text(), external)) return;
    }
    QMessageBox::warning(this, trEdit("Paste elements"), trEdit("The clipboard does not contain elements that can be inserted in this scheme."));
}

bool SchemeEditor::pasteFragment(const QString &input, bool allowExternalLink, std::optional<QPointF> dropOffset) {
    if (editingSource() || diagramDirty_ || diagram_.errorLine) return false;
    QString text = input;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    const auto pack = packName();
    auto fragment = readSchemeDiagram(text, pack);
    if (fragment.errorLine || fragment.layers.first().elements.isEmpty()) return false;

    const auto root = editorPackRoot(pack);
    const auto &destination = diagram_.layers.at(navigation_.last().layer);
    QSet<QString> reservedNames;
    for (qsizetype i = 0; i < destination.elements.size(); ++i)
        if (protectedElement(int(i))) reservedNames.insert(destination.elements.at(i).name.toCaseFolded());

    QMap<QString, QString> reserved;
    Edits exclusions;
    QSet<int> fragmentIds;
    for (const auto &element : fragment.layers.first().elements) {
        if (fragmentIds.contains(element.id)) return false;
        fragmentIds.insert(element.id);
        const auto config = elementConfig(root, pack, element.name);
        const auto name = element.name.toCaseFolded();
        if (config.defined && (config.isSdkFrame() || projectType(element.name, pack) != ProjectType::Unknown ||
                               reservedNames.contains(name))) {
            reserved.insert(name, element.name);
            exclusions.append({element.declaration, {}});
        }
    }
    if (!exclusions.isEmpty()) {
        text = editedText(text, exclusions);
        fragment = readSchemeDiagram(text, pack);
        if (fragment.errorLine) return false;
        if (fragment.layers.first().elements.isEmpty()) {
            showPasteCompatibility(this, fragment, root, pack, reserved.values());
            return true;
        }
    }

    QSet<int> usedIds, groupIds, newIds;
    for (const auto &layer : diagram_.layers)
        for (const auto &element : layer.elements) {
            usedIds.insert(element.id);
            if (const auto primary = lineBreakPrimary(element)) usedIds.insert(primary->first);
        }
    for (const auto &element : destination.elements) groupIds.insert(element.value("@Group").toInt());
    QList<QHash<int, int>> mapped(fragment.layers.size());
    QHash<int, int> groups;
    int nextId = 1, nextGroup = 1;
    for (qsizetype layerId = 0; layerId < fragment.layers.size(); ++layerId) {
        auto &ids = mapped[layerId];
        for (const auto &element : fragment.layers.at(layerId).elements) {
            if (ids.contains(element.id)) return false;
            ids.insert(element.id, freeId(usedIds, nextId));
            if (const auto primary = lineBreakPrimary(element)) {
                if (ids.contains(primary->first)) return false;
                ids.insert(primary->first, freeId(usedIds, nextId));
            }
        }
    }

    TextEdits edits, destinationEdits;
    QPointF offset = dropOffset.value_or(QPointF(14, 14));
    QSet<QPoint> occupied;
    for (const auto &element : destination.elements) occupied.insert(element.position.toPoint());
    const auto &topLevel = fragment.layers.first().elements;
    while (!dropOffset && std::any_of(topLevel.cbegin(), topLevel.cend(), [&](const auto &element) {
        const auto position = element.position + offset;
        constexpr double limit = std::numeric_limits<int>::max();
        return qAbs(position.x()) <= limit && qAbs(position.y()) <= limit && occupied.contains(position.toPoint());
    })) offset += QPointF(14, 14);
    QSet<int> libraryMarks;
    for (qsizetype layerId = 0; layerId < fragment.layers.size(); ++layerId) {
        const auto &layer = fragment.layers.at(layerId);
        const auto &ids = mapped.at(layerId);
        for (const auto &element : layer.elements) {
            if (text.mid(element.nameText.start, element.nameText.length).trimmed() != element.name)
                edits.append({element.nameText, element.name});
            edits.append({element.idText, QString::number(ids.value(element.id))});
            if (const auto primary = lineBreakPrimary(element))
                editProperty(edits, element, "Primary", QStringLiteral("[%1,%2,%3]").arg(ids.value(primary->first))
                      .arg(primary->second.x()).arg(primary->second.y()));
            if (element.linkOwner) {
                if (linkedOriginal(layer, element)) {
                    edits.append({element.linkOwnerText, QString::number(ids.value(*element.linkOwner))});
                } else if (allowExternalLink && layerId == 0) {
                    const auto *owner = linkedOriginal(destination, element);
                    if (!owner) return false;
                    if (!libraryMarks.contains(owner->id) && owner->propertyIndex("@IsLib") < 0)
                        editProperty(destinationEdits, *owner, "@IsLib", "true");
                    libraryMarks.insert(owner->id);
                } else return false;
            }
            if (layerId != 0) continue;
            newIds.insert(ids.value(element.id));
            const auto shifted = element.position + offset;
            if (qAbs(shifted.x()) > std::numeric_limits<int>::max() || qAbs(shifted.y()) > std::numeric_limits<int>::max())
                return false;
            edits.append({element.xText, QString::number(shifted.x(), 'g', 16)});
            edits.append({element.yText, QString::number(shifted.y(), 'g', 16)});
            const int group = element.value("@Group").toInt();
            if (group > 0) {
                if (!groups.contains(group)) groups.insert(group, freeId(groupIds, nextGroup));
                editProperty(edits, element, "@Group", QString::number(groups.value(group)));
            }
            if (isFormView() && !element.linkOwner) {
                const auto config = elementConfig(root, pack, element.name);
                for (const auto &key : {QStringLiteral("Left"), QStringLiteral("Top")}) {
                    const auto found = std::find_if(config.properties.cbegin(), config.properties.cend(), [&](const auto &p) {
                        return p.name == key.toUtf8();
                    });
                    if (found == config.properties.cend()) continue;
                    const auto saved = element.value(key);
                    const auto value = saved.isEmpty() ? QString::fromUtf8(found->initial) : saved;
                    const auto displacement = key == "Left" ? offset.x() : offset.y();
                    editProperty(edits, element, key, QString::number(value.toInt() + qRound64(displacement)));
                }
            }
        }
        for (const auto &wire : layer.connections) {
            if (!ids.contains(wire.targetId)) {
                edits.append({wire.line, {}});
            } else if (layerId == 0 && !wire.bends.isEmpty()) {
                edits.append({wire.line, connectionText(wire.sourcePoint, ids.value(wire.targetId), wire.targetPoint, wire.bends, offset)});
            } else {
                edits.append({wire.targetText, QString::number(ids.value(wire.targetId))});
            }
        }
    }

    QString insertion;
    if (destination.insertionOffset > 0 && source().at(destination.insertionOffset - 1) != u'\n')
        insertion = u'\n';
    for (const auto &element : topLevel) {
        Edits elementEdits;
        for (const auto &[span, value] : edits)
            if (span.start >= element.declaration.start && span.start < element.declaration.start + element.declaration.length)
                elementEdits.append({span, value});
        insertion += declaration(text, element, elementEdits);
    }
    destinationEdits.append({{destination.insertionOffset, 0}, insertion});
    applySourceEdits(destinationEdits);
    selectIds(newIds);
    showPasteCompatibility(this, fragment, root, pack, reserved.values());
    return true;
}

QString SchemeEditor::selectedValue(const QString &name) const {
    const auto indices = selectedIndices();
    return indices.isEmpty() ? QString() : diagram_.layers.at(navigation_.last().layer).elements.at(indices.first()).value(name);
}

void SchemeEditor::setSelectionValue(const QString &name, const QString &value) {
    if (value.contains(u'\n') || value.contains(u'\r') || value.contains(QChar::ParagraphSeparator)) return;
    const auto indices = selectedIndices();
    if (indices.isEmpty()) return;
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    TextEdits edits;
    for (const int index : indices) editProperty(edits, elements.at(index), name, value);
    applySourceEdits(edits);
}

void SchemeEditor::toggleSelectionFreeze() {
    const auto state = editState();
    if (state.selection) setSelectionValue("@Freeze", state.frozen ? "0" : "1");
}

void SchemeEditor::orderSelection(bool front) {
    if (!editState().order) return;
    const auto ids = selectionIds();
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    QList<int> positions;
    for (int i = 0; i < elements.size(); ++i)
        if (!protectedElement(i)) positions.append(i);
    auto order = positions;
    std::stable_partition(order.begin(), order.end(), [&](int index) {
        return ids.contains(elements.at(index).id) != front;
    });
    const auto text = source();
    TextEdits edits;
    for (qsizetype i = 0; i < positions.size(); ++i)
        if (positions.at(i) != order.at(i))
            edits.append({elements.at(positions.at(i)).declaration, declaration(text, elements.at(order.at(i)))});
    applySourceEdits(edits);
}

void SchemeEditor::groupSelection(bool create) {
    const auto state = editState();
    if (create ? !state.group : !state.ungroup) return;
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    QSet<int> groups;
    if (create) {
        for (const auto &element : elements) groups.insert(element.value("@Group").toInt());
        int candidate = 1;
        setSelectionValue("@Group", QString::number(freeId(groups, candidate)));
    } else {
        for (const int index : selectedIndices()) {
            const auto group = elements.at(index).value("@Group").toInt();
            if (group > 0) groups.insert(group);
        }
        TextEdits edits;
        for (const auto &element : elements)
            if (groups.contains(element.value("@Group").toInt())) editProperty(edits, element, "@Group", "0");
        applySourceEdits(edits);
    }
}

void SchemeEditor::clearSelectionLinks() {
    if (!editState().clearLinks) return;
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    const auto ids = includeLineBreakEndpoints(selectionIds(), layer);
    TextEdits edits;
    for (const auto &wire : layer.connections)
        if (ids.contains(layer.elements.at(wire.source).id) || ids.contains(wire.targetId)) edits.append({wire.line, {}});
    applySourceEdits(edits);
}

QList<SchemeEditor::ConnectionChoice> SchemeEditor::connectionChoices() const {
    const auto indices = selectedIndices();
    if (indices.size() != 2) return {};
    const auto &elements = diagram_.layers.at(navigation_.last().layer).elements;
    const auto &first = elements.at(indices.first());
    const auto &second = elements.at(indices.last());
    const auto pack = packName(), root = editorPackRoot(pack);
    const auto portsFor = [&](const SchemeElement &element) {
        auto resolved = element;
        if (const auto *original = linkedOriginal(diagram_.layers.at(navigation_.last().layer), element))
            resolved.properties = linkedProperties(element, *original);
        auto ports = schemeElementPorts(root, pack, diagram_, resolved);
        ports.removeIf([&](const auto &port) {
            return port.optional && !element.explicitPorts.contains(QString::fromUtf8(port.name), Qt::CaseInsensitive);
        });
        return ports;
    };
    const auto firstPorts = portsFor(first);
    const auto secondPorts = portsFor(second);
    QList<ConnectionChoice> result;
    const auto add = [&](int fromId, const QList<ConfigPort> &from, const SchemeElement &destination, const QList<ConfigPort> &to) {
        const auto primary = lineBreakPrimary(destination);
        const int toId = primary ? primary->first : destination.id;
        for (const auto &src : from) {
            const int kind = src.kind == pt_Event ? pt_Work : src.kind == pt_Data ? pt_Var : 0;
            const auto name = QString::fromUtf8(src.name);
            if (!kind || portUsed(fromId, name)) continue;
            for (const auto &dest : to) {
                const auto target = QString::fromUtf8(dest.name);
                if (dest.kind == kind && (!src.type || !dest.type || src.type == dest.type) &&
                    !portUsed(toId, target)) result.append({fromId, name, toId, target});
            }
        }
    };
    add(first.id, firstPorts, second, secondPorts);
    add(second.id, secondPorts, first, firstPorts);
    return result;
}

void SchemeEditor::connectSelection() {
    const auto choices = connectionChoices();
    if (choices.isEmpty()) return;
    qsizetype selected = 0;
    if (choices.size() > 1) {
        QStringList labels;
        for (const auto &choice : choices)
            labels.append(QStringLiteral("%1.%2 → %3.%4").arg(choice.from).arg(choice.source).arg(choice.to).arg(choice.target));
        bool ok;
        const auto label = QInputDialog::getItem(this, trEdit("Connect elements"), trEdit("Connection"),
                                                labels, 0, false, &ok);
        if (!ok) return;
        selected = labels.indexOf(label);
    }
    if (selected < 0) return;
    const auto &choice = choices.at(selected);
    connectPorts(choice.from, choice.source, choice.to, choice.target);
}

void SchemeEditor::moveSelectionTo() {
    if (!editState().move) return;
    const auto indices = selectedIndices();
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    QPointF topLeft(std::numeric_limits<int>::max(), std::numeric_limits<int>::max());
    QSet<int> moving;
    for (const int index : indices) {
        const auto &element = layer.elements.at(index);
        if (element.value("@Freeze") == "1") continue;
        moving.insert(element.id);
        topLeft.setX(qMin(topLeft.x(), element.position.x()));
        topLeft.setY(qMin(topLeft.y(), element.position.y()));
    }
    const auto revision = document()->revision();
    bool ok;
    const auto coordinates = QInputDialog::getText(this, trEdit("Move to…"), trEdit("Coordinates (X, Y)"),
        QLineEdit::Normal, QStringLiteral("%1, %2").arg(topLeft.x()).arg(topLeft.y()), &ok);
    if (!ok || document()->revision() != revision) return;
    const auto parts = coordinates.split(u',');
    bool validX, validY;
    const int x = parts.value(0).trimmed().toInt(&validX), y = parts.value(1).trimmed().toInt(&validY);
    if (parts.size() != 2 || !validX || !validY) {
        QMessageBox::warning(this, trEdit("Move to…"), trEdit("Enter two integer coordinates separated by a comma."));
        return;
    }
    const auto delta = QPointF(x, y) - topLeft;
    if (delta.isNull()) return;
    TextEdits edits;
    for (const int index : indices) {
        const auto &element = layer.elements.at(index);
        if (!moving.contains(element.id)) continue;
        const auto target = element.position + delta;
        constexpr double limit = std::numeric_limits<int>::max();
        if (qAbs(target.x()) > limit || qAbs(target.y()) > limit) return;
        edits.append({element.xText, QString::number(target.x(), 'g', 16)});
        edits.append({element.yText, QString::number(target.y(), 'g', 16)});
    }
    for (const auto &wire : layer.connections)
        if (!wire.bends.isEmpty() && moving.contains(layer.elements.at(wire.source).id) && moving.contains(wire.targetId))
            edits.append({wire.line, connectionText(wire.sourcePoint, wire.targetId, wire.targetPoint, wire.bends, delta)});
    applySourceEdits(edits);
}

void SchemeEditor::chooseReplacement() {
    if (!editState().replace) return;
    const int index = selectedIndices().first();
    const auto &layer = diagram_.layers.at(navigation_.last().layer);
    const auto &element = layer.elements.at(index);
    const auto pack = packName(), root = editorPackRoot(pack);
    const auto revision = document()->revision();
    bool ok;
    const auto name = QInputDialog::getText(this, trEdit("Replace with"), trEdit("Replacement element name"),
                                            QLineEdit::Normal, element.name, &ok).trimmed();
    if (!ok || document()->revision() != revision) return;
    if (name.isEmpty() || name == element.name) return;
    const auto oldConfig = elementConfig(root, pack, element.name);
    const auto newConfig = elementConfig(root, pack, name);
    const auto problem = [&](const QString &reason) {
        QMessageBox::warning(this, trEdit("Replace with"), reason);
    };
    if (!newConfig.error.isEmpty() || newConfig.isSdkFrame() || newConfig.createsSdkOnInsertion() ||
        projectType(name, pack) != ProjectType::Unknown) {
        problem(trEdit("Choose an ordinary element from the current package."));
        return;
    }
    for (const auto &[key, value] : element.properties) {
        if (key.startsWith(u'@')) continue;
        const auto field = key.toUtf8();
        const auto type = [&](const ElementConfig &config) {
            for (const auto &property : config.properties)
                if (property.name.compare(field, Qt::CaseInsensitive) == 0) return property.type;
            return 0;
        };
        if (!type(newConfig) || type(newConfig) != type(oldConfig)) {
            problem(trEdit("The replacement cannot preserve property %1.").arg(key));
            return;
        }
    }
    const auto oldPorts = elementPorts(oldConfig, element.properties);
    const auto newPorts = elementPorts(newConfig, element.properties);
    const auto missing = [&](const QString &name) {
        const auto point = name.toUtf8();
        const auto matches = [&](const auto &port) { return port.name.compare(point, Qt::CaseInsensitive) == 0; };
        const auto was = std::find_if(oldPorts.cbegin(), oldPorts.cend(), matches);
        const auto now = std::find_if(newPorts.cbegin(), newPorts.cend(), matches);
        return was == oldPorts.cend() || now == newPorts.cend() || was->kind != now->kind ||
            (was->type && now->type && was->type != now->type);
    };
    QStringList points = element.explicitPorts;
    for (const auto &wire : layer.connections) {
        if (wire.source == index) points.append(wire.sourcePoint);
        if (wire.targetId == element.id) points.append(wire.targetPoint);
    }
    for (const auto &point : points) {
        if (!missing(point)) continue;
        problem(trEdit("The replacement cannot preserve point %1.").arg(point));
        return;
    }
    applySourceEdits({{element.nameText, name}});
}
