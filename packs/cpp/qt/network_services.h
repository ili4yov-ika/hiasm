#pragma once

#include "network_ports.h"
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QLibrary>
#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QSysInfo>
#include <algorithm>
#include <utility>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QUuid>
#include <QtEndian>

#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <lm.h>
#include <ras.h>
#endif

namespace HiasmNet {

inline QString resolveAddress(const QString &name) {
    if (name.isEmpty()) return QStringLiteral("127.0.0.1");
    return hostAddress(name);
}

class Ping final : public QObject {
public:
    using QObject::QObject;
    qint64 time = -1;
    int count = 0;
    bool send(const QString &name, int size, int timeout) {
        time = -1;
        count = 0;
        const QHostAddress address(resolveAddress(name));
        if (address.isNull()) return false;
        size = qBound(0, size, 65500);
        timeout = qBound(1, timeout, 60000);
#ifdef Q_OS_WIN
        bool ipv4 = false;
        const auto ip = address.toIPv4Address(&ipv4);
        if (!ipv4) return false;
        const auto library = QStringLiteral("iphlpapi");
        static const auto open = reinterpret_cast<decltype(&IcmpCreateFile)>(QLibrary::resolve(library, "IcmpCreateFile"));
        static const auto close = reinterpret_cast<decltype(&IcmpCloseHandle)>(QLibrary::resolve(library, "IcmpCloseHandle"));
        static const auto ping = reinterpret_cast<decltype(&IcmpSendEcho)>(QLibrary::resolve(library, "IcmpSendEcho"));
        if (!open || !close || !ping) return false;
        const auto handle = open();
        if (handle == INVALID_HANDLE_VALUE) return false;
        QByteArray payload(size, '\0'), reply(sizeof(ICMP_ECHO_REPLY) + size + 8, '\0');
        const auto received = ping(handle, qToBigEndian(ip), payload.data(), WORD(size), nullptr,
                                   reply.data(), DWORD(reply.size()), DWORD(timeout));
        close(handle);
        const auto *response = reinterpret_cast<const ICMP_ECHO_REPLY *>(reply.constData());
        if (!received || response->Status != IP_SUCCESS) return false;
        time = response->RoundTripTime;
        count = response->DataSize;
#else
        QProcess process;
        QElapsedTimer clock;
        clock.start();
#ifdef Q_OS_MACOS
        const auto utility = address.protocol() == QAbstractSocket::IPv6Protocol ? "ping6" : "ping";
        const auto wait = timeout;
#else
        const auto utility = "ping";
        const auto wait = (timeout + 999) / 1000;
#endif
        process.start(utility, {"-n", "-c", "1", "-W", QString::number(wait), "-s", QString::number(size), address.toString()});
        if (!process.waitForFinished(timeout + 1200) || process.exitCode()) return false;
        static const QRegularExpression duration(QStringLiteral("time[=<]([0-9.]+)"));
        const auto measured = duration.match(QString::fromLatin1(process.readAllStandardOutput()));
        time = measured.hasMatch() ? qRound64(measured.captured(1).toDouble()) : clock.elapsed();
        count = size;
#endif
        return true;
    }
};

inline QVariantList dateOnHost(QString host) {
    QDateTime now;
    if (host.isEmpty() || host == "localhost" || host == "." || host == "127.0.0.1" || host == "::1") {
        now = QDateTime::currentDateTime();
    } else {
#ifdef Q_OS_WIN
        using GetTime = NET_API_STATUS (NET_API_FUNCTION *)(LPCWSTR, LPBYTE *);
        static const auto api = reinterpret_cast<GetTime>(QLibrary::resolve(QStringLiteral("netapi32"), "NetRemoteTOD"));
        static const auto release = reinterpret_cast<decltype(&NetApiBufferFree)>(QLibrary::resolve(QStringLiteral("netapi32"), "NetApiBufferFree"));
        if (!api || !release) return {};
        if (!host.startsWith(QStringLiteral("\\\\"))) host.prepend(QStringLiteral("\\\\"));
        LPBYTE info = nullptr;
        if (api(reinterpret_cast<LPCWSTR>(host.utf16()), &info) || !info) return {};
        const auto *time = reinterpret_cast<const TIME_OF_DAY_INFO *>(info);
        now = QDateTime(QDate(int(time->tod_year), int(time->tod_month), int(time->tod_day)),
                        QTime(int(time->tod_hours), int(time->tod_mins), int(time->tod_secs)));
        release(info);
#else
        // NTP is the portable alternative when the Windows time-of-day service is unavailable.
        const QHostAddress address(resolveAddress(host));
        if (address.isNull()) return {};
        QUdpSocket socket;
        QByteArray query(48, '\0');
        query[0] = char(0x23);
        const quint64 marker = QRandomGenerator::global()->generate64();
        qToBigEndian(marker, query.data() + 40);
        if (socket.writeDatagram(query, address, 123) != query.size() || !socket.waitForReadyRead(1300)) return {};
        const auto reply = socket.receiveDatagram();
        const auto bytes = reply.data();
        if (reply.senderAddress() != address || reply.senderPort() != 123 || bytes.size() < 48 ||
            (uchar(bytes[0]) & 7) != 4 || !bytes[1] || qFromBigEndian<quint64>(bytes.constData() + 24) != marker)
            return {};
        const auto unixSeconds = qint64(qFromBigEndian<quint32>(bytes.constData() + 40)) - 2208988800LL;
        now = QDateTime::fromSecsSinceEpoch(unixSeconds).toLocalTime();
#endif
    }
    if (!now.isValid()) return {};
    return {now.date().day(), now.date().month(), now.date().year(),
            now.time().hour(), now.time().minute(), now.time().second()};
}

inline QStringList localNetwork(const QString &domain) {
    QStringList names;
    if (domain.isEmpty() || domain == "localhost") names << QSysInfo::machineHostName();
#ifdef Q_OS_WIN
    using Enum = NET_API_STATUS (NET_API_FUNCTION *)(LPCWSTR,DWORD,LPBYTE *,DWORD,LPDWORD,LPDWORD,DWORD,LPCWSTR,LPDWORD);
    static const auto api = reinterpret_cast<Enum>(QLibrary::resolve(QStringLiteral("netapi32"), "NetServerEnum"));
    static const auto release = reinterpret_cast<decltype(&NetApiBufferFree)>(QLibrary::resolve(QStringLiteral("netapi32"), "NetApiBufferFree"));
    if (!api || !release) return names;
    LPBYTE data = nullptr;
    DWORD entries = 0, total = 0;
    const auto code = api(nullptr, 100, &data, 65536, &entries, &total, SV_TYPE_WORKSTATION | SV_TYPE_SERVER,
                          domain.isEmpty() ? nullptr : reinterpret_cast<LPCWSTR>(domain.utf16()), nullptr);
    if (!code || code == ERROR_MORE_DATA) {
        const auto *servers = reinterpret_cast<SERVER_INFO_100 *>(data);
        for (DWORD i = 0; servers && i < entries; ++i) names << QString::fromWCharArray(servers[i].sv100_name);
    }
    if (data) release(data);
#endif
    names.removeDuplicates();
    return names;
}

class InterfaceInfo final : public QObject {
public:
    using QObject::QObject;
    QString physical;
    qint64 speed = 0, mtu = 0;
    quint64 inBytes = 0, inErrors = 0, outBytes = 0, outErrors = 0;

