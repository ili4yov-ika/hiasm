#pragma once

#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QGuiApplication>
#include <QMenu>
#include <QScopeGuard>
#include <QUrl>
#include <QImage>
#include <memory>

#include "file_ports.h"

#ifdef Q_OS_WIN
#include <aclapi.h>
#include <sddl.h>
#include <shobjidl.h>
#include <winver.h>
#else
#include <pwd.h>
#include <sys/stat.h>
#endif

namespace HiasmFiles {

struct Descriptor {
#ifdef Q_OS_WIN
    QByteArray data;
#else
    QFileDevice::Permissions permissions{};
    uint owner = uint(-1);
#endif
};

struct AccountId {
#ifdef Q_OS_WIN
    QByteArray data;
#else
    uint owner = uint(-1);
#endif
};

}

Q_DECLARE_METATYPE(HiasmFiles::Descriptor)
Q_DECLARE_METATYPE(HiasmFiles::AccountId)

namespace HiasmFiles {

#ifdef Q_OS_WIN
inline const wchar_t *wide(const QString &value) { return reinterpret_cast<const wchar_t *>(value.utf16()); }

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

template<class T> struct ComRelease {
    void operator()(T *object) const { if (object) object->Release(); }
};
template<class T> using ComPtr = std::unique_ptr<T, ComRelease<T>>;
#endif

inline QList<int> fileVersion(const QString &path) {
#ifdef Q_OS_WIN
    DWORD ignored = 0;
    const auto length = GetFileVersionInfoSizeW(wide(path), &ignored);
    if (!length) return {};
    QByteArray bytes(length, Qt::Uninitialized);
    if (!GetFileVersionInfoW(wide(path), 0, length, bytes.data())) return {};
    VS_FIXEDFILEINFO *info = nullptr;
    UINT size = 0;
    if (!VerQueryValueW(bytes.data(), L"\\", reinterpret_cast<void **>(&info), &size)
        || size < sizeof(VS_FIXEDFILEINFO)) return {};
    return {HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
            HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS)};
#else
    Q_UNUSED(path);
    return {};
#endif
}

inline QImage fileIcon(const QFileInfo &file, bool small, bool open) {
    const int size = small ? 16 : 32;
#ifdef Q_OS_WIN
    SHFILEINFOW info{};
    const auto path = QDir::toNativeSeparators(file.absoluteFilePath());
    if (SHGetFileInfoW(wide(path), 0, &info, sizeof(info), SHGFI_ICON
        | (small ? SHGFI_SMALLICON : SHGFI_LARGEICON) | (open ? SHGFI_OPENICON : 0))) {
        const auto image = QImage::fromHICON(info.hIcon);
        DestroyIcon(info.hIcon);
        return image;
    }
#else
    Q_UNUSED(open);
#endif
    return QFileIconProvider().icon(file).pixmap(size, size).toImage();
}

inline bool makeShortcut(const QString &file, const QString &link, const QString &workDir, const QString &description,
                         const QString &arguments, const QString &icon) {
    if (link.isEmpty() || file.isEmpty()) return false;
#ifdef Q_OS_WIN
    ComApartment apartment;
    IShellLinkW *raw = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void **>(&raw)))) return false;
    ComPtr<IShellLinkW> shortcut(raw);
    if (FAILED(shortcut->SetPath(wide(QDir::toNativeSeparators(file))))) return false;
    if (!workDir.isEmpty()) shortcut->SetWorkingDirectory(wide(QDir::toNativeSeparators(workDir)));
    if (!description.isEmpty()) shortcut->SetDescription(wide(description));
    if (!arguments.isEmpty()) shortcut->SetArguments(wide(arguments));
    if (!icon.isEmpty()) {
        auto filename = icon;
        bool indexed = false;
        int index = icon.section(u',', -1).toInt(&indexed);
        if (indexed) filename = icon.left(icon.lastIndexOf(u','));
        shortcut->SetIconLocation(wide(QDir::toNativeSeparators(filename)), index);
    }
    IPersistFile *persist = nullptr;
    if (FAILED(shortcut->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&persist)))) return false;
    ComPtr<IPersistFile> saved(persist);
    return SUCCEEDED(saved->Save(wide(QDir::toNativeSeparators(link)), TRUE));
