#pragma once

#include <QString>
#include "studio_tools.h"

struct LegacyProject {
    QString directory;
    QString root;
    QString entry;
    QString suffix;
    QString maker;
    QString compiler;
    QString arguments;
    QString sourceExtension;
    bool sourceOnly = false;
};

struct SchemeDiagram;
QString schemePackage(const QString &source);
QString legacyWineProgram();
QString legacyCodegenBridge();
bool legacyDebugEntry(const QString &pack, const QString &entry);
LegacyProject legacyProject(const QString &package, const SchemeDiagram &diagram);
QList<CompilerProfile> legacyCompilerProfiles(const QString &package);
void buildLegacyScheme(const LegacyProject &project, const SchemeDiagram &diagram,
                       const QString &name, const QString &output, bool debug = false);
