#include "legacy_build.h"
#include "legacy_snapshot.h"
#include "package_paths.h"
#include "scheme_diagram.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUuid>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }

struct Catalog {
    QString connection = QUuid::createUuid().toString();
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connection);
    ~Catalog() {
        db = {};
        QSqlDatabase::removeDatabase(connection);
    }
};

void runTool(QProcess &process, const QString &tool, const QStringList &args) {
    process.start(tool, args);
    if (!process.waitForStarted() || !process.waitForFinished(-1))
        fail(tool + ": " + process.errorString());
}

void invoke(const QString &tool, const QStringList &args, const QString &cwd, const QString &nativeArgs = {}) {
    QProcess process;
    process.setWorkingDirectory(cwd);
#ifdef Q_OS_WIN
    process.setNativeArguments(nativeArgs);
    runTool(process, tool, args);
#else
    Q_UNUSED(nativeArgs);
    runTool(process, legacyWineProgram(), QStringList{tool} + args);
#endif
    QTextStream(stdout) << decodePackageText(process.readAllStandardOutput()).replace("\r\n", "\n") << Qt::flush;
    QTextStream(stderr) << decodePackageText(process.readAllStandardError()).replace("\r\n", "\n") << Qt::flush;
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        fail(QStringLiteral("%1 failed (%2)").arg(QFileInfo(tool).fileName()).arg(process.exitCode()));
}

QString windowsPath(const QString &path, bool reverse = false) {
#ifdef Q_OS_WIN
    return reverse ? QDir::fromNativeSeparators(path) : QDir::toNativeSeparators(path);
#else
    const auto winepath = qEnvironmentVariable("HIASM_WINEPATH", QStringLiteral("winepath"));
    QProcess process;
    runTool(process, winepath, {reverse ? "-u" : "-w", path});
    const auto result = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 || result.isEmpty())
        fail(QStringLiteral("Could not map %1 through Wine: %2").arg(path, decodePackageText(process.readAllStandardError()).trimmed()));
    return result;
#endif
}

QString windowsJoin(const QString &directory, QString relative) {
    return directory + (directory.endsWith(u'\\') ? QString{} : QStringLiteral("\\")) + relative.replace(u'/', u'\\');
}

void copy(const QString &from, const QString &to) {
    if (!QFile::copy(from, to)) fail(QStringLiteral("Cannot copy %1 to %2").arg(from, to));
}

void copyCode(const QDir &source, const QDir &destination) {
    if (!source.exists()) fail(QStringLiteral("Package code directory is missing: %1").arg(source.path()));
    QDirIterator files(source.path(), QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const auto path = files.next();
        const auto target = destination.filePath(source.relativeFilePath(path));
        if (!QDir().mkpath(QFileInfo(target).absolutePath())) fail(QStringLiteral("Cannot stage package code"));
        copy(path, target);
    }
}

QString legacyFile(const QDir &directory, const QString &name) {
    const auto path = directory.filePath(name);
#ifndef Q_OS_WIN
    if (!QFileInfo(path).isFile()) {
        for (const auto &file : directory.entryInfoList(QDir::Files))
            if (file.fileName().compare(name, Qt::CaseInsensitive) == 0) return file.absoluteFilePath();
    }
#endif
    return path;
}

QString stageFlatAssembler(const QFileInfo &launcher, const QDir &work) {
    const auto compilerDirectory = launcher.absoluteDir();
    const auto assembler = legacyFile(compilerDirectory, "FASM.EXE");
    if (!QFileInfo(assembler).isFile()) fail(QStringLiteral("Flat Assembler is missing: %1").arg(assembler));
    if (packageDirectory(work.absolutePath(), "include").isEmpty()) {
        const auto includes = packageDirectory(compilerDirectory.absolutePath(), "include");
        if (includes.isEmpty()) fail(QStringLiteral("Flat Assembler include directory is missing: %1").arg(compilerDirectory.absolutePath()));
        copyCode(QDir(includes), QDir(work.filePath("include")));
    }

    QFile manifest(legacyFile(work, "WindowsXP.res"));
    if (manifest.exists()) {
        QFile resources(work.filePath("allres.res"));
        QFile combined(work.filePath("allresxp.res"));
        if (!manifest.open(QIODevice::ReadOnly) || !resources.open(QIODevice::ReadOnly) || !combined.open(QIODevice::WriteOnly))
            fail(QStringLiteral("Could not stage Flat Assembler resources"));
        const auto bytes = manifest.readAll() + resources.readAll();
        if (combined.write(bytes) != bytes.size() || !combined.flush())
            fail(QStringLiteral("Could not stage Flat Assembler resources"));
    }
    return assembler;
}

