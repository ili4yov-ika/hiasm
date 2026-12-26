#include "main_window.h"
#include "scheme_editor.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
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
    if (pid != search.pid || !IsWindowVisible(window) || windowText(window) != search.title) return TRUE;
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
}

int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 3 || args.at(2).isEmpty()) return 77;
    const QDir root(args.at(2));
    const auto info = root.filePath("Elements/Delphi/Example/Info.sha");
    const auto speed = root.filePath("Elements/Delphi/Example/FTCG/SpeedTest.sha");
    CHECK(QFileInfo::exists(info) && QFileInfo::exists(speed));
    qputenv("HIASM4_ROOTS", root.absolutePath().toUtf8());
    qputenv("HIASM_FASM_LEGACY", "1");
    qunsetenv("HIASM4_CGBRIDGE");
    QTemporaryDir temp;
    CHECK(temp.isValid());
    const auto before = installationFiles(root.absolutePath());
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
    CHECK(ideRun(ide, cnet, "Hello world", {}, [](HWND window) { return control(window, "Button", "Push Me ;)") != nullptr; }));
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
    CHECK(installationFiles(root.absolutePath()) == before);
    return 0;
}