#else
    Q_UNUSED(workDir);
    Q_UNUSED(description);
    Q_UNUSED(arguments);
    Q_UNUSED(icon);
    return QFile::link(QFileInfo(file).absoluteFilePath(), link);
#endif
}

inline QVariantList readShortcut(const QString &link) {
#ifdef Q_OS_WIN
    if (link.isEmpty()) return {};
    ComApartment apartment;
    IShellLinkW *raw = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void **>(&raw)))) return {};
    ComPtr<IShellLinkW> shortcut(raw);
    IPersistFile *persist = nullptr;
    if (FAILED(shortcut->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&persist)))) return {};
    ComPtr<IPersistFile> saved(persist);
    if (FAILED(saved->Load(wide(QDir::toNativeSeparators(link)), STGM_READ))) return {};
    wchar_t file[MAX_PATH]{}, work[MAX_PATH]{}, description[1024]{}, arguments[2048]{}, icon[MAX_PATH]{};
    int index = 0;
    shortcut->GetPath(file, MAX_PATH, nullptr, SLGP_RAWPATH);
    shortcut->GetWorkingDirectory(work, MAX_PATH);
    shortcut->GetDescription(description, 1024);
    shortcut->GetArguments(arguments, 2048);
    shortcut->GetIconLocation(icon, MAX_PATH, &index);
    return {QString::fromWCharArray(file), QString::fromWCharArray(work), QString::fromWCharArray(description),
            QString::fromWCharArray(arguments), QString::fromWCharArray(icon), index};
#else
    const auto file = QFile::symLinkTarget(link);
    if (file.isEmpty()) return {};
    return {file, QFileInfo(file).absolutePath(), QString(), QString(), QString(), 0};
#endif
}

inline QString browse(QWidget &parent, int type, const QString &title, const QString &initial, bool edit, bool modern, bool createFolder) {
#ifdef Q_OS_WIN
    if (type == 1 || type == 2 || !modern) {
        ComApartment apartment;
        BROWSEINFOW info{};
        info.hwndOwner = reinterpret_cast<HWND>(parent.winId());
        info.lpszTitle = wide(title);
        info.ulFlags = type == 1 ? BIF_BROWSEFORCOMPUTER : type == 2 ? BIF_BROWSEFORPRINTER :
            type == 3 ? BIF_BROWSEINCLUDEFILES : BIF_RETURNONLYFSDIRS;
        if (edit) info.ulFlags |= BIF_EDITBOX;
        if (modern) info.ulFlags |= BIF_NEWDIALOGSTYLE;
        if (!createFolder) info.ulFlags |= BIF_NONEWFOLDERBUTTON;
        info.lpfn = [](HWND window, UINT message, LPARAM, LPARAM data) -> int {
            if (message == BFFM_INITIALIZED && data) SendMessageW(window, BFFM_SETSELECTIONW, TRUE, data);
            return 0;
        };
        info.lParam = reinterpret_cast<LPARAM>(wide(initial));
        wchar_t display[MAX_PATH]{};
        info.pszDisplayName = display;
        const auto item = SHBrowseForFolderW(&info);
        if (!item) return {};
        const auto release = qScopeGuard([&] { CoTaskMemFree(item); });
        wchar_t path[MAX_PATH]{};
        return SHGetPathFromIDListW(item, path) ? QString::fromWCharArray(path) : QString::fromWCharArray(display);
    }
#else
    Q_UNUSED(edit);
    Q_UNUSED(modern);
    if (type == 1 || type == 2) return {};
#endif
    if (type == 3) return QFileDialog::getOpenFileName(&parent, title, initial);
    QFileDialog dialog(&parent, title, initial);
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOptions(QFileDialog::ShowDirsOnly | (createFolder ? QFileDialog::Options{} :
        (QFileDialog::ReadOnly | QFileDialog::DontUseNativeDialog)));
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString();
}

