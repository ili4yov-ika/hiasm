#include "package_manifest.h"
#include "package_paths.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }
}

PackageManifest readPackageManifest(const QString &fileName) {
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
        fail(QStringLiteral("Cannot read package manifest: %1").arg(fileName));
    const auto source = decodePackageText(file.readAll());
    static const QRegularExpression token(QStringLiteral(
        R"his(\G(?:\s+|//[^\r\n]*|/\*[\s\S]*?\*/)*(?:"((?:[^"\\\r\n]|\\["\\])*)"|([a-zA-Z_]\w*|[(){}.;,])|$))his"));
    qsizetype offset = 0;
    QString value;
    bool quoted = false;
    const auto next = [&] {
        const auto match = token.match(source, offset);
        if (!match.hasMatch()) fail(QStringLiteral("Invalid HIS syntax at offset %1").arg(offset));
        offset = match.capturedEnd();
        quoted = match.capturedStart(1) >= 0;
        value = quoted ? match.captured(1) : match.captured(2);
        if (quoted) {
            static const QRegularExpression escaped(QStringLiteral(R"(\\(["\\]))"));
            value.replace(escaped, QStringLiteral("\\1"));
        }
    };
    const auto take = [&](const char *expected) {
        next();
        if (quoted || value != QLatin1String(expected))
            fail(QStringLiteral("Expected '%1' in package manifest").arg(QString::fromLatin1(expected)));
    };
    for (const auto *part : {"function", "run", "(", ")", "{"}) take(part);
    static const QRegularExpression identifier(QStringLiteral(R"(^[A-Za-z0-9_]+$)"));
    PackageManifest manifest;
    QSet<QString> entries;
    for (;;) {
        next();
        if (!quoted && value == "}") break;
        if (quoted || value != "sys") fail(QStringLiteral("Only package registration is supported in HIS files"));
        take(".");
        next();
        const auto operation = value;
        if (quoted || (operation != "addpack" && operation != "addproject" && operation != "setcompiler"))
            fail(QStringLiteral("Unsupported HIS operation: %1").arg(operation));
        take("(");
        QStringList args;
        const int count = operation == "addpack" ? 4 : operation == "addproject" ? 6 : 2;
        for (int i = 0; i < count; ++i) {
            if (i) take(",");
            next();
            if (!quoted) fail(QStringLiteral("Expected a string argument in %1").arg(operation));
            args.append(value);
        }
        take(")");
        take(";");
        const auto id = args.first().toLower();
        if (!identifier.match(id).hasMatch()) fail(QStringLiteral("Invalid package identifier"));
        if (operation == "addpack") {
            if (!manifest.id.isEmpty() || args.at(1).isEmpty() || !identifier.match(args.at(3)).hasMatch())
                fail(QStringLiteral("Invalid or repeated package declaration"));
            manifest = {id, args.at(1), args.at(2), args.at(3).toLower(), {}, {}};
        } else if (manifest.id != id) {
            fail(QStringLiteral("Register the package before its projects and compiler"));
        } else if (operation == "addproject") {
            const auto entry = args.at(1);
            if (!identifier.match(entry).hasMatch() || entries.contains(entry.toLower()) ||
                (!args.at(4).isEmpty() && !identifier.match(args.at(4)).hasMatch()))
                fail(QStringLiteral("Invalid or repeated project entry: %1").arg(entry));
            entries.insert(entry.toLower());
            manifest.projects.append({entry, args.at(2), args.at(3), args.at(4)});
        } else {
            manifest.compiler = args.at(1);
        }
    }
    next();
    if (quoted || !value.isEmpty() || manifest.id.isEmpty() || manifest.projects.isEmpty())
        fail(QStringLiteral("Incomplete package manifest or unexpected content after run()"));
    return manifest;
}
