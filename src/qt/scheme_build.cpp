#include "scheme_build.h"
#include "scheme_codegen.h"
#include "fasm_build.h"
#include "example_build_windows.h"
#include "legacy_build.h"
#include "scheme_diagram.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include "package_paths.h"
#include <QTemporaryDir>
#include <QTextStream>
#include <stdexcept>
#include <utility>

namespace {
void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }

QString tool(const char *variable, const QStringList &candidates, const QString &name) {
    const QString override = qEnvironmentVariable(variable);
    if (!override.isEmpty()) return override;
    for (const auto &candidate : candidates)
        if (QFileInfo(candidate).isExecutable()) return candidate;
    return QStandardPaths::findExecutable(name);
}

void execute(const QString &command, const QStringList &args, const QProcessEnvironment &env) {
    QProcess process;
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(command, args);
    if (!process.waitForStarted()) fail(command + ": " + process.errorString());
    if (!process.waitForFinished(-1) || process.exitStatus() != QProcess::NormalExit || process.exitCode())
        fail(QStringLiteral("%1 failed (%2)").arg(command).arg(process.exitCode()));
}

void writeFile(const QString &path, const QByteArray &bytes) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        fail(path + ": " + file.errorString());
}

#ifdef Q_OS_WIN
QByteArray versionResource(const GeneratedScheme &scheme) {
    QStringList parts;
    const auto fields = scheme.version.split(u'.');
    for (int i = 0; i < 4; ++i) parts.append(QString::number(qBound(0, fields.value(i).toInt(), 65535)));
    const auto fixed = parts.join(u',').toLatin1();
    auto literal = [](const QString &text) {
        QByteArray result = "L\"";
        for (const auto ch : text) {
            if (ch.isNull()) continue;
            result += "\\x" + QByteArray::number(ch.unicode(), 16).rightJustified(4, '0');
        }
        return result + '"';
    };
    QByteArray resource = "1 VERSIONINFO\nFILEVERSION " + fixed + "\nPRODUCTVERSION " + fixed +
        "\nFILEFLAGSMASK 0x3fL\nFILEOS 0x40004L\nFILETYPE " +
        QByteArray::number(sharedArtifact(scheme.type) ? 2 : 1) +
        "\nBEGIN\n BLOCK \"StringFileInfo\"\n BEGIN\n  BLOCK \"040904b0\"\n  BEGIN\n";
    const std::pair<const char *, QString> values[] = {
        {"FileVersion", scheme.version}, {"ProductVersion", scheme.version}, {"FileDescription", scheme.description},
        {"InternalName", scheme.internalName}, {"Comments", scheme.contact}
    };
    for (const auto &[name, value] : values)
        if (!value.isEmpty()) resource += "   VALUE \"" + QByteArray(name) + "\", " + literal(value) + '\n';
    resource += "  END\n END\n BLOCK \"VarFileInfo\"\n BEGIN\n  VALUE \"Translation\", 0x0409, 1200\n END\nEND\n";
    return resource;
}

void deployFile(const QString &source, const QString &destination) {
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly)) fail(source + ": " + input.errorString());
    const auto bytes = input.readAll();
    QFile existing(destination);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == bytes) return;
    existing.close();
    writeFile(destination, bytes);
}
#endif

QString ruffleBundle(const QString &packs) {
    const QString configured = qEnvironmentVariable("HIASM_RUFFLE_DIR");
    const QDir cpp(packs + "/cpp");
    const QStringList candidates = configured.isEmpty()
        ? QStringList{cpp.absoluteFilePath("qt/ruffle"),
                      cpp.absoluteFilePath("thirdparty/ruffle/web/packages/selfhosted/dist")}
        : QStringList{QDir(configured).absolutePath()};
    for (const auto &candidate : candidates) {
        const QDir bundle(candidate);
        if (QFileInfo::exists(bundle.filePath("ruffle.js")) &&
            !bundle.entryList({"*.wasm"}, QDir::Files).isEmpty())
            return bundle.absolutePath();
    }
    fail(QStringLiteral("Flash requires Ruffle Self-Hosted. Build packs/cpp/thirdparty/ruffle/web or set "
                        "HIASM_RUFFLE_DIR to the directory with ruffle.js and its .wasm files."));
    return {};
}

