#include "main_window.h"
#include "package_paths.h"
#include "scheme_editor.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QtEndian>
#include <cstdio>
#include <cstring>

namespace {
int fail(const char *message) {
    std::fprintf(stderr, "%s\n", message);
    return 1;
}

int externalFormPeer() {
    QTcpSocket socket;
    socket.connectToHost("127.0.0.1", 4588);
    if (!socket.waitForConnected(3000)) return 1;
    const auto setInt = [&](const char *name, int value) {
        QByteArray bytes(80, '\0');
        bytes.replace(4, qsizetype(std::strlen(name)), name);
        qToLittleEndian<qint32>(2, bytes.data());
        qToLittleEndian<qint32>(2, bytes.data() + 72);
        qToLittleEndian<qint32>(value, bytes.data() + 76);
        socket.write(bytes.left(17));
        if (!socket.waitForBytesWritten(1000)) return false;
        socket.write(bytes.mid(17));
        return socket.waitForBytesWritten(1000);
    };
    bool host = false, button = false, sentWidth = false;
    while (socket.bytesAvailable() || socket.waitForReadyRead(3000)) {
        if (socket.bytesAvailable() < 4) {
            if (!socket.waitForReadyRead(3000)) return 1;
            continue;
        }
        const auto command = qFromLittleEndian<qint32>(socket.peek(4).constData());
        const int size = command == 1 ? 92 : command == 2 ? 80 : command == 3 ? 144 : command <= 5 ? 4 : 8;
        if (socket.bytesAvailable() < size) {
            if (!socket.waitForReadyRead(3000)) return 1;
            continue;
        }
        const auto bytes = socket.read(size);
        if (command == 1) {
            const auto id = qFromLittleEndian<qint32>(bytes.constData() + 72);
            host |= id == 1 && QByteArray(bytes.constData() + 4) == "MainForm";
            button |= id == 2 && QByteArray(bytes.constData() + 4) == "Button";
        }
        if (command == 5) {
            if (!host || !button || !setInt("Width", 133)) return 1;
            sentWidth = true;
        } else if (command == 2 && sentWidth && qFromLittleEndian<qint32>(bytes.constData() + 72) == 2 &&
                   QByteArray(bytes.constData() + 4) == "Width" && qFromLittleEndian<qint32>(bytes.constData() + 76) == 65) {
            return setInt("Left", 37) ? 0 : 1;
        }
    }
    return 1;
}

}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (qEnvironmentVariableIsSet("HIASM_TEST_EXTERNAL_FORM_PEER")) return externalFormPeer();

    QTemporaryDir temp;
    if (!temp.isValid() || argc < 2) return fail("Temporary directory or source package unavailable");
    const QDir cpp(app.arguments().at(1));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    const auto installation = temp.filePath("legacy");
    const auto elements = installation + "/Elements";
    if (!QDir().mkpath(elements + "/Delphi/conf") ||
        !QFile::copy(QApplication::applicationDirPath() + "/packs/cpp/elements.db", elements + "/Delphi/Elements.db"))
        return fail("Create test HiAsm 4 package");
    const auto packs = temp.filePath("packs");
    const auto configDir = packs + "/hiasm4";
    if (!QDir().mkpath(configDir)) return fail("Create test paths.ini directory");
    QFile paths(configDir + "/paths.ini");
    if (!paths.open(QIODevice::WriteOnly) || paths.write("# Config-relative legacy root\n\"../../legacy\"\n") < 0)
        return fail("Create test paths.ini");
    paths.close();
    qunsetenv("HIASM4_ROOTS");
    qputenv("HIASM_PACKS_DIR", packs.toUtf8());
    if (legacyPackDirectories().size() != 1 || legacyPackDirectories().first().fileName() != "Delphi")
        return fail("Resolve the legacy installation from paths.ini");
    QFile scheme(temp.filePath("Form.sha"));
    const QByteArray source = "Make(delphi)\nAdd(MainForm,1,0,0)\n{\n}\nAdd(Button,2,70,0)\n{\n Width=65\n}\n";
    if (!scheme.open(QIODevice::WriteOnly) || scheme.write(source) != source.size())
        return fail("Create test Delphi project");
    scheme.close();
    for (const auto *name : {"MainForm.ini", "Button.ini", "WinControl.ini"}) {
        if (!QFile::copy(cpp.filePath(QStringLiteral("conf/") + name), elements + "/Delphi/conf/" + name))
            return fail("Create test Delphi form definitions");
    }
    HiasmQtMainWindow window;
    if (!window.openScheme(scheme.fileName())) return fail("Open test Delphi project");
    window.show();
    auto *formEditor = qobject_cast<SchemeEditor *>(window.findChild<QTabWidget *>("tabs")->currentWidget());
    if (!formEditor) return fail("Open test Delphi form");
    qputenv("HIASM4_FORMEDIT", QApplication::applicationFilePath().toUtf8());
    qputenv("HIASM_TEST_EXTERNAL_FORM_PEER", "1");
    QMetaObject::invokeMethod(window.findChild<QMenu *>("viewMenu"), "aboutToShow");
    window.findChild<QAction *>("actionExternalFormEdit")->trigger();
    qunsetenv("HIASM_TEST_EXTERNAL_FORM_PEER");
    qunsetenv("HIASM4_FORMEDIT");
    const auto waitForProperty = [&](const QString &property) {
        QElapsedTimer timer;
        timer.start();
        while (!formEditor->source().contains(property) && timer.elapsed() < 3000) {
            QApplication::processEvents();
            QThread::msleep(5);
        }
        return formEditor->source().contains(property);
    };
    if (!formEditor->hasEditableForm() || !waitForProperty("Width=133"))
        return fail(qPrintable("Receive a change from the external Delphi editor: " + window.statusBar()->currentMessage()));
    formEditor->document()->undo();
    if (!waitForProperty("Left=37") || !formEditor->source().contains("Width=65"))
        return fail(qPrintable("Send an undone form property back to the external Delphi editor:\n" +
                               formEditor->source() + window.statusBar()->currentMessage()));
    return 0;
}
