#pragma once

#include "system_process.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QProcessEnvironment>
#include <QStandardPaths>

namespace HiasmSystem {

enum class InventoryKind { Processor, Adapter, Disk, Process, Board, Memory, Pnp };

inline QString idField(InventoryKind kind) {
    if (kind == InventoryKind::Process) return QStringLiteral("ProcessId");
    if (kind == InventoryKind::Memory) return QStringLiteral("Tag");
    return QStringLiteral("DeviceID");
}

inline QList<QVariantMap> inventory(InventoryKind kind, const QString &host, const QString &allFields) {
    QList<QVariantMap> result;
    const bool local = host.isEmpty() || host == QStringLiteral(".") ||
        host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0;
#ifdef Q_OS_WIN
    const QString classes[]{"Win32_Processor", "Win32_NetworkAdapterConfiguration", "Win32_LogicalDisk",
                            "Win32_Process", "Win32_BaseBoard", "Win32_PhysicalMemory", "Win32_PnPEntity"};
    auto className = classes[int(kind)];
    auto fields = allFields.split(u',', Qt::SkipEmptyParts);
    auto id = idField(kind);
    if (kind == InventoryKind::Adapter) id = QStringLiteral("Index");
    if (!fields.contains(id, Qt::CaseInsensitive)) fields.append(id);
    const auto executable = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
    if (executable.isEmpty()) return result;
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("HIASM_INVENTORY_CLASS"), className);
    env.insert(QStringLiteral("HIASM_INVENTORY_HOST"), local ? QString() : host);
    env.insert(QStringLiteral("HIASM_INVENTORY_FIELDS"), fields.join(u','));
    process.setProcessEnvironment(env);
    const QString script = QStringLiteral(
        "$ErrorActionPreference='Stop'; $ProgressPreference='SilentlyContinue';"
        "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);"
        "$p=@{ClassName=$env:HIASM_INVENTORY_CLASS};"
        "if ($env:HIASM_INVENTORY_HOST) {$p.ComputerName=$env:HIASM_INVENTORY_HOST};"
        "$fields=$env:HIASM_INVENTORY_FIELDS.Split(',') | ForEach-Object {$_.Trim()} | "
        "Where-Object {$_ -match '^[A-Za-z][A-Za-z0-9_]*$'};"
        "ConvertTo-Json -Compress -Depth 4 -InputObject @(Get-CimInstance @p | Select-Object -Property $fields)");
    process.start(executable, {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), script});
    if (!process.waitForStarted(5000)) return result;
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished(1000);
        return result;
    }
    if (process.exitCode() != 0 || process.exitStatus() != QProcess::NormalExit) return result;
    const auto rows = QJsonDocument::fromJson(process.readAllStandardOutput()).array();
    for (const auto &row : rows) {
        auto fields = row.toObject().toVariantMap();
        if (kind == InventoryKind::Adapter) fields.insert(QStringLiteral("DeviceID"), fields.value(QStringLiteral("Index")));
        result.append(std::move(fields));
    }
