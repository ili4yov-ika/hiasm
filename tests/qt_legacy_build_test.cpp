#include "main_window.h"
#include "scheme_editor.h"
#include "legacy_build.h"
#include "legacy_snapshot.h"
#include "package_paths.h"
#include "scheme_diagram.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QFileDialog>
#include <QPushButton>
#include <QToolButton>
#include <QtEndian>
#include <cstdio>
#include <functional>
#include <windows.h>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #condition); return 1; } } while (false)

namespace {
template <typename Condition>
bool waitFor(Condition condition, int timeout = 15000) {
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < timeout) {
        QApplication::processEvents();
        QThread::msleep(10);
    }
    return condition();
}

QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString windowText(HWND window) {
    wchar_t text[256]{};
    GetWindowTextW(window, text, 256);
    return QString::fromWCharArray(text);
}

struct WindowSearch {
    DWORD pid;
    QString title;
    bool dialog = false;
    HWND result = nullptr;
};

BOOL CALLBACK findWindow(HWND window, LPARAM data) {
    auto &search = *reinterpret_cast<WindowSearch *>(data);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != search.pid || !IsWindowVisible(window) ||
        (!search.title.isNull() && windowText(window) != search.title)) return TRUE;
    wchar_t cls[32]{};
    GetClassNameW(window, cls, 32);
    const auto windowClass = QString::fromWCharArray(cls);
    if (windowClass == "obj_App" || (windowClass == "#32770") != search.dialog) return TRUE;
    search.result = window;
    return FALSE;
}

LRESULT controlMessage(HWND control, UINT message, WPARAM wParam = 0, LPARAM lParam = 0) {
    DWORD_PTR value = 0;
    return SendMessageTimeoutW(control, message, wParam, lParam, SMTO_ABORTIFHUNG, 300, &value) ? LRESULT(value) : -1;
}

QString controlText(HWND control) {
    std::wstring text(65536, L'\0');
    const auto read = controlMessage(control, WM_GETTEXT, text.size(), LPARAM(text.data()));
    return read > 0 ? QString::fromWCharArray(text.data(), read) : QString{};
}

struct ControlSearch {
    QString classSuffix;
    QString caption;
    HWND result = nullptr;
};

