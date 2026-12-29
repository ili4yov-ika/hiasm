#include "scheme_diagram.h"
#ifndef HIASM_STANDALONE_SDK_CONTROL
#include "package_paths.h"
#endif
#include "path_property.h"
#include "../SchemeSyntax.h"

#include <QRegularExpression>
#include <algorithm>
#include <limits>

int SchemeElement::propertyIndex(const QString &name) const {
    const auto found = std::find_if(properties.cbegin(), properties.cend(), [&](const auto &p) {
        return p.first.compare(name, Qt::CaseInsensitive) == 0;
    });
    return found == properties.cend() ? -1 : int(found - properties.cbegin());
}

QString SchemeElement::value(const QString &name) const {
    const auto index = propertyIndex(name);
    return index < 0 ? QString() : properties.at(index).second;
}

const SchemeElement *linkedOriginal(const SchemeLayer &layer, const SchemeElement &element) {
    if (!element.linkOwner) return &element;
    const auto found = std::find_if(layer.elements.cbegin(), layer.elements.cend(), [&](const SchemeElement &e) {
        return e.id == *element.linkOwner && !e.linkOwner && e.child < 0 && e.name == element.name;
    });
    return found == layer.elements.cend() ? nullptr : &*found;
}

QList<QPair<QString, QString>> linkedProperties(const SchemeElement &element, const SchemeElement &original) {
    if (&element == &original) return element.properties;
    auto result = element.properties;
    result.removeIf([](const auto &property) { return !property.first.startsWith(u'@'); });
    for (const auto &property : original.properties)
        if (!property.first.startsWith(u'@')) result.append(property);
    return result;
}

QString formThemeValue(const SchemeDiagram &diagram, int layer, const SchemeElement &form) {
    if (form.propertyIndex("Theme") >= 0) return form.value("Theme");
    for (int i = layer - 1; i >= 0; --i) {
        const auto &parent = diagram.layers.at(i);
        for (const auto &element : parent.elements) {
            if (element.name == "ChildForm" && element.child == layer)
                return element.value("Theme");
        }
    }
    return {};
}

static QString cppElementName(const QString &name) {
    // Keep schemes saved before the Localization elements were renamed readable.
    if (name == "QtTsExport") return QStringLiteral("TsExport");
    if (name == "QtTranslationCatalog") return QStringLiteral("TranslationCatalog");
    if (name == "QtTranslateText") return QStringLiteral("TranslateText");
    if (name.compare("Ini", Qt::CaseInsensitive) == 0) return QStringLiteral("Ini");
    return name;
}

