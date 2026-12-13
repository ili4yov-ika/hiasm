#pragma once

#include <QString>
#include <optional>

#ifdef Q_OS_WIN
struct InstalledExampleBuild {
    QString exampleDirectory;
    QString configuration;
};

QString installedPacksDirectory();
bool isInstalledExampleDirectory(const QString &directory, const QString &packsDirectory);
std::optional<InstalledExampleBuild> installedExampleBuild(const QString &output, const QString &packsDirectory);
bool buildAccessDenied(const QString &filePath);

// Returns an error message on failure. Windows handles elevation for the copy.
QString publishExampleBuild(const QString &stagingDirectory, const InstalledExampleBuild &destination);
#endif
