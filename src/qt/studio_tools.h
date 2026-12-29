#pragma once

#include <QHash>
#include <QList>
#include <QSettings>
#include <QStringList>

class QAction;
class QWidget;
class SchemeEditor;

QSettings studioSettings();
inline constexpr char chatbotFullAccessSetting[] = "chat/fullToolAccess";

struct CompilerProfile {
    QString id, name, extension, program, arguments;
    QString installation;
    bool active = false;
};

QList<CompilerProfile> nativeCompilerProfiles();
QList<CompilerProfile> packageCompilerProfiles(const QString &pack);
CompilerProfile selectedNativeCompiler(const QString &pack);
void saveCompilerProfile(const CompilerProfile &profile);
QString compilerSelection(const QString &pack);
void setCompilerSelection(const QString &pack, const QString &id);

using CommandLayouts = QHash<QString, QStringList>;
struct CommandTarget { QString id, title; };
using CommandActions = QHash<QString, QAction *>;

bool editStudioPreferences(QWidget *parent);
bool editCommandLayouts(QWidget *parent, const QList<CommandTarget> &targets, const CommandActions &actions,
                        const CommandLayouts &defaults, CommandLayouts &layouts);
bool editCompilerProfiles(QWidget *parent, const QString &pack);
bool editPackageCompilers(QWidget *parent, const QString &pack);
bool editElementDefinition(QWidget *parent, const QString &pack, const QString &element);
void showSchemeStatistics(QWidget *parent, const SchemeEditor &editor);
