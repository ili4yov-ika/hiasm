#pragma once

#include <QString>

namespace PathProperty {

inline const QString modeSuffix = QStringLiteral("$Relative");

inline bool isDirectory(const QString &name) {
    return name.compare("NameDir", Qt::CaseInsensitive) == 0;
}

inline bool isPath(const QString &name) {
    return isDirectory(name) || name.compare("NameFile", Qt::CaseInsensitive) == 0 ||
        name.compare("FileName", Qt::CaseInsensitive) == 0;
}

inline QString normalizedRelativePath(QString path) {
    if (path.startsWith(".\\") || path.startsWith("..\\")) path.replace(u'\\', u'/');
    return path;
}

}
