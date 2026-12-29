#include <QApplication>
#include <QCommandLineParser>
#include <QDockWidget>
#include <QIcon>
#include <QMessageBox>
#include <QSplashScreen>
#include <QTabWidget>
#include <QTranslator>
#include <QListWidget>
#include "appearance.h"
#include "main_window.h"
#include "mcp_server.h"
#include "package_manifest.h"
#include "scheme_build.h"
#include <QTextStream>

#ifdef Q_OS_WIN
#include <cstdio>
#include <io.h>
#include <qt_windows.h>

namespace {
void attachBuildConsole() {
    const bool missingOutput = _fileno(stdout) < 0;
    const bool missingError = _fileno(stderr) < 0;
    if (!missingOutput && !missingError) return;

    // Keep streams supplied by an IDE or shell redirection.
    const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
    const auto error = GetStdHandle(STD_ERROR_HANDLE);
    if (!AttachConsole(ATTACH_PARENT_PROCESS) && GetLastError() != ERROR_ACCESS_DENIED) return;
    if (missingOutput) std::freopen("CONOUT$", "w", stdout);
    else SetStdHandle(STD_OUTPUT_HANDLE, output);
    if (missingError) std::freopen("CONOUT$", "w", stderr);
    else SetStdHandle(STD_ERROR_HANDLE, error);
}
}
#endif

static void installStudioTranslation(QCoreApplication &app, QTranslator &translator) {
    if (studioSettings().value("appearance/language", "ru") != "en" && translator.load(QStringLiteral(":/i18n/hiasm_ru.qm")))
        app.installTranslator(&translator);
}

int main(int argc, char **argv) {
    if (argc > 1 && qstrcmp(argv[1], "--mcp") == 0) {
        QCoreApplication app(argc, argv);
        QTranslator translator;
        installStudioTranslation(app, translator);
        return runMcpServer(app.arguments().mid(2));
    }
    if (argc > 1 && qstrcmp(argv[1], "--install-package") == 0) {
#ifdef Q_OS_WIN
        attachBuildConsole();
#endif
        QCoreApplication app(argc, argv);
        const auto args = app.arguments();
        if (args.size() != 3) {
            QTextStream(stderr) << "Usage: hiasm --install-package <file.his|file.hiz>" << Qt::endl;
            return 2;
        }
        try {
            QTextStream(stdout) << installPackage(args.at(2)) << Qt::endl;
            return 0;
        } catch (const std::exception &error) {
            QTextStream(stderr) << QString::fromUtf8(error.what()) << Qt::endl;
            return 1;
        }
    }
    if (argc > 1 && (qstrcmp(argv[1], "--build") == 0 || qstrcmp(argv[1], "--build-debug") == 0 ||
                     qstrcmp(argv[1], "--generate") == 0)) {
#ifdef Q_OS_WIN
        attachBuildConsole();
#endif
        QCoreApplication app(argc, argv);
        QTranslator translator;
        installStudioTranslation(app, translator);
        const auto args = app.arguments();
        return buildSchemeCommand(args.mid(2), args.at(1) == "--generate", args.at(1) == "--build-debug");
    }
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(studioLogoPath()));
    QTranslator translator;
    installStudioTranslation(app, translator);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("HiAsm IDE\n"
        "  hiasm --build <scheme.sha> <program>\n  hiasm --build-debug <scheme.sha> <program>\n"
        "  hiasm --generate <scheme.sha> <source.cpp>\n"
        "  hiasm --mcp [--workspace <directory>] [--allow-build]"));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("check"), QStringLiteral("Check startup and exit.")});
    parser.addPositionalArgument(QStringLiteral("scheme"),
        QStringLiteral("HiAsm schemes to open."), QStringLiteral("[scheme...]"));
    parser.process(app);

    const bool check = parser.isSet(QStringLiteral("check"));
    QSplashScreen splash(app.windowIcon().pixmap(128, 128));
    if (!check && studioSettings().value("general/startupLogo", true).toBool()) {
        splash.show();
        app.processEvents();
    }
    HiasmQtMainWindow window(nullptr, !check);
    const auto *paletteDock = window.findChild<QDockWidget *>(QStringLiteral("paletteDock"));
    const auto *palette = paletteDock ? paletteDock->findChild<QListWidget *>() : nullptr;
    const bool defaultCatalogLoaded = palette && palette->count() > 0;
    const auto paths = parser.positionalArguments();
    QStringList failed;
    for (const auto &path : paths) {
        if (!window.openScheme(path))
            failed.append(path);
    }
    window.show();
    if (splash.isVisible()) splash.finish(&window);
    if (check) {
        app.processEvents();
        return defaultCatalogLoaded && failed.isEmpty() && window.editorCount() == paths.size() + 1 && window.dockCount() == 9
            && window.findChild<QTabWidget *>(QStringLiteral("tabs"))
            && window.findChild<QDockWidget *>(QStringLiteral("paletteDock"))
            && window.findChild<QDockWidget *>(QStringLiteral("propertyDock"))
            && window.findChild<QDockWidget *>(QStringLiteral("debugDock"))
            && window.findChild<QDockWidget *>(QStringLiteral("catalogDock"))
            && window.findChild<QDockWidget *>(QStringLiteral("repositoryDock"))
            && window.findChild<QDockWidget *>(QStringLiteral("buildSettingsDock"))
            && window.findChild<QDockWidget *>(QStringLiteral("errorsDock"))
            && window.findChild<QDockWidget *>(QStringLiteral("terminalDock")) ? 0 : 2;
    }
    if (!failed.isEmpty()) {
        QMessageBox message(QMessageBox::Warning,
            QCoreApplication::translate("MainWindow", "Open scheme"),
            QCoreApplication::translate("MainWindow", "Could not open the following schemes:\n%1")
                .arg(failed.join(u'\n')),
            QMessageBox::Ok, &window);
        message.setTextFormat(Qt::PlainText);
        message.exec();
    }
    return app.exec();
}
