#include "mcp_server.h"

#include "element_config.h"
#include "legacy_build.h"
#include "package_paths.h"
#include "package_authoring.h"
#include "project_manager_dialog.h"
#include "project_type.h"
#include "scheme_diagram.h"
#include "scheme_editor.h"
#include "studio_tools.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStringDecoder>
#include <QSysInfo>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace {
constexpr auto version = "1.1.0";
constexpr qint64 messageLimit = 8 * 1024 * 1024;
constexpr qint64 schemeLimit = 2 * 1024 * 1024;

[[noreturn]] void fail(const QString &message) {
    throw std::runtime_error(message.toUtf8().constData());
}

QString required(const QJsonObject &args, const char *key) {
    const auto value = args.value(QLatin1String(key)).toString();
    if (value.trimmed().isEmpty() || value.contains(QChar::Null))
        fail(QStringLiteral("Expected a non-empty string: %1").arg(QLatin1String(key)));
    return value;
}

int integer(const QJsonObject &args, const char *key, int fallback = 0) {
    const auto value = args.value(QLatin1String(key));
    if (value.isUndefined()) return fallback;
    const auto result = value.toInt();
    if (!value.isDouble() || value.toDouble() != result)
        fail(QStringLiteral("Expected an integer: %1").arg(QLatin1String(key)));
    return result;
}

QString digest(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

bool within(const QString &root, const QString &path) {
#ifdef Q_OS_WIN
    constexpr auto compare = Qt::CaseInsensitive;
#else
    constexpr auto compare = Qt::CaseSensitive;
#endif
    return path.compare(root, compare) == 0 || path.startsWith(root.endsWith('/') ? root : root + '/', compare);
}

QString workspaceFile(const QString &root, const QString &path, bool scheme = true) {
    if (root.isEmpty()) fail("Start HiAsm MCP with --workspace <directory> to access files.");
    const QFileInfo target(QDir(root).absoluteFilePath(path));
    const auto parent = target.dir().canonicalPath();
    if (parent.isEmpty() || !within(root, parent) || target.isDir() || target.isSymLink() ||
        (target.exists() && (!target.isFile() || !within(root, target.canonicalFilePath()))))
        fail("The path must be a regular file in an existing directory inside the workspace.");
    const auto resolved = QDir(parent).filePath(target.fileName());
    if (isInLegacyInstallation(resolved))
        fail("Copy HiAsm 4 schemes to the workspace before using them here.");
    if (scheme && target.suffix().compare("sha", Qt::CaseInsensitive) != 0)
        fail("The scheme must have the .sha extension.");
    return resolved;
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) fail(file.errorString());
    auto bytes = file.read(schemeLimit + 1);
    if (file.error() != QFileDevice::NoError) fail(file.errorString());
    if (bytes.size() > schemeLimit || bytes.contains('\0')) fail("Expected a textual scheme up to 2 MiB.");
    return bytes;
}

QString readSource(const QByteArray &bytes) {
    return decodePackageText(bytes).replace("\r\n", "\n").replace(u'\r', u'\n');
}

void writeFile(const QString &path, const QByteArray &bytes) {
    if (bytes.size() > schemeLimit) fail("The edited scheme is larger than 2 MiB.");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        fail(file.errorString());
}

QByteArray encodeLike(const QString &source, const QByteArray &original) {
    auto text = source;
    if (original.contains("\r\n")) text.replace("\n", "\r\n");
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded = decoder(original);
    if (decoder.hasError()) {
        const auto encoded = encodeWindows1251(text);
        if (!encoded) fail("A property contains text unavailable in the scheme's Windows-1251 encoding.");
        return *encoded;
    }
    const auto bytes = text.toUtf8();
    return original.startsWith("\xEF\xBB\xBF") ? QByteArray("\xEF\xBB\xBF") + bytes : bytes;
}

QString directoryFor(const QString &pack) {
    const auto native = nativePackagePath(pack);
    if (!native.isEmpty()) return native;
    for (const auto &legacy : legacyPackDirectories())
        if (legacy.fileName().compare(pack, Qt::CaseInsensitive) == 0) return legacy.absoluteFilePath();
    return {};
}

QString packArg(const QJsonObject &args) {
    const auto pack = resolveSchemePack(required(args, "package").toLower());
    if (!QRegularExpression("^[a-z0-9_]+$").match(pack).hasMatch()) fail("Invalid package name.");
    if (directoryFor(pack).isEmpty()) fail("Package is not installed.");
    return pack;
}

SchemeDiagram parseScheme(const QString &text, const QString &pack) {
    auto diagram = readSchemeDiagram(text, pack);
    if (diagram.errorLine || diagram.layers.isEmpty())
        fail(QStringLiteral("Invalid scheme at line %1.").arg(diagram.errorLine));
    for (const auto &layer : diagram.layers) {
        QSet<int> ids;
        for (const auto &element : layer.elements) {
            if (ids.contains(element.id)) fail(QStringLiteral("Duplicate element ID %1 in one layer.").arg(element.id));
            ids.insert(element.id);
        }
        for (const auto &link : layer.connections)
            if (!ids.contains(link.targetId)) fail(QStringLiteral("Link refers to missing element %1.").arg(link.targetId));
    }
    return diagram;
}