void activateLegacyTracing(const QDir &work, bool flatAssembler) {
    // Both stock runtimes enable tracing only after a Debug element is used.
    // For an IDE debug build, arm the same runtime in the private source copy.
    const auto path = work.filePath(flatAssembler ? "hiasm.inc" : "Debug.pas");
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) fail(input.errorString());
    auto source = QString::fromLatin1(input.readAll());
    input.close();
    const QRegularExpression switchDeclaration(flatAssembler ? QStringLiteral(R"(\b__trace_on[ \t]+db[ \t]+0\b)") :
        QStringLiteral(R"(\b_Init\s*:\s*boolean\s*;)"), QRegularExpression::CaseInsensitiveOption);
    const auto declaration = switchDeclaration.match(source);
    if (!declaration.hasMatch()) fail(QStringLiteral("Standard trace flag not found in %1").arg(path));
    source.replace(declaration.capturedStart(), declaration.capturedLength(),
        flatAssembler ? QStringLiteral("__trace_on db 1") : QStringLiteral("_Init: boolean = true;"));
    QSaveFile updated(path);
    const auto bytes = source.toLatin1();
    if (!updated.open(QIODevice::WriteOnly) || updated.write(bytes) != bytes.size() || !updated.commit())
        fail(updated.errorString());
}

void publish(const QString &from, const QString &to) {
    QFile source(from);
    QSaveFile target(to);
    if (!source.open(QIODevice::ReadOnly)) fail(from + ": " + source.errorString());
    if (!target.open(QIODevice::WriteOnly)) fail(to + ": " + target.errorString());
    while (!source.atEnd()) {
        const auto chunk = source.read(1024 * 1024);
        if (chunk.isEmpty() || target.write(chunk) != chunk.size()) fail(QStringLiteral("Cannot publish %1").arg(to));
    }
    if (!target.commit()) fail(to + ": " + target.errorString());
}
}

QString legacyWineProgram() {
    const auto configured = qEnvironmentVariable("HIASM_WINE", QStringLiteral("wine"));
    return QStandardPaths::findExecutable(configured);
}

QString legacyCodegenBridge() {
    const QDir app(QCoreApplication::applicationDirPath());
    QString path = app.filePath("hiasm4_cgbridge.exe");
#ifdef HIASM_BUILD_BRIDGE
    if (!QFileInfo(path).isFile()) path = QStringLiteral(HIASM_BUILD_BRIDGE);
#endif
    const QFileInfo bridge(qEnvironmentVariable("HIASM4_CGBRIDGE", path));
    return bridge.isFile() ? bridge.absoluteFilePath() : QString{};
}

bool legacyDebugEntry(const QString &pack, const QString &entry) {
    if (pack == "fasm") return entry == "MainForm";
    return pack == "delphi" && (entry == "MainForm" || entry == "SimpleForm" || entry == "Console");
}

QString schemePackage(const QString &source) {
    for (const auto &line : source.split(u'\n')) {
        const auto text = line.trimmed();
        if (text.isEmpty() || text.startsWith('*') || text.startsWith("ver(") || text.startsWith("Pos(")) continue;
        if (text.startsWith("Make(") && text.endsWith(')')) return text.mid(5, text.size() - 6).trimmed().toLower();
        break;
    }
    return {};
}