HWND control(HWND parent, const QString &type, const QString &caption = {}) {
    ControlSearch search{type, caption};
    EnumChildWindows(parent, [](HWND child, LPARAM data) -> BOOL {
        auto &search = *reinterpret_cast<ControlSearch *>(data);
        wchar_t cls[128]{};
        GetClassNameW(child, cls, 128);
        if (!QString::fromWCharArray(cls).contains(search.classSuffix, Qt::CaseInsensitive) ||
            (!search.caption.isEmpty() && controlText(child) != search.caption)) return TRUE;
        search.result = child;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.result;
}

bool clickButton(HWND parent, const QString &caption) {
    const auto button = control(parent, "Button", caption);
    return button && PostMessageW(button, BM_CLICK, 0, 0);
}

bool measureSpeed(HWND parent) {
    DWORD pid;
    GetWindowThreadProcessId(parent, &pid);
    for (const auto &name : {QStringLiteral("FTCG"), QStringLiteral("Classic")}) {
        waitFor([&] { return control(parent, "Button", name) != nullptr; }, 2000);
        if (!clickButton(parent, name)) {
            std::fprintf(stderr, "Cannot click %s\n", qPrintable(name));
            return false;
        }
        WindowSearch dialog{pid, "Complite", true};
        if (!waitFor([&] {
                EnumWindows(findWindow, reinterpret_cast<LPARAM>(&dialog));
                return dialog.result != nullptr;
            }, 20000)) {
            std::fprintf(stderr, "%s did not open a measurement dialog\n", qPrintable(name));
            return false;
        }
        bool number = false;
        const auto text = controlText(control(dialog.result, "Static"));
        text.toUInt(&number);
        PostMessageW(dialog.result, WM_CLOSE, 0, 0);
        if (!number || !waitFor([&] { return !IsWindow(dialog.result); })) {
            std::fprintf(stderr, "Invalid %s measurement: %s\n", qPrintable(name), qPrintable(text));
            return false;
        }
    }
    return true;
}

bool verifyReplaceChars(HWND parent) {
    const auto edit = control(parent, "Edit");
    const auto expected = QStringLiteral("fedcba\r\n").repeated(4001);
    return edit && clickButton(parent, "Push") && waitFor([&] { return controlText(edit) == expected; });
}

bool verifyTechReport(HWND parent) {
    const auto list = control(parent, "ListBox");
    if (!list || !clickButton(parent, "Start") ||
        !waitFor([&] { return controlMessage(list, LB_GETCOUNT) >= 8; }, 45000)) return false;
    QSet<QString> measurements;
    const auto count = controlMessage(list, LB_GETCOUNT);
    for (int i = 0; i < count; ++i) {
        const auto length = controlMessage(list, LB_GETTEXTLEN, i);
        if (length <= 0 || length > 1024) continue;
        std::wstring text(size_t(length) + 1, L'\0');
        if (controlMessage(list, LB_GETTEXT, i, LPARAM(text.data())) < 0) continue;
        const auto line = QString::fromWCharArray(text.data());
        const auto split = line.indexOf(": ");
        bool number = false;
        if (split > 0) line.mid(split + 2).toUInt(&number);
        if (number) measurements.insert(line.left(split));
    }
    return measurements.contains("FTCG") && measurements.contains("Math") && measurements.contains("Delphi") &&
        measurements.size() >= 8;
}

bool ideRun(HiasmQtMainWindow &ide, const QString &scheme, const QString &title, const QString &expectedOutput = {},
            const std::function<bool(HWND)> &verify = {}) {
    if (!ide.openScheme(scheme)) return false;
    auto *run = ide.findChild<QAction *>("actionRun");
    auto *log = ide.findChild<QPlainTextEdit *>("debugOutput");
    if (!run || !run->isEnabled()) return false;
    bool prompted = false;
    QTimer rejectSave;
    QObject::connect(&rejectSave, &QTimer::timeout, &ide, [&] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            prompted = true;
            dialog->reject();
        }
    });
    rejectSave.start(10);
    run->trigger();
    const auto find = [&ide, &run](const QString &caption) -> HWND {
        if (run->isEnabled()) return nullptr;
        for (auto *process : ide.findChildren<QProcess *>()) {
            if (process->state() != QProcess::Running || process->arguments().contains("--build")) continue;
            WindowSearch search{DWORD(process->processId()), caption};
            EnumWindows(findWindow, reinterpret_cast<LPARAM>(&search));
            if (search.result) return search.result;
        }
        return nullptr;
    };
    HWND main = nullptr;
    waitFor([&] { return (main = find(title)) || run->isEnabled(); }, 30000);
    const auto fail = [&](const char *stage) {
        std::fprintf(stderr, "%s\n%s\n", stage, qPrintable(log->toPlainText()));
        for (auto *process : ide.findChildren<QProcess *>())
            if (process->state() != QProcess::NotRunning) process->kill();
        waitFor([&] { return run->isEnabled(); }, 5000);
        return false;
    };
    if (!main || prompted) return fail("Main window was not found or a save dialog opened");
    if (verify && !verify(main)) return fail("The built example did not produce the expected result");
    PostMessageW(main, WM_CLOSE, 0, 0);
    if (!waitFor([&] { return run->isEnabled(); })) return fail("Application did not close");
    if (!expectedOutput.isEmpty() && !contents(expectedOutput).startsWith("MZ")) return false;
    const auto *terminal = ide.findChild<QPlainTextEdit *>("programOutput");
    return terminal && terminal->toPlainText().contains("Process exited with code 0.");
}

