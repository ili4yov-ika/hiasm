#pragma once

#include "system_inventory.h"
#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QFileSystemWatcher>
#include <QStyle>
#include <functional>

#ifdef Q_OS_WIN
#include <cfgmgr32.h>
#endif

namespace HiasmSystem {

class Devices final : public QObject, public QAbstractNativeEventFilter {
public:
    using QObject::QObject;
    ~Devices() override {
#ifdef Q_OS_WIN
        if (QCoreApplication::instance()) QCoreApplication::instance()->removeNativeEventFilter(this);
#endif
    }

    QList<QVariantMap> devices;
    QList<QVariantList> rows;
    int classes = 0;
    bool stop = false, hidden = false;
    std::function<void()> changed;

    void watch() {
#ifdef Q_OS_WIN
        QCoreApplication::instance()->installNativeEventFilter(this);
#elif defined(Q_OS_LINUX)
        if (QFileInfo::exists(QStringLiteral("/sys/class/net"))) watcher_.addPath(QStringLiteral("/sys/class/net"));
        if (QFileInfo::exists(QStringLiteral("/sys/class/block"))) watcher_.addPath(QStringLiteral("/sys/class/block"));
        connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this] { if (changed) changed(); });
#endif
    }

    void scan() {
        auto found = inventory(InventoryKind::Pnp, QStringLiteral("."),
            QStringLiteral("DeviceID,PNPDeviceID,Name,Description,Manufacturer,PNPClass,ClassGuid,"
                           "Present,Service,Status,ErrorDescription,ConfigManagerErrorCode"));
        devices.clear();
        rows.clear();
        stop = false;
        QHash<QString, int> groupIds;
        for (const auto &device : found) {
            const auto present = field(device, QStringLiteral("Present"));
            if (!hidden && present.isValid() && !present.isNull() && !present.toBool()) continue;
            const auto group = field(device, QStringLiteral("PNPClass")).toString();
            const auto guid = field(device, QStringLiteral("ClassGuid")).toString();
            auto parent = groupIds.value(group, 0);
            if (!parent) {
                parent = int(rows.size() + 1);
                groupIds.insert(group, parent);
                rows.append(QVariantList{0, parent, 0, group.isEmpty() ? QStringLiteral("Devices") : group, -1, guid, 0});
            }
            const auto index = devices.size();
            devices.append(device);
            const auto icon = group.compare(QStringLiteral("Network"), Qt::CaseInsensitive) == 0 ? 1 :
                (group.compare(QStringLiteral("Storage"), Qt::CaseInsensitive) == 0 ||
                 group.compare(QStringLiteral("DiskDrive"), Qt::CaseInsensitive) == 0 ? 2 : 0);
            rows.append(QVariantList{parent, rows.size() + 1, icon, field(device, QStringLiteral("Name")),
                index, guid, field(device, QStringLiteral("ConfigManagerErrorCode"))});
        }
        classes = int(groupIds.size());
    }
    QList<QVariantList> details(int index, bool nonempty) const {
        QList<QVariantList> values;
        if (index < 0 || index >= devices.size()) return values;
        const auto &device = devices.at(index);
        for (auto item = device.cbegin(); item != device.cend(); ++item)
            if (!nonempty || !item->toString().isEmpty()) values.append(QVariantList{item.key(), *item});
        return values;
    }
    static QVariantList icons() {
        QVariantList result;
        for (const auto icon : {QStyle::SP_ComputerIcon, QStyle::SP_DriveNetIcon, QStyle::SP_DriveHDIcon})
            result.append(QApplication::style()->standardIcon(icon).pixmap(16, 16).toImage());
        return result;
    }

    int setEnabled(int index, bool enabled) const {
#ifdef Q_OS_WIN
        if (index < 0 || index >= devices.size()) return -1;
        const auto id = field(devices.at(index), QStringLiteral("DeviceID")).toString();
        if (id.isEmpty()) return -1;
        using Locate = CONFIGRET (WINAPI *)(PDEVINST, DEVINSTID_W, ULONG);
        using Change = CONFIGRET (WINAPI *)(DEVINST, ULONG);
        const auto library = QStringLiteral("cfgmgr32");
        static const auto locate = reinterpret_cast<Locate>(QLibrary::resolve(library, "CM_Locate_DevNodeW"));
        static const auto enable = reinterpret_cast<Change>(QLibrary::resolve(library, "CM_Enable_DevNode"));
        static const auto disable = reinterpret_cast<Change>(QLibrary::resolve(library, "CM_Disable_DevNode"));
        DEVINST node = 0;
        auto name = id.toStdWString();
        if (!locate || locate(&node, name.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return -1;
        const auto change = enabled ? enable : disable;
        return change && change(node, 0) == CR_SUCCESS ? (enabled ? 1 : 2) : -1;
#else
        Q_UNUSED(index);
        Q_UNUSED(enabled);
        // Qt can list interfaces and volumes, but has no generic device toggle.
        return -1;
#endif
    }
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override {
#ifdef Q_OS_WIN
        const auto *event = static_cast<MSG *>(message);
        if (event->message == WM_DEVICECHANGE && event->wParam == 7 && changed) changed();
#else
        Q_UNUSED(message);
#endif
        return false;
    }
private:
    QFileSystemWatcher watcher_;
};

}
