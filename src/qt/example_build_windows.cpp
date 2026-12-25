#include "example_build_windows.h"

#ifdef Q_OS_WIN
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <memory>
#include <qt_windows.h>
#include <sherrors.h>
#include <shobjidl.h>

namespace {
auto windowsPath(const QString &path) {
    return QDir::toNativeSeparators(path).toStdWString();
}

bool accessDenied(const QString &path, DWORD access, DWORD flags = 0) {
    const auto name = windowsPath(path);
    const auto file = CreateFileW(name.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, flags, nullptr);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(file);
    return false;
}

struct Release {
    void operator()(IUnknown *object) const { object->Release(); }
};

QString copyError(HRESULT result) {
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED) || result == E_ABORT ||
        result == COPYENGINE_E_USER_CANCELLED || result == COPYENGINE_E_CANCELLED)
        return QCoreApplication::translate("MainWindow", "Copying the build files was canceled.");
    return QCoreApplication::translate("MainWindow", "Could not copy the build files (Windows error 0x%1).")
        .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
}
}

QString installedPacksDirectory() {
    return QCoreApplication::applicationDirPath() + "/packs";
}

bool isInstalledExampleDirectory(const QString &directory, const QString &packsDirectory) {
    const QFileInfo packs(packsDirectory);
    const auto root = packs.canonicalFilePath();
    const auto example = QFileInfo(directory).canonicalFilePath();
    if (root.isEmpty() || example.isEmpty() || !example.startsWith(root + '/', Qt::CaseInsensitive)) return false;
    const auto relative = QStringView(example).sliced(root.size() + 1);
    const auto parts = relative.split(u'/');
    if (parts.size() < 2 || parts.front().isEmpty()) return false;
    if (parts.at(1).compare(u"example", Qt::CaseInsensitive) == 0) return true;
    return parts.size() >= 4 && parts.at(1).compare(u"lang", Qt::CaseInsensitive) == 0 &&
        !parts.at(2).isEmpty() && parts.at(3).compare(u"example", Qt::CaseInsensitive) == 0;
}

std::optional<InstalledExampleBuild> installedExampleBuild(const QString &output, const QString &packsDirectory) {
    const QFileInfo variant(QFileInfo(output).absolutePath());
    const auto configuration = variant.fileName();
    if (configuration != "qt-native" && configuration != "qt-native-debug" &&
        configuration != "qt-webview2" && configuration != "qt-webview2-debug") return std::nullopt;
    const QFileInfo build(variant.absolutePath());
    if (build.fileName() != "build" || !isInstalledExampleDirectory(build.absolutePath(), packsDirectory))
        return std::nullopt;
    // Let the shell publish only to the actual build tree, without following a redirected directory.
    if (build.isSymbolicLink() || build.isJunction() || variant.isSymbolicLink() || variant.isJunction())
        return std::nullopt;
    return InstalledExampleBuild{build.absolutePath(), configuration};
}

bool buildAccessDenied(const QString &filePath) {
    const QFileInfo file(filePath);
    if (file.isFile() && accessDenied(file.absoluteFilePath(), FILE_WRITE_DATA | DELETE))
        return true;
    QFileInfo directory(file.absolutePath());
    const auto access = directory.exists() ? FILE_ADD_FILE : FILE_ADD_SUBDIRECTORY;
    while (!directory.exists() && !QDir(directory.absoluteFilePath()).isRoot())
        directory.setFile(directory.absolutePath());
    return directory.isDir() && accessDenied(directory.absoluteFilePath(), access, FILE_FLAG_BACKUP_SEMANTICS);
}

QString publishExampleBuild(const QString &stagingDirectory, const InstalledExampleBuild &destination) {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(initialized)) return copyError(initialized);
    const auto uninitialize = qScopeGuard([] { CoUninitialize(); });
    IFileOperation *operation = nullptr;
    auto result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation));
    if (FAILED(result)) return copyError(result);
    const std::unique_ptr<IFileOperation, Release> fileOperation(operation);

    // Merge the configuration folder, or copy its parent when this is the first build.
    const QDir example(destination.exampleDirectory);
    const bool buildExists = QFileInfo(example.filePath("build")).isDir();
    const auto source = windowsPath(QDir(stagingDirectory).filePath(
        buildExists ? "build/" + destination.configuration : QStringLiteral("build")));
    const auto target = windowsPath(buildExists ? example.filePath("build") : example.absolutePath());
    IShellItem *item = nullptr;
    result = SHCreateItemFromParsingName(source.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (FAILED(result)) return copyError(result);
    const std::unique_ptr<IShellItem, Release> from(item);
    result = SHCreateItemFromParsingName(target.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (FAILED(result)) return copyError(result);
    const std::unique_ptr<IShellItem, Release> into(item);
    result = fileOperation->SetOperationFlags(FOF_NOCONFIRMATION | FOF_NOCONFIRMMKDIR | FOF_SILENT | FOF_NOERRORUI |
        FOF_NOCOPYSECURITYATTRIBS | FOFX_NOCOPYHOOKS | FOFX_EARLYFAILURE | FOFX_SHOWELEVATIONPROMPT);
    if (SUCCEEDED(result)) result = fileOperation->CopyItem(from.get(), into.get(), nullptr, nullptr);
    if (FAILED(result)) return copyError(result);
    result = fileOperation->PerformOperations();
    BOOL aborted = FALSE;
    const auto status = fileOperation->GetAnyOperationsAborted(&aborted);
    if (FAILED(result)) return copyError(result);
    if (FAILED(status)) return copyError(status);
    if (aborted) return copyError(HRESULT_FROM_WIN32(ERROR_CANCELLED));
    return {};
}
#endif
