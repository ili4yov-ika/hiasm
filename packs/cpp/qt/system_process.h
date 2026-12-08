#pragma once

#include "system_info.h"
#include <QDeadlineTimer>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QScopeGuard>
#include <QTimer>
#include <QUrl>
#include <cerrno>
#include <functional>

#ifdef Q_OS_WIN
#include <shellapi.h>
#include <tlhelp32.h>
#include <psapi.h>
#elif defined(Q_OS_LINUX)
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <sys/resource.h>
#elif defined(Q_OS_MACOS)
#include <libproc.h>
#include <pwd.h>
#include <signal.h>
#include <sys/resource.h>
#endif

namespace HiasmSystem {

class Exec final : public QObject {
public:
    explicit Exec(QObject *parent) : QObject(parent) {
        connect(&process, &QProcess::readyReadStandardOutput, this, [this] {
            const auto data = process.readAllStandardOutput();
            if (result) result(QString::fromLocal8Bit(data));
        });
        connect(&process, &QProcess::readyReadStandardError, this, [this] {
            const auto data = process.readAllStandardError();
            if (error) error(QString::fromLocal8Bit(data));
        });
        connect(&process, &QProcess::started, this, [this] {
            pid = process.processId();
        });
        connect(&process, &QProcess::finished, this, [this](int value, QProcess::ExitStatus status) {
            code = status == QProcess::NormalExit ? value : -1;
            if (finished) finished(code);
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError failure) {
            if (failure != QProcess::FailedToStart) return;
            code = -1;
            if (error) error(process.errorString());
            if (finished) finished(code);
        });
    }

    QProcess process;
    qint64 pid = 0;
    int code = -1;
    std::function<void(const QString &)> result, error;
    std::function<void(int)> finished;

    static void prepare(QProcess &target, const QString &file, const QString &parameters, const QString &dir, int mode) {
        target.setProgram(file);
        target.setWorkingDirectory(dir);
#ifdef Q_OS_WIN
        target.setNativeArguments(parameters);
        target.setCreateProcessArgumentsModifier([mode](QProcess::CreateProcessArguments *args) {
            args->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
            args->startupInfo->wShowWindow = WORD(qBound(0, mode, 11));
        });
#else
        Q_UNUSED(mode);
        target.setArguments(QProcess::splitCommand(parameters));
#endif
    }

    bool run(const QString &file, const QString &args, const QString &dir, int mode, bool wait) {
        pid = 0;
        code = -1;
        if (file.isEmpty()) return false;
        QProcess child;
        prepare(child, file, args, dir, mode);
        if (!wait) {
            const bool ok = child.startDetached(&pid);
            code = ok ? 0 : -1;
            return ok;
        }
        child.start();
        if (!child.waitForStarted()) return false;
        pid = child.processId();
        if (!child.waitForFinished(-1)) return false;
        code = child.exitStatus() == QProcess::NormalExit ? child.exitCode() : -1;
        return true;
    }

    bool open(const QString &file, const QString &args, const QString &dir, const QString &action, int mode, bool wait) {
        pid = 0;
        code = -1;
        if (file.isEmpty()) return false;
#ifdef Q_OS_WIN
        const auto text = [](const QString &value) { return value.isEmpty() ? nullptr
            : reinterpret_cast<LPCWSTR>(value.utf16()); };
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        info.lpVerb = text(action);
        info.lpFile = text(file);
        info.lpParameters = text(args);
        info.lpDirectory = text(dir);
        info.nShow = mode;
        if (!ShellExecuteExW(&info)) return false;
        code = 0;
        if (info.hProcess) {
            pid = GetProcessId(info.hProcess);
            if (wait) {
                WaitForSingleObject(info.hProcess, INFINITE);
                DWORD status = 0;
                if (GetExitCodeProcess(info.hProcess, &status)) code = int(status);
            }
            CloseHandle(info.hProcess);
        }
        return true;
#else
        Q_UNUSED(args); Q_UNUSED(dir); Q_UNUSED(mode); Q_UNUSED(wait);
        if (!action.isEmpty() && action != QStringLiteral("open")) return false;
        const auto url = QUrl(file);
        const bool ok = QDesktopServices::openUrl(url.scheme().isEmpty() ? QUrl::fromLocalFile(file) : url);
        if (ok) code = 0;
        return ok;
#endif
    }

