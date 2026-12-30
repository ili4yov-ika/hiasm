#include "package_paths.h"
#include "package_manifest.h"
#include "studio_settings.h"
#include "../../packs/cpp/qt/legacy_text.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStringDecoder>

static QStringList runtimePackRoots() {
    const QDir app(QCoreApplication::applicationDirPath());
    QStringList roots{app.filePath("packs"), app.filePath("../packs"), QStringLiteral(HIASM_SOURCE_PACKS)};
#ifdef Q_OS_WIN
    const auto programFiles = qEnvironmentVariable("ProgramW6432", qEnvironmentVariable("ProgramFiles", "C:/Program Files"));
    roots.append(QDir(programFiles).filePath("HiAsm Studio/packs"));
#elif defined(Q_OS_LINUX)
    roots.append(QStringLiteral("/opt/hiasm/packs"));
#endif
    roots.append(studioSettings().value(additionalPacksSetting).toString());
    roots.removeAll(QString());
    for (auto &path : roots) path = QDir(path).absolutePath();
    roots.removeDuplicates();
    return roots;
}

QStringList nativePackRoots() {
    QStringList roots{qEnvironmentVariable("HIASM_PACKS_DIR"), userPackRoot()};
    roots.removeAll(QString());
    for (auto &path : roots) path = QDir(path).absolutePath();
    roots.append(runtimePackRoots());
    roots.removeDuplicates();
    return roots;
}

QString userPackRoot() {
    return qEnvironmentVariable("HIASM_USER_PACKS_DIR",
        QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("packs"));
}

QString nativePackagePath(const QString &id) {
    if (id == "fasm" && qEnvironmentVariableIntValue("HIASM_FASM_LEGACY")) return {};
    for (const auto &root : nativePackRoots()) {
        const auto directory = packageDirectory(root, id);
        if (!directory.isEmpty() && QFileInfo(directory + "/conf").isDir()) return directory;
    }
    return {};
}

QString nativeFasm2Package() {
    const auto package = nativePackagePath("fasm2");
    return !package.isEmpty() && QFileInfo::exists(package + "/code/codegen.ini") ? package : QString();
}

QString resolveSchemePack(const QString &id) {
    if (id == "fasm" && !qEnvironmentVariableIntValue("HIASM_FASM_LEGACY") &&
        nativePackagePath(id).isEmpty() && !nativeFasm2Package().isEmpty())
        return QStringLiteral("fasm2");
    return id;
}

QString rtcgPackageBackend(const QString &id) {
    if (id == "cpp" || id == "web" || id == "modules") return id;
    if (id.isEmpty() || id == "_base" || id == "fasm" || id == "fasm2") return {};
    const auto path = nativePackagePath(id);
    if (path.isEmpty()) return {};
    const QDir folder(path);
    const auto manifests = folder.entryList({"*.his"}, QDir::Files);
    if (manifests.size() != 1) return {};
    try {
        const auto manifest = readPackageManifest(folder.filePath(manifests.first()));
        if (manifest.id != id || !manifest.compiler.startsWith("RTCG:")) return {};
        const auto backend = manifest.compiler.mid(5);
        if (backend == "cpp" || backend == "web" || backend == "modules") return backend;
    } catch (const std::exception &) {
        // Packages with an invalid manifest are handled by the normal build diagnostics.
    }
    return {};
}

QString packageExtensionRoot(const QString &id) {
    const auto backend = rtcgPackageBackend(id);
    if (backend.isEmpty()) return {};
    const auto directory = nativePackagePath(id);
    const auto root = QFileInfo(userPackRoot()).canonicalFilePath();
    const auto installed = QFileInfo(directory).canonicalFilePath();
    if (backend != id && !root.isEmpty() && installed == QDir(root).filePath(id))
        return QDir(installed).filePath("user-elements");
    return QDir(userPackRoot()).filePath(".extensions/" + id);
}

static QStringList packageExtensionDirectories(const QString &id) {
    const auto root = packageExtensionRoot(id);
    if (root.isEmpty()) return {};
    QStringList directories{root};
    const auto package = nativePackagePath(id);
    if (!package.isEmpty()) {
        const auto bundled = QDir(package).filePath("user-elements");
        if (bundled != root) directories.append(bundled);
    }
    return directories;
}

QString packageExtensionFile(const QString &id, const QString &name, const QString &file) {
    for (const auto &root : packageExtensionDirectories(id)) {
        const auto directory = packageDirectory(root, name);
        if (directory.isEmpty()) continue;
        const auto path = QDir(directory).filePath(file);
        if (QFileInfo(path).isFile()) return path;
    }
    return {};
}

QStringList packageExtensionNames(const QString &id) {
    QStringList names;
    for (const auto &root : packageExtensionDirectories(id)) {
        for (const auto &directory : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const auto name = directory.fileName();
            if (!names.contains(name, Qt::CaseInsensitive) &&
                QFileInfo(QDir(directory.filePath()).filePath("element.ini")).isFile()) names.append(name);
        }
    }
    return names;
}

QString codePackRoot() {
    const auto configured = qEnvironmentVariable("HIASM_PACKS_DIR");
    if (!configured.isEmpty()) return configured;
    for (const auto &path : runtimePackRoots())
        if (QFileInfo::exists(path + "/cpp/code/codegen.ini")) return path;
    return {};
}

QString decodePackageText(const QByteArray &bytes) {
    return HiasmText::decode(bytes);
}

