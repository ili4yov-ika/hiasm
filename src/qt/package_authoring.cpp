#include "package_authoring.h"

#include "package_manifest.h"
#include "package_paths.h"
#include "project_manager_dialog.h"
#include "studio_tools.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QLockFile>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>

#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString &message) {
    throw std::runtime_error(message.toUtf8().constData());
}

QString field(const QJsonObject &args, const char *name, const QString &fallback = {}) {
    const auto value = args.value(QLatin1String(name));
    if (value.isUndefined()) return fallback;
    if (!value.isString() || value.toString().contains(QChar::Null))
        fail(QStringLiteral("Expected text in %1.").arg(QLatin1String(name)));
    return value.toString();
}

QString identifier(const QString &value) {
    static const QRegularExpression allowed("^[A-Za-z_][A-Za-z0-9_]{0,63}$");
    static const QRegularExpression reserved("^(?:CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])$", QRegularExpression::CaseInsensitiveOption);
    if (!allowed.match(value).hasMatch() || reserved.match(value).hasMatch())
        fail("Use an identifier of up to 64 ASCII characters consisting of letters, digits and underscores.");
    return value;
}

QString label(const QString &value) {
    const auto text = value.simplified();
    if (text.size() > 256 || text.contains('|')) fail("Use a title or description up to 256 characters without a vertical bar.");
    return text;
}

QString quoted(QString text) {
    return u'"' + text.replace("\\", "\\\\").replace("\"", "\\\"") + u'"';
}

void writeNew(const QString &path, const QByteArray &data) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(data) != data.size() || !file.flush())
        fail(QStringLiteral("Could not write %1: %2").arg(path, file.errorString()));
}

void publish(const QTemporaryDir &stage, const QString &destination) {
    if (!QDir().rename(stage.path(), destination))
        fail(QStringLiteral("Could not publish %1. Check for an existing item or write permissions.").arg(destination));
}

void ensureUserLocation(const QDir &library, const QDir &directory) {
    auto ancestor = directory;
    while (!ancestor.exists() && !ancestor.isRoot())
        ancestor = QDir(QFileInfo(ancestor.absolutePath()).absolutePath());
    const auto root = library.canonicalPath();
    const auto actual = ancestor.canonicalPath();
    if (root.isEmpty() || (actual != root && !actual.startsWith(root.endsWith('/') ? root : root + '/')))
        fail("User element storage must stay inside the user package library.");
}