    void console(const QString &file, const QString &args, const QString &dir, int mode, bool wait) {
        if (process.state() != QProcess::NotRunning) return;
        pid = 0;
        code = -1;
#ifdef Q_OS_WIN
        if (wait) mode = SW_HIDE;
#endif
        prepare(process, file, args, dir, mode);
        process.start();
        if (wait && process.waitForStarted()) process.waitForFinished(-1);
    }
};

struct Process {
    qint64 pid = 0, parent = 0;
    int threads = 0;
    QString name;
};

inline QList<Process> processes() {
    QList<Process> results;
#ifdef Q_OS_WIN
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return results;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            results.append({entry.th32ProcessID, entry.th32ParentProcessID, int(entry.cntThreads),
                            QString::fromWCharArray(entry.szExeFile)});
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
#elif defined(Q_OS_LINUX)
    const QDir proc(QStringLiteral("/proc"));
    for (const auto &folder : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool number = false;
        const auto pid = folder.toLongLong(&number);
        if (!number || pid <= 0) continue;
        const auto status = readFile(proc.filePath(folder + QStringLiteral("/status")));
        if (status.isEmpty()) continue;
        Process entry{pid};
        for (const auto &line : status.split('\n')) {
            if (line.startsWith("Name:")) entry.name = QString::fromUtf8(line.mid(5).trimmed());
            else if (line.startsWith("PPid:")) entry.parent = line.mid(5).trimmed().toLongLong();
            else if (line.startsWith("Threads:")) entry.threads = line.mid(8).trimmed().toInt();
        }
        if (!entry.name.isEmpty()) results.append(std::move(entry));
    }
#elif defined(Q_OS_MACOS)
    const auto size = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
    if (size <= 0) return results;
    QList<pid_t> ids(size / sizeof(pid_t) + 32);
    const auto count = proc_listpids(PROC_ALL_PIDS, 0, ids.data(), int(ids.size() * sizeof(pid_t))) / sizeof(pid_t);
    for (size_t i = 0; i < count; ++i) {
        if (ids.at(i) <= 0) continue;
        proc_bsdinfo info{};
        if (proc_pidinfo(ids.at(i), PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info)) continue;
        results.append({ids.at(i), info.pbi_ppid, 0, QString::fromUtf8(info.pbi_name)});
    }
#endif
    return results;
}

inline QString processPath(qint64 pid) {
    if (pid <= 0) return {};
#ifdef Q_OS_WIN
    const auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!handle) return {};
    wchar_t path[32768];
    DWORD size = DWORD(std::size(path));
    const bool ok = QueryFullProcessImageNameW(handle, 0, path, &size);
    CloseHandle(handle);
    return ok ? QString::fromWCharArray(path, size) : QString();
#elif defined(Q_OS_LINUX)
    return QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget();
#elif defined(Q_OS_MACOS)
    char path[PROC_PIDPATHINFO_MAXSIZE]{};
    return proc_pidpath(int(pid), path, sizeof(path)) > 0 ? QString::fromUtf8(path) : QString();
#else
    return {};
#endif
}

