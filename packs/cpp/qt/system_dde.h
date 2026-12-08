#pragma once

#include "legacy_text.h"
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <functional>
#include <string>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#include <ddeml.h>
#endif

namespace HiasmSystem {

#ifdef Q_OS_WIN
class DdeText {
public:
    DdeText(DWORD instance, const QString &text) : instance_(instance) {
        if (!text.isEmpty()) handle = DdeCreateStringHandleW(instance, reinterpret_cast<LPCWSTR>(text.utf16()), CP_WINUNICODE);
    }
    ~DdeText() { if (handle) DdeFreeStringHandle(instance_, handle); }
    DdeText(const DdeText &) = delete;
    HSZ handle = nullptr;
private:
    DWORD instance_;
};

inline QString ddeString(DWORD instance, HSZ name) {
    if (!name) return {};
    const auto count = DdeQueryStringW(instance, name, nullptr, 0, CP_WINUNICODE);
    std::wstring value(size_t(count) + 1, L'\0');
    DdeQueryStringW(instance, name, value.data(), DWORD(value.size()), CP_WINUNICODE);
    return QString::fromWCharArray(value.data(), count);
}

inline QString ddePayload(HDDEDATA handle, UINT format) {
    DWORD count = 0;
    const auto data = DdeAccessData(handle, &count);
    if (!data) return {};
    QString result;
    if (format == CF_UNICODETEXT) {
        result = QString::fromUtf16(reinterpret_cast<const char16_t *>(data), qsizetype(count / 2));
        if (result.endsWith(u'\0')) result.chop(1);
    } else {
        QByteArray bytes(reinterpret_cast<const char *>(data), qsizetype(count));
        if (bytes.endsWith('\0')) bytes.chop(1);
        result = HiasmText::decode(bytes);
    }
    DdeUnaccessData(handle);
    return result;
}

inline QByteArray ddeBytes(const QString &text, UINT format) {
    if (format == CF_UNICODETEXT)
        return QByteArray(reinterpret_cast<const char *>(text.utf16()), (text.size() + 1) * 2);
    return HiasmText::encodeDelphi(text) + '\0';
}

inline HDDEDATA ddeFlag(quintptr value) { return reinterpret_cast<HDDEDATA>(value); }

template<PFNCALLBACK Callback> DWORD ddeInstance(DWORD flags) {
    // Keep the DDEML dispatcher for the Qt GUI thread's lifetime. DDEML can
    // wait on another local instance during deinitialization after app.exec().
    // Individual elements still disconnect and unregister their own endpoints.
    static thread_local DWORD instance = 0;
    if (!instance && DdeInitializeW(&instance, Callback, flags, 0) != DMLERR_NO_ERROR) instance = 0;
    return instance;
}
#endif

class DdeServer final : public QObject {
public:
    using QObject::QObject;
    ~DdeServer() override { stop(); }
    QString service, topic, item, response;
    QStringList topics;
    bool rejected = false;
    std::function<void(const QString &)> get, put, connecting, execute;

    bool start() {
        stop();
#ifdef Q_OS_WIN
        if (service.isEmpty()) return false;
        for (const auto *server : services_)
            if (server->service.compare(service, Qt::CaseInsensitive) == 0) return false;
        instance_ = ddeInstance<callback>(APPCMD_FILTERINITS);
        if (!instance_) return false;
        const DdeText name(instance_, service);
        if (!name.handle || !DdeNameService(instance_, name.handle, nullptr, DNS_REGISTER)) {
            instance_ = 0;
            return false;
        }
        services_.append(this);
        return true;
#else
        return false;
#endif
    }

    void stop();