QJsonArray points(const QList<ConfigPort> &ports) {
    static const QStringList kinds{"", "work", "event", "variable", "data"};
    QJsonArray result;
    for (const auto &port : ports)
        result.append(QJsonObject{{"name", QString::fromUtf8(port.name)}, {"kind", kinds.value(port.kind)},
            {"type", port.type}, {"optional", port.optional}, {"description", QString::fromUtf8(port.description)}});
    return result;
}

QJsonObject snapshot(const QString &text, const QString &pack) {
    const auto diagram = parseScheme(text, pack);
    QJsonArray layers;
    for (const auto &layer : diagram.layers) {
        QJsonArray elements, links;
        for (const auto &element : layer.elements) {
            QJsonObject properties;
            for (const auto &property : element.properties) properties.insert(property.first, property.second);
            QJsonArray children;
            for (auto child : element.childLayers) children.append(child);
            elements.append(QJsonObject{{"id", element.id}, {"name", element.name},
                {"x", element.position.x()}, {"y", element.position.y()}, {"properties", properties},
                {"children", children}, {"explicitPoints", QJsonArray::fromStringList(element.explicitPorts)}});
        }
        for (const auto &link : layer.connections) {
            QJsonArray bends;
            for (const auto &bend : link.bends) bends.append(QJsonArray{bend.x(), bend.y()});
            links.append(QJsonObject{{"from", layer.elements.at(link.source).id}, {"fromPoint", link.sourcePoint},
                {"to", link.targetId}, {"toPoint", link.targetPoint}, {"bends", bends}});
        }
        layers.append(QJsonObject{{"elements", elements}, {"links", links}});
    }
    return {{"package", pack}, {"layers", layers}};
}

const SchemeElement &byId(const SchemeLayer &layer, int id) {
    for (const auto &element : layer.elements)
        if (element.id == id) return element;
    fail(QStringLiteral("Element ID %1 is not in this layer.").arg(id));
}

int kindOf(const QString &pack, const SchemeDiagram &diagram, const SchemeElement &element, const QString &name) {
    for (const auto &port : schemeElementPorts(editorPackRoot(pack), pack, diagram, element)) {
        if (QString::fromUtf8(port.name).compare(name, Qt::CaseInsensitive) == 0) return port.kind;
    }
    fail(QStringLiteral("Unknown point %1 on %2.").arg(name, element.name));
}