QList<CompilerProfile> legacyCompilerProfiles(const QString &package) {
    for (const auto &dir : legacyPackDirectories()) {
        if (dir.fileName().compare(package, Qt::CaseInsensitive) != 0) continue;
        const auto root = QDir::cleanPath(QDir(dir.absolutePath()).absoluteFilePath(".."));
        Catalog catalog;
        catalog.db.setConnectOptions("QSQLITE_OPEN_READONLY");
        catalog.db.setDatabaseName(QDir(root).filePath("Int/hiasm.db"));
        if (!catalog.db.open()) return {};
        QSqlQuery query(catalog.db);
        query.prepare("SELECT c.id, CAST(c.name AS BLOB), c.ext, CAST(c.path AS BLOB), CAST(c.cmd AS BLOB), pc.active "
                      "FROM compilers c JOIN pack_compilers pc ON pc.cmp_id=c.id JOIN packs p ON p.id=pc.pack_id "
                      "WHERE lower(p.codename)=:package ORDER BY c.id");
        query.bindValue(":package", package);
        if (!query.exec()) return {};
        const auto overrides = studioSettings().value("build/legacyOverrides").toMap();
        QList<CompilerProfile> profiles;
        while (query.next()) {
            const auto id = QStringLiteral("legacy:%1:%2").arg(root, query.value(0).toString());
            const auto values = overrides.value(id).toMap();
            profiles.append({id, decodePackageText(query.value(1).toByteArray()),
                values.value("extension", query.value(2)).toString(),
                values.value("program", decodePackageText(query.value(3).toByteArray())).toString(),
                values.value("arguments", decodePackageText(query.value(4).toByteArray())).toString(), root,
                query.value(5).toBool()});
        }
        return profiles;
    }
    return {};
}

LegacyProject legacyProject(const QString &package, const SchemeDiagram &diagram) {
    if (package.isEmpty()) return {};
    for (const auto &root : nativePackRoots()) {
        const auto dir = packageDirectory(root, package);
        if (!dir.isEmpty() && QFileInfo(dir + "/conf").isDir()) return {};
    }
    for (const auto &dir : legacyPackDirectories()) {
        if (dir.fileName().compare(package, Qt::CaseInsensitive) != 0) continue;
        LegacyProject result;
        result.directory = dir.absoluteFilePath();
        result.root = QDir::cleanPath(QDir(dir.absolutePath()).absoluteFilePath(".."));
        Catalog catalog;
        catalog.db.setConnectOptions("QSQLITE_OPEN_READONLY");
        catalog.db.setDatabaseName(QDir(result.root).filePath("Int/hiasm.db"));
        if (!catalog.db.open()) fail(QStringLiteral("Cannot read HiAsm 4 catalog for %1 (%2): %3")
            .arg(package, catalog.db.databaseName(), catalog.db.lastError().text()));
        QSqlQuery query(catalog.db);
        query.prepare("SELECT pr.entry, pr.ext, CAST(pr.make AS BLOB), CAST(c.path AS BLOB), CAST(c.cmd AS BLOB), c.ext "
                      "FROM projects pr JOIN packs p ON p.id=pr.pack_id "
                      "LEFT JOIN pack_compilers pc ON pc.pack_id=p.id AND pc.active=1 "
                      "LEFT JOIN compilers c ON c.id=pc.cmp_id WHERE lower(p.codename)=:package");
        query.bindValue(":package", package);
        if (!query.exec()) fail(query.lastError().text());
        QList<LegacyProject> entries;
        while (query.next()) {
            auto item = result;
            item.entry = query.value(0).toString();
            item.suffix = query.value(1).toString();
            item.maker = decodePackageText(query.value(2).toByteArray());
            item.compiler = decodePackageText(query.value(3).toByteArray());
            item.arguments = decodePackageText(query.value(4).toByteArray());
            item.sourceExtension = query.value(5).toString();
            entries.append(item);
        }
        if (!diagram.layers.isEmpty()) {
            for (const auto &element : diagram.layers.first().elements)
                for (auto item : entries)
                    if (element.name.compare(item.entry, Qt::CaseInsensitive) == 0) {
                        static const QRegularExpression extension("^[A-Za-z0-9]+$");
                        const auto selected = compilerSelection(package);
                        const auto overrides = studioSettings().value("build/legacyOverrides").toMap();
                        if (!selected.isEmpty() || !overrides.isEmpty())
                            for (const auto &profile : legacyCompilerProfiles(package)) {
                                if (profile.id != selected && !(selected.isEmpty() && profile.active && overrides.contains(profile.id))) continue;
                                item.compiler = profile.program;
                                item.arguments = profile.arguments;
                                item.sourceExtension = profile.extension;
                                break;
                            }
                        if (item.compiler.isEmpty() && (package == "python" || package == "vbs")) {
                            item.sourceExtension = item.suffix;
                            item.sourceOnly = true;
                        }
                        if (!extension.match(item.suffix).hasMatch() || !extension.match(item.sourceExtension).hasMatch() ||
                            item.maker.isEmpty() || (!item.sourceOnly && item.compiler.isEmpty()))
                            fail(QStringLiteral("HiAsm 4 project %1 has no build configuration in Int/hiasm.db").arg(item.entry));
                        return item;
                    }
        }
        fail(QStringLiteral("No project entry for %1 in HiAsm 4 Int/hiasm.db").arg(package));
    }
    return {};
}