std::optional<QByteArray> encodeWindows1251(QStringView text) {
    QByteArray bytes;
    bytes.reserve(text.size());
    const QStringView extended(HiasmText::windows1251Extended);
    for (const auto ch : text) {
        if (ch.unicode() < 0x80) bytes.append(char(ch.unicode()));
        else if (ch >= u'А' && ch <= u'я') bytes.append(char(0xc0 + ch.unicode() - u'А'));
        else {
            const auto index = extended.indexOf(ch);
            if (index < 0) return std::nullopt;
            bytes.append(char(0x80 + index));
        }
    }
    return bytes;
}

QString packageDirectory(const QString &root, const QString &id) {
    static const QRegularExpression identifier(QStringLiteral("^[a-zA-Z0-9_]+$"));
    if (root.isEmpty() || !identifier.match(id).hasMatch()) return {};
    const QDir parent(root);
    const auto direct = parent.filePath(id);
    if (QFileInfo(direct).isDir()) return direct;
    for (const auto &dir : parent.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (!dir.fileName().compare(id, Qt::CaseInsensitive)) return dir.absoluteFilePath();
    return {};
}

QString packageDatabase(const QString &directory) {
    if (directory.isEmpty()) return {};
    for (const auto &name : {"elements.db", "Elements.db"}) {
        const auto path = QDir(directory).filePath(name);
        if (QFileInfo(path).isFile()) return path;
    }
    return {};
}

QString packageFormIconPath(const QString &root, const QString &pack) {
    if (root.isEmpty()) return {};
    const QDir packages(root);
    if (pack == "cpp") return packages.filePath("cpp/icon/Application.ico");
    if (pack == "_base") return packages.filePath("_base/icon/hiasm.png");
    return {};
}

static QString expandRoot(QString path) {
    static const QRegularExpression variable(QStringLiteral(R"(%([^%]+)%|\$\{([^}]+)\})"));
    auto matches = variable.globalMatch(path);
    QString expanded;
    qsizetype end = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto key = match.captured(match.captured(1).isEmpty() ? 2 : 1).toUtf8();
        expanded += path.mid(end, match.capturedStart() - end) + qEnvironmentVariable(key.constData(), match.captured());
        end = match.capturedEnd();
    }
    expanded += path.mid(end);
    expanded.replace(u'\\', u'/');
    if (expanded == "~" || expanded.startsWith("~/")) expanded.replace(0, 1, QDir::homePath());
    return expanded;
}

QStringList legacyInstallationRoots() {
    QStringList roots;
    QDir configDir;
    for (const auto &root : nativePackRoots()) {
        for (const auto *name : {"hiasm4/paths.ini", "_hiasm4/paths.ini"}) {
            QFile config(QDir(root).filePath(name));
            if (!config.open(QIODevice::ReadOnly)) continue;
            configDir = QFileInfo(config).absoluteDir();
            roots = decodePackageText(config.readAll()).split(u'\n');
            break;
        }
        if (!roots.isEmpty()) break;
    }
    if (qEnvironmentVariableIsSet("HIASM4_ROOTS"))
        roots = qEnvironmentVariable("HIASM4_ROOTS").split(u';');

    QStringList found;
    for (auto line : roots) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';') || line.startsWith('[')) continue;
        if (line.size() >= 2 && line.front() == '"' && line.back() == '"') line = line.mid(1, line.size() - 2);
        const auto installation = QFileInfo(configDir.absoluteFilePath(expandRoot(line))).canonicalFilePath();
        if (!installation.isEmpty() && !found.contains(installation)) found.append(installation);
    }
    return found;
}

QFileInfoList legacyPackDirectories() {
    QFileInfoList found;
    QSet<QString> seen{"_base", "cpp", "web", "modules"};
    static const QRegularExpression id(QStringLiteral("^[a-zA-Z0-9][a-zA-Z0-9_]*$"));
    for (const auto &root : legacyInstallationRoots()) {
        const auto elements = packageDirectory(root, "Elements");
        if (elements.isEmpty()) continue;
        for (const auto &dir : QDir(elements).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const auto name = dir.fileName().toLower();
            if (seen.contains(name) || !id.match(name).hasMatch() || resolveSchemePack(name) != name ||
                !nativePackagePath(name).isEmpty() ||
                !QFileInfo(dir.filePath() + "/conf").isDir() || packageDatabase(dir.filePath()).isEmpty()) continue;
            seen.insert(name);
            found.append(dir);
        }
    }
    return found;
}

bool isInLegacyInstallation(const QString &path) {
    if (path.isEmpty()) return false;
    // Resolve the closest existing ancestor so new paths and links are covered.
    QFileInfo location(QFileInfo(path).absoluteFilePath());
    while (!location.exists() && !location.dir().isRoot())
        location.setFile(location.absolutePath());
    const QString resolved = location.exists() ? location.canonicalFilePath() : location.absolutePath();
#ifdef Q_OS_WIN
    constexpr auto caseSensitivity = Qt::CaseInsensitive;
#else
    constexpr auto caseSensitivity = Qt::CaseSensitive;
#endif
    for (const auto &root : legacyInstallationRoots()) {
        if (!root.isEmpty() && (resolved.compare(root, caseSensitivity) == 0 ||
                               resolved.startsWith(root + '/', caseSensitivity))) return true;
    }
    return false;
}