void patch(QString &source, const QString &pack, const QJsonObject &op) {
    const auto action = required(op, "op");
    const auto diagram = parseScheme(source, pack);
    const int level = integer(op, "layer");
    if (level < 0 || level >= diagram.layers.size()) fail("Invalid layer index.");
    const auto &layer = diagram.layers.at(level);
    const auto replace = [&](const SchemeTextSpan &span, const QString &value) { source.replace(span.start, span.length, value); };
    if (action == "add") {
        const auto name = required(op, "element");
        const auto config = elementConfig(editorPackRoot(pack), pack, name);
        if (!QRegularExpression("^[A-Za-z_][A-Za-z0-9_]*$").match(name).hasMatch() || !config.defined || !config.error.isEmpty())
            fail("Unknown element in this package.");
        const int id = integer(op, "id");
        if (id <= 0) fail("Specify a positive element ID.");
        QSet<int> used;
        for (const auto &candidate : diagram.layers)
            for (const auto &element : candidate.elements)
                used.insert(element.id);
        if (used.contains(id)) fail("The element ID is already in use.");
        used.insert(id);
        int nextId = 1;
        const auto allocate = [&] {
            while (used.contains(nextId)) ++nextId;
            return nextId++;
        };
        auto offset = layer.insertionOffset;
        if (!offset) offset = source.size();
        const auto prefix = offset && source.at(offset - 1) != u'\n' ? QStringLiteral("\n") : QString();
        source.insert(offset, prefix + initialElementSource(pack, name, config, id,
            QPoint(integer(op, "x", 30), integer(op, "y", 30)), std::nullopt, allocate));
        return;
    }
    if (action == "layout") {
        // Place event flows left to right with clear channels between columns. Cycles use a stable grid.
        QHash<int, int> incoming, column, order;
        QMultiHash<int, int> successors;
        QList<int> ready;
        for (const auto &element : layer.elements) incoming.insert(element.id, 0);
        for (const auto &link : layer.connections) {
            const auto &from = layer.elements.at(link.source);
            if (kindOf(pack, diagram, from, link.sourcePoint) != 2 || from.id == link.targetId) continue;
            successors.insert(from.id, link.targetId);
            ++incoming[link.targetId];
        }
        for (const auto &element : layer.elements)
            if (!incoming.value(element.id)) ready.append(element.id);
        for (qsizetype i = 0; i < ready.size(); ++i)
            for (int id : successors.values(ready.at(i))) {
                column[id] = qMax(column.value(id), column.value(ready.at(i)) + 1);
                if (--incoming[id] == 0) ready.append(id);
            }
        QList<QPair<SchemeTextSpan, QString>> edits;
        for (const auto &element : layer.elements) {
            if (elementConfig(editorPackRoot(pack), pack, element.name).isSdkFrame()) continue;
            const int c = column.value(element.id);
            edits.append({element.xText, QString::number(35 + 155 * c)});
            edits.append({element.yText, QString::number(35 + 95 * order[c]++)});
        }
        for (const auto &link : layer.connections) edits.append({link.bendText, {}});
        std::sort(edits.begin(), edits.end(), [](const auto &a, const auto &b) { return a.first.start > b.first.start; });
        for (const auto &edit : edits) replace(edit.first, edit.second);
        return;
    }
    const auto &element = byId(layer, integer(op, "id"));
    if (action == "remove") {
        QList<SchemeTextSpan> edits{element.declaration};
        for (const auto &candidate : layer.elements)
            if (candidate.linkOwner == element.id) fail("Remove linked instances before removing their owner.");
        for (const auto &link : layer.connections)
            if (link.targetId == element.id && layer.elements.at(link.source).id != element.id) edits.append(link.line);
        std::sort(edits.begin(), edits.end(), [](const auto &a, const auto &b) { return a.start > b.start; });
        for (const auto &edit : edits) replace(edit, {});
    } else if (action == "move") {
        replace(element.yText, QString::number(integer(op, "y", int(element.position.y()))));
        replace(element.xText, QString::number(integer(op, "x", int(element.position.x()))));
    } else if (action == "set") {
        const auto key = required(op, "property");
        if (!op.value("value").isString()) fail("Pass a property value in .sha syntax as a string.");
        const auto value = op.value("value").toString();
        if (!QRegularExpression("^[@A-Za-z_][A-Za-z0-9_@.]*$").match(key).hasMatch() ||
            value.contains(u'\r') || value.contains(u'\n') || value.contains(QChar::Null))
            fail("Invalid property name or multiline value. Encode multiline values in .sha syntax.");
        const int index = element.propertyIndex(key);
        if (index >= 0) replace(element.propertyValues.at(index), value);
        else source.insert(element.bodyEnd, QStringLiteral(" %1=%2\n").arg(key, value));
    } else if (action == "unset") {
        const int index = element.propertyIndex(required(op, "property"));
        if (index >= 0) {
            const auto value = element.propertyValues.at(index);
            const auto start = value.start ? source.lastIndexOf(u'\n', value.start - 1) + 1 : 0;
            const auto end = source.indexOf(u'\n', value.start + value.length);
            replace({start, (end < 0 ? source.size() : end + 1) - start}, {});
        }
    } else if (action == "point") {
        const auto name = required(op, "point");
        kindOf(pack, diagram, element, name);
        if (!element.explicitPorts.contains(name, Qt::CaseInsensitive))
            source.insert(element.bodyEnd, QStringLiteral(" Point(%1)\n").arg(name));
    } else if (action == "connect" || action == "disconnect") {
        const auto from = required(op, "fromPoint");
        const auto found = std::find_if(layer.connections.cbegin(), layer.connections.cend(), [&](const auto &link) {
            return layer.elements.at(link.source).id == element.id && link.sourcePoint.compare(from, Qt::CaseInsensitive) == 0;
        });
        if (action == "disconnect") {
            if (found == layer.connections.cend()) fail("The source point has no link.");
            replace(found->line, {});
            return;
        }
        const auto &target = byId(layer, integer(op, "to"));
        const auto to = required(op, "toPoint");
        const int left = kindOf(pack, diagram, element, from), right = kindOf(pack, diagram, target, to);
        if (!((left == 2 && right == 1) || (left == 4 && right == 3)))
            fail("Connect an event to work or data to a variable.");
        if (found != layer.connections.cend()) fail("Disconnect the existing link first.");
        source.insert(element.bodyEnd, QStringLiteral(" link(%1,%2:%3,[])\n").arg(from).arg(target.id).arg(to));
    } else {
        fail("Unknown edit operation.");
    }
}

QString socketName() {
    return QStringLiteral("hiasm-mcp-") + digest((QDir::homePath() + '\n' + studioSettings().fileName()).toUtf8()).left(24);
}