bool debugLegacyScheme(HiasmQtMainWindow &ide, const QString &scheme) {
    if (!ide.openScheme(scheme)) return false;
    auto *trace = ide.findChild<QTreeWidget *>("debugTrace");
    auto *step = ide.findChild<QToolButton *>("debugStep");
    auto *resume = ide.findChild<QToolButton *>("debugContinue");
    auto *log = ide.findChild<QPlainTextEdit *>("debugOutput");
    for (const auto *name : {"actionDebug", "actionAnimatedDebug", "actionTrace"}) {
        auto *action = ide.findChild<QAction *>(name);
        if (!action || !action->isEnabled()) return false;
        action->trigger();
        HWND window = nullptr;
        if (!waitFor([&] {
                for (auto *process : ide.findChildren<QProcess *>()) {
                    if (process->state() != QProcess::Running || process->arguments().contains("--build-debug")) continue;
                    WindowSearch search{DWORD(process->processId()), "HiAsm package debug"};
                    EnumWindows(findWindow, reinterpret_cast<LPARAM>(&search));
                    if ((window = search.result)) return true;
                }
                return action->isEnabled();
            }, 20000) || !window || !clickButton(window, "Trace")) {
            std::fprintf(stderr, "%s: could not start the HiAsm 4 example\n%s\n", name, qPrintable(log->toPlainText()));
            return false;
        }
        if (QByteArray(name) == "actionDebug") {
            if (!waitFor([&] { return step->isEnabled(); }, 5000) || trace->topLevelItemCount() != 1 ||
                trace->topLevelItem(0)->text(1) != "Button2.onClick" ||
                trace->topLevelItem(0)->text(2) != "Hub3.doEvent1") {
                std::fprintf(stderr, "Debug session did not pause at the first event\n%s\n", qPrintable(log->toPlainText()));
                return false;
            }
            step->click();
            if (!waitFor([&] { return step->isEnabled(); }, 5000) || trace->topLevelItemCount() != 2 ||
                trace->topLevelItem(1)->text(1) != "Hub3.onEvent1") return false;
            resume->click();
        }
        if (!waitFor([&] { return action->isEnabled(); }, 5000) || trace->topLevelItemCount() != 3 ||
            trace->topLevelItem(2)->text(2) != "MainForm1.doClose") {
            std::fprintf(stderr, "%s: incomplete HiAsm 4 trace (%d records)\n%s\n",
                name, trace->topLevelItemCount(), qPrintable(log->toPlainText()));
            return false;
        }
    }
    return true;
}

