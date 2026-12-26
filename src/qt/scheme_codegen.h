#pragma once

#include "project_type.h"
#include "scheme_diagram.h"
#include <QByteArray>
#include <QJsonArray>
#include <QString>

struct GeneratedScheme {
    QByteArray source;
    ProjectType type = ProjectType::Unknown;
    bool gui = false;
    bool release = false;
    bool core = false;
    bool sdkControl = false;
    bool activeX = false;
    bool taskProgress = false;
    SchemeWebWidgets webWidgets;
    QString version;
    QString description;
    QString internalName;
    QString contact;
};

void routeCoreHelpers(SchemeDiagram &diagram, bool coreProject);
void expandSchemeLinks(SchemeDiagram &diagram, bool coreProject);
QJsonArray collectLinguistMessages(const SchemeDiagram &diagram, const QString &packs, const QString &pack);

// Throws std::runtime_error with a diagnostic when the project cannot be built.
GeneratedScheme generateCppScheme(const QString &source, const QString &packs,
                                  const QString &library, const QString &projectName, bool trace = false,
                                  bool windowsTarget = false);
