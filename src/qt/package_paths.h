#pragma once

#include <QFileInfo>
#include <QStringList>
#include <optional>

QStringList nativePackRoots();
QString userPackRoot();
QString nativePackagePath(const QString &id);
QString nativeFasm2Package();
QString resolveSchemePack(const QString &id);
QStringList legacyInstallationRoots();
QString codePackRoot();
QFileInfoList legacyPackDirectories();
bool isInLegacyInstallation(const QString &path);
QString packageDirectory(const QString &root, const QString &id);
QString packageDatabase(const QString &directory);
QString packageFormIconPath(const QString &root, const QString &pack);
std::optional<QByteArray> encodeWindows1251(QStringView text);
QString decodePackageText(const QByteArray &bytes);