inline bool stopProcess(qint64 pid, bool force, int timeout) {
    if (pid <= 0 || pid > std::numeric_limits<int>::max()) return false;
#ifdef Q_OS_WIN
    if (!force) {
        const auto close = [](HWND window, LPARAM data) -> BOOL {
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            if (process == DWORD(data)) PostMessageW(window, WM_CLOSE, 0, 0);
            return TRUE;
        };
        EnumWindows(close, LPARAM(pid));
    }
    const auto handle = OpenProcess(SYNCHRONIZE | (force ? PROCESS_TERMINATE : 0), FALSE, DWORD(pid));
    if (!handle) return false;
    const bool sent = !force || TerminateProcess(handle, 1);
    const bool stopped = sent && WaitForSingleObject(handle, timeout < 0 ? INFINITE : DWORD(timeout)) == WAIT_OBJECT_0;
    CloseHandle(handle);
    return stopped;
#elif defined(Q_OS_UNIX)
    if (kill(pid_t(pid), force ? SIGKILL : SIGTERM) != 0) return false;
    const auto deadline = timeout < 0 ? QDeadlineTimer(QDeadlineTimer::Forever) : QDeadlineTimer(timeout);
    do {
        if (kill(pid_t(pid), 0) != 0 && errno == ESRCH) return true;
        if (deadline.hasExpired()) break;
        QThread::msleep(10);
    } while (true);
    return false;
#else
    Q_UNUSED(force); Q_UNUSED(timeout);
    return false;
#endif
}

#ifdef Q_OS_WIN
template<class Work> auto processHandle(qint64 pid, DWORD flags, Work work) -> decltype(work(HANDLE{})) {
    const auto handle = pid > 0 && pid <= MAXDWORD ? OpenProcess(flags, FALSE, DWORD(pid)) : nullptr;
    if (!handle) return work(nullptr);
    const auto release = qScopeGuard([&] { CloseHandle(handle); });
    return work(handle);
}
#endif

inline int processPriority(qint64 pid, int set = -1) {
    if (pid <= 0 || pid > std::numeric_limits<int>::max()) return -1;
#ifdef Q_OS_WIN
    return processHandle(pid, set < 0 ? PROCESS_QUERY_LIMITED_INFORMATION : PROCESS_SET_INFORMATION,
        [set](HANDLE handle) {
            const QList<DWORD> values{NORMAL_PRIORITY_CLASS, IDLE_PRIORITY_CLASS, HIGH_PRIORITY_CLASS,
                REALTIME_PRIORITY_CLASS, BELOW_NORMAL_PRIORITY_CLASS, ABOVE_NORMAL_PRIORITY_CLASS};
            if (!handle) return -1;
            if (set >= 0) return set < values.size() && SetPriorityClass(handle, values.at(set)) ? set : -1;
            return int(values.indexOf(GetPriorityClass(handle)));
        });
#elif defined(Q_OS_UNIX)
    constexpr int niceValues[]{0, 19, -10, -20, 10, -5};
    if (set >= 0) return set < int(std::size(niceValues)) && setpriority(PRIO_PROCESS, pid, niceValues[set]) == 0 ? set : -1;
    errno = 0;
    const int nice = getpriority(PRIO_PROCESS, pid);
    if (errno) return -1;
    if (nice >= 15) return 1;
    if (nice > 0) return 4;
    if (nice >= -4) return 0;
    if (nice >= -9) return 5;
    return nice >= -19 ? 2 : 3;
#else
    Q_UNUSED(set);
    return -1;
#endif
}

inline quint64 processAffinity(qint64 pid, quint64 set = 0) {
    if (pid <= 0 || pid > std::numeric_limits<int>::max()) return 0;
#ifdef Q_OS_WIN
    return processHandle(pid, set ? PROCESS_SET_INFORMATION : PROCESS_QUERY_LIMITED_INFORMATION,
        [set](HANDLE handle) -> quint64 {
            if (!handle) return 0;
            if (set) return SetProcessAffinityMask(handle, DWORD_PTR(set)) ? set : 0;
            DWORD_PTR allowed = 0, system = 0;
            return GetProcessAffinityMask(handle, &allowed, &system) ? allowed : 0;
        });
#elif defined(Q_OS_LINUX)
    cpu_set_t cpus;
    CPU_ZERO(&cpus);
    if (set) {
        for (int i = 0; i < 64; ++i) if (set & (quint64(1) << i)) CPU_SET(i, &cpus);
        return sched_setaffinity(pid_t(pid), sizeof(cpus), &cpus) == 0 ? set : 0;
    }
    if (sched_getaffinity(pid_t(pid), sizeof(cpus), &cpus) != 0) return 0;
    quint64 mask = 0;
    for (int i = 0; i < 64; ++i) if (CPU_ISSET(i, &cpus)) mask |= quint64(1) << i;
    return mask;
#else
    Q_UNUSED(set);
    return 0;
#endif
}