QJsonObject callIde(const QString &tool, const QJsonObject &args) {
    QLocalSocket socket;
    socket.connectToServer(socketName());
    if (!socket.waitForConnected(1500)) fail("Open HiAsm and enable its MCP connection in Settings.");
    socket.write(QJsonDocument(QJsonObject{{"tool", tool}, {"arguments", args}}).toJson(QJsonDocument::Compact) + '\n');
    if (socket.bytesToWrite() && !socket.waitForBytesWritten(2000)) fail(socket.errorString());
    QByteArray response;
    while (!response.endsWith('\n')) {
        response += socket.readAll();
        if (response.size() > messageLimit) fail("IDE response is too large.");
        if (!response.endsWith('\n') && !socket.waitForReadyRead(5000)) fail("No response from the IDE.");
    }
    const auto result = QJsonDocument::fromJson(response).object();
    if (result.contains("error")) fail(result.value("error").toString());
    return result;
}

QJsonArray catalog() {
    QJsonArray rows;
    const QRegularExpression versionLine(R"regex((?:^|\n)ver\(([^\r\n)]*)\))regex");
    for (const auto &value : ProjectManagerDialog::projectCatalog()) {
        auto row = value.toObject();
        const auto pack = row.value("id").toString();
        QJsonArray templates;
        QSet<QString> formats;
        for (const auto &entry : row.value("projects").toArray()) {
            auto project = entry.toObject();
            QFile file(project.take("template").toString());
            if (file.open(QIODevice::ReadOnly)) {
                const auto format = versionLine.match(readSource(file.read(16384))).captured(1);
                if (!format.isEmpty()) formats.insert(format);
            }
            project.remove("icon");
            templates.append(project);
        }
        row["projects"] = templates;
        row.remove("icon");
        QStringList versions(formats.begin(), formats.end());
        versions.sort();
        row["templateVersions"] = QJsonArray::fromStringList(versions);
        row["legacy"] = nativePackagePath(pack).isEmpty();
        if (const auto base = rtcgPackageBackend(pack); !base.isEmpty() && base != pack) row["base"] = base;
        // Package manifests currently do not declare a separate release version.
        row["version"] = QJsonValue::Null;
        if (pack == "cpp" || pack == "_base" || pack == "web" || pack == "modules" || pack == "fasm2")
            row["bundledWithHiAsm"] = HIASM_QT_VERSION;
        if (pack == "cpp") row["title"] = "C++";
        rows.append(row);
    }
    return rows;
}

QHash<QString, QString> elementCatalog(const QString &pack, const QString &directory) {
    QHash<QString, QString> descriptions;
    const auto path = editorPackageDatabase(pack);
    if (!path.isEmpty()) {
        const auto connection = QUuid::createUuid().toString();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(path);
            db.setConnectOptions("QSQLITE_OPEN_READONLY");
            QSqlQuery query(db);
            if (db.open() && query.exec("SELECT CAST(name AS BLOB),CAST(info AS BLOB) FROM elements")) {
                while (query.next()) {
                    const auto name = decodePackageText(query.value(0).toByteArray());
                    if (!name.isEmpty() && !name.startsWith('*'))
                        descriptions.insert(name, decodePackageText(query.value(1).toByteArray()));
                }
            }
        }
        QSqlDatabase::removeDatabase(connection);
    }
    const auto appendConfigs = [&](const QString &folder) {
        for (const auto &file : QDir(folder).entryInfoList({"*.ini"}, QDir::Files)) {
            const auto name = file.completeBaseName();
            if (!descriptions.contains(name)) descriptions.insert(name, {});
        }
    };
    if (descriptions.isEmpty()) appendConfigs(directory + "/conf");
    if (pack == "cpp") appendConfigs(directory + "/user-elements");
    const auto base = rtcgPackageBackend(pack);
    if (!base.isEmpty() && base != pack)
        for (const auto &name : packageExtensionNames(base)) descriptions.insert(name, {});
    for (const auto &name : packageExtensionNames(pack)) descriptions.insert(name, {});
    return descriptions;
}