void createCatalog(const QString &path, const QString &entry, const QString &title) {
    const auto connection = QUuid::createUuid().toString();
    QString error;
    {
        auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
        database.setDatabaseName(path);
        QSqlQuery query(database);
        if (!database.open() ||
            !query.exec("CREATE TABLE groups(id INTEGER PRIMARY KEY,name TEXT,pos INTEGER)") ||
            !query.exec("CREATE TABLE elements(id INTEGER PRIMARY KEY,name TEXT,info TEXT,tab INTEGER,pos INTEGER,md5 TEXT)") ||
            !query.exec("INSERT INTO groups VALUES (1,'Project',1)") ||
            !query.prepare("INSERT INTO elements VALUES (1,?,?,1,1,'')")) {
            error = query.lastError().text();
            if (error.isEmpty()) error = database.lastError().text();
        } else {
            query.addBindValue(entry);
            query.addBindValue(title);
            if (!query.exec()) error = query.lastError().text();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    if (!error.isEmpty()) fail(QStringLiteral("Could not initialize the package catalog: %1").arg(error));
}

QJsonObject createPackage(const QDir &root, const QJsonObject &args) {
    const auto id = identifier(field(args, "id")).toLower();
    const auto backend = field(args, "base", "cpp");
    static const QHash<QString, QString> defaults{{"cpp", "Entry"}, {"web", "HtmlEntryPoint"}, {"modules", "MakeEntryPoint"}};
    if (!defaults.contains(backend)) fail("Choose cpp, web or modules as the package base.");
    if (id.startsWith('_') || id == "fasm" || id == "fasm2") fail("This package ID is reserved.");
    for (const auto &directory : nativePackRoots())
        if (!packageDirectory(directory, id).isEmpty()) fail("A package with this ID already exists.");
    for (const auto &directory : legacyPackDirectories())
        if (directory.fileName().compare(id, Qt::CaseInsensitive) == 0) fail("A HiAsm 4 package with this ID already exists.");

    const auto entry = identifier(field(args, "template", defaults.value(backend)));
    const auto title = label(field(args, "title", id));
    const auto description = label(field(args, "description"));
    if (title.isEmpty()) fail("Specify a package title.");
    QString templateFile, templateTitle;
    for (const auto &value : ProjectManagerDialog::projectCatalog()) {
        const auto package = value.toObject();
        if (package.value("id") != backend) continue;
        for (const auto &item : package.value("projects").toArray()) {
            const auto project = item.toObject();
            if (project.value("id") != entry) continue;
            templateFile = project.value("template").toString();
            templateTitle = project.value("title").toString();
        }
        break;
    }
    QFile source(templateFile);
    if (templateFile.isEmpty() || !source.open(QIODevice::ReadOnly)) fail("The selected base template was not found.");
    auto scheme = decodePackageText(source.readAll());
    const QRegularExpression directive(QStringLiteral("^Make\\(%1\\)").arg(backend), QRegularExpression::MultilineOption);
    if (!directive.match(scheme).hasMatch()) fail("The base template does not belong to the selected package.");
    scheme.replace(directive, "Make(" + id + ')');

    QTemporaryDir stage(root.filePath(".mcp-package-XXXXXX"));
    if (!stage.isValid()) fail(stage.errorString());
    const QDir folder(stage.path());
    if (!folder.mkpath("conf") || !folder.mkpath("new")) fail("Could not create package directories.");
    const auto manifest = QStringLiteral("function run() {\n  sys.addpack(%1,%2,%3,\"hws\");\n"
                                         "  sys.addproject(%1,%4,%5,\"\",\"\",\"\");\n"
                                         "  sys.setcompiler(%1,%6);\n}\n")
        .arg(quoted(id), quoted(title), quoted(description), quoted(entry), quoted(templateTitle), quoted("RTCG:" + backend));
    writeNew(folder.filePath(id + ".his"), manifest.toUtf8());
    readPackageManifest(folder.filePath(id + ".his"));
    writeNew(folder.filePath("new/" + entry + ".sha"), scheme.toUtf8());
    createCatalog(folder.filePath("elements.db"), entry, templateTitle);
    const auto destination = root.absoluteFilePath(id);
    publish(stage, destination);
    return {{"package", id}, {"base", backend}, {"template", entry}, {"path", destination}};
}

QJsonObject createElement(const QDir &root, const QString &pack, const QJsonObject &args) {
    const auto backend = rtcgPackageBackend(pack);
    if (backend.isEmpty()) fail("Custom RTCG elements are supported in C++, Web, Modules and packages derived from them.");
    const auto name = identifier(field(args, "name"));
    const auto description = label(field(args, "description", QStringLiteral("Event relay")));
    const auto configFile = name + ".ini";
    const auto hasFile = [](const QDir &dir, const QString &file) {
        return dir.entryList(QDir::Files | QDir::System).contains(file, Qt::CaseInsensitive);
    };
    for (const auto &id : {pack, backend, QStringLiteral("_base")}) {
        const QDir directory(nativePackagePath(id));
        if (hasFile(QDir(directory.filePath("conf")), configFile) ||
            hasFile(QDir(directory.filePath("user-elements")), configFile) ||
            hasFile(QDir(directory.filePath("code")), name + ".hws") ||
            hasFile(QDir(directory.filePath("code")), "hi" + name + ".hws") ||
            !packageExtensionFile(id, name, "element.ini").isEmpty())
            fail("An element with this name already exists in this package or its base.");
    }
    const auto defaultDefinition = QStringLiteral("[About]\nVersion=1.0\n\n[Type]\nClass=Element\nInfo=%1\n\n"
        "[Methods]\ndoWork=Input|1|0\nonEvent=Output|2|0\n").arg(description);
    const auto definition = field(args, "definition", defaultDefinition);
    const auto script = field(args, "script", QStringLiteral("func doWork(_data):any\n  event(onEvent, _data)\nend\n"));
    static const QRegularExpression type(R"((?:^|\n)\[Type\][ \t\r]*\n[^\[]*\bClass\s*=\s*[A-Za-z0-9_]+)", QRegularExpression::CaseInsensitiveOption);
    if (definition.toUtf8().size() > 256 * 1024 || script.toUtf8().size() > 1024 * 1024 ||
        !type.match(definition).hasMatch() || script.trimmed().isEmpty())
        fail("Provide an INI definition with [Type] and Class, and a non-empty RTCG template.");

    const QDir parent(packageExtensionRoot(pack));
    ensureUserLocation(root, parent);
    if (!parent.mkpath(".")) fail("Could not create the user elements directory.");
    ensureUserLocation(root, parent);
    if (!packageDirectory(parent.path(), name).isEmpty()) fail("This custom element already exists.");
    QTemporaryDir stage(parent.filePath(".mcp-element-XXXXXX"));
    if (!stage.isValid()) fail(stage.errorString());
    writeNew(stage.filePath("element.ini"), definition.toUtf8());
    writeNew(stage.filePath("template.hws"), script.toUtf8());
    const auto path = parent.absoluteFilePath(name);
    publish(stage, path);
    return {{"package", pack}, {"name", name}, {"definition", QDir(path).filePath("element.ini")},
        {"script", QDir(path).filePath("template.hws")}};
}
}

bool mcpPackageAuthoringEnabled() {
    return studioSettings().value("mcp/packageAuthoring", false).toBool();
}

QJsonObject authorPackageTool(const QString &tool, const QJsonObject &args) {
    if (!mcpPackageAuthoringEnabled())
        fail("Package authoring is disabled. Enable it in Settings → MCP server and chatbot.");
    const QDir root(userPackRoot());
    if (!root.mkpath(".")) fail("Could not create the user packages directory.");
    QLockFile lock(root.filePath(".mcp-authoring.lock"));
    if (!lock.tryLock(0)) fail("Another MCP client is creating a package or element.");
    if (tool == "package_create") return createPackage(root, args);
    if (tool == "element_create") return createElement(root, identifier(field(args, "package")).toLower(), args);
    fail("Unknown package authoring tool.");
}