inline int processBoost(qint64 pid, int value = -1) {
#ifdef Q_OS_WIN
    return processHandle(pid, value < 0 ? PROCESS_QUERY_LIMITED_INFORMATION : PROCESS_SET_INFORMATION,
        [value](HANDLE handle) {
            if (!handle) return -1;
            if (value >= 0) return SetProcessPriorityBoost(handle, !value) ? int(bool(value)) : -1;
            BOOL disabled = FALSE;
            return GetProcessPriorityBoost(handle, &disabled) ? int(!disabled) : -1;
        });
#else
    Q_UNUSED(pid);
    Q_UNUSED(value);
    return -1;
#endif
}

inline qint64 processMemory(qint64 pid) {
    if (pid <= 0 || pid > std::numeric_limits<int>::max()) return -1;
#ifdef Q_OS_WIN
    return processHandle(pid, PROCESS_QUERY_LIMITED_INFORMATION,
        [](HANDLE handle) -> qint64 {
            PROCESS_MEMORY_COUNTERS counters{};
            counters.cb = sizeof(counters);
            return handle && K32GetProcessMemoryInfo(handle, &counters, counters.cb) ? qint64(counters.WorkingSetSize) : -1;
        });
#elif defined(Q_OS_LINUX)
    for (const auto &line : readFile(QStringLiteral("/proc/%1/status").arg(pid)).split('\n'))
        if (line.startsWith("VmRSS:")) return line.mid(6).simplified().split(' ').value(0).toLongLong() * 1024;
    return -1;
#elif defined(Q_OS_MACOS)
    proc_taskinfo info{};
    return proc_pidinfo(int(pid), PROC_PIDTASKINFO, 0, &info, sizeof(info)) == sizeof(info) ? qint64(info.pti_resident_size) : -1;
#else
    return -1;
#endif
}

inline QString processAccount(qint64 pid) {
    if (pid <= 0 || pid > std::numeric_limits<int>::max()) return {};
#ifdef Q_OS_WIN
    return processHandle(pid, PROCESS_QUERY_LIMITED_INFORMATION, [](HANDLE handle) -> QString {
        HANDLE token = nullptr;
        if (!handle || !OpenProcessToken(handle, TOKEN_QUERY, &token)) return {};
        const auto close = qScopeGuard([&] { CloseHandle(token); });
        DWORD length = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &length);
        QByteArray storage(length, '\0');
        if (!length || !GetTokenInformation(token, TokenUser, storage.data(), length, &length)) return {};
        const auto sid = reinterpret_cast<const TOKEN_USER *>(storage.constData())->User.Sid;
        wchar_t name[256]{}, domain[256]{};
        DWORD nameSize = std::size(name), domainSize = std::size(domain);
        SID_NAME_USE use{};
        if (!LookupAccountSidW(nullptr, sid, name, &nameSize, domain, &domainSize, &use)) return {};
        return QString::fromWCharArray(name, nameSize);
    });
#elif defined(Q_OS_UNIX)
    uid_t uid = uid_t(-1);
#ifdef Q_OS_LINUX
    for (const auto &line : readFile(QStringLiteral("/proc/%1/status").arg(pid)).split('\n'))
        if (line.startsWith("Uid:")) { uid = line.mid(4).simplified().split(' ').value(0).toUInt(); break; }
#elif defined(Q_OS_MACOS)
    proc_bsdinfo info{};
    if (proc_pidinfo(int(pid), PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == sizeof(info)) uid = info.pbi_uid;
#endif
    if (uid == uid_t(-1)) return {};
    char buffer[16384];
    passwd account{}, *result = nullptr;
    if (getpwuid_r(uid, &account, buffer, sizeof(buffer), &result) == 0 && result) return QString::fromLocal8Bit(account.pw_name);
    return QString::number(uid);
#else
    return {};
#endif
}