QJsonObject callTool(const QString &name, const QJsonObject &args, const QString &root, bool allowBuild,
                     const McpIdeHandler &ide) {
    const auto call = [&](const QString &tool, const QJsonObject &params) {
        return ide ? ide(tool, params) : callIde(tool, params);
    };
    if (name == "hiasm_info")
        return {{"version", HIASM_QT_VERSION}, {"mcpVersion", version}, {"qt", qVersion()},
            {"platform", QSysInfo::kernelType()}, {"architecture", QSysInfo::currentCpuArchitecture()},
            {"workspace", root}, {"buildEnabled", allowBuild}, {"packageAuthoringEnabled", mcpPackageAuthoringEnabled()}};
    if (name == "packages") return {{"packages", catalog()}};
    if (name == "package_create" || name == "element_create") {
        const auto result = authorPackageTool(name, args);
        if (ide || studioSettings().value("mcp/ideEnabled", false).toBool()) {
            try { call("ide_refresh_packages", {}); }
            catch (const std::exception &) { /* The files are already available to the next IDE instance. */ }
        }
        return result;
    }
    if (name == "elements" || name == "element_info") {
        const auto pack = packArg(args);
        const auto dir = directoryFor(pack);
        if (name == "elements") {
            const auto descriptions = elementCatalog(pack, dir);
            const auto term = args.value("query").toString();
            auto sorted = descriptions.keys();
            sorted.removeIf([&](const auto &name) { return !name.contains(term, Qt::CaseInsensitive); });
            sorted.sort(Qt::CaseInsensitive);
            const int offset = qBound(0, integer(args, "offset"), int(sorted.size()));
            const int limit = qBound(1, integer(args, "limit", 60), 100);
            QJsonArray entries;
            const PackagePalette palette(dir, args.value("language").toString("en"));
            for (const auto &element : sorted.mid(offset, limit)) {
                const auto config = elementConfig(editorPackRoot(pack), pack, element);
                const auto fallback = config.description.isEmpty() ? descriptions.value(element) : config.description;
                entries.append(QJsonObject{{"name", element}, {"description", palette.text("hints", element, fallback)}});
            }
            return {{"elements", entries}, {"total", int(sorted.size())}, {"offset", offset}};
        }
        const auto element = required(args, "element");
        if (!QRegularExpression("^[A-Za-z_][A-Za-z0-9_]*$").match(element).hasMatch()) fail("Invalid element name.");
        const auto config = localizedElementConfig(editorPackRoot(pack), pack, element, args.value("language").toString("en"));
        if (!config.defined || !config.error.isEmpty()) fail("Element not found or definition could not be read.");
        QJsonArray properties;
        for (const auto &prop : config.properties) {
            QJsonArray choices;
            for (const auto &choice : prop.choices) choices.append(QString::fromUtf8(choice));
            properties.append(QJsonObject{{"name", QString::fromUtf8(prop.name)}, {"type", prop.type},
                {"default", QString::fromUtf8(prop.initial)}, {"description", QString::fromUtf8(prop.description)},
                {"group", QString::fromUtf8(prop.group)}, {"choices", choices}, {"primary", prop.primary}});
        }
        return {{"name", element}, {"class", QString::fromUtf8(config.className)}, {"description", config.description},
            {"version", QString::fromUtf8(config.version)},
            {"points", points(config.ports)}, {"properties", properties}};
    }
    if (name == "ide_trace" || name == "ide_debug_control" || name == "ide_current" || name == "ide_edit" || name == "ide_new")
        return call(name, args);
    if (name == "ide_run" && !args.contains("path")) {
        if (!allowBuild) fail("Start HiAsm MCP with --allow-build to run a trusted scheme.");
        return call(name, args);
    }

    const auto path = workspaceFile(root, required(args, "path"));
    if (name == "scheme_create") {
        const auto pack = packArg(args);
        const auto entry = required(args, "template");
        QLockFile lock(path + ".mcp.lock");
        if (!lock.tryLock(0)) fail("The scheme is being edited by another MCP session.");
        if (QFileInfo::exists(path)) fail("The scheme already exists.");
        for (const auto &item : ProjectManagerDialog::projectCatalog()) {
            const auto package = item.toObject();
            if (package.value("id") != pack) continue;
            for (const auto &value : package.value("projects").toArray()) {
                const auto project = value.toObject();
                if (project.value("id") != entry) continue;
                const auto bytes = readFile(project.value("template").toString());
                writeFile(path, bytes);
                return {{"path", path}, {"revision", digest(bytes)}, {"package", pack}};
            }
        }
        fail("Template not found. Use packages to list available templates.");
    }

    if (name == "ide_open" || name == "ide_run") {
        if (name == "ide_run" && !allowBuild) fail("Start HiAsm MCP with --allow-build to run a trusted scheme.");
        auto request = args;
        request["path"] = path;
        return call(name, request);
    }
    if (name == "scheme_edit") {
        QLockFile lock(path + ".mcp.lock");
        if (!lock.tryLock(0)) fail("The scheme is being edited by another MCP session.");
        const auto original = readFile(path);
        if (required(args, "revision") != digest(original)) fail("The scheme changed. Read it again before editing.");
        const auto source = mcpEditedSource(readSource(original), args);
        const auto updated = encodeLike(source, original);
        if (readFile(path) != original) fail("The file changed while the edit was being prepared.");
        writeFile(path, updated);
        return {{"path", path}, {"revision", digest(updated)}, {"package", schemePackage(source)}};
    }
    const auto bytes = readFile(path);
    const auto source = readSource(bytes);
    const auto pack = schemePackage(source);
    if (name == "scheme_read") {
        auto result = snapshot(source, pack);
        result["path"] = path;
        result["revision"] = digest(bytes);
        if (args.value("includeSource").toBool()) result["source"] = source;
        return result;
    }
    if (name == "build_info") {
        const auto diagram = parseScheme(source, pack);
        const auto project = legacyProject(pack, diagram);
        const bool legacy = !project.directory.isEmpty();
        const auto profiles = packageCompilerProfiles(pack);
        QJsonArray compilers;
        for (const auto &profile : profiles)
            compilers.append(QJsonObject{{"id", profile.id}, {"name", profile.name}, {"program", profile.program},
                {"arguments", profile.arguments}, {"active", profile.active}});
        QString entry = project.entry;
        auto type = ProjectType::Unknown;
        QJsonObject settings;
        for (const auto &element : diagram.layers.first().elements) {
            type = projectType(element.name, pack);
            if (type == ProjectType::Unknown && !(pack == "_base" && element.name.startsWith("hcTpl"))) continue;
            entry = element.name;
            const auto config = elementConfig(editorPackRoot(pack), pack, element.name);
            for (const auto &prop : config.properties) {
                if (prop.name != "TargetPlatform" && prop.name != "BuildMode") continue;
                const auto name = QString::fromUtf8(prop.name);
                const auto value = element.propertyIndex(name) >= 0 ? element.value(name).toInt() : prop.initial.toInt();
                settings[name] = QJsonObject{{"value", value}, {"name", QString::fromUtf8(prop.choices.value(value))}};
            }
            if (pack == "_base") type = ProjectType::Form;
            break;
        }
        const bool sourceOnly = legacy ? project.sourceOnly : textArtifact(type);
        return {{"package", pack}, {"entry", entry}, {"backend", legacy ? "HiAsm 4 x86 bridge" : "RTCG"},
            {"platform", pack == "fasm2" ? "Windows x64" : legacy ? "Windows or Wine (package toolchain)"
                                                                  : QSysInfo::kernelType()},
            {"sourceOnly", sourceOnly}, {"compiler", project.compiler}, {"compilerArguments", project.arguments},
            {"compilerProfiles", compilers},
            {"extension", legacy ? project.suffix : artifactSuffix(type)}, {"entrySettings", settings},
            {"modes", QJsonArray{"generate", "build", "debug"}},
            {"usage", "hiasm --generate|--build|--build-debug <scheme.sha> <output>"}};
    }
    if (name == "scheme_build") {
        if (!allowBuild) fail("Start HiAsm MCP with --allow-build to compile trusted schemes.");
        const auto mode = args.value("mode").toString("build");
        if (mode != "build" && mode != "generate" && mode != "debug") fail("Invalid build mode.");
        const auto output = workspaceFile(root, required(args, "output"), false);
        if (QFileInfo::exists(output)) fail("Pass a new output file name inside the workspace.");
        QLockFile lock(output + ".mcp.lock");
        if (!lock.tryLock(0) || QFileInfo::exists(output)) fail("The output is already in use.");
        QProcess process;
        process.setWorkingDirectory(QFileInfo(path).absolutePath());
        if (rtcgPackageBackend(pack) == "cpp" || pack == "_base") {
            auto environment = QProcessEnvironment::systemEnvironment();
            const auto compiler = selectedNativeCompiler(pack);
            if (!compiler.program.isEmpty()) environment.insert("CXX", compiler.program);
            if (!compiler.arguments.isEmpty()) environment.insert("HIASM_CXX_FLAGS", compiler.arguments);
            process.setProcessEnvironment(environment);
        }
        process.start(QCoreApplication::applicationFilePath(),
            {mode == "debug" ? "--build-debug" : "--" + mode, path, output});
        if (!process.waitForStarted(5000)) fail(process.errorString());
        if (!process.waitForFinished(180000)) {
            process.kill();
            process.waitForFinished(3000);
            fail("Build timed out.");
        }
        const bool ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 && QFileInfo(output).isFile();
        return {{"ok", ok}, {"exitCode", process.exitCode()}, {"output", output},
            {"stdout", decodePackageText(process.readAllStandardOutput().right(65536))},
            {"stderr", decodePackageText(process.readAllStandardError().right(65536))}};
    }
    fail("Unknown MCP tool.");
}

