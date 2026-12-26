#pragma once

#include <QStringList>

int buildSchemeCommand(const QStringList &args, bool generateOnly, bool debug = false);

void buildFasm2ComponentModule(const QString &source, const QString &name, const QString &output, bool generateOnly);
