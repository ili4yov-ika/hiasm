#pragma once

#include <QStringList>
#include <QVariant>
#include <functional>

struct CoreScriptEdit {
    int element;
    QString property;
    QVariant value;
};

struct CoreScriptResult {
    QList<CoreScriptEdit> edits;
    QStringList messages;
    QString error;
};

using CoreScriptProperty = std::function<QVariant(int, const QString &)>;
CoreScriptResult runCoreEditorScript(const QStringList &lines, const QString &event, int self,
                                     const QString &argument, const CoreScriptProperty &property);