    QVariantList read(int index) {
        physical.clear();
        speed = mtu = 0;
        inBytes = inErrors = outBytes = outErrors = 0;
        const auto all = QNetworkInterface::allInterfaces();
        if (index < 0 || index >= all.size()) return {};
        const auto iface = all.at(index);
        physical = iface.hardwareAddress();
        speed = interfaceSpeed(iface);
        mtu = iface.maximumTransmissionUnit();
#ifdef Q_OS_WIN
        using Info = DWORD (WINAPI *)(PMIB_IF_ROW2);
        static const auto api = reinterpret_cast<Info>(QLibrary::resolve(QStringLiteral("iphlpapi"), "GetIfEntry2"));
        MIB_IF_ROW2 row{};
        row.InterfaceIndex = NET_IFINDEX(iface.index());
        if (api && !api(&row)) {
            speed = row.ReceiveLinkSpeed;
            inBytes = row.InOctets;
            inErrors = row.InErrors;
            outBytes = row.OutOctets;
            outErrors = row.OutErrors;
        }
#elif defined(Q_OS_LINUX)
        const auto counter = [&iface](const QString &field) {
            QFile file(QStringLiteral("/sys/class/net/") + iface.name() + QStringLiteral("/statistics/") + field);
            return file.open(QIODevice::ReadOnly) ? file.readLine().trimmed().toULongLong() : quint64(0);
        };
        inBytes = counter("rx_bytes");
        inErrors = counter("rx_errors");
        outBytes = counter("tx_bytes");
        outErrors = counter("tx_errors");
#endif
        return {physical, speed, mtu, inBytes, inErrors, outBytes, outErrors};
    }
};

inline QList<QVariantList> localSockets(bool tcp) {
    QList<QVariantList> rows;
#ifdef Q_OS_WIN
    using Query = DWORD (WINAPI *)(PVOID, PDWORD, BOOL);
    const auto library = QStringLiteral("iphlpapi");
    const auto query = reinterpret_cast<Query>(QLibrary::resolve(library, tcp ? "GetTcpTable" : "GetUdpTable"));
    if (!query) return rows;
    DWORD size = 0;
    query(nullptr, &size, FALSE);
    if (!size) return rows;
    QByteArray data(size, '\0');
    if (query(data.data(), &size, FALSE)) return rows;
    if (tcp) {
        const auto *table = reinterpret_cast<const MIB_TCPTABLE *>(data.constData());
        const QStringList states{"", "CLOSED", "LISTEN", "SYN-SENT", "SYN-RECEIVED", "ESTABLISHED",
            "FIN-WAIT-1", "FIN-WAIT-2", "CLOSE-WAIT", "CLOSING", "LAST-ACK", "TIME-WAIT", "DELETE-TCB"};
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            const auto &row = table->table[i];
            rows.append({QHostAddress(qFromBigEndian(row.dwLocalAddr)).toString(), int(qFromBigEndian(quint16(row.dwLocalPort))),
                QHostAddress(qFromBigEndian(row.dwRemoteAddr)).toString(), int(qFromBigEndian(quint16(row.dwRemotePort))),
                states.value(row.dwState)});
        }
    } else {
        const auto *table = reinterpret_cast<const MIB_UDPTABLE *>(data.constData());
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            const auto &row = table->table[i];
            rows.append({QHostAddress(qFromBigEndian(row.dwLocalAddr)).toString(), int(qFromBigEndian(quint16(row.dwLocalPort)))});
        }
    }