#else
    Q_UNUSED(allFields);
    if (!local) return result;
    switch (kind) {
    case InventoryKind::Processor: {
        const auto info = cpu();
        result.append(QVariantMap{{"DeviceID", "CPU0"}, {"Name", info.value("name")},
            {"Manufacturer", info.value("vendor")}, {"Description", QSysInfo::currentCpuArchitecture()},
            {"MaxClockSpeed", info.value("frequency")}, {"L2CacheSize", info.value("l2")}});
        break;
    }
    case InventoryKind::Adapter:
        for (const auto &iface : QNetworkInterface::allInterfaces()) {
            QStringList addresses, masks;
            for (const auto &address : iface.addressEntries()) {
                addresses.append(address.ip().toString());
                masks.append(address.netmask().toString());
            }
            result.append(QVariantMap{{"DeviceID", iface.index()}, {"Name", iface.humanReadableName()},
                {"MACAddress", iface.hardwareAddress()}, {"IPAddress", addresses}, {"IPSubnet", masks},
                {"SystemName", QSysInfo::machineHostName()}});
        }
        break;
    case InventoryKind::Disk:
        for (const auto &disk : QStorageInfo::mountedVolumes()) {
            if (!disk.isReady()) continue;
            result.append(QVariantMap{{"DeviceID", disk.rootPath()}, {"Description", disk.displayName()},
                {"VolumeName", disk.name()}, {"FileSystem", QString::fromUtf8(disk.fileSystemType())},
                {"Size", disk.bytesTotal()}, {"FreeSpace", disk.bytesFree()}});
        }
        break;
    case InventoryKind::Process:
        for (const auto &process : processes()) {
            const auto pid = process.pid;
            const auto data = readFile(QStringLiteral("/proc/%1/cmdline").arg(pid));
            const auto arguments = QString::fromUtf8(QByteArray(data).replace('\0', ' ')).trimmed();
            result.append(QVariantMap{{"ProcessId", pid}, {"ParentProcessId", process.parent}, {"Name", process.name},
                {"ThreadCount", process.threads}, {"ExecutablePath", processPath(pid)}, {"CommandLine", arguments},
                {"OSName", QSysInfo::prettyProductName()}, {"WindowsVersion", QSysInfo::productVersion()}});
        }
        break;
    case InventoryKind::Board: {
        const auto dmi = [](const char *name) {
            return QString::fromUtf8(readFile(QStringLiteral("/sys/class/dmi/id/") + QString::fromLatin1(name))).trimmed();
        };
        const auto product = dmi("board_name");
        if (!product.isEmpty()) result.append(QVariantMap{{"Name", product}, {"Manufacturer", dmi("board_vendor")},
            {"Model", product}, {"Product", product}, {"SerialNumber", dmi("board_serial")}, {"Version", dmi("board_version")}});
        break;
    }
    case InventoryKind::Memory: {
        const auto stats = memory();
        if (stats.value("RAM").toULongLong() > 0) result.append(QVariantMap{{"Tag", "RAM"}, {"Name", "RAM"},
            {"Capacity", stats.value("RAM")}});
        break;
    }
    case InventoryKind::Pnp: {
        for (const auto &iface : QNetworkInterface::allInterfaces())
            result.append(QVariantMap{{"DeviceID", iface.name()}, {"Name", iface.humanReadableName()},
                {"PNPClass", "Network"}, {"Present", true}, {"MACAddress", iface.hardwareAddress()}});
        for (const auto &disk : QStorageInfo::mountedVolumes()) {
            if (!disk.isReady()) continue;
            result.append(QVariantMap{{"DeviceID", disk.rootPath()}, {"Name", disk.displayName()},
                {"PNPClass", "Storage"}, {"Present", true}, {"FileSystem", QString::fromUtf8(disk.fileSystemType())}});
        }
        break;
    }
    }
#endif
    return result;
}

inline QVariant field(const QVariantMap &fields, const QString &name) {
    auto exact = fields.constFind(name);
    if (exact != fields.cend()) return *exact;
    for (auto item = fields.cbegin(); item != fields.cend(); ++item)
        if (item.key().compare(name, Qt::CaseInsensitive) == 0) return *item;
    return {};
}

inline bool findItem(const QList<QVariantMap> &rows, InventoryKind kind, QString id, QVariantMap &current) {
    current.clear();
    if (kind == InventoryKind::Disk && id.size() == 1 && id.at(0).isLetter()) id += u':';
    const auto fieldName = idField(kind);
    for (const auto &row : rows) {
        if (!id.isEmpty() && field(row, fieldName).toString().compare(id, Qt::CaseInsensitive) != 0) continue;
        current = row;
        return true;
    }
    return false;
}

struct Inventory : QObject {
    using QObject::QObject;
    QVariantMap fields;
    QStringList ids;
    QVariant get(const QString &key) const { return field(fields, key); }
    qint64 occupied() const { return get(QStringLiteral("Size")).toLongLong() - get(QStringLiteral("FreeSpace")).toLongLong(); }
};

inline QVariantList fieldList(const QVariant &value) {
    if (value.metaType().id() == QMetaType::QStringList) {
        QVariantList result;
        for (const auto &text : value.toStringList()) result.append(text);
        return result;
    }
    return value.toList();
}

}