QString packPath() {
    const auto path = codePackRoot();
    if (!path.isEmpty()) return path;
    fail(QStringLiteral("C++ package not found (HIASM_PACKS_DIR)"));
    return {};
}

void compileCpp(const QString &text, const QString &name, const QString &output, bool generateOnly, bool debug,
                bool componentModule = false) {
    const auto cppPackage = componentModule ? nativePackagePath("cpp") : QString();
    const QString packs = cppPackage.isEmpty() ? packPath() : QFileInfo(cppPackage).absolutePath();
    const QString compilerDir = QDir(packs).absoluteFilePath("cpp/compiler");
#ifdef Q_OS_WIN
    const QString libName = "/CodeGen.dll";
    const QString suffix = ".exe";
#elif defined(Q_OS_MACOS)
    const QString libName = "/libCodeGen.dylib";
    const QString suffix;
#else
    const QString libName = "/libCodeGen.so";
    const QString suffix;
#endif
    QString library = compilerDir + libName;
    if (!QFileInfo::exists(library))
        library = QCoreApplication::applicationDirPath() + "/packs/cpp/compiler" + libName;
    auto generated = generateCppScheme(text, packs, library, name, debug, componentModule);
    if (componentModule) {
        const QByteArray entry = "int main(int argc, char **argv)";
        if (generated.type != ProjectType::Form || generated.source.count(entry) != 1)
            fail(QStringLiteral("FASM2 components require a MainForm entry."));
        generated.source.replace(entry, "static int hiasmFasm2Main(int argc, char **argv)");
        generated.source += "\n#include <windows.h>\n#include <shellapi.h>\n"
            "extern \"C\" __declspec(dllexport) int HiasmRunComponents() {\n"
            "    int argc = 0;\n"
            "    auto *arguments = CommandLineToArgvW(GetCommandLineW(), &argc);\n"
            "    if (!arguments) return 1;\n"
            "    QList<QByteArray> encoded;\n"
            "    for (int i = 0; i < argc; ++i) encoded.append(QString::fromWCharArray(arguments[i]).toLocal8Bit());\n"
            "    LocalFree(arguments);\n"
            "    QList<char *> argv;\n"
            "    for (auto &argument : encoded) argv.append(argument.data());\n"
            "    argv.append(nullptr);\n"
            "    return hiasmFasm2Main(argc, argv.data());\n"
            "}\n";
    }
    if (generateOnly || textArtifact(generated.type)) {
        writeFile(output, generated.source);
        return;
    }

    QTemporaryDir temp;
    if (!temp.isValid()) fail(temp.errorString());
    const QString source = temp.filePath("scheme.cpp");
    writeFile(source, generated.source);
    const QString bundledQt = compilerDir + "/qt6";
    QString prefix = qEnvironmentVariable("HIASM_QT_DIR",
        QFileInfo::exists(bundledQt + "/lib/cmake/Qt6/Qt6Config.cmake") ? bundledQt :
        QStringLiteral(HIASM_BUILD_QT_PREFIX));
    const bool web = generated.webWidgets.needsWebEngine();
#ifndef Q_OS_WIN
    if (web) prefix = qEnvironmentVariable("HIASM_WEB_QT_DIR", prefix);
#endif
    const QString ruffle = generated.webWidgets.flash ? ruffleBundle(packs) : QString();
    const QString bundledBin = compilerDir + "/llvm-mingw/bin";
    const QString compilerBin = qEnvironmentVariable("HIASM_QT_COMPILER_DIR",
        QDir(bundledBin).exists() ? bundledBin : QFileInfo(QStringLiteral(HIASM_BUILD_COMPILER)).absolutePath());
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", compilerBin + QDir::listSeparator() + prefix + "/bin" + QDir::listSeparator() + env.value("PATH"));
    const QString compiler = tool("CXX", {compilerBin + "/" + QFileInfo(QStringLiteral(HIASM_BUILD_COMPILER)).fileName()},
                                  "c++");
    const QString cmake = tool("HIASM_CMAKE", {compilerDir + "/tools/bin/cmake" + suffix, QStringLiteral(HIASM_BUILD_CMAKE)}, "cmake");
    const QString ninja = tool("HIASM_NINJA", {compilerDir + "/tools/bin/ninja" + suffix, QStringLiteral(HIASM_BUILD_NINJA)}, "ninja");
    if (cmake.isEmpty() || compiler.isEmpty() || ninja.isEmpty())
        fail(QStringLiteral("CMake, Ninja and a compatible C++ compiler are required."));
    const QString build = temp.filePath("build");
    const QString config = generated.release && !debug ? "Release" : "Debug";
    QStringList configure{"-S", packs + "/cpp/qt", "-B", build, "-G", "Ninja",
                    "-DCMAKE_PREFIX_PATH=" + prefix, "-DCMAKE_BUILD_TYPE=" + config,
                    "-DCMAKE_CXX_COMPILER=" + compiler, "-DCMAKE_MAKE_PROGRAM=" + ninja,
                    "-DHIASM_SOURCE=" + source,
                    QString("-DHIASM_LIBRARY=") + (sharedArtifact(generated.type) ? "ON" : "OFF"),
                    QString("-DHIASM_WORKER=") + (generated.type == ProjectType::Worker || generated.type == ProjectType::WindowsService ? "ON" : "OFF"),
                    QString("-DHIASM_COM=") + (generated.type == ProjectType::ComExtension ? "ON" : "OFF"),
                    "-DHIASM_SUFFIX=" + artifactSuffix(generated.type),
                    QString("-DHIASM_CORE=") + (generated.core ? "ON" : "OFF"),
                    QString("-DHIASM_CONSOLE=") + (generated.gui ? "OFF" : "ON")};
    if (componentModule) configure << "-DHIASM_FASM2_COMPONENTS=ON";
    if (generated.sdkControl) configure << "-DHIASM_SDK_CONTROL=ON";
    if (generated.activeX) configure << "-DHIASM_ACTIVEX=ON";
    if (generated.taskProgress) configure << "-DHIASM_TASK_PROGRESS=ON";
    const bool network = generated.source.contains("#include \"network_ports.h\"") ||
        generated.source.contains("#include \"system_inventory.h\"") ||
        generated.source.contains("#include \"system_devices.h\"") ||
        generated.source.contains("#include \"system_mailslot.h\"");
    const bool sql = generated.source.contains("#include \"sql_ports.h\"");
    const bool linguist = generated.source.contains("#include \"linguist_translations.h\"");
    const bool serial = generated.source.contains("#include \"serial_ports.h\"");
    const bool multimedia = generated.source.contains("#include \"media_ports.h\"") ||
        generated.source.contains("#include \"system_camera.h\"");
    const bool printer = generated.source.contains("#include \"system_printer.h\"");
    if (network) configure << "-DHIASM_NETWORK=ON";
    if (sql) configure << "-DHIASM_SQL=ON";
    if (linguist) configure << "-DHIASM_LINGUIST=ON";
    if (generated.source.contains("#define HIASM_DESIGNER_OPENGL")) configure << "-DHIASM_OPENGL_WIDGET=ON";
    if (generated.source.contains("#include \"tool_script.h\"")) configure << "-DHIASM_TOOL_SCRIPT=ON";
    const bool gentee = generated.source.contains("#include \"tool_gentee.h\"");
    if (gentee) configure << "-DHIASM_GENTEE=ON";
    if (generated.source.contains("#include \"tool_crypto.h\"")) configure << "-DHIASM_TOOL_CRYPTO=ON";
    if (generated.source.contains("#include \"string_encoding.h\"")) configure << "-DHIASM_ICONV=ON";
    if (generated.source.contains("#include \"file_ports.h\"") || generated.source.contains("#include \"file_storage.h\""))
        configure << "-DHIASM_FILE_PORTS=ON";
    if (generated.source.contains("#include \"file_lzma.h\"")) configure << "-DHIASM_LZMA=ON";
    if (serial) configure << "-DHIASM_SERIALPORT=ON";
    if (multimedia) configure << "-DHIASM_MULTIMEDIA=ON";
    if (generated.source.contains("#include \"media_capture.h\"")) configure << "-DHIASM_MEDIA_CAPTURE=ON";
    if (printer) configure << "-DHIASM_PRINTSUPPORT=ON";
    auto flags = qEnvironmentVariable("HIASM_CXX_FLAGS");
    if (!flags.isEmpty()) configure << "-DCMAKE_CXX_FLAGS_INIT=" + flags.replace(u'\r', u' ').replace(u'\n', u' ');
    if (web)
        configure << "-DHIASM_WEBENGINE=ON" << "-DHIASM_RUFFLE_DIR=" + ruffle;
#ifdef Q_OS_WIN
    if (web) configure << "-DHIASM_WEBVIEW2_CACHE=" + QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (!generated.version.isEmpty() || !generated.description.isEmpty() ||
        !generated.internalName.isEmpty() || !generated.contact.isEmpty()) {
        const auto resource = temp.filePath("version.rc");
        writeFile(resource, versionResource(generated));
        configure << "-DHIASM_VERSION_RESOURCE=" + resource;
    }
#endif
    execute(cmake, configure, env);
    execute(cmake, {"--build", build, "--config", config}, env);
    const auto executable = build + "/program" + (componentModule ? QStringLiteral(".dll") : artifactSuffix(generated.type));
#ifdef Q_OS_WIN
    const auto destination = QFileInfo(output).absoluteDir();
    if (!destination.mkpath("."))
        fail(QStringLiteral("Cannot create build directory: %1").arg(destination.absolutePath()));
    if (generated.gui) {
        const auto deploy = QDir(prefix).absoluteFilePath("bin/windeployqt.exe");
        execute(deploy, {"--no-translations", "--include-plugins", "qoffscreen",
                         "--dir", destination.absolutePath(), executable}, env);
    }
    if (web) deployFile(build + "/WebView2Loader.dll", destination.filePath("WebView2Loader.dll"));
    if (gentee) deployFile(build + "/hiasm-gentee-host.exe", destination.filePath("hiasm-gentee-host.exe"));
    // windeployqt can omit MinGW libraries. Console and service builds need them too.
    const auto compilerPath = QStandardPaths::findExecutable(
        compiler, env.value("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts));
    const QDir runtimeBin(compilerPath.isEmpty() ? compilerBin : QFileInfo(compilerPath).absolutePath());
    const QDir qtBin(QDir(prefix).filePath("bin"));
    for (const auto *runtime : {"libc++.dll", "libunwind.dll", "libwinpthread-1.dll",
                                "libstdc++-6.dll", "libgcc_s_seh-1.dll"}) {
        const auto fromCompiler = runtimeBin.filePath(runtime);
        const auto path = QFileInfo(fromCompiler).isFile() ? fromCompiler : qtBin.filePath(runtime);
        if (QFileInfo(path).isFile()) {
            deployFile(path, destination.filePath(runtime));
        }
    }
#endif
    QFile binary(executable);
    if (!binary.open(QIODevice::ReadOnly)) fail(binary.errorString());
    QSaveFile result(output);
    if (!result.open(QIODevice::WriteOnly)) fail(result.errorString());
    while (!binary.atEnd()) {
        const auto chunk = binary.read(1024 * 1024);
        if (chunk.isEmpty() || result.write(chunk) != chunk.size()) fail(QStringLiteral("Failed to copy executable"));
    }
    if (!result.setPermissions(binary.permissions()) || !result.commit()) fail(result.errorString());
    if (!componentModule) QTextStream(stdout) << output << Qt::endl;
}

int compile(const QString &scheme, const QString &output, bool generateOnly, bool debug) {
    QFile file(scheme);
    if (!file.open(QIODevice::ReadOnly)) fail(scheme + ": " + file.errorString());
    const auto bytes = file.readAll();
    if (bytes.contains('\0') || (bytes.startsWith("\xef\xbb\xbf") && !bytes.isValidUtf8()))
        fail(QStringLiteral("Invalid scheme encoding"));
    QString text = decodePackageText(bytes);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    const auto package = resolveSchemePack(schemePackage(text));
    const auto name = QFileInfo(scheme).completeBaseName();
    if (package == "fasm2" && buildFasmScheme(text, name, output, generateOnly, debug)) return 0;
    if (!package.isEmpty() && package != "cpp" && package != "_base" && package != "web" && package != "modules") {
        const auto diagram = readSchemeDiagram(text);
        if (diagram.errorLine) fail(QStringLiteral("Invalid scheme at line %1").arg(diagram.errorLine));
        const auto legacy = legacyProject(package, diagram);
        if (legacy.directory.isEmpty())
            fail(QStringLiteral("Package %1 is not configured. Check HIASM4_ROOTS or packs/_hiasm4/paths.ini.").arg(package));
        if (generateOnly) fail(QStringLiteral("HiAsm 4 produces a multi-file project. Use --build to compile it."));
        if (debug && !legacyDebugEntry(package, legacy.entry))
            fail(QStringLiteral("Scheme debugging is unavailable for this HiAsm 4 project type."));
        buildLegacyScheme(legacy, diagram, name, output, debug);
        QTextStream(stdout) << output << Qt::endl;
    } else {
        compileCpp(text, name, output, generateOnly, debug);
    }
    return 0;
}
}

void buildFasm2ComponentModule(const QString &source, const QString &name, const QString &output, bool generateOnly) {
    compileCpp(source, name, output, generateOnly, false, true);
}

int buildSchemeCommand(const QStringList &args, bool generateOnly, bool debug) {
    if (args.size() != 2) {
        QTextStream(stderr) << "Usage: hiasm --build|--build-debug|--generate <scheme.sha> <output>" << Qt::endl;
        return 2;
    }
    try {
        const auto input = QFileInfo(args[0]);
        const auto output = QFileInfo(args[1]);
        if (input == output) fail(QStringLiteral("The output must differ from the scheme"));
        if (isInLegacyInstallation(output.absoluteFilePath()))
            fail(QStringLiteral("Cannot write build output inside a HiAsm 4 installation"));
#ifdef Q_OS_WIN
        if (!generateOnly) {
            if (const auto example = installedExampleBuild(output.absoluteFilePath(), installedPacksDirectory())) {
                bool needsPermission = buildAccessDenied(output.absoluteFilePath());
                if (!needsPermission && !output.absoluteDir().exists()) {
                    const bool created = output.absoluteDir().mkpath(".");
                    needsPermission = buildAccessDenied(output.absoluteFilePath());
                    if (!created && !needsPermission)
                        fail(QCoreApplication::translate("MainWindow", "Could not create the build directory.")
                            + ' ' + output.absolutePath());
                }
                if (needsPermission) {
                    QTemporaryDir staging;
                    if (!staging.isValid()) fail(staging.errorString());
                    const QDir stagedBuild(staging.filePath("build/" + example->configuration));
                    if (!stagedBuild.mkpath("."))
                        fail(QCoreApplication::translate("MainWindow", "Could not create the temporary build directory."));
                    const auto artifact = stagedBuild.filePath(output.fileName());
                    const int code = compile(input.absoluteFilePath(), artifact, false, debug);
                    if (code != 0) return code;
                    QTextStream(stdout) << QCoreApplication::translate("MainWindow", "Copying build files to %1.")
                        .arg(output.absolutePath()) << Qt::endl;
                    if (const auto error = publishExampleBuild(staging.path(), *example); !error.isEmpty()) fail(error);
                    if (!QFileInfo(output.absoluteFilePath()).isFile())
                        fail(QCoreApplication::translate("MainWindow", "The build output file is missing: %1.")
                            .arg(output.absoluteFilePath()));
                    QTextStream(stdout) << output.absoluteFilePath() << Qt::endl;
                    return 0;
                }
            }
        }
#endif
        return compile(input.absoluteFilePath(), output.absoluteFilePath(), generateOnly, debug);
    } catch (const std::exception &e) {
        QTextStream(stderr) << QString::fromUtf8(e.what()) << Qt::endl;
        return 1;
    }
}