void buildLegacyScheme(const LegacyProject &project, const SchemeDiagram &diagram,
                       const QString &name, const QString &output, bool debug) {
#ifndef Q_OS_WIN
    if (legacyWineProgram().isEmpty())
        fail(QStringLiteral("The x86 HiAsm 4 CodeGen bridge requires Wine with 32-bit Windows support. Set HIASM_WINE if Wine is outside PATH."));
#endif
    if (project.maker.contains(u'\\') || QFileInfo(project.maker).fileName() != project.maker)
        fail(QStringLiteral("Invalid HiAsm 4 project maker name"));
    const auto bridgeFile = legacyCodegenBridge();
    if (bridgeFile.isEmpty()) fail(QStringLiteral("The x86 HiAsm 4 CodeGen bridge is missing. Build with -DHIASM_BUILD_CGBRIDGE=ON or set HIASM4_CGBRIDGE."));
    const auto debugPort = qEnvironmentVariable("HIASM4_DEBUG_PORT").toUShort();
    const auto debugMap = qEnvironmentVariable("HIASM4_DEBUG_MAP");
    if (debug && (!debugPort || debugMap.isEmpty() || isInLegacyInstallation(debugMap)))
        fail(QStringLiteral("Start the HiAsm 4 debugger from the IDE to set up its loopback connection."));
    QTemporaryDir temp(QDir::temp().filePath("hiasm-legacy-XXXXXX"));
    if (!temp.isValid()) fail(temp.errorString());
    const QDir work(temp.path()), root(project.root), pack(project.directory);
    const auto sourceName = "HiAsm." + project.sourceExtension;
    const auto artifactName = "HiAsm." + project.suffix;
    const bool flatAssembler = pack.dirName().compare("fasm", Qt::CaseInsensitive) == 0;
    const auto bridge = work.filePath("host/hiasm4_cgbridge.exe");
    const auto staged = "result/" + artifactName;
    try {
        if (!work.mkpath("host/Elements/Delphi") || !work.mkpath("result")) fail(QStringLiteral("Cannot create legacy build directories"));
        copyCode(QDir(pack.filePath("code")), work);
        if (debug) activateLegacyTracing(work, flatAssembler);
        copy(bridgeFile, bridge);
        const auto ftcg = pack.filePath("FTCG_CodeGen.dll");
        if (QFileInfo::exists(ftcg)) copy(ftcg, work.filePath("host/Elements/Delphi/FTCG_CodeGen.dll"));
        const auto workWin = windowsPath(work.absolutePath()), rootWin = windowsPath(root.absolutePath());
        const auto workPath = [&](const QString &file) { return windowsJoin(workWin, file); };
        const auto rootPath = [&](const QString &file) { return windowsJoin(rootWin, file); };
        const auto packRelative = root.relativeFilePath(pack.absolutePath());
        const auto maker = rootPath(packRelative + "/make/" + project.maker);
        const auto source = workPath(sourceName);
        const auto snapshot = work.filePath("scheme.json");
        QFile json(snapshot);
        const auto bytes = QJsonDocument(legacySnapshot(project, diagram, name, workWin)).toJson(QJsonDocument::Compact);
        if (!json.open(QIODevice::WriteOnly) || json.write(bytes) != bytes.size() || !json.flush())
            fail(snapshot + ": " + json.errorString());
        json.close();

        QStringList generation{"--codegen", rootPath(packRelative + "/CodeGen.dll"), "--make", maker,
            "--scheme", workPath("scheme.json"), "--work", workWin, "--project", source};
        const auto points = QStringLiteral("debug-points.tsv");
        if (debug) {
            generation += {"--debug-port", QString::number(debugPort), "--debug-map", workPath(points)};
            if (flatAssembler) generation.append("--debug-destination-handles");
        }
        if (!project.sourceOnly) generation += {"--rc", workPath("allres.rc"), "--default-icon", rootPath("Int/main.ico")};
        invoke(bridge, generation, work.path());
        if (project.sourceOnly) {
            publish(work.filePath(sourceName), output);
            return;
        }
        invoke(root.filePath("compiler/GoRC.exe"), {"/r", "allres.rc"}, work.path());
        if (!QFileInfo::exists(work.filePath("allres.res"))) fail(QStringLiteral("GoRC did not produce allres.res"));

        QString compiler = project.compiler;
        compiler.replace(u'\\', u'/');
        compiler.replace("%curdir%", root.absolutePath() + '/');
        static const QRegularExpression windowsAbsolute(QStringLiteral(R"(^(?:[A-Za-z]:/|//))"));
        if (windowsAbsolute.match(compiler).hasMatch()) compiler = windowsPath(compiler, true);
        const QFileInfo specified(QDir::cleanPath(root.absoluteFilePath(compiler)));
        compiler = legacyFile(specified.absoluteDir(), specified.fileName());
        if (!QFileInfo(compiler).isFile()) fail(QStringLiteral("HiAsm 4 compiler is missing: %1").arg(compiler));
        const auto substitute = [&](QString templateArgument) {
            return templateArgument.replace("%fname%", source).replace("%opath%", workPath({}))
                .replace("%upath%", workWin).replace("%curdir%", rootPath({})).replace("%oname%", artifactName);
        };
        QString compilerCwd = work.path();
        const QFileInfo original(compiler);
        if (original.fileName().compare("fasm.cmd", Qt::CaseInsensitive) == 0) {
            // The bundled wrapper assumes fasm.exe is on PATH and waits for keyboard input.
            compiler = stageFlatAssembler(original, work);
        } else if (original.fileName().compare("dcc32.exe", Qt::CaseInsensitive) == 0) {
            // Delphi resolves its RTL and RLINK32 relative to the compiler directory.
            // Stage that directory so even compiler side files stay outside the installation.
            compilerCwd = work.filePath("compiler");
            copyCode(original.absoluteDir(), QDir(compilerCwd));
            compiler = QDir(compilerCwd).filePath(original.fileName());
        }
#ifdef Q_OS_WIN
        invoke(compiler, {}, compilerCwd, substitute(project.arguments));
#else
        auto arguments = QProcess::splitCommand(project.arguments);
        for (auto &argument : arguments) argument = substitute(argument);
        invoke(compiler, arguments, compilerCwd);
#endif
        QString artifact = work.filePath(artifactName);
        if (!QFileInfo(artifact).isFile()) {
            // The .NET maker writes the assembly name into its project file.
            QFile generated(work.filePath(sourceName));
            if (generated.open(QIODevice::ReadOnly)) {
                static const QRegularExpression assembly("<AssemblyName>([^<>/\\\\]+)</AssemblyName>");
                const auto match = assembly.match(decodePackageText(generated.readAll()));
                if (match.hasMatch()) artifact = work.filePath(match.captured(1) + '.' + project.suffix);
            }
        }
        if (!QFileInfo(artifact).isFile()) fail(QStringLiteral("The HiAsm 4 compiler did not produce %1").arg(artifact));
        invoke(bridge, {"--complete", "--make", maker, "--project", source, "--app", workPath(staged)}, work.path());
        if (debug) publish(work.filePath(points), debugMap);
        publish(QFileInfo(work.filePath(staged)).isFile() ? work.filePath(staged) : artifact, output);
    } catch (const std::exception &) {
        QTextStream(stderr) << "HiAsm 4 workspace kept for inspection: " << work.path() << Qt::endl;
        temp.setAutoRemove(false);
        throw;
    }
}