#elif defined(Q_OS_LINUX)
    QFile table(tcp ? QStringLiteral("/proc/net/tcp") : QStringLiteral("/proc/net/udp"));
    if (!table.open(QIODevice::ReadOnly)) return rows;
    table.readLine();
    const QStringList states{"", "ESTABLISHED", "SYN-SENT", "SYN-RECEIVED", "FIN-WAIT-1", "FIN-WAIT-2",
        "TIME-WAIT", "CLOSED", "CLOSE-WAIT", "LAST-ACK", "LISTEN", "CLOSING"};
    for (QByteArray line; !(line = table.readLine()).isEmpty();) {
        const auto fields = line.simplified().split(' ');
        if (fields.size() < 4) continue;
        const auto local = fields.at(1).split(':'), remote = fields.at(2).split(':');
        if (local.size() != 2 || remote.size() != 2) continue;
        QVariantList row{QHostAddress(qFromBigEndian(local.first().toUInt(nullptr, 16))).toString(), local.last().toInt(nullptr, 16)};
        if (tcp) row += {QHostAddress(qFromBigEndian(remote.first().toUInt(nullptr, 16))).toString(),
                         remote.last().toInt(nullptr, 16), states.value(fields.at(3).toInt(nullptr, 16))};
        rows.append(row);
    }
#else
    Q_UNUSED(tcp);
#endif
    return rows;
}

inline bool reachablePort(const QString &host, const QString &port) {
    bool valid = false;
    const auto number = port.toUInt(&valid);
    if (host.isEmpty() || !valid || number == 0 || number > 65535) return false;
    QTcpSocket socket;
    socket.connectToHost(host, quint16(number));
    return socket.waitForConnected(1000);
}