const QJsonArray &tools() {
    static const auto definitions = [] {
        QJsonArray items;
        const auto tool = [&items](const char *name, const char *description,
                                   const QJsonObject &properties = {}, const QJsonArray &required = {}) {
            items.append(QJsonObject{{"name", name}, {"description", description},
                {"inputSchema", QJsonObject{{"type", "object"}, {"properties", properties}, {"required", required}}}});
        };
        const QJsonObject str{{"type", "string"}}, integer{{"type", "integer"}}, boolean{{"type", "boolean"}};
        const QJsonObject path{{"path", str}};
        tool("hiasm_info", "Get HiAsm, Qt and MCP versions, OS and CPU.");
        tool("packages", "List installed packages, templates and available template version metadata.");
        tool("package_create", "Create a user package using the C++, Web or Modules backend. Enabled in MCP server and chatbot settings.",
            {{"id", str}, {"title", str}, {"description", str},
                {"base", QJsonObject{{"enum", QJsonArray{"cpp", "web", "modules"}}}}, {"template", str}}, {"id"});
        tool("element_create", "Publish a new RTCG element. Default definition and script relay an input event; supply INI and HWS text for a custom element. Enabled in MCP server and chatbot settings.",
            {{"package", str}, {"name", str}, {"description", str}, {"definition", str}, {"script", str}}, {"package", "name"});
        tool("elements", "Search a package's element names and short descriptions. Paginate with offset and limit.",
            {{"package", str}, {"query", str}, {"offset", integer}, {"limit", integer}, {"language", str}}, {"package"});
        tool("element_info", "Get element properties, defaults, enum choices and points.",
            {{"package", str}, {"element", str}, {"language", QJsonObject{{"enum", QJsonArray{"en", "ru"}}}}}, {"package", "element"});
        tool("scheme_create", "Create a .sha from a package template in the workspace.",
            {{"path", str}, {"package", str}, {"template", str}}, {"path", "package", "template"});
        tool("scheme_read", "Read layers, elements, properties, links and a revision. Optionally include raw .sha.",
            {{"path", str}, {"includeSource", boolean}}, {"path"});
        tool("scheme_edit", "Apply an atomic edit to the supplied revision. Layer defaults to 0. Operations: add(element,id,x,y), remove(id), move(id,x,y), set(id,property,value), unset(id,property), point(id,point), connect(id,fromPoint,to,toPoint), disconnect(id,fromPoint), layout. Layout aligns event flow and restores automatic wire routing. replaceSource may supply complete .sha.",
            {{"path", str}, {"revision", str}, {"replaceSource", str},
                {"operations", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}}}}, {"path", "revision"});
        tool("build_info", "Inspect build backend, target and compiler configuration for a scheme.", path, {"path"});
        tool("scheme_build", "Generate source or build a trusted scheme using the HiAsm CLI. Requires --allow-build.",
            {{"path", str}, {"output", str}, {"mode", QJsonObject{{"enum", QJsonArray{"generate", "build", "debug"}}}}}, {"path", "output"});
        tool("ide_open", "Open a workspace scheme in the running IDE. Requires enabled IDE MCP connection.", path, {"path"});
        tool("ide_new", "Create a new unsaved tab from a package template in the IDE.",
            {{"package", str}, {"template", str}}, {"package", "template"});
        tool("ide_current", "Read the current IDE tab, including unsaved edits.", {{"includeSource", boolean}});
        tool("ide_edit", "Apply scheme_edit operations to the active editor as one undoable change. Use document and revision from ide_current. Changes stay in the editor until saved.",
            {{"document", str}, {"revision", str}, {"replaceSource", str},
                {"operations", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}}}}, {"document", "revision"});
        tool("ide_run", "Build, run or debug a scheme in HiAsm. Omit path to use the active tab. Requires build permission.",
            {{"path", str}, {"mode", QJsonObject{{"enum", QJsonArray{"build", "run", "debug", "animated", "trace"}}}}});
        tool("ide_trace", "Read IDE trace records (after sequence, limited), build errors, log and debugger state.",
            {{"after", integer}, {"limit", integer}});
        tool("ide_debug_control", "Continue, step or stop the running IDE session.",
            {{"action", QJsonObject{{"enum", QJsonArray{"continue", "step", "stop"}}}}}, {"action"});
        return items;
    }();
    return definitions;
}

