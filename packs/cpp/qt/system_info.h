#pragma once

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QLocale>
#include <QOperatingSystemVersion>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QSet>
#include <QStorageInfo>
#include <QSysInfo>
#include <QThread>
#include <QVariant>
#include <QVector>
#include <cmath>
#include <ctime>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#include <winternl.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#include <sys/sysctl.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#else
#include <time.h>
#endif

namespace HiasmSystem {

inline QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

inline int cpuCount() { return qMax(1, QThread::idealThreadCount()); }

inline QVariantMap memory() {
    qulonglong total = 0, free = 0, swap = 0, freeSwap = 0, virt = 0, freeVirt = 0;
#ifdef Q_OS_WIN
    MEMORYSTATUSEX stats{};
    stats.dwLength = sizeof(stats);
    if (GlobalMemoryStatusEx(&stats)) {
        total = stats.ullTotalPhys;
        free = stats.ullAvailPhys;
        swap = stats.ullTotalPageFile;
        freeSwap = stats.ullAvailPageFile;
        virt = stats.ullTotalVirtual;
        freeVirt = stats.ullAvailVirtual;
    }
#elif defined(Q_OS_LINUX)
    QHash<QByteArray, qulonglong> values;
    for (const auto &line : readFile(QStringLiteral("/proc/meminfo")).split('\n')) {
        const auto colon = line.indexOf(':');
        if (colon < 0) continue;
        values.insert(line.left(colon), line.mid(colon + 1).simplified().split(' ').value(0).toULongLong() * 1024);
    }
    total = values.value("MemTotal");
    free = values.value("MemAvailable", values.value("MemFree"));
    if (!total) {
        const auto pageSize = sysconf(_SC_PAGESIZE);
        const auto totalPages = sysconf(_SC_PHYS_PAGES);
        const auto freePages = sysconf(_SC_AVPHYS_PAGES);
        if (pageSize > 0 && totalPages > 0) total = qulonglong(pageSize) * totalPages;
        if (pageSize > 0 && freePages > 0) free = qulonglong(pageSize) * freePages;
    }
    swap = values.value("SwapTotal");
    freeSwap = values.value("SwapFree");
    virt = total + swap;
    freeVirt = free + freeSwap;
#elif defined(Q_OS_MACOS)
    size_t bytes = sizeof(total);
    sysctlbyname("hw.memsize", &total, &bytes, nullptr, 0);
    struct xsw_usage usage{};
    bytes = sizeof(usage);
    if (sysctlbyname("vm.swapusage", &usage, &bytes, nullptr, 0) == 0) {
        swap = usage.xsu_total;
        freeSwap = usage.xsu_avail;
    }
    vm_statistics64_data_t stats{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    const auto host = mach_host_self();
    vm_size_t page = 0;
    if (host_page_size(host, &page) == KERN_SUCCESS &&
        host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count) == KERN_SUCCESS)
        free = qulonglong(stats.free_count + stats.inactive_count) * page;
    mach_port_deallocate(mach_task_self(), host);
    virt = total + swap;
    freeVirt = free + freeSwap;
#endif
    return {{"RAM", total}, {"RAM_free", free}, {"PageFile", swap}, {"PageFile_free", freeSwap},
            {"Virtual", virt}, {"Virtual_free", freeVirt}};
}

inline QVariantMap cpu() {
    QString name = QSysInfo::currentCpuArchitecture(), vendor;
    int hz = 0, l1d = 0, l1i = 0, l2 = 0;
#ifdef Q_OS_WIN
    QSettings key(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"),
                  QSettings::NativeFormat);
    name = key.value(QStringLiteral("ProcessorNameString"), name).toString().trimmed();
    vendor = key.value(QStringLiteral("VendorIdentifier")).toString();
    hz = key.value(QStringLiteral("~MHz")).toInt();
    DWORD size = 0;
    GetLogicalProcessorInformation(nullptr, &size);
    if (size) {
        QList<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> entries(size / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
        if (GetLogicalProcessorInformation(entries.data(), &size)) {
            for (const auto &entry : entries) {
                if (entry.Relationship != RelationCache) continue;
                const int kb = int(entry.Cache.Size / 1024);
                if (entry.Cache.Level == 2) l2 = qMax(l2, kb);
                if (entry.Cache.Level == 1 && entry.Cache.Type == CacheData) l1d = qMax(l1d, kb);
                if (entry.Cache.Level == 1 && entry.Cache.Type == CacheInstruction) l1i = qMax(l1i, kb);
            }
        }
    }
#elif defined(Q_OS_LINUX)
    const auto info = readFile(QStringLiteral("/proc/cpuinfo")).split('\n');
    for (const auto &line : info) {
        const auto key = line.left(line.indexOf(':')).trimmed();
        const auto value = line.mid(line.indexOf(':') + 1).trimmed();
        if (key == "model name" || key == "Hardware") name = QString::fromUtf8(value);
        else if (key == "vendor_id") vendor = QString::fromUtf8(value);
        else if (key == "cpu MHz") hz = int(value.toDouble());
        if (line.isEmpty() && hz > 0) break;
    }
    const QDir cache(QStringLiteral("/sys/devices/system/cpu/cpu0/cache"));
    for (const auto &entry : cache.entryList({QStringLiteral("index*")}, QDir::Dirs)) {
        const auto path = cache.filePath(entry) + u'/';
        const auto level = readFile(path + QStringLiteral("level")).trimmed();
        const auto type = readFile(path + QStringLiteral("type")).trimmed();
        auto value = readFile(path + QStringLiteral("size")).trimmed();
        const bool mb = value.endsWith('M');
        if (value.endsWith('K') || mb) value.chop(1);
        const int kb = value.toInt() * (mb ? 1024 : 1);
        if (level == "2") l2 = qMax(l2, kb);
        if (level == "1" && type == "Data") l1d = kb;
        if (level == "1" && type == "Instruction") l1i = kb;
    }
#elif defined(Q_OS_MACOS)
    const auto readSysctl = [](const char *id) {
        size_t size = 0;
        if (sysctlbyname(id, nullptr, &size, nullptr, 0) != 0 || !size) return QByteArray();
        QByteArray result(size, '\0');
        return sysctlbyname(id, result.data(), &size, nullptr, 0) == 0 ? result : QByteArray();
    };
    const auto brand = readSysctl("machdep.cpu.brand_string");
    if (!brand.isEmpty()) name = QString::fromUtf8(brand.constData());
    vendor = QString::fromUtf8(readSysctl("machdep.cpu.vendor").constData());
    const auto counter = [](const char *id) {
        quint64 value = 0;
        size_t size = sizeof(value);
        return sysctlbyname(id, &value, &size, nullptr, 0) == 0 ? value : 0;
    };
    hz = int(counter("hw.cpufrequency") / 1000000);
    l1d = int(counter("hw.l1dcachesize") / 1024);
    l1i = int(counter("hw.l1icachesize") / 1024);
    l2 = int(counter("hw.l2cachesize") / 1024);
#endif
    return {{"name", name}, {"vendor", vendor}, {"frequency", hz}, {"l1d", l1d}, {"l1i", l1i}, {"l2", l2}};
}

inline QString userName() {
    return qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER", QDir::home().dirName()));
}

inline QString cpuFormat(QString mask) {
    const auto info = cpu();
    return mask.replace(QStringLiteral("%t"), QString::number(sizeof(void *) * 8))
               .replace(QStringLiteral("%n"), info.value("name").toString());
}

inline QString osFormat(QString mask) {
    if (QSysInfo::productType() != QStringLiteral("windows")) return QSysInfo::prettyProductName();
    const auto version = QOperatingSystemVersion::current();
    return mask.replace(QStringLiteral("%n"), version.name())
        .replace(QStringLiteral("%o"), QString())
        .replace(QStringLiteral("%p"), QStringLiteral("2"))
        .replace(QStringLiteral("%M"), QString::number(version.majorVersion()))
        .replace(QStringLiteral("%m"), QString::number(version.minorVersion()))
        .replace(QStringLiteral("%b"), QString::number(version.microVersion()))
        .replace(QStringLiteral("%x"), QString::number(sizeof(void *) * 8));
}

inline QPair<quint64, quint64> cpuTicks(int core) {
#ifdef Q_OS_WIN
    if (core > 0) {
        using Query = NTSTATUS (NTAPI *)(SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);
        static const auto query = reinterpret_cast<Query>(QLibrary::resolve(QStringLiteral("ntdll"), "NtQuerySystemInformation"));
        QVector<SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION> usage(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
        ULONG length = 0;
        if (!query || usage.isEmpty() || query(SystemProcessorPerformanceInformation, usage.data(),
                ULONG(usage.size() * sizeof(usage.front())), &length) < 0 ||
            ULONG(core) > length / sizeof(usage.front()))
            return {};
        const auto &cpu = usage.at(core - 1);
        return {quint64(cpu.KernelTime.QuadPart) + quint64(cpu.UserTime.QuadPart), quint64(cpu.IdleTime.QuadPart)};
    }
    FILETIME idle{}, kernel{}, user{};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        const auto ticks = [](const FILETIME &value) { return (quint64(value.dwHighDateTime) << 32) | value.dwLowDateTime; };
        return {ticks(kernel) + ticks(user), ticks(idle)};
    }
#elif defined(Q_OS_LINUX)
    const auto name = core > 0 ? "cpu" + QByteArray::number(core - 1) : QByteArray("cpu");
    for (const auto &line : readFile(QStringLiteral("/proc/stat")).split('\n')) {
        if (!line.startsWith(name + ' ')) continue;
        const auto parts = line.simplified().split(' ');
        quint64 total = 0;
        for (qsizetype i = 1; i < qMin(qsizetype(9), parts.size()); ++i) total += parts.at(i).toULongLong();
        return {total, parts.value(4).toULongLong() + parts.value(5).toULongLong()};
    }
#elif defined(Q_OS_MACOS)
    if (core > 0) {
        natural_t cores = 0;
        processor_info_array_t data = nullptr;
        mach_msg_type_number_t count = 0;
        const auto host = mach_host_self();
        const auto result = host_processor_info(host, PROCESSOR_CPU_LOAD_INFO, &cores, &data, &count);
        mach_port_deallocate(mach_task_self(), host);
        if (result != KERN_SUCCESS) return {};
        QPair<quint64, quint64> ticks;
        if (natural_t(core) <= cores) {
            const auto stats = reinterpret_cast<processor_cpu_load_info_t>(data)[core - 1];
            for (const auto cpuTicks : stats.cpu_ticks) ticks.first += cpuTicks;
            ticks.second = stats.cpu_ticks[CPU_STATE_IDLE];
        }
        vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(data), count * sizeof(*data));
        return ticks;
    }
    host_cpu_load_info_data_t info{};
    mach_msg_type_number_t size = HOST_CPU_LOAD_INFO_COUNT;
    const auto host = mach_host_self();
    const auto result = host_statistics(host, HOST_CPU_LOAD_INFO, reinterpret_cast<host_info_t>(&info), &size);
    mach_port_deallocate(mach_task_self(), host);
    if (result == KERN_SUCCESS) {
        quint64 total = 0;
        for (const auto ticks : info.cpu_ticks) total += ticks;
        return {total, info.cpu_ticks[CPU_STATE_IDLE]};
    }
#endif
    return {};
}

struct CpuUsage : QObject {
    using QObject::QObject;
    int core = 0;
    QPair<quint64, quint64> previous{};
    int collect() {
        const auto now = cpuTicks(core);
        const auto before = std::exchange(previous, now);
        if (!before.first || now.first <= before.first || now.second < before.second) return 0;
        return qBound(0, qRound(100.0 - 100.0 * (now.second - before.second) / (now.first - before.first)), 100);
    }
};

inline QString volumePath(QString path) {
#ifdef Q_OS_WIN
    if (path.size() == 1 && path.at(0).isLetter()) path += QStringLiteral(":/");
    if (path.size() == 2 && path.endsWith(u':')) path += u'/';
#endif
    return path.isEmpty() ? QDir::rootPath() : path;
}

inline double dateTime() {
    const auto now = QDateTime::currentDateTime();
    return QDate(1899, 12, 30).daysTo(now.date()) + now.time().msecsSinceStartOfDay() / 86400000.0;
}

inline QString formatTime(const QString &pattern) {
    const auto now = QDateTime::currentDateTime();
    const QString codes = QStringLiteral("YMWDhms");
    const int values[]{now.date().year(), now.date().month(), now.date().dayOfWeek() % 7, now.date().day(),
                       now.time().hour(), now.time().minute(), now.time().second()};
    QString result;
    for (const auto ch : pattern) {
        const auto index = codes.indexOf(ch);
        if (index < 0) result += ch;
        else result += QStringLiteral("%1").arg(values[index], 2, 10, u'0');
    }
    return result;
}

inline bool setTime(bool date, int a, int b, int c) {
    auto now = QDateTime::currentDateTime();
    if (date) {
        const QDate value(a, b, c);
        if (!value.isValid()) return false;
        now.setDate(value);
    } else {
        const QTime value(a, b, c, now.time().msec());
        if (!value.isValid()) return false;
        now.setTime(value);
    }
    if (!now.isValid()) return false;
#ifdef Q_OS_WIN
    SYSTEMTIME time{WORD(now.date().year()), WORD(now.date().month()), WORD(now.date().dayOfWeek() % 7),
                    WORD(now.date().day()), WORD(now.time().hour()), WORD(now.time().minute()),
                    WORD(now.time().second()), WORD(now.time().msec())};
    return SetLocalTime(&time);
#elif defined(Q_OS_UNIX)
    const timespec time{time_t(now.toSecsSinceEpoch()), long(now.time().msec()) * 1000000};
    return clock_settime(CLOCK_REALTIME, &time) == 0;
#else
    return false;
#endif
}

inline qint64 dateDiff(double first, double second) {
    const double seconds = std::abs(first - second) * 86400.0;
    return std::isfinite(seconds) && seconds < double(std::numeric_limits<qint64>::max()) ? qRound64(seconds) : 0;
}

inline QList<QVariantList> monthDays(int year, int month, QString holidays, bool padding) {
    const auto current = QDate::currentDate();
    if (year == 0) year = current.year();
    if (month == 0) month = current.month();
    const QDate first(year, month, 1);
    if (!first.isValid()) return {};
    QSet<int> marked;
    static const QRegularExpression date(QStringLiteral(R"((\d{1,2})[./-](\d{1,2}))"));
    auto entries = date.globalMatch(holidays);
    while (entries.hasNext()) {
        const auto entry = entries.next();
        marked.insert(entry.captured(2).toInt() * 32 + entry.captured(1).toInt());
    }
    const int lead = padding ? first.dayOfWeek() - 1 : 0;
    const int length = padding ? 42 : first.daysInMonth();
    QList<QVariantList> days;
    for (int i = 0; i < length; ++i) {
        const auto day = first.addDays(i - lead);
        int flags = 0;
        if (day.month() == month)
            flags = (day.dayOfWeek() >= 6 ? 2 : 1) | (marked.contains(month * 32 + day.day()) ? 4 : 0);
        days.append(QVariantList{day.day(), day.dayOfWeek(), flags});
    }
    return days;
}

}