#ifdef Q_OS_WIN
inline LRESULT CALLBACK shellMenuWindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    const auto context = reinterpret_cast<IContextMenu2 *>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (context && (message == WM_INITMENUPOPUP || message == WM_DRAWITEM || message == WM_MEASUREITEM)
        && SUCCEEDED(context->HandleMenuMsg(message, wParam, lParam)))
        return message == WM_INITMENUPOPUP ? 0 : TRUE;
    return DefWindowProcW(window, message, wParam, lParam);
}
#endif

inline QString fileMenu(QWidget &parent, const QString &name) {
    if (name.isEmpty() || !QFileInfo::exists(name)) return {};
    const auto file = QFileInfo(name).absoluteFilePath();
#ifdef Q_OS_WIN
    ComApartment apartment;
    PIDLIST_ABSOLUTE item = nullptr;
    if (FAILED(SHParseDisplayName(wide(QDir::toNativeSeparators(file)), nullptr, &item, 0, nullptr))) return {};
    const auto freeItem = qScopeGuard([&] { CoTaskMemFree(item); });
    IShellFolder *folderRaw = nullptr;
    PCUITEMID_CHILD child = nullptr;
    if (FAILED(SHBindToParent(item, IID_IShellFolder, reinterpret_cast<void **>(&folderRaw), &child))) return {};
    ComPtr<IShellFolder> folder(folderRaw);
    const auto owner = reinterpret_cast<HWND>(parent.winId());
    IContextMenu *menuRaw = nullptr;
    if (FAILED(folder->GetUIObjectOf(owner, 1, &child, IID_IContextMenu, nullptr,
                                   reinterpret_cast<void **>(&menuRaw)))) return {};
    ComPtr<IContextMenu> context(menuRaw);
    const auto menu = CreatePopupMenu();
    if (!menu) return {};
    const auto destroy = qScopeGuard([&] { DestroyMenu(menu); });
    if (FAILED(context->QueryContextMenu(menu, 0, 1, 0x7fff, CMF_NORMAL))) return {};
    IContextMenu2 *messages = nullptr;
    context->QueryInterface(IID_IContextMenu2, reinterpret_cast<void **>(&messages));
    ComPtr<IContextMenu2> messageHandler(messages);
    const auto module = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.hInstance = module;
    cls.lpszClassName = L"HiAsmFileContextMenu";
    cls.lpfnWndProc = shellMenuWindow;
    RegisterClassW(&cls);
    const auto callback = CreateWindowExW(0, cls.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0,
                                         owner, nullptr, module, nullptr);
    const auto releaseCallback = qScopeGuard([&] { if (callback) DestroyWindow(callback); });
    if (callback) SetWindowLongPtrW(callback, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(messageHandler.get()));
    POINT position{};
    GetCursorPos(&position);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, position.x, position.y, 0,
                                       callback ? callback : owner, nullptr);
    if (!command) return {};
    wchar_t verb[256]{};
    context->GetCommandString(command - 1, GCS_VERBW, nullptr, reinterpret_cast<char *>(verb), 256);
    CMINVOKECOMMANDINFO invoke{};
    invoke.cbSize = sizeof(invoke);
    invoke.hwnd = owner;
    invoke.lpVerb = MAKEINTRESOURCEA(command - 1);
    invoke.nShow = SW_SHOWNORMAL;
    return SUCCEEDED(context->InvokeCommand(&invoke)) ? QString::fromWCharArray(verb) : QString();
#else
    QMenu menu(&parent);
    auto *open = menu.addAction(QCoreApplication::translate("FilesContextMenu", "Open"));
    auto *folder = menu.addAction(QCoreApplication::translate("FilesContextMenu", "Open containing folder"));
    auto *copy = menu.addAction(QCoreApplication::translate("FilesContextMenu", "Copy path"));
    const auto *selected = menu.exec(QCursor::pos());
    if (selected == open) {
        if (QDesktopServices::openUrl(QUrl::fromLocalFile(file))) return QStringLiteral("open");
    } else if (selected == folder) {
        if (QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()))) return QStringLiteral("explore");
    } else if (selected == copy) {
        QGuiApplication::clipboard()->setText(file);
        return QStringLiteral("copypath");
    }
    return {};
#endif
}