inline QString processCommand(qint64 pid) {
    if (pid <= 0 || pid > std::numeric_limits<int>::max()) return {};
    if (pid == QCoreApplication::applicationPid()) return QCoreApplication::arguments().join(u' ');
#ifdef Q_OS_WIN
    return processHandle(pid, PROCESS_QUERY_LIMITED_INFORMATION, [](HANDLE handle) -> QString {
        using Query = NTSTATUS (NTAPI *)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
        static const auto query = reinterpret_cast<Query>(QLibrary::resolve(QStringLiteral("ntdll"), "NtQueryInformationProcess"));
        if (!handle || !query) return {};
        constexpr auto commandLine = static_cast<PROCESSINFOCLASS>(60);
        ULONG length = 0;
        query(handle, commandLine, nullptr, 0, &length);
        if (!length || length > 1024 * 1024) return {};
        QByteArray data(length, '\0');
        if (query(handle, commandLine, data.data(), length, nullptr) < 0) return {};
        const auto *command = reinterpret_cast<const UNICODE_STRING *>(data.constData());
        return QString::fromWCharArray(command->Buffer, command->Length / sizeof(wchar_t));
    });
#elif defined(Q_OS_LINUX)
    return QString::fromUtf8(readFile(QStringLiteral("/proc/%1/cmdline").arg(pid)).replace('\0', ' ')).trimmed();
#else
    return processPath(pid);
#endif
}

inline qint64 processCpuNs(qint64 pid) {
    if (pid <= 0 || pid > std::numeric_limits<int>::max()) return -1;
#ifdef Q_OS_WIN
    return processHandle(pid, PROCESS_QUERY_LIMITED_INFORMATION, [](HANDLE handle) -> qint64 {
        FILETIME created{}, exited{}, kernel{}, user{};
        const auto ticks = [](FILETIME time) { return (quint64(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
        return handle && GetProcessTimes(handle, &created, &exited, &kernel, &user)
            ? qint64(100 * (ticks(kernel) + ticks(user))) : -1;
    });
#elif defined(Q_OS_LINUX)
    const auto stat = readFile(QStringLiteral("/proc/%1/stat").arg(pid));
    const auto close = stat.lastIndexOf(')');
    if (close < 0) return -1;
    const auto fields = stat.mid(close + 2).split(' ');
    const auto hz = sysconf(_SC_CLK_TCK);
    return fields.size() > 12 && hz > 0 ? (fields[11].toLongLong() + fields[12].toLongLong()) * 1000000000 / hz : -1;
#elif defined(Q_OS_MACOS)
    proc_taskinfo info{};
    return proc_pidinfo(int(pid), PROC_PIDTASKINFO, 0, &info, sizeof(info)) == sizeof(info)
        ? qint64(info.pti_total_user + info.pti_total_system) : -1;
#else
    return -1;
#endif
}

struct ProcessList : QObject {
    explicit ProcessList(QObject *parent) : QObject(parent) {
        connect(&timer, &QTimer::timeout, this, [this] {
            const auto used = processCpuNs(samplePid);
            const auto elapsed = clock.nsecsElapsed();
            clock.restart();
            if (used < 0 || used < previous) { timer.stop(); return; }
            const auto percent = qBound(0, qRound(100.0 * (used - previous) / qMax(qint64(1), elapsed) / cpuCount()), 100);
            previous = used;
            if (sample) sample(percent);
        });
    }
    Process current{};
    QTimer timer;
    std::function<void(int)> sample;

    void startSampling(qint64 pid, int interval) {
        timer.stop();
        previous = processCpuNs(pid);
        if (previous < 0) return;
        samplePid = pid;
        clock.start();
        timer.start(qMax(1, interval));
    }
    bool find(const QString &name, qint64 pid) {
        current = {};
        for (const auto &entry : processes()) {
            if ((pid > 0 && entry.pid == pid) || (pid == 0 && !name.isEmpty() && entry.name.compare(name, Qt::CaseInsensitive) == 0)) {
                current = entry;
                return true;
            }
        }
        return false;
    }
private:
    QElapsedTimer clock;
    qint64 samplePid = 0, previous = -1;
};

}