QJsonArray availableTools() {
    if (mcpPackageAuthoringEnabled()) return tools();
    QJsonArray result;
    for (const auto &item : tools()) {
        const auto name = item.toObject().value("name").toString();
        if (name != "package_create" && name != "element_create") result.append(item);
    }
    return result;
}
}

QJsonArray mcpToolCatalog() { return availableTools(); }

QJsonObject invokeMcpTool(const QString &tool, const QJsonObject &args, const QString &workspace,
                         bool allowBuild, const McpIdeHandler &ide) {
    try {
        const auto found = std::any_of(tools().cbegin(), tools().cend(),
            [&](const auto &definition) { return definition.toObject().value("name") == tool; });
        if (!found) fail("Unknown tool.");
        return callTool(tool, args, workspace, allowBuild, ide);
    } catch (const std::exception &error) {
        return {{"error", QString::fromUtf8(error.what())}};
    }
}

QJsonObject mcpSchemeSnapshot(const QString &source, bool includeSource) {
    if (source.toUtf8().size() > schemeLimit) fail("The active scheme exceeds 2 MiB.");
    auto result = snapshot(source, schemePackage(source));
    result["revision"] = digest(source.toUtf8());
    if (includeSource) result["source"] = source;
    return result;
}

QString mcpEditedSource(const QString &original, const QJsonObject &args) {
    QString source = original;
    const auto pack = schemePackage(source);
    if (args.contains("replaceSource")) {
        if (!args.value("replaceSource").isString()) fail("replaceSource must be a string.");
        source = args.value("replaceSource").toString().replace("\r\n", "\n").replace(u'\r', u'\n');
        if (schemePackage(source) != pack || source.contains(QChar::Null)) fail("Replacement must keep the original scheme package.");
    }
    const auto ops = args.value("operations").toArray();
    if (ops.size() > 200) fail("At most 200 operations are supported per edit.");
    if (!args.contains("replaceSource") && ops.isEmpty()) fail("Specify operations or replaceSource.");
    for (const auto &op : ops) patch(source, pack, op.toObject());
    if (source.toUtf8().size() > schemeLimit) fail("The edited scheme is larger than 2 MiB.");
    parseScheme(source, pack);
    return source;
}

