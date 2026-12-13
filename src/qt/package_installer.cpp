#include "package_manifest.h"
#include "package_paths.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QtCore/private/qzipreader_p.h>
#include <array>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString &message) { throw std::runtime_error(message.toStdString()); }

bool safePath(const QString &name) {
    if (QDir::isAbsolutePath(name) || QDir::cleanPath(name) != name) return false;
    static const QRegularExpression reserved(QStringLiteral(
        R"(^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(\.|$))"), QRegularExpression::CaseInsensitiveOption);
    for (const auto &part : name.split(u'/')) {
        if (part.isEmpty() || part == "." || part == ".." || part.endsWith(u'.') ||
            part.endsWith(u' ') || reserved.match(part).hasMatch()) return false;
        for (const auto ch : part)
            if (ch.unicode() < 32 || QStringView(u"\\:<>\"|?*").contains(ch)) return false;
    }
    return true;
}

quint32 crc32(const QByteArray &data) {
    static const auto table = [] {
        std::array<quint32, 256> values{};
        for (quint32 i = 0; i < values.size(); ++i) {
            auto value = i;
            for (int bit = 0; bit < 8; ++bit) value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0u);
            values[i] = value;
        }
        return values;
    }();
    quint32 crc = 0xffffffffu;
    for (const unsigned char ch : data) crc = table[(crc ^ ch) & 0xff] ^ (crc >> 8);
    return ~crc;
}

QString extractPackage(const QString &fileName, const QDir &stage) {
    QZipReader archive(fileName);
    const auto files = archive.fileInfoList();
    if (archive.status() != QZipReader::NoError || files.isEmpty())
        fail(QStringLiteral("Cannot read HIZ ZIP archive: %1").arg(fileName));
    QSet<QString> paths;
    QStringList manifests;
    qint64 size = 0;
    for (const auto &file : files) {
        auto path = file.filePath;
        if (file.isDir && path.endsWith(u'/')) path.chop(1);
        const auto key = path.toCaseFolded();
        if (!safePath(path) || paths.contains(key) || file.isSymLink || (!file.isDir && !file.isFile))
            fail(QStringLiteral("Invalid or repeated HIZ entry: %1").arg(path));
        paths.insert(key);
        if (file.size < 0 || file.size > 128 * 1024 * 1024 || (size += file.size) > 1024ll * 1024 * 1024)
            fail(QStringLiteral("HIZ contents exceed the size limit"));
        if (file.isDir) {
            if (!stage.mkpath(path)) fail(QStringLiteral("Cannot create HIZ directory: %1").arg(path));
            continue;
        }
        const auto destination = stage.filePath(path);
        if (!stage.mkpath(QFileInfo(path).path())) fail(QStringLiteral("Cannot create the parent of %1").arg(path));
        QFile output(destination);
        const auto data = archive.fileData(file.filePath);
        if (data.size() != file.size || crc32(data) != file.crc || !output.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
            output.write(data) != data.size() || !output.flush())
            fail(QStringLiteral("Cannot extract HIZ entry: %1").arg(path));
        if (file.permissions & QFileDevice::ExeOwner)
            output.setPermissions(output.permissions() | QFileDevice::ExeOwner);
        if (path.count(u'/') <= 1 && path.endsWith(".his", Qt::CaseInsensitive)) manifests.append(destination);
    }
    if (manifests.size() != 1) fail(QStringLiteral("A HIZ must contain one HIS at the root or inside one package folder"));
    return manifests.first();
}

void copyPackage(const QDir &source, const QDir &stage) {
    QDirIterator files(source.path(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const auto file = files.nextFileInfo();
        const auto path = source.relativeFilePath(file.filePath());
        if (!safePath(path) || file.isSymLink() || file.isJunction())
            fail(QStringLiteral("Invalid package path: %1").arg(path));
        if (!(file.isDir() ? stage.mkpath(path) : file.isFile() && QFile::copy(file.filePath(), stage.filePath(path))))
            fail(QStringLiteral("Cannot copy package file: %1").arg(path));
    }
}
}

QString installPackage(const QString &fileName) {
    const QDir root(userPackRoot());
    if (root.path().isEmpty() || !root.mkpath(".")) fail(QStringLiteral("Cannot create the user packages directory"));
    QTemporaryDir stage(root.filePath(".install-XXXXXX"));
    if (!stage.isValid()) fail(stage.errorString());
    const auto suffix = QFileInfo(fileName).suffix().toLower();
    const bool archive = suffix == "hiz";
    if (!archive && suffix != "his") fail(QStringLiteral("Use a .his or .hiz package"));
    const auto manifestFile = archive ? extractPackage(fileName, QDir(stage.path())) : QFileInfo(fileName).absoluteFilePath();
    const auto manifest = readPackageManifest(manifestFile);
    const auto source = QFileInfo(manifestFile).absoluteDir();
    if (!safePath(manifest.id) || !QFileInfo(source.filePath("conf")).isDir() || packageDatabase(source.path()).isEmpty())
        fail(QStringLiteral("The HIS must be beside the package's conf/ and elements.db"));
    for (const auto &project : manifest.projects)
        if (!QFileInfo(source.filePath("new/" + project.entry + ".sha")).isFile())
            fail(QStringLiteral("Project template is missing: %1").arg(project.entry));
    if (QFileInfo::exists(root.filePath(manifest.id)))
        fail(QStringLiteral("Package %1 already exists in the user packages directory").arg(manifest.id));
    QString prepared = source.path();
    if (!archive) {
        prepared = stage.filePath("payload");
        const auto relative = source.relativeFilePath(prepared);
        if (!relative.startsWith("../") && !QDir::isAbsolutePath(relative))
            fail(QStringLiteral("The package source cannot contain the user packages directory"));
        if (!QDir().mkpath(prepared)) fail(QStringLiteral("Cannot create the package staging directory"));
        copyPackage(source, QDir(prepared));
    }
    const auto destination = root.absoluteFilePath(manifest.id);
    if (!QDir().rename(prepared, destination))
        fail(QStringLiteral("Cannot install package to %1").arg(destination));
    return destination;
}