SchemeDiagram readSchemeDiagram(const QString &source, const QString &defaultPack) {
    // Keep the same structural rules as the legacy loader, including opaque properties.
    int errorLine;
    if (!validateSchemeSyntax(source.toStdString(), errorLine))
        return {{}, qMax(1, errorLine)};

    static const QRegularExpression add(R"(^Add\(([^,]+),([^,]+),\s*([^,\s]+)\s*,\s*([^,\s)]+)\s*\)$)");
    static const QRegularExpression link(R"(^link\(([^,]+),([^:]+):([^,]+),\[(.*)\]\)$)");
    static const QRegularExpression bend(R"(\(\s*(-?\d+(?:\.\d+)?)\s*,\s*(-?\d+(?:\.\d+)?)\s*\))");
    static const QRegularExpression hint(R"(^AddHint\(\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*([^,)]+)\)$)");
    SchemeDiagram diagram;
    diagram.layers.append(SchemeLayer{});
    diagram.layers[0].insertionOffset = source.size();
    QList<int> stack{0};
    qsizetype lineStart = 0;
    int lineNumber = 0;
    bool inProperties = false;
    auto pack = defaultPack.toLower();
    for (const auto &line : source.split(u'\n')) {
        const qsizetype start = lineStart;
        const auto directive = line.trimmed();
        const auto position = lineStart + line.indexOf(directive);
        lineStart += line.size() + 1;
        ++lineNumber;
        auto &layer = diagram.layers[stack.last()];
        if (directive.startsWith(QStringLiteral("Make("))) {
            pack = directive.mid(5, directive.size() - 6).trimmed().toLower();
#ifndef HIASM_STANDALONE_SDK_CONTROL
            if (const auto backend = rtcgPackageBackend(pack); !backend.isEmpty()) pack = backend;
#endif
            if (pack == "fasm" && defaultPack.compare("fasm2", Qt::CaseInsensitive) == 0) pack = "fasm2";
        } else if (directive.startsWith(QStringLiteral("Add("))) {
            const auto match = add.match(directive);
            bool validId, validX, validY;
            const auto id = match.captured(2).trimmed().toInt(&validId);
            const auto x = match.captured(3).toDouble(&validX);
            const auto y = match.captured(4).toDouble(&validY);
            constexpr double limit = std::numeric_limits<int>::max();
            if (!validId || !validX || !validY || qAbs(x) > limit || qAbs(y) > limit)
                return {{}, lineNumber};
            auto name = match.captured(1).trimmed();
            if (pack == "cpp") name = cppElementName(name);
            if (pack == "fasm2" && name == "MainForm64") name = QStringLiteral("MainForm");
            layer.elements.append({name, id, QPointF(x, y),
                {position + match.capturedStart(3), match.capturedLength(3)},
                {position + match.capturedStart(4), match.capturedLength(4)}, {}, {}});
            auto &element = layer.elements.last();
            element.declaration.start = start;
            element.nameText = {position + match.capturedStart(1), match.capturedLength(1)};
            element.idText = {position + match.capturedStart(2), match.capturedLength(2)};
        } else if (directive == QStringLiteral("BEGIN_SDK")) {
            const int child = static_cast<int>(diagram.layers.size());
            layer.elements.last().child = child;
            layer.elements.last().childLayers.append(child);
            diagram.layers.append(SchemeLayer{});
            diagram.layers.last().startOffset = start;
            stack.append(child);
        } else if (directive == QStringLiteral("END_SDK")) {
            layer.insertionOffset = lineStart - line.size() - 1;
            stack.removeLast();
            auto &parent = diagram.layers[stack.last()].elements.last();
            parent.declaration.length = qMin(lineStart, source.size()) - parent.declaration.start;
        } else if (directive == QStringLiteral("{") || directive == QStringLiteral("}")) {
            inProperties = directive == QStringLiteral("{");
            if (!inProperties) {
                auto &e = layer.elements.last();
                e.bodyEnd = start;
                e.declaration.length = qMin(lineStart, source.size()) - e.declaration.start;
            }
        } else if (inProperties && !directive.startsWith(u'*')) {
            if (const auto match = link.match(directive); match.hasMatch()) {
                bool validTarget;
                const auto target = match.captured(2).trimmed().toInt(&validTarget);
                if (!validTarget)
                    return {{}, lineNumber};
                SchemeConnection connection{static_cast<int>(layer.elements.size() - 1),
                    target, match.captured(1).trimmed(), match.captured(3).trimmed(), {}};
                connection.line = {start, qMin(lineStart, source.size()) - start};
                connection.targetText = {position + match.capturedStart(2), match.capturedLength(2)};
                connection.bendText = {position + match.capturedStart(4), match.capturedLength(4)};
                auto bends = bend.globalMatch(match.captured(4));
                while (bends.hasNext()) {
                    const auto point = bends.next();
                    const QPointF coordinates(point.captured(1).toDouble(), point.captured(2).toDouble());
                    if (qAbs(coordinates.x()) > std::numeric_limits<int>::max() ||
                        qAbs(coordinates.y()) > std::numeric_limits<int>::max())
                        return {{}, lineNumber};
                    connection.bends.append(coordinates);
                }
                layer.connections.append(connection);
            } else if (directive.startsWith("elink(") && directive.endsWith(')')) {
                bool valid;
                const int owner = directive.mid(6, directive.size() - 7).toInt(&valid);
                if (!valid) return {{}, lineNumber};
                auto &element = layer.elements.last();
                element.linkOwner = owner;
                element.linkOwnerText = {position + 6, directive.size() - 7};
                element.linkOwnerLine = {start, qMin(lineStart, source.size()) - start};
            } else if (directive.startsWith("Point(") && directive.endsWith(')')) {
                layer.elements.last().explicitPorts.append(directive.mid(6, directive.size() - 7).trimmed());
                layer.elements.last().explicitPortLines.append({start, qMin(lineStart, source.size()) - start});
            } else if (directive.startsWith("MakeTrans(") && directive.endsWith(')')) {
                auto &element = layer.elements.last();
                element.translatedProperties.append(directive.mid(10, directive.size() - 11).trimmed());
                element.translationLines.append({start, qMin(lineStart, source.size()) - start});
            } else if (const auto match = hint.match(directive); match.hasMatch()) {
                layer.elements.last().hints.append({{match.captured(1).toInt(), match.captured(2).toInt()},
                    {match.captured(3).toInt(), match.captured(4).toInt()}, match.captured(5).trimmed(),
                    {start, qMin(lineStart, source.size()) - start}});
            } else if (const auto equals = line.indexOf(u'='); equals > 0) {
                auto key = line.first(equals).trimmed();
                if ((pack == "cpp" || pack == "fasm2") && layer.elements.last().name == "TranslationCatalog") {
                    const bool relative = key.endsWith(PathProperty::modeSuffix, Qt::CaseInsensitive);
                    const auto pathKey = relative ? key.chopped(PathProperty::modeSuffix.size()) : key;
                    if (PathProperty::isPath(pathKey) && !PathProperty::isDirectory(pathKey)) {
                        key = QStringLiteral("NameDir");
                        if (relative) key += PathProperty::modeSuffix;
                    }
                }
                layer.elements.last().properties.append({key, line.sliced(equals + 1)});
                layer.elements.last().propertyValues.append({lineStart - line.size() + equals, line.size() - equals - 1});
            }
        }
    }
    return diagram;
}

bool isCoreAnnotation(const QString &name) {
    return name == "InfoTip" || name == "LinkTip" || name == "PictureTip" ||
           name == "PointHint" || name == "Shape" || name == "ImageMulti" || name == "ViewSHA" ||
           name == "AccessFTP" || name == "BugReport" || name == "ScriptEvents" || name == "SDKBtn";
}

std::optional<QPair<int, QPoint>> lineBreakPrimary(const SchemeElement &element) {
    if (element.name != "LineBreak") return std::nullopt;
    static const QRegularExpression primary(R"(^\[\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*\]$)");
    const auto match = primary.match(element.value("Primary").trimmed());
    if (!match.hasMatch()) return std::nullopt;
    bool validId, validX, validY;
    const int id = match.captured(1).toInt(&validId);
    const int x = match.captured(2).toInt(&validX);
    const int y = match.captured(3).toInt(&validY);
    if (validId && validX && validY) return QPair<int, QPoint>{id, QPoint(x,y)};
    return std::nullopt;
}

SchemeWebWidgets schemeWebWidgets(const SchemeDiagram &diagram) {
    SchemeWebWidgets result;
    for (const auto &layer : diagram.layers)
        for (const auto &element : layer.elements) {
            result.browser |= element.name == "WebBrowser";
            result.flash |= element.name == "Flash";
        }
    return result;
}