    void changed(const QString &topicName, const QString &itemName) {
#ifdef Q_OS_WIN
        if (!instance_) return;
        const DdeText topicHandle(instance_, topicName), itemHandle(instance_, itemName);
        DdePostAdvise(instance_, topicHandle.handle, itemHandle.handle);
#else
        Q_UNUSED(topicName); Q_UNUSED(itemName);
#endif
    }

private:
#ifdef Q_OS_WIN
    static DdeServer *endpoint(HSZ service) {
        for (auto *server : services_)
            if (server->service.compare(ddeString(server->instance_, service), Qt::CaseInsensitive) == 0) return server;
        return nullptr;
    }
    static HDDEDATA CALLBACK callback(UINT type, UINT format, HCONV conversation, HSZ topicHandle,
                                      HSZ itemHandle, HDDEDATA data, ULONG_PTR, ULONG_PTR) {
        if (type == XTYP_DISCONNECT) { links_.remove(conversation); return nullptr; }
        if (type == XTYP_CONNECT || type == XTYP_CONNECT_CONFIRM) {
            auto *server = endpoint(itemHandle);
            if (!server) return nullptr;
            server->topic = ddeString(server->instance_, topicHandle);
            if (type == XTYP_CONNECT_CONFIRM) { links_.insert(conversation, server); return nullptr; }
            if (!server->topics.isEmpty() && !server->topics.contains(server->topic, Qt::CaseInsensitive))
                return nullptr;
            server->rejected = false;
            if (server->connecting) server->connecting(server->topic);
            return ddeFlag(!server->rejected);
        }
        auto *server = links_.value(conversation);
        if (!server) return nullptr;
        server->topic = ddeString(server->instance_, topicHandle);
        server->item = ddeString(server->instance_, itemHandle);
        server->rejected = false;
        if (type == XTYP_EXECUTE) {
            if (server->execute) server->execute(ddePayload(data, format));
            return ddeFlag(server->execute && !server->rejected ? DDE_FACK : DDE_FNOTPROCESSED);
        }
        if (format != CF_TEXT && format != CF_UNICODETEXT) return nullptr;
        if (type == XTYP_ADVSTART) return ddeFlag(1);
        if (type == XTYP_REQUEST || type == XTYP_ADVREQ) {
            server->response.clear();
            if (!server->get) return nullptr;
            server->get(server->item);
            if (server->rejected || !server->instance_) return nullptr;
            const auto payload = ddeBytes(server->response, format);
            return DdeCreateDataHandle(server->instance_, reinterpret_cast<LPBYTE>(const_cast<char *>(payload.constData())),
                                       DWORD(payload.size()), 0, itemHandle, format, 0);
        }
        if (type == XTYP_POKE && server->put) {
            server->put(ddePayload(data, format));
            return ddeFlag(server->rejected ? DDE_FNOTPROCESSED : DDE_FACK);
        }
        return nullptr;
    }
    DWORD instance_ = 0;
    static inline QList<DdeServer *> services_;
    static inline QHash<HCONV, DdeServer *> links_;
#endif
};

class DdeClient final : public QObject {
public:
    using QObject::QObject;
    ~DdeClient() override { close(); }
    QString service, topic, application, item;
    QStringList items;
    int timeout = 3000;
    bool autoUpdate = false;
    std::function<void(const QString &)> received;
    std::function<void()> disconnected;

    bool open() {
#ifdef Q_OS_WIN
        if (conversation_) return true;
        if (service.isEmpty() || topic.isEmpty()) return false;
        instance_ = ddeInstance<callback>(APPCMD_CLIENTONLY);
        if (!instance_) return false;
        const DdeText serviceName(instance_, service), topicName(instance_, topic);
        conversation_ = DdeConnect(instance_, serviceName.handle, topicName.handle, nullptr);
        if (!conversation_ && !application.isEmpty() && QProcess::startDetached(application, {})) {
            QElapsedTimer timer;
            timer.start();
            do {
                QThread::msleep(25);
                conversation_ = DdeConnect(instance_, serviceName.handle, topicName.handle, nullptr);
            } while (!conversation_ && timer.elapsed() < qMax(0, timeout));
        }
        if (!conversation_) return false;
        clients_.insert(conversation_, this);
        if (autoUpdate) for (const auto &name : items) transaction(name, QString(), XTYP_ADVSTART);
        return true;
#else
        return false;
#endif
    }

