#pragma once

#include "legacy_text.h"
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>
#include <functional>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace HiasmSystem {

inline bool validSlot(const QString &name) { return !name.isEmpty() && !name.contains(u'\0'); }

class MailSlot final : public QObject {
public:
    explicit MailSlot(QObject *parent) : QObject(parent) {
#ifdef Q_OS_WIN
        timer_.setInterval(15);
        connect(&timer_, &QTimer::timeout, this, [this] {
            DWORD size = 0;
            while (handle_ != INVALID_HANDLE_VALUE && GetMailslotInfo(handle_, nullptr, &size, nullptr, nullptr) &&
                   size != MAILSLOT_NO_MESSAGE) {
                QByteArray message(size, '\0');
                DWORD actual = 0;
                if (!ReadFile(handle_, message.data(), size, &actual, nullptr)) break;
                if (received) received(HiasmText::decode(message.first(actual)));
            }
        });
#else
        server_.setSocketOptions(QLocalServer::UserAccessOption);
        connect(&server_, &QLocalServer::newConnection, this, [this] {
            while (auto *socket = server_.nextPendingConnection()) {
                connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
                    if (received) received(QString::fromUtf8(socket->readAll()));
                    socket->deleteLater();
                });
            }
        });
#endif
    }

    ~MailSlot() override { close(); }
    std::function<void(const QString &)> received;

    bool create(const QString &name, int timeout) {
        close();
        if (!validSlot(name)) return false;
#ifdef Q_OS_WIN
        const auto path = QStringLiteral("\\\\.\\mailslot\\") + name;
        handle_ = CreateMailslotW(reinterpret_cast<LPCWSTR>(path.utf16()), 0,
                                 timeout < 0 ? MAILSLOT_WAIT_FOREVER : DWORD(timeout), nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) return false;
        timer_.start();
        return true;
#else
        Q_UNUSED(timeout);
        return server_.listen(QStringLiteral("hiasm-mailslot-") + name);
#endif
    }
    void close() {
#ifdef Q_OS_WIN
        timer_.stop();
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
#else
        server_.close();
#endif
    }
private:
#ifdef Q_OS_WIN
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    QTimer timer_;
#else
    QLocalServer server_;
#endif
};

inline bool mail(const QString &computer, const QString &name, const QString &text) {
    if (!validSlot(name)) return false;
#ifdef Q_OS_WIN
    const auto path = QStringLiteral("\\\\") + (computer.isEmpty() ? QStringLiteral(".") : computer) +
        QStringLiteral("\\mailslot\\") + name;
    const auto remote = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_WRITE, FILE_SHARE_READ,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (remote == INVALID_HANDLE_VALUE) return false;
    const auto bytes = HiasmText::encodeDelphi(text);
    DWORD written = 0;
    const auto ok = WriteFile(remote, bytes.constData(), DWORD(bytes.size()), &written, nullptr);
    CloseHandle(remote);
    return ok && written == bytes.size();
#else
    if (!computer.isEmpty() && computer != QStringLiteral(".") && computer != QStringLiteral("localhost"))
        return false;
    QLocalSocket client;
    client.connectToServer(QStringLiteral("hiasm-mailslot-") + name, QIODevice::WriteOnly);
    if (!client.waitForConnected(1000)) return false;
    const auto bytes = text.toUtf8();
    if (client.write(bytes) != bytes.size()) return false;
    while (client.bytesToWrite() > 0) if (!client.waitForBytesWritten(1000)) return false;
    client.disconnectFromServer();
    return true;
#endif
}

}