class Modem final : public QObject {
public:
    using QObject::QObject;
    ~Modem() override { close(); }
    QStringList profiles() const {
        QStringList result;
#ifdef Q_OS_WIN
        static const auto query = reinterpret_cast<decltype(&RasEnumEntriesW)>(QLibrary::resolve(QStringLiteral("rasapi32"), "RasEnumEntriesW"));
        if (!query) return result;
        DWORD size = sizeof(RASENTRYNAMEW), count = 0;
        RASENTRYNAMEW one{};
        one.dwSize = sizeof(one);
        const auto error = query(nullptr, nullptr, &one, &size, &count);
        if (error == ERROR_SUCCESS && count == 1) return {QString::fromWCharArray(one.szEntryName)};
        if (error != 603 || size < sizeof(one)) return result;
        QVector<RASENTRYNAMEW> rows(size / sizeof(one) + 1);
        rows.first().dwSize = sizeof(one);
        if (!query(nullptr, nullptr, rows.data(), &size, &count))
            for (DWORD i = 0; i < count; ++i) result.append(QString::fromWCharArray(rows.at(i).szEntryName));
#endif
        return result;
    }

    int dial(const QString &profile, const QString &user, const QString &password, const QString &number) {
#ifdef Q_OS_WIN
        close();
        static const auto dial = reinterpret_cast<decltype(&RasDialW)>(QLibrary::resolve(QStringLiteral("rasapi32"), "RasDialW"));
        if (!dial || profile.isEmpty()) return ERROR_INVALID_PARAMETER;
        RASDIALPARAMSW info{};
        info.dwSize = sizeof(info);
        const auto assign = [](auto &target, const QString &value) {
            const auto size = qMin(qsizetype(std::size(target) - 1), value.size());
            std::copy_n(value.utf16(), size, target);
            return size == value.size();
        };
        if (!assign(info.szEntryName, profile) || !assign(info.szUserName, user) ||
            !assign(info.szPassword, password) || !assign(info.szPhoneNumber, number)) return ERROR_INVALID_PARAMETER;
        return int(dial(nullptr, nullptr, &info, 0, nullptr, &connection_));
#else
        Q_UNUSED(profile); Q_UNUSED(user); Q_UNUSED(password); Q_UNUSED(number);
        return -1;
#endif
    }

    int close() {
#ifdef Q_OS_WIN
        static const auto hang = reinterpret_cast<decltype(&RasHangUpW)>(QLibrary::resolve(QStringLiteral("rasapi32"), "RasHangUpW"));
        if (hang && connection_) return int(hang(std::exchange(connection_, nullptr)));
#endif
        return 0;
    }

private:
#ifdef Q_OS_WIN
    HRASCONN connection_ = nullptr;
#endif
};

inline QByteArray multipartRequest(const QString &path, const QString &host, const QString &field,
                                  const QString &filename, const QString &agent, const QString &cookies,
                                  const QString &variables, const QString &values) {
    QFile source(filename);
    if (!source.open(QIODevice::ReadOnly) || source.size() > 64 * 1024 * 1024) return {};
    const auto clean = [](QString s) { return s.remove(u'\r').remove(u'\n').remove(u'"').toUtf8(); };
    const auto boundary = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    const auto item = [&](const QString &name) { return "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + clean(name) + '"'; };
    QByteArray body;
    const auto fields = variables.split(u'\n', Qt::SkipEmptyParts), contents = values.split(u'\n');
    for (qsizetype i = 0; i < fields.size(); ++i)
        body += item(fields.at(i)) + "\r\n\r\n" + contents.value(i).toUtf8() + "\r\n";
    body += item(field.isEmpty() ? QStringLiteral("file") : field) + "; filename=\"" +
            clean(QFileInfo(filename).fileName()) + "\"\r\nContent-Type: application/octet-stream\r\n\r\n" +
            source.readAll() + "\r\n--" + boundary + "--\r\n";
    const auto target = QUrl(path.isEmpty() ? QStringLiteral("/") : path).toEncoded();
    QByteArray request = "POST " + target + " HTTP/1.1\r\nHost: " + clean(host) + "\r\nUser-Agent: " + clean(agent) + "\r\n";
    if (!cookies.isEmpty()) request += "Cookie: " + clean(cookies) + "\r\n";
    return request + "Content-Type: multipart/form-data; boundary=" + boundary + "\r\nContent-Length: " +
           QByteArray::number(body.size()) + "\r\n\r\n" + body;
}

}
