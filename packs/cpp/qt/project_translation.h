#pragma once

#include "legacy_text.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>

namespace HiasmHelpers {

inline QHash<QString, QString> projectTranslations(const QJsonArray &translators) {
    QHash<QString, QString> table;
    const QDir application(QCoreApplication::applicationDirPath());
    for (const auto &entry : translators) {
        const auto definition = entry.toObject();
        const auto baseLanguage = definition.value("Lang").toString().trimmed();
        const auto key = definition.value("Key").toString().trimmed();
        const auto section = definition.value("Section").toString().trimmed();
        const auto value = definition.value("Value").toString().trimmed();
        QString language = baseLanguage;
        if (definition.value("Place").toVariant().toInt() == 1 && !key.isEmpty()) {
            QSettings settings(application.filePath(key), QSettings::IniFormat);
            settings.beginGroup(section);
            language = settings.value(value, baseLanguage).toString().trimmed();
        }
#ifdef Q_OS_WIN
        else if (!key.isEmpty()) {
            QSettings settings(key + u'\\' + section, QSettings::NativeFormat);
            language = settings.value(value, baseLanguage).toString().trimmed();
        }
#endif
        if (baseLanguage.isEmpty() || language.compare(baseLanguage, Qt::CaseInsensitive) == 0) {
            const auto words = definition.value("LangWords").toObject();
            for (auto it = words.constBegin(); it != words.constEnd(); ++it) table.insert(it.key(), it.value().toString());
        }
        const auto directory = definition.value("LangsDir").toString().trimmed();
        static const QRegularExpression languageCode(QStringLiteral("^[a-zA-Z0-9_-]+$"));
        if (directory.isEmpty() || !languageCode.match(language).hasMatch()) continue;
        QFile file(QDir(application.filePath(directory)).filePath(language + QStringLiteral(".lng")));
        if (!file.open(QIODevice::ReadOnly)) continue;
        auto contents = HiasmText::decode(file.readAll());
        contents.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        contents.replace(u'\r', u'\n');
        for (const auto &line : contents.split(u'\n', Qt::SkipEmptyParts)) {
            const auto pipe = line.indexOf(u'|');
            const auto equals = line.indexOf(u'=');
            const auto split = pipe < 0 ? equals : equals < 0 ? pipe : qMin(pipe, equals);
            if (split > 0) table.insert(line.left(split), line.mid(split + 1));
        }
    }
    return table;
}

} // namespace HiasmHelpers
