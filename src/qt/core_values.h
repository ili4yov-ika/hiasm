#pragma once

#include "legacy_text.h"

#include <QFile>
#include <QSaveFile>
#include <QStringList>
#include <optional>

namespace CoreValues {
inline QStringList lines(QString text) {
    if (text.isEmpty()) return {};
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    auto result = text.split(u'\n');
    if (result.last().isEmpty()) result.removeLast();
    return result;
}

inline std::optional<QString> loadText(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    return HiasmText::decode(file.readAll());
}

inline void saveText(const QString &path, const QString &text) {
    QSaveFile file(path);
    const auto bytes = text.toUtf8();
    if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()) file.commit();
}
}
