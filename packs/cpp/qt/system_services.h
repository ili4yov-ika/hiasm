#pragma once

#include "system_process.h"

namespace HiasmSystem {

enum class ServiceAction { Start, Stop, Pause, Continue, Shutdown };

#ifdef Q_OS_WIN
class ServiceHandle {
public:
    explicit ServiceHandle(SC_HANDLE value) : value(value) {}
    ~ServiceHandle() { if (value) CloseServiceHandle(value); }
    ServiceHandle(const ServiceHandle &) = delete;
    ServiceHandle &operator=(const ServiceHandle &) = delete;
    SC_HANDLE value;
};
#endif

inline int serviceOperation(const QString &name, ServiceAction action) {
#ifdef Q_OS_WIN
    const ServiceHandle manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!manager.value) return int(GetLastError());
    const DWORD access = action == ServiceAction::Start ? SERVICE_START :
        action == ServiceAction::Pause || action == ServiceAction::Continue ? SERVICE_PAUSE_CONTINUE : SERVICE_STOP;
    const ServiceHandle service(OpenServiceW(manager.value, reinterpret_cast<LPCWSTR>(name.utf16()), access));
    if (!service.value) return int(GetLastError());
    if (action == ServiceAction::Start)
        return StartServiceW(service.value, 0, nullptr) ? 0 : int(GetLastError());
    const DWORD commands[]{0, SERVICE_CONTROL_STOP, SERVICE_CONTROL_PAUSE, SERVICE_CONTROL_CONTINUE, SERVICE_CONTROL_SHUTDOWN};
    SERVICE_STATUS status{};
    return ControlService(service.value, commands[int(action)], &status) ? 0 : int(GetLastError());
#else
    Q_UNUSED(name); Q_UNUSED(action);
    return 50;
#endif
}

inline int serviceStatus(const QString &name) {
#ifdef Q_OS_WIN
    const ServiceHandle manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!manager.value) return 0;
    const ServiceHandle service(OpenServiceW(manager.value, reinterpret_cast<LPCWSTR>(name.utf16()), SERVICE_QUERY_STATUS));
    SERVICE_STATUS status{};
    return service.value && QueryServiceStatus(service.value, &status) ? int(status.dwCurrentState) : 0;
#else
    Q_UNUSED(name);
    return 0;
#endif
}

inline QList<QVariantList> services(int type, int state) {
    QList<QVariantList> entries;
#ifdef Q_OS_WIN
    const ServiceHandle manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE));
    if (!manager.value) return entries;
    const DWORD types[]{SERVICE_WIN32, SERVICE_DRIVER, SERVICE_WIN32 | SERVICE_DRIVER};
    const DWORD states[]{SERVICE_ACTIVE, SERVICE_INACTIVE, SERVICE_STATE_ALL};
    DWORD required = 0, count = 0, resume = 0;
    QByteArray buffer(65536, '\0');
    bool more;
    do {
        const auto ok = EnumServicesStatusExW(manager.value, SC_ENUM_PROCESS_INFO, types[qBound(0, type, 2)],
            states[qBound(0, state, 2)], reinterpret_cast<LPBYTE>(buffer.data()), DWORD(buffer.size()),
            &required, &count, &resume, nullptr);
        more = !ok && GetLastError() == ERROR_MORE_DATA;
        if (!ok && !more) break;
        const auto *items = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW *>(buffer.constData());
        for (DWORD i = 0; i < count; ++i) {
            const auto &item = items[i];
            entries.append(QVariantList{QString::fromWCharArray(item.lpServiceName),
                QString::fromWCharArray(item.lpDisplayName), int(item.ServiceStatusProcess.dwCurrentState)});
        }
        if (more && !count) {
            if (required <= DWORD(buffer.size())) break;
            buffer.resize(required);
        }
    } while (more);
#else
    Q_UNUSED(type); Q_UNUSED(state);
#endif
    return entries;
}

inline bool serviceInstaller(const QString &program, bool install) {
#ifdef Q_OS_WIN
    return !program.isEmpty() && QProcess::startDetached(program,
        {install ? QStringLiteral("/install") : QStringLiteral("/uninstall")});
#else
    Q_UNUSED(program); Q_UNUSED(install);
    return false;
#endif
}

}