QStringList installationFiles(const QString &root) {
    QStringList result;
    QDirIterator paths(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (paths.hasNext()) {
        const auto path = paths.next();
        const auto info = paths.fileInfo();
        result.append(path + ':' + QString::number(info.size()) + ':' + QString::number(info.lastModified().toMSecsSinceEpoch()));
    }
    result.sort();
    return result;
}

QString installedHiAsm(const QString &configured) {
    const auto roots = configured.isEmpty() ? legacyInstallationRoots() : QStringList{configured};
    for (const auto &path : roots) {
        const QDir root(path);
        if (QFileInfo(root.filePath("Int/hiasm.db")).isFile() &&
            !packageDirectory(root.absolutePath(), "Elements").isEmpty())
            return root.absolutePath();
    }
    return {};
}

bool runGenerator(const QString &program, const QStringList &arguments, const QString &work) {
    QProcess process;
    process.setWorkingDirectory(work);
    process.start(program, arguments);
    if (process.waitForStarted() && process.waitForFinished(30000) && process.exitStatus() == QProcess::NormalExit &&
        process.exitCode() == 0) return true;
    std::fprintf(stderr, "%s: %s\n%s\n%s\n", qPrintable(program), qPrintable(process.errorString()),
                 process.readAllStandardOutput().constData(), process.readAllStandardError().constData());
    return false;
}

QStringList normalizedWebOutput(const QByteArray &output) {
    auto text = decodePackageText(output);
    text.replace(QRegularExpression(R"regex(made by "?HiAsm [^\r\n]*? build (?:%bl|\d+)"?)regex"), "made by HiAsm VERSION");
    text.replace(QRegularExpression(R"(\$curl_id(?=\d))"), "$curlHandle");
    text.replace(QRegularExpression(R"(\$result(?=\d))"), "$curlResult");
    // FTCG numbers symbols in traversal order. RTCG uses the saved element ID.
    const QRegularExpression symbols(R"(\b(multi_call|timer|res|curlHandle|curlResult|val|i)\d+\b)");
    QHash<QString, QString> names;
    QHash<QString, int> counts;
    QString normalized;
    qsizetype start = 0;
    for (const auto &match : symbols.globalMatch(text)) {
        const auto token = match.captured();
        const auto prefix = match.captured(1);
        const auto name = names.contains(token) ? names.value(token)
            : names.insert(token, prefix + QString::number(++counts[prefix])).value();
        normalized += QStringView(text).mid(start, match.capturedStart() - start);
        normalized += name;
        start = match.capturedEnd();
    }
    normalized += QStringView(text).mid(start);
    QStringList lines;
    for (const auto &line : normalized.split(u'\n')) {
        if (const auto content = line.trimmed(); !content.isEmpty()) lines.append(content);
    }
    return lines;
}

bool webOutputMatches(const QString &path, const QByteArray &legacy, const QByteArray &native) {
    auto expected = normalizedWebOutput(legacy);
    const auto actual = normalizedWebOutput(native);
    // These scripts intentionally keep two connected arguments that FTCG drops.
    if (path == "JavaScript/DynImg.sha") {
        const auto index = expected.indexOf(QStringLiteral(R"(document.getElementById("line").innerHTML = document.getElementById("line").innerHTML + "<img src=\"\">";)"));
        CHECK(index >= 0);
        expected[index].replace(QStringLiteral(R"(src=\"\">)"), QStringLiteral(R"(src=\"" + arg1 + "\">)"));
    } else if (path == "tutorial/Step2/Chapter_3.sha") {
        int returns = 0;
        for (auto &line : expected) {
            if (!line.startsWith(QStringLiteral("return(\"<"))) continue;
            line.insert(7, QStringLiteral("arg1 + "));
            ++returns;
        }
        CHECK(returns == 2);
    }
    if (!expected.isEmpty() && expected == actual) return true;
    qsizetype line = 0;
    while (line < expected.size() && line < actual.size() && expected.at(line) == actual.at(line)) ++line;
    std::fprintf(stderr, "%s:%lld\n  expected: %s\n    actual: %s\n", qPrintable(path),
        static_cast<long long>(line + 1), qPrintable(expected.value(line)), qPrintable(actual.value(line)));
    return false;
}

int checkLegacyWeb(const QDir &root, const QString &app, const QString &work) {
    const QDir package(root.filePath("Elements/web"));
    const auto bridge = legacyCodegenBridge();
    const auto codegen = package.filePath("CodeGen.dll");
    const QDir source(package.filePath("code")), stage(QDir(work).filePath("code"));
    CHECK(!bridge.isEmpty() && QFileInfo(codegen).isFile() && source.exists());
    QDirIterator files(source.path(), QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const auto path = files.next();
        const auto copy = stage.filePath(source.relativeFilePath(path));
        CHECK(QDir().mkpath(QFileInfo(copy).absolutePath()) && QFile::copy(path, copy));
    }
    const auto examples = package.filePath("Example");
    QDirIterator schemes(examples, {"*.sha"}, QDir::Files, QDirIterator::Subdirectories);
    int count = 0;
    while (schemes.hasNext()) {
        const auto scheme = schemes.next();
        const auto path = QDir(examples).relativeFilePath(scheme);
        std::fprintf(stderr, "Web: %s\n", qPrintable(path));
        auto sourceText = decodePackageText(contents(scheme));
        sourceText.replace("\r\n", "\n").replace(u'\r', u'\n');
        const auto diagram = readSchemeDiagram(sourceText);
        CHECK(!diagram.errorLine && !diagram.layers.isEmpty());
        const auto &elements = diagram.layers.first().elements;
        const auto entry = std::find_if(elements.cbegin(), elements.cend(), [](const auto &element) {
            return element.name.endsWith("EntryPoint");
        });
        CHECK(entry != elements.cend());
        const auto name = QFileInfo(scheme).completeBaseName();
        const QDir fixture(QDir(work).filePath(path));
        CHECK(QDir().mkpath(fixture.path()));
        QFile snapshot(fixture.filePath("scheme.json"));
        const auto bytes = QJsonDocument(legacySnapshot({package.path(), root.path(), entry->name}, diagram,
            name, QDir::toNativeSeparators(fixture.path()))).toJson(QJsonDocument::Compact);
        CHECK(snapshot.open(QIODevice::WriteOnly) && snapshot.write(bytes) == bytes.size());
        snapshot.close();
        const auto legacy = fixture.filePath("legacy.txt");
        const auto native = fixture.filePath("native.txt");
        CHECK(runGenerator(bridge, {"--codegen", codegen, "--code", stage.path(), "--result", legacy,
                                    "--work", fixture.path(), "--scheme", snapshot.fileName()}, fixture.path()));
        CHECK(runGenerator(app, {"--generate", scheme, native}, fixture.path()));
        CHECK(webOutputMatches(path, contents(legacy), contents(native)));
        ++count;
    }
    CHECK(count >= 16);
    return 0;
}
}

int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const auto args = app.arguments();
    const bool web = args.contains("--web");
    const auto configured = args.value(2);
    const auto installation = installedHiAsm(configured == "--web" ? QString{} : configured);
    if (installation.isEmpty()) {
        std::puts("HiAsm 4 installation not found. Set HIASM4_ROOTS or HIASM4_TEST_ROOT.");
        return 77;
    }
    const QDir root(installation);
    qputenv("HIASM4_ROOTS", root.absolutePath().toUtf8());
    QTemporaryDir temp;
    CHECK(temp.isValid());
    const auto before = installationFiles(root.absolutePath());
    if (web) {
        const auto diagnostics = qEnvironmentVariable("HIASM_WEB_PARITY_DIR");
        const auto work = diagnostics.isEmpty() ? temp.path() : diagnostics;
        try {
            const auto result = checkLegacyWeb(root, args.at(1), work);
            CHECK(installationFiles(root.absolutePath()) == before);
            return result;
        } catch (const std::exception &error) {
            std::fprintf(stderr, "%s\n", error.what());
            return 1;
        }
    }
    const auto info = root.filePath("Elements/Delphi/Example/Info.sha");
    const auto speed = root.filePath("Elements/Delphi/Example/FTCG/SpeedTest.sha");
    CHECK(QFileInfo::exists(info) && QFileInfo::exists(speed));
    qputenv("HIASM_FASM_LEGACY", "1");
    qunsetenv("HIASM4_CGBRIDGE");
    const auto cli = [&](const QStringList &command, const char *bridgeOverride = nullptr) {
        QProcess process;
        auto env = QProcessEnvironment::systemEnvironment();
        if (bridgeOverride) env.insert("HIASM4_CGBRIDGE", QString::fromUtf8(bridgeOverride));
        process.setProcessEnvironment(env);
        process.start(args.at(1), command);
        if (!process.waitForStarted() || !process.waitForFinished(45000)) return qMakePair(-1, QByteArray());
        const auto diagnostic = process.readAllStandardError();
        if (!diagnostic.isEmpty()) std::fprintf(stderr, "%s", diagnostic.constData());
        return qMakePair(process.exitCode(), diagnostic);
    };
    const auto output = temp.filePath(QStringLiteral("CLI \u041f\u0440\u043e\u0435\u043a\u0442.exe"));
    CHECK(cli({"--build", info, output}).first == 0);
    const auto binary = contents(output);
    CHECK(binary.startsWith("MZ"));
    const auto missing = cli({"--build", info, output}, "missing-hiasm4-bridge.exe");
    CHECK(missing.first == 1 && missing.second.contains("x86 HiAsm 4 CodeGen bridge is missing"));
    CHECK(contents(output) == binary);
    const auto rejected = cli({"--build", info, root.filePath("Int/qt-forbidden-build-output.exe")});
    CHECK(rejected.first == 1 && rejected.second.contains("inside a HiAsm 4 installation"));

    HiasmQtMainWindow ide;
    ide.show();
    CHECK(ideRun(ide, info, "Eorm"));
    const auto speedCopy = temp.filePath("Speed Test.sha");
    CHECK(QFile::copy(speed, speedCopy));
    CHECK(ideRun(ide, speedCopy, ":(", temp.filePath("build/Speed Test.exe"), measureSpeed));
    for (const auto *example : {"ReplaceChars", "TechSpeedReport"}) {
        const auto fileName = QString::fromLatin1(example) + ".sha";
        const auto scheme = temp.filePath(fileName);
        CHECK(QFile::copy(root.filePath("Elements/Delphi/Example/FTCG/" + fileName), scheme));
        const auto verify = QByteArray(example) == "ReplaceChars" ? verifyReplaceChars : verifyTechReport;
        CHECK(ideRun(ide, scheme, "Form", temp.filePath("build/" + QString::fromLatin1(example) + ".exe"), verify));
    }
    const auto cnet = root.filePath("Elements/CNET/Example/HelloWorld.sha");
    CHECK(ideRun(ide, cnet, "Hello world", {}, [](HWND window) {
        DWORD pid;
        GetWindowThreadProcessId(window, &pid);
        WindowSearch message{pid, {}, true};
        const auto button = control(window, "Button", "Push Me ;)");
        if (!button || !PostMessageW(GetParent(button), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(button), BN_CLICKED), LPARAM(button)) ||
            !waitFor([&] {
                EnumWindows(findWindow, reinterpret_cast<LPARAM>(&message));
                return message.result != nullptr;
            }, 5000)) return false;
        const auto caption = windowText(message.result).remove(u'"');
        bool expectedText = false;
        EnumChildWindows(message.result, [](HWND child, LPARAM data) -> BOOL {
            if (!controlText(child).contains("Hello World!")) return TRUE;
            *reinterpret_cast<bool *>(data) = true;
            return FALSE;
        }, LPARAM(&expectedText));
        PostMessageW(message.result, WM_CLOSE, 0, 0);
        return caption == "Message" && expectedText && waitFor([&] { return !IsWindow(message.result); });
    }));
    auto *tabs = ide.findChild<QTabWidget *>("tabs");
    auto *editor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    editor->setFormView(true);
    CHECK(editor->hasEditableForm());
    const auto *cnetButton = editor->findChild<QPushButton *>("control_239356");
    CHECK(cnetButton && cnetButton->text() == "Push Me ;)");

    QFile fasm(temp.filePath("Flat Assembler.sha"));
    const auto fasmTemplate = contents(root.filePath("Elements/Fasm/new/MainForm.sha"));
    CHECK(!fasmTemplate.isEmpty() && fasm.open(QIODevice::WriteOnly));
    fasm.write(fasmTemplate);
    fasm.write("\r\nAdd(Button,20,70,105)\r\n{\r\n Caption=\"FlatAsm\"\r\n Left=10\r\n Top=20\r\n}\r\n");
    fasm.close();
    CHECK(ide.openScheme(fasm.fileName()));
    editor = qobject_cast<SchemeEditor *>(tabs->currentWidget());
    editor->setFormView(true);
    const auto *fasmButton = editor->findChild<QPushButton *>("control_20");
    CHECK(editor->hasEditableForm() && fasmButton && fasmButton->text() == "FlatAsm" &&
        fasmButton->pos() == QPoint(10, 20));
    CHECK(ideRun(ide, fasm.fileName(), "Form", temp.filePath("build/Flat Assembler.exe"),
        [](HWND window) {
            return waitFor([&] { return control(window, "Button", "FlatAsm") != nullptr; }, 3000);
        }));

    for (const auto *name : {"new/MainForm.sha", "Example/Simple/Demo.sha"}) {
        const auto scheme = root.filePath(QStringLiteral("Elements/PocketPC/") + name);
        const auto arm = temp.filePath(QFileInfo(scheme).completeBaseName() + "-arm.exe");
        CHECK(cli({"--build", scheme, arm}).first == 0);
        const auto armImage = contents(arm);
        CHECK(armImage.size() >= 64 && armImage.startsWith("MZ"));
        const auto header = qFromLittleEndian<quint32>(armImage.constData() + 0x3c);
        CHECK(header + quint64(6) <= quint64(armImage.size()) && armImage.mid(header, 4) == QByteArray("PE\0\0", 4) &&
            qFromLittleEndian<quint16>(armImage.constData() + header + 4) == IMAGE_FILE_MACHINE_ARM);
    }

    for (const auto *pack : {"delphi", "fasm"}) {
        QFile debug(temp.filePath(QString::fromLatin1(pack) + " debug.sha"));
        CHECK(debug.open(QIODevice::WriteOnly));
        const auto source = QByteArray("Make(") + pack + ")\n"
            "Add(MainForm,1,0,0)\n{\n Caption=\"HiAsm package debug\"\n}\n"
            "Add(Button,2,70,0)\n{\n Caption=\"Trace\"\n link(onClick,3:doEvent1,[])\n}\n"
            "Add(Hub,3,150,0)\n{\n link(onEvent1,1:doCaption,[])\n link(onEvent2,1:doClose,[])\n}\n";
        CHECK(debug.write(source) == source.size());
        debug.close();
        CHECK(debugLegacyScheme(ide, debug.fileName()));
    }
    const auto python = temp.filePath("HelloWorld.py");
    CHECK(cli({"--build", root.filePath("Elements/Python/Example/HelloWorld.sha"), python}).first == 0 &&
        contents(python).contains("Hello, World!"));
    const auto vbs = temp.filePath("arr.vbs");
    CHECK(cli({"--build", root.filePath("Elements/vbs/Example/arr.sha"), vbs}).first == 0 &&
        contents(vbs).contains("ArrayToString"));
    CHECK(installationFiles(root.absolutePath()) == before);
    return 0;
}