    void close() {
#ifdef Q_OS_WIN
        if (conversation_) {
            clients_.remove(conversation_);
            DdeDisconnect(std::exchange(conversation_, nullptr));
        }
        instance_ = 0;
#endif
    }
    bool request(const QString &name) {
#ifdef Q_OS_WIN
        item = name;
        return transaction(name, QString(), XTYP_REQUEST);
#else
        Q_UNUSED(name);
        return false;
#endif
    }
    bool put(const QString &name, const QString &value) {
#ifdef Q_OS_WIN
        return transaction(name, value, XTYP_POKE);
#else
        Q_UNUSED(name); Q_UNUSED(value);
        return false;
#endif
    }
    bool execute(const QString &value) {
#ifdef Q_OS_WIN
        return transaction(QString(), value, XTYP_EXECUTE);
#else
        Q_UNUSED(value);
        return false;
#endif
    }

private:
#ifdef Q_OS_WIN
    friend class DdeServer;

    void notifyDisconnected() {
        QTimer::singleShot(0, this, [this] { if (disconnected) disconnected(); });
    }

    void deliver(QString name, QString text) {
        QTimer::singleShot(0, this, [this, name = std::move(name), text = std::move(text)] {
            item = name;
            if (received) received(text);
        });
    }

    bool transaction(const QString &name, const QString &value, UINT kind) {
        if (!conversation_) return false;
        const DdeText itemName(instance_, name);
        QByteArray bytes;
        if (kind == XTYP_POKE || kind == XTYP_EXECUTE) bytes = ddeBytes(value, CF_TEXT);
        const auto data = DdeClientTransaction(reinterpret_cast<LPBYTE>(bytes.data()), DWORD(bytes.size()), conversation_,
                                               itemName.handle, kind == XTYP_EXECUTE ? 0 : CF_TEXT, kind,
                                               DWORD(qMax(0, timeout)), nullptr);
        if (!data) return false;
        if (kind == XTYP_REQUEST) {
            const auto text = ddePayload(data, CF_TEXT);
            DdeFreeDataHandle(data);
            deliver(name, text);
        }
        return true;
    }
    static HDDEDATA CALLBACK callback(UINT type, UINT format, HCONV conversation, HSZ,
                                      HSZ itemName, HDDEDATA data, ULONG_PTR, ULONG_PTR) {
        auto *client = clients_.value(conversation);
        if (!client) return nullptr;
        if (type == XTYP_DISCONNECT) {
            clients_.remove(conversation);
            client->conversation_ = nullptr;
            client->notifyDisconnected();
        }
        if (type == XTYP_ADVDATA) {
            client->deliver(ddeString(client->instance_, itemName), ddePayload(data, format));
            return ddeFlag(DDE_FACK);
        }
        return nullptr;
    }
    DWORD instance_ = 0;
    HCONV conversation_ = nullptr;
    static inline QHash<HCONV, DdeClient *> clients_;
#endif
};

inline void DdeServer::stop() {
#ifdef Q_OS_WIN
    if (!instance_) return;
    services_.removeAll(this);
    // Disconnect clients on this thread before DDEML waits for its own windows.
    const auto clients = DdeClient::clients_.values();
    for (auto *client : clients) {
        CONVINFO info{};
        info.cb = sizeof(info);
        if (client->thread() != thread() ||
            client->service.compare(service, Qt::CaseInsensitive) != 0 ||
            !DdeQueryConvInfo(client->conversation_, QID_SYNC, &info))
            continue;
        DWORD process = 0;
        GetWindowThreadProcessId(info.hwndPartner, &process);
        if (process != GetCurrentProcessId()) continue;
        client->close();
        client->notifyDisconnected();
    }
    const auto connections = links_.keys(this);
    for (auto connection : connections) {
        links_.remove(connection);
        DdeDisconnect(connection);
    }
    const DdeText name(instance_, service);
    if (name.handle) DdeNameService(instance_, name.handle, nullptr, DNS_UNREGISTER);
    instance_ = 0;
#endif
}

}
