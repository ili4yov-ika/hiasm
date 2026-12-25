#include "example_build_windows.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <cstdio>
#include <qt_windows.h>
#include <aclapi.h>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (false)

static bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

static QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    CHECK(temp.isValid());
    const auto packs = temp.filePath("HiAsm Studio/packs");
    const auto example = packs + "/cpp/example/Примеры с пробелами";
    CHECK(QDir().mkpath(example));
    const auto artifact = example + "/build/qt-native/Test Example.exe";
    const auto target = installedExampleBuild(artifact, packs);
    CHECK(target && target->exampleDirectory == example && target->configuration == "qt-native");
    const auto localized = packs + "/fasm2/lang/ru/example/Виджеты";
    CHECK(QDir().mkpath(localized));
    const auto localizedTarget = installedExampleBuild(localized + "/build/qt-native/Test.exe", packs);
    CHECK(localizedTarget && localizedTarget->exampleDirectory == localized);
    CHECK(!installedExampleBuild(packs + "/example/build/qt-native/Test.exe", packs));
    CHECK(!installedExampleBuild(packs + "/cpp/example2/build/qt-native/Test.exe", packs));
    const auto unrelated = packs + "/fasm2/lang/ru/example2";
    CHECK(QDir().mkpath(unrelated));
    CHECK(!installedExampleBuild(unrelated + "/build/qt-native/Test.exe", packs));
    CHECK(!installedExampleBuild(example + "/Test.exe", packs));
    CHECK(!buildAccessDenied(artifact));

    // Deny only creation inside the fixture. The test never invokes UAC.
    {
        auto directory = QDir::toNativeSeparators(example).toStdWString();
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        PACL oldAcl = nullptr;
        CHECK(GetNamedSecurityInfoW(directory.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
            nullptr, nullptr, &oldAcl, nullptr, &descriptor) == ERROR_SUCCESS);
        const auto freeDescriptor = qScopeGuard([&] { LocalFree(descriptor); });
        alignas(DWORD) BYTE sid[SECURITY_MAX_SID_SIZE]{};
        DWORD sidSize = sizeof(sid);
        CHECK(CreateWellKnownSid(WinWorldSid, nullptr, sid, &sidSize));
        EXPLICIT_ACCESSW entry{};
        entry.grfAccessPermissions = FILE_ADD_SUBDIRECTORY | FILE_ADD_FILE;
        entry.grfAccessMode = DENY_ACCESS;
        BuildTrusteeWithSidW(&entry.Trustee, sid);
        PACL deniedAcl = nullptr;
        CHECK(SetEntriesInAclW(1, &entry, oldAcl, &deniedAcl) == ERROR_SUCCESS);
        const auto freeAcl = qScopeGuard([&] { LocalFree(deniedAcl); });
        CHECK(SetNamedSecurityInfoW(directory.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
            nullptr, nullptr, deniedAcl, nullptr) == ERROR_SUCCESS);
        const auto restore = qScopeGuard([&] {
            SetNamedSecurityInfoW(directory.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                nullptr, nullptr, oldAcl, nullptr);
        });
        CHECK(buildAccessDenied(artifact));
    }

    CHECK(!buildAccessDenied(artifact));
    const auto staged = temp.filePath("staging");
    const auto source = staged + "/build/qt-native";
    CHECK(QDir().mkpath(source + "/platforms"));
    CHECK(write(source + "/Test Example.exe", "first"));
    CHECK(write(source + "/platforms/qwindows.dll", "library"));
    const auto first = publishExampleBuild(staged, *target);
    if (!first.isEmpty()) std::fprintf(stderr, "%s\n", qPrintable(first));
    CHECK(first.isEmpty());
    CHECK(read(artifact) == "first");
    CHECK(read(example + "/build/qt-native/platforms/qwindows.dll") == "library");
    CHECK(QDir().mkpath(example + "/build/qt-native-debug"));
    CHECK(write(example + "/build/qt-native-debug/Other.exe", "keep"));
    CHECK(write(source + "/Test Example.exe", "second"));
    CHECK(publishExampleBuild(staged, *target).isEmpty());
    CHECK(read(artifact) == "second");
    CHECK(read(example + "/build/qt-native-debug/Other.exe") == "keep");
    return 0;
}