QLocalServer *startMcpIdeBridge(QObject *parent, const std::function<QJsonObject(const QString &, const QJsonObject &)> &call) {
    auto *server = new QLocalServer(parent);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(socketName())) {
        delete server;
        return nullptr;
    }
    QObject::connect(server, &QLocalServer::newConnection, server, [server, call] {
        while (auto *client = server->nextPendingConnection()) {
            QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
            QTimer::singleShot(5000, client, [client] { client->disconnectFromServer(); });
            const auto read = [client, call] {
                if (client->bytesAvailable() > messageLimit) { client->abort(); return; }
                if (!client->canReadLine()) return;
                const auto input = QJsonDocument::fromJson(client->readLine()).object();
                const auto result = call(input.value("tool").toString(), input.value("arguments").toObject());
                client->write(QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n');
                client->disconnectFromServer();
            };
            QObject::connect(client, &QLocalSocket::readyRead, client, read);
            read();
        }
    });
    return server;
}

int runMcpServer(const QStringList &arguments) {
    QString root;
    bool allowBuild = false;
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        if (arguments.at(i) == "--allow-build") allowBuild = true;
        else if (arguments.at(i) == "--workspace" && i + 1 < arguments.size()) {
            const auto path = arguments.at(++i).trimmed();
            root = path.isEmpty() ? QString() : QDir(path).canonicalPath();
            if (root.isEmpty()) { std::fputs("MCP workspace directory does not exist.\n", stderr); return 2; }
        } else {
            std::fputs("Usage: hiasm --mcp [--workspace <directory>] [--allow-build]\n", stderr);
            return 2;
        }
    }
    QFile input, output;
    if (!input.open(stdin, QIODevice::ReadOnly) || !output.open(stdout, QIODevice::WriteOnly)) return 2;
    return runMcpSession(input, output, root, allowBuild);
}

int runMcpSession(QIODevice &input, QIODevice &output, const QString &root, bool allowBuild) {
    bool initialized = false;
    for (;;) {
        const auto line = input.readLine(messageLimit + 1);
        if (line.isEmpty()) return 0;
        if (line.size() > messageLimit || !line.endsWith('\n')) return 2;
        QJsonParseError parse;
        const auto document = QJsonDocument::fromJson(line, &parse);
        const auto message = document.object();
        const auto id = message.value("id");
        const auto method = message.value("method").toString();
        const auto params = message.value("params").toObject();
        QJsonObject reply{{"jsonrpc", "2.0"}, {"id", id.isUndefined() ? QJsonValue::Null : id}};
        const auto error = [&reply](int code, const char *message) {
            reply["error"] = QJsonObject{{"code", code}, {"message", message}};
        };
        if (parse.error != QJsonParseError::NoError) error(-32700, "Parse error");
        else if (message.value("jsonrpc") != "2.0" || method.isEmpty()) {
            if (message.contains("result") || message.contains("error")) continue;
            error(-32600, "Invalid request");
        } else if (id.isUndefined()) {
            continue;
        } else if (method == "initialize") {
            const QStringList versions{"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
            const auto requested = params.value("protocolVersion").toString();
            initialized = true;
            reply["result"] = QJsonObject{{"protocolVersion", versions.contains(requested) ? requested : versions.first()},
                {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
                {"serverInfo", QJsonObject{{"name", "HiAsm"}, {"version", version}}}};
        } else if (method == "ping") {
            reply["result"] = QJsonObject{};
        } else if (!initialized) error(-32002, "Server not initialized");
        else if (method == "tools/list") reply["result"] = QJsonObject{{"tools", mcpToolCatalog()}};
        else if (method == "tools/call") {
            const auto result = invokeMcpTool(params.value("name").toString(), params.value("arguments").toObject(), root, allowBuild);
            const bool failed = result.contains("error") || result.value("ok") == false;
            reply["result"] = QJsonObject{{"structuredContent", result}, {"isError", failed},
                {"content", QJsonArray{QJsonObject{{"type", "text"},
                    {"text", QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact))}}}}};
        } else error(-32601, "Method not found");
        const auto bytes = QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n';
        if (output.write(bytes) != bytes.size()) return 1;
        if (auto *file = qobject_cast<QFile *>(&output); file && !file->flush()) return 1;
    }
}
