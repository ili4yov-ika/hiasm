#pragma once

#include <QJsonObject>

bool mcpPackageAuthoringEnabled();
QJsonObject authorPackageTool(const QString &tool, const QJsonObject &args);
