#pragma once

#include <QList>
#include <QString>

struct PackageProject {
    QString entry, title, description, extension;
};

struct PackageManifest {
    QString id, title, description, language, compiler;
    QList<PackageProject> projects;
};

// Reads the registration calls in a HiAsm install script without executing it.
PackageManifest readPackageManifest(const QString &fileName);
QString installPackage(const QString &fileName);
