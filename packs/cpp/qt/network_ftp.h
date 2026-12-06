#pragma once

#include "network_ports.h"
#include "package_utilities.h"
#include <QDateTime>
#include <QFileInfo>
#include <QRegularExpression>

namespace HiasmNet {

inline QString ftpError(Ftp *client, int status) {
    if (!client) return QStringLiteral("Select an FTP_Client element");
    return client->error.isEmpty() ? QString::number(status) : client->error;
}

inline void ftpNotify(Ftp *client, const QString &message, int route) {
    if (client && route != 1 && client->globalError) client->globalError(message);
}

struct FtpEntry {
    QString name;
    bool directory = false;
    qint64 size = -1;
    QString modified;
};

inline QList<FtpEntry> ftpEntries(const QByteArray &list, const QString &mask = QStringLiteral("*"), int include = 2) {
    static const QRegularExpression unixLine(QStringLiteral(
        "^([d-])[rwxstST-]{9}\\S*\\s+\\d+\\s+\\S+\\s+\\S+\\s+(\\d+)\\s+(\\S+\\s+\\S+\\s+\\S+)\\s+(.+)$"));
    static const QRegularExpression dosLine(QStringLiteral(
        "^(\\d+[-/]\\d+[-/]\\d+\\s+\\d+:\\d+\\s*[AP]M)\\s+(<DIR>|\\d+)\\s+(.+)$"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpression wildcard(QRegularExpression::wildcardToRegularExpression(mask.isEmpty() ? QStringLiteral("*") : mask));
    QList<FtpEntry> items;
    for (auto raw : QString::fromUtf8(list).split(u'\n', Qt::SkipEmptyParts)) {
        if (raw.endsWith(u'\r')) raw.chop(1);
        FtpEntry item;
        if (const auto match = unixLine.match(raw); match.hasMatch()) {
            item = {match.captured(4), match.captured(1) == "d", match.captured(2).toLongLong(), match.captured(3)};
        } else if (const auto match = dosLine.match(raw); match.hasMatch()) {
            const bool directory = match.captured(2).startsWith(u'<');
            item = {match.captured(3), directory, directory ? -1 : match.captured(2).toLongLong(), match.captured(1)};
        } else {
            if (raw.startsWith("total ") || raw.isEmpty() || raw.startsWith("lrwx")) continue;
            item.name = raw;
        }
        if (item.name != "." && item.name != ".." && wildcard.match(item.name).hasMatch() &&
            (include == 2 || item.directory == (include == 0))) items.append(item);
    }
    return items;
}

struct FtpSearch final : QObject {
    using QObject::QObject;
    FtpEntry current;
};

}
