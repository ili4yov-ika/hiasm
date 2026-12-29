#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <functional>

class QLocalServer;
class QObject;
class QIODevice;

using McpIdeHandler = std::function<QJsonObject(const QString &, const QJsonObject &)>;

int runMcpServer(const QStringList &arguments);
int runMcpSession(QIODevice &input, QIODevice &output, const QString &workspace, bool allowBuild);
QJsonArray mcpToolCatalog();
QJsonObject invokeMcpTool(const QString &tool, const QJsonObject &args, const QString &workspace,
                         bool allowBuild, const McpIdeHandler &ide = {});
QJsonObject mcpSchemeSnapshot(const QString &source, bool includeSource);
QString mcpEditedSource(const QString &source, const QJsonObject &args);
QLocalServer *startMcpIdeBridge(QObject *parent, const std::function<QJsonObject(const QString &, const QJsonObject &)> &call);