inline QVariant getSecurity(const QString &path) {
    if (!QFileInfo::exists(path)) return {};
    Descriptor descriptor;
#ifdef Q_OS_WIN
    PSECURITY_DESCRIPTOR security = nullptr;
    auto native = QDir::toNativeSeparators(path);
    constexpr SECURITY_INFORMATION information = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
    auto *name = reinterpret_cast<wchar_t *>(native.data());
    if (GetNamedSecurityInfoW(name, SE_FILE_OBJECT, information, nullptr, nullptr, nullptr,
                             nullptr, &security) != ERROR_SUCCESS) return {};
    const auto release = qScopeGuard([&] { LocalFree(security); });
    descriptor.data = QByteArray(reinterpret_cast<const char *>(security), GetSecurityDescriptorLength(security));
#else
    const QFileInfo file(path);
    descriptor.permissions = file.permissions();
    descriptor.owner = file.ownerId();
#endif
    return QVariant::fromValue(descriptor);
}

inline bool setSecurity(const QString &path, const QVariant &value) {
    if (path.isEmpty() || !value.canConvert<Descriptor>()) return false;
    auto descriptor = value.value<Descriptor>();
#ifdef Q_OS_WIN
    auto data = static_cast<PSECURITY_DESCRIPTOR>(descriptor.data.data());
    if (descriptor.data.isEmpty()) return false;
    auto native = QDir::toNativeSeparators(path);
    return SetFileSecurityW(wide(native), OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, data);
#else
    return QFile::setPermissions(path, descriptor.permissions);
#endif
}

inline QVariant owner(const QVariant &value) {
    if (!value.canConvert<Descriptor>()) return {};
    auto descriptor = value.value<Descriptor>();
    AccountId id;
#ifdef Q_OS_WIN
    PSID sid = nullptr;
    BOOL defaultOwner = FALSE;
    if (descriptor.data.isEmpty() || !GetSecurityDescriptorOwner(descriptor.data.data(), &sid, &defaultOwner) || !sid)
        return {};
    id.data = QByteArray(static_cast<const char *>(sid), GetLengthSid(sid));
#else
    id.owner = descriptor.owner;
#endif
    return QVariant::fromValue(id);
}

inline QString sidText(const AccountId &id) {
#ifdef Q_OS_WIN
    if (id.data.isEmpty()) return {};
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(const_cast<char *>(id.data.constData()), &text)) return {};
    const auto release = qScopeGuard([&] { LocalFree(text); });
    return QString::fromWCharArray(text);
#else
    return id.owner == uint(-1) ? QString() : QStringLiteral("S-1-22-1-%1").arg(id.owner);
#endif
}

inline QVariant parseSid(const QString &text) {
    AccountId id;
#ifdef Q_OS_WIN
    PSID sid = nullptr;
    if (!ConvertStringSidToSidW(wide(text), &sid)) return {};
    const auto release = qScopeGuard([&] { LocalFree(sid); });
    id.data = QByteArray(static_cast<const char *>(sid), GetLengthSid(sid));
#else
    if (!text.startsWith(QStringLiteral("S-1-22-1-"))) return {};
    bool ok = false;
    id.owner = text.mid(QStringView(u"S-1-22-1-").size()).toUInt(&ok);
    if (!ok) return {};
#endif
    return QVariant::fromValue(id);
}

inline QString accountName(const AccountId &id) {
#ifdef Q_OS_WIN
    if (id.data.isEmpty()) return {};
    DWORD nameSize = 0, domainSize = 0;
    SID_NAME_USE type{};
    auto sid = const_cast<char *>(id.data.constData());
    LookupAccountSidW(nullptr, sid, nullptr, &nameSize, nullptr, &domainSize, &type);
    if (!nameSize) return {};
    QString name(nameSize, Qt::Uninitialized), domain(domainSize, Qt::Uninitialized);
    if (!LookupAccountSidW(nullptr, sid, reinterpret_cast<wchar_t *>(name.data()), &nameSize,
                          reinterpret_cast<wchar_t *>(domain.data()), &domainSize, &type)) return {};
    name.truncate(nameSize);
    domain.truncate(domainSize);
    return domain.isEmpty() ? name : domain + u'\\' + name;
#else
    if (const auto *user = getpwuid(id.owner)) return QString::fromLocal8Bit(user->pw_name);
    return {};
#endif
}

}
